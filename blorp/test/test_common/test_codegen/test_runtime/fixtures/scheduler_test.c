/* Native probe of SCHEDULER_RUNTIME, built with the unmodified production fragments: scopes, spawn and join, the
 * carrier, wakes from helpers through the inbox, console admission, choice 5's entry, and the refusals. The suite writes memory_runtime.c, thread_runtime.c,
 * fiber_runtime.c, process_helpers_runtime.c, blocking_runtime.c and scheduler_runtime.c. Each case is the only argument.
 * A case that passes returns the strict leak check's status and prints only its report; a refusal stops the program. */
#define _POSIX_C_SOURCE 200809L
#define _XOPEN_SOURCE 700
#define _DEFAULT_SOURCE
#if defined(__APPLE__)
#define _DARWIN_C_SOURCE
#endif
/* Before the renaming macros below, so that they rewrite the runtime's calls and not these headers' declarations. */
#include <assert.h>
#include <errno.h>
#include <pthread.h>
#include <stdatomic.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <time.h>
#include <unistd.h>

/* The runtime's mappings go through these, which count them, and fail a guard's mprotect with ENOMEM, as Linux's limit
 * on mappings does, once `protects_left` reaches 0. */
static atomic_int maps;
static int protects_left = -1;
static void *probe_mmap(void *address, size_t length, int protection, int flags, int descriptor, off_t offset) {
    atomic_fetch_add(&maps, 1);
    return mmap(address, length, protection, flags, descriptor, offset);
}
static int probe_mprotect(void *address, size_t length, int protection) {
    if (protects_left == 0) {
        errno = ENOMEM;
        return -1;
    }
    if (protects_left > 0) protects_left--;
    return mprotect(address, length, protection);
}
#define mmap probe_mmap
#define mprotect probe_mprotect

#include "memory_runtime.c"
#include "thread_runtime.c"
#include "fiber_runtime.c"
#include "process_helpers_runtime.c"
#include "blocking_runtime.c"
/* The scheduler submits through this, which completes a job whose run is ended_at_submit at once, on the submitting
 * fiber, so its park finds its wait already ended and yields; every other job goes to the pool. */
static void ended_at_submit(struct blorp_blocking_job *job, int cancel) {
    (void)job;
    (void)cancel;
}
static void probe_submit(struct blorp_blocking_job *job) {
    if (job->run != ended_at_submit) {
        blorp_blocking_submit(job);
        return;
    }
    job->run(job, -1);
    assert(blorp_wait_end(job->waiter, job->generation, BLORP_BLOCKING_COMPLETED) == BLORP_WAIT_WOKEN);
}
#define blorp_blocking_submit probe_submit
#include "scheduler_runtime.c"
#undef blorp_blocking_submit
#undef mmap
#undef mprotect

/* The fiber probe's watchdog: it ends the process when `progress` stands still for WATCHDOG_MS while `watching` is set,
 * turning a lost wake into a failure with a message. The alarm bounds a case whose failure would idle the carrier for
 * good. */
enum { WATCHDOG_MS = 5000, WATCHDOG_TICK_MS = 10, WATCHDOG_EXIT = 3, ALARM_SECONDS = 10 };
static atomic_uint_fast64_t progress;
static atomic_int watching;
static pthread_t watchdog_thread;
static void *watchdog(void *argument) {
    (void)argument;
    uint_fast64_t seen = atomic_load(&progress);
    int still_ms = 0;
    const struct timespec tick = {0, (long)WATCHDOG_TICK_MS * 1000000};
    while (atomic_load(&watching)) {
        nanosleep(&tick, NULL);
        const uint_fast64_t now = atomic_load(&progress);
        still_ms = now == seen ? still_ms + WATCHDOG_TICK_MS : 0;
        seen = now;
        if (still_ms < WATCHDOG_MS) continue;
        fprintf(stderr, "watchdog: no progress for %d ms: a lost wake\n", WATCHDOG_MS);
        _exit(WATCHDOG_EXIT);
    }
    return NULL;
}

/* xorshift64 for jitter, as the carrier harness's: a jitter spins up to `mask` rounds of a volatile loop. */
#define RANDOM_SEED UINT64_C(0x9E3779B97F4A7C15)
static uint64_t next_random(uint64_t *state) {
    *state ^= *state << 13;
    *state ^= *state >> 7;
    *state ^= *state << 17;
    return *state;
}
static void jitter(uint64_t *state, uint64_t mask) {
    for (volatile uint64_t round = next_random(state) & mask; round > 0; round--) {}
}

