/* Native probe of FIBER_RUNTIME, built with the unmodified production fragments: the switch, fiber stacks and their
 * cache, the kernel lock, parking, waits and the idle wait. The suite writes memory_runtime.c, release_runtime.c,
 * thread_runtime.c and fiber_runtime.c. Each case is the first argument, and the lock's thread count or the race's
 * carrier count the second; a case that passes returns 0 and prints nothing. */
#define _POSIX_C_SOURCE 200809L
#define _XOPEN_SOURCE 700
#define _DEFAULT_SOURCE
#if defined(__APPLE__)
#define _DARWIN_C_SOURCE
#endif
/* Before the renaming macros below, so that they rewrite the runtime's calls and not these headers' declarations. */
#include <assert.h>
#include <errno.h>
#include <execinfo.h>
#include <pthread.h>
#include <signal.h>
#include <stdatomic.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <sys/resource.h>
#include <time.h>
#include <unistd.h>

/* Every mapping call the runtime makes goes through these, which count them, keep the latest mapping, and fail on
 * request: mprotect with EACCES, since its ENOMEM is the scheduler suite's map_limit_message. */
static atomic_int maps, unmaps;
static char *latest_mapping;
static int fail_map, fail_protect;
static void *probe_mmap(void *address, size_t length, int protection, int flags, int descriptor, off_t offset) {
    if (fail_map) {
        errno = ENOMEM;
        return MAP_FAILED;
    }
    void *const mapping = mmap(address, length, protection, flags, descriptor, offset);
    if (mapping != MAP_FAILED) {
        atomic_fetch_add(&maps, 1);
        latest_mapping = mapping;
    }
    return mapping;
}
static int probe_munmap(void *address, size_t length) {
    atomic_fetch_add(&unmaps, 1);
    return munmap(address, length);
}
static int probe_mprotect(void *address, size_t length, int protection) {
    if (fail_protect) {
        errno = EACCES;
        return -1;
    }
    return mprotect(address, length, protection);
}
#define mmap probe_mmap
#define munmap probe_munmap
#define mprotect probe_mprotect

/* Deterministic idle deadlines and stack limits: other cases pass through to the operating system unchanged. */
enum { IDLE_REAL, IDLE_SPURIOUS, IDLE_WAIT_ERROR, IDLE_CLOCK_ERROR, IDLE_LARGE, IDLE_NOTIFY, IDLE_SPIN, IDLE_FRACTION, IDLE_OVERFLOW };
static int idle_probe, idle_waits, idle_clock_reads, idle_spin_elapsed, stack_probe;
static void probe_pause(void);
static struct timespec idle_now;
static rlim_t stack_limit;
static long stack_page;
static int probe_clock_gettime(clockid_t clock, struct timespec *value);
static int probe_cond_init(pthread_cond_t *condition, const pthread_condattr_t *attributes);
int probe_cond_timedwait(pthread_cond_t *condition, pthread_mutex_t *mutex, const struct timespec *deadline);
#if defined(__APPLE__)
int probe_cond_relative(pthread_cond_t *condition, pthread_mutex_t *mutex, const struct timespec *remaining);
#endif
static int probe_getrlimit(int resource, struct rlimit *limit);
static long probe_sysconf(int name);
#define clock_gettime probe_clock_gettime
#define pthread_cond_init probe_cond_init
#define pthread_cond_timedwait probe_cond_timedwait
#if defined(__APPLE__)
#define pthread_cond_timedwait_relative_np probe_cond_relative
#endif
#define getrlimit probe_getrlimit
#define sysconf probe_sysconf

#include "memory_runtime.c"
/* The deep drop's one counted layout, declared before the release runtime as emission declares its kinds. */
enum blorp_release_kind { node_kind, blorp_release_kinds };
#include "release_runtime.c"
#include "thread_runtime.c"
#define blorp_thread_pause probe_pause
#include "fiber_runtime.c"
#undef blorp_thread_pause
#undef clock_gettime
#undef pthread_cond_init
#undef pthread_cond_timedwait
#if defined(__APPLE__)
#undef pthread_cond_timedwait_relative_np
#endif
#undef getrlimit
#undef sysconf

static struct blorp_idle *idle_under_test;
static void probe_pause(void) {
    if (idle_probe == IDLE_SPIN && !idle_spin_elapsed) {
        assert(idle_clock_reads == 1); /* The budget must already have started before spinning. */
        idle_now.tv_sec++;
        idle_spin_elapsed = 1;
    }
    blorp_thread_pause();
}
static int probe_clock_gettime(clockid_t clock, struct timespec *value) {
    if (!idle_probe) return clock_gettime(clock, value);
#if defined(__APPLE__)
    assert(clock == CLOCK_UPTIME_RAW); /* Match the scheduler's clock, which excludes suspend. */
#else
    assert(clock == CLOCK_MONOTONIC);
#endif
    idle_clock_reads++;
    if (idle_probe == IDLE_CLOCK_ERROR) { errno = EIO; return -1; }
    *value = idle_now;
    return 0;
}
static int probe_cond_init(pthread_cond_t *condition, const pthread_condattr_t *attributes) {
#if !defined(__APPLE__)
    if (idle_probe) {
        clockid_t clock;
        assert(attributes != NULL && pthread_condattr_getclock(attributes, &clock) == 0);
        assert(clock == CLOCK_MONOTONIC);
    }
#endif
    return pthread_cond_init(condition, attributes);
}
static int waited(void) {
    idle_waits++;
    if (idle_probe == IDLE_WAIT_ERROR && idle_waits == 1) return EINVAL;
    if (idle_probe == IDLE_SPURIOUS && idle_waits == 1) { idle_now.tv_sec++; return 0; }
    if (idle_probe == IDLE_NOTIFY) atomic_fetch_add(&idle_under_test->epoch, 1);
    return ETIMEDOUT;
}
int probe_cond_timedwait(pthread_cond_t *condition, pthread_mutex_t *mutex, const struct timespec *deadline) {
    if (!idle_probe) return pthread_cond_timedwait(condition, mutex, deadline);
    (void)condition; (void)mutex;
#if defined(__APPLE__)
    (void)deadline;
    assert(!"macOS idle deadlines must use the relative wait");
#else
    const int64_t seconds = idle_probe == IDLE_LARGE ? INT64_MAX / 1000000000 : idle_probe == IDLE_FRACTION ? 3 : 2;
    const long fraction = idle_probe == IDLE_LARGE ? (long)(INT64_MAX % 1000000000) : idle_probe == IDLE_FRACTION ? 100000000 : 0;
    assert(deadline->tv_sec == 100 + seconds && deadline->tv_nsec == fraction);
#endif
    return waited();
}
#if defined(__APPLE__)
int probe_cond_relative(pthread_cond_t *condition, pthread_mutex_t *mutex, const struct timespec *remaining) {
    if (!idle_probe) return pthread_cond_timedwait_relative_np(condition, mutex, remaining);
    (void)condition; (void)mutex;
    const int64_t seconds = idle_probe == IDLE_LARGE ? INT64_MAX / 1000000000 : 2 - idle_waits - idle_spin_elapsed;
    const long fraction = idle_probe == IDLE_LARGE ? (long)(INT64_MAX % 1000000000) : idle_probe == IDLE_FRACTION ? 200000000 : 0;
    assert(remaining->tv_sec == seconds && remaining->tv_nsec == fraction);
    return waited();
}
#endif
static int probe_getrlimit(int resource, struct rlimit *limit) {
    if (!stack_probe || resource != RLIMIT_STACK) return getrlimit(resource, limit);
    *limit = (struct rlimit){stack_limit, RLIM_INFINITY};
    return 0;
}
static long probe_sysconf(int name) {
    return stack_probe && name == _SC_PAGESIZE ? stack_page : sysconf(name);
}

#include "carrier_harness.h"

/* The main thread's own context. */
static struct blorp_fiber_context *thread;

static void nothing(void *argument) { (void)argument; }

/* Switches back to the main thread once, then returns. `argument` is where its fiber is kept. */
static void park_once(void *argument) {
    struct blorp_fiber *const *self = argument;
    blorp_fiber_switch(&(*self)->context, thread);
}

/* ---- registers ------------------------------------------------------------ */

/* probe_keeps(from, to, seed) sets every callee-saved register to seed plus a number of its own, and the rounding mode
 * to seed & 3, switches from `from` to `to`, and when something switches back returns a bit for each register that
 * changed, the rounding mode included. Each context runs it with its own seed, so a register the switch fails to keep
 * holds another context's value. x30 (arm64) is the return address, which a call does not keep. */
uint64_t probe_keeps(struct blorp_fiber_context *from, struct blorp_fiber_context *to, uint64_t seed);
#if defined(__APPLE__)
#define PROBE_SYMBOL(name) "_" #name
#define PROBE_SECTION ".pushsection __TEXT,__text,regular,pure_instructions\n"
#else
#define PROBE_SYMBOL(name) #name
#define PROBE_SECTION ".pushsection .text\n"
#endif
#if defined(__aarch64__)
/* A bit per register: x19-x29 are bits 0-10, d8-d15 bits 11-18 and FPCR's rounding mode bit 19. xn holds seed + n,
 * and dn seed + 30n written as digits (308 for d8, 3015 for d15), so no two registers hold one value. */
