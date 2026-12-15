/* Native probe of the dns lookup (HTTP_CLIENT_PLAN.md, section 2), built with the unmodified production fragment and the
 * List[String] layout a program that looks a name up emits; the suite writes them as dns_runtime.c, with probe_strings as
 * the List type. The probe defines getaddrinfo and freeaddrinfo itself, as functions it holds, so the runtime carries no
 * hook: a name picks what its resolver does, so lookups that run at once can behave differently. The system calls the
 * runtime makes to start a lookup are renamed to wrappers that fail on request, as blocking_test.c's are.
 *
 * Each case is the first argument, and a case that passes returns 0 and prints nothing. The suite's -DRACE_ROUNDS=N is the
 * rounds the race runs, and its -DTIMING_SLACK_MILLISECONDS=N how late a lookup may leave its deadline or cancel: 50 in
 * an ordinary build, and more under a sanitizer. */
#define _POSIX_C_SOURCE 200809L
#define _XOPEN_SOURCE 700
#define _DEFAULT_SOURCE
#ifdef __APPLE__
#define _DARWIN_C_SOURCE
#endif
/* Before the renaming macros below, so that they rewrite the runtime's calls and not these headers' declarations. */
#include <arpa/inet.h>
#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <limits.h>
#include <netdb.h>
#include <netinet/in.h>
#include <poll.h>
#include <pthread.h>
#include <sched.h>
#include <signal.h>
#include <spawn.h>
#include <stdatomic.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/resource.h>
#include <sys/select.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/types.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>
#if defined(__APPLE__) && defined(__has_include)
#if __has_include(<execinfo.h>) && __has_include(<mach-o/dyld.h>)
#include <execinfo.h>
#include <mach-o/dyld.h>
#endif
#elif defined(__linux__) && defined(__has_include)
#if __has_include(<execinfo.h>) && __has_include(<link.h>) && __has_include(<sys/auxv.h>)
#include <execinfo.h>
#include <link.h>
#include <sys/auxv.h>
#endif
#endif

#ifndef RACE_ROUNDS
#error "build with -DRACE_ROUNDS=N, the rounds the race runs"
#endif
#ifndef TIMING_SLACK_MILLISECONDS
#error "build with -DTIMING_SLACK_MILLISECONDS=N, how late a lookup may leave its deadline or cancel"
#endif

