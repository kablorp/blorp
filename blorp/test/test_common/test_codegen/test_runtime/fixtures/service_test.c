/* Native probe of SERVICE_RUNTIME (docs/SERVICES_PLAN.md, "The C runtime"), built with the unmodified production fragments, whose
 * task lock the stall cases hook: calls, holds and their release, a task receiving for another task's worker, the cancel
 * walk at each row of the plan's cancellation table, a worker's finish and the service's end, and the storms that
 * ThreadSanitizer runs. Each case opens its service as emit will: open, start, the opener's join and close. The case is
 * the first argument, its carriers the second and its variant, where it has one, the third. A case that passes returns
 * the strict leak check's status and prints only its report; a failed assertion or a broken invariant stops it. */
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
#include "service_header_runtime.c"
#include "scheduler_runtime.c"
/* SERVICE_RUNTIME's task locks go through this. A call and a hold take their task lock first after their first cancel
 * check, and a receive after its first look under the shard alone, so when the task `stalled_task` names gets there, the
 * stall acts once, with no lock held: it cancels the task from a thread of its own, as another carrier's walk would, and
 * joins that thread; or it waits until a call is queued, or the service has ended, as another carrier would make them. */
enum stall_action { STALL_CANCEL, STALL_UNTIL_QUEUED, STALL_UNTIL_ENDED };
static _Atomic(const struct blorp_task *) stalled_task;
static enum stall_action stall_action;
static atomic_int stalled;
static int stall_over(void);
static void probe_cancel_tree(struct blorp_task *task) {
    struct blorp_cancel_walk walk;
    blorp_cancel_walk_start(&walk, task->scope->scheduler);
    blorp_cancel_walk_task(&walk, task);
    blorp_cancel_walk_finish(&walk);
}
static void *cancel_task(void *task) {
    probe_cancel_tree(task);
    return NULL;
}
static void probe_task_lock(const struct blorp_task *task) {
    const struct blorp_task *expected = task;
    if (atomic_compare_exchange_strong(&stalled_task, &expected, NULL)) {
        atomic_store(&stalled, 1);
        if (stall_action == STALL_CANCEL) {
            pthread_t canceller;
            assert(pthread_create(&canceller, NULL, cancel_task, (void *)task) == 0);
            assert(pthread_join(canceller, NULL) == 0);
        } else
            while (!stall_over()) sched_yield();
    }
    blorp_task_lock(task);
}
#define blorp_task_lock probe_task_lock
#include "service_runtime.c"
#undef blorp_task_lock

/* A case whose failure would leave a task waiting for good ends by SIGALRM instead. */
enum { ALARM_SECONDS = 10 };
/* What call_box returns when the call gave no answer. */
enum { NOTHING = -1 };
/* A sleep far longer than the alarm, so that only a cancel ends it in time. */
static const int64_t SLEEP_NANOSECONDS = INT64_C(60000000000);

/* ---- values, the service and its worker ------------------------------------------------------ */

/* A counted value, every request's and answer's, so that the leak check sees every copy the service keeps or drops. */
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
static const struct blorp_service_type BOXES = {sizeof(struct box *), sizeof(struct box *), box_retain, box_retain};

/* Requests the probe's worker treats apart: it answers GATED once the gate opens, waits for the gate after answering
 * BUSY, and answers any other request v with 10v. RELEASE is logged when BLORP_SW_RELEASE wakes a worker. */
enum { GATED = 1000, BUSY = 1001, RELEASE = 2000 };
static atomic_int gate_open;
/* What the workers received, in order, and how many returned from their wait loop. */
enum { LOG_MAX = 16 };
static _Atomic int64_t received_log[LOG_MAX];
static atomic_size_t received_reserved, received_count;
static atomic_int after_loop;

static void yield(void) { blorp_task_sleep(blorp_task_current(), 0); }
#define YIELD_UNTIL(condition)                                                                                         \
    while (!(condition)) yield()
static void log_received(int64_t value) {
    const size_t index = atomic_fetch_add(&received_reserved, 1);
    assert(index < LOG_MAX);
    atomic_store(&received_log[index], value);
    atomic_fetch_add(&received_count, 1);
}
/* Waits until the workers have received `count` requests, then whether they were `expected`. */
static int received(const int64_t *expected, size_t count) {
    YIELD_UNTIL(atomic_load(&received_count) >= count);
    if (atomic_load(&received_count) != count) return 0;
    for (size_t index = 0; index < count; index++)
        if (atomic_load(&received_log[index]) != expected[index]) return 0;
    return 1;
}
#define RECEIVED(...) received((const int64_t[]){__VA_ARGS__}, sizeof((const int64_t[]){__VA_ARGS__}) / sizeof(int64_t))

static void answer_box(struct blorp_worker *worker, int64_t value) {
    struct box *answer = box_new(value);
    blorp_service_answer(worker, &answer);
    box_release(&answer);
}
static void serve(struct blorp_worker *worker, void *frame) {
    (void)frame;
    blorp_service_worker_ready(worker);
    for (;;) {
        struct box *request = NULL;
        const enum blorp_service_wake_kind kind = blorp_service_wait_next(worker, &request, 0);
        if (kind == BLORP_SW_RELEASE) {
            log_received(RELEASE);
            continue;
        }
        if (kind != BLORP_SW_ACTION) break;
        const int64_t value = request->value;
        box_release(&request);
        log_received(value);
        if (value == GATED) YIELD_UNTIL(atomic_load(&gate_open));
        answer_box(worker, value * 10);
        if (value == BUSY) YIELD_UNTIL(atomic_load(&gate_open));
    }
    atomic_fetch_add(&after_loop, 1);
}
/* A call of a new box holding `value`: its answer's value, or NOTHING. The caller releases both boxes. */
static int64_t call_box(const struct blorp_service_handle *handle, int64_t value) {
    struct box *request = box_new(value), *answer = NULL;
    const int answered = blorp_service_call(handle, &request, &answer);
    box_release(&request);
    if (!answered) {
        assert(answer == NULL);
        return NOTHING;
    }
    const int64_t result = answer->value;
    box_release(&answer);
    return result;
}