#define SET_D(n) "add x9,x2,#30" #n "\nfmov d" #n ",x9\n"
#define CHECK_X(n, bit) "add x9,x2,#" #n "\ncmp x" #n ",x9\ncset x10,ne\norr x0,x0,x10,lsl #" #bit "\n"
#define CHECK_D(n, bit) "fmov x11,d" #n "\nadd x9,x2,#30" #n "\ncmp x11,x9\ncset x10,ne\norr x0,x0,x10,lsl #" #bit "\n"
__asm__(PROBE_SECTION ".globl " PROBE_SYMBOL(probe_keeps) "\n.p2align 2\n" PROBE_SYMBOL(probe_keeps) ":\n"
        "sub sp,sp,#192\nstp x29,x30,[sp,#0]\nstp x19,x20,[sp,#16]\nstp x21,x22,[sp,#32]\nstp x23,x24,[sp,#48]\n"
        "stp x25,x26,[sp,#64]\nstp x27,x28,[sp,#80]\nstp d8,d9,[sp,#96]\nstp d10,d11,[sp,#112]\nstp d12,d13,[sp,#128]\n"
        "stp d14,d15,[sp,#144]\nmrs x9,fpcr\nstp x9,x2,[sp,#160]\n"
        "add x19,x2,#19\nadd x20,x2,#20\nadd x21,x2,#21\nadd x22,x2,#22\nadd x23,x2,#23\nadd x24,x2,#24\n"
        "add x25,x2,#25\nadd x26,x2,#26\nadd x27,x2,#27\nadd x28,x2,#28\nadd x29,x2,#29\n"
        SET_D(8) SET_D(9) SET_D(10) SET_D(11) SET_D(12) SET_D(13) SET_D(14) SET_D(15)
        "and x9,x2,#3\nlsl x9,x9,#22\nmsr fpcr,x9\n"
        "bl " PROBE_SYMBOL(blorp_fiber_switch) "\n"
        "ldr x2,[sp,#168]\nmov x0,#0\n"
        CHECK_X(19, 0) CHECK_X(20, 1) CHECK_X(21, 2) CHECK_X(22, 3) CHECK_X(23, 4) CHECK_X(24, 5) CHECK_X(25, 6)
        CHECK_X(26, 7) CHECK_X(27, 8) CHECK_X(28, 9) CHECK_X(29, 10)
        CHECK_D(8, 11) CHECK_D(9, 12) CHECK_D(10, 13) CHECK_D(11, 14) CHECK_D(12, 15) CHECK_D(13, 16) CHECK_D(14, 17) CHECK_D(15, 18)
        "mrs x11,fpcr\nubfx x11,x11,#22,#2\nand x9,x2,#3\ncmp x11,x9\ncset x10,ne\norr x0,x0,x10,lsl #19\n"
        "ldr x9,[sp,#160]\nmsr fpcr,x9\n"
        "ldp x19,x20,[sp,#16]\nldp x21,x22,[sp,#32]\nldp x23,x24,[sp,#48]\nldp x25,x26,[sp,#64]\nldp x27,x28,[sp,#80]\n"
        "ldp d8,d9,[sp,#96]\nldp d10,d11,[sp,#112]\nldp d12,d13,[sp,#128]\nldp d14,d15,[sp,#144]\n"
        "ldp x29,x30,[sp,#0]\nadd sp,sp,#192\nret\n.popsection\n");
#elif defined(__x86_64__)
/* rbx, rbp and r12-r15 are bits 0-5; MXCSR's control bits are bit 6 and the x87 control word bit 7. Locals: the seed,
 * the caller's MXCSR and control word, and scratch for both. */
#define CHECK_R(reg, offset, bit) \
    "lea " #offset "(%rdx),%rcx\ncmp %rcx,%" #reg "\nsetne %cl\nmovzbl %cl,%ecx\nshl $" #bit ",%ecx\nor %ecx,%eax\n"
__asm__(PROBE_SECTION ".globl " PROBE_SYMBOL(probe_keeps) "\n.p2align 4\n" PROBE_SYMBOL(probe_keeps) ":\n"
        "push %rbp\npush %rbx\npush %r12\npush %r13\npush %r14\npush %r15\nsub $40,%rsp\n"
        "mov %rdx,(%rsp)\nstmxcsr 8(%rsp)\nfnstcw 16(%rsp)\n"
        "lea 3(%rdx),%rbx\nlea 5(%rdx),%rbp\nlea 12(%rdx),%r12\nlea 13(%rdx),%r13\nlea 14(%rdx),%r14\nlea 15(%rdx),%r15\n"
        "mov %edx,%eax\nand $3,%eax\nshl $13,%eax\nor $0x1F80,%eax\nmov %eax,24(%rsp)\nldmxcsr 24(%rsp)\n"
        "mov %edx,%eax\nand $3,%eax\nshl $10,%eax\nor $0x037F,%eax\nmov %ax,32(%rsp)\nfldcw 32(%rsp)\n"
        "call " PROBE_SYMBOL(blorp_fiber_switch) "\n"
        "mov (%rsp),%rdx\nxor %eax,%eax\n"
        CHECK_R(rbx, 3, 0) CHECK_R(rbp, 5, 1) CHECK_R(r12, 12, 2) CHECK_R(r13, 13, 3) CHECK_R(r14, 14, 4) CHECK_R(r15, 15, 5)
        "stmxcsr 24(%rsp)\nmov 24(%rsp),%ecx\nand $0xFFC0,%ecx\nmov %edx,%esi\nand $3,%esi\nshl $13,%esi\nor $0x1F80,%esi\n"
        "cmp %esi,%ecx\nsetne %cl\nmovzbl %cl,%ecx\nshl $6,%ecx\nor %ecx,%eax\n"
        "fnstcw 32(%rsp)\nmovzwl 32(%rsp),%ecx\nmov %edx,%esi\nand $3,%esi\nshl $10,%esi\nor $0x037F,%esi\n"
        "cmp %esi,%ecx\nsetne %cl\nmovzbl %cl,%ecx\nshl $7,%ecx\nor %ecx,%eax\n"
        "ldmxcsr 8(%rsp)\nfldcw 16(%rsp)\nadd $40,%rsp\npop %r15\npop %r14\npop %r13\npop %r12\npop %rbx\npop %rbp\nret\n.popsection\n");
#endif

/* The main thread runs probe_keeps into fiber a, a into b, and b back to the main thread; then b and a resume in turn
 * and finish. Each of the three keeps its registers and its own rounding mode, 0, 1 and 2, while the others run. */
enum { THREAD_SEED = 0x1000, A_SEED = 0x2001, B_SEED = 0x3002 };
static struct blorp_fiber *a, *b;
static uint64_t a_changed, b_changed;
static void keeps_a(void *argument) { (void)argument; a_changed = probe_keeps(&a->context, &b->context, A_SEED); }
static void keeps_b(void *argument) { (void)argument; b_changed = probe_keeps(&b->context, thread, B_SEED); }
static int registers(void) {
    a = blorp_fiber_create(keeps_a, NULL);
    b = blorp_fiber_create(keeps_b, NULL);
    const uint64_t thread_changed = probe_keeps(thread, &a->context, THREAD_SEED);
    blorp_fiber_switch(thread, &b->context);
    blorp_fiber_switch(thread, &a->context);
    if (thread_changed != 0 || a_changed != 0 || b_changed != 0) {
        fprintf(stderr, "registers changed by a switch: main %#llx, a %#llx, b %#llx\n", (unsigned long long)thread_changed,
                (unsigned long long)a_changed, (unsigned long long)b_changed);
        return 1;
    }
    blorp_fiber_destroy(a);
    blorp_fiber_destroy(b);
    return 0;
}

/* ---- depth ------------------------------------------------------------------ */

/* An optimizer keeps all of a frame whose address escapes; it splits an array it can see whole, volatile or not. */
#define KEEP_FRAME(frame) __asm__ __volatile__("" : : "r"(frame) : "memory")

/* 1,000 frames of 4 KiB: about 4 MiB, half the main thread's usual 8 MiB, which Spike K's 256 KiB stacks or a thread's
 * default 512 KiB on macOS would overflow. */
enum { FRAME_BYTES = 4096, DEEP_FRAMES = 1000 };
static uint64_t deep(uint64_t frames) {
    unsigned char frame[FRAME_BYTES];
    frame[0] = (unsigned char)frames;
    frame[FRAME_BYTES - 1] = (unsigned char)frames;
    KEEP_FRAME(frame);
    if (frames == 0) return 0;
    return 1 + deep(frames - 1) + (uint64_t)(frame[0] - (unsigned char)frames) +
           (uint64_t)(frame[FRAME_BYTES - 1] - (unsigned char)frames);
}
static void deep_entry(void *argument) { *(uint64_t *)argument = deep(DEEP_FRAMES); }
static int depth(void) {
    uint64_t result = 0;
    struct blorp_fiber *const fiber = blorp_fiber_create(deep_entry, &result);
    blorp_fiber_switch(thread, &fiber->context);
    assert(result == DEEP_FRAMES);
    blorp_fiber_destroy(fiber);
    return 0;
}

