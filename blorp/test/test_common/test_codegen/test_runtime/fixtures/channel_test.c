/* Native probe of CHANNEL_RUNTIME (STREAMS_AND_CHANNELS_PLAN.md, sub-landing 6c), built with the unmodified production
 * fragments, whose task lock one case hooks: a stream block's queues, its lines' finishes, the writer line's cancel
 * once its last reader finishes, the cancel walk's channel case, a cancelled task's operations, and the stuck-state
 * stop. Each case runs its block as emit will: it opens the channels, starts one task per line, waits for them and
 * closes the channels. The suite writes the scheduler probe's runtime files, with channel_header_runtime.c and
 * channel_runtime.c around scheduler_runtime.c. The case is the first argument, and a racing case's carrier count the
 * second. A case that passes returns the strict leak check's status and prints only its report; a refusal stops the
 * program. */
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
#include <sched.h>
#include <stdatomic.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#include "memory_runtime.c"
#include "thread_runtime.c"
#include "join_runtime.c"
#include "fiber_runtime.c"
#include "process_helpers_runtime.c"
#include "clock_helpers_runtime.c"
#include "blocking_runtime.c"
#include "channel_header_runtime.c"
#include "scheduler_runtime.c"
/* CHANNEL_RUNTIME's task locks go through this. A send or receive takes its task lock first after its first try, so
 * when the task `cancelled_between_tries` names gets there, a thread of its own cancels the task's scope, as another
 * carrier's walk would, and is joined: the cancel lands between the tries, where only the park's own check sees it. */
static _Atomic(const struct blorp_task *) cancelled_between_tries;
static void *cancel_scope(void *scope) {
    blorp_scope_cancel(scope);
    return NULL;
}
static void probe_task_lock(const struct blorp_task *task) {
    const struct blorp_task *expected = task;
    if (atomic_compare_exchange_strong(&cancelled_between_tries, &expected, NULL)) {
        pthread_t canceller;
        assert(pthread_create(&canceller, NULL, cancel_scope, task->scope) == 0);
        assert(pthread_join(canceller, NULL) == 0);
    }
    blorp_task_lock(task);
}
#define blorp_task_lock probe_task_lock
#include "channel_runtime.c"
#undef blorp_task_lock

/* A case whose failure would leave a task waiting for good ends by SIGALRM instead. */
enum { ALARM_SECONDS = 10 };
/* What receive_box returns when the receive took nothing. */
enum { NOTHING = -1 };
/* A sleep far longer than the alarm, so that only a cancel ends it in time. */
static const int64_t SLEEP_NANOSECONDS = INT64_C(60000000000);

/* ---- values and blocks ----------------------------------------------------------------------- */

/* A counted value, most cases' element, so that the leak check sees every copy a channel keeps and every one it
 * drops. */
struct box {
    atomic_long count;
    int64_t value;
};
static struct box *box_new(int64_t value) {
    struct box *const box = blorp_memory_allocate(sizeof *box);
    assert(box != NULL);
    atomic_init(&box->count, 1);
    box->value = value;
    return box;
}
static void box_retain(const void *slot) { atomic_fetch_add(&(*(struct box *const *)slot)->count, 1); }
static void box_release(void *slot) {
    struct box *const box = *(struct box **)slot;
    if (atomic_fetch_sub(&box->count, 1) == 1) blorp_memory_release(box);
}
static const struct blorp_channel_type BOXES = {sizeof(struct box *), box_retain, box_release};
static const struct blorp_channel_type INTEGERS = {sizeof(int64_t), NULL, NULL};

/* A send of a new box, which the sender releases once the send returns, since a send borrows its value. */
static int send_box(struct blorp_channel *channel, int64_t value) {
    struct box *box = box_new(value);
    const int sent = blorp_channel_send(channel, &box);
    box_release(&box);
    return sent;
}
/* A receive's box's value, after the receiver releases the box, or NOTHING. */
static int64_t receive_box(struct blorp_channel *channel) {
    struct box *box = NULL;
    if (!blorp_channel_receive(channel, &box)) return NOTHING;
    const int64_t value = box->value;
    box_release(&box);
    return value;
}