/* with_service as emit will write it, on its opener's fiber or off every fiber. */
static void with_service(struct blorp_service *service, int64_t workers,
                         void (*body)(struct blorp_service_handle *pool, void *frame),
                         void (*work)(struct blorp_worker *worker, void *frame), void *frame) {
    blorp_service_open(service, &BOXES, workers, NULL);
    blorp_service_start(service, body, work, frame);
    blorp_scope_wait(&service->scope);
    blorp_service_close(service);
}
/* Most cases' one service, and the stall's. */
static struct blorp_service service;
static int stall_over(void) {
    struct blorp_kernel_lock *const lock = blorp_service_lock_of(&service);
    blorp_kernel_lock(lock);
    const int over = stall_action == STALL_UNTIL_QUEUED ? service.waiting.head != NULL : service.ended;
    blorp_kernel_unlock(lock);
    return over;
}
/* What a case's checks read of the service, under its lock. */
static size_t queued(const struct blorp_call_queue *queue) {
    blorp_kernel_lock(blorp_service_lock_of(&service));
    size_t count = 0;
    for (const struct blorp_call *call = queue->head; call != NULL; call = call->next) count++;
    blorp_kernel_unlock(blorp_service_lock_of(&service));
    return count;
}
static size_t idle(void) {
    blorp_kernel_lock(blorp_service_lock_of(&service));
    size_t count = 0;
    for (const struct blorp_worker *worker = service.idle; worker != NULL; worker = worker->idle_next) count++;
    blorp_kernel_unlock(blorp_service_lock_of(&service));
    return count;
}
static const struct blorp_task *receiver_of(const struct blorp_worker *worker) {
    blorp_kernel_lock(blorp_service_lock_of(&service));
    const struct blorp_task *const receiver = worker->parked != NULL ? worker->parked->task : NULL;
    blorp_kernel_unlock(blorp_service_lock_of(&service));
    return receiver;
}

/* A task a body starts: its work, the handle it uses, its value and what it saw. */
struct helper {
    struct blorp_task task;
    void (*work)(struct helper *helper);
    const struct blorp_service_handle *handle;
    int64_t value, result;
};
static void helper_entry(void *argument) {
    struct helper *const helper = argument;
    helper->work(helper);
}
static void start(struct blorp_scope *scope, struct helper *helper, void (*work)(struct helper *helper),
                  const struct blorp_service_handle *handle, int64_t value) {
    *helper = (struct helper){.work = work, .handle = handle, .value = value};
    blorp_scope_start(scope, &helper->task, helper_entry, helper);
}
static void calls(struct helper *helper) { helper->result = call_box(helper->handle, helper->value); }
/* A hold whose body makes one call, and its release. */
static void holds_and_calls(struct helper *helper) {
    struct blorp_service_handle held = {0};
    const enum blorp_hold_outcome outcome = blorp_service_hold(helper->handle, &held);
    helper->result = outcome != BLORP_HOLD_NONE ? call_box(&held, helper->value) : NOTHING;
    if (outcome == BLORP_HOLD_BOUND) blorp_service_release(&held);
}

/* ---- calls ----------------------------------------------------------------------------------- */

/* A call to the idle worker is handed over. Then, while a gated call keeps it busy, three calls queue in turn, and it
 * takes them first in, first out. */
static void calls_body(struct blorp_service_handle *pool, void *frame) {
    (void)frame;
    YIELD_UNTIL(idle() == 1);
    assert(call_box(pool, 1) == 10);
    struct helper helpers[4];
    struct blorp_scope scope;
    blorp_scope_open(&scope);
    start(&scope, &helpers[0], calls, pool, GATED);
    YIELD_UNTIL(atomic_load(&received_count) == 2);
    for (size_t index = 1; index < 4; index++) {
        start(&scope, &helpers[index], calls, pool, (int64_t)index + 1);
        YIELD_UNTIL(queued(&service.waiting) == index);
    }
    atomic_store(&gate_open, 1);
    blorp_scope_wait(&scope);
    assert(helpers[0].result == GATED * 10 && helpers[1].result == 20 && helpers[2].result == 30);
    assert(helpers[3].result == 40 && RECEIVED(1, GATED, 2, 3, 4));
}
/* An answer before the first wait, and a second answer after it, go nowhere: the caller gets the first after it. */
static void answer_twice(struct blorp_worker *worker, void *frame) {
    (void)frame;
    blorp_service_worker_ready(worker);
    struct box *request = NULL;
    answer_box(worker, 1);
    assert(blorp_service_wait_next(worker, &request, 0) == BLORP_SW_ACTION);
    answer_box(worker, request->value * 10);
    answer_box(worker, request->value * 10 + 1);
    box_release(&request);
    assert(blorp_service_wait_next(worker, &request, 0) == BLORP_SW_ENDED);
}
static void answer_once_body(struct blorp_service_handle *pool, void *frame) {
    (void)frame;
    assert(call_box(pool, 5) == 50);
}
/* A worker that waits again without answering gives that call None. */
static void receive_twice(struct blorp_worker *worker, void *frame) {
    (void)frame;
    blorp_service_worker_ready(worker);
    struct box *first = NULL, *second = NULL;
    assert(blorp_service_wait_next(worker, &first, 0) == BLORP_SW_ACTION &&
           blorp_service_wait_next(worker, &second, 0) == BLORP_SW_ACTION);
    answer_box(worker, second->value * 10);
    box_release(&first);
    box_release(&second);
    assert(blorp_service_wait_next(worker, &first, 0) == BLORP_SW_ENDED);
}
static void unanswered_body(struct blorp_service_handle *pool, void *frame) {
    (void)frame;
    assert(call_box(pool, 1) == NOTHING && call_box(pool, 2) == 20);
}
/* A call or the end that lands between a wait's two sections, after the worker has let go of the shard and before
 * it takes its task lock, is found by the second section. */