/* A chain of a million counted nodes, built and released on a fiber through the release runtime's bounded scheduler,
 * as an emitted drop helper releases a deep value. */
enum { DROP_NODES = 1000000 };
struct node {
    _Atomic uint64_t references;
    struct node *child;
};
static void node_release(struct node *value, unsigned depth);
static void node_drop_at(struct node *value, unsigned depth) {
    if (value == NULL) return;
    if (atomic_fetch_sub_explicit(&value->references, UINT64_C(1), memory_order_acq_rel) != UINT64_C(1)) return;
    if (depth < BLORP_RELEASE_DEPTH_LIMIT) {
        node_release(value, depth + 1);
        return;
    }
    blorp_release_deep(node_kind, value);
}
static void node_release(struct node *value, unsigned depth) {
    node_drop_at(value->child, depth);
    blorp_memory_release(value);
}
static void blorp_release_dispatch(enum blorp_release_kind kind, void *dead) {
    assert(kind == node_kind);
    node_release(dead, 1);
}
static void drop_entry(void *argument) {
    (void)argument;
    struct node *head = NULL;
    for (int index = 0; index < DROP_NODES; index++) {
        struct node *const value = blorp_memory_allocate(sizeof *value);
        if (value == NULL) abort();
        atomic_init(&value->references, UINT64_C(1));
        value->child = head;
        head = value;
    }
    node_drop_at(head, 0);
}
static int deep_drop(void) {
    struct blorp_fiber *const fiber = blorp_fiber_create(drop_entry, NULL);
    blorp_fiber_switch(thread, &fiber->context);
    blorp_fiber_destroy(fiber);
    return blorp_memory_finish(0);
}

/* ---- the guard -------------------------------------------------------------- */

/* A fiber runs past the end of its stack. Its first touch past the stack must fault in the guard, so that nothing
 * beyond the guard is written: the handler, on an alternate stack, checks where the fault was and ends the process, 0
 * when it was in the guard and the canary below the guard, where there is one, is intact. The runtime prints nothing
 * when a stack runs out, so the signal is what these cases observe. */
enum { GUARD_FAULT_OUTSIDE = 3, GUARD_NO_FAULT = 4, CANARY_OVERWRITTEN = 5, NOT_ADJACENT = 6, FAULT_TOO_EARLY = 7 };
enum { ALTERNATE_STACK_BYTES = 64 * 1024, CANARY = 0xA5 };
/* Four times the guard, so a frame's lowest byte is far past it. */
#define LARGE_FRAME_BYTES (4 * BLORP_THREAD_GUARD_BYTES)
static char *guard_low;
static unsigned char *canary_low; /* LARGE_FRAME_BYTES that must keep CANARY, or NULL */
/* Set just before the large frame's call, so a fault in the guard proves its frame, not the recursion before it. */
static volatile sig_atomic_t large_frame_called;
static int canary_intact(void) {
    if (canary_low == NULL) return 1;
    for (size_t index = 0; index < LARGE_FRAME_BYTES; index++)
        if (canary_low[index] != CANARY) return 0;
    return 1;
}
static void fail_fault(const char *message, size_t length, int status) {
    if (write(STDERR_FILENO, message, length) < 0) _exit(status);
    _exit(status);
}
static void on_fault(int number, siginfo_t *info, void *context) {
    (void)number;
    (void)context;
    const char *const address = info->si_addr;
    static const char outside[] = "a fault outside the guard\n";
    static const char overwritten[] = "a frame wrote past the guard into the next fiber's stack\n";
    static const char too_early[] = "a fault in the guard before the large frame was called\n";
    if (address < guard_low || address >= guard_low + BLORP_THREAD_GUARD_BYTES)
        fail_fault(outside, sizeof outside - 1, GUARD_FAULT_OUTSIDE);
    if (canary_low != NULL && !large_frame_called) fail_fault(too_early, sizeof too_early - 1, FAULT_TOO_EARLY);
    if (!canary_intact()) fail_fault(overwritten, sizeof overwritten - 1, CANARY_OVERWRITTEN);
    _exit(0);
}
static int catch_faults(void) {
    static unsigned char alternate[ALTERNATE_STACK_BYTES];
    stack_t stack;
    memset(&stack, 0, sizeof stack);
    stack.ss_sp = alternate;
    stack.ss_size = sizeof alternate;
    struct sigaction action;
    memset(&action, 0, sizeof action);
    action.sa_sigaction = on_fault;
    action.sa_flags = SA_SIGINFO | SA_ONSTACK;
    sigemptyset(&action.sa_mask);
    return sigaltstack(&stack, NULL) != 0 || sigaction(SIGSEGV, &action, NULL) != 0 || sigaction(SIGBUS, &action, NULL) != 0;
}

/* A fiber recurses without end in frames of 1 KiB, well inside the guard's 64 KiB. */
static volatile int keep_recursing = 1;
static void recurse(unsigned char *caller) {
    unsigned char frame[1024];
    frame[0] = caller[0];
    KEEP_FRAME(frame);
    if (keep_recursing) recurse(frame);
    frame[1] = frame[0];
    KEEP_FRAME(frame);
}
static void overflow_entry(void *argument) {
    (void)argument;
    unsigned char start = 0;
    recurse(&start);
}
static int overflow(void) {
    if (catch_faults()) return 1;
    struct blorp_fiber *const fiber = blorp_fiber_create(overflow_entry, NULL);
    guard_low = latest_mapping;
    blorp_fiber_switch(thread, &fiber->context);
    return GUARD_NO_FAULT;
}

/* A fiber recurses in 1 KiB frames to within NEAR_BOTTOM_BYTES of its stack's end, then calls a function whose frame is
 * four times the guard and which writes its lowest byte first. Without stack probing, that write lands below the guard,
 * in whatever is mapped there; only probing, which touches each page as the frame grows, stops it in the guard. The
 * mappings of two fibers created one after the other are adjacent, so the one below is the neighbour, and the base of
 * its stack, below its first frame, holds a canary that must survive. */
enum { NEAR_BOTTOM_BYTES = 8 * 1024 };
static uintptr_t stack_bottom;
static BLORP_NOINLINE void large_frame(void) {
    unsigned char frame[LARGE_FRAME_BYTES];
    frame[0] = 1;
    KEEP_FRAME(frame);
}
static void approach_bottom(unsigned char *caller) {
    unsigned char frame[1024];
    frame[0] = caller[0];
    KEEP_FRAME(frame);
    if ((uintptr_t)frame - stack_bottom > NEAR_BOTTOM_BYTES) {
        approach_bottom(frame);
    } else {
        large_frame_called = 1;
        large_frame();
    }
    frame[1] = frame[0];
    KEEP_FRAME(frame);
}
static void large_frame_entry(void *argument) {
    (void)argument;
    unsigned char start = 0;
    approach_bottom(&start);
}
static int large_frame_stops(void) {
    if (catch_faults()) return 1;
    struct blorp_fiber *const first = blorp_fiber_create(large_frame_entry, NULL);
    struct blorp_fiber *const second = blorp_fiber_create(large_frame_entry, NULL);
    const int first_above = (uintptr_t)first > (uintptr_t)second;
    struct blorp_fiber *const runner = first_above ? first : second;
    struct blorp_fiber *const neighbour = first_above ? second : first;
    guard_low = blorp_fiber_mapping(runner);
    if ((uintptr_t)blorp_fiber_mapping(neighbour) + blorp_fiber_mapping_bytes != (uintptr_t)guard_low) {
        fprintf(stderr, "the two fibers' stacks are not adjacent\n");
        return NOT_ADJACENT;
    }
    canary_low = (unsigned char *)neighbour - BLORP_FIBER_FRAME_WORDS * sizeof(uintptr_t) - LARGE_FRAME_BYTES;
    memset(canary_low, CANARY, LARGE_FRAME_BYTES);
    stack_bottom = (uintptr_t)guard_low + BLORP_THREAD_GUARD_BYTES;
    blorp_fiber_switch(thread, &runner->context);
    fprintf(stderr, canary_intact() ? "a frame larger than the guard ran without a fault\n"
                                    : "a frame larger than the guard wrote into the next fiber's stack\n");
    return GUARD_NO_FAULT;
}

/* ---- scale and the cache ----------------------------------------------------- */

/* Each fiber is switched to and parks, then all are resumed in turn, finish and are destroyed. */
enum { SCALE_FIBERS = 10000 };
static int scale(void) {
    struct blorp_fiber **const fibers = calloc(SCALE_FIBERS, sizeof *fibers);
    if (fibers == NULL) return 1;
    for (int index = 0; index < SCALE_FIBERS; index++) {
        fibers[index] = blorp_fiber_create(park_once, &fibers[index]);
        blorp_fiber_switch(thread, &fibers[index]->context);
    }
    for (int index = 0; index < SCALE_FIBERS; index++) {
        blorp_fiber_switch(thread, &fibers[index]->context);
        blorp_fiber_destroy(fibers[index]);
    }
    free(fibers);
    return blorp_memory_finish(0);
}

