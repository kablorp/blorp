#if !defined(__APPLE__)
#define _POSIX_C_SOURCE 200809L
#endif
#include <assert.h>
#include <stdatomic.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "memory_runtime.c"
#include "string_runtime.c"
#include "frame_header_runtime.c"
#include "thread_runtime.c"
#include "join_runtime.c"
#include "fiber_runtime.c"
#include "process_helpers_runtime.c"
#include "clock_helpers_runtime.c"
#include "blocking_runtime.c"
#include "channel_header_runtime.c"
#include "region_header_runtime.c"
#include "workers_header_runtime.c"
#include "scheduler_runtime.c"
#include "frame_body_runtime.c"
#include "channel_runtime.c"
#include "region_runtime.c"
#include "workers_runtime.c"

static void set_carriers(const char *count_text) {
    if (setenv("BLORP_THREADS", count_text, 1) != 0) abort();
}

/* 1. Bound & O(limit) reaping across 1,000 launched tasks + limit <= 0 clamp. */
struct reap_state {
    int64_t limit;
    int64_t total;
    atomic_int_fast64_t live;
    atomic_int_fast64_t peak;
    atomic_int_fast64_t completed;
};

static void reap_task(const void *ops, void *argument) {
    (void)ops;
    struct reap_state *const st = argument;
    const int64_t now = atomic_fetch_add_explicit(&st->live, 1, memory_order_acq_rel) + 1;
    int64_t prev = atomic_load_explicit(&st->peak, memory_order_relaxed);
    while (now > prev && !atomic_compare_exchange_weak_explicit(&st->peak, &prev, now, memory_order_acq_rel, memory_order_relaxed)) {}
    blorp_task_yield(blorp_task_current());
    atomic_fetch_sub_explicit(&st->live, 1, memory_order_acq_rel);
    atomic_fetch_add_explicit(&st->completed, 1, memory_order_acq_rel);
}

static size_t count_scope_tasks(struct blorp_scope *scope) {
    size_t n = 0;
    blorp_kernel_lock(&blorp_tree_lock);
    for (struct blorp_task *t = scope->last; t != NULL; t = t->sibling) n++;
    blorp_kernel_unlock(&blorp_tree_lock);
    return n;
}

static void reap_body(struct blorp_worker_group *group, void *frame) {
    struct reap_state *const st = frame;
    const int64_t effective = st->limit < 1 ? 1 : st->limit;
    assert(group->limit == effective);
    size_t max_tasks = 0;
    for (int64_t i = 0; i < st->total; i++) {
        assert(blorp_workers_acquire(group, 1) == 1);
        blorp_workers_start_acquired(group, reap_task, NULL, st);
        const size_t cur = count_scope_tasks(&group->scope);
        if (cur > max_tasks) max_tasks = cur;
    }
    /* At most 2 * limit records, plus one finishing per other carrier and B(G)'s. */
    assert(max_tasks <= (size_t)(effective * 2 + blorp_carrier_count_get() + 1));
}

static void case_reap(int64_t limit, int64_t total) {
    struct reap_state st = { .limit = limit, .total = total };
    atomic_init(&st.live, 0);
    atomic_init(&st.peak, 0);
    atomic_init(&st.completed, 0);
    blorp_workers_run_scope(limit, reap_body, &st);
    const int64_t effective = limit < 1 ? 1 : limit;
    assert(atomic_load(&st.completed) == total);
    assert(atomic_load(&st.peak) <= effective);
    assert(atomic_load(&st.live) == 0);
}

static atomic_int counted, shared_arrived;

static void counting_task(const void *ops, void *argument) {
    (void)ops;
    (void)argument;
    atomic_fetch_add_explicit(&counted, 1, memory_order_relaxed);
}

