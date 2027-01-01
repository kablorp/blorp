/* Native probe of BLOCKING_RUNTIME, built with the unmodified production fragments: helpers on demand and their mask,
 * the cap and the kinds, withdrawal, the cancel pipes, and the failed starts a network job reports. The suite writes thread_runtime.c, fiber_runtime.c,
 * process_helpers_runtime.c and blocking_runtime.c. Each case is the first argument, and the carrier count the second
 * where it applies; a case that passes returns 0 and prints nothing. */
#define _POSIX_C_SOURCE 200809L
#define _XOPEN_SOURCE 700
#define _DEFAULT_SOURCE
#if defined(__APPLE__)
#define _DARWIN_C_SOURCE
#endif
/* Before the renaming macros below, so that they rewrite the runtime's calls and not these headers' declarations. */
#include <assert.h>
#include <errno.h>
#include <fcntl.h>
#include <poll.h>
#include <pthread.h>
#include <sched.h>
#include <signal.h>
#include <stdatomic.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/resource.h>
#include <time.h>
#include <unistd.h>

/* The pool's thread starts and pipes go through these, which count helpers and their threads' ends, hold a new helper
 * before it runs while `hold_helpers` is set, hold its starter after it runs while `hold_starter` is set, and fail on
 * request. */
static atomic_int helpers_started, helpers_ended, hold_helpers, hold_starter;
static int fail_thread, fail_pipe, fail_calloc, fail_idle_start;
/* When set, a failing thread start first cancels this job, as a canceller that reaches it between its hand-off and its
 * helper's failed start does. */
static struct probe_job *cancelled_at_failure;
static void cancel_before_failure(void);
struct held {
    void *(*routine)(void *);
    void *argument;
};
static void *held_start(void *argument) {
    const struct held held = *(struct held *)argument;
    free(argument);
    while (atomic_load(&hold_helpers)) sched_yield();
    void *const result = held.routine(held.argument);
    atomic_fetch_add(&helpers_ended, 1);
    return result;
}
/* How long a helper idles before it retires: long enough that no helper of a case before retirement's retires, and
 * set short by retirement's cases. */
enum { LONG_IDLE_MILLISECONDS = 60000, SHORT_IDLE_MILLISECONDS = 20 };
static long idle_milliseconds = LONG_IDLE_MILLISECONDS;
#define BLORP_HELPER_IDLE_MILLISECONDS idle_milliseconds
/* Retirement's races, each made one interleaving.
 * - While `holding_deadlines` is set, an idle wait that reaches its deadline, from the `first_held_deadline`th the
 *   helpers reach, holds its mutex until it is cleared, so its helper cannot retire before a submit hands it a job.
 * - The next lock of `stalled_mutex` by the thread that set it, a submit's notify, first ends the hold and then waits
 *   until a helper's thread has ended.
 * - A helper whose idle wait gave up, while `landing` is armed, waits after its wait's unlock, just before it would
 *   retire, until a submit has `landed`. */
static atomic_int holding_deadlines, landing, retiring, landed, deadlines_reached;
static int first_held_deadline = 1;
static _Thread_local pthread_mutex_t *stalled_mutex;
static _Thread_local int gave_up;
static int probe_pthread_mutex_lock(pthread_mutex_t *mutex) {
    if (mutex == stalled_mutex) {
        stalled_mutex = NULL;
        const int ended = atomic_load(&helpers_ended);
        atomic_store(&holding_deadlines, 0);
        while (atomic_load(&helpers_ended) == ended) sched_yield();
        /* The sanitizers see nothing inside the lock, so its first touch of the mutex is made here. */
        (void)*(volatile const char *)mutex;
    }
    return pthread_mutex_lock(mutex);
}
static int probe_pthread_cond_timedwait(pthread_cond_t *wake, pthread_mutex_t *mutex, const struct timespec *deadline) {
#if defined(__APPLE__)
    const int result = pthread_cond_timedwait_relative_np(wake, mutex, deadline);
#else
    const int result = pthread_cond_timedwait(wake, mutex, deadline);
#endif
    const int reached = result == ETIMEDOUT ? atomic_fetch_add(&deadlines_reached, 1) + 1 : 0;
    while (result == ETIMEDOUT && reached >= first_held_deadline && atomic_load(&holding_deadlines)) sched_yield();
    gave_up = result == ETIMEDOUT;
    return result;
}
static int probe_pthread_mutex_unlock(pthread_mutex_t *mutex) {
    const int result = pthread_mutex_unlock(mutex);
    if (gave_up && atomic_exchange(&landing, 0)) {
        atomic_store(&retiring, 1);
        while (!atomic_load(&landed)) sched_yield();
    }
    gave_up = 0;
    return result;
}
static int probe_pthread_create(pthread_t *thread, const pthread_attr_t *attributes, void *(*routine)(void *), void *argument) {
    if (fail_thread) {
        if (cancelled_at_failure != NULL) cancel_before_failure();
        return EAGAIN;
    }
    atomic_fetch_add(&helpers_started, 1);
    struct held *const held = malloc(sizeof *held);
    assert(held != NULL);
    *held = (struct held){routine, argument};
    const int code = pthread_create(thread, attributes, held_start, held);
    /* Until the helper's idle wait has reached its second deadline: it has run its job and tried to retire, and holds. */
    if (code == 0 && atomic_exchange(&hold_starter, 0))
        while (atomic_load(&deadlines_reached) < 2) sched_yield();
    return code;
}
static int probe_pipe(int ends[2]) {
    if (!fail_pipe) return pipe(ends);
    errno = EMFILE;
    return -1;
}
static void *probe_calloc(size_t count, size_t size) { return fail_calloc ? NULL : calloc(count, size); }
static int probe_pthread_cond_init(pthread_cond_t *wake, const pthread_condattr_t *attributes) {
    return fail_idle_start ? EAGAIN : pthread_cond_init(wake, attributes);
}
#define pthread_create probe_pthread_create
#define pipe probe_pipe
#define pthread_mutex_lock probe_pthread_mutex_lock
#define pthread_mutex_unlock probe_pthread_mutex_unlock
#if defined(__APPLE__)
#define pthread_cond_timedwait_relative_np probe_pthread_cond_timedwait
#else
#define pthread_cond_timedwait probe_pthread_cond_timedwait
#endif
#define pthread_cond_init probe_pthread_cond_init

#include "thread_runtime.c"
#include "fiber_runtime.c"
#include "process_helpers_runtime.c"
#define calloc probe_calloc
#include "blocking_runtime.c"
#undef calloc
#undef pthread_create
#undef pipe
#undef pthread_mutex_lock
#undef pthread_mutex_unlock
#if defined(__APPLE__)
#undef pthread_cond_timedwait_relative_np
#else
#undef pthread_cond_timedwait
#endif
#undef pthread_cond_init
#include "carrier_harness.h"