/* A destroyed fiber's stack, record and all, comes back for the next fiber without a mapping. Past the bound, a
 * destroyed fiber's stack is unmapped, and the cache gives back exactly its bound. */
enum { BEYOND_BOUND = 3, CACHE_FIBERS = BLORP_FIBER_CACHED_STACKS + BEYOND_BOUND };
static int cache(void) {
    struct blorp_fiber *const first = blorp_fiber_create(nothing, NULL);
    blorp_fiber_switch(thread, &first->context);
    blorp_fiber_destroy(first);
    const int mapped = atomic_load(&maps);
    struct blorp_fiber *const second = blorp_fiber_create(nothing, NULL);
    assert(second == first && atomic_load(&maps) == mapped && atomic_load(&unmaps) == 0);
    blorp_fiber_destroy(second);
    static struct blorp_fiber *fibers[CACHE_FIBERS];
    for (int index = 0; index < CACHE_FIBERS; index++) fibers[index] = blorp_fiber_create(nothing, NULL);
    assert(atomic_load(&maps) == mapped + CACHE_FIBERS - 1);
    for (int index = 0; index < CACHE_FIBERS; index++) blorp_fiber_destroy(fibers[index]);
    assert(atomic_load(&unmaps) == BEYOND_BOUND);
    for (int index = 0; index < BLORP_FIBER_CACHED_STACKS; index++) fibers[index] = blorp_fiber_create(nothing, NULL);
    assert(atomic_load(&maps) == mapped + CACHE_FIBERS - 1);
    fibers[BLORP_FIBER_CACHED_STACKS] = blorp_fiber_create(nothing, NULL);
    assert(atomic_load(&maps) == mapped + CACHE_FIBERS);
    return 0;
}

/* ---- backtraces ------------------------------------------------------------------ */

/* From a fiber, backtrace() sees trace_inner, trace_middle, trace_entry and blorp_fiber_start, and stops there at the
 * null frame pointer and return address: two frames after trace_middle's, which is trace_inner's return address. An
 * interceptor's frame may come first, as ASan's does on Linux. Each call is followed by a volatile write, so none is a
 * tail call. */
enum { FRAMES_AFTER_MIDDLE = 2, MAX_FRAMES = 64 };
static int frames_seen, middle_frame = -1;
static volatile int after_call;
static BLORP_NOINLINE void trace_inner(void) {
    void *addresses[MAX_FRAMES];
    frames_seen = backtrace(addresses, MAX_FRAMES);
    for (int index = 0; index < frames_seen; index++)
        if (addresses[index] == __builtin_return_address(0)) middle_frame = index;
}
static BLORP_NOINLINE void trace_middle(void) {
    trace_inner();
    after_call = 1;
}
static void trace_entry(void *argument) {
    (void)argument;
    trace_middle();
    after_call = 2;
}
static int backtraces(void) {
    struct blorp_fiber *const fiber = blorp_fiber_create(trace_entry, NULL);
    blorp_fiber_switch(thread, &fiber->context);
    blorp_fiber_destroy(fiber);
    if (middle_frame >= 0 && frames_seen == middle_frame + 1 + FRAMES_AFTER_MIDDLE) return 0;
    fprintf(stderr, "backtrace() on a fiber saw %d frames, trace_middle's at %d\n", frames_seen, middle_frame);
    return 1;
}

/* ---- the kernel lock ------------------------------------------------------------- */

enum { LOCK_INCREMENTS = 50000, MAX_LOCK_THREADS = 8 };
static struct blorp_kernel_lock counter_lock = BLORP_KERNEL_LOCK_INITIALIZER;
static uint64_t counter; /* guarded by counter_lock */
static void *increment(void *argument) {
    (void)argument;
    for (int round = 0; round < LOCK_INCREMENTS; round++) {
        blorp_kernel_lock(&counter_lock);
        counter++;
        blorp_kernel_unlock(&counter_lock);
    }
    return NULL;
}
static int lock_totals(int threads) {
    pthread_t ids[MAX_LOCK_THREADS];
    if (threads < 1 || threads > MAX_LOCK_THREADS) return 2;
    for (int index = 0; index < threads; index++) pthread_create(&ids[index], NULL, increment, NULL);
    for (int index = 0; index < threads; index++) pthread_join(ids[index], NULL);
    assert(counter == (uint64_t)threads * LOCK_INCREMENTS);
    return 0;
}

/* The main thread holds the lock, asleep, for HOLD_MS; the thread waiting for it must sleep too, using less processor
 * time than a quarter of that. */
enum { HOLD_MS = 300, MILLISECONDS_PER_SECOND = 1000, NANOSECONDS_PER_MILLISECOND = 1000000 };
static atomic_int lock_held;
static int64_t waiter_cpu_ms;
static int64_t thread_cpu_ms(void) {
    struct timespec now;
    clock_gettime(CLOCK_THREAD_CPUTIME_ID, &now);
    return (int64_t)now.tv_sec * MILLISECONDS_PER_SECOND + now.tv_nsec / NANOSECONDS_PER_MILLISECOND;
}
static void *wait_for_lock(void *argument) {
    (void)argument;
    while (!atomic_load(&lock_held)) {}
    const int64_t start = thread_cpu_ms();
    blorp_kernel_lock(&counter_lock);
    waiter_cpu_ms = thread_cpu_ms() - start;
    blorp_kernel_unlock(&counter_lock);
    return NULL;
}
static int lock_sleeps(void) {
    pthread_t waiter;
    blorp_kernel_lock(&counter_lock);
    atomic_store(&lock_held, 1);
    pthread_create(&waiter, NULL, wait_for_lock, NULL);
    const struct timespec hold = {0, (long)HOLD_MS * NANOSECONDS_PER_MILLISECOND};
    nanosleep(&hold, NULL);
    blorp_kernel_unlock(&counter_lock);
    pthread_join(waiter, NULL);
    if (waiter_cpu_ms < HOLD_MS / 4) return 0;
    fprintf(stderr, "a waiter used %lld ms of processor time behind a holder asleep for %d ms\n", (long long)waiter_cpu_ms, HOLD_MS);
    return 1;
}

/* ---- parking and waits ------------------------------------------------------------- */

/* The main thread is the carrier. A wake before the park leaves a permit, which the park consumes, and the fiber yields;
 * a wake after the park is published finds it parked, and the waker queues it. */
enum { FIRST_OUTCOME = 7, SECOND_OUTCOME = 9 };
static uint64_t second_wait;
static void permit_entry(void *argument) {
    struct blorp_fiber *const self = *(struct blorp_fiber **)argument;
    const uint64_t first = blorp_wait_arm(self);
    assert(blorp_wait_end(self, first, FIRST_OUTCOME) == BLORP_WAIT_WOKEN);
    blorp_fiber_park(self);
    assert(blorp_wait_outcome(self, first) == FIRST_OUTCOME);
    second_wait = blorp_wait_arm(self);
    blorp_fiber_park(self);
    assert(blorp_wait_outcome(self, second_wait) == SECOND_OUTCOME);
}
static int permit(void) {
    struct blorp_fiber *fiber;
    fiber = blorp_fiber_create(permit_entry, &fiber);
    assert(blorp_fiber_run(thread, fiber) == BLORP_FIBER_STOP_YIELDED);
    assert(blorp_fiber_run(thread, fiber) == BLORP_FIBER_STOP_PARKED);
    assert(blorp_wait_end(fiber, second_wait, SECOND_OUTCOME) == BLORP_WAIT_QUEUE);
    assert(blorp_fiber_run(thread, fiber) == BLORP_FIBER_STOP_FINISHED);
    blorp_fiber_destroy(fiber);
    return 0;
}

/* A fiber whose wait was won while it ran switches back to its carrier without parking. The permit survives, so its next
 * park yields. */
static void yield_then_park(void *argument) {
    struct blorp_fiber *const self = *(struct blorp_fiber **)argument;
    const uint64_t generation = blorp_wait_arm(self);
    assert(blorp_wait_end(self, generation, FIRST_OUTCOME) == BLORP_WAIT_WOKEN);
    blorp_fiber_switch(&self->context, self->context.resumer);
    blorp_fiber_park(self);
    assert(blorp_wait_outcome(self, generation) == FIRST_OUTCOME);
}
static int yield_keeps_permit(void) {
    struct blorp_fiber *fiber;
    fiber = blorp_fiber_create(yield_then_park, &fiber);
    assert(blorp_fiber_run(thread, fiber) == BLORP_FIBER_STOP_YIELDED && blorp_fiber_run(thread, fiber) == BLORP_FIBER_STOP_YIELDED);
    assert(blorp_fiber_run(thread, fiber) == BLORP_FIBER_STOP_FINISHED);
    blorp_fiber_destroy(fiber);
    return 0;
}