static void cadence_body(struct blorp_worker_group *group, void *frame) {
    (void)frame;
    const size_t limit = (size_t)group->limit;
    size_t most = 0; /* launched tasks' records linked after a launch, without B(G)'s */
    for (size_t i = 0; i < 3 * limit + 2; i++) {
        assert(blorp_workers_acquire(group, 1) == 1);
        blorp_workers_start_acquired(group, counting_task, NULL, NULL);
        const size_t linked = count_scope_tasks(&group->scope) - 1;
        if (linked > most) most = linked;
        for (int finished = 0; !finished;) {
            blorp_task_yield(blorp_task_current());
            blorp_kernel_lock(&blorp_tree_lock);
            finished = group->scope.last->finished;
            blorp_kernel_unlock(&blorp_tree_lock);
        }
    }
    /* At limit 1 every launch frees; above it finished records outlast launches, but stay bounded. */
    assert(most >= limit && most <= (limit == 1 ? 1 : 2 * limit));
}

/* concurrent: tasks sharing a group launch at once, on several carriers. (A launched task cannot capture its group.) */
enum { SHARED_LIMIT = 8, SHARED_LAUNCHERS = 4, SHARED_LAUNCHES = 100 };

static void shared_launcher(void *argument) {
    struct blorp_worker_group *const group = argument;
    /* Start together, so launches overlap. A launcher with a carrier to itself spins rather than yields. */
    const int own_carrier = blorp_carrier_count_get() >= SHARED_LAUNCHERS;
    atomic_fetch_add_explicit(&shared_arrived, 1, memory_order_acq_rel);
    while (atomic_load_explicit(&shared_arrived, memory_order_acquire) < SHARED_LAUNCHERS) {
        if (!own_carrier) blorp_task_yield(blorp_task_current());
    }
    for (int i = 0; i < SHARED_LAUNCHES; i++) {
        assert(blorp_workers_acquire(group, 1) == 1);
        blorp_workers_start_acquired(group, counting_task, NULL, NULL);
        /* `limit` live, `limit` more per launcher while a walk waits for the lock, one finishing per carrier, B(G). */
        assert(count_scope_tasks(&group->scope) <=
               (SHARED_LAUNCHERS + 1) * SHARED_LIMIT + (size_t)blorp_carrier_count_get() + 1);
    }
}

static void shared_body(struct blorp_worker_group *group, void *frame) {
    (void)frame;
    struct blorp_scope scope;
    struct blorp_task launchers[SHARED_LAUNCHERS];
    blorp_scope_open(&scope);
    for (int i = 0; i < SHARED_LAUNCHERS; i++) blorp_scope_start(&scope, &launchers[i], shared_launcher, group);
    blorp_scope_wait(&scope);
}

/* 2. workers.run inline concurrency bound + acts_for inheritance on B(G). */
struct run_state {
    int64_t limit;
    int64_t callers;
    atomic_int_fast64_t active;
    atomic_int_fast64_t peak;
    atomic_int_fast64_t sum;
    struct blorp_task *expected_opener;
    struct blorp_worker_group *group;
};

struct run_caller_arg {
    struct run_state *st;
    int64_t id;
};

static void run_caller_fiber(void *argument) {
    struct run_caller_arg *const arg = argument;
    struct run_state *const st = arg->st;
    assert(blorp_workers_acquire(st->group, 0) == 1);
    const int64_t now = atomic_fetch_add_explicit(&st->active, 1, memory_order_acq_rel) + 1;
    int64_t prev = atomic_load_explicit(&st->peak, memory_order_relaxed);
    while (now > prev && !atomic_compare_exchange_weak_explicit(&st->peak, &prev, now, memory_order_acq_rel, memory_order_relaxed)) {}
    blorp_task_yield(blorp_task_current());
    atomic_fetch_add_explicit(&st->sum, arg->id, memory_order_relaxed);
    atomic_fetch_sub_explicit(&st->active, 1, memory_order_acq_rel);
    blorp_workers_release(st->group);
}