/* The case's stream block, laid out as emit will lay one out: its lines' tasks and work, and its channels. */
enum { LINES_MAX = 8, CHANNELS_MAX = 4 };
static struct {
    struct blorp_block block;
    struct blorp_task tasks[LINES_MAX];
    struct blorp_channel channels[CHANNELS_MAX];
    void (*work[LINES_MAX])(size_t line);
    struct blorp_scope scope;
} stream;
/* A channel to open: its element type, its wiring, which outlives the block, and its capacity. */
struct channel_plan {
    const struct blorp_channel_type *type;
    struct blorp_channel_lines lines;
    int64_t capacity;
};
static const size_t READER_1[] = {1};
static const size_t READERS_1_TO_3[] = {1, 2, 3};
static struct blorp_channel *const FIRST = &stream.channels[0];

static void line_entry(void *argument) {
    const size_t line = (size_t)((struct blorp_task *)argument - stream.tasks);
    stream.work[line](line);
    blorp_block_line_done(&stream.block, line);
}
/* Runs a block of `line_count` lines, each its `work`, over one channel per plan, from opening the channels to closing
 * them after the join. */
static void run_stream(size_t line_count, void (*const work[])(size_t line), size_t channel_count,
                       const struct channel_plan plans[]) {
    stream.block =
        (struct blorp_block){.tasks = stream.tasks, .channels = stream.channels, .channel_count = channel_count};
    for (size_t index = 0; index < channel_count; index++)
        blorp_channel_open(&stream.channels[index], plans[index].type, &plans[index].lines, &stream.block,
                           plans[index].capacity);
    blorp_scope_open(&stream.scope);
    for (size_t line = 0; line < line_count; line++) {
        stream.work[line] = work[line];
        blorp_scope_start(&stream.scope, &stream.tasks[line], line_entry, &stream.tasks[line]);
    }
    blorp_scope_wait(&stream.scope);
    for (size_t index = 0; index < channel_count; index++) blorp_channel_close(&stream.channels[index]);
}

static void yield(void) { blorp_task_sleep(blorp_task_current(), 0); }
/* How many operations wait in `queue`, read under the block's lock. */
static size_t parked(const struct blorp_channel_waiters *queue) {
    blorp_kernel_lock(blorp_block_lock_of(&stream.block));
    size_t count = 0;
    for (const struct blorp_channel_waiter *waiter = queue->head; waiter != NULL; waiter = waiter->next) count++;
    blorp_kernel_unlock(blorp_block_lock_of(&stream.block));
    return count;
}
/* How many values the first channel holds, read under the block's lock. */
static size_t buffered(void) {
    blorp_kernel_lock(blorp_block_lock_of(&stream.block));
    const size_t count = FIRST->count;
    blorp_kernel_unlock(blorp_block_lock_of(&stream.block));
    return count;
}
static void yield_until_parked(const struct blorp_channel_waiters *queue, size_t count) {
    while (parked(queue) < count) yield();
}
static enum blorp_task_wait task_wait_of(const struct blorp_task *task) {
    blorp_task_lock(task);
    const enum blorp_task_wait wait = task->wait;
    blorp_task_unlock(task);
    return wait;
}
/* Spins up to `mask` rounds, a number drawn by xorshift64. A racing case calls it once a round and joins the round
 * before the next, so the seed needs no lock. */
static uint64_t spin_seed = UINT64_C(0x9E3779B97F4A7C15);
static void random_spin(uint64_t mask) {
    spin_seed ^= spin_seed << 13;
    spin_seed ^= spin_seed >> 7;
    spin_seed ^= spin_seed << 17;
    for (volatile uint64_t spin = spin_seed & mask; spin > 0; spin--) {}
}
/* Runs `entry` as each of `count` tasks of a scope, with its index as its argument, and waits for them. */
enum { NESTED_MAX = 4 };
static void run_nested(void (*entry)(void *argument), size_t count) {
    static const size_t INDEXES[NESTED_MAX] = {0, 1, 2, 3};
    struct blorp_task tasks[NESTED_MAX];
    struct blorp_scope scope;
    blorp_scope_open(&scope);
    for (size_t index = 0; index < count; index++)
        blorp_scope_start(&scope, &tasks[index], entry, (void *)&INDEXES[index]);
    blorp_scope_wait(&scope);
}