/* A wait ends once, and a party holding an earlier generation never ends a later wait. */
static uint64_t waits[2];
static void two_waits(void *argument) {
    struct blorp_fiber *const self = *(struct blorp_fiber **)argument;
    for (int index = 0; index < 2; index++) {
        waits[index] = blorp_wait_arm(self);
        blorp_fiber_park(self);
        assert(blorp_wait_outcome(self, waits[index]) == index);
    }
}
static int stale(void) {
    struct blorp_fiber *fiber;
    fiber = blorp_fiber_create(two_waits, &fiber);
    assert(blorp_fiber_run(thread, fiber) == BLORP_FIBER_STOP_PARKED);
    assert(blorp_wait_end(fiber, waits[0], 0) == BLORP_WAIT_QUEUE);
    assert(blorp_wait_end(fiber, waits[0], 1) == BLORP_WAIT_LOST);
    assert(blorp_fiber_run(thread, fiber) == BLORP_FIBER_STOP_PARKED);
    assert(blorp_wait_end(fiber, waits[0], 1) == BLORP_WAIT_LOST);
    assert(blorp_wait_end(fiber, waits[1], 1) == BLORP_WAIT_QUEUE);
    assert(blorp_fiber_run(thread, fiber) == BLORP_FIBER_STOP_FINISHED);
    blorp_fiber_destroy(fiber);
    return 0;
}

/* Waits that parties on other threads end while their fibers park, RACE_ROUNDS of them over the carriers' fibers, one
 * fiber per carrier. Each fiber publishes its wait's generation, jitters, and parks; each party polls the fibers it
 * serves, jitters, and ends every new wait it sees, with an outcome that names the generation and the party. A fiber
 * that reads another wait's outcome fails at once, a second winner for one wait fails at once, and after the race each
 * wait's outcome must name the party that won it. A lost wake leaves a fiber parked, which the watchdog reports. With
 * one party per fiber, the wake races the park; with PARTIES per fiber, the parties also race each other to end it. */
enum { RACE_ROUNDS = 100000, PARTIES = 4, JITTER_MASK = 1023, DOUBLE_END_EXIT = 4, PARTY_BITS = 8 };
static _Atomic uint64_t published[MAX_CARRIERS];
static struct blorp_fiber *racers[MAX_CARRIERS];
static atomic_char *winners; /* each wait's winning party plus one, or 0 */
static int64_t *outcomes;    /* each wait's outcome, as its fiber read it */
static atomic_int racing;
static int party_count, rounds_each;
static int64_t race_outcome(uint64_t generation, int party) { return (int64_t)(generation << PARTY_BITS | (uint64_t)party); }
static void race_entry(struct task *task) {
    struct blorp_fiber *const self = task->fiber;
    uint64_t random = RANDOM_SEED * (uint64_t)(task->index + 1);
    for (int round = 0; round < rounds_each; round++) {
        const uint64_t generation = blorp_wait_arm(self);
        assert(generation == (uint64_t)round + 1);
        atomic_store_explicit(&published[task->index], generation, memory_order_release);
        jitter(&random, JITTER_MASK);
        blorp_fiber_park(self);
        const int64_t outcome = blorp_wait_outcome(self, generation);
        assert((uint64_t)outcome >> PARTY_BITS == generation);
        outcomes[(size_t)task->index * (size_t)rounds_each + (size_t)round] = outcome;
    }
    atomic_fetch_sub(&racing, 1);
}
static void *party_main(void *argument) {
    const int party = (int)(intptr_t)argument;
    uint64_t seen[MAX_CARRIERS] = {0}, random = RANDOM_SEED * (uint64_t)(party + MAX_CARRIERS + 1);
    while (atomic_load(&racing) > 0) {
        int found = 0;
        for (int fiber = 0; fiber < carrier_count; fiber++) {
            /* With one party, each fiber has its own; with more, every party races for every fiber. */
            if (party_count == 1 && fiber != party) continue;
            const uint64_t generation = atomic_load_explicit(&published[fiber], memory_order_acquire);
            if (generation == seen[fiber]) continue;
            seen[fiber] = generation;
            found = 1;
            jitter(&random, JITTER_MASK);
            const enum blorp_wait_claim claim = blorp_wait_end(racers[fiber], generation, race_outcome(generation, party));
            if (claim == BLORP_WAIT_LOST) continue;
            atomic_char *const winner = &winners[(size_t)fiber * (size_t)rounds_each + generation - 1];
            char unended = 0;
            if (!atomic_compare_exchange_strong(winner, &unended, (char)(party + 1))) {
                fprintf(stderr, "wait %llu of fiber %d was ended twice\n", (unsigned long long)generation, fiber);
                _exit(DOUBLE_END_EXIT);
            }
            if (claim == BLORP_WAIT_QUEUE) blorp_kernel_queue(racers[fiber]);
        }
        if (!found) sched_yield();
    }
    return NULL;
}
static int race(int carriers_used, int parties) {
    use_carriers(carriers_used);
    party_count = parties;
    rounds_each = RACE_ROUNDS / carriers_used;
    const size_t waits = (size_t)rounds_each * (size_t)carriers_used;
    winners = calloc(waits, sizeof *winners);
    outcomes = calloc(waits, sizeof *outcomes);
    atomic_store(&racing, carriers_used);
    for (int index = 0; index < carriers_used; index++) racers[index] = spawn(index, race_entry);
    const int threads = parties == 1 ? carriers_used : parties;
    pthread_t ids[MAX_CARRIERS + PARTIES];
    for (int index = 0; index < threads; index++) pthread_create(&ids[index], NULL, party_main, (void *)(intptr_t)index);
    run_carriers();
    for (int index = 0; index < threads; index++) pthread_join(ids[index], NULL);
    for (size_t index = 0; index < waits; index++) {
        const int winner = atomic_load(&winners[index]) - 1;
        assert(winner >= 0 && outcomes[index] == race_outcome(index % (size_t)rounds_each + 1, winner));
    }
    free(winners);
    free(outcomes);
    return 0;
}

/* A notify racing the idle wait. A waiter thread takes items from a locked count, as a carrier pops its run queue, and
 * idles when there is none; a notifier spins until the last item was taken, then posts the next and notifies. Both
 * jitter, the waiter before it idles, so the notify lands before, inside and after the waiter's read of the epoch, its
 * look and its sleep. A lost notify leaves the waiter asleep with an item waiting, which the watchdog reports. */
static struct blorp_idle items_idle;
static struct blorp_kernel_lock items_lock = BLORP_KERNEL_LOCK_INITIALIZER;
static int items_posted; /* guarded by items_lock */
static atomic_int items_taken;
static void *take_items(void *argument) {
    (void)argument;
    uint64_t random = RANDOM_SEED * 2;
    while (atomic_load(&items_taken) < RACE_ROUNDS) {
        const uint64_t observed = blorp_idle_epoch(&items_idle);
        blorp_kernel_lock(&items_lock);
        const int posted = items_posted > atomic_load(&items_taken);
        blorp_kernel_unlock(&items_lock);
        if (posted) {
            atomic_fetch_add(&items_taken, 1);
            atomic_fetch_add(&progress, 1);
            continue;
        }
        jitter(&random, JITTER_MASK);
        blorp_idle_wait(&items_idle, observed);
    }
    return NULL;
}
static int idle_race(void) {
    start_idle(&items_idle);
    uint64_t random = RANDOM_SEED;
    pthread_t waiter;
    watch();
    pthread_create(&waiter, NULL, take_items, NULL);
    for (int item = 0; item < RACE_ROUNDS; item++) {
        while (atomic_load(&items_taken) < item) blorp_thread_pause();
        jitter(&random, JITTER_MASK);
        blorp_kernel_lock(&items_lock);
        items_posted++;
        blorp_kernel_unlock(&items_lock);
        blorp_idle_notify(&items_idle);
    }
    pthread_join(waiter, NULL);
    unwatch();
    return 0;
}

/* A thread idles until a notify HOLD_MS later, and must use less processor time than a quarter of that. */
static int64_t idler_cpu_ms;
static void *idle_once(void *argument) {
    (void)argument;
    const int64_t start = thread_cpu_ms();
    const uint64_t observed = blorp_idle_epoch(&items_idle);
    atomic_store(&items_taken, 1);
    blorp_idle_wait(&items_idle, observed);
    idler_cpu_ms = thread_cpu_ms() - start;
    return NULL;
}
static int idle_sleeps(void) {
    start_idle(&items_idle);
    pthread_t idler;
    pthread_create(&idler, NULL, idle_once, NULL);
    while (atomic_load(&items_taken) == 0) {}
    const struct timespec hold = {0, (long)HOLD_MS * NANOSECONDS_PER_MILLISECOND};
    nanosleep(&hold, NULL);
    blorp_idle_notify(&items_idle);
    pthread_join(idler, NULL);
    if (idler_cpu_ms < HOLD_MS / 4) return 0;
    fprintf(stderr, "an idle thread used %lld ms of processor time in %d ms\n", (long long)idler_cpu_ms, HOLD_MS);
    return 1;
}