static void run_bound_body(struct blorp_worker_group *group, void *frame) {
    struct run_state *const st = frame;
    st->group = group;
    assert(group->body.acts_for == st->expected_opener);
    struct blorp_task *const tasks = calloc((size_t)st->callers, sizeof *tasks);
    struct run_caller_arg *const args = calloc((size_t)st->callers, sizeof *args);
    assert(tasks != NULL && args != NULL);
    struct blorp_scope scope;
    blorp_scope_open(&scope);
    for (int64_t i = 0; i < st->callers; i++) {
        args[i] = (struct run_caller_arg){ .st = st, .id = i + 1 };
        blorp_scope_start(&scope, &tasks[i], run_caller_fiber, &args[i]);
    }
    blorp_scope_wait(&scope);
    free(args);
    free(tasks);
}

static void run_outer_opener(void *argument) {
    struct run_state *const st = argument;
    st->expected_opener = blorp_task_current();
    blorp_workers_run_scope(st->limit, run_bound_body, st);
}

static void case_run_bound(void) {
    struct run_state st = { .limit = 4, .callers = 32 };
    atomic_init(&st.active, 0);
    atomic_init(&st.peak, 0);
    atomic_init(&st.sum, 0);
    struct blorp_scope root;
    struct blorp_task opener;
    blorp_scope_open(&root);
    blorp_scope_start(&root, &opener, run_outer_opener, &st);
    blorp_scope_wait(&root);
    assert(atomic_load(&st.peak) <= 4);
    assert(atomic_load(&st.sum) == (32 * 33) / 2);
}

/* 3. Cancellable workers.launch waiting on permit returns 0 with 0 allocs. */
struct cancel_state {
    struct blorp_worker_group *group;
    atomic_int holder_ready;
    atomic_int release_holder;
    atomic_int launch_started;
    atomic_int cancelled_count;
};

static void cancel_holder_task(const void *ops, void *argument) {
    (void)ops;
    struct cancel_state *const st = argument;
    atomic_store_explicit(&st->holder_ready, 1, memory_order_release);
    while (!atomic_load_explicit(&st->release_holder, memory_order_acquire)) blorp_task_yield(blorp_task_current());
}

static void cancel_never_runs(const void *ops, void *argument) {
    (void)ops;
    (void)argument;
    abort();
}

static void cancel_loser_branch(void *argument) {
    struct cancel_state *const st = argument;
    while (!atomic_load_explicit(&st->holder_ready, memory_order_acquire)) blorp_task_yield(blorp_task_current());
    atomic_store_explicit(&st->launch_started, 1, memory_order_release);
    if (blorp_workers_acquire(st->group, 1)) {
        blorp_workers_start_acquired(st->group, cancel_never_runs, NULL, NULL);
    } else {
        atomic_fetch_add_explicit(&st->cancelled_count, 1, memory_order_acq_rel);
    }
}

static void cancel_winner_branch(void *argument) {
    struct cancel_state *const st = argument;
    while (!atomic_load_explicit(&st->launch_started, memory_order_acquire)) blorp_task_yield(blorp_task_current());
    /* Wait until cancel_loser_branch is actually parked on group->waiting (no sleep race). */
    for (;;) {
        struct blorp_kernel_lock *const lock = blorp_workers_lock_of(st->group);
        blorp_kernel_lock(lock);
        const int parked = st->group->waiting.head != NULL;
        blorp_kernel_unlock(lock);
        if (parked) break;
        blorp_task_yield(blorp_task_current());
    }
    struct blorp_task *const self = blorp_task_current();
    blorp_race_decide(self->scope->race, 0);
}

static void cancel_body(struct blorp_worker_group *group, void *frame) {
    struct cancel_state *const st = frame;
    st->group = group;
    assert(blorp_workers_acquire(group, 1) == 1);
    blorp_workers_start_acquired(group, cancel_holder_task, NULL, st);
    struct blorp_race race;
    blorp_race_open(&race, NULL);
    struct blorp_task t0, t1;
    blorp_scope_start(&race.scope, &t0, cancel_winner_branch, st);
    blorp_scope_start(&race.scope, &t1, cancel_loser_branch, st);
    (void)blorp_race_wait(&race);
    atomic_store_explicit(&st->release_holder, 1, memory_order_release);
}

