/* Direct C11 tests for TLS_GUARD_RUNTIME (ASan/UBSan, -O2, and ThreadSanitizer). */
#define _POSIX_C_SOURCE 200809L
#include "tls_guard_runtime.c"

#include <limits.h>
#include <pthread.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static void die(const char *msg) {
    fprintf(stderr, "tls_guard_test: FAIL: %s\n", msg);
    exit(1);
}

#define CHECK(cond) do { if (!(cond)) die(#cond); } while (0)

static void test_lifecycle_and_resize(void) {
    /* Table starts empty and frees completely when active drops to 0. */
    enum { N = 200 };
    int64_t handles[N];
    for (int i = 0; i < N; i++) {
        handles[i] = blorp_tls_guard_create();
        CHECK(handles[i] > 0);
        CHECK(blorp_tls_guard_bind(handles[i]) == 1);
        CHECK(blorp_tls_guard_claim_send(handles[i], 0, 3) == 1);
        CHECK(blorp_tls_guard_claim_recv(handles[i], 0) == 1);
    }
    /* Close all in reverse order and verify table frees (no leaks under ASan/LSan). */
    for (int i = N - 1; i >= 0; i--) {
        blorp_tls_guard_close(handles[i]);
        /* Double close is a safe no-op. */
        blorp_tls_guard_close(handles[i]);
    }
    CHECK(blorp_tls_guard_active == 0U);
    CHECK(blorp_tls_guard_table == NULL);
    CHECK(blorp_tls_guard_cap == 0U);

    /* Stale handles after full table free are rejected cleanly. */
    for (int i = 0; i < N; i++) {
        CHECK(blorp_tls_guard_bind(handles[i]) == 0);
        CHECK(blorp_tls_guard_claim_send(handles[i], 0, 1) == 0);
        CHECK(blorp_tls_guard_claim_final_send(handles[i], 0) == 0);
        CHECK(blorp_tls_guard_claim_recv(handles[i], 0) == 0);
        blorp_tls_guard_poison(handles[i]);
    }

    /* Creating again reallocates cleanly with fresh generations (ABA protection). */
    int64_t fresh = blorp_tls_guard_create();
    CHECK(fresh > 0);
    CHECK(fresh != handles[0]);
    CHECK(blorp_tls_guard_bind(handles[0]) == 0);
    CHECK(blorp_tls_guard_bind(fresh) == 1);
    blorp_tls_guard_close(fresh);
    CHECK(blorp_tls_guard_active == 0U);
    CHECK(blorp_tls_guard_table == NULL);

    /* Exhausting the 43-bit generation counter fails closed with 0 and NEVER wraps. */
    uint64_t saved_gen = blorp_tls_guard_next_gen;
    blorp_tls_guard_next_gen = BLORP_TLS_GUARD_MAX_GEN;
    int64_t last = blorp_tls_guard_create();
    CHECK(last > 0);
    CHECK(((uint64_t)last >> BLORP_TLS_GUARD_IDX_BITS) == BLORP_TLS_GUARD_MAX_GEN);
    CHECK(blorp_tls_guard_create() == 0);
    CHECK(blorp_tls_guard_active == 1U);
    blorp_tls_guard_close(last);
    CHECK(blorp_tls_guard_active == 0U);
    CHECK(blorp_tls_guard_table == NULL);
    /* Still fails closed without allocating when table is empty. */
    CHECK(blorp_tls_guard_create() == 0);
    CHECK(blorp_tls_guard_table == NULL);
    blorp_tls_guard_next_gen = saved_gen;
}

static void test_invalid_handles(void) {
    const int64_t bad[] = {
        0,
        -1,
        INT64_MIN,
        INT64_MAX,
        (int64_t)1, /* generation 0, slot 1 */
        (int64_t)((1ULL << BLORP_TLS_GUARD_IDX_BITS) | 999999ULL) /* out-of-range slot */
    };
    int64_t live = blorp_tls_guard_create();
    CHECK(live > 0);
    for (size_t i = 0; i < sizeof(bad) / sizeof(bad[0]); i++) {
        CHECK(blorp_tls_guard_bind(bad[i]) == 0);
        CHECK(blorp_tls_guard_claim_send(bad[i], 0, 1) == 0);
        CHECK(blorp_tls_guard_claim_final_send(bad[i], 0) == 0);
        CHECK(blorp_tls_guard_claim_recv(bad[i], 0) == 0);
        blorp_tls_guard_poison(bad[i]);
        blorp_tls_guard_close(bad[i]);
    }
    /* Invalid handle calls never touched the live slot. */
    CHECK(blorp_tls_guard_bind(live) == 1);
    blorp_tls_guard_close(live);
}

