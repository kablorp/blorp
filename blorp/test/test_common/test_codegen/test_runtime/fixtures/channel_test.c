/* Native probe of CHANNEL_RUNTIME (STREAMS_AND_CHANNELS_PLAN.md, sub-landing 6c), built with the unmodified production
 * fragments, whose task lock one case hooks: a pipeline block's queues, its lines' finishes, the writer line's cancel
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
#include "string_runtime.c"
#include "thread_runtime.c"
#include "join_runtime.c"
#include "fiber_runtime.c"
#include "process_helpers_runtime.c"
#include "clock_helpers_runtime.c"
#include "blocking_runtime.c"
#include "channel_header_runtime.c"
#ifdef PROBE_REGIONS
#include "service_header_runtime.c"
#include "region_header_runtime.c"
#endif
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
#ifdef PROBE_REGIONS
#include "region_runtime.c"
#include "service_runtime.c"
#endif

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

/* Where every case's operation is, which an ensemble block's park requires and a deadlock report would name. */
static const struct blorp_site OPERATION_SITE = {"probe.brp", 1, 1, "probe"};
/* A send of a new box, which the sender releases once the send returns, since a send borrows its value. */
static int send_box(struct blorp_channel *channel, int64_t value) {
    struct box *box = box_new(value);
    const int sent = blorp_channel_send(channel, &box, &OPERATION_SITE);
    box_release(&box);
    return sent;
}
/* A receive's box's value, after the receiver releases the box, or NOTHING. */
static int64_t receive_box(struct blorp_channel *channel) {
    struct box *box = NULL;
    if (!blorp_channel_receive(channel, &box, &OPERATION_SITE)) return NOTHING;
    const int64_t value = box->value;
    box_release(&box);
    return value;
}

/* The case's block, laid out as emit will lay one out: its lines' tasks and work, and its channels. */
enum { LINES_MAX = 8, CHANNELS_MAX = 4 };
static struct {
    struct blorp_block block;
    struct blorp_task tasks[LINES_MAX];
    struct blorp_channel channels[CHANNELS_MAX];
    void (*work[LINES_MAX])(size_t line);
    struct blorp_scope scope;
} case_block;
/* A channel's lines. A region build names the channel too, since an ensemble block's report prints its channels' names. */
#ifdef PROBE_REGIONS
#define WIRING(writer_, readers_, count_)                                                                              \
    {.writer = (writer_), .readers = (readers_), .reader_count = (count_), .name = "c"}
#else
#define WIRING(writer_, readers_, count_) {.writer = (writer_), .readers = (readers_), .reader_count = (count_)}
#endif
/* A channel to open: its element type, its wiring, which outlives the block, and its capacity. */
struct channel_plan {
    const struct blorp_channel_type *type;
    struct blorp_channel_lines lines;
    int64_t capacity;
};
static const size_t READER_1[] = {1};
static const size_t READERS_1_TO_3[] = {1, 2, 3};
static struct blorp_channel *const FIRST = &case_block.channels[0];
#ifdef PROBE_REGIONS
/* Whether run_channel_block opens its block as an ensemble block, which the region modes set, and the report its close gave. */
static int run_as_ensemble;
static struct blorp_string *run_report;
#define LINE_SITE(line) {"probe.brp", 2 + (line), 1, "line"}
static const struct blorp_site LINE_SITES[LINES_MAX] = {LINE_SITE(0), LINE_SITE(1), LINE_SITE(2), LINE_SITE(3),
                                                        LINE_SITE(4), LINE_SITE(5), LINE_SITE(6), LINE_SITE(7)};
static const struct blorp_ensemble_block_sites ENSEMBLE_SITES = {&OPERATION_SITE, LINE_SITES};
/* A block's line index storage, as emit lays it out beside the block: one entry per line, and one per channel and per
 * reader of each channel. A probe's block has at most LINES_MAX lines and CHANNELS_MAX channels. */
enum { INDEX_ENTRIES_MAX = CHANNELS_MAX * (1 + LINES_MAX) };
struct index_storage {
    struct blorp_line_channels lines[LINES_MAX];
    struct blorp_channel *entries[INDEX_ENTRIES_MAX];
};
/* `storage` sized for `block`, whose channels are open, with `line_count` lines: what emit computes from the source. */
static struct blorp_line_index_storage index_of(struct index_storage *storage, const struct blorp_block *block,
                                                size_t line_count) {
    size_t entries = block->channel_count;
    for (size_t index = 0; index < block->channel_count; index++) entries += block->channels[index].lines->reader_count;
    assert(line_count <= LINES_MAX && entries <= INDEX_ENTRIES_MAX);
    return (struct blorp_line_index_storage){storage->lines, line_count, storage->entries, entries};
}
static struct index_storage case_block_index;
#endif

static void line_entry(void *argument) {
    const size_t line = (size_t)((struct blorp_task *)argument - case_block.tasks);
    case_block.work[line](line);
    blorp_block_line_done(&case_block.block, line);
}
/* Runs a block of `line_count` lines, each its `work`, over one channel per plan, from opening the channels to closing
 * them after the join. */
static void run_channel_block(size_t line_count, void (*const work[])(size_t line), size_t channel_count,
                       const struct channel_plan plans[]) {
    case_block.block =
        (struct blorp_block){.tasks = case_block.tasks, .channels = case_block.channels, .channel_count = channel_count};
    for (size_t index = 0; index < channel_count; index++)
        blorp_channel_open(&case_block.channels[index], plans[index].type, &plans[index].lines, &case_block.block,
                           plans[index].capacity);
#ifdef PROBE_REGIONS
    const struct blorp_line_index_storage index = index_of(&case_block_index, &case_block.block, line_count);
    if (run_as_ensemble) blorp_ensemble_block_open(&case_block.block, &case_block.scope, &ENSEMBLE_SITES, index);
    else blorp_pipeline_block_open(&case_block.block, &case_block.scope, index);
#else
    blorp_scope_open(&case_block.scope);
#endif
    for (size_t line = 0; line < line_count; line++) {
        case_block.work[line] = work[line];
        blorp_scope_start(&case_block.scope, &case_block.tasks[line], line_entry, &case_block.tasks[line]);
    }
    blorp_scope_wait(&case_block.scope);
#ifdef PROBE_REGIONS
    /* The first report a mode's blocks give is kept, and any later one dropped. */
    struct blorp_string *const report = run_as_ensemble ? blorp_ensemble_block_close(&case_block.block) : NULL;
    if (run_report == NULL) run_report = report;
    else if (report != NULL) blorp_string_release(report);
#endif
    for (size_t index = 0; index < channel_count; index++) blorp_channel_close(&case_block.channels[index]);
}

static void yield(void) { blorp_task_sleep(blorp_task_current(), 0); }
/* How many operations wait in `queue`, read under the block's lock. */
static size_t parked(const struct blorp_channel_waiters *queue) {
    blorp_kernel_lock(blorp_block_lock_of(&case_block.block));
    size_t count = 0;
    for (const struct blorp_channel_waiter *waiter = queue->head; waiter != NULL; waiter = waiter->next) count++;
    blorp_kernel_unlock(blorp_block_lock_of(&case_block.block));
    return count;
}
/* How many values the first channel holds, read under the block's lock. */
static size_t buffered(void) {
    blorp_kernel_lock(blorp_block_lock_of(&case_block.block));
    const size_t count = FIRST->count;
    blorp_kernel_unlock(blorp_block_lock_of(&case_block.block));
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
    static const struct channel_plan readers[] = {{&BOXES, WIRING(0, READERS_1_TO_3, 3), 0}};
    run_channel_block(4, (void (*const[])(size_t)){send_once_all_parked, receive_in_turn, receive_in_turn, receive_in_turn}, 1,
               readers);
    assert(received[1] == 1 && received[2] == 2 && received[3] == 3);
    static const struct channel_plan one_reader[] = {{&BOXES, WIRING(0, READER_1, 1), 0}};
    run_channel_block(2, (void (*const[])(size_t)){three_senders, receive_once_all_parked}, 1, one_reader);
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
    static const struct channel_plan plan[] = {{&BOXES, WIRING(0, READER_1, 1), -1}};
    run_channel_block(2, (void (*const[])(size_t)){rendezvous_writer, rendezvous_reader}, 1, plan);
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
    static const struct channel_plan plan[] = {{&BOXES, WIRING(0, READER_1, 1), 2}};
    run_channel_block(2, (void (*const[])(size_t)){fill_then_park, receive_once_full}, 1, plan);
    return blorp_memory_finish(0);
}

