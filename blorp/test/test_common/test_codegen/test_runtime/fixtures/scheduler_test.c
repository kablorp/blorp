/* Native probe of SCHEDULER_RUNTIME and SCHEDULER_POOL_RUNTIME, built with the unmodified production fragments: scopes,
 * spawn and join, the carrier, wakes from helpers and pool work through the inbox, console admission, mixed-block pool
 * offloading, simulate's nested scheduler, timers, choice 6's seeded batches, races and the cancel walk, and the
 * refusals. The suite writes memory_runtime.c, thread_runtime.c, join_runtime.c, fiber_runtime.c,
 * process_helpers_runtime.c, clock_helpers_runtime.c, blocking_runtime.c and scheduler_runtime.c. Each case is the only
 * argument. A case that passes returns the strict leak check's status and prints only its report; a refusal stops the
 * program. */
#define _POSIX_C_SOURCE 200809L
#define _XOPEN_SOURCE 700
#define _DEFAULT_SOURCE
#if defined(__APPLE__)
#define _DARWIN_C_SOURCE
#endif
/* Before the renaming macros below, so that they rewrite the runtime's calls and not these headers' declarations. */
#include <assert.h>
#ifdef NDEBUG
#error the cases keep their work inside assert, so NDEBUG would skip it
#endif
#include <errno.h>
#include <poll.h>
#include <pthread.h>
#include <stdatomic.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <sys/resource.h>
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
#include "join_runtime.c"
static int inbox_condition_starts;
static int probe_cond_init(pthread_cond_t *condition, const pthread_condattr_t *attributes);
#define pthread_cond_init probe_cond_init
#include "fiber_runtime.c"
#undef pthread_cond_init
#include "process_helpers_runtime.c"
#include "clock_helpers_runtime.c"
/* While `stall_next_start` is set, the next helper's thread runs its routine only once `start_released` is, so the job
 * the pool handed it stays handed, not yet taken. */
static atomic_int stall_next_start, start_released;
static void *(*stalled_routine)(void *);
static void *stalled_argument;
static void *start_when_released(void *argument) {
    (void)argument;
    while (!atomic_load(&start_released)) sched_yield();
    return stalled_routine(stalled_argument);
}
static int probe_pthread_create(pthread_t *thread, const pthread_attr_t *attributes, void *(*routine)(void *),
                                void *argument) {
    if (!atomic_exchange(&stall_next_start, 0)) return pthread_create(thread, attributes, routine, argument);
    stalled_routine = routine;
    stalled_argument = argument;
    return pthread_create(thread, attributes, start_when_released, NULL);
}
#define pthread_create probe_pthread_create
#include "blocking_runtime.c"
#undef pthread_create
/* A job's state, read under the pool's lock, under which its helper writes it. */
static enum blorp_job_state state_of(const struct blorp_blocking_job *job) {
    blorp_kernel_lock(&blorp_blocking_pool.lock);
    const enum blorp_job_state state = job->state;
    blorp_kernel_unlock(&blorp_blocking_pool.lock);
    return state;
}
/* The scheduler submits through this. A job whose run is ended_at_submit completes at once, on the submitting fiber,
 * so its park finds its wait ended; it never reaches the pool, so it carries no cancel. The job retires_at_submit
 * names retires before its submit returns, the latest its fiber can go on, so only the submit can carry it a cancel. */
static void ended_at_submit(struct blorp_blocking_job *job, int cancel) {
    (void)job;
    (void)cancel;
}
static const struct blorp_blocking_job *retires_at_submit;
static void probe_submit(struct blorp_blocking_job *job, int cancelled) {
    if (job->run != ended_at_submit) {
        blorp_blocking_submit(job, cancelled);
        while (job == retires_at_submit && state_of(job) != BLORP_JOB_RETIRED) sched_yield();
        return;
    }
    job->run(job, -1);
    assert(blorp_wait_end(job->waiter, job->generation, BLORP_BLOCKING_COMPLETED) == BLORP_WAIT_WOKEN);
}
#define blorp_blocking_submit probe_submit
#include "scheduler_runtime.c"
/* The inbox starts before its first fiber can submit a helper, on either scheduler kind, and is never reinitialized. */
static int probe_cond_init(pthread_cond_t *condition, const pthread_condattr_t *attributes) {
    if (condition == &blorp_inbox.idle.wake) {
        inbox_condition_starts++;
#if !defined(__APPLE__)
        clockid_t clock;
        assert(attributes != NULL && pthread_condattr_getclock(attributes, &clock) == 0);
        assert(clock == CLOCK_MONOTONIC);
#endif
    }
    return pthread_cond_init(condition, attributes);
}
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

/* The order things ran in: each notes the next step. */
static atomic_int step;
static int next_step(void) { return atomic_fetch_add(&step, 1) + 1; }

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
    blorp_kernel_lock(&blorp_tree_lock);
    const size_t active = scope.children;
    blorp_kernel_unlock(&blorp_tree_lock);
    if (blorp_task_running_get() == NULL) assert(active == SPAWNED);
    else assert(active <= SPAWNED);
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
    assert(blorp_scheduler.live == 0 && blorp_scheduler.ready.head == NULL);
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
    setenv("BLORP_THREADS", "1", 1);
    struct blorp_task task;
    run_in_scope(&task, join_finishers, NULL);
    assert(task.fiber == NULL && blorp_scheduler.live == 0);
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
    assert(blorp_scheduler.jobs == 0 && blorp_scheduler.live == 0);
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
        blorp_task_run_console_read(&self->task, &self->job);
        assert(blorp_admission.holder != &self->task);
    }
}
static int admission_order(void) {
    setenv("BLORP_THREADS", "1", 1);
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
    int at; /* its step once its job's wait returned */
};
static struct user users[4]; /* the fourth only under a second simulate */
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
    blorp_task_run_console_read(&self->task, &self->job);
    self->at = next_step();
    /* The third user left the queue, admitted, when the second's park yielded. */
    if (self->index == 1) {
        blorp_kernel_lock(&blorp_admission.lock);
        const int cleared = atomic_load(&blorp_admission.holder) != &self->task && blorp_admission.waiting.head == NULL;
        blorp_kernel_unlock(&blorp_admission.lock);
        assert(cleared);
    }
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
    setenv("BLORP_THREADS", "1", 1);
    run_users(user_entry);
    assert(blorp_admission.holder == NULL && blorp_admission.waiting.head == NULL);
    return blorp_memory_finish(0);
}

/* ---- inline beside at one thread --------------------------------------------------------------- */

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
struct started_beside_arg {
    struct blorp_scope *scope;
    struct starter *starters;
};
static void started_beside(void *argument) {
    const struct started_beside_arg *const arg = argument;
    assert(reached == STARTED && arg->scope->children == STARTED);
    assert(arg->starters[STARTED - 1].task.fiber == NULL);
    set_released(1);
}
static void block_with_beside(void *argument) {
    (void)argument;
    struct starter starters[STARTED];
    struct blorp_pool_task beside;
    reached = 0;
    set_released(0);
    struct blorp_scope scope;
    blorp_scope_open(&scope);
    for (int index = 0; index < STARTED; index++) {
        starters[index].index = index;
        blorp_scope_start(&scope, &starters[index].task, starter_entry, &starters[index]);
    }
    struct started_beside_arg arg = {.scope = &scope, .starters = starters};
    blorp_scope_start_pool(&scope, &beside, started_beside, NULL, &arg);
    blorp_scope_wait(&scope);
}
static int started_first(void) {
    setenv("BLORP_THREADS", "1", 1);
    blorp_blocking_start();
    alarm(ALARM_SECONDS);
    block_with_beside(NULL);
    struct blorp_task task;
    run_in_scope(&task, block_with_beside, NULL);
    assert(blorp_scheduler.live == 0 && blorp_scheduler.jobs == 0);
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
    setenv("BLORP_THREADS", "1", 1);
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
        (void)blorp_wait_end(users[1].task.fiber, users[1].task.generation, 0);
        set_released(1);
        return;
    }
    self->job = (struct blorp_blocking_job){.run = held_until_released, .kind = BLORP_JOB_CANCELLABLE};
    blorp_task_run_console_read(&self->task, &self->job);
}

/* ---- simulate (S4, design A) ------------------------------------------------------------------- */

/* A simulated task: it runs as itself, on a scheduler other than the real one, notes its step and its scheduler, and
 * allocates a result that its opener releases. */
struct simulated {
    struct blorp_task task;
    int at;
    const struct blorp_scheduler *scheduler; /* compared, never read through */
    int64_t *result;
};
static void simulated_entry(void *argument) {
    struct simulated *const self = argument;
    assert(blorp_task_current() == &self->task && self->task.scope->scheduler != &blorp_scheduler);
    assert(blorp_simulation_depth_get() >= 1);
    self->scheduler = self->task.scope->scheduler;
    self->at = next_step();
    self->result = blorp_memory_allocate(sizeof *self->result);
    assert(self->result != NULL);
    *self->result = self->at;
}
/* A simulated body: COUNT tasks in one scope, whose results it releases. */
struct simulated_block {
    struct simulated *tasks;
    int count;
};
static void run_block(void *argument) {
    const struct simulated_block *const block = argument;
    assert(blorp_task_current() != NULL);
    struct blorp_scope scope;
    blorp_scope_open(&scope);
    for (int index = 0; index < block->count; index++)
        blorp_scope_start(&scope, &block->tasks[index].task, simulated_entry, &block->tasks[index]);
    blorp_scope_wait(&scope);
    for (int index = 0; index < block->count; index++) {
        assert(block->tasks[index].task.fiber == NULL);
        blorp_memory_release(block->tasks[index].result);
    }
}
/* An outer task that notes its step; with a body, it first calls simulate with it. */
struct outer {
    struct blorp_task task;
    void (*body)(void *argument);
    void *argument;
    int at;
};
static void outer_entry(void *argument) {
    struct outer *const self = argument;
    if (self->body != NULL) {
        blorp_simulate(0, self->body, self->argument);
        assert(blorp_task_current() == &self->task);
    }
    self->at = next_step();
}
/* The outer tasks, started in order in one outermost scope that main waits on. */
static void run_outer(struct outer *outers, int count) {
    struct blorp_scope scope;
    blorp_scope_open(&scope);
    for (int index = 0; index < count; index++) blorp_scope_start(&scope, &outers[index].task, outer_entry, &outers[index]);
    blorp_scope_wait(&scope);
}
static int all_idle(void) {
    return blorp_task_current() == NULL && atomic_load(&blorp_fibers_live) == 0 && atomic_load(&blorp_scheduler.live) == 0 &&
           blorp_scheduler.ready.head == NULL && blorp_scheduler.batch.count == 0 &&
           blorp_scheduler.pending_inbox.head == NULL && atomic_load(&blorp_scheduler.jobs) == 0 &&
           blorp_scheduler.timers.count == 0 && blorp_simulation_depth_get() == 0;
}
static int array_holds(const struct blorp_turn_array *array, const struct blorp_task *task) {
    for (size_t index = 0; index < array->count; index++)
        if (array->items[index] == &task->turn) return 1;
    return 0;
}
static int pending_inbox_holds(struct blorp_scheduler *scheduler, const struct blorp_task *task) {
    int found = 0;
    blorp_kernel_lock(&blorp_inbox.lock);
    for (const struct blorp_task *item = scheduler->pending_inbox.head; item != NULL; item = item->next) {
        if (item == task) {
            found = 1;
            break;
        }
    }
    blorp_kernel_unlock(&blorp_inbox.lock);
    return found;
}
static struct blorp_task *admission_waiting_head(void) {
    blorp_kernel_lock(&blorp_admission.lock);
    struct blorp_task *const head = blorp_admission.waiting.head;
    blorp_kernel_unlock(&blorp_admission.lock);
    return head;
}
static int admission_waiting_pair(const struct blorp_task *first) {
    blorp_kernel_lock(&blorp_admission.lock);
    const int ok = blorp_admission.waiting.head == first && blorp_admission.waiting.head->next != NULL;
    blorp_kernel_unlock(&blorp_admission.lock);
    return ok;
}
static enum blorp_task_wait task_wait_of(const struct blorp_task *task) {
    blorp_task_lock(task);
    const enum blorp_task_wait wait = task->wait;
    blorp_task_unlock(task);
    return wait;
}

/* main calls simulate, whose body starts three tasks: each runs once, in order, on the simulated scheduler, and main
 * is off a fiber, with nothing live, once it returns. */
static int simulate_off_fiber(void) {
    struct simulated three[3];
    struct simulated_block block = {three, 3};
    blorp_simulate(0, run_block, &block);
    for (int index = 0; index < 3; index++) assert(three[index].at == index + 1 && three[index].scheduler == three[0].scheduler);
    assert(all_idle());
    return blorp_memory_finish(0);
}

/* An outer task calls simulate while two other outer tasks are ready: the simulated tasks all run before either. */
static int simulate_on_fiber(void) {
    setenv("BLORP_THREADS", "1", 1);
    struct simulated pair[2];
    struct simulated_block block = {pair, 2};
    struct outer outers[3] = {{.body = run_block, .argument = &block}, {.body = NULL}, {.body = NULL}};
    run_outer(outers, 3);
    assert(pair[0].at == 1 && pair[1].at == 2);
    for (int index = 0; index < 3; index++) assert(outers[index].at > 2);
    assert(all_idle());
    return blorp_memory_finish(0);
}

/* A simulated task calls simulate again: three schedulers, each suspended under the next, and the outer sibling runs
 * only once both nested runs are done. */