static void nothing(void *argument) { (void)argument; }

/* Runs `entry(argument)` as the one task of a new scope; off a fiber it is outermost, and the calling thread its carrier. */
static void run_in_scope(struct blorp_task *task, void (*entry)(void *), void *argument) {
    struct blorp_scope scope;
    blorp_scope_open(&scope);
    blorp_scope_start(&scope, task, entry, argument);
    blorp_scope_wait(&scope);
}

/* ---- spawn and join ----------------------------------------------------------------------- */

/* A task's slot in its block's job struct: its record, its input, and its result, which it allocates and its opener
 * releases once the block has waited, as a task's result moves to its block. Every other task first yields: it ends
 * its own wait, so its park consumes the permit and its carrier must queue it again. */
enum { SPAWNED = 1000 };
struct spawned {
    struct blorp_task task;
    int64_t index;
    int64_t *result;
};
static void spawned_entry(void *argument) {
    struct spawned *const slot = argument;
    struct blorp_fiber *const self = slot->task.fiber;
    if (slot->index % 2 == 1) {
        assert(blorp_wait_end(self, blorp_wait_arm(self), 0) == BLORP_WAIT_WOKEN);
        blorp_fiber_park(self);
    }
    slot->result = blorp_memory_allocate(sizeof *slot->result);
    assert(slot->result != NULL);
    *slot->result = slot->index;
}
/* SPAWNED tasks in one scope, on whatever context calls it: each runs to its end once, and the wait returns once all
 * have. */
static void spawn_and_join(void *argument) {
    (void)argument;
    struct spawned *const slots = calloc(SPAWNED, sizeof *slots);
    assert(slots != NULL);
    struct blorp_scope scope;
    blorp_scope_open(&scope);
    for (int index = 0; index < SPAWNED; index++) {
        slots[index].index = index;
        blorp_scope_start(&scope, &slots[index].task, spawned_entry, &slots[index]);
    }
    assert(scope.children == SPAWNED);
    blorp_scope_wait(&scope);
    assert(scope.children == 0);
    for (int index = 0; index < SPAWNED; index++) {
        assert(slots[index].task.fiber == NULL && *slots[index].result == index);
        blorp_memory_release(slots[index].result);
    }
    free(slots);
}
/* Joined by the carrier itself, then by a fiber that parks on its join. */
static int spawn_join(void) {
    spawn_and_join(NULL);
    struct blorp_task task;
    run_in_scope(&task, spawn_and_join, NULL);
    assert(atomic_load(&blorp_scheduler.live) == 0 && blorp_scheduler.ready.head == NULL);
    return blorp_memory_finish(0);
}

/* ---- nested scopes ------------------------------------------------------------------------- */

/* A spine of blocks NESTED deep: each opens a scope of a leaf and the next block, so the children of every scope finish
 * in different passes. A block's job struct is a heap block it frees once its wait returns, as an emitted one goes with
 * its frame, so a wait that returned while a child still ran would leave the carrier holding a freed record. */
enum { NESTED = 8 };
struct branch {
    struct blorp_task task;
    int depth;       /* 0 for a leaf */
    int64_t tasks;   /* once it has finished, the tasks at and below it */
    int64_t *result; /* once it has finished, a value it allocated, which its opener releases */
};
static void branch_entry(void *argument) {
    struct branch *const self = argument;
    self->tasks = 1;
    if (self->depth > 0) {
        /* A scope with no children: its wait returns at once, on a fiber as off one. */
        struct blorp_scope empty;
        blorp_scope_open(&empty);
        blorp_scope_wait(&empty);
        struct branch *const children = calloc(2, sizeof *children);
        assert(children != NULL);
        children[1].depth = self->depth - 1;
        struct blorp_scope scope;
        blorp_scope_open(&scope);
        for (int index = 0; index < 2; index++) blorp_scope_start(&scope, &children[index].task, branch_entry, &children[index]);
        blorp_scope_wait(&scope);
        for (int index = 0; index < 2; index++) {
            self->tasks += children[index].tasks;
            blorp_memory_release(children[index].result);
        }
        free(children);
    }
    self->result = blorp_memory_allocate(sizeof *self->result);
    assert(self->result != NULL);
    *self->result = self->tasks;
}
static int nested_scopes(void) {
    struct blorp_scope empty;
    blorp_scope_open(&empty);
    blorp_scope_wait(&empty);
    struct branch root = {.depth = NESTED};
    run_in_scope(&root.task, branch_entry, &root);
    assert(root.tasks == 2 * NESTED + 1);
    blorp_memory_release(root.result);
    return blorp_memory_finish(0);
}