/* Signals 1 to 31, which Linux and macOS both define. */
enum { STANDARD_SIGNALS = 32 };
enum { TOTAL_JOBS = 2 * BLORP_BLOCKING_BOUNDED_CAP + 1, MAX_DESCRIPTOR = 1024 };
/* The suite passes the rounds of each race for the probe, as -DRACE_ROUNDS=N, and the suite's constants say why. */
#ifndef RACE_ROUNDS
#error "build with -DRACE_ROUNDS=N, the rounds each race runs"
#endif
/* A probe's job: the pool's, then what its run and its canceller record. */
struct probe_job {
    struct blorp_blocking_job job;
    atomic_int ran, started, withdrawn, cancelled;
    int cancel;
};
/* On a fiber: arms its wait and submits `job`, as a task that is `cancelled` or not does. */
static void submit_as(struct blorp_fiber *self, struct probe_job *job, enum blorp_job_kind kind, void (*run)(struct blorp_blocking_job *, int), int cancelled) {
    job->job.run = run;
    job->job.kind = kind;
    job->job.waiter = self;
    job->job.generation = blorp_wait_arm(self);
    blorp_blocking_submit(&job->job, cancelled);
}
/* On a fiber: arms its wait and submits `job`. */
static void submit(struct blorp_fiber *self, struct probe_job *job, enum blorp_job_kind kind, void (*run)(struct blorp_blocking_job *, int)) {
    submit_as(self, job, kind, run, /* cancelled */ 0);
}
/* What a canceller that withdrew a job ends its wait with, as landing 5's cancelled code will: negative, so never the
 * pool's BLORP_BLOCKING_COMPLETED, and naming the wait, so a waiter that read an earlier wait's outcome fails. */
static int64_t withdrawn_outcome(const struct probe_job *job) { return -(int64_t)job->job.generation; }
static int64_t await(struct probe_job *job) {
    blorp_fiber_park(job->job.waiter);
    return blorp_wait_outcome(job->job.waiter, job->job.generation);
}
/* As a canceller that withdrew `job` does. */
static void end_withdrawn(struct probe_job *job) {
    atomic_store(&job->withdrawn, 1);
    const enum blorp_wait_claim claim = blorp_wait_end(job->job.waiter, job->job.generation, withdrawn_outcome(job));
    assert(claim != BLORP_WAIT_LOST);
    if (claim == BLORP_WAIT_QUEUE) blorp_kernel_queue(job->job.waiter);
}
static void until(atomic_int *flag) {
    while (!atomic_load(flag)) sched_yield();
}
static int readable(int descriptor) {
    struct pollfd poll_descriptor = {descriptor, POLLIN, 0};
    return poll(&poll_descriptor, 1, 0) == 1;
}
/* Jobs that count their runs; that wait for the cancel; and that wait for `go`. */
static void note_run(struct blorp_blocking_job *job, int cancel) {
    struct probe_job *const probe = (struct probe_job *)job;
    probe->cancel = cancel;
    atomic_fetch_add(&probe->ran, 1);
}
static void await_cancel(struct blorp_blocking_job *job, int cancel) {
    struct probe_job *const probe = (struct probe_job *)job;
    note_run(job, cancel);
    atomic_store(&probe->started, 1);
    struct pollfd poll_descriptor = {cancel, POLLIN, 0};
    while (poll(&poll_descriptor, 1, -1) != 1) {}
    atomic_store(&probe->cancelled, 1);
}
/* Against the contract: consumes its cancel byte. */
static void read_cancel(struct blorp_blocking_job *job, int cancel) {
    char byte;
    await_cancel(job, cancel);
    if (read(cancel, &byte, 1) != 1) abort();
}
static atomic_int go;
static void await_go(struct blorp_blocking_job *job, int cancel) {
    note_run(job, cancel);
    atomic_store(&((struct probe_job *)job)->started, 1);
    until(&go);
}

/* ---- starting ------------------------------------------------------------------- */

/* No helper starts before the first submit. Its cancel pipe is above stderr even when stdin is closed, and a helper
 * started from a thread with SIGINT blocked sets the mask the pool recorded, here SIGUSR2 alone. */
static struct probe_job first_job;
static sigset_t first_mask;
static void note_mask(struct blorp_blocking_job *job, int cancel) {
    note_run(job, cancel);
    pthread_sigmask(SIG_SETMASK, NULL, &first_mask);
}
static void submit_with_sigint_blocked(struct task *task) {
    sigset_t interrupt, before, after;
    sigemptyset(&interrupt);
    sigaddset(&interrupt, SIGINT);
    pthread_sigmask(SIG_BLOCK, &interrupt, NULL);
    pthread_sigmask(SIG_SETMASK, NULL, &before);
    submit(task->fiber, &first_job, BLORP_JOB_CANCELLABLE, note_mask);
    assert(await(&first_job) == BLORP_BLOCKING_COMPLETED);
    /* Starting the helper blocked every signal on this carrier for a moment, and restored exactly its mask. */
    pthread_sigmask(SIG_SETMASK, NULL, &after);
    for (int number = 1; number < STANDARD_SIGNALS; number++) assert(sigismember(&after, number) == sigismember(&before, number));
}
static int starts(void) {
    sigset_t user;
    sigemptyset(&user);
    sigaddset(&user, SIGUSR2);
    pthread_sigmask(SIG_BLOCK, &user, NULL);
    blorp_blocking_start();
    pthread_sigmask(SIG_UNBLOCK, &user, NULL);
    close(STDIN_FILENO);
    use_carriers(1);
    spawn(0, submit_with_sigint_blocked);
    assert(atomic_load(&helpers_started) == 0);
    run_carriers();
    assert(atomic_load(&helpers_started) == 1 && atomic_load(&first_job.ran));
    assert(first_job.cancel > STDERR_FILENO && fcntl(STDIN_FILENO, F_GETFD) < 0);
    assert(sigismember(&first_mask, SIGUSR2) == 1 && sigismember(&first_mask, SIGINT) == 0);
    return 0;
}

/* ---- the kinds and the cap -------------------------------------------------------- */

/* TOTAL_JOBS jobs that can wait without bound, each blocked until all have started: one that queued would never start,
 * and the watchdog would report the rest blocked. */