static struct simulated innermost;
static int level_one_at;
static const struct blorp_scheduler *level_one_scheduler;
static void level_one(void *argument) {
    (void)argument;
    level_one_scheduler = blorp_task_current()->scope->scheduler;
    struct simulated_block block = {&innermost, 1};
    blorp_simulate(0, run_block, &block);
    assert(blorp_task_current()->scope->scheduler == level_one_scheduler);
    level_one_at = next_step();
}
static int simulate_nested_twice(void) {
    setenv("BLORP_THREADS", "1", 1);
    struct outer outers[2] = {{.body = level_one}, {.body = NULL}};
    run_outer(outers, 2);
    assert(innermost.at == 1 && level_one_at == 2 && outers[0].at > 2 && outers[1].at > 2);
    assert(innermost.scheduler != level_one_scheduler && level_one_scheduler != &blorp_scheduler &&
           innermost.scheduler != &blorp_scheduler);
    assert(all_idle());
    return blorp_memory_finish(0);
}

/* An outer task's job completes while the nested loop runs. The simulated task yields, pass after pass of the nested
 * loop, until the completion has been routed to the outer scheduler's batch; the outer task runs only once the nested
 * run is done, and is not lost, or the outer carrier idles until the alarm. */
static atomic_int nested_running;
struct outer_waiter {
    struct blorp_blocking_job job; /* first, so that the job's run finds its waiter */
    void (*run)(struct blorp_blocking_job *job, int cancel);
    struct blorp_task task;
    int at;
};
static struct outer_waiter waiter;
static int seen_routed_at;
static void await_nested(struct blorp_blocking_job *job, int cancel) {
    (void)job;
    (void)cancel;
    while (!atomic_load(&nested_running)) sched_yield();
}
static void outer_waiter_entry(void *argument) {
    struct outer_waiter *const self = argument;
    self->job.run = self->run;
    self->job.kind = BLORP_JOB_UNBOUNDED;
    blorp_task_run_job(&self->task, &self->job);
    self->at = next_step();
}
static void wait_for_outer_completion(void *argument) {
    (void)argument;
    struct blorp_task *const self = blorp_task_current();
    atomic_store(&nested_running, 1);
    while (!pending_inbox_holds(&blorp_scheduler, &waiter.task)) {
        assert(blorp_wait_end(self->fiber, blorp_wait_arm(self->fiber), 0) == BLORP_WAIT_WOKEN);
        blorp_fiber_park(self->fiber);
    }
    assert(waiter.at == 0 && atomic_load(&blorp_scheduler.jobs) == 1 && atomic_load(&self->scope->scheduler->jobs) == 0);
    seen_routed_at = next_step();
}
static int outer_job_during_simulate(void) {
    setenv("BLORP_THREADS", "1", 1);
    struct outer caller = {.body = wait_for_outer_completion};
    alarm(ALARM_SECONDS);
    blorp_blocking_start();
    waiter.run = await_nested;
    struct blorp_scope scope;
    blorp_scope_open(&scope);
    blorp_scope_start(&scope, &waiter.task, outer_waiter_entry, &waiter);
    blorp_scope_start(&scope, &caller.task, outer_entry, &caller);
    blorp_scope_wait(&scope);
    assert(seen_routed_at == 1 && waiter.at > 1 && caller.at > 1);
    assert(all_idle());
    return blorp_memory_finish(0);
}

/* A simulated task runs a job that takes a while: the nested loop idles for it, counting its own scheduler's job, and
 * the outer sibling runs only after it. */
enum { NESTED_JOB_MS = 20 };
static pthread_t job_thread;
static int nested_job_at;
static void slow_job(struct blorp_blocking_job *job, int cancel) {
    (void)job;
    (void)cancel;
    job_thread = pthread_self();
    const struct timespec pause = {0, (long)NESTED_JOB_MS * 1000000};
    nanosleep(&pause, NULL);
}
static void run_nested_job(void *argument) {
    (void)argument;
    struct blorp_task *const self = blorp_task_current();
    struct blorp_blocking_job job = {.run = slow_job, .kind = BLORP_JOB_UNBOUNDED};
    blorp_task_run_job(self, &job);
    assert(!pthread_equal(job_thread, pthread_self()) && self->scope->scheduler->jobs == 0 && blorp_scheduler.jobs == 0);
    nested_job_at = next_step();
}
static int nested_job(void) {
    setenv("BLORP_THREADS", "1", 1);
    alarm(ALARM_SECONDS);
    blorp_blocking_start();
    struct outer outers[2] = {{.body = run_nested_job}, {.body = NULL}};
    run_outer(outers, 2);
    assert(nested_job_at == 1 && outers[0].at > 1 && outers[1].at > 1);
    assert(all_idle());
    return blorp_memory_finish(0);
}

/* Console admission under simulate ("Who gets it"): outer user 0's job holds admission until outer user 1 and simulated
 * user 2 both wait for it. Its completion then passes admission to user 2, whose scheduler runs, not to user 1, whose
 * scheduler is suspended; user 1 gets it once simulate returns. Handed to user 1, it would leave user 2 waiting with
 * nothing in flight, and the nested loop would stop. */
static void simulated_user(void *argument) {
    (void)argument;
    users[2].index = 2;
    run_in_scope(&users[2].task, user_entry, &users[2]);
}
/* Outer users 0 and 1, then `caller` running entry(argument), in one outermost scope. */
static void run_outer_users(struct blorp_task *caller, void (*entry)(void *), void *argument) {
    blorp_blocking_start();
    alarm(ALARM_SECONDS);
    struct blorp_scope scope;
    blorp_scope_open(&scope);
    for (int index = 0; index < 2; index++) {
        users[index].index = index;
        blorp_scope_start(&scope, &users[index].task, user_entry, &users[index]);
    }
    blorp_scope_start(&scope, caller, entry, argument);
    blorp_scope_wait(&scope);
}
static int admission_settled(void) {
    assert(blorp_admission.holder == NULL && blorp_admission.waiting.head == NULL && all_idle());
    return blorp_memory_finish(0);
}
static int nested_console_admission(void) {
    setenv("BLORP_THREADS", "1", 1);
    struct outer caller = {.body = simulated_user};
    run_outer_users(&caller.task, outer_entry, &caller);
    assert(users[2].at == 1 && caller.at == 2 && users[1].at > 2);
    return admission_settled();
}

/* An outer holder admitted but not yet resumed gives way to a simulated user, and gets admission back, ahead of every
 * waiter, when simulate returns (decision 2). Without that, simulated user 3 waits on a holder that cannot run until
 * simulate returns, and the nested loop stops: "every fiber waits". */
static void simulated_fourth_user(void *argument) {
    (void)argument;
    users[3].index = 3;
    run_in_scope(&users[3].task, user_entry, &users[3]);
}
static void gives_way_back(struct blorp_task *holder) {
    assert(atomic_load(&blorp_admission.holder) == holder && task_wait_of(holder) == BLORP_TASK_WAIT_READ_ADMISSION);
    blorp_simulate(1, simulated_fourth_user, NULL);
    assert(atomic_load(&blorp_admission.holder) == holder && users[3].task.fiber == NULL);
}
/* The first simulate's return admits outer user 1, which runs only once its scheduler resumes, and the same fiber calls
 * simulate again. */
static void simulate_twice(void *argument) {
    (void)argument;
    blorp_simulate(0, simulated_user, NULL);
    gives_way_back(&users[1].task);
}
static int simulates_in_a_row(void) {
    setenv("BLORP_THREADS", "1", 1);
    struct blorp_task caller;
    run_outer_users(&caller, simulate_twice, NULL);
    assert(users[2].at == 1 && users[3].at == 2 && users[1].at > 2);
    return admission_settled();
}
/* The outer loop's routing admits user 1, queued behind this task, which yields until then and calls simulate. */
static void simulate_once_admitted(void *argument) {
    struct blorp_task *const self = argument;
    pthread_mutex_lock(&arrivals_lock);
    arrivals++;
    pthread_cond_signal(&arrivals_changed);
    pthread_mutex_unlock(&arrivals_lock);
    while (blorp_admission.holder != &users[1].task) blorp_task_sleep(self, 0);
    gives_way_back(&users[1].task);
}
static int admitted_then_simulate(void) {
    setenv("BLORP_THREADS", "1", 1);
    struct blorp_task caller;
    run_outer_users(&caller, simulate_once_admitted, &caller);
    assert(users[3].at == 1 && users[1].at > 1);
    return admission_settled();
}

/* ---- timers ---------------------------------------------------------------------------------- */

enum { MILLISECOND = 1000000 };
static const int64_t SECOND = 1000000000;
/* A sleeper sleeps `duration` on its scheduler's clock, its timer having left the heap when it wakes, then notes its
 * step, its clock's reading, and how many timers its scheduler still holds. */
struct sleeper {
    struct blorp_task task;
    int64_t duration;
    int at;
    int64_t woke; /* its clock's reading as it woke: virtual, or since its block began */
    size_t left;  /* its scheduler's timers as it woke */
};
static int64_t block_began;
static void sleeper_entry(void *argument) {
    struct sleeper *const self = argument;
    const struct blorp_scheduler *const scheduler = self->task.scope->scheduler;
    blorp_task_sleep(&self->task, self->duration);
    assert(!array_holds(&scheduler->timers, &self->task));
    if (!blorp_task_virtual_time(&self->task, &self->woke)) self->woke = blorp_clock_now() - block_began;
    self->left = scheduler->timers.count;
    self->at = next_step();
}
/* A block of sleepers, started in order, and then a task that never sleeps, when it has one. */
struct sleepers {
    struct sleeper *each;
    int count;
    struct outer *awake;
};
static void run_sleepers(void *argument) {
    const struct sleepers *const block = argument;
    block_began = blorp_clock_now();
    struct blorp_scope scope;
    blorp_scope_open(&scope);
    for (int index = 0; index < block->count; index++)
        blorp_scope_start(&scope, &block->each[index].task, sleeper_entry, &block->each[index]);
    if (block->awake != NULL) blorp_scope_start(&scope, &block->awake->task, outer_entry, block->awake);
    blorp_scope_wait(&scope);
}

/* On the real clock: a sleep of 0 arms no timer and yields once, so the task that never sleeps runs before it; the
 * others wake none before its deadline, while the carrier idles until each. A late wake can put two deadlines in one
 * batch, whose order is drawn, so virtual_clock alone checks deadline order. */
static int timers(void) {
    setenv("BLORP_THREADS", "1", 1);
    struct sleeper four[4] = {{.duration = 30 * MILLISECOND}, {.duration = 0}, {.duration = 10 * MILLISECOND}, {.duration = 20 * MILLISECOND}};
    struct outer awake = {.body = NULL};
    struct sleepers block = {four, 4, &awake};
    run_sleepers(&block);
    assert(awake.at == 1 && four[1].at == 2);
    for (int index = 0; index < 4; index++) assert(four[index].woke >= four[index].duration);
    assert(blorp_scheduler.armed == 3 && all_idle());
    return blorp_memory_finish(0);
}

/* Under simulate the clock jumps from deadline to deadline: each sleeper wakes at exactly its duration, the two equal
 * deadlines fire in one batch, and the run takes far less real time than its virtual seconds. */
static int virtual_clock(void) {
    struct sleeper four[4] = {{.duration = 5 * SECOND}, {.duration = SECOND}, {.duration = 3 * SECOND}, {.duration = SECOND}};
    struct sleepers block = {four, 4, NULL};
    const int64_t began = blorp_clock_now();
    blorp_simulate(0, run_sleepers, &block);
    assert(blorp_clock_now() - began < SECOND);
    for (int index = 0; index < 4; index++) assert(four[index].woke == four[index].duration);
    assert(four[1].left == 2 && four[3].left == 2 && four[2].at == 3 && four[0].at == 4 && all_idle());
    return blorp_memory_finish(0);
}

/* A nested simulate's clock starts at zero, and its sleep takes none of its caller's virtual time. */
static int64_t readings[3];
static void read_nested_clock(void *argument) {
    struct blorp_task *const self = blorp_task_current();
    (void)argument;
    assert(blorp_task_virtual_time(self, &readings[0]));
    blorp_task_sleep(self, SECOND);
    assert(blorp_task_virtual_time(self, &readings[1]));
}
static void sleep_then_nest(void *argument) {
    struct blorp_task *const self = blorp_task_current();
    (void)argument;
    blorp_task_sleep(self, 2 * SECOND);
    blorp_simulate(1, read_nested_clock, NULL);
    assert(blorp_task_virtual_time(self, &readings[2]));
}
static int nested_clock(void) {
    blorp_simulate(0, sleep_then_nest, NULL);
    assert(readings[0] == 0 && readings[1] == SECOND && readings[2] == 2 * SECOND && all_idle());
    return blorp_memory_finish(0);
}

/* Choice 6: SEEDS seeds, each run twice, of ORDERED sleepers with one deadline, whose wakes are one batch. A seed always
 * gives one order, and the seeds give more than one. */
enum { SEEDS = 50, ORDERED = 8, ORDER_BITS = 4 };
static uint64_t wake_order(int64_t seed) {
    struct sleeper each[ORDERED];
    for (int index = 0; index < ORDERED; index++) each[index] = (struct sleeper){.duration = SECOND};
    struct sleepers block = {each, ORDERED, NULL};
    step = 0;
    blorp_simulate(seed, run_sleepers, &block);
    uint64_t order = 0;
    for (int index = 0; index < ORDERED; index++) order |= (uint64_t)index << (ORDER_BITS * (each[index].at - 1));
    return order;
}
static int seeded_order(void) {
    const uint64_t first = wake_order(0);
    int differ = 0;
    for (int64_t seed = 0; seed < SEEDS; seed++) {
        const uint64_t order = wake_order(seed);
        assert(wake_order(seed) == order);
        differ |= order != first;
    }
    assert(differ && all_idle());
    return blorp_memory_finish(0);
}

/* ---- races and cancellation ---------------------------------------------------------------- */

/* A race's branch, as a first: block's: it does its work, notes whether it was cancelled and its clock's reading, then
 * claims the race, which keeps its result only if the claim decides it. */