static void receive_stalled(struct blorp_worker *worker, void *frame) {
    (void)frame;
    blorp_service_worker_ready(worker);
    struct box *request = NULL;
    atomic_store(&stalled_task, &worker->task);
    if (stall_action == STALL_UNTIL_QUEUED) {
        assert(blorp_service_wait_next(worker, &request, 0) == BLORP_SW_ACTION && request->value == 1);
        answer_box(worker, 10);
        box_release(&request);
    }
    assert(blorp_service_wait_next(worker, &request, 0) == BLORP_SW_ENDED);
}
static void two_sections_body(struct blorp_service_handle *pool, void *frame) {
    (void)frame;
    YIELD_UNTIL(atomic_load(&stalled));
    if (stall_action == STALL_UNTIL_QUEUED) assert(call_box(pool, 1) == 10);
}

/* ---- holds ----------------------------------------------------------------------------------- */

/* A hold binds the idle worker at once, and its calls reach that worker in order. A hold on the held handle gives
 * BLORP_HOLD_REENTRANT, and owes no release. The binding hold's release reaches the worker waiting, which then serves
 * the pool. */
static void holds_body(struct blorp_service_handle *pool, void *frame) {
    (void)frame;
    YIELD_UNTIL(idle() == 1);
    struct blorp_service_handle held = {0}, again = {0};
    assert(blorp_service_hold(pool, &held) == BLORP_HOLD_BOUND && held.bound == &service.workers[0]);
    assert(call_box(&held, 1) == 10 && call_box(&held, 2) == 20);
    assert(blorp_service_hold(&held, &again) == BLORP_HOLD_REENTRANT && again.bound == held.bound &&
           call_box(&again, 3) == 30);
    YIELD_UNTIL(receiver_of(held.bound) != NULL);
    blorp_service_release(&held);
    assert(call_box(pool, 4) == 40 && RECEIVED(1, 2, 3, RELEASE, 4));
}
/* A release reaches a busy worker before the pool call queued behind its hold. */
static void release_first_body(struct blorp_service_handle *pool, void *frame) {
    (void)frame;
    YIELD_UNTIL(idle() == 1);
    struct blorp_service_handle held = {0};
    assert(blorp_service_hold(pool, &held) == BLORP_HOLD_BOUND);
    assert(call_box(&held, BUSY) == BUSY * 10);
    struct helper caller;
    struct blorp_scope scope;
    blorp_scope_open(&scope);
    start(&scope, &caller, calls, pool, 7);
    YIELD_UNTIL(queued(&service.waiting) == 1);
    blorp_service_release(&held);
    atomic_store(&gate_open, 1);
    blorp_scope_wait(&scope);
    assert(caller.result == 70 && RECEIVED(BUSY, RELEASE, 7));
}
/* A hold queued behind a busy worker is bound by the worker's next wait, which serves the holder's call. */
static void hold_queued_body(struct blorp_service_handle *pool, void *frame) {
    (void)frame;
    struct helper caller, holder;
    struct blorp_scope scope;
    blorp_scope_open(&scope);
    start(&scope, &caller, calls, pool, GATED);
    YIELD_UNTIL(atomic_load(&received_count) == 1);
    start(&scope, &holder, holds_and_calls, pool, 5);
    YIELD_UNTIL(queued(&service.waiting) == 1);
    atomic_store(&gate_open, 1);
    blorp_scope_wait(&scope);
    assert(caller.result == GATED * 10 && holder.result == 50 && RECEIVED(GATED, 5, RELEASE));
}
/* A task the holder starts gets nothing from the held handle, at once: a call gives None and a hold BLORP_HOLD_NONE. */
static void refused(struct helper *helper) {
    struct blorp_service_handle out = {0};
    helper->result = call_box(helper->handle, helper->value);
    assert(blorp_service_hold(helper->handle, &out) == BLORP_HOLD_NONE);
}
static void d4_body(struct blorp_service_handle *pool, void *frame) {
    (void)frame;
    struct blorp_service_handle held = {0};
    assert(blorp_service_hold(pool, &held) == BLORP_HOLD_BOUND);
    struct helper other;
    struct blorp_scope scope;
    blorp_scope_open(&scope);
    start(&scope, &other, refused, &held, 1);
    blorp_scope_wait(&scope);
    assert(other.result == NOTHING && call_box(&held, 2) == 20);
    blorp_service_release(&held);
    assert(RECEIVED(2, RELEASE));
}
/* The body of a service the holder opens acts for it, so its calls and holds on the held handle are served, one and
 * two services deep. That service's worker acts for nobody, and is refused. */
struct depth {
    const struct blorp_service_handle *held;
    int services;
};
static void refuse_held(struct blorp_worker *worker, void *frame) {
    const struct depth *const depth = frame;
    blorp_service_worker_ready(worker);
    struct box *request = NULL;
    assert(call_box(depth->held, 9) == NOTHING && blorp_service_wait_next(worker, &request, 0) == BLORP_SW_ENDED);
}
static void acting_body(struct blorp_service_handle *pool, void *frame) {
    (void)pool;
    const struct depth *const depth = frame;
    if (depth->services > 1) {
        struct depth deeper = {depth->held, depth->services - 1};
        struct blorp_service inner;
        with_service(&inner, 1, acting_body, serve, &deeper);
        return;
    }
    assert(call_box(depth->held, 3) == 30);
    struct blorp_service_handle again = {0};
    assert(blorp_service_hold(depth->held, &again) == BLORP_HOLD_REENTRANT && call_box(&again, 4) == 40);
}
static int acts_for_services;
static void acts_for_body(struct blorp_service_handle *pool, void *frame) {
    (void)frame;
    struct blorp_service_handle held = {0};
    assert(blorp_service_hold(pool, &held) == BLORP_HOLD_BOUND);
    struct depth depth = {&held, acts_for_services};
    struct blorp_service inner;
    with_service(&inner, 1, acting_body, refuse_held, &depth);
    blorp_service_release(&held);
    assert(RECEIVED(3, 4, RELEASE));
}

/* ---- foreign receive ------------------------------------------------------------------------- */

/* A worker opens a service whose body receives the worker's requests and answers them. A call is answered; the
 * service's end gives that body ENDED, and a cancel gives CANCELLED. */