/* ---- finishing on the carrier ------------------------------------------------------------- */

/* Each child's work ends while its scope still counts it, and its parent's join returns only once the carrier has
 * destroyed every child's fiber, each stack going back to the cache in the order the children finished. */
enum { FINISHERS = 3 };
struct finisher {
    struct blorp_task task;
    struct blorp_fiber *fiber; /* its fiber, as its work saw it */
    size_t counted;            /* its scope's children as its work ended */
};
static void finisher_entry(void *argument) {
    struct finisher *const self = argument;
    self->fiber = self->task.fiber;
    self->counted = self->task.scope->children;
}
static void join_finishers(void *argument) {
    (void)argument;
    struct finisher children[FINISHERS];
    struct blorp_scope scope;
    blorp_scope_open(&scope);
    for (int index = 0; index < FINISHERS; index++) blorp_scope_start(&scope, &children[index].task, finisher_entry, &children[index]);
    const int cached = blorp_fiber_cache_count;
    blorp_scope_wait(&scope);
    assert(blorp_fiber_cache_count == cached + FINISHERS);
    for (int index = 0; index < FINISHERS; index++) {
        assert(children[index].counted == (size_t)(FINISHERS - index) && children[index].task.fiber == NULL);
        assert(blorp_fiber_cache[cached + index] == children[index].fiber);
    }
}
static int finish_on_carrier(void) {
    struct blorp_task task;
    run_in_scope(&task, join_finishers, NULL);
    assert(task.fiber == NULL && atomic_load(&blorp_scheduler.live) == 0);
    return blorp_memory_finish(0);
}

/* ---- wakes from helpers -------------------------------------------------------------------- */

/* WAKERS fibers each wait on WAKE_ROUNDS jobs, jittered on their helpers and on the carrier, so completions land before
 * a fiber parks, while the carrier looks for work, and while it idles: every one wakes its fiber, through the inbox or a
 * permit, or the watchdog ends the run. */
enum { WAKERS = 8, WAKE_ROUNDS = 2000, WAKE_JITTER = 0x3FFF };
struct waker {
    struct blorp_blocking_job job; /* first, so that the job's run finds its waker */
    struct blorp_task task;
    uint64_t random;
    int rounds;
};
static void jittered_job(struct blorp_blocking_job *job, int cancel) {
    (void)cancel;
    jitter(&((struct waker *)job)->random, WAKE_JITTER);
}
static void waker_entry(void *argument) {
    struct waker *const self = argument;
    for (; self->rounds < WAKE_ROUNDS; self->rounds++) {
        self->job.run = jittered_job;
        self->job.kind = BLORP_JOB_UNBOUNDED;
        jitter(&self->random, WAKE_JITTER);
        blorp_task_run_job(&self->task, &self->job);
        atomic_fetch_add_explicit(&progress, 1, memory_order_relaxed);
    }
}
static int helper_wake(void) {
    static struct waker wakers[WAKERS];
    blorp_blocking_start();
    atomic_store(&watching, 1);
    assert(pthread_create(&watchdog_thread, NULL, watchdog, NULL) == 0);
    struct blorp_scope scope;
    blorp_scope_open(&scope);
    for (int index = 0; index < WAKERS; index++) {
        wakers[index].random = RANDOM_SEED * (uint64_t)(index + 1);
        blorp_scope_start(&scope, &wakers[index].task, waker_entry, &wakers[index]);
    }
    blorp_scope_wait(&scope);
    atomic_store(&watching, 0);
    pthread_join(watchdog_thread, NULL);
    for (int index = 0; index < WAKERS; index++) assert(wakers[index].rounds == WAKE_ROUNDS);
    assert(blorp_scheduler.jobs == 0 && atomic_load(&blorp_scheduler.live) == 0);
    return blorp_memory_finish(0);
}

/* ---- console admission ---------------------------------------------------------------------- */

/* READERS console users, each READS jobs in turn: no two of their jobs run at once, the first round is admitted in the
 * order the users arrived, and each user finds admission passed on, or released, when it resumes after its job, so
 * the next user's job never waited for it to resume. */