#define require(condition)                                                                    \
    do {                                                                                      \
        if (!(condition)) {                                                                   \
            fprintf(stderr, "dns_test: line %d: %s does not hold\n", __LINE__, #condition); \
            exit(1);                                                                          \
        }                                                                                     \
    } while (0)

enum { CASE_ALARM_SECONDS = 120, MAX_DESCRIPTOR = 1024, DESCRIPTOR_LIMIT = 4096, WAIT_SECONDS = 20 };
static const int64_t MILLISECOND = 1000000;
static const int64_t SECOND = 1000000000;

/* ---- the resolver the probe holds ------------------------------------------------------------------------------------ */

/* What a name asks of the resolver it reaches, by its first letters:
 *   found    answers at once with FOUND_TEXTS' addresses, and a link-local one that must be left out;
 *   fail     answers with the code and errno a case scripted;
 *   block    waits for a token, which a case gives one at a time, and then answers as found does;
 *   race     answers after as many hundred microseconds as its digit, as found does;
 *   signals  answers as found does, after noting the signal mask of the thread that asked.
 * Every list is counted when made and when freed, so a case checks that none is lost or freed twice. */
static atomic_int resolver_calls, resolver_hints_wrong, lists_made, lists_freed, tokens, thread_mask_wrong;
static int scripted_code, scripted_errno;
static const char *const FOUND_TEXTS[] = {"1.2.3.4", "2001:db8::1", "1.2.3.4"};
enum { FOUND_COUNT = 3 };

struct entry {
    struct addrinfo info;
    union {
        struct sockaddr_in v4;
        struct sockaddr_in6 v6;
    } address;
};
static struct addrinfo *make_entry(int family, const char *text, uint32_t scope) {
    struct entry *const entry = calloc(1, sizeof *entry);
    require(entry != NULL);
    entry->info.ai_family = family;
    entry->info.ai_socktype = SOCK_STREAM;
    if (family == AF_INET) {
        entry->address.v4.sin_family = AF_INET;
        require(inet_pton(AF_INET, text, &entry->address.v4.sin_addr) == 1);
        entry->info.ai_addrlen = sizeof entry->address.v4;
        entry->info.ai_addr = (struct sockaddr *)&entry->address.v4;
    } else {
        entry->address.v6.sin6_family = AF_INET6;
        entry->address.v6.sin6_scope_id = scope;
        require(inet_pton(AF_INET6, text, &entry->address.v6.sin6_addr) == 1);
        entry->info.ai_addrlen = sizeof entry->address.v6;
        entry->info.ai_addr = (struct sockaddr *)&entry->address.v6;
    }
    return &entry->info;
}
/* A scoped link-local, an IPv4, a global IPv6, an unscoped link-local, and the first IPv4 again, which a lookup keeps
 * as the system gave it: its library de-duplicates. */
static struct addrinfo *found_list(void) {
    struct addrinfo *const entries[] = {make_entry(AF_INET6, "fe80::1", 5), make_entry(AF_INET, "1.2.3.4", 0),
        make_entry(AF_INET6, "2001:db8::1", 0), make_entry(AF_INET6, "fe80::2", 0), make_entry(AF_INET, "1.2.3.4", 0)};
    const size_t count = sizeof entries / sizeof entries[0];
    for (size_t index = 0; index + 1 < count; index++) entries[index]->ai_next = entries[index + 1];
    atomic_fetch_add(&lists_made, 1);
    return entries[0];
}
/* Asks for a token every 20 ms: 256 threads that each asked every 1 ms kept a loaded machine from starting the rest. */
static void until_clear(atomic_int *tokens_left) {
    for (;;) {
        int left = atomic_load(tokens_left);
        if (left > 0 && atomic_compare_exchange_weak(tokens_left, &left, left - 1)) return;
        const struct timespec pause = {0, 20000000};
        nanosleep(&pause, NULL);
    }
}
static void note_signal_mask(void) {
    sigset_t mask;
    require(pthread_sigmask(SIG_BLOCK, NULL, &mask) == 0);
    const int signals[] = {SIGHUP, SIGINT, SIGTERM, SIGUSR1, SIGUSR2, SIGALRM, SIGCHLD};
    for (size_t index = 0; index < sizeof signals / sizeof signals[0]; index++)
        if (sigismember(&mask, signals[index]) != 1) atomic_store(&thread_mask_wrong, 1);
}
int getaddrinfo(const char *restrict name, const char *restrict service, const struct addrinfo *restrict hints,
    struct addrinfo **restrict result) {
    atomic_fetch_add(&resolver_calls, 1);
    if (service != NULL || hints == NULL || hints->ai_flags != AI_ADDRCONFIG || hints->ai_family != AF_UNSPEC ||
        hints->ai_socktype != SOCK_STREAM || hints->ai_protocol != 0)
        atomic_store(&resolver_hints_wrong, 1);
    if (strncmp(name, "fail", 4) == 0) {
        errno = scripted_errno;
        return scripted_code;
    }
    if (strncmp(name, "block", 5) == 0) until_clear(&tokens);
    if (strncmp(name, "race", 4) == 0) {
        const struct timespec delay = {0, (name[4] - '0') * 100000L};
        nanosleep(&delay, NULL);
    }
    if (strncmp(name, "signals", 7) == 0) note_signal_mask();
    *result = found_list();
    return 0;
}
void freeaddrinfo(struct addrinfo *list) {
    while (list != NULL) {
        struct addrinfo *const next = list->ai_next;
        free(list);
        list = next;
    }
    atomic_fetch_add(&lists_freed, 1);
}

/* ---- what starting a lookup asks of the system, which a case may fail ---------------------------------------------- */

static atomic_int fail_pipe, fail_thread, fail_calloc;
static int probe_pipe(int ends[2]) {
    if (!atomic_load(&fail_pipe)) return pipe(ends);
    errno = EMFILE;
    return -1;
}
static int probe_pthread_create(pthread_t *thread, const pthread_attr_t *attributes, void *(*routine)(void *), void *argument) {
    return atomic_load(&fail_thread) ? EAGAIN : pthread_create(thread, attributes, routine, argument);
}
static void *probe_calloc(size_t count, size_t size) { return atomic_load(&fail_calloc) ? NULL : calloc(count, size); }
/* A lookup's thread holds still for a moment after it closes its pipe, as a thread that is descheduled there does, so that
 * the waiter it wakes reads the record while the thread is between the close and whatever follows it. A thread that
 * leaves the record before it closes loses nothing by it, and one that closes first is caught: the waiter then reads a
 * record that the thread has not yet left. The probe's own thread is the case's, which is never held. */
static pthread_t case_thread;
static void pause_for(long milliseconds);
static int probe_close(int descriptor) {
    const int result = close(descriptor);
    if (!pthread_equal(pthread_self(), case_thread)) pause_for(1);
    return result;
}
#define pipe probe_pipe
#define pthread_create probe_pthread_create
#define calloc probe_calloc
#define close probe_close

#include "dns_runtime.c"

#undef close
#undef calloc
#undef pthread_create
#undef pipe

/* ---- helpers ------------------------------------------------------------------------------------------------------ */

static struct blorp_string *text_of(const char *text) { return blorp_string_from_bytes(text, (int64_t)strlen(text)); }
static int open_descriptors(void) {
    int count = 0;
    for (int descriptor = 0; descriptor < MAX_DESCRIPTOR; descriptor++) count += fcntl(descriptor, F_GETFD) >= 0;
    return count;
}
static int64_t since(int64_t start) { return blorp_clock_now() - start; }
static void pause_for(long milliseconds) {
    const struct timespec pause = {milliseconds / 1000, (milliseconds % 1000) * 1000000L};
    nanosleep(&pause, NULL);
}
/* Waits for `condition`, which is a comparison of an atomic, for a bounded time. */
#define eventually(condition)                                           \
    do {                                                                \
        const int64_t give_up = blorp_clock_now() + WAIT_SECONDS * SECOND; \
        while (!(condition) && blorp_clock_now() < give_up) pause_for(1); \
        require(condition);                                             \
    } while (0)

/* The status a lookup ended with: BLORP_FS_SUCCEEDED, with `*found` the addresses, or the code it failed with, negated
 * when it is not a kind, and 0 when there is none. */
static int64_t look(const char *name, int64_t nanoseconds, int cancel, probe_strings *found) {
    struct blorp_string *const text = text_of(name);
    int64_t error = 0;
    *found = NULL;
    const uint8_t status = blorp_dns_lookup_body(text, nanoseconds, found, &error, cancel);
    blorp_string_release(text);
    if (status == BLORP_FS_SUCCEEDED) {
        require(*found != NULL);
        return 0;
    }
    require(*found == NULL && error != 0);
    return error;
}
static void require_found_addresses(probe_strings found) {
    require((size_t)found->length == FOUND_COUNT);
    for (size_t index = 0; index < FOUND_COUNT; index++) {
        const struct blorp_string *const address = found->values[index];
        require((size_t)address->length == strlen(FOUND_TEXTS[index]));
        require(memcmp(address->bytes, FOUND_TEXTS[index], strlen(FOUND_TEXTS[index])) == 0);
    }
}
/* The threads this process has: the entries of /proc/self/task on Linux, and 0 elsewhere, where nothing checks at exit. */
static int thread_count(void) {
#ifdef __linux__
    int count = 0;
    DIR *const directory = opendir("/proc/self/task");
    if (directory == NULL) return 0;
    for (const struct dirent *entry; (entry = readdir(directory)) != NULL;) count += entry->d_name[0] != '.';
    closedir(directory);
    return count;
#else
    return 0;
#endif
}
/* Every lookup's thread has left getaddrinfo and the record, and closed its pipe: no place, list or descriptor is held. */
static void everything_given_back(int descriptors) {
    eventually(atomic_load(&blorp_dns_running) == 0);
    eventually(atomic_load(&lists_freed) == atomic_load(&lists_made));
    eventually(open_descriptors() == descriptors);
}

/* ---- the cases ---------------------------------------------------------------------------------------------------- */

/* The addresses come as text in the order the system gave, a link-local one left out, whatever its scope, under the
 * hints the plan names. */
static void found_in_the_systems_order(void) {
    const int descriptors = open_descriptors();
    probe_strings found;
    require(look("found.test", 5 * SECOND, -1, &found) == 0);
    require_found_addresses(found);
    blorp_list_drop_0_s(found);
    require(atomic_load(&resolver_calls) == 1 && atomic_load(&resolver_hints_wrong) == 0);
    everything_given_back(descriptors);
}
/* getaddrinfo's codes are the runtime's own, which differ from the platform's: no such name, a name service that did
 * not answer, memory, and a system error, whose errno is OtherOs's number unless it is a lack of resources. */
static void each_failure_code(void) {
    const int descriptors = open_descriptors();
    static const struct {
        int code, number;
        int64_t expected;
    } CASES[] = {
        {EAI_NONAME, 0, BLORP_DNS_NOT_FOUND},
        {EAI_AGAIN, 0, BLORP_DNS_UNAVAILABLE},
        {EAI_FAIL, 0, BLORP_DNS_UNAVAILABLE},
        {EAI_MEMORY, 0, BLORP_DNS_OUT_OF_RESOURCES},
        {EAI_SYSTEM, ENOMEM, BLORP_DNS_OUT_OF_RESOURCES},
        {EAI_SYSTEM, EMFILE, BLORP_DNS_OUT_OF_RESOURCES},
        {EAI_SYSTEM, ENFILE, BLORP_DNS_OUT_OF_RESOURCES},
        {EAI_SYSTEM, EIO, -EIO},
        {EAI_SYSTEM, EACCES, -EACCES},
        {EAI_BADFLAGS, 0, BLORP_DNS_UNAVAILABLE},
        {EAI_SERVICE, 0, BLORP_DNS_UNAVAILABLE},
        {EAI_FAMILY, 0, BLORP_DNS_UNAVAILABLE},
        /* Both are found on every platform: glibc declares them only under _GNU_SOURCE, so the runtime supplies them. */
        {EAI_NODATA, 0, BLORP_DNS_NOT_FOUND},
        {EAI_ADDRFAMILY, 0, BLORP_DNS_NOT_FOUND},
    };
    for (size_t index = 0; index < sizeof CASES / sizeof CASES[0]; index++) {
        scripted_code = CASES[index].code;
        scripted_errno = CASES[index].number;
        probe_strings found;
        require(look("fail.test", 5 * SECOND, -1, &found) == CASES[index].expected);
    }
    everything_given_back(descriptors);
}
/* A resolver that never answers ends its lookup at the deadline, not before it and within the slack after it, and the
 * thread that is still inside it gives its place back when it answers, freeing the list nobody read. */
static void deadline_leaves_the_resolver(void) {
    const int descriptors = open_descriptors();
    probe_strings found;
    const int64_t timeout = 100 * MILLISECOND;
    const int64_t start = blorp_clock_now();
    require(look("block.test", timeout, -1, &found) == BLORP_DNS_TIMED_OUT);
    const int64_t took = since(start);
    require(took >= timeout);
    require(took <= timeout + TIMING_SLACK_MILLISECONDS * MILLISECOND);
    require(atomic_load(&blorp_dns_running) == 1);
    atomic_fetch_add(&tokens, 1);
    everything_given_back(descriptors);
    require(atomic_load(&lists_made) == 1);
}
/* A cancel ends the lookup within the slack, and a cancel that is readable at the start wins over a deadline that has
 * passed and over a resolver that has answered. */
struct delayed_write {
    int descriptor;
    long milliseconds;
    atomic_llong written_at;
};
static void *write_after_delay(void *argument) {
    struct delayed_write *const write_ = argument;
    pause_for(write_->milliseconds);
    atomic_store(&write_->written_at, blorp_clock_now());
    require(write(write_->descriptor, "", 1) == 1);
    return NULL;
}
static void cancel_leaves_the_resolver(void) {
    const int descriptors = open_descriptors();
    int cancel[2];
    require(pipe(cancel) == 0);
    struct delayed_write canceller = {cancel[1], 100, 0};
    pthread_t thread;
    require(pthread_create(&thread, NULL, write_after_delay, &canceller) == 0);
    probe_strings found;
    require(look("block.test", 20 * SECOND, cancel[0], &found) == BLORP_DNS_CANCELLED);
    const int64_t took = blorp_clock_now() - atomic_load(&canceller.written_at);
    require(took >= 0 && took <= TIMING_SLACK_MILLISECONDS * MILLISECOND);
    require(pthread_join(thread, NULL) == 0);
    /* The cancel is still readable, as a helper's is until its pool drains it, so the next lookup is cancelled too. */
    require(look("found.test", 20 * SECOND, cancel[0], &found) == BLORP_DNS_CANCELLED);
    atomic_fetch_add(&tokens, 1);
    require(close(cancel[0]) == 0 && close(cancel[1]) == 0);
    everything_given_back(descriptors);
}
/* 256 lookups at once, abandoned ones included: the 257th is OutOfResources, starts no thread and holds no descriptor,
 * and a place is its again as soon as one abandoned lookup ends. */
static void places_are_limited_and_given_back(void) {
    struct rlimit limit;
    require(getrlimit(RLIMIT_NOFILE, &limit) == 0);
    if (limit.rlim_cur < DESCRIPTOR_LIMIT) {
        limit.rlim_cur = limit.rlim_max < DESCRIPTOR_LIMIT ? limit.rlim_max : DESCRIPTOR_LIMIT;
        require(setrlimit(RLIMIT_NOFILE, &limit) == 0);
    }
    const int descriptors = open_descriptors();
    probe_strings found;
    for (int lookup = 0; lookup < BLORP_DNS_LOOKUPS_MOST; lookup++)
        require(look("block.test", 2 * MILLISECOND, -1, &found) == BLORP_DNS_TIMED_OUT);
    eventually(atomic_load(&resolver_calls) == BLORP_DNS_LOOKUPS_MOST);
    require(atomic_load(&blorp_dns_running) == BLORP_DNS_LOOKUPS_MOST);
    const int held = open_descriptors();
    require(look("found.test", 5 * SECOND, -1, &found) == BLORP_DNS_OUT_OF_RESOURCES);
    require(atomic_load(&resolver_calls) == BLORP_DNS_LOOKUPS_MOST);
    require(open_descriptors() == held);
    require(atomic_load(&blorp_dns_running) == BLORP_DNS_LOOKUPS_MOST);
    atomic_fetch_add(&tokens, 1);
    eventually(atomic_load(&blorp_dns_running) == BLORP_DNS_LOOKUPS_MOST - 1);
    require(look("found.test", 5 * SECOND, -1, &found) == 0);
    require_found_addresses(found);
    blorp_list_drop_0_s(found);
    require(look("found.test", 5 * SECOND, -1, &found) == 0);
    blorp_list_drop_0_s(found);
    atomic_fetch_add(&tokens, BLORP_DNS_LOOKUPS_MOST - 1);
    everything_given_back(descriptors);
}
/* A pipe that cannot be made, a record that cannot be allocated and a thread that cannot start are each OutOfResources,
 * and each leaves no place, descriptor or resolver call behind. */
static void failed_starts_undo_themselves(void) {
    const int descriptors = open_descriptors();
    probe_strings found;
    atomic_store(&fail_pipe, 1);
    require(look("found.test", 5 * SECOND, -1, &found) == BLORP_DNS_OUT_OF_RESOURCES);
    atomic_store(&fail_pipe, 0);
    require(atomic_load(&blorp_dns_running) == 0 && open_descriptors() == descriptors);
    atomic_store(&fail_calloc, 1);
    require(look("found.test", 5 * SECOND, -1, &found) == BLORP_DNS_OUT_OF_RESOURCES);
    atomic_store(&fail_calloc, 0);
    require(atomic_load(&blorp_dns_running) == 0 && open_descriptors() == descriptors);
    atomic_store(&fail_thread, 1);
    require(look("found.test", 5 * SECOND, -1, &found) == BLORP_DNS_OUT_OF_RESOURCES);
    atomic_store(&fail_thread, 0);
    require(atomic_load(&blorp_dns_running) == 0 && open_descriptors() == descriptors);
    require(atomic_load(&resolver_calls) == 0 && atomic_load(&lists_made) == 0);
    require(look("found.test", 5 * SECOND, -1, &found) == 0);
    blorp_list_drop_0_s(found);
    everything_given_back(descriptors);
}
/* The thread asks with every signal blocked, and the asker's own mask is back as it was, whether it blocked one signal
 * before the lookup or none. */
static void signals_stay_blocked_in_the_thread(void) {
    sigset_t one, before;
    require(sigemptyset(&one) == 0 && sigaddset(&one, SIGUSR2) == 0);
    require(pthread_sigmask(SIG_BLOCK, &one, &before) == 0);
    probe_strings found;
    require(look("signals.test", 5 * SECOND, -1, &found) == 0);
    blorp_list_drop_0_s(found);
    sigset_t after;
    require(pthread_sigmask(SIG_BLOCK, NULL, &after) == 0);
    require(sigismember(&after, SIGUSR2) == 1 && sigismember(&after, SIGUSR1) == 0 && sigismember(&after, SIGTERM) == 0);
    require(atomic_load(&thread_mask_wrong) == 0);
}
/* A child forked while a lookup waits, and still running when the resolver answers, does not hold the waiter's pipe
 * open: the waiter leaves at the answer, not at its deadline. */
struct forker {
    pid_t child;
};
static void *spawn_a_sleeper(void *argument) {
    struct forker *const forker = argument;
    eventually(atomic_load(&resolver_calls) == 1);
    int started[2];
    require(pipe(started) == 0 && fcntl(started[0], F_SETFD, FD_CLOEXEC) == 0 && fcntl(started[1], F_SETFD, FD_CLOEXEC) == 0);
    char *const arguments[] = {"sleep", "60", NULL};
    extern char **environ;
    require(posix_spawn(&forker->child, "/bin/sleep", NULL, NULL, arguments, environ) == 0);
    /* The child holds `started`'s write end until it has executed sleep, which closes it on exec: the read then ends. */
    require(close(started[1]) == 0);
    struct pollfd waiting = {started[0], POLLIN | POLLHUP, 0};
    require(poll(&waiting, 1, WAIT_SECONDS * 1000) == 1);
    require(close(started[0]) == 0);
    /* The resolver answers only now, with the child running. */
    atomic_fetch_add(&tokens, 1);
    return NULL;
}
static void a_forked_child_does_not_hold_the_pipe(void) {
    struct forker forker = {0};
    pthread_t thread;
    require(pthread_create(&thread, NULL, spawn_a_sleeper, &forker) == 0);
    probe_strings found;
    const int64_t start = blorp_clock_now();
    const int64_t status = look("block.test", 8 * SECOND, -1, &found);
    const int64_t took = since(start);
    require(pthread_join(thread, NULL) == 0);
    require(kill(forker.child, SIGKILL) == 0);
    require(waitpid(forker.child, NULL, 0) == forker.child);
    require(status == 0);
    blorp_list_drop_0_s(found);
    require(took < 4 * SECOND);
    everything_given_back(open_descriptors());
}
/* Lookups that answer at the moment their waiters give up: whichever leaves the record last frees it, every list is
 * freed once, and no place, descriptor or thread is left. ThreadSanitizer's run of this case is the proof that the result
 * the waiter reads is published by the thread's leaving the record, not by its close. */
static void waiters_and_threads_race(void) {
    const int descriptors = open_descriptors();
    char name[] = "race0.test";
    for (int round = 0; round < RACE_ROUNDS; round++) {
        name[4] = (char)('0' + round % 4);
        probe_strings found;
        const int64_t timeout = (int64_t)((round * 7) % 4) * 100000;
        const int64_t status = look(name, timeout, -1, &found);
        if (status == 0) {
            require_found_addresses(found);
            blorp_list_drop_0_s(found);
        } else {
            require(status == BLORP_DNS_TIMED_OUT);
        }
    }
    everything_given_back(descriptors);
}

struct named_case {
    const char *name;
    void (*run)(void);
};
static const struct named_case CASES[] = {
    {"found_in_the_systems_order", found_in_the_systems_order},
    {"each_failure_code", each_failure_code},
    {"deadline_leaves_the_resolver", deadline_leaves_the_resolver},
    {"cancel_leaves_the_resolver", cancel_leaves_the_resolver},
    {"places_are_limited_and_given_back", places_are_limited_and_given_back},
    {"failed_starts_undo_themselves", failed_starts_undo_themselves},
    {"signals_stay_blocked_in_the_thread", signals_stay_blocked_in_the_thread},
    {"a_forked_child_does_not_hold_the_pipe", a_forked_child_does_not_hold_the_pipe},
    {"waiters_and_threads_race", waiters_and_threads_race},
};

static void *ends_at_once(void *argument) { return argument; }
int main(int argc, char **argv) {
    if (argc != 2) {
        fprintf(stderr, "usage: dns_test CASE\n");
        return 2;
    }
    alarm(CASE_ALARM_SECONDS);
    case_thread = pthread_self();
    /* Counted after a first thread, with which ThreadSanitizer starts one of its own on Linux and keeps it. */
    pthread_t first;
    require(pthread_create(&first, NULL, ends_at_once, NULL) == 0 && pthread_join(first, NULL) == 0);
    const int threads_at_start = thread_count();
    for (size_t index = 0; index < sizeof CASES / sizeof CASES[0]; index++) {
        if (strcmp(argv[1], CASES[index].name) == 0) {
            CASES[index].run();
            /* A case's threads have given back their places and closed their pipes, but may still be in their last
             * instructions. LeakSanitizer stops every thread at exit, and Rosetta's lock does not survive one that is
             * stopped as it exits, so main leaves only once they are gone. */
            eventually(thread_count() <= threads_at_start);
            return 0;
        }
    }
    fprintf(stderr, "dns_test: no case named %s\n", argv[1]);
    return 2;
}