static struct probe_job jobs[TOTAL_JOBS];
static pthread_mutex_t gate_lock = PTHREAD_MUTEX_INITIALIZER;
static pthread_cond_t gate_changed = PTHREAD_COND_INITIALIZER;
static int entered, running, most_running, gate_open; /* guarded by gate_lock */
static void wait_for_all(struct blorp_blocking_job *job, int cancel) {
    note_run(job, cancel);
    pthread_mutex_lock(&gate_lock);
    entered++;
    pthread_cond_broadcast(&gate_changed);
    while (entered < TOTAL_JOBS) pthread_cond_wait(&gate_changed, &gate_lock);
    pthread_mutex_unlock(&gate_lock);
}
static void submit_unbounded(struct task *task) {
    const enum blorp_job_kind kind = task->index % 2 == 0 ? BLORP_JOB_UNBOUNDED : BLORP_JOB_CANCELLABLE;
    submit(task->fiber, &jobs[task->index], kind, wait_for_all);
    assert(await(&jobs[task->index]) == BLORP_BLOCKING_COMPLETED);
}
static int never_queued(int count) {
    blorp_blocking_start();
    use_carriers(count);
    for (int index = 0; index < TOTAL_JOBS; index++) spawn(index, submit_unbounded);
    run_carriers();
    assert(atomic_load(&helpers_started) == TOTAL_JOBS);
    return 0;
}

/* TOTAL_JOBS jobs, each held until the gate opens, all bounded but the last to submit, a file read: exactly the cap run,
 * so a job that has not started is queued. A cancel withdraws the queued file read, the queue's tail, and reaches no
 * queued bounded job, which runs to its end (FIBERS_PLAN.md, "Cancellation"). One more bounded job queues behind the
 * withdrawn tail. Once the gate opens, the rest run, never more than the cap at once. */
static atomic_int submitting, submitted, resubmitted;
static struct probe_job after_withdrawal;
static void hold_at_gate(struct blorp_blocking_job *job, int cancel) {
    note_run(job, cancel);
    pthread_mutex_lock(&gate_lock);
    if (++running > most_running) most_running = running;
    pthread_cond_broadcast(&gate_changed);
    while (!gate_open) pthread_cond_wait(&gate_changed, &gate_lock);
    running--;
    pthread_mutex_unlock(&gate_lock);
}
static void submit_capped(struct task *task) {
    struct probe_job *const job = &jobs[task->index];
    /* The last to count submits last, so it queues at the tail: every other has counted, and a fiber does not yield
       between its count and its submit, so each that has not submitted is in its submit on another carrier. */
    const int last = atomic_fetch_add(&submitting, 1) == TOTAL_JOBS - 1;
    if (last) while (atomic_load(&submitted) < TOTAL_JOBS - 1) sched_yield();
    submit(task->fiber, job, last ? BLORP_JOB_FILE_READ : BLORP_JOB_BOUNDED, hold_at_gate);
    atomic_fetch_add(&submitted, 1);
    assert(await(job) == (atomic_load(&job->withdrawn) ? withdrawn_outcome(job) : BLORP_BLOCKING_COMPLETED));
    if (!last) return;
    /* A queue whose tail still names the withdrawn job would lose this one. */
    submit(task->fiber, &after_withdrawal, BLORP_JOB_BOUNDED, hold_at_gate);
    atomic_store(&resubmitted, 1);
    assert(await(&after_withdrawal) == BLORP_BLOCKING_COMPLETED && atomic_load(&after_withdrawal.ran));
}
static void *cancel_queued(void *argument) {
    (void)argument;
    for (int full = 0; !full || atomic_load(&submitted) < TOTAL_JOBS; sched_yield()) {
        pthread_mutex_lock(&gate_lock);
        full = running >= BLORP_BLOCKING_BOUNDED_CAP;
        pthread_mutex_unlock(&gate_lock);
    }
    for (int index = 0; index < TOTAL_JOBS; index++) {
        struct probe_job *const queued = &jobs[index];
        if (atomic_load(&queued->ran)) continue;
        const int read = queued->job.kind == BLORP_JOB_FILE_READ;
        assert(blorp_blocking_cancel(&queued->job) == (read ? BLORP_CANCEL_WITHDRAWN : BLORP_CANCEL_NOT_REACHED));
        if (read) end_withdrawn(queued);
    }
    until(&resubmitted);
    pthread_mutex_lock(&gate_lock);
    gate_open = 1;
    pthread_cond_broadcast(&gate_changed);
    pthread_mutex_unlock(&gate_lock);
    return NULL;
}
static int capped(int count) {
    blorp_blocking_start();
    use_carriers(count);
    for (int index = 0; index < TOTAL_JOBS; index++) spawn(index, submit_capped);
    pthread_t controller;
    pthread_create(&controller, NULL, cancel_queued, NULL);
    run_carriers();
    pthread_join(controller, NULL);
    int withdrawn = 0;
    for (int index = 0; index < TOTAL_JOBS; index++) {
        assert(atomic_load(&jobs[index].ran) != atomic_load(&jobs[index].withdrawn));
        withdrawn += atomic_load(&jobs[index].withdrawn);
    }
    if (withdrawn == 1 && most_running == BLORP_BLOCKING_BOUNDED_CAP) return 0;
    fprintf(stderr, "%d bounded jobs ran at once, against a cap of %d\n", most_running, BLORP_BLOCKING_BOUNDED_CAP);
    return 1;
}

/* ---- cancels ------------------------------------------------------------------- */

/* One fiber's calls, each met by the canceller thread in turn: a job its new helper has not taken is withdrawn and never
 * runs; a running cancellable job's descriptor becomes readable, once; the next job on that helper finds it drained;
 * and a running unbounded job, which gets no descriptor, is not reached. One helper serves them all. */
static struct probe_job calls[4];
static atomic_int stage;
static void cancelled_calls(struct task *task) {
    submit(task->fiber, &calls[0], BLORP_JOB_CANCELLABLE, note_run);
    atomic_store(&stage, 1);
    assert(await(&calls[0]) == withdrawn_outcome(&calls[0]) && !atomic_load(&calls[0].ran));
    submit(task->fiber, &calls[1], BLORP_JOB_CANCELLABLE, await_cancel);
    assert(await(&calls[1]) == BLORP_BLOCKING_COMPLETED && atomic_load(&calls[1].cancelled));
    submit(task->fiber, &calls[2], BLORP_JOB_CANCELLABLE, note_run);
    assert(await(&calls[2]) == BLORP_BLOCKING_COMPLETED && !readable(calls[2].cancel));
    submit(task->fiber, &calls[3], BLORP_JOB_UNBOUNDED, await_go);
    assert(await(&calls[3]) == BLORP_BLOCKING_COMPLETED && calls[3].cancel == -1);
}
static void *cancel_each(void *argument) {
    (void)argument;
    until(&stage);
    assert(blorp_blocking_cancel(&calls[0].job) == BLORP_CANCEL_WITHDRAWN);
    end_withdrawn(&calls[0]);
    atomic_store(&hold_helpers, 0);
    until(&calls[1].started);
    assert(blorp_blocking_cancel(&calls[1].job) == BLORP_CANCEL_SIGNALLED);
    assert(blorp_blocking_cancel(&calls[1].job) == BLORP_CANCEL_NOT_REACHED);
    until(&calls[3].started);
    assert(blorp_blocking_cancel(&calls[3].job) == BLORP_CANCEL_NOT_REACHED);
    atomic_store(&go, 1);
    return NULL;
}
static int cancels(void) {
    blorp_blocking_start();
    atomic_store(&hold_helpers, 1);
    use_carriers(1);
    spawn(0, cancelled_calls);
    pthread_t canceller;
    pthread_create(&canceller, NULL, cancel_each, NULL);
    run_carriers();
    pthread_join(canceller, NULL);
    assert(atomic_load(&helpers_started) == 1);
    return 0;
}