static struct blorp_service inner_service;
static atomic_int foreign_returned;
static void receive_for(struct blorp_service_handle *pool, void *frame) {
    (void)pool;
    struct blorp_worker *const worker = frame;
    for (;;) {
        struct box *request = NULL;
        if (blorp_service_wait_next(worker, &request, 0) != BLORP_SW_ACTION) break;
        answer_box(worker, request->value * 10);
        box_release(&request);
    }
    atomic_store(&foreign_returned, 1);
}
static void open_receiver(struct blorp_worker *worker, void *frame) {
    (void)frame;
    blorp_service_worker_ready(worker);
    with_service(&inner_service, 1, receive_for, serve, worker);
}
static int foreign_cancelled;
static void foreign_body(struct blorp_service_handle *pool, void *frame) {
    (void)frame;
    assert(call_box(pool, 1) == 10);
    if (!foreign_cancelled) return;
    YIELD_UNTIL(receiver_of(&service.workers[0]) == &inner_service.body);
    probe_cancel_tree(&inner_service.body);
    YIELD_UNTIL(atomic_load(&foreign_returned));
    assert(call_box(pool, 2) == NOTHING);
}

/* ---- cancels: the rows of the plan's table --------------------------------------------------- */

static int cancel_row;
enum {
    CANCELLED_CALL, BETWEEN_CALL, BETWEEN_HOLD, BETWEEN_RECEIVE, QUEUED_CALL, TAKEN_CALL, ANSWERED_CALL, QUEUED_HOLD,
    HOLDER_IN_BODY, IDLE_WORKER, BOUND_WORKER, BUSY_WORKER, CANCEL_ROWS
};
static const char *const CANCEL_ROW_NAMES[CANCEL_ROWS] = {
    "cancelled_call", "between_call", "between_hold", "between_receive", "queued_call", "taken_call", "answered_call",
    "queued_hold", "holder_in_body", "idle_worker", "bound_worker", "busy_worker"};
static atomic_int go, in_body, cancel_done;
static struct helper *answered_caller;
static void calls_when_told(struct helper *helper) {
    YIELD_UNTIL(atomic_load(&go));
    calls(helper);
}
static void holds_empty(struct helper *helper) {
    struct blorp_service_handle held = {0};
    const enum blorp_hold_outcome outcome = blorp_service_hold(helper->handle, &held);
    helper->result = (int64_t)outcome;
    if (outcome == BLORP_HOLD_BOUND) blorp_service_release(&held);
}
static void cancelled_in_body(struct helper *helper) {
    struct blorp_service_handle held = {0};
    assert(blorp_service_hold(helper->handle, &held) == BLORP_HOLD_BOUND);
    assert(call_box(&held, 1) == 10);
    atomic_store(&in_body, 1);
    YIELD_UNTIL(blorp_task_cancelled());
    helper->result = call_box(&held, 2);
    blorp_service_release(&held);
}
/* The rows' workers: one whose wait is cancelled between its sections, one that cancels its caller once it has
 * answered, and one whose cancel ends the sleep it serves a call in. */
static void receive_cancelled(struct blorp_worker *worker, void *frame) {
    (void)frame;
    blorp_service_worker_ready(worker);
    struct box *request = NULL;
    atomic_store(&stalled_task, &worker->task);
    assert(blorp_service_wait_next(worker, &request, 0) == BLORP_SW_CANCELLED);
    atomic_fetch_add(&after_loop, 1);
}
static void answer_then_cancel(struct blorp_worker *worker, void *frame) {
    (void)frame;
    blorp_service_worker_ready(worker);
    struct box *request = NULL;
    assert(blorp_service_wait_next(worker, &request, 0) == BLORP_SW_ACTION);
    answer_box(worker, request->value * 10);
    box_release(&request);
    probe_cancel_tree(&answered_caller->task);
    atomic_store(&cancel_done, 1);
    assert(blorp_service_wait_next(worker, &request, 0) == BLORP_SW_ENDED);
}
static void serve_sleeping(struct blorp_worker *worker, void *frame) {
    (void)frame;
    blorp_service_worker_ready(worker);
    for (;;) {
        struct box *request = NULL;
        if (blorp_service_wait_next(worker, &request, 0) != BLORP_SW_ACTION) break;
        log_received(request->value);
        blorp_task_sleep(blorp_task_current(), SLEEP_NANOSECONDS);
        answer_box(worker, request->value * 10);
        box_release(&request);
    }
}
/* One helper in a scope of its own, which the row may cancel once `ready` holds. */
#define ONE_HELPER(work, handle, value, ready, cancels)                                                                \
    do {                                                                                                               \
        blorp_scope_open(&scope);                                                                                      \
        start(&scope, &helper, (work), (handle), (value));                                                             \
        YIELD_UNTIL(ready);                                                                                            \
        if (cancels) blorp_scope_cancel(&scope);                                                                       \
        blorp_scope_wait(&scope);                                                                                      \
    } while (0)