static void case_cancel_launch(void) {
    struct cancel_state st = {0};
    atomic_init(&st.holder_ready, 0);
    atomic_init(&st.release_holder, 0);
    atomic_init(&st.launch_started, 0);
    atomic_init(&st.cancelled_count, 0);
    blorp_workers_run_scope(1, cancel_body, &st);
    assert(atomic_load(&st.cancelled_count) == 1);
}

/* 4. Concurrent workers.map-style permit transfer at limit = 1 and limit = 2 (0 hold-and-wait). */
struct map_job {
    struct blorp_worker_group *group;
    int64_t count;
    atomic_int_fast64_t next;
    int64_t *results;
};

static void map_worker(void *argument) {
    struct map_job *const job = argument;
    for (;;) {
        const int64_t idx = atomic_fetch_add_explicit(&job->next, 1, memory_order_relaxed);
        if (idx >= job->count) break;
        blorp_task_yield(blorp_task_current());
        job->results[idx] = (idx + 1) * 3;
    }
    blorp_workers_release(job->group);
}

static void run_map_call(struct blorp_worker_group *group, int64_t count) {
    int64_t *const results = calloc((size_t)count, sizeof *results);
    assert(results != NULL);
    struct map_job job = { .group = group, .count = count, .results = results };
    atomic_init(&job.next, 0);
    int64_t workers = group->limit;
    if (workers > count) workers = count;
    if (workers == 1) {
        (void)blorp_workers_acquire(group, 0);
        map_worker(&job);
    } else {
        struct blorp_task *const tasks = calloc((size_t)workers, sizeof *tasks);
        assert(tasks != NULL);
        struct blorp_scope scope;
        blorp_scope_open(&scope);
        for (int64_t w = 0; w < workers; w++) {
            (void)blorp_workers_acquire(group, 0);
            if (atomic_load_explicit(&job.next, memory_order_relaxed) >= count) {
                blorp_workers_release(group);
                break;
            }
            blorp_scope_start(&scope, &tasks[w], map_worker, &job);
        }
        blorp_scope_wait(&scope);
        free(tasks);
    }
    for (int64_t i = 0; i < count; i++) assert(results[i] == (i + 1) * 3);
    free(results);
}

struct map_branch_arg {
    struct blorp_worker_group *group;
    int64_t count;
};

static void map_branch(void *argument) {
    struct map_branch_arg *const arg = argument;
    for (int round = 0; round < 4; round++) run_map_call(arg->group, arg->count);
}

static void map_body(struct blorp_worker_group *group, void *frame) {
    (void)frame;
    struct blorp_scope scope;
    struct blorp_task tasks[6];
    struct map_branch_arg args[6];
    blorp_scope_open(&scope);
    for (int i = 0; i < 6; i++) {
        args[i] = (struct map_branch_arg){ .group = group, .count = 25 };
        blorp_scope_start(&scope, &tasks[i], map_branch, &args[i]);
    }
    blorp_scope_wait(&scope);
}

static void case_concurrent_map(int64_t limit) {
    blorp_workers_run_scope(limit, map_body, NULL);
}

/* 5. Delta blorp_frame snapshot: inner stack frame pops before launched task runs,
      retaining & dropping its managed environment with 0 UAR and 0 leaks. */
struct frame_env {
    atomic_int refs;
    int64_t tag;
};

static void frame_env_retain(void *raw) {
    struct frame_env *const env = raw;
    atomic_fetch_add_explicit(&env->refs, 1, memory_order_relaxed);
}

static void frame_env_drop(void *raw, unsigned depth) {
    (void)depth;
    struct frame_env *const env = raw;
    if (atomic_fetch_sub_explicit(&env->refs, 1, memory_order_acq_rel) == 1) free(env);
}