/* ---- the queues ------------------------------------------------------------------------------ */

/* Three reader lines park in turn on a rendezvous, and the writer sends 1, 2 and 3 once all have: each takes the value
 * its turn earns, and the end gives their next receives nothing. Then three tasks under the writer park their sends in
 * turn, and the reader takes 1, 2 and 3 in that order. */
static int64_t received[4];
static void receive_in_turn(size_t line) {
    yield_until_parked(&FIRST->receivers, line - 1);
    received[line] = receive_box(FIRST);
    assert(receive_box(FIRST) == NOTHING);
}
static void send_once_all_parked(size_t line) {
    (void)line;
    yield_until_parked(&FIRST->receivers, 3);
    for (int64_t value = 1; value <= 3; value++) assert(send_box(FIRST, value) == 1);
}
static void send_in_turn(void *argument) {
    const size_t index = *(const size_t *)argument;
    yield_until_parked(&FIRST->senders, index);
    assert(send_box(FIRST, (int64_t)index + 1) == 1);
}
static void three_senders(size_t line) {
    (void)line;
    run_nested(send_in_turn, 3);
}
static void receive_once_all_parked(size_t line) {
    (void)line;
    yield_until_parked(&FIRST->senders, 3);
    for (int64_t value = 1; value <= 3; value++) assert(receive_box(FIRST) == value);
    assert(receive_box(FIRST) == NOTHING);
}
static int fifo(void) {
    static const struct channel_plan readers[] = {{&BOXES, {0, READERS_1_TO_3, 3}, 0}};
    run_stream(4, (void (*const[])(size_t)){send_once_all_parked, receive_in_turn, receive_in_turn, receive_in_turn}, 1,
               readers);
    assert(received[1] == 1 && received[2] == 2 && received[3] == 3);
    static const struct channel_plan one_reader[] = {{&BOXES, {0, READER_1, 1}, 0}};
    run_stream(2, (void (*const[])(size_t)){three_senders, receive_once_all_parked}, 1, one_reader);
    return blorp_memory_finish(0);
}

/* A rendezvous, opened with a negative capacity, which is 0: the first receive takes from a parked sender, the second
 * hands over to a parked receiver, and the rest meet as they come, all in order. */
enum { RENDEZVOUS_VALUES = 1000 };
static void rendezvous_writer(size_t line) {
    (void)line;
    assert(send_box(FIRST, 0) == 1);
    yield_until_parked(&FIRST->receivers, 1);
    for (int64_t value = 1; value < RENDEZVOUS_VALUES; value++) assert(send_box(FIRST, value) == 1);
}
static void rendezvous_reader(size_t line) {
    (void)line;
    yield_until_parked(&FIRST->senders, 1);
    for (int64_t value = 0; value < RENDEZVOUS_VALUES; value++) assert(receive_box(FIRST) == value);
    assert(receive_box(FIRST) == NOTHING);
}
static int rendezvous(void) {
    static const struct channel_plan plan[] = {{&BOXES, {0, READER_1, 1}, -1}};
    run_stream(2, (void (*const[])(size_t)){rendezvous_writer, rendezvous_reader}, 1, plan);
    return blorp_memory_finish(0);
}

/* Two sends fill a buffer of two without parking, and the third parks until a receive makes room, which takes the
 * sender's value into the buffer. */
static void fill_then_park(size_t line) {
    (void)line;
    for (int64_t value = 1; value <= 3; value++) assert(send_box(FIRST, value) == 1);
}
static void receive_once_full(size_t line) {
    (void)line;
    yield_until_parked(&FIRST->senders, 1);
    assert(buffered() == 2);
    assert(receive_box(FIRST) == 1);
    assert(buffered() == 2 && parked(&FIRST->senders) == 0);
    for (int64_t value = 2; value <= 3; value++) assert(receive_box(FIRST) == value);
    assert(receive_box(FIRST) == NOTHING);
}
static int full_buffer(void) {
    static const struct channel_plan plan[] = {{&BOXES, {0, READER_1, 1}, 2}};
    run_stream(2, (void (*const[])(size_t)){fill_then_park, receive_once_full}, 1, plan);
    return blorp_memory_finish(0);
}