static void cancel_body(struct blorp_service_handle *pool, void *frame) {
    (void)frame;
    struct helper helper, gated;
    struct blorp_scope scope, busy;
    switch (cancel_row) {
    case CANCELLED_CALL: /* already cancelled at the call: it yields and gives None, and nothing is delivered */
        blorp_scope_open(&scope);
        start(&scope, &helper, calls_when_told, pool, 1);
        blorp_scope_cancel(&scope);
        atomic_store(&go, 1);
        blorp_scope_wait(&scope);
        assert(helper.result == NOTHING && call_box(pool, 2) == 20 && RECEIVED(2));
        return;
    case BETWEEN_CALL: /* marked between the first check and the locks: the check under them gives None */
    case BETWEEN_HOLD:
        YIELD_UNTIL(idle() == 1);
        blorp_scope_open(&scope);
        atomic_store(&stalled_task, &helper.task);
        start(&scope, &helper, cancel_row == BETWEEN_CALL ? calls : holds_empty, pool, 1);
        blorp_scope_wait(&scope);
        assert(helper.result == (cancel_row == BETWEEN_CALL ? NOTHING : BLORP_HOLD_NONE));
        assert(call_box(pool, 2) == 20 && RECEIVED(2));
        return;
    case BETWEEN_RECEIVE: /* the wait's parking section sees the cancel and gives CANCELLED; no worker is left */
        YIELD_UNTIL(atomic_load(&after_loop) == 1);
        assert(call_box(pool, 1) == NOTHING);
        return;
    case QUEUED_CALL: /* unlinked: None, and the worker never sees it */
    case QUEUED_HOLD: /* unlinked: BLORP_HOLD_NONE, and no release */
    case TAKEN_CALL:  /* detached: None, and the worker's answer is dropped */
        blorp_scope_open(&busy);
        start(&busy, &gated, calls, pool, GATED);
        YIELD_UNTIL(atomic_load(&received_count) == 1);
        if (cancel_row == TAKEN_CALL) blorp_scope_cancel(&busy);
        else
            ONE_HELPER(cancel_row == QUEUED_CALL ? calls : holds_empty, pool, 5, queued(&service.waiting) == 1, 1);
        atomic_store(&gate_open, 1);
        blorp_scope_wait(&busy);
        if (cancel_row == QUEUED_HOLD) assert(helper.result == BLORP_HOLD_NONE && gated.result == GATED * 10);
        else assert((cancel_row == TAKEN_CALL ? gated.result : helper.result) == NOTHING);
        assert(call_box(pool, 6) == 60 && RECEIVED(GATED, 6));
        return;
    case ANSWERED_CALL: /* answered before the walk's claim: the answer stands */
        answered_caller = &helper;
        ONE_HELPER(calls, pool, 3, 1, 0);
        YIELD_UNTIL(atomic_load(&cancel_done));
        assert(helper.result == 30);
        return;
    case HOLDER_IN_BODY: /* its calls give None from then, and the release is sent */
        ONE_HELPER(cancelled_in_body, pool, 0, atomic_load(&in_body), 1);
        assert(helper.result == NOTHING && call_box(pool, 3) == 30 && RECEIVED(1, RELEASE, 3));
        return;
    case IDLE_WORKER: /* found through service_worker and unlinked: its wait gives CANCELLED */
    case BOUND_WORKER: {
        YIELD_UNTIL(idle() == 1);
        struct blorp_service_handle held = {0};
        enum blorp_hold_outcome outcome = BLORP_HOLD_NONE;
        if (cancel_row == BOUND_WORKER) outcome = blorp_service_hold(pool, &held);
        probe_cancel_tree(&service.workers[0].task);
        YIELD_UNTIL(atomic_load(&after_loop) == 1);
        if (cancel_row == BOUND_WORKER) {
            assert(outcome == BLORP_HOLD_BOUND && call_box(&held, 1) == NOTHING);
            blorp_service_release(&held);
        }
        assert(call_box(pool, 2) == NOTHING);
        return;
    }
    case BUSY_WORKER: /* its sleep ends, and its answer still reaches the caller */
        blorp_scope_open(&scope);
        start(&scope, &helper, calls, pool, 4);
        YIELD_UNTIL(atomic_load(&received_count) == 1);
        probe_cancel_tree(&service.workers[0].task);
        blorp_scope_wait(&scope);
        assert(helper.result == 40);
        return;
    }
}

/* ---- a worker's finish and the end ----------------------------------------------------------- */

static int finish_row;
enum { FINISH_TAKEN, FINISH_BOUND, FINISH_LAST, FINISH_END, FINISH_ROWS };
static const char *const FINISH_ROW_NAMES[FINISH_ROWS] = {"taken", "bound", "last", "end"};
/* Workers that return early: with a call taken and unanswered; with a held call queued on it; or after one answer. */
static void return_with_call(struct blorp_worker *worker, void *frame) {
    (void)frame;
    blorp_service_worker_ready(worker);
    struct box *request = NULL;
    assert(blorp_service_wait_next(worker, &request, 0) == BLORP_SW_ACTION);
    box_release(&request);
}
static void return_with_held_call(struct blorp_worker *worker, void *frame) {
    (void)frame;
    blorp_service_worker_ready(worker);
    struct box *request = NULL;
    assert(blorp_service_wait_next(worker, &request, 0) == BLORP_SW_ACTION);
    answer_box(worker, request->value * 10);
    box_release(&request);
    YIELD_UNTIL(queued(&worker->held_calls) == 1);
}
static void return_after_answer(struct blorp_worker *worker, void *frame) {
    (void)frame;
    blorp_service_worker_ready(worker);
    struct box *request = NULL;
    assert(blorp_service_wait_next(worker, &request, 0) == BLORP_SW_ACTION);
    log_received(request->value);
    YIELD_UNTIL(atomic_load(&gate_open));
    answer_box(worker, request->value * 10);
    box_release(&request);
}
static void finish_body(struct blorp_service_handle *pool, void *frame) {
    (void)frame;
    switch (finish_row) {
    case FINISH_TAKEN: /* the finish gives the taken call None */
        assert(call_box(pool, 1) == NOTHING);
        return;
    case FINISH_BOUND: { /* the finish gives the held call queued on it None, drops the release, and leaves no worker */
        YIELD_UNTIL(idle() == 1);
        struct blorp_service_handle held = {0}, out = {0};
        assert(blorp_service_hold(pool, &held) == BLORP_HOLD_BOUND);
        assert(call_box(&held, 1) == 10 && call_box(&held, 2) == NOTHING);
        blorp_service_release(&held);
        assert(blorp_service_hold(pool, &out) == BLORP_HOLD_NONE);
        return;
    }
    case FINISH_LAST: { /* the last finish gives every queued call None and every queued hold BLORP_HOLD_NONE */
        struct helper gated[2], caller, holder;
        struct blorp_scope busy, scope;
        blorp_scope_open(&busy);
        start(&busy, &gated[0], calls, pool, GATED);
        start(&busy, &gated[1], calls, pool, GATED);
        YIELD_UNTIL(atomic_load(&received_count) == 2);
        blorp_scope_open(&scope);
        start(&scope, &caller, calls, pool, 3);
        YIELD_UNTIL(queued(&service.waiting) == 1);
        start(&scope, &holder, holds_empty, pool, 0);
        YIELD_UNTIL(queued(&service.waiting) == 2);
        atomic_store(&gate_open, 1);
        blorp_scope_wait(&scope);
        blorp_scope_wait(&busy);
        assert(gated[0].result == GATED * 10 && gated[1].result == GATED * 10);
        assert(caller.result == NOTHING && holder.result == BLORP_HOLD_NONE);
        return;
    }
    case FINISH_END: /* the end wakes both idle workers, whose wait gives ENDED */
        YIELD_UNTIL(idle() == 2);
        return;
    }
}
/* Counts <= 0 clamp to 1 worker so startup never wedges on a zero-worker pool. */
static void clamp_workers_body(struct blorp_service_handle *pool, void *frame) {
    (void)frame;
    assert(call_box(pool, 1) == 10);
}