enum { READERS = 6, READS = 300, READ_JITTER = 0xFFF };
struct reader {
    struct blorp_blocking_job job; /* first, so that the job's run finds its reader */
    struct blorp_task task;
    uint64_t random;
    int index;
};
static atomic_int reading;  /* console jobs running now */
static atomic_int admitted; /* console jobs run so far */
static int first_round[READERS];
static void read_job(struct blorp_blocking_job *job, int cancel) {
    (void)cancel;
    struct reader *const self = (struct reader *)job;
    if (atomic_fetch_add(&reading, 1) != 0) {
        fprintf(stderr, "two console jobs ran at once\n");
        _exit(1);
    }
    const int order = atomic_fetch_add(&admitted, 1);
    if (order < READERS) first_round[order] = self->index;
    jitter(&self->random, READ_JITTER);
    atomic_fetch_sub(&reading, 1);
}
static void reader_entry(void *argument) {
    struct reader *const self = argument;
    for (int round = 0; round < READS; round++) {
        self->job = (struct blorp_blocking_job){.run = read_job, .kind = BLORP_JOB_CANCELLABLE};
        jitter(&self->random, READ_JITTER);
        blorp_task_run_console_job(&self->task, &self->job);
        assert(blorp_admission.holder != &self->task);
    }
}
static int admission_order(void) {
    static struct reader readers[READERS];
    blorp_blocking_start();
    alarm(ALARM_SECONDS);
    struct blorp_scope scope;
    blorp_scope_open(&scope);
    for (int index = 0; index < READERS; index++) {
        readers[index].random = RANDOM_SEED * (uint64_t)(index + 1);
        readers[index].index = index;
        blorp_scope_start(&scope, &readers[index].task, reader_entry, &readers[index]);
    }
    blorp_scope_wait(&scope);
    assert(atomic_load(&admitted) == READERS * READS);
    for (int index = 0; index < READERS; index++) assert(first_round[index] == index);
    assert(blorp_admission.holder == NULL && blorp_admission.waiting.head == NULL);
    return blorp_memory_finish(0);
}

/* The holder's park finds its job's wait already ended and yields, and admission passes on there: the first user's job
 * runs on the pool until both others wait for admission; the second's job ends at its submit; the third must then be
 * admitted before the second resumes, or it waits for good and the carrier stops the program. */
static pthread_mutex_t arrivals_lock = PTHREAD_MUTEX_INITIALIZER;
static pthread_cond_t arrivals_changed = PTHREAD_COND_INITIALIZER;
static int arrivals;
struct user {
    struct blorp_blocking_job job;
    struct blorp_task task;
    int index;
};
static struct user users[3];
static void held_until_both_wait(struct blorp_blocking_job *job, int cancel) {
    (void)job;
    (void)cancel;
    pthread_mutex_lock(&arrivals_lock);
    while (arrivals < 2) pthread_cond_wait(&arrivals_changed, &arrivals_lock);
    pthread_mutex_unlock(&arrivals_lock);
}
/* Each arrival is counted before its user waits for admission; the carrier routes the first job's completion only
 * when it next looks for work, after the user that counted last has parked. */
static void user_entry(void *argument) {
    struct user *const self = argument;
    if (self->index > 0) {
        pthread_mutex_lock(&arrivals_lock);
        arrivals++;
        pthread_cond_signal(&arrivals_changed);
        pthread_mutex_unlock(&arrivals_lock);
    }
    self->job = (struct blorp_blocking_job){.run = self->index == 0 ? held_until_both_wait : ended_at_submit,
                                            .kind = BLORP_JOB_CANCELLABLE};
    blorp_task_run_console_job(&self->task, &self->job);
    /* The third user left the queue, admitted, when the second's park yielded. */
    if (self->index == 1) assert(blorp_admission.holder != &self->task && blorp_admission.waiting.head == NULL);
}
/* Three users, each running `entry`, in one block. */
static void run_users(void (*entry)(void *)) {
    blorp_blocking_start();
    alarm(ALARM_SECONDS);
    struct blorp_scope scope;
    blorp_scope_open(&scope);
    for (int index = 0; index < 3; index++) {
        users[index].index = index;
        blorp_scope_start(&scope, &users[index].task, entry, &users[index]);
    }
    blorp_scope_wait(&scope);
}
static int admission_yielded(void) {
    run_users(user_entry);
    assert(blorp_admission.holder == NULL && blorp_admission.waiting.head == NULL);
    return blorp_memory_finish(0);
}

/* ---- choice 5's entry -------------------------------------------------------------------------- */

/* A block of STARTED tasks and beside, off a fiber and on one: each task but the last marks that it ran and waits on
 * a job that beside releases, and the last finishes without waiting, so beside finds every job submitted and the last
 * task counted out. Beside running first would find none marked. */