/* The writer buffers three values and finishes: the reader still takes all three, and only then nothing. */
static void send_three(size_t line) {
    (void)line;
    for (int64_t value = 1; value <= 3; value++) assert(send_box(FIRST, value) == 1);
}
static int ended(void) {
    blorp_kernel_lock(blorp_block_lock_of(&stream.block));
    const int result = FIRST->ended;
    blorp_kernel_unlock(blorp_block_lock_of(&stream.block));
    return result;
}
static void drain_after_end(size_t line) {
    (void)line;
    while (!ended()) yield();
    for (int64_t value = 1; value <= 3; value++) assert(receive_box(FIRST) == value);
    assert(receive_box(FIRST) == NOTHING);
}
static int end_after_drain(void) {
    static const struct channel_plan plan[] = {{&BOXES, {0, READER_1, 1}, 4}};
    run_stream(2, (void (*const[])(size_t)){send_three, drain_after_end}, 1, plan);
    return blorp_memory_finish(0);
}

/* The reader finishes with two values buffered and a send parked: the send returns False, the buffered values are
 * dropped, and a later send returns False at once. */
static void send_past_abandonment(size_t line) {
    (void)line;
    for (int64_t value = 1; value <= 2; value++) assert(send_box(FIRST, value) == 1);
    assert(send_box(FIRST, 3) == 0);
    assert(send_box(FIRST, 4) == 0);
}
static void finish_once_sender_parks(size_t line) {
    (void)line;
    yield_until_parked(&FIRST->senders, 1);
}
static int abandonment(void) {
    static const struct channel_plan plan[] = {{&BOXES, {0, READER_1, 1}, 2}};
    run_stream(2, (void (*const[])(size_t)){send_past_abandonment, finish_once_sender_parks}, 1, plan);
    return blorp_memory_finish(0);
}

/* The reader takes two of three buffered values, the writer's fourth wraps to the ring's first slot, and the reader
 * finishes: the values left, in the ring's last slot and its first, are dropped. */
static void send_four(size_t line) {
    (void)line;
    for (int64_t value = 1; value <= 4; value++) assert(send_box(FIRST, value) == 1);
}
static void take_two_of_three(size_t line) {
    (void)line;
    while (buffered() != 3) yield();
    for (int64_t value = 1; value <= 2; value++) assert(receive_box(FIRST) == value);
    while (buffered() != 2) yield();
}
static int wrapped_abandonment(void) {
    static const struct channel_plan plan[] = {{&BOXES, {0, READER_1, 1}, 3}};
    run_stream(2, (void (*const[])(size_t)){send_four, take_two_of_three}, 1, plan);
    return blorp_memory_finish(0);
}

/* The end wakes three parked receivers, and abandonment three parked senders under the writer, each with nothing. */
static void receive_nothing(size_t line) {
    (void)line;
    assert(receive_box(FIRST) == NOTHING);
}
static void finish_once_three_receive(size_t line) {
    (void)line;
    yield_until_parked(&FIRST->receivers, 3);
}
static void send_refused(void *argument) { assert(send_box(FIRST, *(const size_t *)argument) == 0); }
static void three_refused_senders(size_t line) {
    (void)line;
    run_nested(send_refused, 3);
}
static void finish_once_three_send(size_t line) {
    (void)line;
    yield_until_parked(&FIRST->senders, 3);
}
static int rewake(void) {
    static const struct channel_plan readers[] = {{&BOXES, {0, READERS_1_TO_3, 3}, 0}};
    void (*const end_wakes_three[])(size_t) = {finish_once_three_receive, receive_nothing, receive_nothing,
                                               receive_nothing};
    run_stream(4, end_wakes_three, 1, readers);
    static const struct channel_plan one_reader[] = {{&BOXES, {0, READER_1, 1}, 0}};
    run_stream(2, (void (*const[])(size_t)){three_refused_senders, finish_once_three_send}, 1, one_reader);
    return blorp_memory_finish(0);
}

/* ---- cancels --------------------------------------------------------------------------------- */

/* S2: the writer sleeps, as does a task under it, and its only reader finishes: both are cancelled, so the block joins
 * long before either sleep would end, and the writer's send, cancelled, returns False. */