/* Neither a wall-clock change nor a spurious wake can move the original monotonic deadline. The wrappers enforce
 * the clock and two-second deadline, then return one second early once and expire the remaining second. */
static int idle_deadline(int mode) {
    struct blorp_idle idle;
    idle_probe = mode;
    idle_now = (struct timespec){mode == IDLE_OVERFLOW ? (time_t)INT64_MAX : 100, mode == IDLE_FRACTION ? 900000000 : 0};
    idle_under_test = &idle;
    start_idle(&idle);
    const int moved = blorp_idle_wait_for(&idle, 0, mode == IDLE_LARGE ? INT64_MAX : mode == IDLE_FRACTION ? INT64_C(2200000000) : INT64_C(2000000000));
    assert(moved == (mode == IDLE_NOTIFY));
    assert(idle_clock_reads >= 1 && idle_waits == (mode == IDLE_SPURIOUS ? 2 : 1));
    assert(atomic_load(&idle.sleepers) == 0);
    assert(pthread_cond_destroy(&idle.wake) == 0 && pthread_mutex_destroy(&idle.sleep) == 0);
    return 0;
}
static int idle_elapsed(void) {
    struct blorp_idle idle;
    idle_probe = IDLE_SPURIOUS;
    start_idle(&idle);
    assert(blorp_idle_wait_for(&idle, 0, 0) == 0);
    assert(blorp_idle_wait_for(&idle, 0, INT64_MIN) == 0);
    atomic_fetch_add(&idle.epoch, 1);
    assert(blorp_idle_wait_for(&idle, 0, -1) == 1);
    assert(idle_waits == 0 && idle_clock_reads == 0);
    assert(pthread_cond_destroy(&idle.wake) == 0 && pthread_mutex_destroy(&idle.sleep) == 0);
    return 0;
}
static int invalid_stack_page(void) {
    stack_probe = 1;
    stack_limit = RLIM_INFINITY;
    stack_page = 0;
    (void)blorp_thread_stack_bytes();
    return 1;
}
static int stack_limits(void) {
    stack_probe = 1;
    const rlim_t limits[] = {0, 1, 65537, BLORP_THREAD_STACK_CAP_BYTES - 1,
                            BLORP_THREAD_STACK_CAP_BYTES + 65536, (rlim_t)-2, RLIM_INFINITY};
    for (size_t index = 0; index < sizeof limits / sizeof *limits; index++) {
        stack_limit = limits[index];
        stack_page = 65536; /* Linux can have a page larger than PTHREAD_STACK_MIN. */
        const size_t bytes = blorp_thread_stack_bytes();
        assert(bytes >= (size_t)PTHREAD_STACK_MIN && bytes <= BLORP_THREAD_STACK_CAP_BYTES);
        assert(bytes % (size_t)stack_page == 0 && bytes >= (size_t)stack_page);
        /* A tiny soft limit selects the first page boundary meeting the platform minimum. On Linux aarch64 with
         * extended register state, that minimum can itself exceed our simulated 64 KiB page. */
        if (stack_limit == 65537) assert(bytes < (size_t)PTHREAD_STACK_MIN + (size_t)stack_page);
    }
    return 0;
}

/* ---- refusals -------------------------------------------------------------------- */

/* A fiber destroys another that is suspended, which the runtime refuses. It does so on the fiber's stack, so ASan
 * reports its abort unless every switch told it which stack is running. */
static struct blorp_fiber *parked;
static void destroy_parked(void *argument) {
    (void)argument;
    blorp_fiber_destroy(parked);
}
static int destroy_suspended(void) {
    parked = blorp_fiber_create(park_once, &parked);
    blorp_fiber_switch(thread, &parked->context);
    struct blorp_fiber *const destroyer = blorp_fiber_create(destroy_parked, NULL);
    blorp_fiber_switch(thread, &destroyer->context);
    return 8;
}

/* Switches to a parked fiber from a second thread, which the runtime refuses. */
static void *resume_elsewhere(void *argument) {
    (void)argument;
    blorp_fiber_switch(blorp_fiber_thread_context(), &parked->context);
    return NULL;
}
static int other_thread(void) {
    pthread_t elsewhere;
    parked = blorp_fiber_create(park_once, &parked);
    blorp_fiber_switch(thread, &parked->context);
    pthread_create(&elsewhere, NULL, resume_elsewhere, NULL);
    pthread_join(elsewhere, NULL);
    return 6;
}

/* A fiber destroyed twice would be cached twice, and two creates would share one stack. */
static int double_destroy(void) {
    struct blorp_fiber *const fiber = blorp_fiber_create(nothing, NULL);
    blorp_fiber_destroy(fiber);
    blorp_fiber_destroy(fiber);
    return 9;
}

/* A fiber switched to after its destroy would run its entry on a cached stack. */
static int resume_destroyed(void) {
    struct blorp_fiber *const fiber = blorp_fiber_create(nothing, NULL);
    blorp_fiber_destroy(fiber);
    blorp_fiber_switch(thread, &fiber->context);
    return 10;
}

/* A second thread switches away from the first thread's context, which the runtime refuses. */
static void *leave_the_wrong_context(void *argument) {
    (void)argument;
    blorp_fiber_thread_context();
    blorp_fiber_switch(thread, &parked->context);
    return NULL;
}
static int wrong_context(void) {
    pthread_t elsewhere;
    parked = blorp_fiber_create(park_once, &parked);
    pthread_create(&elsewhere, NULL, leave_the_wrong_context, NULL);
    pthread_join(elsewhere, NULL);
    return 11;
}

/* A fiber parks, and its carrier runs it again though no party ended its wait. */
static void park_unclaimed(void *argument) {
    struct blorp_fiber *const self = *(struct blorp_fiber **)argument;
    const uint64_t generation = blorp_wait_arm(self);
    blorp_fiber_park(self);
    (void)blorp_wait_outcome(self, generation);
}
static void arm_twice(void *argument) {
    struct blorp_fiber *const self = *(struct blorp_fiber **)argument;
    (void)blorp_wait_arm(self);
    (void)blorp_wait_arm(self);
}
/* A fiber whose wait was won while it ran skips that wait's park and arms its next. */
static void skip_park(void *argument) {
    struct blorp_fiber *const self = *(struct blorp_fiber **)argument;
    assert(blorp_wait_end(self, blorp_wait_arm(self), FIRST_OUTCOME) == BLORP_WAIT_WOKEN);
    (void)blorp_wait_arm(self);
}
/* A fiber that finishes with its ended wait unparked, and one that parks with no wait armed. */
static void finish_owing(void *argument) {
    struct blorp_fiber *const self = *(struct blorp_fiber **)argument;
    assert(blorp_wait_end(self, blorp_wait_arm(self), FIRST_OUTCOME) == BLORP_WAIT_WOKEN);
}
static void park_unarmed(void *argument) { blorp_fiber_park(*(struct blorp_fiber **)argument); }
/* A fiber that another fiber resumed parks. */
static void park_parked(void *argument) {
    (void)argument;
    blorp_fiber_park(parked);
}
static void resume_parked(void *argument) {
    struct blorp_fiber *const self = *(struct blorp_fiber **)argument;
    blorp_fiber_switch(&self->context, &parked->context);
}
/* A fiber runs another as if its thread's own context were running. */
static void run_from_fiber(void *argument) {
    (void)argument;
    (void)blorp_fiber_run(thread, parked);
}

/* ---- a fiber as a carrier (S4, design A) ------------------------------------------------------------------------ */

/* The main thread runs `outer`, which runs `inner` under itself: inner parks, outer ends its wait and runs it again to
 * its end, then parks, back to the main thread, which ends outer's wait in turn. */
static struct blorp_fiber *outer_fiber, *inner_fiber;
static uint64_t inner_wait, outer_wait;
static void inner_parks(void *argument) {
    (void)argument;
    inner_wait = blorp_wait_arm(inner_fiber);
    blorp_fiber_park(inner_fiber);
    assert(blorp_wait_outcome(inner_fiber, inner_wait) == FIRST_OUTCOME);
}
static void outer_carries(void *argument) {
    (void)argument;
    inner_fiber = blorp_fiber_create(inner_parks, NULL);
    assert(blorp_fiber_run(&outer_fiber->context, inner_fiber) == BLORP_FIBER_STOP_PARKED);
    assert(blorp_wait_end(inner_fiber, inner_wait, FIRST_OUTCOME) == BLORP_WAIT_QUEUE);
    assert(blorp_fiber_run(&outer_fiber->context, inner_fiber) == BLORP_FIBER_STOP_FINISHED);
    blorp_fiber_destroy(inner_fiber);
    outer_wait = blorp_wait_arm(outer_fiber);
    blorp_fiber_park(outer_fiber);
    assert(blorp_wait_outcome(outer_fiber, outer_wait) == SECOND_OUTCOME);
}
static int nested_carried(void) {
    outer_fiber = blorp_fiber_create(outer_carries, NULL);
    assert(blorp_fiber_run(thread, outer_fiber) == BLORP_FIBER_STOP_PARKED);
    assert(blorp_wait_end(outer_fiber, outer_wait, SECOND_OUTCOME) == BLORP_WAIT_QUEUE);
    assert(blorp_fiber_run(thread, outer_fiber) == BLORP_FIBER_STOP_FINISHED);
    blorp_fiber_destroy(outer_fiber);
    return 0;
}

