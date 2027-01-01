/* Native probe of mock_header_runtime / mock_body_runtime integrated with JOIN_RUNTIME and SCHEDULER_RUNTIME:
 * thread-pool inheritance & worker slot restoration (across 1, 2, 4, 8 threads), impure fiber inheritance & sibling
 * isolation, race (`first:`) and `simulate` inheritance, carrier leapfrogging (`blorp_join_range` inside an impure
 * fiber), mock lookups skipping guard frames, and non-LIFO pop abort. Built under ASan/UBSan, -O2, and ThreadSanitizer. */
#define _POSIX_C_SOURCE 200809L
#define _XOPEN_SOURCE 700
#define _DEFAULT_SOURCE
#if defined(__APPLE__)
#define _DARWIN_C_SOURCE
#endif
#include <assert.h>
#ifdef NDEBUG
#error the cases keep their work inside assert, so NDEBUG would skip it
#endif
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "memory_runtime.c"
#include "thread_runtime.c"
#include "mock_header_runtime.c"
#include "join_runtime.c"
#include "process_helpers_runtime.c"
#include "clock_helpers_runtime.c"
#include "fiber_runtime.c"
#include "blocking_runtime.c"
#include "scheduler_runtime.c"
#include "mock_body_runtime.c"

enum { TARGET_A = 1u, TARGET_B = 2u };

typedef int64_t (*mock_int_invoke)(void *env, int64_t x);
struct mock_int_ops {
    mock_int_invoke invoke;
};

static int64_t add_env_invoke(void *env, int64_t x) {
    return x + (int64_t)(intptr_t)env;
}

static const struct mock_int_ops ADD_ENV_OPS = { add_env_invoke };

static int64_t target_a(int64_t x) {
    const struct blorp_frame *mf = blorp_mock_find(TARGET_A);
    if (mf != NULL) return ((const struct mock_int_ops *)mf->ops)->invoke(mf->environment, x);
    return x + 1;
}

static int64_t target_b(int64_t x) {
    const struct blorp_frame *mf = blorp_mock_find(TARGET_B);
    if (mf != NULL) return ((const struct mock_int_ops *)mf->ops)->invoke(mf->environment, x);
    return x + 2;
}

/* ---- 1. Thread pool inheritance & worker slot restoration ---- */

struct pool_map_job {
    int64_t *results;
};

static void pool_map_piece(void *raw, int64_t low, int64_t high) {
    struct pool_map_job *job = raw;
    for (int64_t i = low; i < high; i++) {
        job->results[i] = target_a(i) + target_b(i);
    }
}

static void case_pool_inheritance(void) {
    enum { N = 256 };
    int64_t results[N];
    struct pool_map_job job = { results };

    /* Push TARGET_A -> +100, run parallel map, verify all stolen & local pieces see it. */
    struct blorp_frame frame[1];
    frame[0] = (struct blorp_frame){ BLORP_FRAME_MOCK, TARGET_A, &ADD_ENV_OPS, (void *)(intptr_t)100, NULL, NULL, NULL };
    blorp_frame_push(&frame[0]);
    blorp_join_range(pool_map_piece, &job, N);
    blorp_frame_pop(&frame[0]);

    for (int64_t i = 0; i < N; i++) {
        assert(results[i] == (i + 100) + (i + 2));
    }

    /* Run unmocked on the SAME worker pool to prove every worker restored its slot to NULL! */
    blorp_join_range(pool_map_piece, &job, N);
    for (int64_t i = 0; i < N; i++) {
        assert(results[i] == (i + 1) + (i + 2));
    }
}

/* ---- 2. Impure fiber inheritance & sibling isolation ---- */

struct fiber_child_arg {
    int64_t override_a; /* 0 = do not push inner mock */
    int64_t expected;
    int64_t observed;
};

static void fiber_child_entry(void *raw) {
    struct fiber_child_arg *arg = raw;
    struct blorp_task *self = blorp_task_current();
    assert(self != NULL);

    if (arg->override_a != 0) {
        struct blorp_frame inner[1];
        inner[0] = (struct blorp_frame){ BLORP_FRAME_MOCK, TARGET_A, &ADD_ENV_OPS, (void *)(intptr_t)arg->override_a, NULL, NULL, NULL };
        blorp_frame_push(&inner[0]);
        /* Yield while inner mock is active so sibling fibers interleave on the carrier! */
        blorp_task_sleep(self, 0);
        int64_t v1 = target_a(5);
        blorp_task_sleep(self, 0);
        int64_t v2 = target_b(5);
        blorp_frame_pop(&inner[0]);
        arg->observed = v1 + v2;
    } else {
        blorp_task_sleep(self, 0);
        int64_t v1 = target_a(5);
        blorp_task_sleep(self, 0);
        int64_t v2 = target_b(5);
        arg->observed = v1 + v2;
    }
}