static _Atomic(struct blorp_task *) sleeper;
static void sleep_long(void *argument) {
    (void)argument;
    atomic_store(&sleeper, blorp_task_current());
    blorp_task_sleep(blorp_task_current(), SLEEP_NANOSECONDS);
    assert(blorp_task_cancelled());
}
static void sleep_with_a_sleeper(size_t line) {
    (void)line;
    struct blorp_task task;
    struct blorp_scope scope;
    blorp_scope_open(&scope);
    blorp_scope_start(&scope, &task, sleep_long, NULL);
    blorp_task_sleep(blorp_task_current(), SLEEP_NANOSECONDS);
    assert(blorp_task_cancelled() && send_box(FIRST, 1) == 0);
    blorp_scope_wait(&scope);
}
static void finish_once_both_sleep(size_t line) {
    (void)line;
    while (atomic_load(&sleeper) == NULL || task_wait_of(atomic_load(&sleeper)) != BLORP_TASK_WAIT_TIMER ||
           task_wait_of(&stream.tasks[0]) != BLORP_TASK_WAIT_TIMER)
        yield();
}
static int sleep_cancelled(void) {
    alarm(ALARM_SECONDS);
    static const struct channel_plan plan[] = {{&BOXES, {0, READER_1, 1}, 0}};
    run_stream(2, (void (*const[])(size_t)){sleep_with_a_sleeper, finish_once_both_sleep}, 1, plan);
    return blorp_memory_finish(0);
}

/* A cancel of the scope around the block reaches both lines with a value buffered. On one carrier each cancelled line
 * then operates until the other has operated as often, which ends only if every operation yields; none takes
 * anything. */
enum { CANCELLED_OPERATIONS = 100 };
static atomic_int sends_refused, receives_refused;
static void send_while_cancelled(size_t line) {
    (void)line;
    assert(send_box(FIRST, 1) == 1);
    while (!blorp_task_cancelled()) yield();
    struct box *two = box_new(2);
    for (; atomic_load(&receives_refused) < CANCELLED_OPERATIONS; atomic_fetch_add(&sends_refused, 1))
        assert(blorp_channel_send(FIRST, &two) == 0);
    assert(atomic_load(&two->count) == 1);
    box_release(&two);
}
static void receive_while_cancelled(size_t line) {
    (void)line;
    while (!blorp_task_cancelled()) yield();
    for (; atomic_load(&sends_refused) < CANCELLED_OPERATIONS; atomic_fetch_add(&receives_refused, 1))
        assert(receive_box(FIRST) == NOTHING);
    assert(buffered() == 1);
}
static void cancelled_block(void *argument) {
    (void)argument;
    static const struct channel_plan plan[] = {{&BOXES, {0, READER_1, 1}, 4}};
    run_stream(2, (void (*const[])(size_t)){send_while_cancelled, receive_while_cancelled}, 1, plan);
}
/* Cancels the scope it shares with the block's task, which reaches the lines through the task's open scope. */
static void cancel_once_buffered(void *argument) {
    while (buffered() != 1) yield();
    blorp_scope_cancel(argument);
}
static int cancelled_yield(void) {
    setenv("BLORP_THREADS", "1", 1);
    alarm(ALARM_SECONDS);
    struct blorp_task block, canceller;
    struct blorp_scope scope;
    blorp_scope_open(&scope);
    blorp_scope_start(&scope, &block, cancelled_block, NULL);
    blorp_scope_start(&scope, &canceller, cancel_once_buffered, &scope);
    blorp_scope_wait(&scope);
    return blorp_memory_finish(0);
}

/* A task under the reader starts a receive, and the reader cancels the task's scope: the receive returns nothing and
 * leaves no waiter, and the writer's next send reaches the reader. The writer sends only once the task's scope has
 * joined, so a cancel the receive missed leaves the case waiting until the alarm. The cancel lands once the receive has
 * parked, so the walk unlinks it; between the receive's tries, where only the park's own check sees it; or, racing,
 * after a random spin, before the receive, between its tries or once it has parked. In 1,000 racing rounds on four
 * carriers, 0 to 6 cancels landed between the tries, so without the park's check the racing case fails only some runs
 * and the case between the tries fails every run. */