/* ---- startup barrier, hold_epoch, and 2-source intervals ------------------------------------- */

static atomic_int body_ran, startup_errors_claimed, interval_count;
static int startup_row;
enum { STARTUP_READY, STARTUP_FAIL, STARTUP_CANCEL, STARTUP_ROWS };
static const char *const STARTUP_ROW_NAMES[STARTUP_ROWS] = {"ready", "fail", "cancel"};
static void startup_worker(struct blorp_worker *worker, void *frame) {
    (void)frame;
    if (startup_row == STARTUP_FAIL) {
        if (blorp_service_worker_claim_error(worker)) atomic_fetch_add(&startup_errors_claimed, 1);
        return;
    }
    if (startup_row == STARTUP_CANCEL) {
        atomic_store(&in_body, 1);
        blorp_task_sleep(blorp_task_current(), SLEEP_NANOSECONDS);
        if (blorp_service_worker_claim_error(worker)) atomic_fetch_add(&startup_errors_claimed, 1);
        return;
    }
    if (worker == &service.workers[1]) {
        if (blorp_service_worker_claim_error(worker)) atomic_fetch_add(&startup_errors_claimed, 1);
        return;
    }
    YIELD_UNTIL(atomic_load(&startup_errors_claimed) == 1);
    blorp_service_worker_ready(worker);
    struct box *request = NULL;
    assert(blorp_service_wait_next(worker, &request, 0) == BLORP_SW_ACTION && request->value == 9);
    answer_box(worker, 90);
    box_release(&request);
    assert(blorp_service_wait_next(worker, &request, 0) == BLORP_SW_ENDED);
}
static void startup_body(struct blorp_service_handle *pool, void *frame) {
    (void)frame;
    atomic_store(&body_ran, 1);
    assert(call_box(pool, 9) == 90);
}
static void startup_cancel_opener(void *argument) {
    (void)argument;
    with_service(&service, 1, startup_body, startup_worker, NULL);
}
static void startup_cancel_canceller(void *argument) {
    struct blorp_scope *const outer = argument;
    YIELD_UNTIL(atomic_load(&in_body));
    blorp_scope_cancel(outer);
}
/* Mid-hold Restart poisons hold_epoch: queued held call gets None, subsequent calls and reentrant hold on the stale
 * handle fail immediately, and stale release does not touch a later holder. */
static void poison_worker(struct blorp_worker *worker, void *frame) {
    (void)frame;
    blorp_service_worker_ready(worker);
    for (;;) {
        struct box *request = NULL;
        const enum blorp_service_wake_kind kind = blorp_service_wait_next(worker, &request, 0);
        if (kind == BLORP_SW_RELEASE) {
            log_received(RELEASE);
            continue;
        }
        if (kind != BLORP_SW_ACTION) break;
        const int64_t value = request->value;
        box_release(&request);
        log_received(value);
        if (value == 1) {
            answer_box(worker, 10);
            YIELD_UNTIL(queued(&worker->held_calls) == 1);
            blorp_service_worker_poison_hold(worker);
        } else answer_box(worker, value * 10);
    }
}
static void hold_epoch_body(struct blorp_service_handle *pool, void *frame) {
    (void)frame;
    YIELD_UNTIL(idle() == 1);
    struct blorp_service_handle stale = {0}, again = {0}, fresh = {0};
    assert(blorp_service_hold(pool, &stale) == BLORP_HOLD_BOUND);
    assert(call_box(&stale, 1) == 10);
    /* Queued while worker is poisoning: drained as UNANSWERED. */
    assert(call_box(&stale, 2) == NOTHING);
    /* Stale handle is now rejected immediately by epoch check. */
    assert(call_box(&stale, 3) == NOTHING);
    assert(blorp_service_hold(&stale, &again) == BLORP_HOLD_NONE);
    /* Re-acquire a fresh hold on the same task/worker: stale handle must still be rejected by hold_epoch, and
     * releasing the stale handle must be a no-op on the fresh hold. */
    assert(blorp_service_hold(pool, &fresh) == BLORP_HOLD_BOUND);
    assert(call_box(&stale, 6) == NOTHING && blorp_service_hold(&stale, &again) == BLORP_HOLD_NONE);
    blorp_service_release(&stale);
    assert(call_box(&fresh, 4) == 40);
    blorp_service_release(&fresh);
    assert(call_box(pool, 5) == 50 && RECEIVED(1, 4, RELEASE, 5));
}
/* Deterministic virtual-clock interval tests via blorp_simulate. */
static const int64_t TEN_SECONDS = INT64_C(10000000000);
static int interval_row;
enum { INTERVAL_SIMULATE, INTERVAL_SUPPRESSED, INTERVAL_ENDED, INTERVAL_ROWS };
static const char *const INTERVAL_ROW_NAMES[INTERVAL_ROWS] = {"simulate", "suppressed_held", "ended_priority"};
static void interval_worker(struct blorp_worker *worker, void *frame) {
    (void)frame;
    blorp_service_worker_ready(worker);
    for (;;) {
        struct box *request = NULL;
        const enum blorp_service_wake_kind kind = blorp_service_wait_next(worker, &request, TEN_SECONDS);
        if (kind == BLORP_SW_INTERVAL) {
            atomic_fetch_add(&interval_count, 1);
            continue;
        }
        if (kind == BLORP_SW_RELEASE) {
            log_received(RELEASE);
            continue;
        }
        if (kind != BLORP_SW_ACTION) break;
        const int64_t value = request->value;
        box_release(&request);
        log_received(value);
        answer_box(worker, value * 10);
    }
    atomic_fetch_add(&after_loop, 1);
}
static void interval_body(struct blorp_service_handle *pool, void *frame) {
    (void)frame;
    YIELD_UNTIL(idle() == 1);
    if (interval_row == INTERVAL_SIMULATE) {
        blorp_task_sleep(blorp_task_current(), INT64_C(35000000000));
        assert(atomic_load(&interval_count) == 3);
        return;
    }
    if (interval_row == INTERVAL_SUPPRESSED) {
        /* Bind hold while worker is parked with timer armed; timer fires during hold and MUST be suppressed. */
        struct blorp_service_handle held = {0};
        assert(blorp_service_hold(pool, &held) == BLORP_HOLD_BOUND);
        blorp_task_sleep(blorp_task_current(), INT64_C(25000000000));
        assert(atomic_load(&interval_count) == 0);
        assert(call_box(&held, 7) == 70);
        blorp_service_release(&held);
        blorp_task_sleep(blorp_task_current(), INT64_C(15000000000));
        assert(atomic_load(&interval_count) == 1 && RECEIVED(7, RELEASE));
        return;
    }
    /* INTERVAL_ENDED: exit right at the tick boundary. */
    blorp_task_sleep(blorp_task_current(), TEN_SECONDS);
}
static void interval_sim_entry(void *argument) {
    (void)argument;
    with_service(&service, 1, interval_body, interval_worker, NULL);
}