static void case_fiber_isolation(void) {
    struct blorp_frame outer[1];
    outer[0] = (struct blorp_frame){ BLORP_FRAME_MOCK, TARGET_A, &ADD_ENV_OPS, (void *)(intptr_t)100, NULL, NULL, NULL };
    blorp_frame_push(&outer[0]);

    struct blorp_scope scope;
    struct blorp_task tasks[4];
    struct fiber_child_arg args[4] = {
        { 0, 105 + 7, 0 },
        { 1000, 1005 + 7, 0 },
        { 0, 105 + 7, 0 },
        { 2000, 2005 + 7, 0 }
    };

    blorp_scope_open(&scope);
    for (int i = 0; i < 4; i++) {
        blorp_scope_start(&scope, &tasks[i], fiber_child_entry, &args[i]);
    }
    blorp_scope_wait(&scope);

    for (int i = 0; i < 4; i++) {
        assert(args[i].observed == args[i].expected);
    }
    /* Parent still sees its outer mock intact. */
    assert(target_a(5) == 105);

    blorp_frame_pop(&outer[0]);
    assert(target_a(5) == 6);
}

/* ---- 3. Carrier leapfrogging: parallel map inside an impure fiber ---- */

struct fiber_pool_arg {
    int64_t offset;
    int64_t sum;
};

static void fiber_pool_entry(void *raw) {
    struct fiber_pool_arg *arg = raw;
    struct blorp_task *self = blorp_task_current();
    assert(self != NULL);

    struct blorp_frame inner[1];
    inner[0] = (struct blorp_frame){ BLORP_FRAME_MOCK, TARGET_A, &ADD_ENV_OPS, (void *)(intptr_t)arg->offset, NULL, NULL, NULL };
    blorp_frame_push(&inner[0]);

    enum { N = 128 };
    int64_t results[N];
    struct pool_map_job job = { results };
    blorp_join_range(pool_map_piece, &job, N);

    int64_t total = 0;
    for (int64_t i = 0; i < N; i++) {
        assert(results[i] == (i + arg->offset) + (i + 2));
        total += results[i];
    }

    blorp_task_sleep(self, 0);
    assert(target_a(10) == 10 + arg->offset);
    blorp_frame_pop(&inner[0]);
    arg->sum = total;
}

static void case_fiber_pool_leapfrog(void) {
    struct blorp_frame outer[1];
    outer[0] = (struct blorp_frame){ BLORP_FRAME_MOCK, TARGET_A, &ADD_ENV_OPS, (void *)(intptr_t)50, NULL, NULL, NULL };
    blorp_frame_push(&outer[0]);

    struct blorp_scope scope;
    struct blorp_task t1, t2;
    struct fiber_pool_arg a1 = { 300, 0 };
    struct fiber_pool_arg a2 = { 700, 0 };

    blorp_scope_open(&scope);
    blorp_scope_start(&scope, &t1, fiber_pool_entry, &a1);
    blorp_scope_start(&scope, &t2, fiber_pool_entry, &a2);
    blorp_scope_wait(&scope);

    assert(a1.sum > 0);
    assert(a2.sum > a1.sum);
    assert(target_a(10) == 60);

    blorp_frame_pop(&outer[0]);
    assert(target_a(10) == 11);
}

/* ---- 4. Race (`first:`) and `simulate` inheritance ---- */

struct race_branch_arg {
    int64_t delay_ns;
    int64_t value;
    ptrdiff_t index;
};

static void race_branch_entry(void *raw) {
    struct race_branch_arg *arg = raw;
    struct blorp_task *self = blorp_task_current();
    assert(self != NULL);
    if (arg->delay_ns > 0) blorp_task_sleep(self, arg->delay_ns);
    int64_t v = target_a(10);
    if (blorp_race_claim(self, arg->index)) {
        arg->value = v;
    }
}

struct sim_arg {
    int64_t result;
};

static void sim_body_entry(void *raw) {
    struct sim_arg *arg = raw;
    struct blorp_race race;
    struct blorp_task b0, b1;
    struct race_branch_arg a0 = { 5000000, 0, 0 };
    struct race_branch_arg a1 = { 1000000, 0, 1 };

    blorp_race_open(&race, NULL);
    blorp_scope_start(&race.scope, &b0, race_branch_entry, &a0);
    blorp_scope_start(&race.scope, &b1, race_branch_entry, &a1);
    ptrdiff_t winner = blorp_race_wait(&race);
    assert(winner == 1);
    assert(a1.value == 510);
    arg->result = a1.value + target_a(1);
}