enum { STARTED = 4 };
struct starter {
    struct blorp_blocking_job job;
    struct blorp_task task;
    int index;
};
static int released; /* under arrivals_lock, as admission_yielded's arrivals are */
static int reached;
static void held_until_released(struct blorp_blocking_job *job, int cancel) {
    (void)job;
    (void)cancel;
    pthread_mutex_lock(&arrivals_lock);
    while (!released) pthread_cond_wait(&arrivals_changed, &arrivals_lock);
    pthread_mutex_unlock(&arrivals_lock);
}
static void set_released(int value) {
    pthread_mutex_lock(&arrivals_lock);
    released = value;
    pthread_cond_broadcast(&arrivals_changed);
    pthread_mutex_unlock(&arrivals_lock);
}
static void starter_entry(void *argument) {
    struct starter *const self = argument;
    reached++;
    if (self->index == STARTED - 1) return;
    self->job = (struct blorp_blocking_job){.run = held_until_released, .kind = BLORP_JOB_UNBOUNDED};
    blorp_task_run_job(&self->task, &self->job);
}
static void block_with_beside(void *argument) {
    (void)argument;
    struct starter starters[STARTED];
    reached = 0;
    set_released(0);
    struct blorp_scope scope;
    blorp_scope_open(&scope);
    for (int index = 0; index < STARTED; index++) {
        starters[index].index = index;
        blorp_scope_start(&scope, &starters[index].task, starter_entry, &starters[index]);
    }
    blorp_scope_run_started(&scope);
    /* Beside. */
    assert(reached == STARTED && scope.children == STARTED - 1);
    assert(starters[STARTED - 1].task.fiber == NULL);
    set_released(1);
    blorp_scope_wait(&scope);
}
static int started_first(void) {
    blorp_blocking_start();
    alarm(ALARM_SECONDS);
    block_with_beside(NULL);
    struct blorp_task task;
    run_in_scope(&task, block_with_beside, NULL);
    assert(atomic_load(&blorp_scheduler.live) == 0 && blorp_scheduler.jobs == 0);
    return blorp_memory_finish(0);
}

/* ---- the lazy carrier ---------------------------------------------------------------------- */

static void note_thread(void *argument) { *(pthread_t *)argument = pthread_self(); }
/* An outermost scope of two tasks, which run on the thread that waits on it. Afterwards no fiber is live, so code off a
 * fiber runs in place again. */
static void *carry(void *argument) {
    (void)argument;
    pthread_t seen[2];
    struct blorp_task tasks[2];
    struct blorp_scope scope;
    blorp_scope_open(&scope);
    for (int index = 0; index < 2; index++) blorp_scope_start(&scope, &tasks[index], note_thread, &seen[index]);
    blorp_scope_wait(&scope);
    for (int index = 0; index < 2; index++) assert(pthread_equal(seen[index], pthread_self()));
    assert(blorp_task_current() == NULL);
    return NULL;
}
/* Nothing is mapped before the first scope, and each start maps its fiber's stack. The main thread carries its scope,
 * and another thread its own, on the stacks the first left in the cache. */
static int lazy_carrier(void) {
    assert(atomic_load(&maps) == 0 && blorp_task_current() == NULL);
    carry(NULL);
    assert(atomic_load(&maps) == 2);
    pthread_t other;
    assert(pthread_create(&other, NULL, carry, NULL) == 0 && pthread_join(other, NULL) == 0);
    assert(atomic_load(&maps) == 2);
    return blorp_memory_finish(0);
}

/* ---- refusals ------------------------------------------------------------------------------- */

/* A task that waits on nothing that can end its wait, under a fiber that joins it. */
static void wait_unended(void *argument) {
    struct blorp_task *const self = argument;
    (void)blorp_wait_arm(self->fiber);
    blorp_fiber_park(self->fiber);
}
static void join_unended(void *argument) {
    (void)argument;
    struct blorp_task task;
    run_in_scope(&task, wait_unended, &task);
}
/* A fiber that waits on its scope while it holds a kernel lock, and one that finishes holding it. */
static struct blorp_kernel_lock held = BLORP_KERNEL_LOCK_INITIALIZER;
static void join_holding_lock(void *argument) {
    (void)argument;
    blorp_kernel_lock(&held);
    struct blorp_task task;
    run_in_scope(&task, nothing, NULL);
}
static void finish_holding_lock(void *argument) {
    (void)argument;
    blorp_kernel_lock(&held);
}
/* A fiber that starts a task in a scope and finishes without waiting for it; and one that waits on a scope of one task,
 * so it is still live a pass after it starts. The abandoned task and its scope are static, where a program's would be in
 * the fiber's frame: the case leaves the scope open on purpose, and the ready queue keeps the record's address, which
 * GCC rightly refuses for a local. The scheduler's check stops the program at the fiber's finish, before the record is
 * used again. */