enum { PARK_RACE_ROUNDS = 1000, PARK_RACE_SPIN_MASK = 0x3FFF };
static enum { CANCEL_ONCE_PARKED, CANCEL_BETWEEN_TRIES, CANCEL_AT_RANDOM } cancel_timing;
static atomic_int may_send;
static void receive_until_cancelled(void *received) {
    *(int64_t *)received = receive_box(FIRST);
}
static void send_when_allowed(size_t line) {
    (void)line;
    while (!atomic_load(&may_send)) yield();
    assert(send_box(FIRST, 7) == 1);
}
static void cancel_a_receive(size_t line) {
    (void)line;
    struct blorp_task task;
    struct blorp_scope scope;
    int64_t received = 0; /* neither NOTHING nor the writer's 7 */
    blorp_scope_open(&scope);
    if (cancel_timing == CANCEL_BETWEEN_TRIES) atomic_store(&cancelled_between_tries, &task);
    blorp_scope_start(&scope, &task, receive_until_cancelled, &received);
    switch (cancel_timing) {
    case CANCEL_ONCE_PARKED:
        yield_until_parked(&FIRST->receivers, 1);
        blorp_scope_cancel(&scope);
        break;
    case CANCEL_BETWEEN_TRIES: break; /* probe_task_lock cancels the scope */
    case CANCEL_AT_RANDOM:
        random_spin(PARK_RACE_SPIN_MASK);
        blorp_scope_cancel(&scope);
        break;
    }
    blorp_scope_wait(&scope);
    assert(received == NOTHING && parked(&FIRST->receivers) == 0);
    atomic_store(&may_send, 1);
    assert(receive_box(FIRST) == 7);
    assert(receive_box(FIRST) == NOTHING);
}
static const struct channel_plan CANCELLED_RECEIVE[] = {{&BOXES, {0, READER_1, 1}, 2}};
static int cancel_unlinks(void) {
    run_stream(2, (void (*const[])(size_t)){send_when_allowed, cancel_a_receive}, 1, CANCELLED_RECEIVE);
    return blorp_memory_finish(0);
}
static int cancel_between_tries(const char *carriers) {
    setenv("BLORP_THREADS", carriers, 1);
    alarm(ALARM_SECONDS);
    cancel_timing = CANCEL_BETWEEN_TRIES;
    run_stream(2, (void (*const[])(size_t)){send_when_allowed, cancel_a_receive}, 1, CANCELLED_RECEIVE);
    return blorp_memory_finish(0);
}
static int park_cancel_race(const char *carriers) {
    setenv("BLORP_THREADS", carriers, 1);
    cancel_timing = CANCEL_AT_RANDOM;
    for (int round = 0; round < PARK_RACE_ROUNDS; round++) {
        alarm(ALARM_SECONDS);
        atomic_store(&may_send, 0);
        run_stream(2, (void (*const[])(size_t)){send_when_allowed, cancel_a_receive}, 1, CANCELLED_RECEIVE);
    }
    return blorp_memory_finish(0);
}

/* ---- races ----------------------------------------------------------------------------------- */

/* Four writers each send STORM_VALUES boxes, over two rendezvous and two buffers, to their readers, which take every
 * value in order. */
enum { STORM_PAIRS = 4, STORM_VALUES = 5000 };
static void storm_writer(size_t line) {
    for (int64_t value = 0; value < STORM_VALUES; value++) assert(send_box(&stream.channels[line], value) == 1);
}
static void storm_reader(size_t line) {
    struct blorp_channel *const channel = &stream.channels[line - STORM_PAIRS];
    for (int64_t value = 0; value < STORM_VALUES; value++) assert(receive_box(channel) == value);
    assert(receive_box(channel) == NOTHING);
}
static const size_t STORM_READERS[STORM_PAIRS] = {4, 5, 6, 7};
static int storm(const char *carriers) {
    setenv("BLORP_THREADS", carriers, 1);
    static const struct channel_plan plans[STORM_PAIRS] = {{&BOXES, {0, &STORM_READERS[0], 1}, 0},
                                                           {&BOXES, {1, &STORM_READERS[1], 1}, 0},
                                                           {&BOXES, {2, &STORM_READERS[2], 1}, 1},
                                                           {&BOXES, {3, &STORM_READERS[3], 1}, 8}};
    void (*const work[2 * STORM_PAIRS])(size_t) = {storm_writer, storm_writer, storm_writer, storm_writer,
                                                    storm_reader, storm_reader, storm_reader, storm_reader};
    run_stream(2 * STORM_PAIRS, work, STORM_PAIRS, plans);
    return blorp_memory_finish(0);
}