/* ---- cross-thread fiber migration torture (POLLER_AND_CARRIERS_PLAN.md, L7a) ------------------------------------ */

enum {
    MIGRATE_THREADS_MAX = 4,
    MIGRATE_FIBERS = 32,
    MIGRATE_ROUNDS = 300,
    MIGRATE_OVERFLOW_FIBERS = BLORP_FIBER_CACHED_STACKS + 16,
    MIGRATE_QUEUE_CAP = MIGRATE_OVERFLOW_FIBERS, /* a wave queues every fiber before its carriers start */
    MIGRATE_ERRNO_BASE = 1000
};
static _Thread_local int migrate_carrier_id = -1;
static BLORP_NOINLINE int migrate_carrier_id_get(void) { return migrate_carrier_id; }
static BLORP_NOINLINE void migrate_carrier_id_set(int id) { migrate_carrier_id = id; }
static BLORP_NOINLINE int migrate_errno_get(void) { return errno; }
static BLORP_NOINLINE void migrate_errno_set(int value) { errno = value; }
/* Forces an escaping stack buffer so ASan detect_stack_use_after_return=1 allocates a real FakeStack frame
 * that migrates across OS threads with the fiber. */
static BLORP_NOINLINE void migrate_touch_frame(unsigned char *buf, size_t len, unsigned char tag) {
    memset(buf, tag, len);
    KEEP_FRAME(buf);
}
static BLORP_NOINLINE void migrate_verify_frame(const unsigned char *buf, size_t len, unsigned char tag) {
    for (size_t index = 0; index < len; index++) assert(buf[index] == tag);
}
struct migrate_fiber_arg {
    struct blorp_fiber *fiber;
    int id;
    int rounds;
    int last_carrier;
    int migrations;
    _Atomic uint64_t parked_gen;
};
static struct blorp_kernel_lock migrate_queue_lock = BLORP_KERNEL_LOCK_INITIALIZER;
static struct blorp_kernel_lock migrate_scratch_lock = BLORP_KERNEL_LOCK_INITIALIZER;
static struct blorp_fiber *migrate_queue[MIGRATE_QUEUE_CAP];
static int migrate_q_head, migrate_q_count;
static struct blorp_idle migrate_idle;
static atomic_int migrate_live;
static atomic_int migrate_ready;
static int migrate_target_threads;
static atomic_int migrate_total_migrations;
static uint64_t migrate_scratch_total;
static struct migrate_fiber_arg *migrate_args;
static int migrate_arg_count;

static void migrate_push(struct blorp_fiber *fiber) {
    blorp_kernel_lock(&migrate_queue_lock);
    assert(migrate_q_count < MIGRATE_QUEUE_CAP);
    migrate_queue[(migrate_q_head + migrate_q_count++) % MIGRATE_QUEUE_CAP] = fiber;
    blorp_kernel_unlock(&migrate_queue_lock);
    blorp_idle_notify(&migrate_idle);
}
static struct blorp_fiber *migrate_pop(void) {
    struct blorp_fiber *fiber = NULL;
    blorp_kernel_lock(&migrate_queue_lock);
    if (migrate_q_count > 0) {
        fiber = migrate_queue[migrate_q_head];
        migrate_q_head = (migrate_q_head + 1) % MIGRATE_QUEUE_CAP;
        migrate_q_count--;
    }
    blorp_kernel_unlock(&migrate_queue_lock);
    return fiber;
}
static void migrate_fiber_entry(void *argument) {
    struct migrate_fiber_arg *const arg = argument;
    unsigned char frame[128];
    const unsigned char tag = (unsigned char)(0x30 + (arg->id & 0x3f));
    migrate_touch_frame(frame, sizeof frame, tag);
    for (int round = 0; round < arg->rounds; round++) {
        const int before = migrate_carrier_id_get();
        assert(before >= 0 && before < MIGRATE_THREADS_MAX);
        assert(migrate_errno_get() == MIGRATE_ERRNO_BASE + before);
        assert(arg->fiber->context.thread == blorp_fiber_thread_context());
        if (arg->last_carrier >= 0 && arg->last_carrier != before) arg->migrations++;
        arg->last_carrier = before;

        blorp_kernel_lock(&migrate_scratch_lock);
        migrate_scratch_total++;
        blorp_kernel_unlock(&migrate_scratch_lock);

        const uint64_t gen = blorp_wait_arm(arg->fiber);
        assert(gen > 0);
        if ((round & 1) == 0) {
            assert(blorp_wait_end(arg->fiber, gen, (int64_t)gen) == BLORP_WAIT_WOKEN);
        } else {
            atomic_store_explicit(&arg->parked_gen, gen, memory_order_release);
        }
        blorp_fiber_park(arg->fiber);
        assert(blorp_wait_outcome(arg->fiber, gen) == (int64_t)gen);

        const int after = migrate_carrier_id_get();
        assert(after >= 0 && after < MIGRATE_THREADS_MAX);
        assert(migrate_errno_get() == MIGRATE_ERRNO_BASE + after);
        assert(arg->fiber->context.thread == blorp_fiber_thread_context());
        migrate_verify_frame(frame, sizeof frame, tag);
        if (arg->last_carrier != after) arg->migrations++;
        arg->last_carrier = after;
    }
    atomic_fetch_add_explicit(&migrate_total_migrations, arg->migrations, memory_order_relaxed);
}
static void *migrate_waker_main(void *argument) {
    (void)argument;
    uint64_t seen[MIGRATE_OVERFLOW_FIBERS] = {0};
    while (atomic_load(&migrate_live) > 0) {
        int found = 0;
        for (int index = 0; index < migrate_arg_count; index++) {
            const uint64_t gen = atomic_load_explicit(&migrate_args[index].parked_gen, memory_order_acquire);
            if (gen == seen[index]) continue;
            seen[index] = gen;
            found = 1;
            const enum blorp_wait_claim claim = blorp_wait_end(migrate_args[index].fiber, gen, (int64_t)gen);
            assert(claim != BLORP_WAIT_LOST);
            if (claim == BLORP_WAIT_QUEUE) migrate_push(migrate_args[index].fiber);
        }
        if (!found) sched_yield();
    }
    return NULL;
}
static void *migrate_carrier_main(void *argument) {
    const int id = (int)(intptr_t)argument;
    migrate_carrier_id_set(id);
    struct blorp_fiber_context *const self_ctx = blorp_fiber_thread_context();
    /* Wait until every carrier is running so carrier 0 cannot drain all fibers before peers start. */
    atomic_fetch_add_explicit(&migrate_ready, 1, memory_order_release);
    while (atomic_load_explicit(&migrate_ready, memory_order_acquire) < migrate_target_threads) sched_yield();
    for (;;) {
        const uint64_t observed = blorp_idle_epoch(&migrate_idle);
        struct blorp_fiber *const fiber = migrate_pop();
        if (fiber == NULL) {
            if (atomic_load(&migrate_live) == 0) return NULL;
            blorp_idle_wait(&migrate_idle, observed);
            continue;
        }
        atomic_fetch_add_explicit(&progress, 1, memory_order_relaxed);
        migrate_errno_set(MIGRATE_ERRNO_BASE + id);
        const enum blorp_fiber_stop stop = blorp_fiber_run(self_ctx, fiber);
        migrate_errno_set(MIGRATE_ERRNO_BASE + id);
        if (stop == BLORP_FIBER_STOP_YIELDED) {
            migrate_push(fiber);
        } else if (stop == BLORP_FIBER_STOP_FINISHED) {
            blorp_fiber_destroy(fiber);
            if (atomic_fetch_sub(&migrate_live, 1) == 1) blorp_idle_notify(&migrate_idle);
        }
    }
}
static void migrate_run_wave(int threads, int fiber_count, int rounds) {
    migrate_args = calloc((size_t)fiber_count, sizeof *migrate_args);
    assert(migrate_args != NULL);
    migrate_arg_count = fiber_count;
    migrate_q_head = 0;
    migrate_q_count = 0;
    migrate_scratch_total = 0;
    migrate_target_threads = threads;
    atomic_store(&migrate_ready, 0);
    atomic_store(&migrate_live, fiber_count);
    for (int index = 0; index < fiber_count; index++) {
        migrate_args[index].id = index;
        migrate_args[index].rounds = rounds;
        migrate_args[index].last_carrier = -1;
        atomic_init(&migrate_args[index].parked_gen, 0);
        struct blorp_fiber *const fiber = blorp_fiber_create(migrate_fiber_entry, &migrate_args[index]);
        blorp_fiber_allow_migration(fiber);
        migrate_args[index].fiber = fiber;
        migrate_push(fiber);
    }
    pthread_t carriers_ids[MIGRATE_THREADS_MAX], waker;
    watch();
    assert(pthread_create(&waker, NULL, migrate_waker_main, NULL) == 0);
    for (int index = 0; index < threads; index++)
        assert(pthread_create(&carriers_ids[index], NULL, migrate_carrier_main, (void *)(intptr_t)index) == 0);
    for (int index = 0; index < threads; index++) assert(pthread_join(carriers_ids[index], NULL) == 0);
    assert(pthread_join(waker, NULL) == 0);
    unwatch();
    assert(migrate_scratch_total == (uint64_t)fiber_count * (uint64_t)rounds);
    free(migrate_args);
    migrate_args = NULL;
}
static int migrate_stress(int threads) {
    if (threads < 1 || threads > MIGRATE_THREADS_MAX) return 2;
    start_idle(&migrate_idle);
    atomic_store(&migrate_total_migrations, 0);
    /* Wave 1: sustained migration across threads exercising TLS, errno, kernel locks, and ASan FakeStacks. */
    migrate_run_wave(threads, MIGRATE_FIBERS, MIGRATE_ROUNDS);
    if (threads > 1) assert(atomic_load(&migrate_total_migrations) > 0);
    /* Waves 2 & 3: exceed BLORP_FIBER_CACHED_STACKS so stacks unmap and fresh mmaps reuse clean ASan shadow. */
    const int unmaps_before = atomic_load(&unmaps);
    migrate_run_wave(threads, MIGRATE_OVERFLOW_FIBERS, 4);
    assert(atomic_load(&unmaps) >= unmaps_before + (MIGRATE_OVERFLOW_FIBERS - BLORP_FIBER_CACHED_STACKS));
    migrate_run_wave(threads, MIGRATE_OVERFLOW_FIBERS, 4);
    return 0;
}
/* `inner`, first run under `outer`, switches back to it without parking, and outer switches back to the main thread.
 * The main thread then resumes inner itself, and inner parks: its resumer is not its carrier. */