/* ---- storms ---------------------------------------------------------------------------------- */

/* CALLERS tasks call STORM_WORKERS workers; in the release storm, each holder's calls and release race the others'. */
enum { CALLERS = 64, STORM_WORKERS = 8, STORM_CALLS = 200, CANCEL_ROUNDS = 100, HOLDERS = 32, HOLDS = 20 };
enum { SPIN_MASK = 0x3FFF };
static const int64_t STORM_INTERVAL_NS = INT64_C(100000);
static atomic_long releases_received, answers_seen, holds_bound;
static int storm_kind;
enum { CALL_STORM, CANCEL_STORM, RELEASE_STORM, INTERVAL_STORM };
static void serve_plain(struct blorp_worker *worker, void *frame) {
    (void)frame;
    blorp_service_worker_ready(worker);
    const int64_t interval_ns = storm_kind == INTERVAL_STORM ? STORM_INTERVAL_NS : 0;
    for (;;) {
        struct box *request = NULL;
        const enum blorp_service_wake_kind kind = blorp_service_wait_next(worker, &request, interval_ns);
        if (kind == BLORP_SW_INTERVAL) {
            atomic_fetch_add(&interval_count, 1);
            continue;
        }
        if (kind == BLORP_SW_RELEASE) {
            atomic_fetch_add(&releases_received, 1);
            continue;
        }
        if (kind != BLORP_SW_ACTION) break;
        answer_box(worker, request->value * 10);
        box_release(&request);
    }
}
static uint64_t spin_seed = UINT64_C(0x9E3779B97F4A7C15);
static void random_spin(uint64_t mask) {
    spin_seed ^= spin_seed << 13;
    spin_seed ^= spin_seed >> 7;
    spin_seed ^= spin_seed << 17;
    for (volatile uint64_t spin = spin_seed & mask; spin > 0; spin--) {}
}
static void calls_until_none(struct helper *helper) {
    for (int64_t index = 0; index < STORM_CALLS; index++) {
        const int64_t value = (helper->value * STORM_CALLS + index) % GATED, answer = call_box(helper->handle, value);
        if (answer == NOTHING) return;
        assert(answer == value * 10);
        atomic_fetch_add(&answers_seen, 1);
    }
}
static void holds_repeatedly(struct helper *helper) {
    for (int hold = 0; hold < HOLDS; hold++) {
        struct blorp_service_handle held = {0};
        const enum blorp_hold_outcome outcome = blorp_service_hold(helper->handle, &held);
        if (outcome != BLORP_HOLD_BOUND) {
            assert(storm_kind == CANCEL_STORM || storm_kind == INTERVAL_STORM);
            return;
        }
        atomic_fetch_add(&holds_bound, 1);
        for (int64_t value = 0; value < 3; value++) {
            const int64_t answer = call_box(&held, value);
            if (answer == NOTHING) {
                assert(storm_kind == CANCEL_STORM || storm_kind == INTERVAL_STORM);
                break;
            }
            assert(answer == value * 10);
        }
        blorp_service_release(&held);
    }
}
static struct helper storm_helpers[CALLERS];
static void cancel_scope(struct helper *helper) {
    random_spin(SPIN_MASK);
    blorp_scope_cancel(helper->task.scope);
}
static void storm_body(struct blorp_service_handle *pool, void *frame) {
    (void)frame;
    const int rounds = (storm_kind == CANCEL_STORM || storm_kind == INTERVAL_STORM) ? CANCEL_ROUNDS : 1;
    for (int round = 0; round < rounds; round++) {
        struct blorp_scope scope;
        blorp_scope_open(&scope);
        for (int index = 0; index < CALLERS; index++) {
            const int hold = (storm_kind == RELEASE_STORM || storm_kind == INTERVAL_STORM) && index < HOLDERS;
            start(&scope, &storm_helpers[index], hold ? holds_repeatedly : calls_until_none, pool, index);
        }
        struct helper canceller;
        if (storm_kind == CANCEL_STORM || storm_kind == INTERVAL_STORM) start(&scope, &canceller, cancel_scope, pool, 0);
        blorp_scope_wait(&scope);
    }
}

/* ---- the cases ------------------------------------------------------------------------------- */