struct racer {
    struct blorp_task task;
    void (*work)(struct racer *self);
    int64_t duration; /* its sleep, for sleep_for_duration */
    void *argument;   /* its work's own */
    int cancelled;    /* cancelled() once its work returned */
    int64_t ended;    /* its clock's reading then: virtual under simulate */
    int won;          /* its claim's result */
    ptrdiff_t index;  /* its index in its race, which emit passes to the claim */
};
static void racer_entry(void *argument) {
    struct racer *const self = argument;
    self->work(self);
    self->cancelled = blorp_task_cancelled();
    if (!blorp_task_virtual_time(&self->task, &self->ended)) self->ended = -1;
    self->won = blorp_race_claim(&self->task, self->index);
}
static void sleep_for_duration(struct racer *self) { blorp_task_sleep(&self->task, self->duration); }
/* Seconds of a sleep that a cancel always ends first, so no case waits it out. */
enum { LONG_SLEEP = 10 };
static void finish_at_once(struct racer *self) { (void)self; }
/* A race of `count` racers, started in order, with `timeout` or none; and its winner or BLORP_RACE_TIMEOUT. Under
 * simulate its body notes its clock's reading once the race's wait returned, and its scheduler's timers then. */
struct race_run {
    struct racer *racers;
    int count;
    const int64_t *timeout;
    ptrdiff_t result;
    int64_t ended;
    size_t timers_left;
};
static void run_race(void *argument) {
    struct race_run *const run = argument;
    struct blorp_race race;
    blorp_race_open(&race, run->timeout);
    for (int index = 0; index < run->count; index++) {
        run->racers[index].index = index;
        blorp_scope_start(&race.scope, &run->racers[index].task, racer_entry, &run->racers[index]);
    }
    run->result = blorp_race_wait(&race);
    run->timers_left = race.scope.scheduler->timers.count;
    struct blorp_task *const self = blorp_task_current();
    if (self == NULL || !blorp_task_virtual_time(self, &run->ended)) run->ended = -1;
}

/* A 1 s deadline against a 2 s sleep: Timeout at virtual 1 s, and the sleep ends early, cancelled. */
static int deadline_wins(void) {
    alarm(ALARM_SECONDS);
    const int64_t timeout = SECOND;
    struct racer sleeper = {.work = sleep_for_duration, .duration = 2 * SECOND};
    struct race_run run = {.racers = &sleeper, .count = 1, .timeout = &timeout};
    blorp_simulate(0, run_race, &run);
    assert(run.result == BLORP_RACE_TIMEOUT && run.ended == SECOND && run.timers_left == 0);
    assert(sleeper.ended == SECOND && sleeper.cancelled && !sleeper.won && all_idle());
    return blorp_memory_finish(0);
}

/* The first branch to finish wins, by its index among the starts, the second here; the other's sleep and the deadline
 * leave the heap, so the wait returns at virtual 1 s. Without a deadline, the same. */
static int branch_wins(void) {
    alarm(ALARM_SECONDS);
    const int64_t timeout = 2 * SECOND;
    for (int timed = 0; timed < 2; timed++) {
        struct racer two[2] = {{.work = sleep_for_duration, .duration = 3 * SECOND},
                               {.work = sleep_for_duration, .duration = SECOND}};
        struct race_run run = {.racers = two, .count = 2, .timeout = timed ? &timeout : NULL};
        blorp_simulate(0, run_race, &run);
        assert(run.result == 1 && run.ended == SECOND && run.timers_left == 0);
        assert(two[1].won && !two[1].task.cancelled && !two[0].won && two[0].cancelled && two[0].ended == SECOND);
    }
    assert(all_idle());
    return blorp_memory_finish(0);
}

/* A deadline of 0 or less has come already, but fires only in the next pass, after the branches ready before it: one
 * that finishes without waiting wins, and one that yields once gives Timeout. On the real scheduler, off a fiber. */
static void yield_once(struct racer *self) { blorp_task_sleep(&self->task, 0); }
static int zero_deadline(void) {
    setenv("BLORP_THREADS", "1", 1);
    alarm(ALARM_SECONDS);
    const int64_t timeouts[] = {0, -SECOND};
    for (int index = 0; index < 2; index++) {
        struct racer at_once = {.work = finish_at_once};
        struct race_run run = {.racers = &at_once, .count = 1, .timeout = &timeouts[index]};
        run_race(&run);
        assert(run.result == 0 && at_once.won && run.timers_left == 0);
        struct racer yielding = {.work = yield_once};
        run = (struct race_run){.racers = &yielding, .count = 1, .timeout = &timeouts[index]};
        run_race(&run);
        assert(run.result == BLORP_RACE_TIMEOUT && !yielding.won && yielding.cancelled);
    }
    assert(all_idle());
    return blorp_memory_finish(0);
}

/* A race that a branch has decided keeps its winner when a cancel from above reaches it before its wait returns. The
 * outer race's second branch claims once the inner race is decided, while the inner race's loser still runs. */
static struct blorp_race *inner_race;
static void run_inner_race(struct racer *self) {
    struct racer two[2] = {{.work = finish_at_once},
                           {.work = sleep_for_duration, .duration = LONG_SLEEP * SECOND, .index = 1}};
    struct blorp_race race;
    blorp_race_open(&race, NULL);
    inner_race = &race;
    for (int index = 0; index < 2; index++) blorp_scope_start(&race.scope, &two[index].task, racer_entry, &two[index]);
    *(ptrdiff_t *)self->argument = blorp_race_wait(&race);
    inner_race = NULL;
    assert(two[0].won && !two[1].won && two[1].cancelled);
}
static void claim_once_inner_decided(struct racer *self) {
    while (inner_race == NULL || inner_race->winner == BLORP_RACE_UNDECIDED) blorp_task_sleep(&self->task, 0);
    assert(inner_race->scope.children != 0);
}
static int winner_kept_when_cancelled(void) {
    setenv("BLORP_THREADS", "1", 1);
    alarm(ALARM_SECONDS);
    ptrdiff_t inner = BLORP_RACE_UNDECIDED;
    struct racer two[2] = {{.work = run_inner_race, .argument = &inner}, {.work = claim_once_inner_decided}};
    struct race_run run = {.racers = two, .count = 2};
    run_race(&run);
    assert(run.result == 1 && inner == 0 && two[0].cancelled && !two[0].won && all_idle());
    return blorp_memory_finish(0);
}

/* A race with no deadline, cancelled from above while its branches sleep, gives Timeout, and their sleeps end. */
static void race_sleepers(struct racer *self) {
    struct racer two[2] = {{.work = sleep_for_duration, .duration = LONG_SLEEP * SECOND},
                           {.work = sleep_for_duration, .duration = LONG_SLEEP * SECOND}};
    struct race_run run = {.racers = two, .count = 2};
    run_race(&run);
    *(ptrdiff_t *)self->argument = run.result;
    for (int index = 0; index < 2; index++) assert(two[index].cancelled && two[index].ended == SECOND && !two[index].won);
}
static int cancelled_without_deadline(void) {
    alarm(ALARM_SECONDS);
    ptrdiff_t inner = BLORP_RACE_UNDECIDED;
    struct racer two[2] = {{.work = race_sleepers, .argument = &inner}, {.work = sleep_for_duration, .duration = SECOND}};
    struct race_run run = {.racers = two, .count = 2};
    blorp_simulate(0, run_race, &run);
    assert(run.result == 1 && inner == BLORP_RACE_TIMEOUT && run.ended == SECOND && all_idle());
    return blorp_memory_finish(0);
}

/* A nest of blocks `below` levels deep: each level's block starts the next level and, `with_sleeper`, a sleeper beside
 * it; the bottom level sleeps. Each notes its step once its block's wait has returned, which must be after every child
 * of its block noted its own: a walk that ended a join would let a level go on while its children ran. */
struct nest {
    struct blorp_task task;
    int below;
    int with_sleeper;
    int at;
    int cancelled;
};
static void nest_entry(void *argument) {
    struct nest *const self = argument;
    if (self->below == 0) {
        blorp_task_sleep(&self->task, LONG_SLEEP * SECOND);
    } else {
        struct nest inner[2] = {{.below = self->below - 1, .with_sleeper = self->with_sleeper}, {.below = 0}};
        const int started = self->with_sleeper ? 2 : 1;
        struct blorp_scope scope;
        blorp_scope_open(&scope);
        for (int index = 0; index < started; index++)
            blorp_scope_start(&scope, &inner[index].task, nest_entry, &inner[index]);
        blorp_scope_wait(&scope);
        for (int index = 0; index < started; index++) assert(inner[index].at != 0 && inner[index].cancelled);
    }
    self->cancelled = blorp_task_cancelled();
    self->at = next_step();
}
static void run_nest(struct racer *self) { nest_entry(self->argument); }
/* A race decided at virtual 1 s while its loser waits on the join of a nest `below` deep: every sleeper ends early. */
static void race_nest(int below, int with_sleeper) {
    struct nest top = {.below = below, .with_sleeper = with_sleeper};
    struct racer two[2] = {{.work = run_nest, .argument = &top}, {.work = sleep_for_duration, .duration = SECOND}};
    struct race_run run = {.racers = two, .count = 2};
    blorp_simulate(0, run_race, &run);
    assert(run.result == 1 && run.ended == SECOND && top.cancelled && two[0].ended == SECOND);
}
static int nested_cancel(void) {
    alarm(ALARM_SECONDS);
    race_nest(3, 1);
    assert(all_idle());
    return blorp_memory_finish(0);
}

/* The walk over DEEP nested scopes, each opened by a task of the scope above, on a fiber's stack of DEEP_STACK_BYTES,
 * ASan's smallest, or PTHREAD_STACK_MIN where that is larger, as on arm64 Linux: a walk that recursed would overflow
 * it. Each level holds a live fiber, which costs memory, so DEEP is near the least at which a recursive walk overflows,
 * with a clear margin, in at least one of each compiler's builds (FIBERS_PLAN.md, "5e1 results"). */
enum { DEEP = 2500, DEEP_STACK_BYTES = 64 * 1024 };
static int deep_nesting(void) {
    alarm(ALARM_SECONDS);
    /* The first fiber's start reads the limit for every fiber; the main thread's own stack gets its limit back. */
    struct rlimit limit;
    assert(getrlimit(RLIMIT_STACK, &limit) == 0);
    const rlim_t main_limit = limit.rlim_cur;
    limit.rlim_cur = DEEP_STACK_BYTES;
    assert(setrlimit(RLIMIT_STACK, &limit) == 0);
    struct blorp_task first;
    run_in_scope(&first, nothing, NULL);
    limit.rlim_cur = main_limit;
    assert(setrlimit(RLIMIT_STACK, &limit) == 0);
    assert(blorp_fiber_mapping_bytes - BLORP_THREAD_GUARD_BYTES < blorp_thread_stack_bytes());
    race_nest(DEEP, 0);
    assert(all_idle());
    return blorp_memory_finish(0);
}

/* In a cancelled task: a task started reads cancelled, and its sleep returns at once; a race opened is decided at once
 * as Timeout, arms no deadline, and its branch starts cancelled. Off a fiber, nothing reads cancelled. */
static void start_once_cancelled(struct racer *self) {
    blorp_task_sleep(&self->task, LONG_SLEEP * SECOND);
    struct nest sleeper = {.below = 0};
    struct blorp_scope scope;
    blorp_scope_open(&scope);
    blorp_scope_start(&scope, &sleeper.task, nest_entry, &sleeper);
    blorp_scope_wait(&scope);
    assert(sleeper.cancelled);
    const int64_t timeout = 5 * SECOND;
    struct racer branch = {.work = sleep_for_duration, .duration = SECOND};
    struct race_run run = {.racers = &branch, .count = 1, .timeout = &timeout};
    run_race(&run);
    assert(run.result == BLORP_RACE_TIMEOUT && branch.cancelled && !branch.won && run.ended == SECOND);
}
static int started_cancelled(void) {
    alarm(ALARM_SECONDS);
    struct racer two[2] = {{.work = start_once_cancelled}, {.work = sleep_for_duration, .duration = SECOND}};
    struct race_run run = {.racers = two, .count = 2};
    blorp_simulate(0, run_race, &run);
    assert(run.result == 1 && two[0].ended == SECOND && two[0].cancelled && all_idle() && !blorp_task_cancelled());
    return blorp_memory_finish(0);
}

/* Choice 6 for races: a deadline and a branch both at virtual 1 s fire in one batch, whose drawn order decides. One
 * seed always gives one outcome, and SEEDS seeds give both. */
static ptrdiff_t tie(int64_t seed) {
    const int64_t timeout = SECOND;
    struct racer sleeper = {.work = sleep_for_duration, .duration = SECOND};
    struct race_run run = {.racers = &sleeper, .count = 1, .timeout = &timeout};
    blorp_simulate(seed, run_race, &run);
    assert(run.ended == SECOND && sleeper.ended == SECOND && sleeper.won == (run.result == 0));
    return run.result;
}
static int ties(void) {
    alarm(ALARM_SECONDS);
    int timeouts = 0, wins = 0;
    for (int64_t seed = 0; seed < SEEDS; seed++) {
        const ptrdiff_t result = tie(seed);
        assert(tie(seed) == result && (result == 0 || result == BLORP_RACE_TIMEOUT));
        if (result == 0) wins++;
        else timeouts++;
    }
    assert(wins > 0 && timeouts > 0 && all_idle());
    return blorp_memory_finish(0);
}

/* The plan's ticker (CONCURRENCY_PLAN.md, "Cancellation"), as C, under a 3.5 s deadline: it ticks at 1, 2 and 3 s,
 * its fourth sleep is cut at 3.5 s, and the loop then ends. Its print follows each sleep, the cut one too. */