static void case_race_and_simulate(void) {
    struct blorp_frame outer[1];
    outer[0] = (struct blorp_frame){ BLORP_FRAME_MOCK, TARGET_A, &ADD_ENV_OPS, (void *)(intptr_t)500, NULL, NULL, NULL };
    blorp_frame_push(&outer[0]);

    struct sim_arg arg = { 0 };
    blorp_simulate(42, sim_body_entry, &arg);
    assert(arg.result == 510 + 501);

    blorp_frame_pop(&outer[0]);
    assert(target_a(10) == 11);
}

/* ---- 5. Mixed concurrent scope pool offload & inline fallback (5j) ---- */

struct mixed_pool_arg {
    int64_t pure_a;
    int64_t pure_b;
    int64_t fiber_val;
};

static void mixed_pure_first(void *raw) {
    struct mixed_pool_arg *arg = raw;
    arg->pure_a = target_a(7) + target_b(3);
}

static void mixed_pure_second(void *raw) {
    struct mixed_pool_arg *arg = raw;
    enum { N = 64 };
    int64_t results[N];
    struct pool_map_job job = { results };
    blorp_join_range(pool_map_piece, &job, N);
    int64_t sum = 0;
    for (int64_t i = 0; i < N; i++) sum += results[i];
    arg->pure_b = sum;
}

static void mixed_fiber_entry(void *raw) {
    struct mixed_pool_arg *arg = raw;
    struct blorp_task *self = blorp_task_current();
    assert(self != NULL);
    struct blorp_frame inner[1];
    inner[0] = (struct blorp_frame){ BLORP_FRAME_MOCK, TARGET_A, &ADD_ENV_OPS, (void *)(intptr_t)900, NULL, NULL, NULL };
    blorp_frame_push(&inner[0]);
    blorp_task_sleep(self, 0);
    arg->fiber_val = target_a(5);
    blorp_frame_pop(&inner[0]);
}

static void case_mixed_pool_scope(void) {
    struct blorp_frame outer[1];
    outer[0] = (struct blorp_frame){ BLORP_FRAME_MOCK, TARGET_A, &ADD_ENV_OPS, (void *)(intptr_t)200, NULL, NULL, NULL };
    blorp_frame_push(&outer[0]);

    struct blorp_scope scope;
    struct blorp_task fiber;
    struct blorp_pool_task pool_work;
    struct mixed_pool_arg arg = { 0, 0, 0 };

    blorp_scope_open(&scope);
    blorp_scope_start(&scope, &fiber, mixed_fiber_entry, &arg);
    blorp_scope_start_pool(&scope, &pool_work, mixed_pure_first, mixed_pure_second, &arg);
    blorp_scope_wait(&scope);

    assert(arg.pure_a == (7 + 200) + (3 + 2));
    int64_t expected_b = 0;
    for (int64_t i = 0; i < 64; i++) expected_b += (i + 200) + (i + 2);
    assert(arg.pure_b == expected_b);
    assert(arg.fiber_val == 905);
    assert(target_a(7) == 207);

    blorp_frame_pop(&outer[0]);

    /* Run unmocked mixed scope on the same worker pool to prove worker slots were restored. */
    struct mixed_pool_arg unmocked = { 0, 0, 0 };
    blorp_scope_open(&scope);
    blorp_scope_start(&scope, &fiber, mixed_fiber_entry, &unmocked);
    blorp_scope_start_pool(&scope, &pool_work, mixed_pure_first, mixed_pure_second, &unmocked);
    blorp_scope_wait(&scope);

    assert(unmocked.pure_a == (7 + 1) + (3 + 2));
    int64_t expected_unmocked_b = 0;
    for (int64_t i = 0; i < 64; i++) expected_unmocked_b += (i + 1) + (i + 2);
    assert(unmocked.pure_b == expected_unmocked_b);
    assert(unmocked.fiber_val == 905);
    assert(target_a(7) == 8);
}