/* The writer buffers three values and finishes: the reader still takes all three, and only then nothing. */
static void send_three(size_t line) {
    (void)line;
    for (int64_t value = 1; value <= 3; value++) assert(send_box(FIRST, value) == 1);
}
static int ended(void) {
    blorp_kernel_lock(blorp_block_lock_of(&case_block.block));
    const int result = FIRST->ended;
    blorp_kernel_unlock(blorp_block_lock_of(&case_block.block));
    return result;
}
static void drain_after_end(size_t line) {
    (void)line;
    while (!ended()) yield();
    for (int64_t value = 1; value <= 3; value++) assert(receive_box(FIRST) == value);
    assert(receive_box(FIRST) == NOTHING);
}
static int end_after_drain(void) {
    static const struct channel_plan plan[] = {{&BOXES, WIRING(0, READER_1, 1), 4}};
    run_channel_block(2, (void (*const[])(size_t)){send_three, drain_after_end}, 1, plan);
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
    static const struct channel_plan plan[] = {{&BOXES, WIRING(0, READER_1, 1), 2}};
    run_channel_block(2, (void (*const[])(size_t)){send_past_abandonment, finish_once_sender_parks}, 1, plan);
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
    static const struct channel_plan plan[] = {{&BOXES, WIRING(0, READER_1, 1), 3}};
    run_channel_block(2, (void (*const[])(size_t)){send_four, take_two_of_three}, 1, plan);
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
    static const struct channel_plan readers[] = {{&BOXES, WIRING(0, READERS_1_TO_3, 3), 0}};
    void (*const end_wakes_three[])(size_t) = {finish_once_three_receive, receive_nothing, receive_nothing,
                                               receive_nothing};
    run_channel_block(4, end_wakes_three, 1, readers);
    static const struct channel_plan one_reader[] = {{&BOXES, WIRING(0, READER_1, 1), 0}};
    run_channel_block(2, (void (*const[])(size_t)){three_refused_senders, finish_once_three_send}, 1, one_reader);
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
           task_wait_of(&case_block.tasks[0]) != BLORP_TASK_WAIT_TIMER)
        yield();
}
static int sleep_cancelled(void) {
    alarm(ALARM_SECONDS);
    static const struct channel_plan plan[] = {{&BOXES, WIRING(0, READER_1, 1), 0}};
    run_channel_block(2, (void (*const[])(size_t)){sleep_with_a_sleeper, finish_once_both_sleep}, 1, plan);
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
        assert(blorp_channel_send(FIRST, &two, NULL) == 0);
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
    static const struct channel_plan plan[] = {{&BOXES, WIRING(0, READER_1, 1), 4}};
    run_channel_block(2, (void (*const[])(size_t)){send_while_cancelled, receive_while_cancelled}, 1, plan);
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
static const struct channel_plan CANCELLED_RECEIVE[] = {{&BOXES, WIRING(0, READER_1, 1), 2}};
static int cancel_unlinks(void) {
    run_channel_block(2, (void (*const[])(size_t)){send_when_allowed, cancel_a_receive}, 1, CANCELLED_RECEIVE);
    return blorp_memory_finish(0);
}
static int cancel_between_tries(const char *carriers) {
    setenv("BLORP_THREADS", carriers, 1);
    alarm(ALARM_SECONDS);
    cancel_timing = CANCEL_BETWEEN_TRIES;
    run_channel_block(2, (void (*const[])(size_t)){send_when_allowed, cancel_a_receive}, 1, CANCELLED_RECEIVE);
    return blorp_memory_finish(0);
}
static int park_cancel_race(const char *carriers) {
    setenv("BLORP_THREADS", carriers, 1);
    cancel_timing = CANCEL_AT_RANDOM;
    for (int round = 0; round < PARK_RACE_ROUNDS; round++) {
        alarm(ALARM_SECONDS);
        atomic_store(&may_send, 0);
        run_channel_block(2, (void (*const[])(size_t)){send_when_allowed, cancel_a_receive}, 1, CANCELLED_RECEIVE);
    }
    return blorp_memory_finish(0);
}

/* ---- races ----------------------------------------------------------------------------------- */

/* Four writers each send STORM_VALUES boxes, over two rendezvous and two buffers, to their readers, which take every
 * value in order. */
enum { STORM_PAIRS = 4, STORM_VALUES = 5000 };
static void storm_writer(size_t line) {
    for (int64_t value = 0; value < STORM_VALUES; value++) assert(send_box(&case_block.channels[line], value) == 1);
}
static void storm_reader(size_t line) {
    struct blorp_channel *const channel = &case_block.channels[line - STORM_PAIRS];
    for (int64_t value = 0; value < STORM_VALUES; value++) assert(receive_box(channel) == value);
    assert(receive_box(channel) == NOTHING);
}
static const size_t STORM_READERS[STORM_PAIRS] = {4, 5, 6, 7};
static int storm(const char *carriers) {
    setenv("BLORP_THREADS", carriers, 1);
    static const struct channel_plan plans[STORM_PAIRS] = {{&BOXES, WIRING(0, &STORM_READERS[0], 1), 0},
                                                           {&BOXES, WIRING(1, &STORM_READERS[1], 1), 0},
                                                           {&BOXES, WIRING(2, &STORM_READERS[2], 1), 1},
                                                           {&BOXES, WIRING(3, &STORM_READERS[3], 1), 8}};
    void (*const work[2 * STORM_PAIRS])(size_t) = {storm_writer, storm_writer, storm_writer, storm_writer,
                                                    storm_reader, storm_reader, storm_reader, storm_reader};
    run_channel_block(2 * STORM_PAIRS, work, STORM_PAIRS, plans);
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
    for (int64_t index = 0; index < RACE_VALUES; index++) {
        if (!blorp_channel_send(FIRST, &race_boxes[sender][index], &OPERATION_SITE)) break;
        atomic_fetch_add(&race_sent, 1);
    }
}
static void race_receive(void *argument) {
    (void)argument;
    int64_t last[RACE_SENDERS] = {-1, -1, -1};
    for (struct box *box = NULL; blorp_channel_receive(FIRST, &box, &OPERATION_SITE); box_release(&box)) {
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
    static const struct channel_plan plans[2] = {{&BOXES, WIRING(0, readers, 2), 0},
                                                 {&BOXES, WIRING(0, readers, 2), 1}};
    const int round = *(const int *)argument;
    run_channel_block(3, (void (*const[])(size_t)){race_writer, race_reader, race_reader}, 1, &plans[round % 2]);
}
static void race_cancel(void *argument) {
    random_spin(RACE_SPIN_MASK);
    blorp_scope_cancel(argument);
}
static void cancel_race_rounds(void) {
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
}
static int cancel_race(const char *carriers) {
    setenv("BLORP_THREADS", carriers, 1);
    cancel_race_rounds();
    return blorp_memory_finish(0);
}

/* ---- races with commits (sub-landing 6g1) ---------------------------------------------------- */

/* A commit, as 6g2's emit will write one: a receive into a zeroed slot, or a send of a box the racer owns. */
#define RECEIVE(channel_, slot, index_)                                                                                \
    { .channel = (channel_), .value = (slot), .index = (index_), .direction = BLORP_CHANNEL_RECEIVE }
#define SEND(channel_, box, index_) { .channel = (channel_), .value = (box), .index = (index_), .direction = BLORP_CHANNEL_SEND }
static const size_t READER_0[] = {0};
static const size_t READER_2[] = {2};
static const struct channel_plan RENDEZVOUS[] = {{&BOXES, WIRING(0, READER_1, 1), 0}};
static atomic_int race_over;
/* A race's work branch, as emit's trampoline: its work, then its claim with emit's index. */
struct branch {
    struct blorp_task task;
    void (*work)(void);
    ptrdiff_t index;
    int cancelled; /* whether its task was cancelled as it began */
    atomic_int began;
};
static void branch_entry(void *argument) {
    struct branch *const branch = argument;
    branch->cancelled = blorp_task_cancelled();
    atomic_store(&branch->began, 1);
    if (branch->work != NULL) branch->work();
    (void)blorp_race_claim(&branch->task, branch->index);
}
/* Races `commits` and, unless the offer decides the race, `branch` and a deadline of `timeout`, as 6g2's emit will, and
 * returns the winner. */
static ptrdiff_t run_race(struct blorp_race_commit *commits, size_t count, struct branch *branch, const int64_t *timeout) {
    struct blorp_race race;
    blorp_race_open(&race, NULL);
    if (blorp_race_offer(&race, commits, count, &OPERATION_SITE) == BLORP_RACE_UNDECIDED) {
        if (branch != NULL) blorp_scope_start(&race.scope, &branch->task, branch_entry, branch);
        if (timeout != NULL) blorp_race_arm(&race, timeout);
    }
    blorp_race_park(&race);
    return blorp_race_wait(&race);
}
/* The value of the box a receive commit took, which is then released and its slot emptied, or NOTHING. */
static int64_t taken(struct box **slot) {
    if (*slot == NULL) return NOTHING;
    const int64_t value = (*slot)->value;
    box_release(slot);
    *slot = NULL;
    return value;
}
static void finish_after_race(size_t line) {
    (void)line;
    while (!atomic_load(&race_over)) yield();
}

/* A branch at index 1 wins over a receive commit at 0, which takes nothing and leaves no waiter, so the writer's next
 * send reaches the reader's plain receive. */
static void send_after_race(size_t line) {
    finish_after_race(line);
    assert(send_box(FIRST, 7) == 1);
}
static void lose_a_receive(size_t line) {
    (void)line;
    struct box *slot = NULL;
    struct blorp_race_commit commit[] = {RECEIVE(FIRST, &slot, 0)};
    struct branch branch = {.index = 1};
    assert(run_race(commit, 1, &branch, NULL) == 1 && slot == NULL && parked(&FIRST->receivers) == 0);
    atomic_store(&race_over, 1);
    assert(receive_box(FIRST) == 7 && receive_box(FIRST) == NOTHING);
}
static int race_losing_receive(void) {
    run_channel_block(2, (void (*const[])(size_t)){send_after_race, lose_a_receive}, 1, RENDEZVOUS);
    return blorp_memory_finish(0);
}

/* A ready receive commit wins over a send commit, in either try order, and the send delivers nothing: its box keeps its
 * one reference, and the reader takes the writer's next value. */
static void buffer_one(size_t line) {
    (void)line;
    assert(send_box(FIRST, 1) == 1);
}
static void receive_over_send(size_t line) {
    (void)line;
    while (!ended()) yield();
    struct box *box = box_new(99), *slot = NULL;
    struct blorp_race_commit commits[] = {SEND(&case_block.channels[1], &box, 0), RECEIVE(FIRST, &slot, 1)};
    assert(run_race(commits, 2, NULL, NULL) == 1 && commits[1].done && taken(&slot) == 1);
    assert(atomic_load(&box->count) == 1);
    box_release(&box);
    atomic_store(&race_over, 1);
    assert(send_box(&case_block.channels[1], 2) == 1);
}
static void receive_after_race(size_t line) {
    finish_after_race(line);
    assert(receive_box(&case_block.channels[1]) == 2 && receive_box(&case_block.channels[1]) == NOTHING);
}
static int race_losing_send(void) {
    static const struct channel_plan plans[] = {{&BOXES, WIRING(0, READER_1, 1), 1},
                                                {&BOXES, WIRING(1, READER_2, 1), 0}};
    run_channel_block(3, (void (*const[])(size_t)){buffer_one, receive_over_send, receive_after_race}, 2, plans);
    return blorp_memory_finish(0);
}

/* Each round a value is buffered before a race with a zero deadline begins, and the racer stalls between the race's
 * open and its offer, long enough for a deadline armed at the open to fire on another carrier: the value wins. */
enum { ZERO_DEADLINE_ROUNDS = 10000, STALL_SPINS = 20000 };
static const int64_t ZERO_DEADLINE = 0;
static void send_rounds(size_t line) {
    (void)line;
    for (int64_t value = 0; value < ZERO_DEADLINE_ROUNDS; value++) assert(send_box(FIRST, value) == 1);
}
static void race_zero_deadlines(size_t line) {
    (void)line;
    for (int64_t value = 0; value < ZERO_DEADLINE_ROUNDS; value++) {
        while (buffered() == 0) yield();
        struct box *slot = NULL;
        struct blorp_race_commit commit[] = {RECEIVE(FIRST, &slot, 0)};
        struct blorp_race race;
        blorp_race_open(&race, NULL);
        for (volatile int spin = 0; spin < STALL_SPINS; spin++) {}
        if (blorp_race_offer(&race, commit, 1, NULL) == BLORP_RACE_UNDECIDED) blorp_race_arm(&race, &ZERO_DEADLINE);
        blorp_race_park(&race);
        assert(blorp_race_wait(&race) == 0 && commit[0].done && taken(&slot) == value);
    }
}
static int race_ready_beats_zero_deadline(void) {
    setenv("BLORP_THREADS", "8", 1);
    static const struct channel_plan plan[] = {{&BOXES, WIRING(0, READER_1, 1), 1}};
    run_channel_block(2, (void (*const[])(size_t)){send_rounds, race_zero_deadlines}, 1, plan);
    return blorp_memory_finish(0);
}

/* A task races a receive commit, a branch that runs until cancelled and a long deadline, and its scope is cancelled once
 * the race has parked, or after a random spin, before, during or after the offer registers: the race ends Timeout and
 * leaves no waiter. First, tasks of a cancelled scope race a ready receive commit on one carrier until a sibling sets
 * a flag, so each race must yield; each is Timeout and takes nothing. */
static atomic_int sibling_ran;
static void run_until_cancelled(void) {
    while (!blorp_task_cancelled()) yield();
}
static void race_to_cancel(void *argument) {
    struct box *slot = NULL;
    struct blorp_race_commit commit[] = {RECEIVE(FIRST, &slot, 0)};
    struct branch branch = {.work = run_until_cancelled, .index = 1};
    *(ptrdiff_t *)argument = run_race(commit, 1, &branch, &SLEEP_NANOSECONDS);
    assert(slot == NULL);
}
static void race_while_cancelled(void *argument) {
    (void)argument;
    while (!atomic_load(&sibling_ran)) {
        struct box *slot = NULL;
        struct blorp_race_commit commit[] = {RECEIVE(FIRST, &slot, 0)};
        assert(run_race(commit, 1, NULL, NULL) == BLORP_RACE_TIMEOUT && slot == NULL);
    }
}
static void set_sibling_ran(void *argument) { atomic_store((atomic_int *)argument, 1); }
static int race_cancel_rounds;
static void cancel_races(size_t line) {
    (void)line;
    struct blorp_task tasks[2];
    struct blorp_scope scope;
    while (buffered() == 0) yield();
    blorp_scope_open(&scope);
    blorp_scope_cancel(&scope);
    blorp_scope_start(&scope, &tasks[0], race_while_cancelled, NULL);
    blorp_scope_start(&scope, &tasks[1], set_sibling_ran, &sibling_ran);
    blorp_scope_wait(&scope);
    assert(receive_box(FIRST) == 1);
    for (int round = 0; round < race_cancel_rounds; round++) {
        ptrdiff_t winner = 0;
        blorp_scope_open(&scope);
        blorp_scope_start(&scope, &tasks[0], race_to_cancel, &winner);
        if (cancel_timing == CANCEL_ONCE_PARKED) yield_until_parked(&FIRST->receivers, 1);
        else random_spin(PARK_RACE_SPIN_MASK);
        blorp_scope_cancel(&scope);
        blorp_scope_wait(&scope);
        assert(winner == BLORP_RACE_TIMEOUT && parked(&FIRST->receivers) == 0);
    }
    atomic_store(&race_over, 1);
}
static void buffer_then_finish(size_t line) {
    buffer_one(line);
    finish_after_race(line);
}
static int race_cancelled(const char *carriers, int rounds, int timing) {
    setenv("BLORP_THREADS", carriers, 1);
    alarm(ALARM_SECONDS);
    cancel_timing = timing;
    race_cancel_rounds = rounds;
    static const struct channel_plan plan[] = {{&BOXES, WIRING(0, READER_1, 1), 1}};
    run_channel_block(2, (void (*const[])(size_t)){buffer_then_finish, cancel_races}, 1, plan);
    return blorp_memory_finish(0);
}

/* A race over the channels of two blocks whose addresses map to one lock shard takes that shard once: a ready commit
 * wins, and then both commits register and a branch wins. */
static struct {
    struct blorp_block block;
    struct blorp_channel channel;
    char gap[BLORP_BLOCK_LOCK_SHARDS * 64 - sizeof(struct blorp_block) - sizeof(struct blorp_channel)];
} shared[2];
static void race_on_one_shard(void *argument) {
    (void)argument;
    static const struct blorp_channel_lines lines = WIRING(0, READER_1, 1);
    for (size_t index = 0; index < 2; index++) {
        shared[index].block = (struct blorp_block){.channels = &shared[index].channel, .channel_count = 1};
        blorp_channel_open(&shared[index].channel, &BOXES, &lines, &shared[index].block, 1);
    }
    assert(blorp_block_lock_of(&shared[0].block) == blorp_block_lock_of(&shared[1].block));
    assert(send_box(&shared[1].channel, 5) == 1);
    struct box *slots[2] = {NULL, NULL};
    struct blorp_race_commit ready[] = {RECEIVE(&shared[0].channel, &slots[0], 0),
                                        RECEIVE(&shared[1].channel, &slots[1], 1)};
    assert(run_race(ready, 2, NULL, NULL) == 1 && taken(&slots[1]) == 5);
    struct blorp_race_commit parking[] = {RECEIVE(&shared[0].channel, &slots[0], 0),
                                          RECEIVE(&shared[1].channel, &slots[1], 1)};
    struct branch branch = {.index = 2};
    assert(run_race(parking, 2, &branch, NULL) == 2 && slots[0] == NULL && slots[1] == NULL);
    for (size_t index = 0; index < 2; index++) {
        for (size_t line = 0; line < 2; line++) blorp_block_line_done(&shared[index].block, line);
        blorp_channel_close(&shared[index].channel);
    }
}
static int race_shared_shard(void) {
    alarm(ALARM_SECONDS);
    run_nested(race_on_one_shard, 1);
    return blorp_memory_finish(0);
}

/* Each round two writers send at once to a race parked on both their channels: one value is delivered, and the other,
 * whose writer finds the race's waiter stale or gone, goes to the reader's next receive. */
enum { COUNTERPART_ROUNDS = 500 };
static atomic_int both_parked;
static void send_once_both_parked(size_t line) {
    while (!atomic_load(&both_parked)) {
        if (parked(&case_block.channels[0].receivers) == 1 && parked(&case_block.channels[1].receivers) == 1)
            atomic_store(&both_parked, 1);
        else
            yield();
    }
    assert(send_box(&case_block.channels[line], (int64_t)line) == 1);
}
static void race_two_writers(size_t line) {
    (void)line;
    struct box *slots[2] = {NULL, NULL};
    struct blorp_race_commit commits[] = {RECEIVE(&case_block.channels[0], &slots[0], 0),
                                          RECEIVE(&case_block.channels[1], &slots[1], 1)};
    const ptrdiff_t winner = run_race(commits, 2, NULL, NULL);
    assert((winner == 0 || winner == 1) && taken(&slots[winner]) == winner && slots[1 - winner] == NULL);
    assert(receive_box(&case_block.channels[1 - winner]) == 1 - winner);
    for (size_t index = 0; index < 2; index++) assert(receive_box(&case_block.channels[index]) == NOTHING);
}
static int race_two_counterparts(const char *carriers) {
    setenv("BLORP_THREADS", carriers, 1);
    static const struct channel_plan plans[] = {{&BOXES, WIRING(0, READER_2, 1), 0},
                                                {&BOXES, WIRING(1, READER_2, 1), 0}};
    for (int round = 0; round < COUNTERPART_ROUNDS; round++) {
        alarm(ALARM_SECONDS);
        atomic_store(&both_parked, 0);
        run_channel_block(3, (void (*const[])(size_t)){send_once_both_parked, send_once_both_parked, race_two_writers}, 2, plans);
    }
    return blorp_memory_finish(0);
}

/* Two lines race each other over two rendezvous, each a send of its next value on the channel it writes and a receive
 * on the other, so every transfer is an offer meeting the other line's parked commit. Each race transfers once, and
 * each line receives the other's values in order. */
enum { RACE_AGAINST_RACE_ROUNDS = 2000 };
static int64_t line_sent[2], line_taken[2];
static void race_the_other_line(size_t line) {
    struct blorp_channel *const out = &case_block.channels[line], *const in = &case_block.channels[1 - line];
    for (int round = 0; round < RACE_AGAINST_RACE_ROUNDS; round++) {
        struct box *box = box_new(line_sent[line]), *slot = NULL;
        struct blorp_race_commit commits[] = {SEND(out, &box, 0), RECEIVE(in, &slot, 1)};
        const ptrdiff_t winner = run_race(commits, 2, NULL, NULL);
        assert((winner == 0 || winner == 1) && commits[winner].done);
        if (winner == 0) line_sent[line]++;
        else assert(taken(&slot) == line_taken[line]++);
        box_release(&box);
    }
}
static int race_against_race(const char *carriers) {
    setenv("BLORP_THREADS", carriers, 1);
    static const struct channel_plan plans[] = {{&BOXES, WIRING(0, READER_1, 1), 0},
                                                {&BOXES, WIRING(1, READER_0, 1), 0}};
    run_channel_block(2, (void (*const[])(size_t)){race_the_other_line, race_the_other_line}, 2, plans);
    assert(line_sent[0] == line_taken[1] && line_sent[1] == line_taken[0]);
    return blorp_memory_finish(0);
}

/* A race with a send and a receive commit on one channel never pairs them: a plain receiver takes the send, from the
 * race's parked waiter at capacity 0 and from the ring at capacity 1. */
static void race_both_ways(size_t line) {
    (void)line;
    struct box *box = box_new(4), *slot = NULL;
    struct blorp_race_commit commits[] = {RECEIVE(FIRST, &slot, 0), SEND(FIRST, &box, 1)};
    assert(run_race(commits, 2, NULL, NULL) == 1 && commits[1].done && slot == NULL);
    box_release(&box);
}
static void receive_the_race_send(size_t line) {
    (void)line;
    if (FIRST->capacity == 0) yield_until_parked(&FIRST->senders, 1);
    assert(receive_box(FIRST) == 4 && receive_box(FIRST) == NOTHING);
}
static int race_same_channel(void) {
    alarm(ALARM_SECONDS);
    for (int64_t capacity = 0; capacity <= 1; capacity++) {
        const struct channel_plan plan[] = {{&BOXES, WIRING(0, READER_1, 1), capacity}};
        run_channel_block(2, (void (*const[])(size_t)){race_both_ways, receive_the_race_send}, 1, plan);
    }
    return blorp_memory_finish(0);
}

/* On one carrier, a race parks on C and D, and a plain receive parks on C behind it. The writer's send on D decides the
 * race, whose waiter on C is then stale until the race runs, and its send on C passes the stale waiter to reach the
 * plain receive. */
static void send_past_a_stale_waiter(size_t line) {
    (void)line;
    while (parked(&FIRST->receivers) != 2 || parked(&case_block.channels[1].receivers) != 1) yield();
    assert(send_box(&case_block.channels[1], 1) == 1 && send_box(FIRST, 2) == 1);
}
static void race_ahead_of_a_receive(size_t line) {
    (void)line;
    struct box *slots[2] = {NULL, NULL};
    struct blorp_race_commit commits[] = {RECEIVE(FIRST, &slots[0], 0), RECEIVE(&case_block.channels[1], &slots[1], 1)};
    assert(run_race(commits, 2, NULL, NULL) == 1 && slots[0] == NULL && taken(&slots[1]) == 1);
    assert(receive_box(FIRST) == NOTHING && receive_box(&case_block.channels[1]) == NOTHING);
}
static void receive_behind_a_race(size_t line) {
    (void)line;
    yield_until_parked(&FIRST->receivers, 1);
    assert(receive_box(FIRST) == 2 && receive_box(FIRST) == NOTHING);
}
static int race_stale_ahead_of_live(void) {
    setenv("BLORP_THREADS", "1", 1);
    alarm(ALARM_SECONDS);
    static const size_t readers[] = {1, 2};
    static const struct channel_plan plans[] = {{&BOXES, WIRING(0, readers, 2), 0},
                                                {&BOXES, WIRING(0, READER_1, 1), 0}};
    run_channel_block(3, (void (*const[])(size_t)){send_past_a_stale_waiter, race_ahead_of_a_receive, receive_behind_a_race}, 2,
               plans);
    return blorp_memory_finish(0);
}

/* A race parked with two receive commits on a channel whose writer finishes, with a plain receive parked behind them,
 * wins the first with None, and the plain receive gets nothing too; a race parked with two send commits on a channel
 * whose reader finishes wins the first with False; neither send's box is kept. */
static void finish_once_receives_park(size_t line) {
    (void)line;
    yield_until_parked(&FIRST->receivers, 3);
}
static void receive_nothing_behind_the_race(size_t line) {
    yield_until_parked(&FIRST->receivers, 2);
    receive_nothing(line);
}
static void race_the_end_and_abandonment(size_t line) {
    (void)line;
    struct box *slots[2] = {NULL, NULL}, *boxes[2] = {box_new(1), box_new(2)};
    struct blorp_race_commit receives[] = {RECEIVE(FIRST, &slots[0], 0), RECEIVE(FIRST, &slots[1], 1)};
    assert(run_race(receives, 2, NULL, NULL) == 0 && !receives[0].done && slots[0] == NULL && slots[1] == NULL);
    struct blorp_race_commit sends[] = {SEND(&case_block.channels[1], &boxes[0], 0), SEND(&case_block.channels[1], &boxes[1], 1)};
    assert(run_race(sends, 2, NULL, NULL) == 0 && !sends[0].done);
    for (size_t index = 0; index < 2; index++) {
        assert(atomic_load(&boxes[index]->count) == 1);
        box_release(&boxes[index]);
    }
}
static void finish_once_sends_park(size_t line) {
    (void)line;
    yield_until_parked(&case_block.channels[1].senders, 2);
}
static int race_end_and_abandon(void) {
    alarm(ALARM_SECONDS);
    static const size_t readers[] = {1, 3};
    static const struct channel_plan plans[] = {{&BOXES, WIRING(0, readers, 2), 0},
                                                {&BOXES, WIRING(1, READER_2, 1), 0}};
    void (*const work[])(size_t) = {finish_once_receives_park, race_the_end_and_abandonment, finish_once_sends_park,
                                    receive_nothing_behind_the_race};
    run_channel_block(4, work, 2, plans);
    return blorp_memory_finish(0);
}

/* A race parks on a channel, and a plain receive parks behind it: the writer's send goes to the race, the first live
 * waiter, and the plain receive gets the end's nothing. */
static void send_once_both_receive(size_t line) {
    (void)line;
    yield_until_parked(&FIRST->receivers, 2);
    assert(send_box(FIRST, 8) == 1);
}
static void race_ahead_of_a_plain_receive(size_t line) {
    (void)line;
    struct box *slot = NULL;
    struct blorp_race_commit commit[] = {RECEIVE(FIRST, &slot, 0)};
    assert(run_race(commit, 1, NULL, NULL) == 0 && commit[0].done && taken(&slot) == 8);
}
static void receive_nothing_behind_one(size_t line) {
    yield_until_parked(&FIRST->receivers, 1);
    receive_nothing(line);
}
static int race_live_ahead_of_plain(void) {
    alarm(ALARM_SECONDS);
    static const size_t readers[] = {1, 2};
    static const struct channel_plan plan[] = {{&BOXES, WIRING(0, readers, 2), 0}};
    run_channel_block(3, (void (*const[])(size_t)){send_once_both_receive, race_ahead_of_a_plain_receive,
                                            receive_nothing_behind_one},
               1, plan);
    return blorp_memory_finish(0);
}

/* A branch at index 1, between receive commits at 0 and 2, wins as 1. */
static void win_between_commits(size_t line) {
    (void)line;
    struct box *slots[2] = {NULL, NULL};
    struct blorp_race_commit commits[] = {RECEIVE(FIRST, &slots[0], 0), RECEIVE(&case_block.channels[1], &slots[1], 2)};
    struct branch branch = {.index = 1};
    assert(run_race(commits, 2, &branch, NULL) == 1 && slots[0] == NULL && slots[1] == NULL);
}
static int race_mixed_index(void) {
    static const struct channel_plan plans[] = {{&BOXES, WIRING(0, READER_0, 1), 0},
                                                {&BOXES, WIRING(0, READER_0, 1), 0}};
    run_channel_block(1, (void (*const[])(size_t)){win_between_commits}, 2, plans);
    return blorp_memory_finish(0);
}

/* A send decides a parked race before the racer starts its branch, which starts cancelled. */
static void send_to_parked_race(size_t line) {
    (void)line;
    yield_until_parked(&FIRST->receivers, 1);
    assert(send_box(FIRST, 6) == 1);
}
static void start_branch_once_decided(size_t line) {
    (void)line;
    struct box *slot = NULL;
    struct blorp_race_commit commit[] = {RECEIVE(FIRST, &slot, 0)};
    struct branch branch = {.index = 1};
    struct blorp_race race;
    blorp_race_open(&race, NULL);
    assert(blorp_race_offer(&race, commit, 1, NULL) == BLORP_RACE_UNDECIDED);
    while (atomic_load(&race.winner) == BLORP_RACE_UNDECIDED) sched_yield();
    blorp_scope_start(&race.scope, &branch.task, branch_entry, &branch);
    while (!atomic_load(&branch.began)) sched_yield();
    blorp_race_park(&race);
    assert(blorp_race_wait(&race) == 0 && branch.cancelled && taken(&slot) == 6);
}
static int race_late_branch(const char *carriers) {
    setenv("BLORP_THREADS", carriers, 1);
    alarm(ALARM_SECONDS);
    run_channel_block(2, (void (*const[])(size_t)){send_to_parked_race, start_branch_once_decided}, 1, RENDEZVOUS);
    return blorp_memory_finish(0);
}

/* ---- refusals -------------------------------------------------------------------------------- */

/* Opens the first channel of a block of one, off a fiber. */
static void open_alone(const struct channel_plan *plan) {
    case_block.block = (struct blorp_block){.tasks = case_block.tasks, .channels = case_block.channels, .channel_count = 1};
    blorp_channel_open(FIRST, plan->type, &plan->lines, &case_block.block, plan->capacity);
}
/* A send off a fiber stops the program. */
static int off_fiber(void) {
    static const struct channel_plan plan = {&INTEGERS, WIRING(0, READER_1, 1), 0};
    open_alone(&plan);
    const int64_t value = 1;
    (void)blorp_channel_send(FIRST, &value, NULL);
    return 1;
}
/* A capacity whose ring no memory can hold stops the program at the open. */
static int huge_capacity(void) {
    static const struct channel_plan plan = {&BOXES, WIRING(0, READER_1, 1), INT64_MAX};
    open_alone(&plan);
    return 1;
}
/* A race that arms its deadline before its offer stops the program at the offer. */
static void offer_after_the_deadline(void *argument) {
    (void)argument;
    int64_t slot = 0;
    struct blorp_race_commit commit[] = {RECEIVE(FIRST, &slot, 0)};
    struct blorp_race race;
    blorp_race_open(&race, &SLEEP_NANOSECONDS);
    (void)blorp_race_offer(&race, commit, 1, NULL);
}
static int late_offer(void) {
    static const struct channel_plan plan = {&INTEGERS, WIRING(0, READER_1, 1), 0};
    open_alone(&plan);
    run_nested(offer_after_the_deadline, 1);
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
    static const struct channel_plan plan[] = {{&BOXES, WIRING(0, READER_1, 1), 0}};
    run_channel_block(2, (void (*const[])(size_t)){read_the_console, receive_nothing}, 1, plan);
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

#ifdef PROBE_REGIONS
/* ---- regions: the deadlock detector (sub-landing 6i1) ----------------------------------------------------------- */

/* Built with -DPROBE_REGIONS, the probe includes REGION_RUNTIME, and every case above runs with its hooks compiled in.
 * The cases below run ensemble blocks as emit will in 6i2, and check the detector three ways: the oracle against brute
 * force over record sets built directly, the events over the review model's traces, and the report's text. */

/* The names in a deadlock report's entries, sorted and joined with commas after "Err:", or "Ok" for no report. */
enum { OUTCOME_NAMES = 8, OUTCOME_NAME_SIZE = 8 };
static int compare_names(const void *left, const void *right) { return strcmp(left, right); }
static void outcome_of(const struct blorp_string *report, char *out, size_t size) {
    if (report == NULL) {
        snprintf(out, size, "Ok");
        return;
    }
    char names[OUTCOME_NAMES][OUTCOME_NAME_SIZE];
    size_t count = 0;
    for (const char *entry = strchr(report->bytes, '\n'); entry != NULL; entry = strchr(entry + 1, '\n')) {
        const char *const name = strstr(entry, " in ") + 4;
        assert(count < OUTCOME_NAMES);
        snprintf(names[count++], OUTCOME_NAME_SIZE, "%.*s", (int)(strchr(name, ':') - name), name);
    }
    qsort(names, count, OUTCOME_NAME_SIZE, compare_names);
    size_t used = (size_t)snprintf(out, size, "Err:");
    for (size_t index = 0; index < count; index++)
        used += (size_t)snprintf(out + used, size - used, "%s%s", index > 0 ? "," : "", names[index]);
}
/* Whether `outcome` is one of `expected`'s alternatives, separated by '|'. */
static int outcome_expected(const char *expected, const char *outcome) {
    const size_t length = strlen(outcome);
    for (const char *alternative = expected; alternative != NULL; alternative = strchr(alternative, '|')) {
        if (*alternative == '|') alternative++;
        if (strncmp(alternative, outcome, length) == 0 && (alternative[length] == '\0' || alternative[length] == '|'))
            return 1;
    }
    return 0;
}

/* ---- events: the review model's configurations, run on the scheduler ---- */

/* A configuration as the review's run.py writes one: scopes, the first the region's root ensemble block opened off a
 * fiber, each opened by a task of an earlier one; channels, each of a block, with a writer line and reader lines; and
 * each task's operations. Its tasks are in order of their scope's lines. Each ensemble block's outcome is checked
 * against the model's: "Ok", or "Err:" and the functions its report names, which are the tasks' names. Where the model
 * says what an operation gives, the configuration names the tasks whose operations all transfer or all take nothing. */
enum { EVENT_SCOPES = 4, EVENT_CHANNELS = 4, EVENT_TASKS = 8, EVENT_OPS = 5, EVENT_COMMITS = 2, EVENT_ROUNDS = 20 };
/* A SERVICE_SCOPE is a service's: its first task is B(S), and each later one a worker. */
enum event_scope_kind { ENSEMBLE_SCOPE, PIPELINE_SCOPE, PLAIN_SCOPE, RACE_SCOPE, TIMED_RACE_SCOPE, SERVICE_SCOPE };
/* EVENT_WAIT yields until the root has started every line and every other recorded task of the region is parked, so
 * that what follows is the last event. A worker's EVENT_REQUEST is a receive that gives what a release or a request left
 * in its slot, EVENT_SERVE one that answers it; a body's EVENT_OPENER_REQUEST receives for its opener's worker (S1). EVENT_CALL
 * calls the service of scope `target`, EVENT_HOLD holds it and releases at once, and EVENT_HELD_CALL holds it, calls
 * through the held handle and releases. EVENT_AFTER yields until task `target` has run its operations. */
enum event_op_kind {
    EVENT_END, EVENT_SEND, EVENT_RECEIVE, EVENT_OPEN, EVENT_WAIT, EVENT_REQUEST, EVENT_SERVE, EVENT_INTERVAL_REQUEST,
    EVENT_OPENER_REQUEST, EVENT_CALL, EVENT_HOLD, EVENT_HELD_CALL, EVENT_AFTER
};
struct event_op {
    enum event_op_kind kind;
    size_t target; /* a channel, or for EVENT_OPEN a scope: a race's opener races it, or a service */
};
struct event_scope {
    enum event_scope_kind kind;
    size_t opener;                 /* a task; unused for the root */
    size_t commits[EVENT_COMMITS]; /* a race's commits' channels */
    size_t commit_count;
    unsigned sends;                /* the commits that send, by index */
    const char *outcomes;          /* an ensemble block's, or NULL */
    const char *report_has;        /* what its report must contain, or NULL */
};
struct event_channel {
    const char *name;
    size_t scope, writer;
    unsigned readers; /* tasks, by index */
    int64_t capacity;
};
struct event_task {
    const char *name;
    size_t scope;
    struct event_op ops[EVENT_OPS];
};
struct event_config {
    const char *name;
    unsigned transfers, refusals; /* tasks each of whose sends and receives must transfer, or take nothing */
    int staggered;                /* the root's opener starts each line once every task of the region is parked */
    size_t scope_count, channel_count, task_count;
    struct event_scope scopes[EVENT_SCOPES];
    struct event_channel channels[EVENT_CHANNELS];
    struct event_task tasks[EVENT_TASKS];
};
#define TASK(index) (1u << (index))
#define SEND_ON(channel) {EVENT_SEND, (channel)}
#define RECEIVE_ON(channel) {EVENT_RECEIVE, (channel)}
#define OPEN(scope) {EVENT_OPEN, (scope)}
#define NO_OPS {{EVENT_END, 0}}
#define LAST {{EVENT_WAIT, 0}}
#define PARKED_LAST {EVENT_WAIT, 0}
#define REQUEST {EVENT_REQUEST, 0}
#define SERVE {EVENT_SERVE, 0}
#define INTERVAL_REQUEST {EVENT_INTERVAL_REQUEST, 0}
#define CALL(scope) {EVENT_CALL, (scope)}
#define HOLD(scope) {EVENT_HOLD, (scope)}
#define HELD_CALL(scope) {EVENT_HELD_CALL, (scope)}
#define AFTER(task) {EVENT_AFTER, (task)}
#define ROOT(outcomes) {ENSEMBLE_SCOPE, 0, {0, 0}, 0, 0, (outcomes), NULL}
#define ROOT_REPORTING(outcomes, text) {ENSEMBLE_SCOPE, 0, {0, 0}, 0, 0, (outcomes), (text)}
#define CHANNEL_BLOCK(opener, outcomes) {ENSEMBLE_SCOPE, (opener), {0, 0}, 0, 0, (outcomes), NULL}
#define SCOPE(kind, opener) {(kind), (opener), {0, 0}, 0, 0, NULL, NULL}
#define NO_CHANNELS {{"-", 0, 0, 0, 0}}
static const struct event_config EVENT_CONFIGS[] = {
    /* A's and B's sends, which C's finish leaves alone on a: a knot only a finish completes */
    {"finish_knot", 0, 0, 0, 1, 2, 3, {ROOT("Err:A,B")},
     {{"a", 0, 1, TASK(0) | TASK(2), 0}, {"b", 0, 0, TASK(1), 0}},
     {{"A", 0, {SEND_ON(1)}}, {"B", 0, {SEND_ON(0)}}, {"C", 0, LAST}}},
    /* W1, the last mover under A, finishes with W2 receiving from B, which sends to A */
    {"worker_knot", 0, 0, 0, 2, 2, 4, {ROOT("Err:A,B,W2"), SCOPE(PLAIN_SCOPE, 0)},
     {{"d", 0, 1, TASK(0), 0}, {"e", 0, 1, TASK(0), 0}},
     {{"A", 0, {OPEN(1)}}, {"B", 0, {SEND_ON(0), SEND_ON(1)}}, {"W1", 1, LAST}, {"W2", 1, {RECEIVE_ON(1)}}}},
    /* the self-cancel of a channel park */
    {"self_send", 0, 0, 0, 1, 1, 1, {ROOT("Err:A")}, {{"c", 0, 0, TASK(0), 0}}, {{"A", 0, {SEND_ON(0)}}}},
    /* the self-cancel of a join park: A joins T, which sends to B, which sends to A */
    {"join_knot", 0, 0, 0, 2, 2, 3, {ROOT("Err:A,B,T"), SCOPE(PLAIN_SCOPE, 0)},
     {{"a", 0, 0, TASK(1), 0}, {"b", 0, 1, TASK(0), 0}},
     {{"A", 0, {OPEN(1)}}, {"B", 0, {SEND_ON(1)}}, {"T", 1, {SEND_ON(0)}}}},
    /* the self-cancel of a race park */
    {"race_knot", 0, 0, 0, 2, 2, 2, {ROOT("Err:A,B"), {RACE_SCOPE, 0, {0, 0}, 1, 1, NULL, NULL}},
     {{"a", 0, 0, TASK(1), 0}, {"b", 0, 1, TASK(0), 0}},
     {{"A", 0, {OPEN(1)}}, {"B", 0, {SEND_ON(1)}}}},
    /* B1: A's send parks before B, its only reader, starts, so it waits on a line not yet started */
    {"producer_consumer", 0, 0, 1, 1, 1, 2, {ROOT("Ok")}, {{"a", 0, 0, TASK(1), 0}},
     {{"A", 0, {SEND_ON(0)}}, {"B", 0, {RECEIVE_ON(0), RECEIVE_ON(0)}}}},
    /* B1 for a receive: A's receive parks before B, its writer, starts, and takes B's value; then B and C receive from
     * each other, a natural end, once C starts */
    {"all_receive", TASK(0), TASK(2), 1, 1, 3, 3, {ROOT("Ok")},
     {{"a", 0, 2, TASK(1), 0}, {"b", 0, 1, TASK(0), 0}, {"c", 0, 1, TASK(2), 0}},
     {{"A", 0, {RECEIVE_ON(1)}}, {"B", 0, {SEND_ON(1), RECEIVE_ON(0)}}, {"C", 0, {RECEIVE_ON(2)}}}},
    /* W1 decides A's race while W2 receives from B; then A sends to B */
    {"race_work", TASK(1), 0, 0, 2, 3, 4, {ROOT("Ok"), {RACE_SCOPE, 0, {0, 0}, 1, 0, NULL, NULL}},
     {{"b", 0, 1, TASK(0), 0}, {"c", 0, 1, TASK(0), 0}, {"d", 0, 0, TASK(1), 0}},
     {{"A", 0, {OPEN(1), SEND_ON(2)}}, {"B", 0, {RECEIVE_ON(2)}}, {"W1", 1, NO_OPS}, {"W2", 1, {RECEIVE_ON(1)}}}},
    /* the same decided by its only branch as that branch finishes last: the opener moves before the finish (row 14) */
    {"race_decided", TASK(1), 0, 0, 2, 2, 3, {ROOT("Ok"), {RACE_SCOPE, 0, {0, 0}, 1, 0, NULL, NULL}},
     {{"b", 0, 1, TASK(0), 0}, {"d", 0, 0, TASK(1), 0}},
     {{"A", 0, {OPEN(1), SEND_ON(1)}}, {"B", 0, {RECEIVE_ON(1)}}, {"W1", 1, LAST}}},
    /* a timed race's branch waits on its opener's line, which the deadline ends */
    {"race_timed", 0, 0, 0, 2, 1, 2, {ROOT("Ok"), SCOPE(TIMED_RACE_SCOPE, 0)}, {{"g", 0, 0, TASK(0), 0}},
     {{"A", 0, {OPEN(1)}}, {"W", 1, {SEND_ON(0)}}}},
    /* S2 in a region: Rd's finish abandons a, whose writer W joins T, which sends to J */
    {"s2_jwt", 0, 0, 0, 3, 2, 4, {ROOT("Ok"), SCOPE(PIPELINE_SCOPE, 0), SCOPE(PLAIN_SCOPE, 1)},
     {{"g", 0, 0, TASK(0), 0}, {"a", 1, 1, TASK(2), 0}},
     {{"J", 0, {OPEN(1), RECEIVE_ON(0)}}, {"W", 1, {OPEN(2)}}, {"Rd", 1, NO_OPS}, {"T", 2, {SEND_ON(0)}}}},
    /* a natural end whose component races two receives: it ends both their channels, so C's send and A's receive
     * after it take nothing */
    {"natural_race", 0, TASK(0) | TASK(1) | TASK(2), 0, 2, 3, 3, {ROOT("Ok"), {RACE_SCOPE, 0, {1, 2}, 2, 0, NULL, NULL}},
     {{"a", 0, 0, TASK(1) | TASK(2), 0}, {"b", 0, 1, TASK(0), 0}, {"c", 0, 2, TASK(0), 0}},
     {{"A", 0, {OPEN(1), RECEIVE_ON(2)}}, {"B", 0, {RECEIVE_ON(0)}}, {"C", 0, {RECEIVE_ON(0), SEND_ON(2)}}}},
    /* a timed race with a commit waits on its timer, not on B, which waits on A */
    {"race_timed_commit", 0, 0, 0, 2, 2, 2, {ROOT("Ok"), {TIMED_RACE_SCOPE, 0, {0, 0}, 1, 1, NULL, NULL}},
     {{"a", 0, 0, TASK(1), 0}, {"b", 0, 1, TASK(0), 0}},
     {{"A", 0, {OPEN(1), RECEIVE_ON(1)}}, {"B", 0, {SEND_ON(1)}}}},
    /* a knot inside a nested ensemble block, which alone it cancels */
    {"inner_knot", 0, 0, 0, 2, 2, 4, {ROOT("Ok"), CHANNEL_BLOCK(0, "Err:Z0,Z1")},
     {{"z1", 1, 2, TASK(3), 0}, {"z2", 1, 3, TASK(2), 0}},
     {{"A", 0, {OPEN(1)}}, {"B", 0, NO_OPS}, {"Z0", 1, {SEND_ON(0)}}, {"Z1", 1, {SEND_ON(1)}}}},
    /* a knot across a nested ensemble block and its outer one, which it cancels */
    {"across_knot", 0, 0, 0, 2, 3, 4, {ROOT("Err:A,B,Z0,Z1"), CHANNEL_BLOCK(0, "Ok")},
     {{"z", 1, 2, TASK(3), 0}, {"x", 0, 0, TASK(1), 0}, {"y", 0, 1, TASK(0), 0}},
     {{"A", 0, {OPEN(1)}}, {"B", 0, {SEND_ON(2)}}, {"Z0", 1, {SEND_ON(0)}}, {"Z1", 1, {SEND_ON(1)}}}},
    /* L0 joins S, whose body B receives from L1, which receives from L0: a natural end, which only the idle worker W
     * waiting on B keeps from being a mover (E2a) */
    {"idle_end", 0, TASK(1) | TASK(2) | TASK(3), 0, 2, 2, 4, {ROOT("Ok"), SCOPE(SERVICE_SCOPE, 0)},
     {{"c", 0, 1, TASK(0), 0}, {"d", 0, 0, TASK(1), 0}},
     {{"L0", 0, {OPEN(1)}}, {"L1", 0, {RECEIVE_ON(1)}}, {"B", 1, {RECEIVE_ON(0)}}, {"W", 1, {REQUEST}}}},
    /* the same, closed by L1's receive once W is idle: the forward exit counts W among those L1 could wake only because
     * activation at B admits it */
    {"idle_then_receive", 0, TASK(1) | TASK(2) | TASK(3), 0, 2, 2, 4, {ROOT("Ok"), SCOPE(SERVICE_SCOPE, 0)},
     {{"c", 0, 1, TASK(0), 0}, {"d", 0, 0, TASK(1), 0}},
     {{"L0", 0, {OPEN(1)}}, {"L1", 0, {PARKED_LAST, RECEIVE_ON(1)}}, {"B", 1, {RECEIVE_ON(0)}}, {"W", 1, {REQUEST}}}},
    /* the same, closed by W's idle park, the last event */
    {"idle_park_closes", 0, TASK(1) | TASK(2) | TASK(3), 0, 2, 2, 4, {ROOT("Ok"), SCOPE(SERVICE_SCOPE, 0)},
     {{"c", 0, 1, TASK(0), 0}, {"d", 0, 0, TASK(1), 0}},
     {{"L0", 0, {OPEN(1)}}, {"L1", 0, {RECEIVE_ON(1)}}, {"B", 1, {RECEIVE_ON(0)}}, {"W", 1, {PARKED_LAST, REQUEST}}}},
    /* T under B sends to L0, which joins S: a deadlock through B's join and two idle workers, found by the second
     * worker's park, which must end its own receive: B returns, which ends S, only once it has */
    {"idle_deadlock", 0, TASK(2) | TASK(3) | TASK(4), 0, 3, 1, 5,
     {ROOT_REPORTING("Err:L0,T,service", "probe.brp:3:1 in service: 2 workers wait for a call"),
      SCOPE(SERVICE_SCOPE, 0), SCOPE(PLAIN_SCOPE, 1)},
     {{"c", 0, 0, TASK(0), 0}},
     {{"L0", 0, {OPEN(1)}}, {"B", 1, {OPEN(2), AFTER(3)}}, {"W1", 1, {REQUEST}}, {"W2", 1, {PARKED_LAST, REQUEST}},
      {"T", 2, {SEND_ON(0)}}}},
    /* Same deadlock with workers holding armed short interval timers: blorp_service_end_idle races timer fire cleanly. */
    {"idle_interval_deadlock", 0, TASK(2) | TASK(3) | TASK(4), 0, 3, 1, 5,
     {ROOT_REPORTING("Err:L0,T,service", "probe.brp:3:1 in service: 2 workers wait for a call"),
      SCOPE(SERVICE_SCOPE, 0), SCOPE(PLAIN_SCOPE, 1)},
     {{"c", 0, 0, TASK(0), 0}},
     {{"L0", 0, {OPEN(1)}}, {"B", 1, {OPEN(2), AFTER(3)}}, {"W1", 1, {INTERVAL_REQUEST}},
      {"W2", 1, {PARKED_LAST, INTERVAL_REQUEST}}, {"T", 2, {SEND_ON(0)}}}},
    /* Clean B(S) exit (ended=1) racing armed short interval timers inside an ensemble region: every worker's IDLE
     * record moves to MOVING before B(S) finishes and the region closes with 0 parked and 0 unfinished. */
    {"idle_interval_end", 0, TASK(2) | TASK(3), 0, 2, 0, 4, {ROOT("Ok"), SCOPE(SERVICE_SCOPE, 0)}, NO_CHANNELS,
     {{"L0", 0, {OPEN(1)}}, {"B", 1, {PARKED_LAST}}, {"W1", 1, {INTERVAL_REQUEST}}, {"W2", 1, {INTERVAL_REQUEST}}}},
    /* B holds the only worker, idle, and releases it: the release moves its record, and the worker receives it */
    {"hold_release", TASK(1), 0, 0, 2, 0, 3, {ROOT("Ok"), SCOPE(SERVICE_SCOPE, 0)}, NO_CHANNELS,
     {{"L0", 0, {OPEN(1)}}, {"B", 1, {PARKED_LAST, HOLD(1)}}, {"W", 1, {REQUEST, REQUEST}}}},
    /* B holds the idle worker, which its held call wakes: the call moves the bound worker's record, and the release
     * then reaches the worker's second receive */
    {"held_call", TASK(1), 0, 0, 2, 0, 3, {ROOT("Ok"), SCOPE(SERVICE_SCOPE, 0)}, NO_CHANNELS,
     {{"L0", 0, {OPEN(1)}}, {"B", 1, {PARKED_LAST, HELD_CALL(1)}}, {"W", 1, {SERVE, REQUEST}}}},
    /* T, under B, sends to L0, which joins S, with the only worker W idle: the walk that cancels the knot marks W's
     * receive, which moves its record, and ending that receive does not move it again. Its report names one worker */
    {"idle_walked", 0, 0, 0, 3, 1, 4,
     {ROOT_REPORTING("Err:L0,T,service", "probe.brp:3:1 in service: a worker waits for a call"),
      SCOPE(SERVICE_SCOPE, 0), SCOPE(PLAIN_SCOPE, 1)},
     {{"c", 0, 0, TASK(0), 0}},
     {{"L0", 0, {OPEN(1)}}, {"B", 1, {OPEN(2)}}, {"W", 1, {REQUEST}}, {"T", 2, {PARKED_LAST, SEND_ON(0)}}}},
    /* C calls S once every other task is parked on C's later sends: L1 and the body B, and L0 joining, and sends only
     * once the worker has answered and finished, which evaluates the region. A call recorded as parked on B(S), and not
     * moved, would leave C parked, waiting on B, which waits on C, at that finish: a false natural end, which gives the
     * receives of L1 and B nothing, where C is running and sends to both */
    {"caller_moves_on", TASK(1) | TASK(2) | TASK(3), 0, 0, 2, 2, 5, {ROOT("Ok"), SCOPE(SERVICE_SCOPE, 0)},
     {{"c", 0, 2, TASK(1), 0}, {"d", 0, 2, TASK(3), 0}},
     {{"L0", 0, {OPEN(1)}}, {"L1", 0, {RECEIVE_ON(0)}}, {"C", 0, {PARKED_LAST, CALL(1), PARKED_LAST, SEND_ON(0), SEND_ON(1)}},
      {"B", 1, {RECEIVE_ON(1)}}, {"W", 1, {SERVE}}}},
    /* B calls S, and the idle worker takes the call, answers, and finishes */
    {"call_answered", TASK(1), 0, 0, 2, 0, 3, {ROOT("Ok"), SCOPE(SERVICE_SCOPE, 0)}, NO_CHANNELS,
     {{"L0", 0, {OPEN(1)}}, {"B", 1, {PARKED_LAST, CALL(1)}}, {"W", 1, {SERVE}}}},
    /* S1: B2 receives for its opener W1's Requests; the end of S1 wakes it, and S2's end wakes W2 */
    {"foreign_receive", 0, TASK(3) | TASK(4), 0, 3, 0, 5, {ROOT("Ok"), SCOPE(SERVICE_SCOPE, 0), SCOPE(SERVICE_SCOPE, 2)},
     NO_CHANNELS, {{"L0", 0, {OPEN(1)}}, {"B1", 1, {PARKED_LAST}}, {"W1", 1, {OPEN(2)}}, {"B2", 2, {{EVENT_OPENER_REQUEST, 0}}},
          {"W2", 2, {REQUEST}}}},
    /* two services, S2 opened in S1's body: the inner end comes before the outer */
    {"nested_services", 0, TASK(2) | TASK(4), 0, 3, 0, 5, {ROOT("Ok"), SCOPE(SERVICE_SCOPE, 0), SCOPE(SERVICE_SCOPE, 1)},
     NO_CHANNELS, {{"L0", 0, {OPEN(1)}}, {"B1", 1, {OPEN(2)}}, {"W1", 1, {REQUEST}}, {"B2", 2, {PARKED_LAST}}, {"W2", 2, {REQUEST}}}},
    /* two knots in one block: the report names whichever was found first */
    {"two_knots", 0, 0, 0, 1, 4, 4, {ROOT("Err:A,B|Err:C,D")},
     {{"ab", 0, 0, TASK(1), 0}, {"ba", 0, 1, TASK(0), 0}, {"cd", 0, 2, TASK(3), 0}, {"dc", 0, 3, TASK(2), 0}},
     {{"A", 0, {SEND_ON(0)}}, {"B", 0, {SEND_ON(1)}}, {"C", 0, {SEND_ON(2)}}, {"D", 0, {SEND_ON(3)}}}},
};
/* A configuration's scopes, blocks, channels and sites as emit will lay them out, one round at a time. */
static const int64_t EVENT_DEADLINE = INT64_C(1000000);
static const size_t TASK_INDEXES[EVENT_TASKS] = {0, 1, 2, 3, 4, 5, 6, 7};
struct event_scope_world {
    struct blorp_scope scope;
    struct blorp_service service; /* a SERVICE_SCOPE's, whose own scope runs its tasks */
    size_t first_task;            /* a SERVICE_SCOPE's body, its workers following */
    struct blorp_block block;
    struct blorp_race race;
    struct blorp_task tasks[EVENT_TASKS];
    struct blorp_channel channels[EVENT_CHANNELS];
    struct blorp_site site, lines[EVENT_TASKS];
    struct blorp_ensemble_block_sites sites;
    struct index_storage index;
    struct blorp_string *report;
};
static struct {
    const struct event_config *config;
    struct event_scope_world scopes[EVENT_SCOPES];
    struct blorp_channel_lines lines[EVENT_CHANNELS];
    size_t readers[EVENT_CHANNELS][EVENT_TASKS], line_of[EVENT_TASKS], slot_of[EVENT_CHANNELS], line_count[EVENT_SCOPES];
    struct blorp_site sites[EVENT_TASKS];
    atomic_int failed;
    atomic_uint cancelled; /* the tasks that ended cancelled, this round */
    atomic_uint done;      /* the tasks that have run their operations, this round */
    atomic_uint opened;    /* the scopes whose services have started, this round */
} events;
static struct blorp_channel *event_channel(size_t channel) {
    return &events.scopes[events.config->channels[channel].scope].channels[events.slot_of[channel]];
}
static void event_open(size_t scope, size_t opener);
/* Yields until the root has started at least `started` lines and exactly `unparked` unfinished tasks of its region are
 * not parked. */
static void wait_until_parked(const struct blorp_block *root, size_t started, uint32_t unparked) {
    for (int waiting = 1; waiting; yield()) {
        blorp_kernel_lock(blorp_region_lock_of(root->region));
        waiting = root->started < started || root->region->root->unfinished - root->region->root->parked != unparked;
        blorp_kernel_unlock(blorp_region_lock_of(root->region));
    }
}
static const struct blorp_service_type REQUESTS = {sizeof(int64_t), sizeof(int64_t), NULL, NULL};
static struct blorp_worker *event_worker(size_t task) {
    return &events.scopes[events.config->tasks[task].scope].service.workers[events.line_of[task] - 1];
}
/* A wait for `worker`, from its own task or the body of a service it opened, with `answer` its request's answer and
 * optional `interval_ns`; whether an action or release arrived. */
static int event_receive_request(struct blorp_worker *worker, int answer, int64_t interval_ns) {
    int64_t request = 0;
    enum blorp_service_wake_kind kind;
    do {
        kind = blorp_service_wait_next(worker, &request, interval_ns);
    } while (kind == BLORP_SW_INTERVAL);
    if (kind == BLORP_SW_ACTION && answer) blorp_service_answer(worker, &request);
    return kind == BLORP_SW_ACTION || kind == BLORP_SW_RELEASE;
}
/* Yields until the service of `scope` has started, for a task outside it that uses its handle. */
static void event_wait_started(size_t scope) {
    while (!(atomic_load(&events.opened) >> scope & 1)) yield();
}
static int event_call(size_t scope) {
    int64_t request = 1, answer = 0;
    event_wait_started(scope);
    return blorp_service_call(&events.scopes[scope].service.pool, &request, &answer);
}
static int event_hold(size_t scope) {
    const struct blorp_service_handle *const pool = &events.scopes[scope].service.pool;
    struct blorp_service_handle held = {0};
    const enum blorp_hold_outcome outcome = blorp_service_hold(pool, &held);
    if (outcome == BLORP_HOLD_BOUND) blorp_service_release(&held);
    return outcome != BLORP_HOLD_NONE;
}
/* Holds the service of `scope`, calls its held worker through the handle, which hands the call to the worker, and
 * releases; whether the call was answered. */
static int event_held_call(size_t scope) {
    int64_t request = 1, answer = 0;
    const struct blorp_service_handle *const pool = &events.scopes[scope].service.pool;
    struct blorp_service_handle held = {0};
    const enum blorp_hold_outcome outcome = blorp_service_hold(pool, &held);
    const int answered = outcome != BLORP_HOLD_NONE && blorp_service_call(&held, &request, &answer);
    if (outcome == BLORP_HOLD_BOUND) blorp_service_release(&held);
    return answered;
}
/* A task's operations, in a line's or a body's or a worker's fiber. */
static void event_run(size_t task) {
    const struct event_task *const plan = &events.config->tasks[task];
    for (size_t index = 0; index < EVENT_OPS && plan->ops[index].kind != EVENT_END; index++) {
        const struct event_op *const op = &plan->ops[index];
        int64_t value = 1;
        int transferred;
        if (op->kind == EVENT_OPEN) event_open(op->target, task);
        if (op->kind == EVENT_WAIT) wait_until_parked(&events.scopes[0].block, events.line_count[0], 1);
        if (op->kind == EVENT_AFTER)
            while (!(atomic_load(&events.done) >> op->target & 1)) yield();
        if (op->kind == EVENT_OPEN || op->kind == EVENT_WAIT || op->kind == EVENT_AFTER) continue;
        if (op->kind == EVENT_REQUEST || op->kind == EVENT_SERVE || op->kind == EVENT_INTERVAL_REQUEST)
            transferred = event_receive_request(event_worker(task), op->kind == EVENT_SERVE,
                                                op->kind == EVENT_INTERVAL_REQUEST ? EVENT_DEADLINE : 0);
        else if (op->kind == EVENT_OPENER_REQUEST)
            transferred = event_receive_request(event_worker(events.config->scopes[plan->scope].opener), 0, 0);
        else if (op->kind == EVENT_CALL) transferred = event_call(op->target);
        else if (op->kind == EVENT_HOLD) transferred = event_hold(op->target);
        else if (op->kind == EVENT_HELD_CALL) transferred = event_held_call(op->target);
        else {
            struct blorp_channel *const channel = event_channel(op->target);
            if (op->kind == EVENT_SEND) transferred = blorp_channel_send(channel, &value, &events.sites[task]);
            else transferred = blorp_channel_receive(channel, &value, &events.sites[task]);
        }
        const unsigned expected = transferred ? events.config->refusals : events.config->transfers;
        if (expected >> task & 1) {
            fprintf(stderr, "%s: %s's operation %zu %s\n", events.config->name, plan->name, index,
                    transferred ? "transferred" : "took nothing");
            atomic_store(&events.failed, 1);
        }
    }
    if (blorp_task_cancelled()) atomic_fetch_or(&events.cancelled, TASK(task));
    atomic_fetch_or(&events.done, TASK(task));
}
/* A line's or a branch's task: its operations, then its line-done or its race's claim. */
static void event_entry(void *argument) {
    const size_t task = *(const size_t *)argument;
    event_run(task);
    const struct event_scope *const scope = &events.config->scopes[events.config->tasks[task].scope];
    if (scope->kind == ENSEMBLE_SCOPE || scope->kind == PIPELINE_SCOPE)
        blorp_block_line_done(&events.scopes[events.config->tasks[task].scope].block, events.line_of[task]);
    else if (scope->kind != PLAIN_SCOPE)
        (void)blorp_race_claim(&events.scopes[events.config->tasks[task].scope].tasks[events.line_of[task]],
                               (ptrdiff_t)(scope->commit_count + events.line_of[task]));
}
static void event_service_body(struct blorp_service_handle *pool, void *frame) {
    (void)pool;
    event_run(((const struct event_scope_world *)frame)->first_task);
}
static void event_service_worker(struct blorp_worker *worker, void *frame) {
    const struct event_scope_world *const world = frame;
    blorp_service_worker_ready(worker);
    event_run(world->first_task + 1 + (size_t)(worker - world->service.workers));
}
/* Starts `scope`'s tasks in order; in a staggered configuration's root, each but the first once every task started
 * before it is parked, so that an earlier line parks waiting on one not yet started. */
static void event_start_all(size_t scope, struct blorp_scope *into) {
    const int staggered = scope == 0 && events.config->staggered;
    int started = 0;
    for (size_t task = 0; task < events.config->task_count; task++) {
        if (events.config->tasks[task].scope != scope) continue;
        if (staggered && started) wait_until_parked(&events.scopes[0].block, 0, 0);
        blorp_scope_start(into, &events.scopes[scope].tasks[events.line_of[task]], event_entry,
                          (void *)&TASK_INDEXES[task]);
        started = 1;
    }
}
/* A race as 6g2's emit will run one: a race of work alone arms its deadline as it opens, and one with commits after its
 * offer and its branches' starts. */
static void event_race(size_t scope, size_t opener) {
    const struct event_scope *const plan = &events.config->scopes[scope];
    struct blorp_race *const race = &events.scopes[scope].race;
    const int64_t *const deadline = plan->kind == TIMED_RACE_SCOPE ? &EVENT_DEADLINE : NULL;
    struct blorp_race_commit commits[EVENT_COMMITS];
    int64_t values[EVENT_COMMITS] = {1, 1};
    if (plan->commit_count == 0) {
        blorp_race_open(race, deadline);
        event_start_all(scope, &race->scope);
    } else {
        blorp_race_open(race, NULL);
        for (size_t index = 0; index < plan->commit_count; index++)
            commits[index] = (struct blorp_race_commit){
                .channel = event_channel(plan->commits[index]), .value = &values[index], .index = (ptrdiff_t)index,
                .direction = plan->sends >> index & 1 ? BLORP_CHANNEL_SEND : BLORP_CHANNEL_RECEIVE};
        if (blorp_race_offer(race, commits, plan->commit_count, &events.sites[opener]) == BLORP_RACE_UNDECIDED) {
            event_start_all(scope, &race->scope);
            if (deadline != NULL) blorp_race_arm(race, deadline);
        }
    }
    blorp_race_park(race);
    (void)blorp_race_wait(race);
}
/* Opens `scope` on `opener`, or for the root on the task of a plain scope outside the region, runs its tasks and
 * closes it, keeping an ensemble block's report. */
static void event_open(size_t scope, size_t opener) {
    const struct event_config *const config = events.config;
    if (config->scopes[scope].kind == RACE_SCOPE || config->scopes[scope].kind == TIMED_RACE_SCOPE) {
        event_race(scope, opener);
        return;
    }
    struct event_scope_world *const world = &events.scopes[scope];
    if (config->scopes[scope].kind == SERVICE_SCOPE) {
        size_t workers = 0;
        for (size_t task = 0; task < config->task_count; task++) workers += config->tasks[task].scope == scope;
        blorp_service_open(&world->service, &REQUESTS, (int64_t)workers - 1, &world->site);
        blorp_service_start(&world->service, event_service_body, event_service_worker, world);
        atomic_fetch_or(&events.opened, 1u << scope);
        blorp_scope_wait(&world->service.scope);
        blorp_service_close(&world->service);
        return;
    }
    size_t channel_count = 0;
    world->block = (struct blorp_block){.tasks = world->tasks, .channels = world->channels};
    for (size_t channel = 0; channel < config->channel_count; channel++)
        if (config->channels[channel].scope == scope) {
            blorp_channel_open(&world->channels[channel_count++], &INTEGERS, &events.lines[channel], &world->block,
                               config->channels[channel].capacity);
            world->block.channel_count = channel_count;
        }
    const struct blorp_line_index_storage index = index_of(&world->index, &world->block, events.line_count[scope]);
    if (config->scopes[scope].kind == ENSEMBLE_SCOPE)
        blorp_ensemble_block_open(&world->block, &world->scope, &world->sites, index);
    else if (config->scopes[scope].kind == PIPELINE_SCOPE) blorp_pipeline_block_open(&world->block, &world->scope, index);
    else blorp_scope_open(&world->scope);
    event_start_all(scope, &world->scope);
    blorp_scope_wait(&world->scope);
    if (config->scopes[scope].kind == ENSEMBLE_SCOPE) world->report = blorp_ensemble_block_close(&world->block);
    for (size_t index = 0; index < channel_count; index++) blorp_channel_close(&world->channels[index]);
}
/* Lays out `config`'s lines, wiring and sites: a task's operations' site names it, as does its line's. */
static void event_lay_out(const struct event_config *config) {
    events.config = config;
    size_t lines[EVENT_SCOPES] = {0}, slots[EVENT_SCOPES] = {0};
    for (size_t task = 0; task < config->task_count; task++) {
        const size_t scope = config->tasks[task].scope;
        events.line_of[task] = lines[scope]++;
        events.sites[task] = (struct blorp_site){"probe.brp", 10 + (uint32_t)task, 5, config->tasks[task].name};
        events.scopes[scope].lines[events.line_of[task]] = events.sites[task];
        if (events.line_of[task] == 0) events.scopes[scope].first_task = task;
        else assert(task == events.scopes[scope].first_task + events.line_of[task]); /* a scope's tasks are in a row */
    }
    memcpy(events.line_count, lines, sizeof lines);
    for (size_t scope = 0; scope < config->scope_count; scope++) {
        struct event_scope_world *const world = &events.scopes[scope];
        world->site = (struct blorp_site){"probe.brp", 2 + (uint32_t)scope, 1,
                                          config->scopes[scope].kind == SERVICE_SCOPE ? "service" : "block"};
        world->sites = (struct blorp_ensemble_block_sites){&world->site, world->lines};
    }
    for (size_t channel = 0; channel < config->channel_count; channel++) {
        const struct event_channel *const plan = &config->channels[channel];
        size_t count = 0;
        for (size_t task = 0; task < config->task_count; task++)
            if (plan->readers >> task & 1) events.readers[channel][count++] = events.line_of[task];
        events.slot_of[channel] = slots[plan->scope]++;
        events.lines[channel] =
            (struct blorp_channel_lines){events.line_of[plan->writer], events.readers[channel], count, plan->name};
    }
}
static void open_root(void *argument) {
    (void)argument;
    event_open(0, 0);
}
/* Whether every task a report names ended cancelled, the parker that completed its knot included. */
static int members_cancelled(const char *outcome) {
    for (const char *name = strchr(outcome, ':'); name != NULL; name = strchr(name, ',')) {
        const size_t length = strcspn(++name, ",");
        for (size_t task = 0; task < events.config->task_count; task++) {
            const char *const named = events.config->tasks[task].name;
            const int cancelled = atomic_load(&events.cancelled) >> task & 1;
            if (strlen(named) == length && strncmp(named, name, length) == 0 && !cancelled) return 0;
        }
    }
    return 1;
}
/* Runs the configuration named `name` EVENT_ROUNDS times on `carriers`; each round's every ensemble block must give one
 * of its outcomes, every member of a deadlock must end cancelled, and each report is released. */
static int events_mode(const char *name, const char *carriers) {
    setenv("BLORP_THREADS", carriers, 1);
    const struct event_config *config = NULL;
    for (size_t index = 0; index < sizeof EVENT_CONFIGS / sizeof EVENT_CONFIGS[0]; index++)
        if (strcmp(EVENT_CONFIGS[index].name, name) == 0) config = &EVENT_CONFIGS[index];
    if (config == NULL) return 2;
    event_lay_out(config);
    int failed = 0;
    for (int round = 0; round < EVENT_ROUNDS; round++) {
        alarm(ALARM_SECONDS);
        atomic_store(&events.cancelled, 0);
        atomic_store(&events.done, 0);
        atomic_store(&events.opened, 0);
        run_nested(open_root, 1);
        for (size_t scope = 0; scope < config->scope_count; scope++) {
            if (config->scopes[scope].outcomes == NULL) continue;
            char outcome[64];
            outcome_of(events.scopes[scope].report, outcome, sizeof outcome);
            if (!outcome_expected(config->scopes[scope].outcomes, outcome) || !members_cancelled(outcome)) {
                fprintf(stderr, "%s round %d block %zu: expected %s, each member cancelled; got %s\n", name, round,
                        scope, config->scopes[scope].outcomes, outcome);
                if (events.scopes[scope].report != NULL) fprintf(stderr, "%s\n", events.scopes[scope].report->bytes);
                failed = 1;
            }
            const char *const has = config->scopes[scope].report_has;
            if (has != NULL && (events.scopes[scope].report == NULL || strstr(events.scopes[scope].report->bytes, has) == NULL)) {
                fprintf(stderr, "%s round %d: the report lacks \"%s\":\n%s\n", name, round, has,
                        events.scopes[scope].report == NULL ? "(none)" : events.scopes[scope].report->bytes);
                failed = 1;
            }
            if (events.scopes[scope].report != NULL) blorp_string_release(events.scopes[scope].report);
            events.scopes[scope].report = NULL;
        }
        /* Every record that parked was moved: the region's counts are back to zero. */
        if (events.scopes[0].scope.unfinished != 0 || events.scopes[0].scope.parked != 0) {
            fprintf(stderr, "%s round %d: the region's counts are %" PRIu32 " unfinished and %" PRIu32 " parked\n", name,
                    round, events.scopes[0].scope.unfinished, events.scopes[0].scope.parked);
            failed = 1;
        }
    }
    return failed || atomic_load(&events.failed) ? 1 : blorp_memory_finish(0);
}

/* ---- the report and the ring ---- */

/* One member per row of AMENDMENTS.md's A1, built by hand, and two pairs that group: the report to the character. */
static int report_rows(void) {
    static const struct blorp_site block = {"main.brp", 3, 5, "main"}, lines[2] = {{"main.brp", 4, 9, "main"},
                                                                                  {"main.brp", 5, 9, "main"}};
    static const struct blorp_site produce = {"work.brp", 7, 5, "produce"}, consume = {"work.brp", 12, 5, "consume"},
                                   pick = {"pick.brp", 2, 5, "pick"};
    static const struct blorp_ensemble_block_sites sites = {&block, lines};
    static const struct blorp_channel_lines wiring[3] = {{.name = "jobs"}, {.name = "done"}, {.name = "results"}};
    struct blorp_task line_tasks[2] = {{.record = {0}}}, members[9] = {{.record = {0}}};
    struct blorp_block root = {.tasks = line_tasks, .sites = &sites};
    struct blorp_scope root_scope = {.block = &root}, joined = {.parent = &line_tasks[0]};
    struct blorp_channel channels[3] = {{.lines = &wiring[0], .capacity = 4}, {.lines = &wiring[1]},
                                        {.lines = &wiring[2]}};
    struct blorp_race two = {.scope = {.unfinished = 0}}, three = {.scope = {.unfinished = 1}};
    struct blorp_race_commit two_commits[2] = {{.channel = &channels[0], .direction = BLORP_CHANNEL_SEND},
                                               {.channel = &channels[2], .direction = BLORP_CHANNEL_RECEIVE}};
    struct blorp_race_commit three_commits[3] = {{.channel = &channels[0], .direction = BLORP_CHANNEL_RECEIVE},
                                                 {.channel = &channels[1], .direction = BLORP_CHANNEL_SEND},
                                                 {.channel = &channels[2], .direction = BLORP_CHANNEL_RECEIVE}};
    two.commits = two_commits;
    two.commit_count = 2;
    two.site = &pick;
    three.commits = three_commits;
    three.commit_count = 3;
    three.site = &pick;
    line_tasks[0].scope = line_tasks[1].scope = &root_scope;
    const struct {
        enum blorp_record_state state;
        union blorp_record_wait wait;
        struct blorp_task *as;
    } rows[] = {
        {BLORP_RECORD_SENDING, {.channel = {&channels[0], &produce}}, NULL},
        {BLORP_RECORD_SENDING, {.channel = {&channels[1], &produce}}, NULL},
        {BLORP_RECORD_RECEIVING, {.channel = {&channels[2], &consume}}, NULL},
        {BLORP_RECORD_SENDING, {.channel = {&channels[0], &produce}}, NULL},
        {BLORP_RECORD_RACING, {.race = &two}, NULL},
        {BLORP_RECORD_RACING, {.race = &three}, NULL},
        {BLORP_RECORD_JOINING, {.scope = &joined}, &line_tasks[1]},
        {BLORP_RECORD_JOINING, {.scope = &joined}, NULL},
        {BLORP_RECORD_JOINING, {.scope = &joined}, NULL},
    };
    struct blorp_task *first = NULL;
    for (size_t index = 0; index < sizeof rows / sizeof rows[0]; index++) {
        struct blorp_task *const member = rows[index].as != NULL ? rows[index].as : &members[index];
        if (member->scope == NULL) member->scope = rows[index].state == BLORP_RECORD_JOINING ? &joined : &root_scope;
        member->record.state = rows[index].state;
        member->record.wait = rows[index].wait;
        member->record.member_next = first;
        first = member;
    }
    /* The report's structure; `channels.test.brp` checks the word itself. */
    static const char EXPECTED[] =
        "deadlock in the " BLORP_ENSEMBLE_WORD " block at main.brp:3:5\n"
        "  main.brp:4:9 in main: 2 tasks wait for the tasks they started\n"
        "  main.brp:5:9 in main: a task waits for the tasks it started\n"
        "  pick.brp:2:5 in pick: a task waits to receive from jobs, to send on done or to receive from results, or for "
        "its branches to finish\n"
        "  pick.brp:2:5 in pick: a task waits to send on jobs or to receive from results\n"
        "  work.brp:7:5 in produce: a task waits to send on done, which has capacity 0 and no task receiving\n"
        "  work.brp:7:5 in produce: 2 tasks wait to send on jobs, which is full\n"
        "  work.brp:12:5 in consume: a task waits to receive from results, which is empty";
    struct blorp_string *const report = blorp_region_report(&root, first);
    const int matches = strcmp(report->bytes, EXPECTED) == 0;
    if (!matches) fprintf(stderr, "expected:\n%s\ngot:\n%s\n", EXPECTED, report->bytes);
    blorp_string_release(report);
    return matches ? blorp_memory_finish(0) : 1;
}

/* Three relays in a ring, each line sending on its channel of capacity 1 and receiving from the one before: each
 * fills its buffer and parks on its second send, and the knot of three sends cancels the block. Every send and
 * receive after the cancel takes nothing, and every task finishes. */
enum { RING_RELAYS = 3 };
static const struct blorp_site RING_BLOCK = {"ring.brp", 14, 5, "main"}, RELAY = {"ring.brp", 6, 12, "relay"};
static void relay(size_t line) {
    int64_t value = (int64_t)line;
    assert(blorp_channel_send(&case_block.channels[line], &value, &RELAY) == 1);
    assert(blorp_channel_send(&case_block.channels[line], &value, &RELAY) == 0);
    assert(blorp_channel_receive(&case_block.channels[(line + RING_RELAYS - 1) % RING_RELAYS], &value, &RELAY) == 0);
}
static int ring(const char *carriers) {
    setenv("BLORP_THREADS", carriers, 1);
    static const size_t readers[RING_RELAYS] = {1, 2, 0};
    static const struct blorp_site lines[RING_RELAYS] = {{"ring.brp", 15, 9, "main"}, {"ring.brp", 16, 9, "main"},
                                                         {"ring.brp", 17, 9, "main"}};
    static const struct blorp_ensemble_block_sites sites = {&RING_BLOCK, lines};
    static const struct channel_plan plans[RING_RELAYS] = {
        {&INTEGERS, {.writer = 0, .readers = &readers[0], .reader_count = 1, .name = "a"}, 1},
        {&INTEGERS, {.writer = 1, .readers = &readers[1], .reader_count = 1, .name = "b"}, 1},
        {&INTEGERS, {.writer = 2, .readers = &readers[2], .reader_count = 1, .name = "c"}, 1}};
    /* The report's structure; `channels.test.brp` checks the word itself. */
    static const char EXPECTED[] = "deadlock in the " BLORP_ENSEMBLE_WORD " block at ring.brp:14:5\n"
                                   "  ring.brp:6:12 in relay: a task waits to send on a, which is full\n"
                                   "  ring.brp:6:12 in relay: a task waits to send on b, which is full\n"
                                   "  ring.brp:6:12 in relay: a task waits to send on c, which is full";
    for (int round = 0; round < EVENT_ROUNDS; round++) {
        alarm(ALARM_SECONDS);
        case_block.block = (struct blorp_block){.tasks = case_block.tasks, .channels = case_block.channels, .channel_count = 3};
        for (size_t index = 0; index < RING_RELAYS; index++)
            blorp_channel_open(&case_block.channels[index], plans[index].type, &plans[index].lines, &case_block.block, 1);
        blorp_ensemble_block_open(&case_block.block, &case_block.scope, &sites, index_of(&case_block_index, &case_block.block, RING_RELAYS));
        for (size_t line = 0; line < RING_RELAYS; line++) {
            case_block.work[line] = relay;
            blorp_scope_start(&case_block.scope, &case_block.tasks[line], line_entry, &case_block.tasks[line]);
        }
        blorp_scope_wait(&case_block.scope);
        struct blorp_string *const report = blorp_ensemble_block_close(&case_block.block);
        for (size_t index = 0; index < RING_RELAYS; index++) blorp_channel_close(&case_block.channels[index]);
        if (report == NULL || strcmp(report->bytes, EXPECTED) != 0) {
            fprintf(stderr, "round %d: expected:\n%s\ngot:\n%s\n", round, EXPECTED,
                    report != NULL ? report->bytes : "no report");
            return 1;
        }
        blorp_string_release(report);
    }
    return blorp_memory_finish(0);
}

/* ---- racing modes, for ThreadSanitizer ---- */

/* Two lines trade a value back and forth over two rendezvous PING_PONG_TRIPS times, so each of the 100,000 parks
 * evaluates while the other line wakes; no knot may be reported. */
enum { PING_PONG_TRIPS = 50000 };
static void ping(size_t line) {
    int64_t value = 0;
    for (int trip = 0; trip < PING_PONG_TRIPS; trip++) {
        if (line == 0) assert(blorp_channel_send(&case_block.channels[0], &value, &OPERATION_SITE) == 1);
        assert(blorp_channel_receive(&case_block.channels[1 - line], &value, &OPERATION_SITE) == 1);
        if (line == 1) assert(blorp_channel_send(&case_block.channels[1], &value, &OPERATION_SITE) == 1);
    }
}
/* Three reader lines take 100, 200 and 300 values from a rendezvous and finish while the writer parks; the last
 * finish refuses its send. Finishes race parks in one region; no knot may be reported. */
enum { FINISH_ROUNDS = 20, FINISH_VALUES = 100 };
static void send_until_refused(size_t line) {
    (void)line;
    for (int64_t value = 0; send_box(FIRST, value) == 1; value++) {}
}
static void take_some(size_t line) {
    for (size_t taken = 0; taken < line * FINISH_VALUES; taken++) assert(receive_box(FIRST) != NOTHING);
}
/* A mode of the cases above or below run with run_channel_block's block opened as an ensemble block, which must close with no
 * report. */
static int as_ensemble_block(int status) {
    if (run_report != NULL) {
        fprintf(stderr, "a knot was reported in a case with none:\n%s\n", run_report->bytes);
        return 1;
    }
    return status;
}
/* Runs `work` as the one line of an outer ensemble block, which must close with no report. */
static void (*outer_work)(void);
static void outer_line(void *outer) {
    outer_work();
    blorp_block_line_done(outer, 0);
}
static int run_in_ensemble_block(void (*work)(void)) {
    static struct blorp_task line;
    static struct blorp_scope scope;
    static struct blorp_block outer;
    static struct index_storage index;
    outer = (struct blorp_block){.tasks = &line};
    outer_work = work;
    blorp_ensemble_block_open(&outer, &scope, &ENSEMBLE_SITES, index_of(&index, &outer, 1));
    blorp_scope_start(&scope, &line, outer_line, &outer);
    blorp_scope_wait(&scope);
    return as_ensemble_block(blorp_ensemble_block_close(&outer) == NULL ? blorp_memory_finish(0) : 1);
}
/* A pipeline block in an ensemble block's region whose channel has no name, which a report there could print. */
static void open_unnamed_pipeline(void) {
    static const struct channel_plan unnamed[] = {{&INTEGERS, {.writer = 0, .readers = READER_1, .reader_count = 1}, 0}};
    run_as_ensemble = 0;
    run_channel_block(2, (void (*const[])(size_t)){send_three, drain_after_end}, 1, unnamed);
}
/* Each round, an untimed race in an ensemble block nested in run_channel_block's receives from a channel of each block beside a
 * work branch. One of four deciders, in turn, decides it: the outer block's sender, the nested block's sender, the
 * branch, or a canceller of the nested block, in alternate rounds after a random spin or once the race's park has
 * recorded it RACING and then a random spin. The others act only once the race is over. The winner must be the
 * decider's, each send must transfer exactly when the race took its value, and neither block may report a knot. */
enum { DECIDER_ROUNDS = 400, DECIDER_SPIN_MASK = 0x3FFF };
enum decider { OUTER_SEND_DECIDES, INNER_SEND_DECIDES, BRANCH_DECIDES, CANCEL_DECIDES, DECIDERS };
enum { RACER, SENDER, CANCELLER, INNER_LINES };
static const size_t RACER_READS[] = {RACER};
static const struct channel_plan DECIDER_PLAN[] = {{&INTEGERS, WIRING(SENDER, RACER_READS, 1), 0}};
static struct {
    struct blorp_block block;
    struct blorp_scope scope;
    struct blorp_task tasks[INNER_LINES];
    struct blorp_channel channel;
    struct index_storage index;
    enum decider decider;
    int after_park;     /* whether the decider waits for the race to be recorded RACING before its spin */
    uint64_t spins;     /* the decider's spin, drawn by the round's opener */
    atomic_int running; /* the racer has begun, so its start, which writes its record, happened before */
    atomic_int over;    /* the race's wait has returned */
    atomic_int sent[2]; /* whether the outer and the nested send transferred */
    ptrdiff_t winner;
} nested;
/* Under the region lock, which guards a started task's record. Until the racer runs, its start may still be writing
 * its record. */
static int racer_recorded_racing(void) {
    if (!atomic_load(&nested.running)) return 0;
    blorp_kernel_lock(blorp_region_lock_of(case_block.block.region));
    const int racing = nested.tasks[RACER].record.state == BLORP_RECORD_RACING;
    blorp_kernel_unlock(blorp_region_lock_of(case_block.block.region));
    return racing;
}
/* Returns once `decider` may act: for the round's decider, after its wait and spin; for the others, once the race is
 * over. */
static void decider_turn(enum decider decider) {
    if (decider != nested.decider) {
        while (!atomic_load(&nested.over)) yield();
        return;
    }
    while (nested.after_park && !racer_recorded_racing()) yield();
    for (volatile uint64_t spin = nested.spins; spin > 0; spin--) {}
}
/* The branch wins when it decides, and otherwise runs until the race's end cancels it. */
static void decider_branch(void) {
    if (nested.decider == BRANCH_DECIDES) decider_turn(BRANCH_DECIDES);
    else run_until_cancelled();
}
static void decider_send(struct blorp_channel *channel, enum decider decider) {
    decider_turn(decider);
    int64_t value = 1;
    atomic_store(&nested.sent[decider], blorp_channel_send(channel, &value, &OPERATION_SITE));
}
static void inner_line(void *argument) {
    const size_t line = (size_t)((struct blorp_task *)argument - nested.tasks);
    if (line == RACER) {
        atomic_store(&nested.running, 1);
        int64_t values[2] = {0, 0};
        struct blorp_race_commit commits[2] = {RECEIVE(FIRST, &values[0], 0), RECEIVE(&nested.channel, &values[1], 1)};
        struct branch branch = {.work = decider_branch, .index = BRANCH_DECIDES};
        nested.winner = run_race(commits, 2, &branch, NULL);
        atomic_store(&nested.over, 1);
    } else if (line == SENDER) {
        decider_send(&nested.channel, INNER_SEND_DECIDES);
    } else {
        decider_turn(CANCEL_DECIDES);
        blorp_scope_cancel(&nested.scope);
    }
    blorp_block_line_done(&nested.block, line);
}
static void open_nested_block(size_t line) {
    (void)line;
    nested.block = (struct blorp_block){.tasks = nested.tasks, .channels = &nested.channel, .channel_count = 1};
    blorp_channel_open(&nested.channel, &INTEGERS, &DECIDER_PLAN[0].lines, &nested.block, 0);
    const struct blorp_line_index_storage index = index_of(&nested.index, &nested.block, INNER_LINES);
    blorp_ensemble_block_open(&nested.block, &nested.scope, &ENSEMBLE_SITES, index);
    for (size_t inner = 0; inner < INNER_LINES; inner++)
        blorp_scope_start(&nested.scope, &nested.tasks[inner], inner_line, &nested.tasks[inner]);
    blorp_scope_wait(&nested.scope);
    struct blorp_string *const report = blorp_ensemble_block_close(&nested.block);
    if (run_report == NULL) run_report = report;
    else if (report != NULL) blorp_string_release(report);
    blorp_channel_close(&nested.channel);
}
static void send_outer(size_t line) {
    (void)line;
    decider_send(FIRST, OUTER_SEND_DECIDES);
}
static int race_deciders(void) {
    static const ptrdiff_t WINNERS[DECIDERS] = {0, 1, BRANCH_DECIDES, BLORP_RACE_TIMEOUT};
    for (int round = 0; round < DECIDER_ROUNDS && run_report == NULL; round++) {
        alarm(ALARM_SECONDS);
        nested.decider = (enum decider)(round % DECIDERS);
        nested.after_park = round / DECIDERS % 2;
        random_spin(0);
        nested.spins = spin_seed & DECIDER_SPIN_MASK;
        atomic_store(&nested.running, 0);
        atomic_store(&nested.over, 0);
        atomic_store(&nested.sent[0], 0);
        atomic_store(&nested.sent[1], 0);
        run_channel_block(2, (void (*const[])(size_t)){open_nested_block, send_outer}, 1, DECIDER_PLAN);
        const ptrdiff_t winner = nested.winner;
        if (winner != WINNERS[nested.decider] || atomic_load(&nested.sent[0]) != (winner == 0) ||
            atomic_load(&nested.sent[1]) != (winner == 1)) {
            fprintf(stderr, "round %d: decider %d, winner %td, sends %d and %d\n", round, nested.decider, winner,
                    atomic_load(&nested.sent[0]), atomic_load(&nested.sent[1]));
            return 1;
        }
    }
    return as_ensemble_block(blorp_memory_finish(0));
}
static int region_mode(const char *mode, const char *carriers) {
    run_as_ensemble = 1;
    setenv("BLORP_THREADS", carriers, 1);
    if (strcmp(mode, "region_storm") == 0) return as_ensemble_block(storm(carriers));
    if (strcmp(mode, "region_cancel_race") == 0) return as_ensemble_block(cancel_race(carriers));
    if (strcmp(mode, "region_race_cancel_storm") == 0)
        return as_ensemble_block(race_cancelled(carriers, PARK_RACE_ROUNDS, CANCEL_AT_RANDOM));
    if (strcmp(mode, "region_race_deciders") == 0) return race_deciders();
    /* cancel_race's rounds nested in a region, so each cancel's walk starts inside it and reaches the nested block's
     * tasks part-way */
    if (strcmp(mode, "region_nested_cancel_walk") == 0) return run_in_ensemble_block(cancel_race_rounds);
    if (strcmp(mode, "region_ping_pong") == 0) {
        static const struct channel_plan plans[] = {{&INTEGERS, WIRING(0, READER_1, 1), 0},
                                                    {&INTEGERS, WIRING(1, READER_0, 1), 0}};
        run_channel_block(2, (void (*const[])(size_t)){ping, ping}, 2, plans);
        return as_ensemble_block(blorp_memory_finish(0));
    }
    if (strcmp(mode, "region_finishes") == 0) {
        static const struct channel_plan plan[] = {{&BOXES, WIRING(0, READERS_1_TO_3, 3), 0}};
        for (int round = 0; round < FINISH_ROUNDS && run_report == NULL; round++)
            run_channel_block(4, (void (*const[])(size_t)){send_until_refused, take_some, take_some, take_some}, 1, plan);
        return as_ensemble_block(blorp_memory_finish(0));
    }
    return 2;
}

/* ---- the oracle: record sets built directly, against brute force ---- */

/* Random record sets of a region, drawn from a fixed seed and filtered to the states the runtime can reach, each built
 * through the record functions the hooks call, with no scheduler, and evaluated three ways: in full, as each parked
 * task's park, and as each finished task's finish. Each result is compared with the knots found by trying every
 * subset: the smallest nonempty sets of parked tasks closed under "could be woken by", none waiting on a line not yet
 * started, each classified as a natural end or the deadlock of the innermost ensemble block enclosing its channels.
 * Scope 0 is the region's root ensemble block, opened off a fiber; a later scope is a block, a plain scope or a race,
 * opened by a task of an earlier one, so that two levels of nesting arise. */
enum { ORACLE_SCOPES = 3, ORACLE_TASKS = 7, ORACLE_CHANNELS = 3, ORACLE_DRAWS = 4000000, ORACLE_TIER_MINIMUM = 200 };
enum oracle_state {
    O_MOVING, O_FINISHED, O_DONE,  /* a line whose line-done ran, its finish not yet recorded */
    O_UNSTARTED,                   /* a line its opener has not started */
    O_CANCELLED,                   /* marked by a walk, with perhaps its waiter still linked */
    O_RECEIVE, O_SEND, O_JOIN,     /* on the scope it opened */
    O_IDLE,                        /* in a service worker's receive, with nothing queued: B(S) is its waker */
    O_RACE,                        /* parked on the race it opened, undecided */
    O_DECIDED,                     /* parked, then decided by a work branch that is still unfinished and moving */
    O_STALE,                       /* decided by a counterpart, its commits' waiters stale, its record moving */
    O_STATES
};
struct oracle_set {
    size_t scope_count, task_count, channel_count;
    enum event_scope_kind kinds[ORACLE_SCOPES];
    size_t openers[ORACLE_SCOPES], first[ORACLE_SCOPES + 1]; /* a scope's tasks are first[s] .. first[s+1]-1 */
    size_t scope_of[ORACLE_TASKS];
    enum oracle_state states[ORACLE_TASKS];
    size_t waits[ORACLE_TASKS];          /* a channel; for O_CANCELLED its waiter's channel + 1, or 0 for none */
    unsigned sending;                    /* the tasks whose O_CANCELLED waiter sends */
    unsigned bound;                      /* the O_IDLE tasks whose worker is bound to a holder, which is `holders` */
    size_t holders[ORACLE_TASKS];
    size_t channel_scopes[ORACLE_CHANNELS], writers[ORACLE_CHANNELS]; /* writer and readers are tasks */
    unsigned readers[ORACLE_CHANNELS];
    size_t commits[ORACLE_SCOPES][EVENT_COMMITS], commit_counts[ORACLE_SCOPES];
    unsigned sends[ORACLE_SCOPES];
};
struct oracle_knot {
    unsigned members;
    int block; /* the scope of the block a deadlock cancels, or -1 for a natural end */
};
struct oracle_knots {
    size_t count;
    struct oracle_knot knots[1u << ORACLE_TASKS];
};
static uint64_t oracle_seed = UINT64_C(0x2545F4914F6CDD1D);
static size_t draw(size_t bound) {
    oracle_seed ^= oracle_seed << 13;
    oracle_seed ^= oracle_seed >> 7;
    oracle_seed ^= oracle_seed << 17;
    return (size_t)(oracle_seed % bound);
}
static int is_block(enum event_scope_kind kind) { return kind == ENSEMBLE_SCOPE || kind == PIPELINE_SCOPE; }
static int is_race(enum event_scope_kind kind) { return kind == RACE_SCOPE || kind == TIMED_RACE_SCOPE; }
static int scope_parent(const struct oracle_set *set, size_t scope) {
    return scope == 0 ? -1 : (int)set->scope_of[set->openers[scope]];
}
/* Whether `task` is in `scope` or under a task of it. */
static int in_scope(const struct oracle_set *set, size_t task, size_t scope) {
    for (int at = (int)set->scope_of[task]; at >= 0; at = scope_parent(set, (size_t)at))
        if ((size_t)at == scope) return 1;
    return 0;
}
static int under(const struct oracle_set *set, size_t task, size_t line) {
    for (;;) {
        if (task == line) return 1;
        if (set->scope_of[task] == 0) return 0;
        task = set->openers[set->scope_of[task]];
    }
}
static int unfinished(const struct oracle_set *set, size_t task) {
    return set->states[task] != O_FINISHED && set->states[task] != O_UNSTARTED;
}
static int is_parked(enum oracle_state state) {
    return state == O_RECEIVE || state == O_SEND || state == O_JOIN || state == O_IDLE || state == O_RACE ||
           state == O_DECIDED;
}
/* The service scope whose worker's receive `task` is in, or -1: the task is one of its workers, or the body of a service
 * scope that one of its workers opened (S1). */
static int receives_for(const struct oracle_set *set, size_t task) {
    const size_t scope = set->scope_of[task];
    if (set->kinds[scope] != SERVICE_SCOPE) return -1;
    if (task != set->first[scope]) return (int)scope;
    const size_t outer = set->scope_of[set->openers[scope]];
    return set->kinds[outer] == SERVICE_SCOPE && set->openers[scope] != set->first[outer] ? (int)outer : -1;
}
/* The scope `task` opened, or -1. */
static int opened_by(const struct oracle_set *set, size_t task) {
    for (size_t scope = 1; scope < set->scope_count; scope++)
        if (set->openers[scope] == task) return (int)scope;
    return -1;
}
/* The unfinished tasks under the lines that could end a send or receive on `channel`, and whether one is unstarted. */
static unsigned channel_wakers(const struct oracle_set *set, size_t channel, int sends, int *outside) {
    const unsigned lines = sends ? set->readers[channel] : 1u << set->writers[channel];
    unsigned wakers = 0;
    for (size_t line = 0; line < set->task_count; line++) {
        if (!(lines >> line & 1)) continue;
        if (set->states[line] == O_UNSTARTED) *outside = 1;
        for (size_t task = 0; task < set->task_count; task++)
            if (unfinished(set, task) && under(set, task, line)) wakers |= 1u << task;
    }
    return wakers;
}
static unsigned scope_wakers(const struct oracle_set *set, size_t scope) {
    unsigned wakers = 0;
    for (size_t task = 0; task < set->task_count; task++)
        if (unfinished(set, task) && in_scope(set, task, scope)) wakers |= 1u << task;
    return wakers;
}
static unsigned brute_wakers(const struct oracle_set *set, size_t task, int *outside) {
    const enum oracle_state state = set->states[task];
    if (state == O_IDLE) {
        unsigned wakers = 0;
        for (size_t other = 0; other < set->task_count; other++)
            if (unfinished(set, other) && under(set, other, set->first[receives_for(set, task)])) wakers |= 1u << other;
        return wakers;
    }
    if (state == O_RECEIVE || state == O_SEND) return channel_wakers(set, set->waits[task], state == O_SEND, outside);
    const size_t scope = (size_t)opened_by(set, task);
    unsigned wakers = scope_wakers(set, scope);
    if (state == O_JOIN) return wakers;
    for (size_t index = 0; index < set->commit_counts[scope]; index++)
        wakers |= channel_wakers(set, set->commits[scope][index], set->sends[scope] >> index & 1, outside);
    return wakers;
}
/* The innermost ensemble block that is `scope` or encloses it. */
static int ensemble_block_of(const struct oracle_set *set, int scope) {
    while (scope >= 0 && set->kinds[scope] != ENSEMBLE_SCOPE) scope = scope_parent(set, (size_t)scope);
    return scope;
}
static int scope_encloses(const struct oracle_set *set, int outer, int scope) {
    for (; scope >= 0; scope = scope_parent(set, (size_t)scope))
        if (scope == outer) return 1;
    return 0;
}
/* Folds a member's channel waits into a knot's classification. */
static void classify(const struct oracle_set *set, size_t channel, int sends, int *deadlock, int *block) {
    *deadlock |= sends;
    const int scope = (int)set->channel_scopes[channel];
    if (*block < 0) *block = ensemble_block_of(set, scope);
    while (!scope_encloses(set, *block, scope)) *block = ensemble_block_of(set, scope_parent(set, (size_t)*block));
}
static void brute_knots(const struct oracle_set *set, struct oracle_knots *out) {
    unsigned parked = 0, wakers[ORACLE_TASKS] = {0}, closed[1u << ORACLE_TASKS];
    for (size_t task = 0; task < set->task_count; task++) {
        int outside = 0;
        if (!is_parked(set->states[task])) continue;
        wakers[task] = brute_wakers(set, task, &outside);
        if (!outside) parked |= 1u << task;
    }
    size_t closed_count = 0;
    for (unsigned subset = 1; subset < 1u << set->task_count; subset++) {
        int is_closed = (subset & ~parked) == 0;
        for (size_t task = 0; is_closed && task < set->task_count; task++)
            if ((subset >> task & 1) && (wakers[task] & ~subset) != 0) is_closed = 0;
        if (is_closed) closed[closed_count++] = subset;
    }
    out->count = 0;
    for (size_t index = 0; index < closed_count; index++) {
        int minimal = 1;
        for (size_t other = 0; other < closed_count; other++)
            if (other != index && (closed[other] & closed[index]) == closed[other]) minimal = 0;
        if (!minimal) continue;
        int deadlock = 0, block = -1;
        for (size_t task = 0; task < set->task_count; task++) {
            if (!(closed[index] >> task & 1)) continue;
            const enum oracle_state state = set->states[task];
            if (state == O_RECEIVE || state == O_SEND)
                classify(set, set->waits[task], state == O_SEND, &deadlock, &block);
            if (state != O_RACE && state != O_DECIDED) continue;
            const size_t scope = (size_t)opened_by(set, task);
            for (size_t commit = 0; commit < set->commit_counts[scope]; commit++)
                classify(set, set->commits[scope][commit], set->sends[scope] >> commit & 1, &deadlock, &block);
        }
        out->knots[out->count++] = (struct oracle_knot){closed[index], deadlock ? block : -1};
    }
}
/* Whether `task` can reach `channel`: the channel's block is its scope or encloses it. */
static int reaches(const struct oracle_set *set, size_t task, size_t channel) {
    return in_scope(set, task, set->channel_scopes[channel]);
}
static int line_ended(const struct oracle_set *set, size_t line) {
    return set->states[line] == O_DONE || set->states[line] == O_FINISHED;
}
/* Whether a waiter of `task` can be linked on `channel`: a receive's writer has not ended it, which would have claimed
 * it, and a send's readers have not all finished, which would have refused it. */
static int waiter_valid(const struct oracle_set *set, size_t task, size_t channel, int sends) {
    if (!reaches(set, task, channel)) return 0;
    if (!sends) return !line_ended(set, set->writers[channel]);
    for (size_t line = 0; line < set->task_count; line++)
        if ((set->readers[channel] >> line & 1) && !line_ended(set, line)) return 1;
    return 0;
}
/* The filter: the states the runtime can reach, so that the oracle compares nothing the detector need not handle. */
static int oracle_valid(const struct oracle_set *set) {
    for (size_t task = 0; task < set->task_count; task++) {
        const enum oracle_state state = set->states[task];
        const size_t scope = set->scope_of[task];
        const int opened = opened_by(set, task), line = is_block(set->kinds[scope]);
        if ((state == O_UNSTARTED || state == O_DONE) && !line) return 0;
        /* An idle record never has a finished waker: the service's end moves it first. */
        if (state == O_IDLE && (receives_for(set, task) < 0 || set->states[set->first[receives_for(set, task)]] == O_FINISHED))
            return 0;
        /* Lines start in order, and the opener of a block with a line to start is still starting them. */
        if (state == O_UNSTARTED && task + 1 < set->first[scope + 1] && set->states[task + 1] != O_UNSTARTED) return 0;
        if (state == O_UNSTARTED && scope > 0 && set->states[set->openers[scope]] != O_MOVING) return 0;
        if ((state == O_RECEIVE || state == O_SEND) && !waiter_valid(set, task, set->waits[task], state == O_SEND))
            return 0;
        if (state == O_CANCELLED && set->waits[task] != 0 &&
            (opened >= 0 || !waiter_valid(set, task, set->waits[task] - 1, set->sending >> task & 1)))
            return 0;
        if (opened < 0) {
            if (state == O_JOIN || state == O_RACE || state == O_DECIDED || state == O_STALE) return 0;
            continue;
        }
        /* I-Nest: an opener waits on its scope, or moves, or is cancelled. */
        const enum event_scope_kind kind = set->kinds[opened];
        const unsigned inside = scope_wakers(set, (size_t)opened);
        int branch_moving = 0, branch_finished = 0;
        for (size_t branch = set->first[opened]; branch < set->first[opened + 1]; branch++) {
            branch_moving |= set->states[branch] == O_MOVING;
            branch_finished |= set->states[branch] == O_FINISHED;
        }
        if (state != O_MOVING && state != O_CANCELLED && state != O_JOIN && !(kind == RACE_SCOPE && state >= O_RACE))
            return 0;
        if (state == O_JOIN && (inside == 0 || kind == TIMED_RACE_SCOPE)) return 0;
        if (state >= O_RACE && set->commit_counts[opened] == 0) return 0;
        /* A branch's finish follows its claim, which decides its race. */
        if ((state == O_RACE || state == O_DECIDED) && branch_finished) return 0;
        if (state == O_DECIDED && !branch_moving) return 0;
        for (size_t commit = 0; state >= O_RACE && commit < set->commit_counts[opened]; commit++)
            if (!waiter_valid(set, task, set->commits[opened][commit], set->sends[opened] >> commit & 1)) return 0;
    }
    return 1;
}
/* A random set's structure and states, unfiltered. */
static void oracle_draw(struct oracle_set *set) {
    memset(set, 0, sizeof *set);
    set->scope_count = 1;
    /* One draw in four is a service family, where a scope is mostly a service's, and a service's opener is a worker of an
     * earlier one half the time, so that a body receives for its opener's worker (S1) and a service is opened under
     * another's body, and half the tasks are parked, so that knots form through the idle workers. */
    const int services = draw(4) == 0;
    for (size_t scope = 0, scopes = 1 + draw(ORACLE_SCOPES); scope < scopes; scope++) {
        if (scope > 0) {
            size_t candidates[ORACLE_TASKS], count = 0, workers[ORACLE_TASKS], worker_count = 0;
            for (size_t task = 0; task < set->task_count; task++) {
                if (opened_by(set, task) < 0) candidates[count++] = task;
                if (opened_by(set, task) < 0 && set->kinds[set->scope_of[task]] == SERVICE_SCOPE && task != set->first[set->scope_of[task]])
                    workers[worker_count++] = task;
            }
            if (count == 0) break;
            set->kinds[scope] = services && (scope == 1 || draw(3) > 0) ? SERVICE_SCOPE : (enum event_scope_kind)draw(5);
            set->openers[scope] = candidates[draw(count)];
            if (set->kinds[scope] == SERVICE_SCOPE && worker_count > 0 && draw(2)) set->openers[scope] = workers[draw(worker_count)];
            /* An ensemble block in a body, whose knot a bound worker's holder may be in. */
            if (services && scope == 2 && opened_by(set, set->first[1]) < 0 && draw(2)) {
                set->kinds[scope] = ENSEMBLE_SCOPE;
                set->openers[scope] = set->first[1];
            }
            set->scope_count = scope + 1;
        }
        set->first[scope] = set->task_count;
        size_t count = (is_race(set->kinds[scope]) ? 0 : 1) + draw(3);
        if (set->task_count + count > ORACLE_TASKS) count = ORACLE_TASKS - set->task_count;
        for (size_t task = set->task_count; task < set->task_count + count; task++) set->scope_of[task] = scope;
        set->task_count += count;
    }
    set->first[set->scope_count] = set->task_count;
    for (size_t scope = 0; scope < set->scope_count && set->channel_count < ORACLE_CHANNELS; scope++)
        for (size_t channel = draw(3); channel > 0 && set->channel_count < ORACLE_CHANNELS; channel--) {
            if (!is_block(set->kinds[scope]) || set->first[scope] == set->first[scope + 1]) break;
            const size_t lines = set->first[scope + 1] - set->first[scope], index = set->channel_count++;
            set->channel_scopes[index] = scope;
            set->writers[index] = set->first[scope] + draw(lines);
            while (set->readers[index] == 0) set->readers[index] = (unsigned)draw(1u << lines) << set->first[scope];
        }
    for (size_t scope = 1; scope < set->scope_count && set->channel_count > 0; scope++) {
        set->commit_counts[scope] = is_race(set->kinds[scope]) ? draw(EVENT_COMMITS + 1) : 0;
        for (size_t commit = 0; commit < set->commit_counts[scope]; commit++)
            set->commits[scope][commit] = draw(set->channel_count);
        set->sends[scope] = (unsigned)draw(4);
    }
    for (size_t task = 0; task < set->task_count; task++) {
        set->states[task] = (enum oracle_state)draw(O_STATES);
        set->waits[task] = set->channel_count == 0 ? 0 : draw(set->channel_count);
        if (set->states[task] == O_CANCELLED) set->waits[task] = draw(set->channel_count + 1);
        if (draw(2)) set->sending |= 1u << task;
        if (services && draw(2)) {
            set->states[task] = (enum oracle_state)(O_RECEIVE + draw(3)); /* receive, send or join */
            set->waits[task] = set->channel_count == 0 ? 0 : draw(set->channel_count);
        }
        if ((set->states[task] == O_RECEIVE || set->states[task] == O_SEND) && set->channel_count == 0)
            set->states[task] = O_MOVING;
        /* A nested block's lines mostly send, to make knots of lines under a body. */
        if (services && set->scope_of[task] > 0 && set->kinds[set->scope_of[task]] == ENSEMBLE_SCOPE && draw(4) > 0 &&
            set->channel_count > 0) {
            set->states[task] = O_SEND;
            set->waits[task] = set->channel_count - 1;
        }
        if (receives_for(set, task) >= 0 && draw(2)) set->states[task] = O_IDLE;
    }
    /* A bound worker's holder is B(S) or a task under it, a parked one half the time, so that it may be in a knot, and
     * otherwise any. The bias toward services still under-draws a holder that is itself a bound worker's receiver in
     * another service, and three services in a chain: the tiers count both rarely. */
    for (size_t task = 0; task < set->task_count; task++) {
        if (set->states[task] != O_IDLE || receives_for(set, task) < 0 || !draw(2)) continue;
        const int parked_holder = draw(2);
        size_t holders[ORACLE_TASKS], count = 0;
        for (size_t other = 0; other < set->task_count; other++)
            if (other != task && under(set, other, set->first[receives_for(set, task)]) &&
                (!parked_holder || is_parked(set->states[other])))
                holders[count++] = other;
        if (count == 0) continue;
        set->bound |= 1u << task;
        set->holders[task] = holders[draw(count)];
    }
}
/* A set's region, built through the record functions in the order the runtime calls them: starts, finishes, parks. */
static struct {
    struct blorp_scope scopes[ORACLE_SCOPES];
    struct blorp_block blocks[ORACLE_SCOPES];
    struct blorp_race races[ORACLE_SCOPES];
    struct blorp_race_commit commits[ORACLE_SCOPES][EVENT_COMMITS];
    struct blorp_task tasks[ORACLE_TASKS];
    struct blorp_channel_waiter waiters[ORACLE_TASKS];
    struct blorp_service services[ORACLE_SCOPES]; /* a service scope's, its workers' receives being what activation walks */
    struct blorp_worker workers[ORACLE_SCOPES][ORACLE_TASKS];
    struct blorp_service_wait waits[ORACLE_TASKS];
    struct blorp_channel channels[ORACLE_CHANNELS];
    struct blorp_channel_lines lines[ORACLE_CHANNELS];
    size_t readers[ORACLE_CHANNELS][ORACLE_TASKS];
    struct index_storage index[ORACLE_SCOPES];
} oracle;
static const struct blorp_ensemble_block_sites ORACLE_SITES = {&OPERATION_SITE, LINE_SITES};
static struct blorp_scope *oracle_scope(const struct oracle_set *set, size_t scope) {
    return is_race(set->kinds[scope]) ? &oracle.races[scope].scope : &oracle.scopes[scope];
}
static struct blorp_region *oracle_region(void) { return &oracle.blocks[0].own_region; }
static void oracle_link(size_t task, size_t channel, int sends, struct blorp_race_commit *commit) {
    struct blorp_channel_waiter *const waiter = commit != NULL ? &commit->waiter : &oracle.waiters[task];
    *waiter = (struct blorp_channel_waiter){.task = &oracle.tasks[task], .commit = commit};
    blorp_channel_link(&oracle.channels[channel], sends ? BLORP_CHANNEL_SEND : BLORP_CHANNEL_RECEIVE, waiter);
}
/* An idle task: the receive it is in, which its worker records for activation, and the worker bound to its holder or
 * on its service's idle list; then its record. */
static void oracle_park_idle(const struct oracle_set *set, size_t task) {
    const size_t service = (size_t)receives_for(set, task);
    const size_t worker_task = task != set->first[service] && set->scope_of[task] == service ? task : set->openers[set->scope_of[task]];
    struct blorp_worker *const worker = &oracle.workers[service][worker_task - set->first[service] - 1];
    worker->service = &oracle.services[service];
    oracle.waits[task] = (struct blorp_service_wait){.task = &oracle.tasks[task]};
    atomic_init(&oracle.waits[task].winner, BLORP_SW_UNDECIDED);
    worker->parked = &oracle.waits[task];
    if (set->bound >> task & 1) worker->holder = &oracle.tasks[set->holders[task]];
    else blorp_service_idle_link(&oracle.services[service], worker);
    blorp_record_park(&oracle.tasks[task], BLORP_RECORD_IDLE,
                      (union blorp_record_wait){.task = &oracle.tasks[set->first[service]]});
}
static void oracle_park_channel(size_t task, size_t channel, int sends) {
    oracle_link(task, channel, sends, NULL);
    const union blorp_record_wait wait = {.channel = {&oracle.channels[channel], &OPERATION_SITE}};
    blorp_record_park(&oracle.tasks[task], sends ? BLORP_RECORD_SENDING : BLORP_RECORD_RECEIVING, wait);
}
/* Links `task`'s waiters and records its park, as its park's section does. A cancelled task with a waiter parked and
 * was then marked by a walk, and a counterpart-decided race parked and then had a commit claimed, each through its
 * hook (rows 7 and 13). */
static void oracle_park(const struct oracle_set *set, size_t task) {
    struct blorp_task *const self = &oracle.tasks[task];
    const enum oracle_state state = set->states[task];
    if (state == O_RECEIVE || state == O_SEND) oracle_park_channel(task, set->waits[task], state == O_SEND);
    if (state == O_IDLE) oracle_park_idle(set, task);
    if (state == O_CANCELLED) {
        if (set->waits[task] != 0) oracle_park_channel(task, set->waits[task] - 1, set->sending >> task & 1);
        atomic_store(&self->cancelled, 1);
        blorp_record_cancelled(self);
    }
    const int scope = opened_by(set, task);
    if (state == O_JOIN) {
        const union blorp_record_wait wait = {.scope = oracle_scope(set, (size_t)scope)};
        blorp_record_park(self, BLORP_RECORD_JOINING, wait);
    }
    if (state < O_RACE) return;
    struct blorp_race *const race = &oracle.races[scope];
    for (size_t index = 0; index < set->commit_counts[scope]; index++)
        oracle_link(task, set->commits[scope][index], set->sends[scope] >> index & 1, &oracle.commits[scope][index]);
    blorp_record_park(self, BLORP_RECORD_RACING, (union blorp_record_wait){.race = race});
    if (state != O_RACE) atomic_store(&race->winner, state == O_STALE ? 0 : (ptrdiff_t)set->commit_counts[scope]);
    if (state != O_STALE) return;
    blorp_channel_unlink(&oracle.commits[scope][0].waiter);
    blorp_record_claimed(&oracle.commits[scope][0].waiter);
}
/* Builds `set`'s region, but for `held`'s park or finish, which the caller then records. */
static void oracle_build(const struct oracle_set *set, size_t held) {
    memset(&oracle, 0, sizeof oracle);
    struct blorp_region *const region = oracle_region();
    for (size_t scope = 0; scope < set->scope_count; scope++) {
        struct blorp_scope *const into = oracle_scope(set, scope);
        struct blorp_block *const block = &oracle.blocks[scope];
        into->region = region;
        if (scope > 0) into->parent = &oracle.tasks[set->openers[scope]];
        if (is_race(set->kinds[scope])) {
            struct blorp_race *const race = &oracle.races[scope];
            into->race = race;
            race->timed = set->kinds[scope] == TIMED_RACE_SCOPE;
            race->commits = oracle.commits[scope];
            race->commit_count = set->commit_counts[scope];
            race->site = &OPERATION_SITE;
            atomic_init(&race->winner, BLORP_RACE_UNDECIDED);
            for (size_t index = 0; index < set->commit_counts[scope]; index++)
                oracle.commits[scope][index] = (struct blorp_race_commit){
                    .channel = &oracle.channels[set->commits[scope][index]], .index = (ptrdiff_t)index, .race = race,
                    .direction = set->sends[scope] >> index & 1 ? BLORP_CHANNEL_SEND : BLORP_CHANNEL_RECEIVE};
        }
        if (set->kinds[scope] == SERVICE_SCOPE) {
            oracle.services[scope] = (struct blorp_service){.workers = oracle.workers[scope],
                                                            .worker_count = set->first[scope + 1] - set->first[scope] - 1};
            oracle.tasks[set->first[scope]].record.serves = &oracle.services[scope];
        }
        if (!is_block(set->kinds[scope])) continue;
        *block = (struct blorp_block){.tasks = &oracle.tasks[set->first[scope]], .channels = oracle.channels,
                                      .sites = set->kinds[scope] == ENSEMBLE_SCOPE ? &ORACLE_SITES : NULL,
                                      .scope = into, .region = region};
        into->block = block;
        for (int outer = scope_parent(set, scope); outer >= 0; outer = scope_parent(set, (size_t)outer))
            if (block->outer == NULL && is_block(set->kinds[outer])) block->outer = &oracle.blocks[outer];
    }
    region->root = &oracle.scopes[0]; /* after the root block's layout, which holds the region */
    for (size_t channel = 0; channel < set->channel_count; channel++) {
        const size_t scope = set->channel_scopes[channel], first = set->first[scope];
        struct blorp_block *const block = &oracle.blocks[scope];
        size_t count = 0, open = 0;
        for (size_t line = first; line < set->first[scope + 1]; line++)
            if (set->readers[channel] >> line & 1) {
                oracle.readers[channel][count++] = line - first;
                open += !line_ended(set, line);
            }
        if (block->channel_count == 0) block->channels = &oracle.channels[channel];
        block->channel_count++;
        oracle.lines[channel] =
            (struct blorp_channel_lines){set->writers[channel] - first, oracle.readers[channel], count, "c"};
        oracle.channels[channel] = (struct blorp_channel){.lines = &oracle.lines[channel], .block = block,
                                                          .open_readers = open,
                                                          .ended = line_ended(set, set->writers[channel])};
    }
    for (size_t scope = 0; scope < set->scope_count; scope++)
        if (is_block(set->kinds[scope]))
            blorp_block_index_build(&oracle.blocks[scope], index_of(&oracle.index[scope], &oracle.blocks[scope],
                                                                    set->first[scope + 1] - set->first[scope]));
    for (size_t task = 0; task < set->task_count; task++) {
        struct blorp_scope *const into = oracle_scope(set, set->scope_of[task]);
        oracle.tasks[task].scope = into;
        /* A line's slot keeps an earlier run's record until its start, which the detector must never read. */
        oracle.tasks[task].record.state = BLORP_RECORD_FINISHED;
        if (set->states[task] == O_UNSTARTED) continue;
        oracle.tasks[task].record.state = BLORP_RECORD_MOVING;
        blorp_record_start(region, &oracle.tasks[task]);
    }
    for (size_t task = set->task_count; task-- > 0;)
        if (set->states[task] == O_FINISHED && task != held) blorp_record_finish(region, &oracle.tasks[task]);
    for (size_t task = 0; task < set->task_count; task++)
        if (task != held) oracle_park(set, task);
}
/* The evaluation's bottom components, as knots. */
static void oracle_components(struct blorp_task *roots, struct oracle_knots *out) {
    out->count = 0;
    for (struct blorp_task *root = roots; root != NULL; root = root->record.work_next) {
        struct oracle_knot knot = {0, root->record.cancels == NULL ? -1 : (int)(root->record.cancels - oracle.blocks)};
        for (struct blorp_task *member = root; member != NULL; member = member->record.member_next)
            knot.members |= 1u << (member - oracle.tasks);
        out->knots[out->count++] = knot;
    }
}
static int knot_in(const struct oracle_knot *knot, const struct oracle_knots *knots) {
    for (size_t index = 0; index < knots->count; index++)
        if (knots->knots[index].members == knot->members && knots->knots[index].block == knot->block) return 1;
    return 0;
}
static int knots_equal(const struct oracle_knots *left, const struct oracle_knots *right) {
    for (size_t index = 0; index < left->count; index++) if (!knot_in(&left->knots[index], right)) return 0;
    return left->count == right->count;
}
static void oracle_print(const char *how, size_t task, const struct oracle_set *set, const struct oracle_knots *found,
                         const struct oracle_knots *expected) {
    static const char *const STATES = "MFDUCrsjIRXS";
    fprintf(stderr, "disagreement at %s %zu: scopes", how, task);
    for (size_t scope = 0; scope < set->scope_count; scope++)
        fprintf(stderr, " %zu:kind%d,opener%zu,commits%zu/%u", scope, set->kinds[scope], set->openers[scope],
                set->commit_counts[scope], set->sends[scope]);
    fprintf(stderr, "; tasks");
    for (size_t index = 0; index < set->task_count; index++)
        fprintf(stderr, " %zu:s%zu%c%zu", index, set->scope_of[index], STATES[set->states[index]], set->waits[index]);
    fprintf(stderr, "; channels");
    for (size_t channel = 0; channel < set->channel_count; channel++)
        fprintf(stderr, " s%zu w%zu r%x", set->channel_scopes[channel], set->writers[channel], set->readers[channel]);
    fprintf(stderr, "; found");
    for (size_t index = 0; index < found->count; index++)
        fprintf(stderr, " %x/%d", found->knots[index].members, found->knots[index].block);
    fprintf(stderr, "; expected");
    for (size_t index = 0; index < expected->count; index++)
        fprintf(stderr, " %x/%d", expected->knots[index].members, expected->knots[index].block);
    fprintf(stderr, "\n");
}
/* After an event from `before` to `after`: a park or finish that found nothing may have taken an exit, which must have
 * been right that no knot is new, and one that searched, like every full evaluation, must have found every knot. */
static int event_agrees(struct blorp_task *roots, const struct oracle_set *before, const struct oracle_set *after,
                        enum blorp_region_event event, size_t task) {
    static const char *const HOW[] = {[BLORP_REGION_FULL] = "full", [BLORP_REGION_PARK] = "park",
                                      [BLORP_REGION_FINISH] = "finish"};
    const char *const how = HOW[event];
    struct oracle_knots found, old, now;
    oracle_components(roots, &found);
    brute_knots(after, &now);
    int agrees = knots_equal(&found, &now);
    if (roots == NULL && event != BLORP_REGION_FULL) {
        brute_knots(before, &old);
        agrees = 1;
        for (size_t index = 0; index < now.count; index++) agrees &= knot_in(&now.knots[index], &old);
    }
    if (!agrees) oracle_print(how, task, after, &found, &now);
    return agrees;
}
/* The tiers the brief names, each of which must be reached by ORACLE_TIER_MINIMUM sets. */
enum oracle_tier {
    TIER_NESTED, TIER_PLAIN, TIER_JOIN_PART, TIER_DECIDED, TIER_STALE, TIER_CANCELLED_WAITER, TIER_PART_WAY,
    TIER_S2_PENDING, TIER_TIMED, TIER_EMPTY_SCOPE, TIER_UNSTARTED, TIER_DEADLOCK, TIER_NATURAL_END,
    TIER_IDLE_UNBOUND, TIER_IDLE_BOUND, TIER_FOREIGN_RECEIVE, TIER_HOLDER_PARKED, TIER_CALLER, TIER_IDLE_NATURAL_END,
    TIER_IDLE_DEADLOCK, TIER_HANGER_ON, TIER_TWO_SERVICES, TIER_HOLDER_MOVING, TIERS
};
static const char *const TIER_NAMES[TIERS] = {
    "two levels of nesting", "plain scope", "race's join part", "decided race still recorded",
    "counterpart-decided race with stale waiters", "cancelled task with linked waiter", "walk part-way",
    "S2 pending", "timed race", "opener of a scope with nothing recorded (pool child)",
    "block with unstarted lines", "a deadlock", "a natural end", "an idle worker, unbound", "an idle worker, bound",
    "a body receiving for its opener's worker (S1)", "a bound worker's holder parked on a join or channel",
    "a caller moving while a worker serves", "a natural end through an idle worker",
    "a deadlock holding an idle worker", "a bound idle worker whose holder is in a knot",
    "a service opened under another's body", "a bound worker's holder moving"};
static unsigned oracle_tiers(const struct oracle_set *set) {
    unsigned tiers = 0;
    struct oracle_knots knots;
    brute_knots(set, &knots);
    unsigned idle = 0;
    for (size_t task = 0; task < set->task_count; task++) idle |= (unsigned)(set->states[task] == O_IDLE) << task;
    for (size_t index = 0; index < knots.count; index++) {
        const struct oracle_knot *const knot = &knots.knots[index];
        tiers |= 1u << (knot->block >= 0 ? TIER_DEADLOCK : TIER_NATURAL_END);
        if (knot->members & idle) tiers |= 1u << (knot->block >= 0 ? TIER_IDLE_DEADLOCK : TIER_IDLE_NATURAL_END);
        for (size_t task = 0; task < set->task_count; task++)
            if ((set->bound >> task & 1) && set->states[task] == O_IDLE && (knot->members >> set->holders[task] & 1) &&
                !(knot->members >> task & 1))
                tiers |= 1u << TIER_HANGER_ON;
    }
    for (size_t scope = 1; scope < set->scope_count; scope++) {
        for (size_t outer = 1; outer < scope; outer++)
            if (set->kinds[scope] == SERVICE_SCOPE && set->kinds[outer] == SERVICE_SCOPE &&
                under(set, set->openers[scope], set->first[outer]))
                tiers |= 1u << TIER_TWO_SERVICES;
        if (scope_parent(set, scope) > 0) tiers |= 1u << TIER_NESTED;
        if (set->kinds[scope] == PLAIN_SCOPE) tiers |= 1u << TIER_PLAIN;
        if (set->kinds[scope] == TIMED_RACE_SCOPE) tiers |= 1u << TIER_TIMED;
        if (scope_wakers(set, scope) == 0) tiers |= 1u << TIER_EMPTY_SCOPE;
        const enum oracle_state opener = set->states[set->openers[scope]];
        if ((opener == O_RACE || opener == O_DECIDED) && set->first[scope] < set->first[scope + 1])
            tiers |= 1u << TIER_JOIN_PART;
    }
    for (size_t channel = 0; channel < set->channel_count; channel++) {
        int open = 0;
        for (size_t line = 0; line < set->task_count; line++)
            open |= (set->readers[channel] >> line & 1) && !line_ended(set, line);
        if (!open && set->kinds[set->channel_scopes[channel]] == PIPELINE_SCOPE && unfinished(set, set->writers[channel]))
            tiers |= 1u << TIER_S2_PENDING;
    }
    for (size_t task = 0; task < set->task_count; task++) {
        const enum oracle_state state = set->states[task];
        if (state == O_IDLE) {
            tiers |= 1u << (set->bound >> task & 1 ? TIER_IDLE_BOUND : TIER_IDLE_UNBOUND);
            if (set->scope_of[task] != (size_t)receives_for(set, task)) tiers |= 1u << TIER_FOREIGN_RECEIVE;
            const enum oracle_state holder = set->states[set->holders[task]];
            if ((set->bound >> task & 1) && (holder == O_JOIN || holder == O_RECEIVE || holder == O_SEND))
                tiers |= 1u << TIER_HOLDER_PARKED;
            if ((set->bound >> task & 1) && holder == O_MOVING) tiers |= 1u << TIER_HOLDER_MOVING;
        }
        /* A task under B(S) moving while a worker of S is: a call's caller and the worker that serves it. */
        if (state == O_MOVING)
            for (size_t scope = 1; scope < set->scope_count; scope++)
                if (set->kinds[scope] == SERVICE_SCOPE && under(set, task, set->first[scope]))
                    for (size_t worker = set->first[scope] + 1; worker < set->first[scope + 1]; worker++)
                        if (set->states[worker] == O_MOVING) tiers |= 1u << TIER_CALLER;
        if (state == O_DECIDED) tiers |= 1u << TIER_DECIDED;
        if (state == O_STALE) tiers |= 1u << TIER_STALE;
        if (state == O_UNSTARTED) tiers |= 1u << TIER_UNSTARTED;
        if (state == O_CANCELLED && set->waits[task] != 0) tiers |= 1u << TIER_CANCELLED_WAITER;
        for (size_t other = 0; state == O_CANCELLED && other < set->task_count; other++)
            if (other != task && under(set, other, task) && unfinished(set, other) && set->states[other] != O_CANCELLED)
                tiers |= 1u << TIER_PART_WAY;
    }
    return tiers;
}
/* The oracle: every valid set drawn, checked in full, at each park and at each finish. With "verbose" it prints the
 * sets checked per tier. */
static int oracle_mode(int verbose) {
    size_t sets[TIERS] = {0}, parks[TIERS] = {0}, finishes[TIERS] = {0}, total = 0, disagreements = 0;
    struct oracle_set set, other;
    for (size_t round = 0; round < ORACLE_DRAWS; round++) {
        oracle_draw(&set);
        if (!oracle_valid(&set)) continue;
        total++;
        const unsigned tiers = oracle_tiers(&set);
        for (size_t tier = 0; tier < TIERS; tier++) sets[tier] += tiers >> tier & 1;
        oracle_build(&set, SIZE_MAX);
        struct blorp_task *const full = blorp_region_evaluate(oracle_region(), BLORP_REGION_FULL, NULL);
        disagreements += !event_agrees(full, &set, &set, BLORP_REGION_FULL, 0);
        for (size_t task = 0; task < set.task_count; task++) {
            if (is_parked(set.states[task]) && set.states[task] != O_DECIDED) {
                other = set;
                other.states[task] = O_MOVING;
                oracle_build(&set, task);
                oracle_park(&set, task);
                struct blorp_task *const roots =
                    blorp_region_evaluate(oracle_region(), BLORP_REGION_PARK, &oracle.tasks[task]);
                disagreements += !event_agrees(roots, &other, &set, BLORP_REGION_PARK, task);
                for (size_t tier = 0; tier < TIERS; tier++) parks[tier] += tiers >> tier & 1;
            }
            if (set.states[task] != O_FINISHED) continue;
            /* Its finish, and when it was its scope's last unfinished task under a moving opener, the joiner's move. */
            for (int joined = 0; joined < 2; joined++) {
                other = set;
                other.states[task] = is_block(set.kinds[set.scope_of[task]]) ? O_DONE : O_MOVING;
                const size_t scope = set.scope_of[task];
                if (joined && (scope == 0 || set.states[set.openers[scope]] != O_MOVING ||
                               scope_wakers(&set, scope) != 0 || set.kinds[scope] == TIMED_RACE_SCOPE))
                    continue;
                if (joined) other.states[set.openers[scope]] = O_JOIN;
                if (!oracle_valid(&other)) continue;
                oracle_build(&other, SIZE_MAX);
                blorp_record_finish(oracle_region(), &oracle.tasks[task]);
                struct blorp_task *const roots =
                    blorp_region_evaluate(oracle_region(), BLORP_REGION_FINISH, &oracle.tasks[task]);
                disagreements += !event_agrees(roots, &other, &set, BLORP_REGION_FINISH, task);
                for (size_t tier = 0; tier < TIERS; tier++) finishes[tier] += tiers >> tier & 1;
            }
        }
    }
    int reached = 1;
    for (size_t tier = 0; tier < TIERS; tier++) {
        if (verbose)
            printf("%-52s %7zu sets, %7zu parks, %7zu finishes\n", TIER_NAMES[tier], sets[tier], parks[tier],
                   finishes[tier]);
        if (sets[tier] < ORACLE_TIER_MINIMUM) {
            fprintf(stderr, "the oracle reached the tier \"%s\" in only %zu sets\n", TIER_NAMES[tier], sets[tier]);
            reached = 0;
        }
    }
    if (verbose) printf("%zu valid sets of %d drawn, %zu disagreements\n", total, ORACLE_DRAWS, disagreements);
    return disagreements == 0 && reached ? blorp_memory_finish(0) : 1;
}
#endif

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
    if (strcmp(mode, "race_losing_receive") == 0) return race_losing_receive();
    if (strcmp(mode, "race_losing_send") == 0) return race_losing_send();
    if (strcmp(mode, "race_ready_beats_zero_deadline") == 0) return race_ready_beats_zero_deadline();
    if (strcmp(mode, "race_cancelled") == 0) return race_cancelled("1", 1, CANCEL_ONCE_PARKED);
    if (strcmp(mode, "race_cancel_storm") == 0 && argc == 3) return race_cancelled(argv[2], PARK_RACE_ROUNDS, CANCEL_AT_RANDOM);
    if (strcmp(mode, "race_shared_shard") == 0) return race_shared_shard();
    if (strcmp(mode, "race_two_counterparts") == 0 && argc == 3) return race_two_counterparts(argv[2]);
    if (strcmp(mode, "race_against_race") == 0 && argc == 3) return race_against_race(argv[2]);
    if (strcmp(mode, "race_same_channel") == 0) return race_same_channel();
    if (strcmp(mode, "race_stale_ahead_of_live") == 0) return race_stale_ahead_of_live();
    if (strcmp(mode, "race_end_and_abandon") == 0) return race_end_and_abandon();
    if (strcmp(mode, "race_live_ahead_of_plain") == 0) return race_live_ahead_of_plain();
    if (strcmp(mode, "race_mixed_index") == 0) return race_mixed_index();
    if (strcmp(mode, "race_late_branch") == 0 && argc == 3) return race_late_branch(argv[2]);
    if (strcmp(mode, "off_fiber") == 0) return off_fiber();
    if (strcmp(mode, "huge_capacity") == 0) return huge_capacity();
    if (strcmp(mode, "late_offer") == 0) return late_offer();
    if (strcmp(mode, "console_stall") == 0) return console_stall();
#ifdef PROBE_REGIONS
    if (strcmp(mode, "oracle") == 0) return oracle_mode(argc == 3 && strcmp(argv[2], "verbose") == 0);
    if (strcmp(mode, "events") == 0 && argc == 4) return events_mode(argv[2], argv[3]);
    if (strcmp(mode, "report") == 0) return report_rows();
    if (strcmp(mode, "ring") == 0 && argc == 3) return ring(argv[2]);
    if (strcmp(mode, "unnamed_pipeline_channel") == 0) return run_in_ensemble_block(open_unnamed_pipeline);
    if (strncmp(mode, "region_", strlen("region_")) == 0 && argc == 3) return region_mode(mode, argv[2]);
#endif
    return 2;
}