enum { TICKS = 4 };
static void tick_until_cancelled(struct racer *self) {
    int64_t *const printed = self->argument;
    int count = 0;
    while (!blorp_task_cancelled()) {
        blorp_task_sleep(&self->task, SECOND);
        assert(count < TICKS && blorp_task_virtual_time(&self->task, &printed[count]));
        count++;
    }
    assert(count == TICKS);
}
static int ticker(void) {
    alarm(ALARM_SECONDS);
    int64_t printed[TICKS] = {0};
    const int64_t timeout = 3 * SECOND + SECOND / 2;
    struct racer ticking = {.work = tick_until_cancelled, .argument = printed};
    struct race_run run = {.racers = &ticking, .count = 1, .timeout = &timeout};
    blorp_simulate(0, run_race, &run);
    for (int index = 0; index < TICKS - 1; index++) assert(printed[index] == (index + 1) * SECOND);
    assert(printed[TICKS - 1] == timeout && run.result == BLORP_RACE_TIMEOUT && run.ended == timeout && all_idle());
    return blorp_memory_finish(0);
}

/* simulate from a cancelled task opens its root cancelled: its body reads cancelled, and its sleep takes no time. */
static void read_cancel_in_simulate(void *argument) {
    struct blorp_task *const self = blorp_task_current();
    int64_t woke = -1;
    blorp_task_sleep(self, LONG_SLEEP * SECOND);
    assert(blorp_task_virtual_time(self, &woke) && woke == 0);
    *(int *)argument = blorp_task_cancelled();
}
static void simulate_once_cancelled(struct racer *self) {
    blorp_task_sleep(&self->task, 0);
    assert(blorp_task_cancelled());
    blorp_simulate(0, read_cancel_in_simulate, self->argument);
}
static int simulate_cancelled(void) {
    setenv("BLORP_THREADS", "1", 1);
    alarm(ALARM_SECONDS);
    int body_cancelled = 0;
    struct racer two[2] = {{.work = simulate_once_cancelled, .argument = &body_cancelled}, {.work = finish_at_once}};
    struct race_run run = {.racers = two, .count = 2};
    run_race(&run);
    assert(run.result == 1 && body_cancelled && all_idle());
    return blorp_memory_finish(0);
}

/* A cancel signals a running cancellable job, which ends, and leaves an unbounded job its helper has not taken yet to
 * run, and return its result: the walk withdraws only cancellable and file-read jobs (FIBERS_PLAN.md, "Cancellation").
 * The walk visits a scope's tasks newest first, so it meets the handed job before it signals the read, whose end lets
 * the stalled helper start. */
static atomic_int read_started;
static void read_until_cancelled(struct blorp_blocking_job *job, int cancel) {
    (void)job;
    atomic_store(&read_started, 1);
    struct pollfd watched = {.fd = cancel, .events = POLLIN};
    while (poll(&watched, 1, -1) < 0 && errno == EINTR) {}
    atomic_store(&start_released, 1);
}
struct produced {
    struct blorp_blocking_job job; /* first, so that the job's run finds its record */
    int64_t value;
};
enum { PRODUCED = 42 };
static void produce(struct blorp_blocking_job *job, int cancel) {
    (void)cancel;
    ((struct produced *)job)->value = PRODUCED;
}
static void read_cancellably(struct racer *self) {
    struct blorp_blocking_job job = {.run = read_until_cancelled, .kind = BLORP_JOB_CANCELLABLE};
    assert(blorp_task_run_job(&self->task, &job) == BLORP_BLOCKING_COMPLETED);
}
static struct produced *handed;
static void produce_on_stalled_helper(struct racer *self) {
    struct produced produced = {.job = {.run = produce, .kind = BLORP_JOB_UNBOUNDED}};
    handed = &produced;
    atomic_store(&stall_next_start, 1);
    assert(blorp_task_run_job(&self->task, &produced.job) == BLORP_BLOCKING_COMPLETED && produced.value == PRODUCED);
    handed = NULL;
}
static void claim_once_reading(struct racer *self) {
    (void)self;
    while (!atomic_load(&read_started)) sched_yield();
    assert(state_of(&handed->job) == BLORP_JOB_HANDED);
}
static int signal_not_withdraw(void) {
    setenv("BLORP_THREADS", "1", 1);
    alarm(ALARM_SECONDS);
    blorp_blocking_start();
    struct racer three[3] = {{.work = read_cancellably}, {.work = produce_on_stalled_helper}, {.work = claim_once_reading}};
    struct race_run run = {.racers = three, .count = 3};
    run_race(&run);
    assert(run.result == 2 && three[0].cancelled && three[1].cancelled && all_idle());
    return blorp_memory_finish(0);
}

/* A cancel that reaches a cancellable job handed to a helper that has not taken it withdraws it: its wait ends with
 * BLORP_BLOCKING_CANCELLED and its run never executes. The helper's thread is released after the claim so it exits cleanly. */
static atomic_int cancel_seen_at_start;
static void note_cancel_at_start(struct blorp_blocking_job *job, int cancel) {
    (void)job;
    struct pollfd watched = {.fd = cancel, .events = POLLIN};
    atomic_store(&cancel_seen_at_start, poll(&watched, 1, 0) == 1);
}
static struct blorp_blocking_job *stalled_read;
static void read_on_stalled_helper(struct racer *self) {
    struct blorp_blocking_job job = {.run = note_cancel_at_start, .kind = BLORP_JOB_CANCELLABLE};
    stalled_read = &job;
    atomic_store(&stall_next_start, 1);
    assert(blorp_task_run_job(&self->task, &job) == BLORP_BLOCKING_CANCELLED);
    stalled_read = NULL;
}
static void claim_once_handed(struct racer *self) {
    while (stalled_read == NULL || state_of(stalled_read) != BLORP_JOB_HANDED) blorp_task_sleep(&self->task, 0);
}
static void release_once_claimed(struct racer *self) {
    const struct racer *const claimer = self->argument;
    while (!claimer->won) blorp_task_sleep(&self->task, 0);
    atomic_store(&start_released, 1);
}
static int withdraw_before_take(void) {
    setenv("BLORP_THREADS", "1", 1);
    alarm(ALARM_SECONDS);
    blorp_blocking_start();
    struct racer three[3] = {{.work = read_on_stalled_helper}, {.work = claim_once_handed},
                             {.work = release_once_claimed, .argument = &three[1]}};
    struct race_run run = {.racers = three, .count = 3};
    run_race(&run);
    assert(run.result == 1 && three[0].cancelled && !atomic_load(&cancel_seen_at_start) && all_idle());
    return blorp_memory_finish(0);
}

/* Decision 6: a loser that starts a read once its race is decided starts it with its cancel readable, so a stream ends
 * at the cut rather than hold the race until input comes. A console read, with admission free, does too. */
static void late_read(struct racer *self) {
    struct blorp_blocking_job job = {.run = note_cancel_at_start, .kind = BLORP_JOB_CANCELLABLE};
    const int console = self->argument != NULL;
    retires_at_submit = &job;
    assert((console ? blorp_task_run_console_read : blorp_task_run_job)(&self->task, &job) == BLORP_BLOCKING_COMPLETED);
    retires_at_submit = NULL;
}
static int late_loser(int console) {
    setenv("BLORP_THREADS", "1", 1);
    alarm(ALARM_SECONDS);
    blorp_blocking_start();
    struct racer two[2] = {{.work = finish_at_once}, {.work = late_read, .argument = console ? &two[1] : NULL}};
    struct race_run run = {.racers = two, .count = 2};
    run_race(&run);
    assert(run.result == 0 && two[1].cancelled && atomic_load(&cancel_seen_at_start) && blorp_admission.holder == NULL);
    assert(all_idle());
    return blorp_memory_finish(0);
}

/* Risks, "Admission handed to a cancelled waiter": the holder's job ends, and admission passes to the waiter, in the
 * pass whose claim cancels the waiter. The walk's claim of its admission wait loses, so it keeps admission, and runs
 * its job, cancelled. */
static struct blorp_blocking_job holder_job;
static int holder_done;
static void hold_admission(void *argument) {
    holder_job = (struct blorp_blocking_job){.run = held_until_released, .kind = BLORP_JOB_CANCELLABLE};
    assert(blorp_task_run_console_read(argument, &holder_job) == BLORP_BLOCKING_COMPLETED);
    holder_done = 1;
}
static atomic_int waiter_ran;
static void note_waiter_ran(struct blorp_blocking_job *job, int cancel) {
    (void)job;
    (void)cancel;
    atomic_store(&waiter_ran, 1);
}
static void wait_for_admission(struct racer *self) {
    struct blorp_blocking_job job = {.run = note_waiter_ran, .kind = BLORP_JOB_CANCELLABLE};
    *(int64_t *)self->argument = blorp_task_run_console_read(&self->task, &job);
}
/* Once the waiter waits, releases the holder's job and yields only once its completion is in the inbox, so the next
 * pass routes it, passing admission on, before this claims. */
static void claim_as_admission_passes(struct racer *self) {
    const struct racer *const waiting = self->argument;
    while (admission_waiting_head() != &waiting->task) blorp_task_sleep(&self->task, 0);
    set_released(1);
    for (int queued = 0; !queued; sched_yield()) {
        blorp_kernel_lock(&blorp_inbox.lock);
        queued = blorp_scheduler.pending_inbox.head != NULL;
        blorp_kernel_unlock(&blorp_inbox.lock);
    }
    blorp_task_sleep(&self->task, 0);
}
/* Runs `run`'s race beside a task that holds admission until released. */
static void race_beside_holder(struct race_run *run) {
    struct blorp_task holder, racing;
    struct blorp_scope scope;
    blorp_scope_open(&scope);
    blorp_scope_start(&scope, &holder, hold_admission, &holder);
    blorp_scope_start(&scope, &racing, run_race, run);
    blorp_scope_wait(&scope);
    assert(blorp_admission.holder == NULL && blorp_admission.waiting.head == NULL && all_idle());
}
static int admission_cancel_lost(void) {
    setenv("BLORP_THREADS", "1", 1);
    alarm(ALARM_SECONDS);
    blorp_blocking_start();
    int64_t outcome = -1;
    struct racer two[2] = {{.work = wait_for_admission, .argument = &outcome},
                           {.work = claim_as_admission_passes, .argument = &two[0]}};
    struct race_run run = {.racers = two, .count = 2};
    race_beside_holder(&run);
    assert(run.result == 1 && outcome == BLORP_BLOCKING_COMPLETED && atomic_load(&waiter_ran) && two[0].cancelled);
    return blorp_memory_finish(0);
}

/* A terminal run that waits for admission in a decided race is cancelled at once without running its job. */
static void launch_behind_holder(struct racer *self) {
    struct blorp_blocking_job job = {.run = note_waiter_ran, .kind = BLORP_JOB_CANCELLABLE};
    *(int64_t *)self->argument = blorp_task_run_console_launch(&self->task, &job);
}
static void claim_once_launch_waits(struct racer *self) {
    const struct racer *const waiting = self->argument;
    while (admission_waiting_head() != &waiting->task) blorp_task_sleep(&self->task, 0);
    set_released(1);
}
/* Decision 6: a console read in a cancelled task never waits for admission another task holds. It gets the cancelled
 * reply at once, leaving the console's buffer, and never queues. It releases the holder only once the read returns:
 * the helper that ends the holder's job releases admission at once (blorp_inbox_push), so a read after the release may
 * find admission free and rightly run. A read that queued would never return, and the alarm would stop the probe. */
static void read_behind_holder_once_cancelled(struct racer *self) {
    struct blorp_blocking_job job = {.run = note_waiter_ran, .kind = BLORP_JOB_CANCELLABLE};
    *(int64_t *)self->argument = blorp_task_run_console_read(&self->task, &job);
    set_released(1);
}
/* A cancelled task that loops on reads, ignoring their end of input, while another task holds admission: each read
 * yields, as a cancelled sleep does, so the holder's end is routed and the holder finishes. */
static void read_until_holder_done(struct racer *self) {
    set_released(1);
    while (!holder_done) {
        struct blorp_blocking_job job = {.run = note_waiter_ran, .kind = BLORP_JOB_CANCELLABLE};
        (void)blorp_task_run_console_read(&self->task, &job);
    }
}
static int cancelled_read_held(int looping) {
    setenv("BLORP_THREADS", "1", 1);
    alarm(ALARM_SECONDS);
    blorp_blocking_start();
    int64_t outcome = -1;
    struct racer two[2] = {{.work = finish_at_once}, {.argument = &outcome}};
    two[1].work = looping ? read_until_holder_done : read_behind_holder_once_cancelled;
    struct race_run run = {.racers = two, .count = 2};
    race_beside_holder(&run);
    assert(run.result == 0 && (looping || (outcome == BLORP_BLOCKING_CANCELLED && !atomic_load(&waiter_ran))));
    return blorp_memory_finish(0);
}
static int launch_admission_cancelled(void) {
    setenv("BLORP_THREADS", "1", 1);
    alarm(ALARM_SECONDS);
    blorp_blocking_start();
    int64_t outcome = -1;
    struct racer two[2] = {{.work = launch_behind_holder, .argument = &outcome},
                           {.work = claim_once_launch_waits, .argument = &two[0]}};
    struct race_run run = {.racers = two, .count = 2};
    race_beside_holder(&run);
    assert(run.result == 1 && outcome == BLORP_BLOCKING_CANCELLED && !atomic_load(&waiter_ran) && two[0].cancelled);
    return blorp_memory_finish(0);
}

/* Already-cancelled tasks calling blorp_task_run_launch and blorp_task_run_console_launch start nothing and return
 * BLORP_BLOCKING_CANCELLED, whether console admission is free or held. */