static void test_state_machine_and_overflow(void) {
    /* 1. UNBOUND rejects send/recv/final_send and poisons. */
    int64_t h = blorp_tls_guard_create();
    CHECK(blorp_tls_guard_claim_send(h, 0, 1) == 0);
    CHECK(blorp_tls_guard_bind(h) == 0); /* poisoned */
    blorp_tls_guard_close(h);

    /* 2. Double bind fails and poisons a live guard. */
    h = blorp_tls_guard_create();
    CHECK(blorp_tls_guard_bind(h) == 1);
    CHECK(blorp_tls_guard_bind(h) == 0);
    CHECK(blorp_tls_guard_claim_send(h, 0, 1) == 0); /* poisoned */
    blorp_tls_guard_close(h);

    /* 3. Monotonic send, zero-count live check, stale rejection, and poisoning. */
    h = blorp_tls_guard_create();
    CHECK(blorp_tls_guard_bind(h) == 1);
    CHECK(blorp_tls_guard_claim_send(h, 0, 0) == 1); /* empty data allowed on live */
    CHECK(blorp_tls_guard_claim_send(h, 0, 4) == 1); /* seq 0 -> 4 */
    CHECK(blorp_tls_guard_claim_send(h, 4, 0) == 1); /* empty at seq 4 */
    CHECK(blorp_tls_guard_claim_send(h, 4, 2) == 1); /* seq 4 -> 6 */
    /* Stale seq 0 fails and poisons immediately. */
    CHECK(blorp_tls_guard_claim_send(h, 0, 1) == 0);
    /* Even matching seq 6 or count 0 is now rejected because guard is DEAD. */
    CHECK(blorp_tls_guard_claim_send(h, 6, 0) == 0);
    CHECK(blorp_tls_guard_claim_send(h, 6, 1) == 0);
    CHECK(blorp_tls_guard_claim_final_send(h, 6) == 0);
    CHECK(blorp_tls_guard_claim_recv(h, 0) == 0);
    blorp_tls_guard_close(h);

    /* 4. Overflow and negative guards in claim_send. */
    h = blorp_tls_guard_create();
    CHECK(blorp_tls_guard_bind(h) == 1);
    CHECK(blorp_tls_guard_claim_send(h, -1, 1) == 0);
    blorp_tls_guard_close(h);

    h = blorp_tls_guard_create();
    CHECK(blorp_tls_guard_bind(h) == 1);
    CHECK(blorp_tls_guard_claim_send(h, 0, -1) == 0);
    blorp_tls_guard_close(h);

    h = blorp_tls_guard_create();
    CHECK(blorp_tls_guard_bind(h) == 1);
    CHECK(blorp_tls_guard_claim_send(h, 0, INT64_MAX - 1) == 1);
    CHECK(blorp_tls_guard_claim_send(h, INT64_MAX - 1, 2) == 0); /* would overflow INT64_MAX */
    CHECK(blorp_tls_guard_claim_send(h, INT64_MAX - 1, 1) == 0); /* already poisoned */
    blorp_tls_guard_close(h);

    /* 5. claim_final_send succeeds once on matching seq and transitions LIVE -> DEAD. */
    h = blorp_tls_guard_create();
    CHECK(blorp_tls_guard_bind(h) == 1);
    CHECK(blorp_tls_guard_claim_send(h, 0, 1) == 1);
    CHECK(blorp_tls_guard_claim_final_send(h, 1) == 1);
    CHECK(blorp_tls_guard_claim_final_send(h, 2) == 0);
    CHECK(blorp_tls_guard_claim_final_send(h, 1) == 0);
    CHECK(blorp_tls_guard_claim_send(h, 2, 1) == 0);
    CHECK(blorp_tls_guard_claim_recv(h, 0) == 0);
    blorp_tls_guard_close(h);

    /* 6. claim_final_send with STALE seq returns 0 AND poisons LIVE -> DEAD. */
    h = blorp_tls_guard_create();
    CHECK(blorp_tls_guard_bind(h) == 1);
    CHECK(blorp_tls_guard_claim_send(h, 0, 1) == 1);
    CHECK(blorp_tls_guard_claim_final_send(h, 0) == 0); /* stale seq 0 */
    CHECK(blorp_tls_guard_claim_final_send(h, 1) == 0); /* poisoned! */
    CHECK(blorp_tls_guard_claim_send(h, 1, 1) == 0);    /* poisoned! */
    blorp_tls_guard_close(h);

    /* 7. claim_final_send at INT64_MAX cannot advance without overflow. */
    h = blorp_tls_guard_create();
    CHECK(blorp_tls_guard_bind(h) == 1);
    CHECK(blorp_tls_guard_claim_send(h, 0, INT64_MAX) == 1);
    CHECK(blorp_tls_guard_claim_final_send(h, INT64_MAX) == 0);
    blorp_tls_guard_close(h);

    /* 8. claim_recv advances monotonically, decoupled from send_seq, and poisons on stale. */
    h = blorp_tls_guard_create();
    CHECK(blorp_tls_guard_bind(h) == 1);
    CHECK(blorp_tls_guard_claim_recv(h, 0) == 1);
    CHECK(blorp_tls_guard_claim_recv(h, 1) == 1);
    CHECK(blorp_tls_guard_claim_send(h, 0, 2) == 1);
    CHECK(blorp_tls_guard_claim_recv(h, 2) == 1);
    CHECK(blorp_tls_guard_claim_recv(h, 1) == 0); /* stale recv_step -> poisons */
    CHECK(blorp_tls_guard_claim_recv(h, 3) == 0); /* dead */
    CHECK(blorp_tls_guard_claim_send(h, 2, 1) == 0); /* dead */
    blorp_tls_guard_close(h);

    /* 9. poison marks LIVE and UNBOUND dead. */
    h = blorp_tls_guard_create();
    blorp_tls_guard_poison(h);
    CHECK(blorp_tls_guard_bind(h) == 0);
    blorp_tls_guard_close(h);

    h = blorp_tls_guard_create();
    CHECK(blorp_tls_guard_bind(h) == 1);
    blorp_tls_guard_poison(h);
    CHECK(blorp_tls_guard_claim_send(h, 0, 1) == 0);
    CHECK(blorp_tls_guard_claim_final_send(h, 0) == 0);
    CHECK(blorp_tls_guard_claim_recv(h, 0) == 0);
    blorp_tls_guard_close(h);
}