static int run(int64_t workers, void (*body)(struct blorp_service_handle *pool, void *frame),
               void (*work)(struct blorp_worker *worker, void *frame)) {
    with_service(&service, workers, body, work, NULL);
    return blorp_memory_finish(0);
}
static int index_of(const char *name, const char *const names[], int count) {
    for (int index = 0; index < count; index++)
        if (strcmp(name, names[index]) == 0) return index;
    return -1;
}
static int run_case(const char *mode, const char *variant) {
    if (strcmp(mode, "calls") == 0) return run(1, calls_body, serve);
    if (strcmp(mode, "answer_once") == 0) return run(1, answer_once_body, answer_twice);
    if (strcmp(mode, "unanswered") == 0) return run(1, unanswered_body, receive_twice);
    if (strcmp(mode, "two_sections") == 0 && variant != NULL) {
        stall_action = strcmp(variant, "call") == 0 ? STALL_UNTIL_QUEUED : STALL_UNTIL_ENDED;
        return run(1, two_sections_body, receive_stalled);
    }
    if (strcmp(mode, "holds") == 0) return run(1, holds_body, serve);
    if (strcmp(mode, "release_first") == 0) return run(1, release_first_body, serve);
    if (strcmp(mode, "hold_queued") == 0) return run(1, hold_queued_body, serve);
    if (strcmp(mode, "d4") == 0) return run(1, d4_body, serve);
    if (strcmp(mode, "acts_for") == 0 && variant != NULL) {
        acts_for_services = atoi(variant);
        return run(1, acts_for_body, serve);
    }
    if (strcmp(mode, "foreign_receive") == 0 && variant != NULL) {
        foreign_cancelled = strcmp(variant, "cancel") == 0;
        return run(1, foreign_body, open_receiver);
    }
    if (strcmp(mode, "cancel") == 0 && variant != NULL &&
        (cancel_row = index_of(variant, CANCEL_ROW_NAMES, CANCEL_ROWS)) >= 0) {
        stall_action = STALL_CANCEL;
        static void (*const workers[CANCEL_ROWS])(struct blorp_worker *, void *) = {
            [BETWEEN_RECEIVE] = receive_cancelled, [ANSWERED_CALL] = answer_then_cancel, [BUSY_WORKER] = serve_sleeping};
        return run(1, cancel_body, workers[cancel_row] != NULL ? workers[cancel_row] : serve);
    }
    if (strcmp(mode, "finish") == 0 && variant != NULL &&
        (finish_row = index_of(variant, FINISH_ROW_NAMES, FINISH_ROWS)) >= 0) {
        static void (*const workers[FINISH_ROWS])(struct blorp_worker *, void *) = {
            return_with_call, return_with_held_call, return_after_answer, serve};
        const int status = run(finish_row == FINISH_LAST || finish_row == FINISH_END ? 2 : 1, finish_body,
                               workers[finish_row]);
        assert(finish_row != FINISH_END || atomic_load(&after_loop) == 2);
        return status;
    }
    if (strcmp(mode, "clamp_workers") == 0) {
        with_service(&service, 0, clamp_workers_body, serve, NULL);
        return run(-3, clamp_workers_body, serve);
    }
    if (strcmp(mode, "startup") == 0 && variant != NULL &&
        (startup_row = index_of(variant, STARTUP_ROW_NAMES, STARTUP_ROWS)) >= 0) {
        if (startup_row == STARTUP_CANCEL) {
            struct blorp_scope outer;
            struct blorp_task opener_task, canceller_task;
            blorp_scope_open(&outer);
            blorp_scope_start(&outer, &opener_task, startup_cancel_opener, NULL);
            blorp_scope_start(&outer, &canceller_task, startup_cancel_canceller, &outer);
            blorp_scope_wait(&outer);
            assert(!atomic_load(&body_ran) && !blorp_service_started(&service) &&
                   atomic_load(&startup_errors_claimed) == 1);
            return blorp_memory_finish(0);
        }
        const int status = run(2, startup_body, startup_worker);
        if (startup_row == STARTUP_READY)
            assert(atomic_load(&body_ran) && blorp_service_started(&service));
        else
            assert(!atomic_load(&body_ran) && !blorp_service_started(&service) &&
                   atomic_load(&startup_errors_claimed) == 1);
        return status;
    }
    if (strcmp(mode, "hold_epoch") == 0) return run(1, hold_epoch_body, poison_worker);
    if (strcmp(mode, "interval") == 0 && variant != NULL &&
        (interval_row = index_of(variant, INTERVAL_ROW_NAMES, INTERVAL_ROWS)) >= 0) {
        blorp_simulate(42 + interval_row, interval_sim_entry, NULL);
        assert(atomic_load(&after_loop) == 1);
        return blorp_memory_finish(0);
    }
    return -1;
}
static int run_storm(const char *mode) {
    if (strcmp(mode, "storm") == 0) storm_kind = CALL_STORM;
    else if (strcmp(mode, "cancel_storm") == 0) storm_kind = CANCEL_STORM;
    else if (strcmp(mode, "release_storm") == 0) storm_kind = RELEASE_STORM;
    else if (strcmp(mode, "interval_storm") == 0) storm_kind = INTERVAL_STORM;
    else return -1;
    const int status = run(STORM_WORKERS, storm_body, serve_plain);
    if (storm_kind == CALL_STORM) assert(atomic_load(&answers_seen) == (long)CALLERS * STORM_CALLS);
    if (storm_kind == RELEASE_STORM || storm_kind == INTERVAL_STORM)
        assert(atomic_load(&releases_received) == atomic_load(&holds_bound));
    return status;
}

int main(int argc, char **argv) {
    blorp_memory_start();
    if (argc < 3 || argc > 4) return 2;
    setenv("BLORP_THREADS", argv[2], 1);
    int status = run_storm(argv[1]);
    if (status >= 0) return status;
    alarm(ALARM_SECONDS);
    status = run_case(argv[1], argc == 4 ? argv[3] : NULL);
    return status >= 0 ? status : 2;
}