static void launch_after_cancel(struct racer *self) {
    struct blorp_blocking_job first = {.run = note_waiter_ran, .kind = BLORP_JOB_CANCELLABLE};
    struct blorp_blocking_job second = {.run = note_waiter_ran, .kind = BLORP_JOB_CANCELLABLE};
    assert(blorp_task_run_launch(&self->task, &first) == BLORP_BLOCKING_CANCELLED);
    assert(blorp_task_run_console_launch(&self->task, &second) == BLORP_BLOCKING_CANCELLED);
    if (self->argument != NULL) set_released(1);
}
static int launch_when_cancelled(void) {
    setenv("BLORP_THREADS", "1", 1);
    alarm(ALARM_SECONDS);
    blorp_blocking_start();
    struct racer free_two[2] = {{.work = finish_at_once}, {.work = launch_after_cancel}};
    struct race_run free_run = {.racers = free_two, .count = 2};
    run_race(&free_run);
    assert(free_run.result == 0 && free_two[1].cancelled && !atomic_load(&waiter_ran));
    assert(blorp_admission.holder == NULL && all_idle());
    struct racer held_two[2] = {{.work = finish_at_once}, {.work = launch_after_cancel, .argument = &held_two[1]}};
    struct race_run held_run = {.racers = held_two, .count = 2};
    race_beside_holder(&held_run);
    assert(held_run.result == 0 && held_two[1].cancelled && !atomic_load(&waiter_ran));
    return blorp_memory_finish(0);
}

/* Withdrawing a console holder's handed job passes admission on to the next waiting console user. */
static atomic_int follower_ran;
static void note_follower_ran(struct blorp_blocking_job *job, int cancel) {
    (void)job;
    (void)cancel;
    atomic_store(&follower_ran, 1);
}
static void follow_admission(void *argument) {
    struct blorp_task *const self = argument;
    while (blorp_admission.holder == NULL) blorp_task_sleep(self, 0);
    struct blorp_blocking_job job = {.run = note_follower_ran, .kind = BLORP_JOB_CANCELLABLE};
    assert(blorp_task_run_console_read(self, &job) == BLORP_BLOCKING_COMPLETED);
}
static void hold_stalled_console(struct racer *self) {
    struct blorp_blocking_job job = {.run = note_waiter_ran, .kind = BLORP_JOB_CANCELLABLE};
    stalled_read = &job;
    atomic_store(&stall_next_start, 1);
    assert(blorp_task_run_console_read(&self->task, &job) == BLORP_BLOCKING_CANCELLED);
    stalled_read = NULL;
}
static void claim_once_follower_waits(struct racer *self) {
    while (stalled_read == NULL || state_of(stalled_read) != BLORP_JOB_HANDED || admission_waiting_head() == NULL)
        blorp_task_sleep(&self->task, 0);
}
static int withdrawn_console_holder(void) {
    setenv("BLORP_THREADS", "1", 1);
    alarm(ALARM_SECONDS);
    blorp_blocking_start();
    struct racer three[3] = {{.work = hold_stalled_console}, {.work = claim_once_follower_waits},
                             {.work = release_once_claimed, .argument = &three[1]}};
    struct race_run run = {.racers = three, .count = 3};
    struct blorp_task racing, follower;
    struct blorp_scope scope;
    blorp_scope_open(&scope);
    blorp_scope_start(&scope, &racing, run_race, &run);
    blorp_scope_start(&scope, &follower, follow_admission, &follower);
    blorp_scope_wait(&scope);
    assert(run.result == 1 && !atomic_load(&waiter_ran) && atomic_load(&follower_ran));
    assert(blorp_admission.holder == NULL && blorp_admission.waiting.head == NULL && all_idle());
    return blorp_memory_finish(0);
}

/* A launch granted admission in the same pass as a cancel must pass admission on to a waiting user without running. */
static void follow_after_launch(void *argument) {
    struct blorp_task *const self = argument;
    while (admission_waiting_head() == NULL) blorp_task_sleep(self, 0);
    struct blorp_blocking_job job = {.run = note_follower_ran, .kind = BLORP_JOB_CANCELLABLE};
    assert(blorp_task_run_console_read(self, &job) == BLORP_BLOCKING_COMPLETED);
}
static void claim_as_launch_admitted(struct racer *self) {
    const struct racer *const waiting = self->argument;
    while (!admission_waiting_pair(&waiting->task)) blorp_task_sleep(&self->task, 0);
    set_released(1);
    for (int queued = 0; !queued; sched_yield()) {
        blorp_kernel_lock(&blorp_inbox.lock);
        queued = blorp_scheduler.pending_inbox.head != NULL;
        blorp_kernel_unlock(&blorp_inbox.lock);
    }
    blorp_task_sleep(&self->task, 0);
}
static int cancelled_launch_handed_admission(void) {
    setenv("BLORP_THREADS", "1", 1);
    alarm(ALARM_SECONDS);
    blorp_blocking_start();
    int64_t outcome = -1;
    struct racer two[2] = {{.work = launch_behind_holder, .argument = &outcome},
                           {.work = claim_as_launch_admitted, .argument = &two[0]}};
    struct race_run run = {.racers = two, .count = 2};
    struct blorp_task holder, racing, follower;
    struct blorp_scope scope;
    blorp_scope_open(&scope);
    blorp_scope_start(&scope, &holder, hold_admission, &holder);
    blorp_scope_start(&scope, &racing, run_race, &run);
    blorp_scope_start(&scope, &follower, follow_after_launch, &follower);
    blorp_scope_wait(&scope);
    assert(run.result == 1 && outcome == BLORP_BLOCKING_CANCELLED && !atomic_load(&waiter_ran));
    assert(atomic_load(&follower_ran) && two[0].cancelled);
    assert(blorp_admission.holder == NULL && blorp_admission.waiting.head == NULL && all_idle());
    return blorp_memory_finish(0);
}

/* Pre-cancelled read_input yields and returns BLORP_BLOCKING_CANCELLED without running a helper, whether admission is
 * free or held (FIBERS_PLAN.md, 5k). */
static void input_after_cancel(struct racer *self) {
    struct blorp_blocking_job job = {.run = note_waiter_ran, .kind = BLORP_JOB_CANCELLABLE};
    assert(blorp_task_run_console_input(&self->task, &job) == BLORP_BLOCKING_CANCELLED);
    if (self->argument != NULL) set_released(1);
}
static int input_when_cancelled(void) {
    setenv("BLORP_THREADS", "1", 1);
    alarm(ALARM_SECONDS);
    blorp_blocking_start();
    struct racer free_two[2] = {{.work = finish_at_once}, {.work = input_after_cancel}};
    struct race_run free_run = {.racers = free_two, .count = 2};
    run_race(&free_run);
    assert(free_run.result == 0 && free_two[1].cancelled && !atomic_load(&waiter_ran));
    assert(blorp_admission.holder == NULL && all_idle());
    struct racer held_two[2] = {{.work = finish_at_once}, {.work = input_after_cancel, .argument = &held_two[1]}};
    struct race_run held_run = {.racers = held_two, .count = 2};
    race_beside_holder(&held_run);
    assert(held_run.result == 0 && held_two[1].cancelled && !atomic_load(&waiter_ran));
    return blorp_memory_finish(0);
}

/* A read_input granted admission in the same pass as cancellation passes admission on without starting a helper. */
static void input_behind_holder(struct racer *self) {
    struct blorp_blocking_job job = {.run = note_waiter_ran, .kind = BLORP_JOB_CANCELLABLE};
    *(int64_t *)self->argument = blorp_task_run_console_input(&self->task, &job);
}
static int cancelled_input_handed_admission(void) {
    setenv("BLORP_THREADS", "1", 1);
    alarm(ALARM_SECONDS);
    blorp_blocking_start();
    int64_t outcome = -1;
    struct racer two[2] = {{.work = input_behind_holder, .argument = &outcome},
                           {.work = claim_as_launch_admitted, .argument = &two[0]}};
    struct race_run run = {.racers = two, .count = 2};
    struct blorp_task holder, racing, follower;
    struct blorp_scope scope;
    blorp_scope_open(&scope);
    blorp_scope_start(&scope, &holder, hold_admission, &holder);
    blorp_scope_start(&scope, &racing, run_race, &run);
    blorp_scope_start(&scope, &follower, follow_after_launch, &follower);
    blorp_scope_wait(&scope);
    assert(run.result == 1 && outcome == BLORP_BLOCKING_CANCELLED && !atomic_load(&waiter_ran));
    assert(atomic_load(&follower_ran) && two[0].cancelled);
    assert(blorp_admission.holder == NULL && blorp_admission.waiting.head == NULL && all_idle());
    return blorp_memory_finish(0);
}

/* An outer read_input in BLORP_TASK_WAIT_INPUT_FINISH keeps console admission across nested simulate: non-console
 * simulate completes normally, while nested simulate attempting console I/O triggers the deadlock check cleanly. */
static void hold_input_admission(void *argument) {
    struct blorp_task *const self = argument;
    holder_job = (struct blorp_blocking_job){.run = held_until_released, .kind = BLORP_JOB_CANCELLABLE};
    assert(blorp_task_run_console_input(self, &holder_job) == BLORP_BLOCKING_COMPLETED);
    assert(atomic_load(&blorp_admission.holder) == self && task_wait_of(self) == BLORP_TASK_WAIT_INPUT_FINISH);
    blorp_task_release_console_admission(self);
    holder_done = 1;
}
static void simulate_while_input_finishes(void *argument) {
    struct blorp_task *const holder = argument;
    struct blorp_task *const self = blorp_task_current();
    assert(atomic_load(&blorp_admission.holder) == holder && task_wait_of(holder) == BLORP_TASK_WAIT_INPUT_JOB);
    set_released(1);
    while (task_wait_of(holder) != BLORP_TASK_WAIT_INPUT_FINISH) blorp_task_sleep(self, 0);
    assert(atomic_load(&blorp_admission.holder) == holder && holder->scope->scheduler->deferred_holder == NULL);
}
static void simulate_without_console(void *argument) {
    struct blorp_task *const holder = argument;
    struct blorp_task *const self = blorp_task_current();
    assert(atomic_load(&blorp_admission.holder) == holder && task_wait_of(holder) == BLORP_TASK_WAIT_INPUT_FINISH);
    assert(holder->scope->scheduler->deferred_holder == NULL);
    blorp_task_sleep(self, 0);
    assert(atomic_load(&blorp_admission.holder) == holder && holder->scope->scheduler->deferred_holder == NULL);
}
static void simulate_console_read(void *argument) {
    (void)argument;
    struct blorp_task *const self = blorp_task_current();
    struct blorp_blocking_job job = {.run = note_waiter_ran, .kind = BLORP_JOB_CANCELLABLE};
    (void)blorp_task_run_console_read(self, &job);
}
struct input_simulate_caller {
    struct blorp_task *holder;
    int deadlock;
};
static void call_simulate_during_input(void *argument) {
    struct input_simulate_caller *const caller = argument;
    struct blorp_task *const self = blorp_task_current();
    while (task_wait_of(caller->holder) != BLORP_TASK_WAIT_INPUT_JOB) blorp_task_sleep(self, 0);
    blorp_simulate(0, simulate_while_input_finishes, caller->holder);
    assert(atomic_load(&blorp_admission.holder) == caller->holder &&
           task_wait_of(caller->holder) == BLORP_TASK_WAIT_INPUT_FINISH);
    if (caller->deadlock) blorp_simulate(1, simulate_console_read, NULL);
    else blorp_simulate(1, simulate_without_console, caller->holder);
}
static int input_finish_across_simulate(int deadlock) {
    setenv("BLORP_THREADS", "1", 1);
    alarm(ALARM_SECONDS);
    blorp_blocking_start();
    static struct blorp_task holder, caller;
    static struct input_simulate_caller args;
    args = (struct input_simulate_caller){.holder = &holder, .deadlock = deadlock};
    struct blorp_scope scope;
    blorp_scope_open(&scope);
    blorp_scope_start(&scope, &holder, hold_input_admission, &holder);
    blorp_scope_start(&scope, &caller, call_simulate_during_input, &args);
    blorp_scope_wait(&scope);
    assert(holder_done && blorp_admission.holder == NULL && all_idle());
    return blorp_memory_finish(0);
}

/* ---- refusals under simulate ------------------------------------------------------------------- */

/* A simulated task that waits on nothing stops the program while an outer job is in flight: the nested loop neither
 * idles on nor stops for the outer scheduler's jobs. */
static atomic_int never;
static void await_never(struct blorp_blocking_job *job, int cancel) {
    (void)job;
    (void)cancel;
    const struct timespec tick = {0, MILLISECOND};
    while (!atomic_load(&never)) nanosleep(&tick, NULL);
}
static void wait_unended_current(void *argument) {
    (void)argument;
    struct blorp_task *const self = blorp_task_current();
    (void)blorp_wait_arm(self->fiber);
    blorp_fiber_park(self->fiber);
}
/* A simulated task that puts a ready outer task on its own scheduler's queue, then yields, so the nested loop meets it. */
static struct outer misrouted;
static void misroute(void *argument) {
    (void)argument;
    struct blorp_task *const self = blorp_task_current();
    blorp_scheduler_enqueue_turn(self->scope->scheduler, &misrouted.task.turn);
    assert(blorp_wait_end(self->fiber, blorp_wait_arm(self->fiber), 0) == BLORP_WAIT_WOKEN);
    blorp_fiber_park(self->fiber);
}
/* A fiber that opens two roots of one simulated scheduler before either starts a task, as two_outermost opens two
 * outermost scopes: the first root's wait returns with the second's fibers live. Static, as unwaited_scope's are. */