/* Each round, three tasks under the writer send their boxes to four tasks under two readers while the block's sibling
 * cancels their scope after a random spin: parks, claims, the end and abandonment race the cancel walk. Every value
 * arrives at most once and, from each sender, in order, and every box is released. */
enum { RACE_ROUNDS = 100, RACE_SENDERS = 3, RACE_RECEIVERS = 2, RACE_VALUES = 200, RACE_SPIN_MASK = 0x3FFF };
static struct box *race_boxes[RACE_SENDERS][RACE_VALUES];
static atomic_long race_sent, race_received;
static void race_send(void *argument) {
    const size_t sender = *(const size_t *)argument;
    for (int64_t index = 0; index < RACE_VALUES && blorp_channel_send(FIRST, &race_boxes[sender][index]); index++)
        atomic_fetch_add(&race_sent, 1);
}
static void race_receive(void *argument) {
    (void)argument;
    int64_t last[RACE_SENDERS] = {-1, -1, -1};
    for (struct box *box = NULL; blorp_channel_receive(FIRST, &box); box_release(&box)) {
        const int64_t sender = box->value / RACE_VALUES, index = box->value % RACE_VALUES;
        assert(index > last[sender]);
        last[sender] = index;
        atomic_fetch_add(&race_received, 1);
    }
}
static void race_writer(size_t line) {
    (void)line;
    run_nested(race_send, RACE_SENDERS);
}
static void race_reader(size_t line) {
    (void)line;
    run_nested(race_receive, RACE_RECEIVERS);
}
static void race_block(void *argument) {
    static const size_t readers[] = {1, 2};
    static const struct channel_plan plans[2] = {{&BOXES, {0, readers, 2}, 0}, {&BOXES, {0, readers, 2}, 1}};
    const int round = *(const int *)argument;
    run_stream(3, (void (*const[])(size_t)){race_writer, race_reader, race_reader}, 1, &plans[round % 2]);
}
static void race_cancel(void *argument) {
    random_spin(RACE_SPIN_MASK);
    blorp_scope_cancel(argument);
}
static int cancel_race(const char *carriers) {
    setenv("BLORP_THREADS", carriers, 1);
    for (int round = 0; round < RACE_ROUNDS; round++) {
        for (size_t sender = 0; sender < RACE_SENDERS; sender++)
            for (int64_t index = 0; index < RACE_VALUES; index++)
                race_boxes[sender][index] = box_new((int64_t)sender * RACE_VALUES + index);
        struct blorp_task block, canceller;
        struct blorp_scope scope;
        blorp_scope_open(&scope);
        blorp_scope_start(&scope, &block, race_block, &round);
        blorp_scope_start(&scope, &canceller, race_cancel, &scope);
        blorp_scope_wait(&scope);
        assert(atomic_load(&race_received) <= atomic_load(&race_sent));
        for (size_t sender = 0; sender < RACE_SENDERS; sender++)
            for (int64_t index = 0; index < RACE_VALUES; index++) box_release(&race_boxes[sender][index]);
    }
    return blorp_memory_finish(0);
}

/* ---- refusals -------------------------------------------------------------------------------- */

/* Opens the first channel of a block of one, off a fiber. */
static void open_alone(const struct channel_plan *plan) {
    stream.block = (struct blorp_block){.tasks = stream.tasks, .channels = stream.channels, .channel_count = 1};
    blorp_channel_open(FIRST, plan->type, &plan->lines, &stream.block, plan->capacity);
}
/* A send off a fiber stops the program. */
static int off_fiber(void) {
    static const struct channel_plan plan = {&INTEGERS, {0, READER_1, 1}, 0};
    open_alone(&plan);
    const int64_t value = 1;
    (void)blorp_channel_send(FIRST, &value);
    return 1;
}
/* A capacity whose ring no memory can hold stops the program at the open. */
static int huge_capacity(void) {
    static const struct channel_plan plan = {&BOXES, {0, READER_1, 1}, INT64_MAX};
    open_alone(&plan);
    return 1;
}