struct delta_state {
    atomic_int inner_popped;
    atomic_int_fast64_t observed_sum;
    atomic_int ran;
};

static void delta_task(const void *ops, void *argument) {
    (void)ops;
    struct delta_state *const st = argument;
    while (!atomic_load_explicit(&st->inner_popped, memory_order_acquire)) blorp_task_yield(blorp_task_current());
    const struct blorp_frame *const head = blorp_frame_head();
    assert(head != NULL && head->id == 2u);
    const struct frame_env *const inner_env = head->environment;
    assert(inner_env->tag == 200);
    assert(head->prev != NULL && head->prev->id == 1u);
    const struct frame_env *const outer_env = head->prev->environment;
    assert(outer_env->tag == 100);
    atomic_fetch_add_explicit(&st->observed_sum, inner_env->tag + outer_env->tag, memory_order_relaxed);
    atomic_fetch_add_explicit(&st->ran, 1, memory_order_acq_rel);
}

static void delta_push_and_launch(struct blorp_worker_group *group, struct delta_state *st) {
    struct frame_env *const env = calloc(1, sizeof *env);
    assert(env != NULL);
    atomic_init(&env->refs, 1);
    env->tag = 200;
    struct blorp_frame inner = {
        BLORP_FRAME_GUARD, 2u, NULL, env, NULL, frame_env_retain, frame_env_drop
    };
    blorp_frame_push(&inner);
    for (int i = 0; i < 4; i++) {
        assert(blorp_workers_acquire(group, 1) == 1);
        blorp_workers_start_acquired(group, delta_task, NULL, st);
    }
    blorp_frame_pop(&inner);
    frame_env_drop(env, 0);
}

static void delta_body(struct blorp_worker_group *group, void *frame) {
    struct delta_state *const st = frame;
    delta_push_and_launch(group, st);
    /* Inner stack frame is now popped and caller's env ref dropped! */
    atomic_store_explicit(&st->inner_popped, 1, memory_order_release);
}

static void case_delta_frames(void) {
    struct frame_env *const outer_env = calloc(1, sizeof *outer_env);
    assert(outer_env != NULL);
    atomic_init(&outer_env->refs, 1);
    outer_env->tag = 100;
    struct blorp_frame outer = {
        BLORP_FRAME_GUARD, 1u, NULL, outer_env, NULL, frame_env_retain, frame_env_drop
    };
    blorp_frame_push(&outer);
    struct delta_state st = {0};
    atomic_init(&st.inner_popped, 0);
    atomic_init(&st.observed_sum, 0);
    atomic_init(&st.ran, 0);
    blorp_workers_run_scope(4, delta_body, &st);
    assert(atomic_load(&st.ran) == 4);
    assert(atomic_load(&st.observed_sum) == 4 * 300);
    assert(atomic_load(&outer_env->refs) == 1);
    blorp_frame_pop(&outer);
    frame_env_drop(outer_env, 0);
}

/* 6. B(G) I-Nest + dynamic launch/reap inside an ensemble region while parking on a channel. */
struct region_state {
    struct blorp_block *block;
    struct blorp_channel *channel;
    atomic_int_fast64_t sum;
};

static const struct blorp_site SITE_OP = { "workers_test.c", 1, 1, "ensemble" };
static const struct blorp_site SITE_LINES[2] = {
    { "workers_test.c", 2, 1, "producer" },
    { "workers_test.c", 3, 1, "consumer" }
};
static const struct blorp_ensemble_block_sites BLOCK_SITES = { &SITE_OP, SITE_LINES };

static void region_item_task(const void *ops, void *argument) {
    (void)ops;
    int64_t *const box = argument;
    struct region_state *const st = (struct region_state *)(uintptr_t)box[1];
    blorp_task_yield(blorp_task_current());
    atomic_fetch_add_explicit(&st->sum, box[0], memory_order_relaxed);
    free(box);
}