static void two_roots(void *argument) {
    (void)argument;
    static struct blorp_scheduler scheduler;
    static struct blorp_scope roots[2];
    static struct blorp_task tasks[2];
    blorp_scheduler_start(&scheduler, 0);
    blorp_root_open(&roots[0], &scheduler);
    blorp_root_open(&roots[1], &scheduler);
    blorp_scope_start(&roots[0], &tasks[0], nothing, NULL);
    blorp_scope_start(&roots[1], &tasks[1], join_nothing, NULL);
    blorp_root_wait(&roots[0]);
}
/* A simulated task whose other thread asks, off a fiber, for the running task, while only simulated fibers are live. */
static void *ask_current(void *argument) {
    (void)argument;
    (void)blorp_task_current();
    return NULL;
}
static void ask_from_another_thread(void *argument) {
    (void)argument;
    pthread_t other;
    assert(pthread_create(&other, NULL, ask_current, NULL) == 0 && pthread_join(other, NULL) == 0);
}
static void simulate_holding(void *argument) {
    (void)argument;
    blorp_kernel_lock(&held);
    blorp_simulate(0, nothing, NULL);
}

/* ---- refusals of races and scopes ------------------------------------------------------------ */

/* A race's branch that claims for its sibling, a concurrent: block's task that claims, and a task that waits on its
 * outer scope before its inner one. */
static void claim_for(void *argument) { (void)blorp_race_claim(argument, 1); }
static void claim_without_race(void *argument) { (void)blorp_race_claim(argument, 0); }
static void wait_outer_first(void *argument) {
    (void)argument;
    struct blorp_scope outer_scope, inner_scope;
    blorp_scope_open(&outer_scope);
    blorp_scope_open(&inner_scope);
    blorp_scope_wait(&outer_scope);
}

/* A first mixed block offloads beside before scope_wait begins; its completion notifies the inbox before the wait. */
static void early_pool_run(void *argument) { atomic_store((atomic_int *)argument, 1); }
static int inbox_before_beside(void) {
    setenv("BLORP_THREADS", "4", 1);
    alarm(ALARM_SECONDS);
    struct blorp_scope scope;
    struct blorp_pool_task work;
    atomic_int ran = 0;
    blorp_scope_open(&scope);
    assert(inbox_condition_starts == 1);
    const uint64_t observed = blorp_idle_epoch(&blorp_inbox.idle);
    blorp_scope_start_pool(&scope, &work, early_pool_run, NULL, &ran);
    while (blorp_idle_epoch(&blorp_inbox.idle) == observed) sched_yield();
    blorp_scope_wait(&scope);
    assert(atomic_load(&ran) == 1 && inbox_condition_starts == 1 && all_idle());
    return blorp_memory_finish(0);
}
static int inbox_without_branches(void) {
    alarm(ALARM_SECONDS);
    struct blorp_race race;
    const int64_t timeout = MILLISECOND;
    blorp_race_open(&race, &timeout);
    blorp_scope_wait(&race.scope);
    assert(race.winner == BLORP_RACE_TIMEOUT && inbox_condition_starts == 1 && all_idle());
    return blorp_memory_finish(0);
}

static void inbox_entry(void *argument) {
    (void)argument;
    assert(inbox_condition_starts == 1);
}
static int inbox_initialization(int simulated_first) {
    struct blorp_task task;
    if (simulated_first) blorp_simulate(7, inbox_entry, NULL);
    else run_in_scope(&task, inbox_entry, NULL);
    run_in_scope(&task, inbox_entry, NULL);
    blorp_simulate(7, inbox_entry, NULL);
    assert(inbox_condition_starts == 1);
    return blorp_memory_finish(0);
}

/* ---- 5j: fibers park during pool work ------------------------------------------------------ */

static void sleep_ms(int ms) {
    struct timespec duration = {.tv_sec = ms / 1000, .tv_nsec = (long)(ms % 1000) * 1000000L};
    nanosleep(&duration, NULL);
}
static int wait_flag_ms(const atomic_int *flag, int limit_ms) {
    for (int step = 0; step < limit_ms; step++) {
        if (atomic_load(flag)) return 1;
        sleep_ms(1);
    }
    return atomic_load(flag);
}
struct pool_overlap_state {
    atomic_int timer_fired;
    atomic_int saw_timer;
    atomic_int right_ran;
    struct blorp_task timer_task;
};
static void pool_timer_entry(void *argument) {
    struct pool_overlap_state *const state = argument;
    blorp_task_sleep(&state->timer_task, 10 * MILLISECOND);
    atomic_store(&state->timer_fired, 1);
}
static void pool_wait_left(void *argument) {
    struct pool_overlap_state *const state = argument;
    atomic_store(&state->saw_timer, wait_flag_ms(&state->timer_fired, 500));
}
static void pool_wait_right(void *argument) {
    struct pool_overlap_state *const state = argument;
    atomic_store(&state->right_ran, 1);
}
static void pool_wait_piece(void *argument, int64_t low, int64_t high) {
    struct pool_overlap_state *const state = argument;
    if (low == 0 && high > 0) atomic_store(&state->saw_timer, wait_flag_ms(&state->timer_fired, 500));
}
static void pool_range_fiber(void *argument) { blorp_join_range(pool_wait_piece, argument, 8); }
static void pool_join_fiber(void *argument) { blorp_join(pool_wait_left, pool_wait_right, argument); }
struct pool_fib_job {
    int n;
    int left;
    int right;
};
static int pool_fib(int n);
static void pool_fib_left(void *argument) {
    struct pool_fib_job *const job = argument;
    job->left = pool_fib(job->n - 1);
}
static void pool_fib_right(void *argument) {
    struct pool_fib_job *const job = argument;
    job->right = pool_fib(job->n - 2);
}
static int pool_fib(int n) {
    if (n <= 1) return n;
    struct pool_fib_job job = {.n = n};
    blorp_join(pool_fib_left, pool_fib_right, &job);
    return job.left + job.right;
}
static void pool_alloc_piece(void *argument, int64_t low, int64_t high) {
    int **const slots = argument;
    for (int64_t index = low; index < high; index++) {
        slots[index] = blorp_memory_allocate(sizeof(int));
        *slots[index] = (int)(index * 3 + 1);
    }
}
static void pool_parity_work(void *argument) {
    (void)argument;
    assert(pool_fib(12) == 144);
    int *slots[64] = {0};
    blorp_join_range(pool_alloc_piece, slots, 64);
    for (int index = 0; index < 64; index++) {
        assert(slots[index] != NULL && *slots[index] == index * 3 + 1);
        blorp_memory_release(slots[index]);
    }
}
static void pool_range_one_fiber(void *argument) { blorp_join_range(pool_wait_piece, argument, 1); }
struct outer_pool_sim {
    atomic_int release;
    atomic_int ran;
};
static void outer_pool_beside(void *argument) {
    struct outer_pool_sim *const state = argument;
    assert(wait_flag_ms(&state->release, 2000) == 1);
    atomic_store(&state->ran, 1);
}
static void sim_release_outer_pool(void *argument) {
    struct outer_pool_sim *const state = argument;
    const uint64_t observed = blorp_idle_epoch(&blorp_inbox.idle);
    atomic_store(&state->release, 1);
    while (blorp_idle_epoch(&blorp_inbox.idle) == observed) sched_yield();
    /* Force a simulated pass so blorp_inbox_route routes the outer BLORP_TURN_POOL while simulate runs. */
    blorp_task_sleep(blorp_task_running_get(), MILLISECOND);
}
static void run_sim_release(void *argument) { blorp_simulate(7, sim_release_outer_pool, argument); }
static int pool_fiber_overlap(void) {
    setenv("BLORP_THREADS", "4", 1);
    alarm(ALARM_SECONDS);
    struct pool_overlap_state state;
    struct blorp_scope scope;
    struct blorp_task worker, second;
    /* 1. Fiber parallel range (count=8 and count=1) overlaps another fiber's timer. */
    for (int single = 0; single < 2; single++) {
        state = (struct pool_overlap_state){0};
        blorp_scope_open(&scope);
        blorp_scope_start(&scope, &worker, single ? pool_range_one_fiber : pool_range_fiber, &state);
        blorp_scope_start(&scope, &state.timer_task, pool_timer_entry, &state);
        blorp_scope_wait(&scope);
        assert(atomic_load(&state.saw_timer) == 1);
    }
    /* 2. Fiber blorp_join overlaps another fiber's timer. */
    state = (struct pool_overlap_state){0};
    blorp_scope_open(&scope);
    blorp_scope_start(&scope, &worker, pool_join_fiber, &state);
    blorp_scope_start(&scope, &state.timer_task, pool_timer_entry, &state);
    blorp_scope_wait(&scope);
    assert(atomic_load(&state.saw_timer) == 1 && atomic_load(&state.right_ran) == 1);
    /* 3. Mixed block (OnePureCall and JoinedPureCall) overlaps a fiber's timer. */
    for (int pair = 0; pair < 2; pair++) {
        struct blorp_pool_task beside;
        state = (struct pool_overlap_state){0};
        blorp_scope_open(&scope);
        blorp_scope_start(&scope, &state.timer_task, pool_timer_entry, &state);
        blorp_scope_start_pool(&scope, &beside, pool_wait_left, pair ? pool_wait_right : NULL, &state);
        blorp_scope_wait(&scope);
        assert(atomic_load(&state.saw_timer) == 1 && (!pair || atomic_load(&state.right_ran) == 1));
    }
    /* 4. Two concurrent fibers joining + allocating range stress root chaining and match strict counts (128). */
    blorp_scope_open(&scope);
    blorp_scope_start(&scope, &worker, pool_parity_work, NULL);
    blorp_scope_start(&scope, &second, pool_parity_work, NULL);
    blorp_scope_wait(&scope);
    /* 5. Outer offloaded pool_beside completing during nested simulate routes to outer scheduler and finishes cleanly. */
    struct outer_pool_sim outer = {0};
    struct blorp_pool_task beside;
    blorp_scope_open(&scope);
    blorp_scope_start(&scope, &worker, run_sim_release, &outer);
    blorp_scope_start_pool(&scope, &beside, outer_pool_beside, NULL, &outer);
    blorp_scope_wait(&scope);
    assert(atomic_load(&outer.ran) == 1 && all_idle());
    return blorp_memory_finish(0);
}
struct serial_order {
    int step;
    int first_at;
    int second_at;
};
static void serial_mark_first(void *argument) {
    struct serial_order *const order = argument;
    order->first_at = ++order->step;
}
static void serial_mark_second(void *argument) {
    struct serial_order *const order = argument;
    order->second_at = ++order->step;
}
static void pool_serial_body(void *argument) {
    (void)argument;
    pool_parity_work(NULL);
    struct blorp_scope scope;
    struct blorp_task fiber;
    struct blorp_pool_task beside;
    /* OnePureCall (second == NULL) and JoinedPureCall in strict first-then-second order without starting pool threads. */
    struct serial_order single = {0};
    blorp_scope_open(&scope);
    blorp_scope_start(&scope, &fiber, nothing, NULL);
    blorp_scope_start_pool(&scope, &beside, serial_mark_first, NULL, &single);
    blorp_scope_wait(&scope);
    assert(single.first_at == 1 && single.second_at == 0 && blorp_join_threads == 1);
    struct serial_order pair = {0};
    blorp_scope_open(&scope);
    blorp_scope_start(&scope, &fiber, nothing, NULL);
    blorp_scope_start_pool(&scope, &beside, serial_mark_first, serial_mark_second, &pair);
    blorp_scope_wait(&scope);
    assert(pair.first_at == 1 && pair.second_at == 2 && blorp_join_threads == 1);
}
static int pool_fiber_serial(int under_simulate) {
    setenv("BLORP_THREADS", under_simulate ? "4" : "1", 1);
    alarm(ALARM_SECONDS);
    if (under_simulate) {
        blorp_simulate(7, pool_serial_body, NULL);
    } else {
        struct blorp_task task;
        run_in_scope(&task, pool_serial_body, NULL);
    }
    assert(blorp_join_threads == 1 && all_idle());
    return blorp_memory_finish(0);
}
struct pool_cancel_state {
    struct blorp_task parked;
    struct blorp_task winner;
    atomic_int entered;
    atomic_int decided;
    int saw_cancelled;
    int parked_claimed;
    int winner_claimed;
};
static void pool_cancel_piece(void *argument, int64_t low, int64_t high) {
    struct pool_cancel_state *const state = argument;
    if (low == 0 && high > 0) {
        atomic_store(&state->entered, 1);
        assert(wait_flag_ms(&state->decided, 2000) == 1);
    }
}
static void pool_cancel_parked(void *argument) {
    struct pool_cancel_state *const state = argument;
    blorp_join_range(pool_cancel_piece, state, 4);
    state->saw_cancelled = blorp_task_cancelled();
    state->parked_claimed = blorp_race_claim(&state->parked, 0);
}
static void pool_cancel_winner(void *argument) {
    struct pool_cancel_state *const state = argument;
    while (!atomic_load(&state->entered)) blorp_task_sleep(&state->winner, MILLISECOND);
    state->winner_claimed = blorp_race_claim(&state->winner, 1);
    atomic_store(&state->decided, 1);
}
struct pool_5k_state {
    struct blorp_task reader;
    struct blorp_task sibling;
    struct blorp_blocking_job input_job;
    struct blorp_blocking_job sibling_job;
    pthread_t carrier;
    atomic_int release_sibling;
    int range_ran;
    int left_ran;
    int right_ran;
    int reader_claimed;
    int sibling_claimed;
};
static void pool_5k_sibling_work(struct blorp_blocking_job *job, int cancel) {
    (void)cancel;
    struct pool_5k_state *const state = (struct pool_5k_state *)((char *)job - offsetof(struct pool_5k_state, sibling_job));
    assert(wait_flag_ms(&state->release_sibling, 2000) == 1);
}
static void pool_5k_sibling_entry(void *argument) {
    struct pool_5k_state *const state = argument;
    state->sibling_job = (struct blorp_blocking_job){.run = pool_5k_sibling_work, .kind = BLORP_JOB_UNBOUNDED};
    (void)blorp_task_run_job(&state->sibling, &state->sibling_job);
    state->sibling_claimed = blorp_race_claim(&state->sibling, 1);
}
static void pool_5k_piece(void *argument, int64_t low, int64_t high) {
    struct pool_5k_state *const state = argument;
    assert(pthread_equal(pthread_self(), state->carrier));
    if (low == 0 && high == 4) state->range_ran = 1;
}
static void pool_5k_left(void *argument) {
    struct pool_5k_state *const state = argument;
    assert(pthread_equal(pthread_self(), state->carrier));
    const uint64_t observed = blorp_idle_epoch(&blorp_inbox.idle);
    atomic_store(&state->release_sibling, 1);
    while (blorp_idle_epoch(&blorp_inbox.idle) == observed) sched_yield();
    state->left_ran = 1;
}
static void pool_5k_right(void *argument) {
    struct pool_5k_state *const state = argument;
    assert(pthread_equal(pthread_self(), state->carrier));
    state->right_ran = 1;
}
static void pool_5k_reader(void *argument) {
    struct pool_5k_state *const state = argument;
    state->input_job = (struct blorp_blocking_job){.run = ended_at_submit, .kind = BLORP_JOB_CANCELLABLE};
    assert(blorp_task_run_console_input(&state->reader, &state->input_job) == BLORP_BLOCKING_COMPLETED);
    blorp_task_release_console_admission(&state->reader);
    state->carrier = pthread_self();
    blorp_join_range(pool_5k_piece, state, 4);
    blorp_join(pool_5k_left, pool_5k_right, state);
    state->reader_claimed = blorp_race_claim(&state->reader, 0);
}
static int pool_fiber_cancel_and_5k(void) {
    setenv("BLORP_THREADS", "4", 1);
    alarm(ALARM_SECONDS);
    blorp_blocking_start();
    /* 1. Cancelling a fiber parked in BLORP_TASK_WAIT_POOL waits safely until its pool work completes. */
    struct blorp_race race;
    struct pool_cancel_state cancel = {0};
    blorp_race_open(&race, NULL);
    blorp_scope_start(&race.scope, &cancel.parked, pool_cancel_parked, &cancel);
    blorp_scope_start(&race.scope, &cancel.winner, pool_cancel_winner, &cancel);
    assert(blorp_race_wait(&race) == 1 && cancel.winner_claimed == 1);
    assert(cancel.saw_cancelled == 1 && cancel.parked_claimed == 0 && all_idle());
    /* 2. 5k precondition: blorp_join_range and blorp_join after uncancelled read_input run on carrier without yielding. */
    struct pool_5k_state state = {.carrier = pthread_self()};
    blorp_race_open(&race, NULL);
    blorp_scope_start(&race.scope, &state.reader, pool_5k_reader, &state);
    blorp_scope_start(&race.scope, &state.sibling, pool_5k_sibling_entry, &state);
    const ptrdiff_t winner = blorp_race_wait(&race);
    assert((winner == 0 && state.reader_claimed == 1 && state.sibling_claimed == 0) ||
           (winner == 1 && state.reader_claimed == 0 && state.sibling_claimed == 1));
    assert(state.range_ran == 1 && state.left_ran == 1 && state.right_ran == 1 && all_idle());
    return blorp_memory_finish(0);
}