struct race_args {
    int64_t shared_handle;
    int id;
    int wins;
};

static void *shared_claim_worker(void *arg) {
    struct race_args *a = (struct race_args *)arg;
    a->wins = blorp_tls_guard_claim_send(a->shared_handle, 0, 1);
    return NULL;
}

static void *churn_worker(void *arg) {
    int id = *(int *)arg;
    enum { BATCH = 20 };
    int64_t local[BATCH];
    for (int round = 0; round < 30; round++) {
        for (int i = 0; i < BATCH; i++) {
            local[i] = blorp_tls_guard_create();
            CHECK(local[i] > 0);
            CHECK(blorp_tls_guard_bind(local[i]) == 1);
            CHECK(blorp_tls_guard_claim_send(local[i], 0, 2) == 1);
            CHECK(blorp_tls_guard_claim_recv(local[i], 0) == 1);
            if (((i + round + id) & 1) == 0) {
                CHECK(blorp_tls_guard_claim_final_send(local[i], 2) == 1);
            } else {
                blorp_tls_guard_poison(local[i]);
            }
        }
        for (int i = 0; i < BATCH; i++) {
            blorp_tls_guard_close(local[i]);
        }
    }
    return NULL;
}

static void test_concurrent_stress(void) {
    /* 1. Exactly one of 8 racing threads wins claim_send(0, 1) on a shared handle. */
    for (int trial = 0; trial < 40; trial++) {
        int64_t h = blorp_tls_guard_create();
        CHECK(h > 0);
        CHECK(blorp_tls_guard_bind(h) == 1);
        pthread_t threads[8];
        struct race_args args[8];
        for (int i = 0; i < 8; i++) {
            args[i].shared_handle = h;
            args[i].id = i;
            args[i].wins = 0;
            CHECK(pthread_create(&threads[i], NULL, shared_claim_worker, &args[i]) == 0);
        }
        int total_wins = 0;
        for (int i = 0; i < 8; i++) {
            CHECK(pthread_join(threads[i], NULL) == 0);
            total_wins += args[i].wins;
        }
        CHECK(total_wins == 1);
        blorp_tls_guard_close(h);
    }

    /* 2. 8 threads simultaneously create >64 guards (forcing resizes) and close to active==0. */
    for (int wave = 0; wave < 4; wave++) {
        pthread_t threads[8];
        int ids[8];
        for (int i = 0; i < 8; i++) {
            ids[i] = i;
            CHECK(pthread_create(&threads[i], NULL, churn_worker, &ids[i]) == 0);
        }
        for (int i = 0; i < 8; i++) {
            CHECK(pthread_join(threads[i], NULL) == 0);
        }
        CHECK(blorp_tls_guard_active == 0U);
        CHECK(blorp_tls_guard_table == NULL);
    }
}

int main(int argc, char **argv) {
    if (argc < 2) die("missing mode");
    const char *mode = argv[1];
    if (strcmp(mode, "lifecycle_and_resize") == 0) {
        test_lifecycle_and_resize();
    } else if (strcmp(mode, "invalid_handles") == 0) {
        test_invalid_handles();
    } else if (strcmp(mode, "state_machine_and_overflow") == 0) {
        test_state_machine_and_overflow();
    } else if (strcmp(mode, "concurrent_stress") == 0) {
        test_concurrent_stress();
    } else {
        die("unknown mode");
    }
    return 0;
}