/* RACE_ROUNDS cancellable jobs over the carriers' fibers, one fiber and one canceller thread per carrier. Each job is
 * allocated for its call and freed as soon as its wait ends, so ASan reports any later touch. Its canceller races it
 * from its submit, or from its start when `after_start`, and holds `leave` while it cancels, which its waiter takes
 * before freeing the job, as landing 5's waiter will leave its wait. Each round, exactly one of the job and a canceller
 * that withdrew it ends the wait. A job that finds its cancel descriptor readable before its own cancel could reach it
 * met a stale one. */
enum { JITTER_MASK = 1023, STALE_EXIT = 5 };
static struct blorp_kernel_lock leave = BLORP_KERNEL_LOCK_INITIALIZER;
static struct probe_job *_Atomic current[MAX_CARRIERS]; /* cleared under `leave` */
static _Atomic uint64_t round_of[MAX_CARRIERS];
static atomic_int racing, after_start;
static void run_raced(struct blorp_blocking_job *job, int cancel) {
    struct probe_job *const probe = (struct probe_job *)job;
    note_run(job, cancel);
    if (atomic_load(&after_start) && readable(cancel)) {
        fprintf(stderr, "a stale cancel reached a job\n");
        _exit(STALE_EXIT);
    }
    atomic_store(&probe->started, 1);
    uint64_t random = RANDOM_SEED * ((uint64_t)(uintptr_t)job | 1);
    jitter(&random, JITTER_MASK);
    if (readable(cancel)) atomic_store(&probe->cancelled, 1);
}
static void race_entry(struct task *task) {
    for (int round = 0; round < RACE_ROUNDS / carrier_count; round++) {
        struct probe_job *const job = calloc(1, sizeof *job);
        assert(job != NULL);
        submit(task->fiber, job, BLORP_JOB_CANCELLABLE, run_raced);
        atomic_store(&current[task->index], job);
        atomic_fetch_add(&round_of[task->index], 1);
        const int64_t outcome = await(job);
        blorp_kernel_lock(&leave);
        atomic_store(&current[task->index], NULL);
        blorp_kernel_unlock(&leave);
        const int withdrawn = atomic_load(&job->withdrawn), ran = atomic_load(&job->ran);
        assert(withdrawn != ran && outcome == (withdrawn ? withdrawn_outcome(job) : BLORP_BLOCKING_COMPLETED));
        free(job);
    }
    atomic_fetch_sub(&racing, 1);
}
static void *canceller_main(void *argument) {
    const int index = (int)(intptr_t)argument;
    uint64_t seen = 0, random = RANDOM_SEED * (uint64_t)(index + 1);
    while (atomic_load(&racing) > 0) {
        if (atomic_load(&round_of[index]) == seen) {
            sched_yield();
            continue;
        }
        seen = atomic_load(&round_of[index]);
        jitter(&random, JITTER_MASK);
        blorp_kernel_lock(&leave);
        struct probe_job *const job = atomic_load(&current[index]);
        if (job != NULL && atomic_load(&after_start)) {
            while (!atomic_load(&job->started)) {}
            jitter(&random, JITTER_MASK);
        }
        if (job != NULL && blorp_blocking_cancel(&job->job) == BLORP_CANCEL_WITHDRAWN) end_withdrawn(job);
        blorp_kernel_unlock(&leave);
    }
    return NULL;
}
/* Descriptors above stderr that `before` does not mark open, and whether each is close-on-exec; marks every open one in
 * `before` when `all_private` is NULL. A process may inherit descriptors that are not close-on-exec, so only new ones
 * count. */
static int opened(unsigned char before[MAX_DESCRIPTOR], int *all_private) {
    int count = 0;
    for (int descriptor = STDERR_FILENO + 1; descriptor < MAX_DESCRIPTOR; descriptor++) {
        const int flags = fcntl(descriptor, F_GETFD);
        if (flags < 0 || before[descriptor]) continue;
        if (all_private == NULL) {
            before[descriptor] = 1;
            continue;
        }
        count++;
        if (!(flags & FD_CLOEXEC)) *all_private = 0;
    }
    return count;
}
/* After the race, the process holds two descriptors per helper, each close-on-exec, however many jobs ran. */
static int race(int count, int from_start) {
    static unsigned char before[MAX_DESCRIPTOR];
    (void)opened(before, NULL);
    blorp_blocking_start();
    use_carriers(count);
    atomic_store(&racing, count);
    atomic_store(&after_start, from_start);
    pthread_t cancellers[MAX_CARRIERS];
    for (int index = 0; index < count; index++) {
        spawn(index, race_entry);
        pthread_create(&cancellers[index], NULL, canceller_main, (void *)(intptr_t)index);
    }
    run_carriers();
    for (int index = 0; index < count; index++) pthread_join(cancellers[index], NULL);
    int all_private = 1;
    const int descriptors = opened(before, &all_private);
    assert(atomic_load(&helpers_started) <= count);
    if (descriptors == 2 * atomic_load(&helpers_started) && all_private) return 0;
    fprintf(stderr, "%d new descriptors for %d helpers, %s close-on-exec\n", descriptors, atomic_load(&helpers_started),
            all_private ? "all" : "not all");
    return 1;
}

/* ---- file reads ------------------------------------------------------------------ */

/* The cap of FILE_READ jobs, each held at `go`, and then one bounded job, held too: the file reads hold the cap, so it
 * queues. With `uncapping`, the first then leaves the cap from its run, and the queued job takes its place and runs on
 * another helper while the first still waits. With `signalling`, the last is a file read that a cancel reaches while
 * it queues: the cancel is not lost, since its helper starts it with its cancel readable, and as a regular file's read
 * it runs to its end. */