/* L7b concurrent cancel stress: a background pthread cancels active nested races with armed deadlines while the
 * carrier concurrently runs sleepers, race claims, and scope waits, exercising cancel_pins, blorp_tree_lock,
 * blorp_task_locks, and blorp_timers_lock under ASan, -O2, and TSan. */
enum { CONCURRENT_CANCEL_ROUNDS = 40, CONCURRENT_CANCEL_BRANCHES = 6 };
struct concurrent_cancel_round {
    struct blorp_race race;
    struct blorp_task branches[CONCURRENT_CANCEL_BRANCHES];
    int64_t branch_sleep_ns;
    int cancel_delay_ms;
    atomic_int ready_to_cancel;
    atomic_int done;
};
static void concurrent_cancel_branch(void *argument) {
    struct blorp_task *const self = argument;
    struct concurrent_cancel_round *const round = (struct concurrent_cancel_round *)self->scope->race;
    blorp_task_sleep(self, round->branch_sleep_ns);
    (void)blorp_race_claim(self, self - round->branches);
}
static void *concurrent_canceller(void *argument) {
    struct concurrent_cancel_round *const round = argument;
    while (!atomic_load_explicit(&round->ready_to_cancel, memory_order_acquire)) sched_yield();
    if (round->cancel_delay_ms > 0) sleep_ms(round->cancel_delay_ms);
    blorp_scope_cancel(&round->race.scope);
    atomic_store_explicit(&round->done, 1, memory_order_release);
    return NULL;
}
static void concurrent_cancel_body(void *argument) {
    (void)argument;
    for (int iter = 0; iter < CONCURRENT_CANCEL_ROUNDS; iter++) {
        struct concurrent_cancel_round round = {.branch_sleep_ns = 2 * MILLISECOND};
        const int64_t timeout = (iter % 3 == 0) ? 100000 : 5 * MILLISECOND;
        blorp_race_open(&round.race, &timeout);
        pthread_t thread;
        assert(pthread_create(&thread, NULL, concurrent_canceller, &round) == 0);
        for (int index = 0; index < CONCURRENT_CANCEL_BRANCHES; index++) {
            blorp_scope_start(&round.race.scope, &round.branches[index], concurrent_cancel_branch,
                              &round.branches[index]);
            if (index == 2) atomic_store_explicit(&round.ready_to_cancel, 1, memory_order_release);
        }
        const ptrdiff_t result = blorp_race_wait(&round.race);
        assert(result == BLORP_RACE_TIMEOUT || (result >= 0 && result < CONCURRENT_CANCEL_BRANCHES));
        assert(pthread_join(thread, NULL) == 0);
        assert(atomic_load_explicit(&round.done, memory_order_acquire) == 1);
    }
    /* Long-sleep, no-deadline case: lets the carrier genuinely sleep in blorp_idle_wait_for, proving an off-carrier
     * blorp_scope_cancel wakes a sleeping carrier promptly instead of hanging for LONG_SLEEP seconds. */
    struct concurrent_cancel_round sleeping = {.branch_sleep_ns = LONG_SLEEP * SECOND, .cancel_delay_ms = 15};
    const int64_t started_at = blorp_clock_now();
    blorp_race_open(&sleeping.race, NULL);
    pthread_t sleeper_canceller;
    assert(pthread_create(&sleeper_canceller, NULL, concurrent_canceller, &sleeping) == 0);
    for (int index = 0; index < CONCURRENT_CANCEL_BRANCHES; index++) {
        blorp_scope_start(&sleeping.race.scope, &sleeping.branches[index], concurrent_cancel_branch,
                          &sleeping.branches[index]);
    }
    atomic_store_explicit(&sleeping.ready_to_cancel, 1, memory_order_release);
    assert(blorp_race_wait(&sleeping.race) == BLORP_RACE_TIMEOUT);
    assert(pthread_join(sleeper_canceller, NULL) == 0);
    assert(atomic_load_explicit(&sleeping.done, memory_order_acquire) == 1);
    assert(blorp_clock_now() - started_at < 2 * SECOND);
}
static int concurrent_cancel_stress(void) {
    alarm(ALARM_SECONDS);
    struct blorp_task root;
    run_in_scope(&root, concurrent_cancel_body, NULL);
    assert(all_idle());
    return blorp_memory_finish(0);
}

/* ---- L7c multi-carrier stress tests (BLORP_THREADS=4) ---- */

/* MC_STEAL_CARRIERS: how many carriers must run one of the fibers, which with all of them queued on one carrier takes
 * a steal. */
enum { MC_STEAL_TASKS = 200, MC_STEAL_CARRIERS = 2 };
struct mc_steal_task {
    struct blorp_task task;
    int index;
    int64_t *value;
};
/* Whether each carrier has run one of the fibers, and how many have. */
static atomic_int mc_carrier_ran[64];
static atomic_int mc_carriers_seen;
static void mc_note_carrier(const struct blorp_carrier *carrier) {
    if (atomic_exchange(&mc_carrier_ran[carrier->id], 1) == 0) atomic_fetch_add(&mc_carriers_seen, 1);
}
/* The first fiber to run holds its carrier until a fiber has run on a second one, which only a steal from the held
 * carrier's local queue can bring about; with no stealing, the alarm ends the test. Waiting for the event rather than
 * for time keeps a loaded machine, whose OS may run one carrier thread alone through all 200 fibers, from failing the
 * test. */
static void mc_steal_work(void *argument) {
    struct mc_steal_task *const self = argument;
    struct blorp_carrier *const before = blorp_carrier_self_get();
    assert(before != NULL);
    mc_note_carrier(before);
    while (atomic_load(&mc_carriers_seen) < MC_STEAL_CARRIERS) blorp_thread_pause();
    if (self->index % 3 == 0) blorp_task_sleep(&self->task, MILLISECOND);
    else if (self->index % 3 == 1) blorp_task_yield(&self->task);
    struct blorp_carrier *const after = blorp_carrier_self_get();
    assert(after != NULL);
    mc_note_carrier(after);
    self->value = blorp_memory_allocate(sizeof *self->value);
    assert(self->value != NULL);
    *self->value = self->index * 7 + 3;
}
/* A fiber starts all 200, so they queue on its carrier's local queue, which has room for them all; the opener, on no
 * carrier, would queue them globally, where any carrier takes them without stealing. The casts compare constants of
 * two enums, which GCC's -Wenum-compare otherwise refuses. */
_Static_assert((int)MC_STEAL_TASKS <= (int)BLORP_CARRIER_LOCAL_CAP,
               "the stealing test's fibers fit one carrier's local queue");
static void mc_steal_spawn(void *argument) {
    struct mc_steal_task *const items = argument;
    struct blorp_scope scope;
    blorp_scope_open(&scope);
    for (int index = 0; index < MC_STEAL_TASKS; index++) {
        items[index].index = index;
        blorp_scope_start(&scope, &items[index].task, mc_steal_work, &items[index]);
    }
    blorp_scope_wait(&scope);
}
static int multi_carrier_stealing(void) {
    setenv("BLORP_THREADS", "4", 1);
    alarm(ALARM_SECONDS);
    struct mc_steal_task *const items = calloc(MC_STEAL_TASKS, sizeof *items);
    assert(items != NULL);
    struct blorp_task spawner;
    run_in_scope(&spawner, mc_steal_spawn, items);
    assert(blorp_carriers != NULL && ((uintptr_t)blorp_carriers % BLORP_CARRIER_CACHE_LINE) == 0);
    assert(atomic_load(&mc_carriers_seen) >= MC_STEAL_CARRIERS);
    for (int index = 0; index < MC_STEAL_TASKS; index++) {
        assert(items[index].value != NULL && *items[index].value == index * 7 + 3);
        blorp_memory_release(items[index].value);
    }
    free(items);
    assert(all_idle());
    return blorp_memory_finish(0);
}

enum { MC_RACE_ROUNDS = 30, MC_RACE_BRANCHES = 8 };
struct mc_race_branch {
    struct blorp_task task;
    int index;
    atomic_int finished;
};
static void mc_race_job(struct blorp_blocking_job *job, int cancel) {
    (void)job;
    (void)cancel;
    sleep_ms(1);
}
static void mc_race_branch_run(void *argument) {
    struct mc_race_branch *const self = argument;
    if (self->index % 3 == 0) {
        blorp_task_sleep(&self->task, (int64_t)(self->index + 1) * MILLISECOND);
    } else if (self->index % 3 == 1) {
        struct blorp_blocking_job job = {.run = mc_race_job, .kind = BLORP_JOB_CANCELLABLE};
        (void)blorp_task_run_job(&self->task, &job);
    } else {
        for (volatile int spin = 0; spin < 5000; spin++) {}
        blorp_task_yield(&self->task);
    }
    (void)blorp_race_claim(&self->task, self->index);
    atomic_store(&self->finished, 1);
}
static void mc_race_body(void *argument) {
    (void)argument;
    for (int iter = 0; iter < MC_RACE_ROUNDS; iter++) {
        struct blorp_race race;
        struct mc_race_branch branches[MC_RACE_BRANCHES] = {0};
        const int64_t timeout = (iter % 4 == 0) ? 500000 : 20 * MILLISECOND;
        blorp_race_open(&race, &timeout);
        for (int index = 0; index < MC_RACE_BRANCHES; index++) {
            branches[index].index = index;
            blorp_scope_start(&race.scope, &branches[index].task, mc_race_branch_run, &branches[index]);
        }
        const ptrdiff_t winner = blorp_race_wait(&race);
        assert(winner == BLORP_RACE_TIMEOUT || (winner >= 0 && winner < MC_RACE_BRANCHES));
        for (int index = 0; index < MC_RACE_BRANCHES; index++) assert(atomic_load(&branches[index].finished) == 1);
    }
}
static int multi_carrier_races_and_cancels(void) {
    setenv("BLORP_THREADS", "4", 1);
    alarm(ALARM_SECONDS);
    blorp_blocking_start();
    struct blorp_task root;
    run_in_scope(&root, mc_race_body, NULL);
    assert(all_idle());
    return blorp_memory_finish(0);
}

