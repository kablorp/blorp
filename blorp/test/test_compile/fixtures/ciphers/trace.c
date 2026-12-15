/* Counts the different ways that a compiled Blorp program went. The program draws
 * random bytes once for each run, and a run lasts from one draw to the next. Its
 * way is a hash of each block of code that it enters and, with Clang's hooks, of
 * each address that it reads or writes, each index that it works one out with and
 * each number that it divides by. If the runs differ only in the bytes drawn and went
 * one way, then no branch or address that the hooks saw can tell those bytes to
 * somebody who measures time. The compiler adds its hooks before its last steps, so a
 * branch that those make is not seen.
 *
 * At exit it writes "<runs> runs, <ways> ways" to stderr. This file is built without
 * the hooks' flags. The program is built with
 * them, and with this file's names in place of the system's. */
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

enum { MOST_RUNS = 4096 };
static uint64_t ways[MOST_RUNS];
static unsigned runs, way_count;
static uint64_t way;
static int running;

static void mix(uint64_t value) {
    if (running) {
        way = (way ^ value) * UINT64_C(1099511628211);
        way ^= way >> 29;
    }
}

/* The program's memory, handed out in order and never used twice. The system's
 * allocator would give other addresses to the same requests in each run. */
enum { ARENA_BYTES = 1 << 30, ALIGNMENT = 16 };
static _Alignas(ALIGNMENT) unsigned char arena[ARENA_BYTES];
static size_t used, used_before_run;
static uintptr_t stack_before_run;

/* An address, as the same number in each run that reads the same thing: memory made
 * in the run counts from where the run's memory starts, the stack from where the run
 * was on it, and the rest, which does not move, from this program's own data. */
static uint64_t place(uintptr_t address) {
    const uintptr_t start = (uintptr_t)arena;
    enum { STACK_REACH = 1 << 20 };
    if (address >= start && address < start + ARENA_BYTES) {
        const size_t at = address - start;
        return at >= used_before_run ? at - used_before_run : UINT64_C(1) << 40 | at;
    }
    if (address + STACK_REACH >= stack_before_run && address < stack_before_run + STACK_REACH) {
        return UINT64_C(2) << 40 | (address + STACK_REACH - stack_before_run);
    }
    return UINT64_C(3) << 40 ^ (address - start);
}

/* Clang's hooks. */
void __sanitizer_cov_trace_pc_guard_init(uint32_t *from, uint32_t *to) {
    static uint32_t blocks;
    for (; from < to; from++) {
        if (*from == 0) *from = ++blocks;
    }
}
void __sanitizer_cov_trace_pc_guard(uint32_t *guard) { mix(*guard); }
void __sanitizer_cov_trace_div4(uint32_t divisor) { mix(divisor); }
void __sanitizer_cov_trace_div8(uint64_t divisor) { mix(divisor); }
#define ACCESS_HOOKS(bytes, type)                                                      \
    void __sanitizer_cov_load##bytes(type *from) { mix(place((uintptr_t)from)); }      \
    void __sanitizer_cov_store##bytes(type *to) { mix(place((uintptr_t)to)); }
/* A record is copied whole without either hook, so the index it was found by is
 * counted too. */
void __sanitizer_cov_trace_gep(uintptr_t index) { mix(index); }
ACCESS_HOOKS(1, uint8_t)
ACCESS_HOOKS(2, uint16_t)
ACCESS_HOOKS(4, uint32_t)
ACCESS_HOOKS(8, uint64_t)
ACCESS_HOOKS(16, unsigned char)

/* GCC's only hook: a block, by the address that it calls from. */
void __sanitizer_cov_trace_pc(void) { mix(place((uintptr_t)__builtin_return_address(0))); }

static void end_run(void) {
    if (!running) return;
    running = 0;
    runs++;
    for (unsigned index = 0; index < way_count; index++) {
        if (ways[index] == way) return;
    }
    if (way_count == MOST_RUNS) abort();
    ways[way_count++] = way;
}

/* What follows the last draw is not a run: the program ends there. */
static void report(void) {
    running = 0;
    fprintf(stderr, "%u runs, %u ways\n", runs, way_count);
}

/* The bytes are SplitMix64's, so that every build tries the same ones. */
int traced_getentropy(void *to, size_t count) {
    static uint64_t state;
    static int reports;
    unsigned char *bytes = to;
    end_run();
    if (!reports) {
        reports = 1;
        if (atexit(report) != 0) abort();
    }
    for (size_t index = 0; index < count; index++) {
        state += UINT64_C(0x9E3779B97F4A7C15);
        uint64_t mixed = state;
        mixed = (mixed ^ (mixed >> 30)) * UINT64_C(0xBF58476D1CE4E5B9);
        mixed = (mixed ^ (mixed >> 27)) * UINT64_C(0x94D049BB133111EB);
        bytes[index] = (unsigned char)(mixed >> 56);
    }
    used_before_run = used;
    stack_before_run = (uintptr_t)__builtin_frame_address(0);
    way = UINT64_C(1469598103934665603);
    running = 1;
    return 0;
}

void *traced_malloc(size_t size) {
    const size_t room = (size + ALIGNMENT - 1) / ALIGNMENT * ALIGNMENT + ALIGNMENT;
    if (size > ARENA_BYTES || room > ARENA_BYTES - used) abort();
    unsigned char *block = arena + used;
    memcpy(block, &size, sizeof size);
    used += room;
    return block + ALIGNMENT;
}

/* The arena starts as zeros, and no part of it is used twice. */
void *traced_calloc(size_t count, size_t size) {
    if (size != 0 && count > ARENA_BYTES / size) abort();
    return traced_malloc(count * size);
}

void *traced_realloc(void *old, size_t size) {
    unsigned char *block = traced_malloc(size);
    if (old != NULL) {
        size_t had;
        memcpy(&had, (unsigned char *)old - ALIGNMENT, sizeof had);
        memcpy(block, old, had < size ? had : size);
    }
    return block;
}

void traced_free(void *old) { (void)old; }