static struct probe_job reads[BLORP_BLOCKING_BOUNDED_CAP + 1];
static atomic_int reads_held, uncapping, uncap_now, signalling;
static void note_cancel_at_start(struct blorp_blocking_job *job, int cancel) {
    note_run(job, cancel);
    atomic_store(&((struct probe_job *)job)->cancelled, readable(cancel));
}
static void held_read(struct blorp_blocking_job *job, int cancel) {
    note_run(job, cancel);
    atomic_fetch_add(&reads_held, 1);
    if (job == &reads[0].job && atomic_load(&uncapping)) {
        until(&uncap_now);
        blorp_blocking_uncap(job);
    }
    until(&go);
}
static void submit_read(struct task *task) {
    struct probe_job *const job = &reads[task->index];
    if (task->index < BLORP_BLOCKING_BOUNDED_CAP) submit(task->fiber, job, BLORP_JOB_FILE_READ, held_read);
    else if (atomic_load(&signalling)) submit(task->fiber, job, BLORP_JOB_FILE_READ, note_cancel_at_start);
    else submit(task->fiber, job, BLORP_JOB_BOUNDED, await_go);
    atomic_fetch_add(&submitted, 1);
    assert(await(job) == BLORP_BLOCKING_COMPLETED);
}
/* How many helpers hold a place under the cap, read under the pool's lock. */
static int places_held(void) {
    blorp_kernel_lock(&blorp_blocking_pool.lock);
    const int held = blorp_blocking_pool.bounded;
    blorp_kernel_unlock(&blorp_blocking_pool.lock);
    return held;
}
/* A job's kind and state, read under the pool's lock. */
static int has(struct blorp_blocking_job *job, enum blorp_job_kind kind, enum blorp_job_state state) {
    blorp_kernel_lock(&blorp_blocking_pool.lock);
    const int found = job->kind == kind && job->state == state;
    blorp_kernel_unlock(&blorp_blocking_pool.lock);
    return found;
}
/* Reaches a job that can see a cancel without withdrawing it; exercises blorp_blocking_signal_locked under the pool lock. */
static int blorp_blocking_signal(struct blorp_blocking_job *job) {
    blorp_kernel_lock(&blorp_blocking_pool.lock);
    const int signalled = blorp_blocking_signal_locked(job);
    blorp_kernel_unlock(&blorp_blocking_pool.lock);
    return signalled;
}
static void *release_reads(void *argument) {
    (void)argument;
    while (atomic_load(&submitted) <= BLORP_BLOCKING_BOUNDED_CAP || atomic_load(&reads_held) < BLORP_BLOCKING_BOUNDED_CAP) sched_yield();
    struct probe_job *const queued = &reads[BLORP_BLOCKING_BOUNDED_CAP];
    const enum blorp_job_kind kind = atomic_load(&signalling) ? BLORP_JOB_FILE_READ : BLORP_JOB_BOUNDED;
    assert(has(&queued->job, kind, BLORP_JOB_QUEUED) && !atomic_load(&queued->ran));
    if (atomic_load(&signalling)) assert(blorp_blocking_signal(&queued->job) && !blorp_blocking_signal(&queued->job));
    if (atomic_load(&uncapping)) {
        atomic_store(&uncap_now, 1);
        until(&queued->ran);
        assert(has(&reads[0].job, BLORP_JOB_CANCELLABLE, BLORP_JOB_RUNNING) && places_held() == BLORP_BLOCKING_BOUNDED_CAP);
    }
    atomic_store(&go, 1);
    return NULL;
}
static int file_reads(int uncap) {
    blorp_blocking_start();
    atomic_store(&uncapping, uncap);
    use_carriers(1);
    for (int index = 0; index <= BLORP_BLOCKING_BOUNDED_CAP; index++) spawn(index, submit_read);
    pthread_t controller;
    pthread_create(&controller, NULL, release_reads, NULL);
    run_carriers();
    pthread_join(controller, NULL);
    assert(atomic_load(&helpers_started) == BLORP_BLOCKING_BOUNDED_CAP + uncap);
    assert(!atomic_load(&signalling) || atomic_load(&reads[BLORP_BLOCKING_BOUNDED_CAP].cancelled));
    return 0;
}

/* A FILE_READ job cancelled while it counts is signalled; once it leaves the cap, with nothing queued, its place is
 * given back, and its wait on an empty pipe sees the cancel at once. */
static struct probe_job counted;
static atomic_int cancelled_while_counted;
static void uncap_then_wait(struct blorp_blocking_job *job, int cancel) {
    note_run(job, cancel);
    atomic_store(&((struct probe_job *)job)->started, 1);
    until(&cancelled_while_counted);
    blorp_blocking_uncap(job);
    assert(places_held() == 0);
    int empty[2];
    assert(pipe(empty) == 0);
    struct pollfd waits[2] = {{empty[0], POLLIN, 0}, {cancel, POLLIN, 0}};
    assert(poll(waits, 2, -1) == 1 && waits[1].revents != 0);
    close(empty[0]);
    close(empty[1]);
    atomic_store(&((struct probe_job *)job)->cancelled, 1);
}
/* A FILE_READ job cancelled while it counts, which never leaves the cap, runs to its end, and the next job on its
 * helper finds no cancel. */
static void ignore_cancel(struct blorp_blocking_job *job, int cancel) {
    note_run(job, cancel);
    atomic_store(&((struct probe_job *)job)->started, 1);
    until(&cancelled_while_counted);
}
static struct probe_job after_counted;
static void cancelled_read(struct task *task) {
    submit(task->fiber, &counted, BLORP_JOB_FILE_READ, task->index == 0 ? uncap_then_wait : ignore_cancel);
    assert(await(&counted) == BLORP_BLOCKING_COMPLETED);
    if (task->index == 0) {
        assert(atomic_load(&counted.cancelled));
    } else {
        submit(task->fiber, &after_counted, BLORP_JOB_FILE_READ, note_run);
        assert(await(&after_counted) == BLORP_BLOCKING_COMPLETED && !readable(after_counted.cancel));
    }
}
static void *cancel_counted(void *argument) {
    (void)argument;
    until(&counted.started);
    assert(blorp_blocking_cancel(&counted.job) == BLORP_CANCEL_SIGNALLED);
    atomic_store(&cancelled_while_counted, 1);
    return NULL;
}
static int cancel_counted_read(int uncaps) {
    blorp_blocking_start();
    use_carriers(1);
    spawn(uncaps ? 0 : 1, cancelled_read);
    pthread_t canceller;
    pthread_create(&canceller, NULL, cancel_counted, NULL);
    run_carriers();
    pthread_join(canceller, NULL);
    assert(atomic_load(&helpers_started) == 1);
    return 0;
}

/* An unbounded job and a bounded one, each handed to a new helper held before it takes it: a cancel reaches neither
 * (FIBERS_PLAN.md, "Cancellation"), and each runs to its end. Capped's queued bounded jobs are the other case. */