static void mc_sim_inner(void *argument) {
    atomic_int *const done = argument;
    struct blorp_task *const self = blorp_task_current();
    blorp_task_sleep(self, 5 * SECOND);
    int64_t now = 0;
    assert(blorp_task_virtual_time(self, &now) && now == 5 * SECOND);
    atomic_fetch_add(done, 1);
}
struct mc_sim_worker {
    struct blorp_task task;
    int simulate_it;
    atomic_int *done;
};
static void mc_sim_worker_run(void *argument) {
    struct mc_sim_worker *const self = argument;
    if (self->simulate_it) {
        blorp_simulate(42, mc_sim_inner, self->done);
    } else {
        struct blorp_blocking_job job = {.run = mc_race_job, .kind = BLORP_JOB_UNBOUNDED};
        blorp_task_run_job(&self->task, &job);
        blorp_task_sleep(&self->task, 2 * MILLISECOND);
        atomic_fetch_add(self->done, 1);
    }
}
static int multi_carrier_nested_simulate(void) {
    setenv("BLORP_THREADS", "4", 1);
    alarm(ALARM_SECONDS);
    blorp_blocking_start();
    atomic_int done = 0;
    struct mc_sim_worker workers[4] = {
        {.simulate_it = 1, .done = &done},
        {.simulate_it = 1, .done = &done},
        {.simulate_it = 0, .done = &done},
        {.simulate_it = 0, .done = &done},
    };
    struct blorp_scope scope;
    blorp_scope_open(&scope);
    for (int index = 0; index < 4; index++) {
        blorp_scope_start(&scope, &workers[index].task, mc_sim_worker_run, &workers[index]);
    }
    blorp_scope_wait(&scope);
    assert(atomic_load(&done) == 4 && all_idle());
    return blorp_memory_finish(0);
}

/* Proves genuine simultaneous multi-core execution: 4 CPU fibers increment an in-flight counter and busy-wait until at
 * least 2 fibers are executing simultaneously on distinct OS threads (a single-carrier scheduler would deadlock). */
struct mc_cpu_state {
    atomic_int active;
    atomic_int reached;
    atomic_int max_parallel;
};
static void mc_cpu_fiber(void *argument) {
    struct mc_cpu_state *const state = argument;
    const int cur = atomic_fetch_add(&state->active, 1) + 1;
    int prev = atomic_load(&state->max_parallel);
    while (cur > prev && !atomic_compare_exchange_weak(&state->max_parallel, &prev, cur)) {}
    while (atomic_load(&state->max_parallel) < 2) blorp_thread_pause();
    atomic_fetch_add(&state->reached, 1);
    atomic_fetch_sub(&state->active, 1);
}
static int multi_carrier_cpu_scaling(void) {
    setenv("BLORP_THREADS", "4", 1);
    alarm(ALARM_SECONDS);
    struct mc_cpu_state state = {0};
    struct blorp_task tasks[4];
    struct blorp_scope scope;
    blorp_scope_open(&scope);
    for (int index = 0; index < 4; index++) blorp_scope_start(&scope, &tasks[index], mc_cpu_fiber, &state);
    blorp_scope_wait(&scope);
    assert(atomic_load(&state.reached) == 4 && atomic_load(&state.max_parallel) >= 2 && all_idle());
    return blorp_memory_finish(0);
}

/* Timer-sleeper handoff: when a sleeper or blocking job wakes a carrier whose fiber then spins until cancelled,
 * another carrier MUST take over timer_sleeper so an enclosing race deadline fires promptly. */
static void short_blocking_job_run(struct blorp_blocking_job *job, int cancel) {
    (void)job;
    (void)cancel;
    const struct timespec pause = {0, 5 * MILLISECOND};
    nanosleep(&pause, NULL);
}
static void sleep_then_spin_until_cancelled(void *argument) {
    struct blorp_task *const self = blorp_task_current();
    const int use_job = *(const int *)argument;
    if (use_job) {
        struct blorp_blocking_job job = {.run = short_blocking_job_run, .kind = BLORP_JOB_BOUNDED};
        (void)blorp_task_run_job(self, &job);
    } else {
        blorp_task_sleep(self, 5 * MILLISECOND);
    }
    while (!blorp_task_cancelled()) blorp_thread_pause();
}
static int multi_carrier_timer_handoff(void) {
    setenv("BLORP_THREADS", "4", 1);
    alarm(ALARM_SECONDS);
    blorp_blocking_start();
    for (int use_job = 0; use_job < 2; use_job++) {
        const int64_t timeout = 30 * MILLISECOND;
        struct blorp_race race;
        struct blorp_task spinner;
        blorp_race_open(&race, &timeout);
        blorp_scope_start(&race.scope, &spinner, sleep_then_spin_until_cancelled, &use_job);
        assert(blorp_race_wait(&race) == BLORP_RACE_TIMEOUT);
    }
    assert(all_idle());
    return blorp_memory_finish(0);
}

/* Overflow per-carrier 16-slot local stack caches and the global cache so ASan unpoison + munmap is tested. */
enum { CACHE_OVERFLOW_PARENTS = 4, CACHE_OVERFLOW_CHILDREN = BLORP_FIBER_CACHED_STACKS / CACHE_OVERFLOW_PARENTS + 24 };
static void cache_overflow_leaf(void *argument) {
    atomic_int *const done = argument;
    volatile char probe[256];
    probe[0] = 1;
    probe[255] = probe[0];
    (void)probe[255];
    atomic_fetch_add(done, 1);
}
static void cache_overflow_parent(void *argument) {
    atomic_int *const done = argument;
    struct blorp_scope scope;
    struct blorp_task children[CACHE_OVERFLOW_CHILDREN];
    blorp_scope_open(&scope);
    for (int index = 0; index < CACHE_OVERFLOW_CHILDREN; index++) {
        blorp_scope_start(&scope, &children[index], cache_overflow_leaf, done);
    }
    blorp_scope_wait(&scope);
}
static int multi_carrier_local_cache_overflow(void) {
    setenv("BLORP_THREADS", "4", 1);
    alarm(ALARM_SECONDS);
    atomic_int done = 0;
    struct blorp_scope scope;
    struct blorp_task parents[CACHE_OVERFLOW_PARENTS];
    blorp_scope_open(&scope);
    for (int index = 0; index < CACHE_OVERFLOW_PARENTS; index++) {
        blorp_scope_start(&scope, &parents[index], cache_overflow_parent, &done);
    }
    blorp_scope_wait(&scope);
    assert(atomic_load(&done) == CACHE_OVERFLOW_PARENTS * CACHE_OVERFLOW_CHILDREN && all_idle());
    return blorp_memory_finish(0);
}

int main(int argc, char **argv) {
    blorp_memory_start();
    if (argc != 2) return 2;
    const char *const mode = argv[1];
    if (strcmp(mode, "inbox_before_beside") == 0) return inbox_before_beside();
    if (strcmp(mode, "inbox_without_branches") == 0) return inbox_without_branches();
    if (strcmp(mode, "inbox_real_init") == 0) return inbox_initialization(0);
    if (strcmp(mode, "inbox_virtual_init") == 0) return inbox_initialization(1);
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
    if (strcmp(mode, "simulate_off_fiber") == 0) return simulate_off_fiber();
    if (strcmp(mode, "simulate_on_fiber") == 0) return simulate_on_fiber();
    if (strcmp(mode, "simulate_nested_twice") == 0) return simulate_nested_twice();
    if (strcmp(mode, "outer_job_during_simulate") == 0) return outer_job_during_simulate();
    if (strcmp(mode, "nested_job") == 0) return nested_job();
    if (strcmp(mode, "nested_console_admission") == 0) return nested_console_admission();
    if (strcmp(mode, "simulates_in_a_row") == 0) return simulates_in_a_row();
    if (strcmp(mode, "admitted_then_simulate") == 0) return admitted_then_simulate();
    if (strcmp(mode, "timers") == 0) return timers();
    if (strcmp(mode, "virtual_clock") == 0) return virtual_clock();
    if (strcmp(mode, "nested_clock") == 0) return nested_clock();
    if (strcmp(mode, "seeded_order") == 0) return seeded_order();
    if (strcmp(mode, "deadline_wins") == 0) return deadline_wins();
    if (strcmp(mode, "branch_wins") == 0) return branch_wins();
    if (strcmp(mode, "zero_deadline") == 0) return zero_deadline();
    if (strcmp(mode, "winner_kept_when_cancelled") == 0) return winner_kept_when_cancelled();
    if (strcmp(mode, "cancelled_without_deadline") == 0) return cancelled_without_deadline();
    if (strcmp(mode, "nested_cancel") == 0) return nested_cancel();
    if (strcmp(mode, "deep_nesting") == 0) return deep_nesting();
    if (strcmp(mode, "started_cancelled") == 0) return started_cancelled();
    if (strcmp(mode, "ties") == 0) return ties();
    if (strcmp(mode, "ticker") == 0) return ticker();
    if (strcmp(mode, "simulate_cancelled") == 0) return simulate_cancelled();
    if (strcmp(mode, "signal_not_withdraw") == 0) return signal_not_withdraw();
    if (strcmp(mode, "admission_cancel_lost") == 0) return admission_cancel_lost();
    if (strcmp(mode, "withdraw_before_take") == 0) return withdraw_before_take();
    if (strcmp(mode, "launch_admission_cancelled") == 0) return launch_admission_cancelled();
    if (strcmp(mode, "launch_when_cancelled") == 0) return launch_when_cancelled();
    if (strcmp(mode, "withdrawn_console_holder") == 0) return withdrawn_console_holder();
    if (strcmp(mode, "cancelled_launch_handed_admission") == 0) return cancelled_launch_handed_admission();
    if (strcmp(mode, "input_when_cancelled") == 0) return input_when_cancelled();
    if (strcmp(mode, "cancelled_input_handed_admission") == 0) return cancelled_input_handed_admission();
    if (strcmp(mode, "input_finish_across_simulate") == 0) return input_finish_across_simulate(0);
    if (strcmp(mode, "late_loser") == 0) return late_loser(0);
    if (strcmp(mode, "late_console_read") == 0) return late_loser(1);
    if (strcmp(mode, "cancelled_read_held") == 0) return cancelled_read_held(0);
    if (strcmp(mode, "cancelled_reads_yield") == 0) return cancelled_read_held(1);
    if (strcmp(mode, "pool_fiber_overlap") == 0) return pool_fiber_overlap();
    if (strcmp(mode, "pool_fiber_simulate") == 0) return pool_fiber_serial(1);
    if (strcmp(mode, "pool_fiber_one_thread") == 0) return pool_fiber_serial(0);
    if (strcmp(mode, "pool_fiber_cancel_and_5k") == 0) return pool_fiber_cancel_and_5k();
    if (strcmp(mode, "concurrent_cancel_stress") == 0) return concurrent_cancel_stress();
    if (strcmp(mode, "multi_carrier_stealing") == 0) return multi_carrier_stealing();
    if (strcmp(mode, "multi_carrier_races_and_cancels") == 0) return multi_carrier_races_and_cancels();
    if (strcmp(mode, "multi_carrier_nested_simulate") == 0) return multi_carrier_nested_simulate();
    if (strcmp(mode, "multi_carrier_cpu_scaling") == 0) return multi_carrier_cpu_scaling();
    if (strcmp(mode, "multi_carrier_timer_handoff") == 0) return multi_carrier_timer_handoff();
    if (strcmp(mode, "multi_carrier_local_cache_overflow") == 0) return multi_carrier_local_cache_overflow();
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
        setenv("BLORP_THREADS", "1", 1);
        /* Both open before either starts a task, so both pass choice 1's check. */
        static struct blorp_scope other;
        static struct blorp_task tasks[2];
        blorp_scope_open(&scope);
        blorp_scope_open(&other);
        blorp_scope_start(&scope, &tasks[0], nothing, NULL);
        blorp_scope_start(&other, &tasks[1], join_nothing, NULL);
        blorp_scope_wait(&scope);
    } else if (strcmp(mode, "admission_lost") == 0) {
        setenv("BLORP_THREADS", "1", 1);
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
    } else if (strcmp(mode, "nested_stuck") == 0) {
        setenv("BLORP_THREADS", "1", 1);
        static struct outer_waiter forever = {.run = await_never};
        static struct outer caller = {.body = wait_unended_current};
        blorp_blocking_start();
        blorp_scope_open(&scope);
        blorp_scope_start(&scope, &forever.task, outer_waiter_entry, &forever);
        blorp_scope_start(&scope, &caller.task, outer_entry, &caller);
        blorp_scope_wait(&scope);
    } else if (strcmp(mode, "outer_run_while_suspended") == 0) {
        setenv("BLORP_THREADS", "1", 1);
        static struct outer caller = {.body = misroute};
        blorp_scope_open(&scope);
        blorp_scope_start(&scope, &caller.task, outer_entry, &caller);
        blorp_scope_start(&scope, &misrouted.task, outer_entry, &misrouted);
        blorp_scope_wait(&scope);
    } else if (strcmp(mode, "simulated_two_roots") == 0) {
        run_in_scope(&task, two_roots, NULL);
    } else if (strcmp(mode, "simulate_holding_lock") == 0) {
        run_in_scope(&task, simulate_holding, NULL);
    } else if (strcmp(mode, "impure_off_fiber_under_simulate") == 0) {
        blorp_simulate(0, ask_from_another_thread, NULL);
    } else if (strcmp(mode, "claim_for_another") == 0) {
        setenv("BLORP_THREADS", "1", 1);
        static struct blorp_race race;
        static struct blorp_task tasks[2];
        blorp_race_open(&race, NULL);
        blorp_scope_start(&race.scope, &tasks[0], claim_for, &tasks[1]);
        blorp_scope_start(&race.scope, &tasks[1], nothing, NULL);
        (void)blorp_race_wait(&race);
    } else if (strcmp(mode, "claim_without_race") == 0) {
        run_in_scope(&task, claim_without_race, &task);
    } else if (strcmp(mode, "wait_out_of_order") == 0) {
        run_in_scope(&task, wait_outer_first, NULL);
    } else if (strcmp(mode, "input_finish_simulate_console_deadlock") == 0) {
        (void)input_finish_across_simulate(1);
    } else if (strcmp(mode, "simulate_off_fiber_live") == 0) {
        /* simulate off a fiber while an outermost scope's fiber is live: choice 1's check. */
        blorp_scope_open(&scope);
        blorp_scope_start(&scope, &task, nothing, NULL);
        blorp_simulate(0, nothing, NULL);
    } else {
        return 2;
    }
    return 7;
}