/* 5k's stall with a channel reader waiting under it: an outer read_input holds admission while it waits to finish, and
 * a nested simulate's block has its writer wait for admission and its reader parked. The stop keeps what was printed
 * before it, which glibc's abort() would drop from a pipe's buffer, and names the stall. */
static atomic_int input_released;
static void held_until_released(struct blorp_blocking_job *job, int cancel) {
    (void)job;
    (void)cancel;
    while (!atomic_load(&input_released)) sched_yield();
}
static void nothing_to_read(struct blorp_blocking_job *job, int cancel) {
    (void)job;
    (void)cancel;
}
static void hold_input_admission(void *argument) {
    struct blorp_blocking_job job = {.run = held_until_released, .kind = BLORP_JOB_CANCELLABLE};
    (void)blorp_task_run_console_input(argument, &job);
}
static void read_the_console(size_t line) {
    (void)line;
    struct blorp_blocking_job job = {.run = nothing_to_read, .kind = BLORP_JOB_CANCELLABLE};
    (void)blorp_task_run_console_read(blorp_task_current(), &job);
}
static void stalled_block(void *argument) {
    (void)argument;
    static const struct channel_plan plan[] = {{&BOXES, {0, READER_1, 1}, 0}};
    run_stream(2, (void (*const[])(size_t)){read_the_console, receive_nothing}, 1, plan);
}
static void simulate_while_input_finishes(void *argument) {
    struct blorp_task *const holder = argument;
    while (task_wait_of(holder) != BLORP_TASK_WAIT_INPUT_JOB) yield();
    atomic_store(&input_released, 1);
    while (task_wait_of(holder) != BLORP_TASK_WAIT_INPUT_FINISH) yield();
    blorp_simulate(1, stalled_block, NULL);
}
static int console_stall(void) {
    setenv("BLORP_THREADS", "1", 1);
    alarm(ALARM_SECONDS);
    blorp_blocking_start();
    fputs("printed before the stop\n", stdout);
    static struct blorp_task holder, caller;
    struct blorp_scope scope;
    blorp_scope_open(&scope);
    blorp_scope_start(&scope, &holder, hold_input_admission, &holder);
    blorp_scope_start(&scope, &caller, simulate_while_input_finishes, &holder);
    blorp_scope_wait(&scope);
    return 1;
}

int main(int argc, char **argv) {
    blorp_memory_start();
    if (argc < 2) return 2;
    const char *const mode = argv[1];
    if (strcmp(mode, "fifo") == 0) return fifo();
    if (strcmp(mode, "rendezvous") == 0) return rendezvous();
    if (strcmp(mode, "full_buffer") == 0) return full_buffer();
    if (strcmp(mode, "end_after_drain") == 0) return end_after_drain();
    if (strcmp(mode, "abandonment") == 0) return abandonment();
    if (strcmp(mode, "wrapped_abandonment") == 0) return wrapped_abandonment();
    if (strcmp(mode, "rewake") == 0) return rewake();
    if (strcmp(mode, "sleep") == 0) return sleep_cancelled();
    if (strcmp(mode, "cancelled_yield") == 0) return cancelled_yield();
    if (strcmp(mode, "cancel_unlinks") == 0) return cancel_unlinks();
    if (strcmp(mode, "cancel_between_tries") == 0 && argc == 3) return cancel_between_tries(argv[2]);
    if (strcmp(mode, "storm") == 0 && argc == 3) return storm(argv[2]);
    if (strcmp(mode, "cancel_race") == 0 && argc == 3) return cancel_race(argv[2]);
    if (strcmp(mode, "park_cancel_race") == 0 && argc == 3) return park_cancel_race(argv[2]);
    if (strcmp(mode, "off_fiber") == 0) return off_fiber();
    if (strcmp(mode, "huge_capacity") == 0) return huge_capacity();
    if (strcmp(mode, "console_stall") == 0) return console_stall();
    return 2;
}