static struct probe_job handed[2];
static atomic_int handed_count;
static void submit_handed(struct task *task) {
    struct probe_job *const job = &handed[task->index];
    submit(task->fiber, job, task->index == 0 ? BLORP_JOB_UNBOUNDED : BLORP_JOB_BOUNDED, note_run);
    atomic_fetch_add(&handed_count, 1);
    assert(await(job) == BLORP_BLOCKING_COMPLETED && atomic_load(&job->ran));
}
static void *cancel_handed(void *argument) {
    (void)argument;
    while (atomic_load(&handed_count) < 2) sched_yield();
    assert(has(&handed[0].job, BLORP_JOB_UNBOUNDED, BLORP_JOB_HANDED) && has(&handed[1].job, BLORP_JOB_BOUNDED, BLORP_JOB_HANDED));
    assert(blorp_blocking_cancel(&handed[0].job) == BLORP_CANCEL_NOT_REACHED);
    assert(blorp_blocking_cancel(&handed[1].job) == BLORP_CANCEL_NOT_REACHED);
    atomic_store(&hold_helpers, 0);
    return NULL;
}
static int handed_runs(void) {
    blorp_blocking_start();
    atomic_store(&hold_helpers, 1);
    use_carriers(1);
    spawn(0, submit_handed);
    spawn(1, submit_handed);
    pthread_t canceller;
    pthread_create(&canceller, NULL, cancel_handed, NULL);
    run_carriers();
    pthread_join(canceller, NULL);
    assert(atomic_load(&helpers_started) == 2);
    return 0;
}

/* A cancellable job that a cancelled task submits carries the cancel from its submit, and runs with it readable, as a
 * cancelled task's console read must to deliver a buffered line (FIBERS_PLAN.md, decision 6). A cancel that reaches it
 * before its helper takes it does not withdraw it: the cancel walk sets a task's flag before it reaches the task's wait,
 * so the task can see itself cancelled and submit between the two. */
static struct probe_job carried;
static atomic_int carried_submitted;
static void note_cancel_readable(struct blorp_blocking_job *job, int cancel) {
    note_run(job, cancel);
    atomic_store(&((struct probe_job *)job)->cancelled, readable(cancel));
}
static void submit_once_cancelled(struct task *task) {
    submit_as(task->fiber, &carried, BLORP_JOB_CANCELLABLE, note_cancel_readable, /* cancelled */ 1);
    atomic_store(&carried_submitted, 1);
    assert(await(&carried) == BLORP_BLOCKING_COMPLETED && atomic_load(&carried.ran) == 1 && atomic_load(&carried.cancelled));
}
static void *cancel_carried(void *argument) {
    (void)argument;
    until(&carried_submitted);
    assert(has(&carried.job, BLORP_JOB_CANCELLABLE, BLORP_JOB_HANDED));
    assert(blorp_blocking_cancel(&carried.job) == BLORP_CANCEL_NOT_REACHED);
    atomic_store(&hold_helpers, 0);
    return NULL;
}
static int carried_cancel_runs(void) {
    blorp_blocking_start();
    atomic_store(&hold_helpers, 1);
    use_carriers(1);
    spawn(0, submit_once_cancelled);
    pthread_t canceller;
    pthread_create(&canceller, NULL, cancel_carried, NULL);
    run_carriers();
    pthread_join(canceller, NULL);
    return 0;
}

/* ---- retirement ------------------------------------------------------------------ */

/* More helpers than any case starts, so a list that loops counts past it. */
enum { LIST_LIMIT = 4 * TOTAL_JOBS };
/* The idle and retired lists' lengths, read under the pool's lock, and the newest retired struct. */
static struct blorp_helper *list_lengths(int *idle, int *retired) {
    *idle = *retired = 0;
    blorp_kernel_lock(&blorp_blocking_pool.lock);
    for (const struct blorp_helper *at = blorp_blocking_pool.idle; at != NULL && *idle < LIST_LIMIT; at = at->next_idle) (*idle)++;
    for (const struct blorp_helper *at = blorp_blocking_pool.retired; at != NULL && *retired < LIST_LIMIT; at = at->next_idle) (*retired)++;
    struct blorp_helper *const newest = blorp_blocking_pool.retired;
    blorp_kernel_unlock(&blorp_blocking_pool.lock);
    return newest;
}
/* Until `count` helper threads have ended, as retirements end them; the program stops after WATCHDOG_MS. */
static void until_ended(int count) {
    const struct timespec tick = {0, (long)WATCHDOG_TICK_MS * 1000000};
    for (int waited = 0; atomic_load(&helpers_ended) < count; waited += WATCHDOG_TICK_MS) {
        if (waited > WATCHDOG_MS) {
            fprintf(stderr, "%d of %d helpers retired\n", atomic_load(&helpers_ended), count);
            _exit(WATCHDOG_EXIT);
        }
        nanosleep(&tick, NULL);
    }
}
static struct probe_job later;
static void submit_later(struct task *task) {
    submit(task->fiber, &later, BLORP_JOB_UNBOUNDED, note_run);
    assert(await(&later) == BLORP_BLOCKING_COMPLETED);
}
/* After a burst of TOTAL_JOBS helpers, each retires once idle: its thread ends, its cancel pipe is closed and its struct
 * waits on the retired list. A later submit takes the newest retired struct, starts a thread for it and runs. */
static int retires_after_idle(void) {
    static unsigned char before[MAX_DESCRIPTOR];
    (void)opened(before, NULL);
    idle_milliseconds = SHORT_IDLE_MILLISECONDS;
    blorp_blocking_start();
    use_carriers(1);
    for (int index = 0; index < TOTAL_JOBS; index++) spawn(index, submit_unbounded);
    run_carriers();
    until_ended(TOTAL_JOBS);
    int idle, retired, all_private = 1;
    struct blorp_helper *const newest = list_lengths(&idle, &retired);
    assert(idle == 0 && retired == TOTAL_JOBS && opened(before, &all_private) == 0 && all_private);
    spawn(0, submit_later);
    run_carriers();
    assert(atomic_load(&later.ran) == 1 && later.job.helper == newest && atomic_load(&helpers_started) == TOTAL_JOBS + 1);
    until_ended(TOTAL_JOBS + 1);
    (void)list_lengths(&idle, &retired);
    assert(idle == 0 && retired == TOTAL_JOBS && opened(before, &all_private) == 0 && all_private);
    return 0;
}
/* A submit that lands after a helper's idle wait has given up and before the helper takes the pool's lock to retire.
 * It takes the helper from the idle list and hands it the job, so the helper runs it rather than retire. */