static void region_workers_body(struct blorp_worker_group *group, void *frame) {
    struct region_state *const st = frame;
    int64_t value = 0;
    while (blorp_channel_receive(st->channel, &value, &SITE_OP)) {
        assert(blorp_workers_acquire(group, 1) == 1);
        int64_t *const box = malloc(2 * sizeof *box);
        assert(box != NULL);
        box[0] = value;
        box[1] = (int64_t)(uintptr_t)st;
        blorp_workers_start_acquired(group, region_item_task, NULL, box);
    }
}

static void region_producer_line(void *argument) {
    struct region_state *const st = argument;
    for (int64_t i = 1; i <= 120; i++) {
        assert(blorp_channel_send(st->channel, &i, &SITE_OP) == 1);
    }
    blorp_block_line_done(st->block, 0);
}

static void region_consumer_line(void *argument) {
    struct region_state *const st = argument;
    blorp_workers_run_scope(4, region_workers_body, st);
    blorp_block_line_done(st->block, 1);
}

static void case_region_inest(void) {
    static const struct blorp_channel_type INT_TYPE = { sizeof(int64_t), NULL, NULL };
    static const size_t READERS[] = { 1 };
    static const struct blorp_channel_lines WIRING = { .writer = 0, .readers = READERS, .reader_count = 1, .name = "jobs" };
    struct blorp_task lines[2];
    struct blorp_channel channel;
    struct blorp_block block = { .tasks = lines, .channels = &channel, .channel_count = 1 };
    struct blorp_scope scope;
    struct blorp_line_channels index_lines[2];
    struct blorp_channel *index_entries[2];
    blorp_channel_open(&channel, &INT_TYPE, &WIRING, &block, 2);
    const struct blorp_line_index_storage idx = { index_lines, 2, index_entries, 2 };
    blorp_ensemble_block_open(&block, &scope, &BLOCK_SITES, idx);
    struct region_state st = { .block = &block, .channel = &channel };
    atomic_init(&st.sum, 0);
    blorp_scope_start(&scope, &lines[0], region_producer_line, &st);
    blorp_scope_start(&scope, &lines[1], region_consumer_line, &st);
    blorp_scope_wait(&scope);
    struct blorp_string *const report = blorp_ensemble_block_close(&block);
    assert(report == NULL);
    blorp_channel_close(&channel);
    assert(atomic_load(&st.sum) == (120 * 121) / 2);
}

/* 7. Deadlock across B(G) after dynamic launch/reap forces blorp_region_next_successor to walk group.scope->last. */
struct deadlock_state {
    struct blorp_block *block;
    struct blorp_channel *a;
    struct blorp_channel *b;
    atomic_int_fast64_t sum;
};

static void deadlock_item_task(const void *ops, void *argument) {
    (void)ops;
    int64_t *const box = argument;
    struct deadlock_state *const st = (struct deadlock_state *)(uintptr_t)box[1];
    blorp_task_yield(blorp_task_current());
    atomic_fetch_add_explicit(&st->sum, box[0], memory_order_relaxed);
    free(box);
}

static void deadlock_workers_body(struct blorp_worker_group *group, void *frame) {
    struct deadlock_state *const st = frame;
    for (int64_t i = 1; i <= 32; i++) {
        int64_t value = 0;
        assert(blorp_channel_receive(st->a, &value, &SITE_OP) == 1);
        assert(blorp_workers_acquire(group, 1) == 1);
        int64_t *const box = malloc(2 * sizeof *box);
        assert(box != NULL);
        box[0] = value;
        box[1] = (int64_t)(uintptr_t)st;
        blorp_workers_start_acquired(group, deadlock_item_task, NULL, box);
    }
    /* Both lines now send on unbuffered channels to each other -> cycle Line 0 -> Line 1 (group.scope) -> B(G) -> Line 0. */
    int64_t last = 99;
    assert(blorp_channel_send(st->b, &last, &SITE_OP) == 0);
}