static void mixed_sim_body(void *raw) {
    int64_t *out = raw;
    /* Push a fiber-local mock inside the simulated fiber, then open a mixed scope whose
     * pool work runs inline via blorp_pool_task_run_inline while blorp_task_running == NULL. */
    struct blorp_frame inner[1];
    inner[0] = (struct blorp_frame){ BLORP_FRAME_MOCK, TARGET_A, &ADD_ENV_OPS, (void *)(intptr_t)400, NULL, NULL, NULL };
    blorp_frame_push(&inner[0]);

    struct blorp_scope scope;
    struct blorp_task fiber;
    struct blorp_pool_task pool_work;
    struct mixed_pool_arg arg = { 0, 0, 0 };

    blorp_scope_open(&scope);
    blorp_scope_start(&scope, &fiber, mixed_fiber_entry, &arg);
    blorp_scope_start_pool(&scope, &pool_work, mixed_pure_first, mixed_pure_second, &arg);
    blorp_scope_wait(&scope);

    assert(arg.pure_a == (7 + 400) + (3 + 2));
    int64_t expected_b = 0;
    for (int64_t i = 0; i < 64; i++) expected_b += (i + 400) + (i + 2);
    assert(arg.pure_b == expected_b);
    assert(arg.fiber_val == 905);
    assert(target_a(7) == 407);

    blorp_frame_pop(&inner[0]);
    *out = target_a(7);
}

static void case_mixed_pool_simulate(void) {
    struct blorp_frame outer[1];
    outer[0] = (struct blorp_frame){ BLORP_FRAME_MOCK, TARGET_A, &ADD_ENV_OPS, (void *)(intptr_t)50, NULL, NULL, NULL };
    blorp_frame_push(&outer[0]);

    int64_t after_inner = 0;
    blorp_simulate(17, mixed_sim_body, &after_inner);
    assert(after_inner == 57);
    assert(target_a(7) == 57);

    blorp_frame_pop(&outer[0]);
    assert(target_a(7) == 8);
}

/* ---- 6. A mock lookup skips guard frames, whatever their id ---- */

static void case_guard_frames_skipped(void) {
    struct blorp_frame mock, guard;
    mock = (struct blorp_frame){ BLORP_FRAME_MOCK, TARGET_A, &ADD_ENV_OPS, (void *)(intptr_t)100, NULL, NULL, NULL };
    guard = (struct blorp_frame){ BLORP_FRAME_GUARD, TARGET_A, &ADD_ENV_OPS, (void *)(intptr_t)7, NULL, NULL, NULL };
    blorp_frame_push(&guard);
    assert(target_a(1) == 2);
    blorp_frame_pop(&guard);
    blorp_frame_push(&mock);
    blorp_frame_push(&guard);
    assert(target_a(1) == 101);
    blorp_frame_pop(&guard);
    blorp_frame_pop(&mock);
}

/* ---- 7. Non-LIFO pop aborts cleanly ---- */

static void case_non_lifo_abort(void) {
    struct blorp_frame f0, f1;
    f0 = (struct blorp_frame){ BLORP_FRAME_MOCK, TARGET_A, &ADD_ENV_OPS, (void *)(intptr_t)10, NULL, NULL, NULL };
    f1 = (struct blorp_frame){ BLORP_FRAME_MOCK, TARGET_B, &ADD_ENV_OPS, (void *)(intptr_t)20, NULL, NULL, NULL };
    blorp_frame_push(&f0);
    blorp_frame_push(&f1);
    /* Violates LIFO: must print error and abort(). */
    blorp_frame_pop(&f0);
}

int main(int argc, char **argv) {
    blorp_memory_start();
    blorp_blocking_start();
    (void)blorp_join_requested_threads();

    if (argc < 2) {
        fprintf(stderr, "missing case name\n");
        return 2;
    }
    const char *mode = argv[1];
    if (strcmp(mode, "pool_inheritance") == 0) {
        case_pool_inheritance();
    } else if (strcmp(mode, "fiber_isolation") == 0) {
        case_fiber_isolation();
    } else if (strcmp(mode, "fiber_pool_leapfrog") == 0) {
        case_fiber_pool_leapfrog();
    } else if (strcmp(mode, "race_and_simulate") == 0) {
        case_race_and_simulate();
    } else if (strcmp(mode, "mixed_pool_scope") == 0) {
        case_mixed_pool_scope();
    } else if (strcmp(mode, "mixed_pool_simulate") == 0) {
        case_mixed_pool_simulate();
    } else if (strcmp(mode, "guard_frames_skipped") == 0) {
        case_guard_frames_skipped();
    } else if (strcmp(mode, "non_lifo_abort") == 0) {
        case_non_lifo_abort();
    } else {
        fprintf(stderr, "unknown case: %s\n", mode);
        return 2;
    }
    return blorp_memory_finish(0);
}