static struct probe_job landing_jobs[2];
static void land_at_deadline(struct task *task) {
    submit(task->fiber, &landing_jobs[0], BLORP_JOB_UNBOUNDED, note_run);
    assert(await(&landing_jobs[0]) == BLORP_BLOCKING_COMPLETED);
    until(&retiring);
    submit(task->fiber, &landing_jobs[1], BLORP_JOB_UNBOUNDED, note_run);
    atomic_store(&landed, 1);
    assert(await(&landing_jobs[1]) == BLORP_BLOCKING_COMPLETED);
}
static int submit_races_retirement(void) {
    idle_milliseconds = SHORT_IDLE_MILLISECONDS;
    atomic_store(&landing, 1);
    blorp_blocking_start();
    use_carriers(1);
    spawn(0, land_at_deadline);
    run_carriers();
    until_ended(1);
    int idle, retired;
    (void)list_lengths(&idle, &retired);
    assert(atomic_load(&landing_jobs[0].ran) == 1 && atomic_load(&landing_jobs[1].ran) == 1);
    assert(landing_jobs[1].job.helper == landing_jobs[0].job.helper && atomic_load(&helpers_started) == 1);
    assert(idle == 0 && retired == 1);
    return 0;
}
/* Rounds that each hand a sleeping helper a job and end with its retirement, while the submit's notify, which has moved
 * the helper's epoch, waits to lock its wait's mutex until the helper's thread has ended. The helper's deadline is held
 * until that notify, so it is still idle when the submit chooses it, however late the carrier runs. The struct outlives
 * its thread, so the late notify finds it whole, and each round's first job reuses it. */
enum { NOTIFY_ROUNDS = 3 };
static struct probe_job round_jobs[NOTIFY_ROUNDS][2];
static void notify_after_retirement(struct task *task) {
    struct blorp_helper *kept = NULL;
    for (int round = 0; round < NOTIFY_ROUNDS; round++) {
        struct probe_job *const first = &round_jobs[round][0], *const second = &round_jobs[round][1];
        atomic_store(&holding_deadlines, 1);
        submit(task->fiber, first, BLORP_JOB_UNBOUNDED, note_run);
        assert(await(first) == BLORP_BLOCKING_COMPLETED);
        struct blorp_helper *const helper = first->job.helper;
        assert(kept == NULL || helper == kept);
        kept = helper;
        while (atomic_load(&helper->idle.sleepers) == 0) sched_yield();
        stalled_mutex = &helper->idle.sleep;
        submit(task->fiber, second, BLORP_JOB_UNBOUNDED, note_run);
        assert(await(second) == BLORP_BLOCKING_COMPLETED);
        assert(stalled_mutex == NULL && atomic_load(&helpers_started) == round + 1 &&
               "the second submit did not notify the sleeping helper, so the race was not made");
        assert(atomic_load(&helpers_ended) == round + 1);
    }
}
static int notify_races_retirement(void) {
    idle_milliseconds = SHORT_IDLE_MILLISECONDS;
    blorp_blocking_start();
    use_carriers(1);
    spawn(0, notify_after_retirement);
    run_carriers();
    int idle, retired;
    (void)list_lengths(&idle, &retired);
    assert(atomic_load(&helpers_started) == NOTIFY_ROUNDS && idle == 0 && retired == 1);
    return 0;
}

/* ---- failed starts ---------------------------------------------------------------- */

/* A job that reports a failed start, as a network job does. */
static void submit_reporting(struct blorp_fiber *self, struct probe_job *job) {
    job->job.reports_start_failure = 1;
    submit(self, job, BLORP_JOB_CANCELLABLE, note_run);
}
static struct probe_job unstarted, after_unstarted;
static void cancel_before_failure(void) {
    assert(blorp_blocking_cancel(&cancelled_at_failure->job) == BLORP_CANCEL_WITHDRAWN);
    end_withdrawn(cancelled_at_failure);
}
/* The first job's helper cannot start, so its wait ends as not started, or, when a cancel withdrew it first, as the
 * canceller ended it; the program goes on. Then the injected failure is lifted and a second job runs: on a helper
 * with a thread, which a cancel that made a threadless helper idle would not give it. */
static void start_then_retry(struct task *task) {
    submit_reporting(task->fiber, &unstarted);
    const int64_t outcome = await(&unstarted);
    assert(outcome == (cancelled_at_failure != NULL ? withdrawn_outcome(&unstarted) : BLORP_BLOCKING_NOT_STARTED));
    assert(atomic_load(&unstarted.ran) == 0);
    fail_thread = fail_pipe = fail_calloc = fail_idle_start = 0;
    submit_reporting(task->fiber, &after_unstarted);
    assert(await(&after_unstarted) == BLORP_BLOCKING_COMPLETED);
}
/* No failed start leaves a helper, a descriptor or a thread behind: a helper whose record was made is retired, with its
 * cancel pipe closed, and the second job reuses it. */
static int failed_start(int *failure, int cancelled) {
    static unsigned char before[MAX_DESCRIPTOR];
    (void)opened(before, NULL);
    blorp_blocking_start();
    use_carriers(1);
    *failure = 1;
    if (cancelled) cancelled_at_failure = &unstarted;
    spawn(0, start_then_retry);
    run_carriers();
    int idle, retired, all_private = 1;
    (void)list_lengths(&idle, &retired);
    assert(atomic_load(&after_unstarted.ran) == 1 && atomic_load(&helpers_started) == 1);
    assert(idle == 1 && retired == 0 && opened(before, &all_private) == 2 && all_private);
    return 0;
}
/* A helper's thread runs before its starter settles the start: the starter is held after pthread_create while the
 * helper runs its job, gives it up, and reaches its idle deadline twice. Its retire between them, before the settle,
 * leaves it, since it is on no list. Its second deadline holds until the case sees the settle make it idle; then it
 * retires. */
static struct probe_job early;
static void submit_early(struct task *task) {
    submit(task->fiber, &early, BLORP_JOB_UNBOUNDED, note_run);
    assert(await(&early) == BLORP_BLOCKING_COMPLETED);
    int idle, retired;
    (void)list_lengths(&idle, &retired);
    assert(idle == 1 && retired == 0);
    atomic_store(&holding_deadlines, 0);
}
static int settles_late(void) {
    idle_milliseconds = SHORT_IDLE_MILLISECONDS;
    first_held_deadline = 2;
    atomic_store(&holding_deadlines, 1);
    atomic_store(&hold_starter, 1);
    blorp_blocking_start();
    use_carriers(1);
    spawn(0, submit_early);
    run_carriers();
    until_ended(1);
    int idle, retired;
    (void)list_lengths(&idle, &retired);
    assert(idle == 0 && retired == 1 && atomic_load(&helpers_started) == 1);
    return 0;
}
/* The same under a real limit: with every descriptor below a lowered limit taken, the first job's helper cannot make
 * its cancel pipe. Once the fillers close, the second job runs. Only the soft limit is lowered, so that it can be
 * raised again before the probe returns: the second job's helper holds the descriptors the fillers freed, and a
 * sanitizer's exit check, as LeakSanitizer's on amd64, makes a pipe. The pool raises the limit only when it starts,
 * which is before the probe lowers it. */