static void inner_switches_then_parks(void *argument) {
    (void)argument;
    blorp_fiber_switch(&inner_fiber->context, inner_fiber->context.resumer);
    (void)blorp_wait_arm(inner_fiber);
    blorp_fiber_park(inner_fiber);
}
/* `inner`, first run under `outer`, parks there, and the main thread runs it under itself. */
static void inner_parks_unended(void *argument) {
    (void)argument;
    (void)blorp_wait_arm(inner_fiber);
    blorp_fiber_park(inner_fiber);
}
/* Outer runs `inner` once under itself, then switches back to the main thread without parking. */
static void (*inner_entry)(void *argument);
static void outer_runs_inner_once(void *argument) {
    (void)argument;
    inner_fiber = blorp_fiber_create(inner_entry, NULL);
    (void)blorp_fiber_run(&outer_fiber->context, inner_fiber);
    blorp_fiber_switch(&outer_fiber->context, outer_fiber->context.resumer);
}

int main(int argc, char **argv) {
    blorp_memory_start();
    if (argc < 2) return 2;
    const char *const mode = argv[1];
    thread = blorp_fiber_thread_context();
    if (strcmp(mode, "registers") == 0) return registers();
    if (strcmp(mode, "depth") == 0) return depth();
    if (strcmp(mode, "deep_drop") == 0) return deep_drop();
    if (strcmp(mode, "overflow") == 0) return overflow();
    if (strcmp(mode, "large_frame") == 0) return large_frame_stops();
    if (strcmp(mode, "scale") == 0) return scale();
    if (strcmp(mode, "cache") == 0) return cache();
    if (strcmp(mode, "backtrace") == 0) return backtraces();
    if (strcmp(mode, "lock_totals") == 0 && argc == 3) return lock_totals(atoi(argv[2]));
    if (strcmp(mode, "lock_sleeps") == 0) return lock_sleeps();
    if (strcmp(mode, "other_thread") == 0) return other_thread();
    if (strcmp(mode, "destroy_suspended") == 0) return destroy_suspended();
    if (strcmp(mode, "double_destroy") == 0) return double_destroy();
    if (strcmp(mode, "resume_destroyed") == 0) return resume_destroyed();
    if (strcmp(mode, "wrong_context") == 0) return wrong_context();
    if (strcmp(mode, "permit") == 0) return permit();
    if (strcmp(mode, "stale") == 0) return stale();
    if (strcmp(mode, "yield_keeps_permit") == 0) return yield_keeps_permit();
    if (strcmp(mode, "wake_race") == 0 && argc == 3) return race(atoi(argv[2]), 1);
    if (strcmp(mode, "claim_race") == 0 && argc == 3) return race(atoi(argv[2]), PARTIES);
    if (strcmp(mode, "idle_race") == 0) return idle_race();
    if (strcmp(mode, "idle_sleeps") == 0) return idle_sleeps();
    if (strcmp(mode, "idle_overflow") == 0) return idle_deadline(IDLE_OVERFLOW);
    if (strcmp(mode, "invalid_stack_page") == 0) return invalid_stack_page();
    if (strcmp(mode, "idle_spin") == 0) return idle_deadline(IDLE_SPIN);
    if (strcmp(mode, "idle_fraction") == 0) return idle_deadline(IDLE_FRACTION);
    if (strcmp(mode, "idle_elapsed") == 0) return idle_elapsed();
    if (strcmp(mode, "idle_deadline") == 0) return idle_deadline(IDLE_SPURIOUS);
    if (strcmp(mode, "idle_large") == 0) return idle_deadline(IDLE_LARGE);
    if (strcmp(mode, "idle_notify") == 0) return idle_deadline(IDLE_NOTIFY);
    if (strcmp(mode, "idle_wait_error") == 0) return idle_deadline(IDLE_WAIT_ERROR);
    if (strcmp(mode, "idle_clock_error") == 0) return idle_deadline(IDLE_CLOCK_ERROR);
    if (strcmp(mode, "stack_limits") == 0) return stack_limits();
    if (strcmp(mode, "nested_carried") == 0) return nested_carried();
    if (strcmp(mode, "migrate_stress") == 0 && argc == 3) return migrate_stress(atoi(argv[2]));
    /* The rest must stop the program with a message. */
    struct blorp_fiber *fiber;
    if (strcmp(mode, "woke_unclaimed") == 0) {
        fiber = blorp_fiber_create(park_unclaimed, &fiber);
        assert(blorp_fiber_run(thread, fiber) == BLORP_FIBER_STOP_PARKED);
        (void)blorp_fiber_run(thread, fiber);
    } else if (strcmp(mode, "armed_twice") == 0 || strcmp(mode, "skipped_park") == 0) {
        fiber = blorp_fiber_create(strcmp(mode, "armed_twice") == 0 ? arm_twice : skip_park, &fiber);
        (void)blorp_fiber_run(thread, fiber);
    } else if (strcmp(mode, "finished_owing") == 0 || strcmp(mode, "parked_unarmed") == 0) {
        fiber = blorp_fiber_create(strcmp(mode, "parked_unarmed") == 0 ? park_unarmed : finish_owing, &fiber);
        (void)blorp_fiber_run(thread, fiber);
        blorp_fiber_destroy(fiber);
    } else if (strcmp(mode, "parked_by_fiber") == 0) {
        parked = blorp_fiber_create(park_parked, NULL);
        fiber = blorp_fiber_create(resume_parked, &fiber);
        (void)blorp_fiber_run(thread, fiber);
    } else if (strcmp(mode, "run_on_fiber") == 0) {
        parked = blorp_fiber_create(nothing, NULL);
        fiber = blorp_fiber_create(run_from_fiber, NULL);
        (void)blorp_fiber_run(thread, fiber);
    } else if (strcmp(mode, "nested_parked_by_outer") == 0 || strcmp(mode, "nested_run_by_outer") == 0) {
        const int parked_by_outer = strcmp(mode, "nested_parked_by_outer") == 0;
        inner_entry = parked_by_outer ? inner_switches_then_parks : inner_parks_unended;
        outer_fiber = blorp_fiber_create(outer_runs_inner_once, NULL);
        assert(blorp_fiber_run(thread, outer_fiber) == BLORP_FIBER_STOP_YIELDED);
        if (parked_by_outer) blorp_fiber_switch(thread, &inner_fiber->context);
        else (void)blorp_fiber_run(thread, inner_fiber);
    } else if (strcmp(mode, "map_fails") == 0) {
        fail_map = 1;
    } else if (strcmp(mode, "protect_fails") == 0) {
        fail_protect = 1;
    } else if (strcmp(mode, "resume_finished") == 0) {
        fiber = blorp_fiber_create(nothing, NULL);
        blorp_fiber_switch(thread, &fiber->context);
        blorp_fiber_switch(thread, &fiber->context);
    } else if (strcmp(mode, "allow_migration_started") == 0) {
        parked = blorp_fiber_create(park_once, &parked);
        blorp_fiber_switch(thread, &parked->context);
        blorp_fiber_allow_migration(parked);
    } else {
        return 2;
    }
    (void)blorp_fiber_create(nothing, NULL);
    return 7;
}