static void deadlock_line_zero(void *argument) {
    struct deadlock_state *const st = argument;
    for (int64_t i = 1; i <= 32; i++) {
        assert(blorp_channel_send(st->a, &i, &SITE_OP) == 1);
    }
    int64_t last = 99;
    assert(blorp_channel_send(st->a, &last, &SITE_OP) == 0);
    blorp_block_line_done(st->block, 0);
}

static void deadlock_line_one(void *argument) {
    struct deadlock_state *const st = argument;
    blorp_workers_run_scope(4, deadlock_workers_body, st);
    blorp_block_line_done(st->block, 1);
}

static void case_region_deadlock_after_reap(void) {
    static const struct blorp_channel_type INT_TYPE = { sizeof(int64_t), NULL, NULL };
    static const size_t READERS_A[] = { 1 };
    static const size_t READERS_B[] = { 0 };
    static const struct blorp_channel_lines WIRING_A = { .writer = 0, .readers = READERS_A, .reader_count = 1, .name = "a" };
    static const struct blorp_channel_lines WIRING_B = { .writer = 1, .readers = READERS_B, .reader_count = 1, .name = "b" };
    struct blorp_task lines[2];
    struct blorp_channel channels[2];
    struct blorp_block block = { .tasks = lines, .channels = channels, .channel_count = 2 };
    struct blorp_scope scope;
    struct blorp_line_channels index_lines[2];
    struct blorp_channel *index_entries[4];
    blorp_channel_open(&channels[0], &INT_TYPE, &WIRING_A, &block, 0);
    blorp_channel_open(&channels[1], &INT_TYPE, &WIRING_B, &block, 0);
    const struct blorp_line_index_storage idx = { index_lines, 2, index_entries, 4 };
    blorp_ensemble_block_open(&block, &scope, &BLOCK_SITES, idx);
    struct deadlock_state st = { .block = &block, .a = &channels[0], .b = &channels[1] };
    atomic_init(&st.sum, 0);
    blorp_scope_start(&scope, &lines[0], deadlock_line_zero, &st);
    blorp_scope_start(&scope, &lines[1], deadlock_line_one, &st);
    blorp_scope_wait(&scope);
    struct blorp_string *const report = blorp_ensemble_block_close(&block);
    assert(report != NULL);
    blorp_string_release(report);
    blorp_channel_close(&channels[0]);
    blorp_channel_close(&channels[1]);
    assert(atomic_load(&st.sum) == (32 * 33) / 2);
}

int main(int argc, char **argv) {
    blorp_memory_start();
    if (argc < 3) {
        fprintf(stderr, "usage: workers_probe <mode> <carriers>\n");
        return 2;
    }
    set_carriers(argv[2]);
    if (strcmp(argv[1], "reap") == 0) {
        case_reap(4, 1000);
        case_reap(0, 20);
        case_reap(-3, 20);
        blorp_workers_run_scope(1, cadence_body, NULL);
        blorp_workers_run_scope(4, cadence_body, NULL);
    } else if (strcmp(argv[1], "shared_launch") == 0) {
        blorp_workers_run_scope(SHARED_LIMIT, shared_body, NULL);
        assert(atomic_load(&counted) == SHARED_LAUNCHERS * SHARED_LAUNCHES);
    } else if (strcmp(argv[1], "run_bound") == 0) {
        case_run_bound();
    } else if (strcmp(argv[1], "cancel_launch") == 0) {
        case_cancel_launch();
    } else if (strcmp(argv[1], "concurrent_map") == 0) {
        case_concurrent_map(1);
        case_concurrent_map(2);
    } else if (strcmp(argv[1], "delta_frames") == 0) {
        case_delta_frames();
    } else if (strcmp(argv[1], "region_inest") == 0) {
        case_region_inest();
        case_region_deadlock_after_reap();
    } else {
        fprintf(stderr, "unknown mode: %s\n", argv[1]);
        return 2;
    }
    return blorp_memory_finish(0);
}
