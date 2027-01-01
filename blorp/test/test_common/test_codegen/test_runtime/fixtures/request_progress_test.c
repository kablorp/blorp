/* Direct C11 tests of the progress operations (ASan/UBSan, -O2 and
 * ThreadSanitizer). Each case is one argument; a case that passes returns 0 and
 * prints nothing of its own. In the included runtime calloc is renamed, so a case
 * can refuse a new segment, and atomic_exchange, so a case can run another
 * operation just before one takes ownership of a buffer. */
#define _POSIX_C_SOURCE 200809L
#include <assert.h>
#include <pthread.h>
#include <sched.h>
#include <stdatomic.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static void *probe_calloc(size_t count, size_t size);
static void probe_overlap(void);
#define calloc(count, size) probe_calloc(count, size)
#undef atomic_exchange
#define atomic_exchange(object, value) (probe_overlap(), atomic_exchange_explicit((object), (value), memory_order_seq_cst))
#include "request_progress_runtime.c"
#undef calloc

#define CHECK(condition)                                                        \
    do {                                                                        \
        if (!(condition)) {                                                     \
            fprintf(stderr, "request_progress_test:%d: %s\n", __LINE__, #condition); \
            exit(1);                                                            \
        }                                                                       \
    } while (0)

typedef struct blorp_l_0_b *bytes_list;

static int refused_segments;

/* Run once, just before the next exchange, by the thread that sets it. */
static _Thread_local void (*overlapping)(void);

static void probe_overlap(void) {
    void (*const run)(void) = overlapping;
    overlapping = NULL;
    if (run != NULL) run();
}

static void *probe_calloc(size_t count, size_t size) {
    if (refused_segments > 0) {
        refused_segments--;
        return NULL;
    }
    return calloc(count, size);
}

BLORP_STATIC_LIST(constant_bytes, blorp_l_0_b, uint8_t, 3, {'a', 'b', 'c'});

static bytes_list new_bytes(const char *text) {
    const size_t length = strlen(text);
    bytes_list bytes = blorp_memory_allocate(sizeof *bytes + length + 1);
    CHECK(bytes != NULL);
    atomic_init(&bytes->references, 1);
    bytes->length = (int64_t)length;
    bytes->capacity = length + 1;
    memcpy(bytes->values, text, length);
    return bytes;
}

static int64_t opened(void) {
    int64_t handle = 0, error = 7;
    CHECK(blorp_progress_open(&handle, &error));
    CHECK(handle > 0 && error == 7);
    return handle;
}

static int refused_open(void) {
    int64_t handle = 41, error = 7;
    const int refused = !blorp_progress_open(&handle, &error);
    return refused && handle == 41 && error == 0;
}

static void closed(int64_t handle) {
    int64_t error = 7;
    CHECK(blorp_progress_close(handle, &error));
    CHECK(error == 7);
}

static void set_count(int64_t handle, int64_t index, int64_t value) {
    int64_t error = 7;
    CHECK(blorp_progress_set_count(handle, index, value, &error));
}

static int64_t count_of(int64_t handle, int64_t index) {
    int64_t value = 0, error = 7;
    CHECK(blorp_progress_count(handle, index, &value, &error));
    return value;
}

/* Keeps `bytes` and drops the caller's reference, as a program's last use does. */
static void store(int64_t handle, bytes_list bytes) {
    int64_t error = 7;
    CHECK(blorp_progress_put_unread(handle, bytes, &error));
    blorp_list_drop_0_b(bytes);
}

/* A live state with nothing stored gives the empty List. */
static void takes_empty(int64_t handle) {
    int64_t error = 7;
    bytes_list taken = NULL;
    CHECK(blorp_progress_take_unread(handle, &taken, &error));
    CHECK(taken == (bytes_list)&blorp_list_empty_0_b && error == 7);
    blorp_list_drop_0_b(taken);
}

/* Every operation on `handle` fails, and writes nothing but the error. */
static void finds_nothing(int64_t handle) {
    int64_t value = 41, error = 7;
    CHECK(!blorp_progress_count(handle, 0, &value, &error));
    CHECK(value == 41 && error == 0);
    error = 7;
    CHECK(!blorp_progress_set_count(handle, 0, 9, &error));
    CHECK(error == 0);
    bytes_list taken = NULL;
    error = 7;
    CHECK(!blorp_progress_take_unread(handle, &taken, &error));
    CHECK(taken == NULL && error == 0);
    bytes_list bytes = new_bytes("stray");
    error = 7;
    CHECK(!blorp_progress_put_unread(handle, bytes, &error));
    CHECK(error == 0);
    CHECK(atomic_load(&bytes->references) == 1);
    blorp_list_drop_0_b(bytes);
    error = 7;
    CHECK(!blorp_progress_close(handle, &error));
    CHECK(error == 0);
}

static void test_counts(void) {
    const int64_t handle = opened();
    for (int64_t index = 0; index < 4; index++) CHECK(count_of(handle, index) == 0);
    for (int64_t index = 0; index < 4; index++) set_count(handle, index, INT64_MIN + index);
    const int64_t outside[] = {-1, 4, INT64_MIN, INT64_MAX, INT64_C(1) << 32};
    for (size_t i = 0; i < sizeof outside / sizeof *outside; i++) {
        int64_t value = 41, error = 7;
        CHECK(!blorp_progress_count(handle, outside[i], &value, &error));
        CHECK(value == 41 && error == 0);
        error = 7;
        CHECK(!blorp_progress_set_count(handle, outside[i], 9, &error));
        CHECK(error == 0);
    }
    for (int64_t index = 0; index < 4; index++) CHECK(count_of(handle, index) == INT64_MIN + index);
    store(handle, new_bytes("counted"));
    closed(handle);
}

static void test_unread(void) {
    const int64_t handle = opened();
    takes_empty(handle);

    bytes_list bytes = new_bytes("unread");
    int64_t error = 7;
    CHECK(blorp_progress_put_unread(handle, bytes, &error));
    CHECK(atomic_load(&bytes->references) == 2);
    blorp_list_drop_0_b(bytes);
    bytes_list taken = NULL;
    CHECK(blorp_progress_take_unread(handle, &taken, &error));
    CHECK(taken == bytes && atomic_load(&taken->references) == 1);
    CHECK(taken->length == 6 && memcmp(taken->values, "unread", 6) == 0);
    takes_empty(handle);
    blorp_list_drop_0_b(taken);

    /* A second buffer replaces the first, and the same one twice is kept once. */
    store(handle, new_bytes("first"));
    bytes_list second = new_bytes("second");
    CHECK(blorp_progress_put_unread(handle, second, &error));
    CHECK(blorp_progress_put_unread(handle, second, &error));
    CHECK(atomic_load(&second->references) == 2);
    blorp_list_drop_0_b(second);

    /* An empty buffer is kept as none, and releases what was there. */
    store(handle, new_bytes(""));
    takes_empty(handle);
    CHECK(blorp_progress_put_unread(handle, (bytes_list)&blorp_list_empty_0_b, &error));
    takes_empty(handle);
    closed(handle);
}

/* A constant's List is counted as any other, so the leak check stays balanced. */
static void test_constant_bytes(void) {
    blorp_list_drop_0_b(new_bytes("counted"));
    const int64_t handle = opened();
    int64_t error = 7;
    CHECK(blorp_progress_put_unread(handle, &constant_bytes.value, &error));
    bytes_list taken = NULL;
    CHECK(blorp_progress_take_unread(handle, &taken, &error));
    CHECK(taken == &constant_bytes.value);
    blorp_list_drop_0_b(taken);

    blorp_list_dup_0_b(&constant_bytes.value);
    store(handle, &constant_bytes.value);
    store(handle, new_bytes("replacement"));
    blorp_list_dup_0_b(&constant_bytes.value);
    store(handle, &constant_bytes.value);
    closed(handle);
}

static void test_close_and_reuse(void) {
    const int64_t first = opened();
    set_count(first, 2, 5);
    store(first, new_bytes("left behind"));
    closed(first);
    finds_nothing(first);

    const int64_t second = opened();
    CHECK(second != first);
    /* The same slot, with a new generation and nothing carried over. */
    CHECK((second & (BLORP_PROGRESS_SLOTS - 1)) == (first & (BLORP_PROGRESS_SLOTS - 1)));
    CHECK(count_of(second, 2) == 0);
    takes_empty(second);
    set_count(second, 2, 6);
    finds_nothing(first);
    CHECK(count_of(second, 2) == 6);
    closed(second);

    /* Each closed slot is reused before a new one is made. */
    enum { STATES = 8 };
    int64_t handles[STATES];
    for (int i = 0; i < STATES; i++) handles[i] = opened();
    const uint32_t made = blorp_progress_slots;
    for (int i = 0; i < STATES; i++) closed(handles[i]);
    for (int i = 0; i < STATES; i++) handles[i] = opened();
    CHECK(blorp_progress_slots == made);
    for (int i = 0; i < STATES; i++) closed(handles[i]);
}

static int64_t overlapped;

static void close_overlapped(void) { closed(overlapped); }

static void take_overlapped(void) {
    int64_t error = 7;
    bytes_list taken = NULL;
    CHECK(blorp_progress_take_unread(overlapped, &taken, &error));
    blorp_list_drop_0_b(taken);
}

/* A use of a live handle that another use of it interrupts. */
static void test_overlaps(void) {
    /* A close between a put's lookup and its store leaves the bytes in the free
     * slot, and the next open releases them. */
    overlapped = opened();
    const int64_t slot = overlapped & (BLORP_PROGRESS_SLOTS - 1);
    bytes_list bytes = new_bytes("late");
    int64_t error = 7;
    overlapping = close_overlapped;
    (void)blorp_progress_put_unread(overlapped, bytes, &error);
    CHECK(overlapping == NULL && atomic_load(&bytes->references) == 2);
    const int64_t next = opened();
    CHECK((next & (BLORP_PROGRESS_SLOTS - 1)) == slot);
    CHECK(atomic_load(&bytes->references) == 1);
    takes_empty(next);
    blorp_list_drop_0_b(bytes);

    /* Of two takes, one owns the buffer. */
    overlapped = next;
    store(next, new_bytes("once"));
    bytes_list taken = NULL;
    overlapping = take_overlapped;
    CHECK(blorp_progress_take_unread(next, &taken, &error));
    CHECK(taken->length == 0 && overlapping == NULL);
    blorp_list_drop_0_b(taken);
    closed(next);
}

static void test_invalid_handles(void) {
    const int64_t live = opened();
    const int64_t free_slot = opened();
    closed(free_slot);
    set_count(live, 0, 11);
    store(live, new_bytes("kept"));
    const int64_t next_generation = INT64_C(1) << BLORP_PROGRESS_SLOT_BITS;
    const int64_t bad[] = {
        0,
        -1,
        INT64_MIN,
        INT64_MAX,
        1,                                          /* generation 0 */
        free_slot & (BLORP_PROGRESS_SLOTS - 1),     /* a free slot's generation, 0 */
        live + next_generation,                     /* the live slot, another generation */
        live - next_generation,
        live | INT64_MIN,
        next_generation | (BLORP_PROGRESS_SLOTS - 1), /* no segment */
        next_generation | 200,                      /* a slot never opened */
    };
    for (size_t i = 0; i < sizeof bad / sizeof *bad; i++) finds_nothing(bad[i]);
    CHECK(count_of(live, 0) == 11);
    bytes_list taken = NULL;
    int64_t error = 7;
    CHECK(blorp_progress_take_unread(live, &taken, &error));
    CHECK(taken->length == 4);
    blorp_list_drop_0_b(taken);
    closed(live);
}

static void test_segments(void) {
    enum { STATES = 600 };
    static int64_t handles[STATES];
    for (int i = 0; i < STATES; i++) {
        handles[i] = opened();
        set_count(handles[i], 1, i);
    }
    for (int i = 0; i < STATES; i++) CHECK(count_of(handles[i], 1) == i);
    store(handles[STATES - 1], new_bytes("third segment"));
    for (int i = 0; i < STATES; i++) closed(handles[i]);
    for (int i = 0; i < STATES; i++) finds_nothing(handles[i]);
}

/* Each way of running out fails the open and loses no slot. */
static void test_limits(void) {
    blorp_list_drop_0_b(new_bytes("counted"));

    refused_segments = 1;
    CHECK(refused_open());
    CHECK(blorp_progress_slots == 0);
    const int64_t held = opened();

    /* Every slot made: only a closed one can be opened. */
    const uint32_t made = blorp_progress_slots;
    blorp_progress_slots = BLORP_PROGRESS_SLOTS;
    CHECK(refused_open());
    closed(held);
    const int64_t reused = opened();
    CHECK(refused_open());
    closed(reused);
    blorp_progress_slots = made;

    /* The last generation and the last slot make the largest handle. */
    const uint64_t next = blorp_progress_next_generation;
    static int64_t last[BLORP_PROGRESS_SEGMENT_SLOTS];
    blorp_progress_free = BLORP_PROGRESS_NO_SLOT;
    blorp_progress_slots = BLORP_PROGRESS_SLOTS - BLORP_PROGRESS_SEGMENT_SLOTS;
    blorp_progress_next_generation = BLORP_PROGRESS_MAX_GENERATION - (BLORP_PROGRESS_SEGMENT_SLOTS - 1);
    for (uint32_t i = 0; i < BLORP_PROGRESS_SEGMENT_SLOTS; i++) last[i] = opened();
    CHECK(last[BLORP_PROGRESS_SEGMENT_SLOTS - 1] == INT64_MAX);
    set_count(INT64_MAX, 3, 8);
    CHECK(count_of(INT64_MAX, 3) == 8);

    /* No generation left, even with a free slot: none is used twice. */
    closed(INT64_MAX);
    const uint32_t free_slot = blorp_progress_free;
    CHECK(refused_open());
    CHECK(refused_open());
    CHECK(blorp_progress_free == free_slot);
    finds_nothing(INT64_MAX);
    for (uint32_t i = 0; i + 1 < BLORP_PROGRESS_SEGMENT_SLOTS; i++) closed(last[i]);
    blorp_progress_next_generation = next;
}

enum { THREADS = 8, ROUNDS = 300, HELD = 64 };

/* Closed handles, published for every thread to try. */
static _Atomic int64_t stale[THREADS * HELD];

static void try_stale(int64_t handle) {
    int64_t value = 0, error = 0;
    bytes_list taken = NULL;
    CHECK(!blorp_progress_count(handle, 0, &value, &error));
    CHECK(!blorp_progress_set_count(handle, 0, -1, &error));
    CHECK(!blorp_progress_take_unread(handle, &taken, &error));
    CHECK(!blorp_progress_close(handle, &error));
}

static void *race(void *argument) {
    const int thread = (int)(intptr_t)argument;
    int64_t handles[HELD];
    for (int round = 0; round < ROUNDS; round++) {
        for (int i = 0; i < HELD; i++) {
            handles[i] = opened();
            set_count(handles[i], 0, handles[i]);
            store(handles[i], new_bytes("raced"));
        }
        for (int i = 0; i < THREADS * HELD; i++) {
            const int64_t handle = atomic_load_explicit(&stale[i], memory_order_acquire);
            if (handle != 0) try_stale(handle);
        }
        for (int i = 0; i < HELD; i++) {
            int64_t error = 0;
            bytes_list taken = NULL;
            CHECK(count_of(handles[i], 0) == handles[i]);
            CHECK(blorp_progress_take_unread(handles[i], &taken, &error));
            CHECK(taken->length == 5);
            blorp_list_drop_0_b(taken);
            closed(handles[i]);
            atomic_store_explicit(&stale[thread * HELD + i], handles[i], memory_order_release);
        }
    }
    return NULL;
}

static void test_race(void) {
    pthread_t threads[THREADS];
    for (int i = 0; i < THREADS; i++) CHECK(pthread_create(&threads[i], NULL, race, (void *)(intptr_t)i) == 0);
    for (int i = 0; i < THREADS; i++) CHECK(pthread_join(threads[i], NULL) == 0);
}

enum { SHARERS = 4, SHARED_ROUNDS = 5000 };

static atomic_int arrived, phase;
static _Atomic int64_t shared;
static atomic_int closes;

/* Returns when all sharers have arrived, so that their next calls overlap. */
static void meet(void) {
    const int before = atomic_load(&phase);
    if (atomic_fetch_add(&arrived, 1) == SHARERS - 1) {
        atomic_store(&arrived, 0);
        atomic_fetch_add(&phase, 1);
    } else {
        while (atomic_load(&phase) == before) sched_yield();
    }
}

static void take_shared(int64_t handle) {
    int64_t error = 0;
    bytes_list taken = NULL;
    if (blorp_progress_take_unread(handle, &taken, &error)) {
        CHECK(taken->length == 0 || taken->length == 6);
        blorp_list_drop_0_b(taken);
    }
}

/* What one thread does with a handle that others are using and closing. */
static void use_shared(int64_t handle, int sharer) {
    int64_t error = 0, value = 0;
    bytes_list bytes = new_bytes("shared");
    (void)blorp_progress_put_unread(handle, bytes, &error);
    blorp_list_drop_0_b(bytes);
    (void)blorp_progress_set_count(handle, 0, sharer, &error);
    (void)blorp_progress_count(handle, 0, &value, &error);
    take_shared(handle);
}

/* Only memory safety is promised here: a use can reach the slot's next life. */
static void *share(void *argument) {
    const int sharer = (int)(intptr_t)argument;
    for (int round = 0; round < SHARED_ROUNDS; round++) {
        if (sharer == 0) {
            const int64_t handle = opened();
            store(handle, new_bytes("shared"));
            atomic_store(&shared, handle);
            atomic_store(&closes, 0);
        }
        meet();
        const int64_t handle = atomic_load(&shared);
        int64_t error = 0;
        take_shared(handle);
        meet();
        use_shared(handle, sharer);
        meet();
        if (sharer % 2 == 0) {
            if (blorp_progress_close(handle, &error)) atomic_fetch_add(&closes, 1);
        }
        if (sharer == 0) {
            /* Reopens the slot while the others may still be using it. */
            const int64_t one = opened(), other = opened();
            CHECK((one & (BLORP_PROGRESS_SLOTS - 1)) != (other & (BLORP_PROGRESS_SLOTS - 1)));
            closed(one);
            closed(other);
        } else {
            use_shared(handle, sharer);
        }
        meet();
        if (sharer == 0) CHECK(atomic_load(&closes) == 1);
        meet();
    }
    return NULL;
}

/* Opens every slot ever made, so that no bytes put into a free one remain. */
static void drain(void) {
    enum { MOST = 64 };
    int64_t handles[MOST];
    const uint32_t made = blorp_progress_slots;
    CHECK(made <= MOST);
    for (uint32_t i = 0; i < made; i++) handles[i] = opened();
    for (uint32_t i = 0; i < made; i++) closed(handles[i]);
}

static void test_shared_handle(void) {
    pthread_t threads[SHARERS];
    for (int i = 0; i < SHARERS; i++) CHECK(pthread_create(&threads[i], NULL, share, (void *)(intptr_t)i) == 0);
    for (int i = 0; i < SHARERS; i++) CHECK(pthread_join(threads[i], NULL) == 0);
    drain();
}

int main(int argc, char **argv) {
    CHECK(argc == 2);
    blorp_memory_start();
    const struct {
        const char *name;
        void (*run)(void);
    } cases[] = {
        {"counts", test_counts},
        {"unread", test_unread},
        {"constant_bytes", test_constant_bytes},
        {"close_and_reuse", test_close_and_reuse},
        {"invalid_handles", test_invalid_handles},
        {"segments", test_segments},
        {"limits", test_limits},
        {"race", test_race},
        {"overlaps", test_overlaps},
        {"shared_handle", test_shared_handle},
    };
    for (size_t i = 0; i < sizeof cases / sizeof *cases; i++) {
        if (strcmp(argv[1], cases[i].name) == 0) {
            cases[i].run();
            return blorp_memory_finish(0);
        }
    }
    return blorp_memory_finish(1);
}