enum { SPARE_DESCRIPTORS = 3 };
static int fillers[MAX_DESCRIPTOR], filler_count;
static void limited_then_freed(struct task *task) {
    submit_reporting(task->fiber, &unstarted);
    assert(await(&unstarted) == BLORP_BLOCKING_NOT_STARTED);
    for (int index = 0; index < filler_count; index++) close(fillers[index]);
    submit_reporting(task->fiber, &after_unstarted);
    assert(await(&after_unstarted) == BLORP_BLOCKING_COMPLETED);
}
static int descriptor_limit(void) {
    blorp_blocking_start();
    int highest = STDERR_FILENO;
    for (int descriptor = STDERR_FILENO + 1; descriptor < MAX_DESCRIPTOR; descriptor++)
        if (fcntl(descriptor, F_GETFD) >= 0) highest = descriptor;
    struct rlimit original;
    assert(getrlimit(RLIMIT_NOFILE, &original) == 0);
    const struct rlimit lowered = {(rlim_t)(highest + 1 + SPARE_DESCRIPTORS), original.rlim_max};
    assert(setrlimit(RLIMIT_NOFILE, &lowered) == 0);
    for (int filler; (filler = dup(STDERR_FILENO)) >= 0;) fillers[filler_count++] = filler;
    assert(errno == EMFILE && filler_count >= SPARE_DESCRIPTORS);
    use_carriers(1);
    spawn(0, limited_then_freed);
    run_carriers();
    assert(atomic_load(&after_unstarted.ran) == 1 && atomic_load(&helpers_started) == 1);
    assert(setrlimit(RLIMIT_NOFILE, &original) == 0);
    return 0;
}

/* ---- refusals ------------------------------------------------------------------ */

/* The main thread runs one fiber that submits `refused`, then waits for the program to stop. */
static struct probe_job refused;
static int drain_consumed, uncap_bounded;
static void uncap_self(struct blorp_blocking_job *job, int cancel) {
    note_run(job, cancel);
    blorp_blocking_uncap(job);
}
static void submit_refused(void *argument) {
    struct blorp_fiber *const self = *(struct blorp_fiber **)argument;
    if (uncap_bounded) {
        submit(self, &refused, BLORP_JOB_BOUNDED, uncap_self);
    } else {
        submit(self, &refused, drain_consumed ? BLORP_JOB_CANCELLABLE : BLORP_JOB_UNBOUNDED, drain_consumed ? read_cancel : await_go);
    }
    (void)await(&refused);
}
int main(int argc, char **argv) {
    if (argc < 2) return 2;
    const char *const mode = argv[1];
    const int count = argc == 3 ? atoi(argv[2]) : 1;
    if (strcmp(mode, "starts") == 0) return starts();
    if (strcmp(mode, "never_queued") == 0) return never_queued(count);
    if (strcmp(mode, "capped") == 0) return capped(count);
    if (strcmp(mode, "cancels") == 0) return cancels();
    if (strcmp(mode, "handed_runs") == 0) return handed_runs();
    if (strcmp(mode, "carried_cancel_runs") == 0) return carried_cancel_runs();
    if (strcmp(mode, "withdraw_race") == 0) return race(count, 0);
    if (strcmp(mode, "stale_cancel") == 0) return race(count, 1);
    if (strcmp(mode, "file_read_counts") == 0) return file_reads(0);
    if (strcmp(mode, "uncap_passes_place") == 0) return file_reads(1);
    if (strcmp(mode, "signal_queued_read") == 0) {
        atomic_store(&signalling, 1);
        return file_reads(0);
    }
    if (strcmp(mode, "cancel_before_uncap") == 0) return cancel_counted_read(1);
    if (strcmp(mode, "file_read_ignores_cancel") == 0) return cancel_counted_read(0);
    if (strcmp(mode, "helper_retires_after_idle") == 0) return retires_after_idle();
    if (strcmp(mode, "submit_races_retirement") == 0) return submit_races_retirement();
    if (strcmp(mode, "notify_races_retirement") == 0) return notify_races_retirement();
    if (strcmp(mode, "reported_calloc_fails") == 0) return failed_start(&fail_calloc, 0);
    if (strcmp(mode, "reported_idle_start_fails") == 0) return failed_start(&fail_idle_start, 0);
    if (strcmp(mode, "reported_pipe_fails") == 0) return failed_start(&fail_pipe, 0);
    if (strcmp(mode, "reported_thread_fails") == 0) return failed_start(&fail_thread, 0);
    if (strcmp(mode, "cancel_races_failed_start") == 0) return failed_start(&fail_thread, 1);
    if (strcmp(mode, "reported_descriptor_limit") == 0) return descriptor_limit();
    if (strcmp(mode, "settles_late") == 0) return settles_late();
    /* The rest must stop the program with a message. */
    if (strcmp(mode, "cancel_unsubmitted") == 0) return (int)blorp_blocking_cancel(&refused.job);
    if (strcmp(mode, "thread_fails") == 0) {
        fail_thread = 1;
    } else if (strcmp(mode, "pipe_fails") == 0) {
        fail_pipe = 1;
    } else if (strcmp(mode, "drain_consumed") == 0) {
        drain_consumed = 1;
    } else if (strcmp(mode, "uncap_bounded") == 0) {
        uncap_bounded = 1;
    } else if (strcmp(mode, "ended_elsewhere") != 0 && strcmp(mode, "before_start") != 0) {
        return 2;
    }
    if (strcmp(mode, "before_start") != 0) blorp_blocking_start();
    struct blorp_fiber *fiber;
    fiber = blorp_fiber_create(submit_refused, &fiber);
    assert(blorp_fiber_run(blorp_fiber_thread_context(), fiber) == BLORP_FIBER_STOP_PARKED);
    if (strcmp(mode, "ended_elsewhere") == 0) {
        until(&refused.started);
        assert(blorp_wait_end(fiber, refused.job.generation, withdrawn_outcome(&refused)) == BLORP_WAIT_QUEUE);
        atomic_store(&go, 1);
    }
    if (drain_consumed) {
        until(&refused.started);
        assert(blorp_blocking_cancel(&refused.job) == BLORP_CANCEL_SIGNALLED);
    }
    const struct timespec second = {1, 0};
    for (;;) nanosleep(&second, NULL);
}