static void leave_unwaited(void *argument) {
    (void)argument;
    static struct blorp_task task;
    static struct blorp_scope scope;
    blorp_scope_open(&scope);
    blorp_scope_start(&scope, &task, nothing, NULL);
}
static void join_nothing(void *argument) {
    (void)argument;
    struct blorp_task task;
    run_in_scope(&task, nothing, NULL);
}
static void expect_current(void *argument) { assert(blorp_task_current() == argument); }
/* The second of three console users waits for admission; the third ends that wait and then releases the first user's
 * job, whose completion passes admission to a wait another party ended. */
static void end_admission_wait(void *argument) {
    struct user *const self = argument;
    if (self->index == 2) {
        (void)blorp_wait_end(users[1].task.fiber, users[1].task.admission, 0);
        set_released(1);
        return;
    }
    self->job = (struct blorp_blocking_job){.run = held_until_released, .kind = BLORP_JOB_CANCELLABLE};
    blorp_task_run_console_job(&self->task, &self->job);
}

int main(int argc, char **argv) {
    blorp_memory_start();
    if (argc != 2) return 2;
    const char *const mode = argv[1];
    /* Which platform the probe was built for, since only Linux's map-limit message has a help line. */
#if defined(__linux__)
    if (strcmp(mode, "linux") == 0) return 0;
#else
    if (strcmp(mode, "linux") == 0) return 1;
#endif
    if (strcmp(mode, "spawn_join") == 0) return spawn_join();
    if (strcmp(mode, "nested_scopes") == 0) return nested_scopes();
    if (strcmp(mode, "finish_on_carrier") == 0) return finish_on_carrier();
    if (strcmp(mode, "helper_wake") == 0) return helper_wake();
    if (strcmp(mode, "lazy_carrier") == 0) return lazy_carrier();
    if (strcmp(mode, "admission_order") == 0) return admission_order();
    if (strcmp(mode, "admission_yielded") == 0) return admission_yielded();
    if (strcmp(mode, "started_first") == 0) return started_first();
    /* The rest must stop the program with a message. */
    alarm(ALARM_SECONDS);
    struct blorp_task task;
    struct blorp_scope scope;
    if (strcmp(mode, "stuck_invariant") == 0) {
        run_in_scope(&task, join_unended, NULL);
    } else if (strcmp(mode, "park_holding_lock") == 0 || strcmp(mode, "finish_holding_lock") == 0) {
        run_in_scope(&task, strcmp(mode, "park_holding_lock") == 0 ? join_holding_lock : finish_holding_lock, NULL);
    } else if (strcmp(mode, "unwaited_scope") == 0) {
        run_in_scope(&task, leave_unwaited, NULL);
    } else if (strcmp(mode, "two_outermost") == 0) {
        /* Both open before either starts a task, so both pass choice 1's check. */
        static struct blorp_scope other;
        static struct blorp_task tasks[2];
        blorp_scope_open(&scope);
        blorp_scope_open(&other);
        blorp_scope_start(&scope, &tasks[0], nothing, NULL);
        blorp_scope_start(&other, &tasks[1], join_nothing, NULL);
        blorp_scope_wait(&scope);
    } else if (strcmp(mode, "admission_lost") == 0) {
        run_users(end_admission_wait);
    } else if (strcmp(mode, "map_limit_message") == 0) {
        static struct blorp_task tasks[4];
        protects_left = 3;
        blorp_scope_open(&scope);
        for (int index = 0; index < 4; index++) blorp_scope_start(&scope, &tasks[index], nothing, NULL);
    } else if (strcmp(mode, "impure_off_fiber") == 0 || strcmp(mode, "open_off_fiber") == 0) {
        /* In place while no fiber is live, and on a fiber its task; then off a fiber once one is live. */
        assert(blorp_task_current() == NULL);
        run_in_scope(&task, expect_current, &task);
        blorp_scope_open(&scope);
        blorp_scope_start(&scope, &task, nothing, NULL);
        if (strcmp(mode, "impure_off_fiber") == 0) (void)blorp_task_current();
        else blorp_scope_open(&scope);
    } else {
        return 2;
    }
    return 7;
}
