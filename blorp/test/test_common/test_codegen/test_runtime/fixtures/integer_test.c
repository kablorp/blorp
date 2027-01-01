/* Native probe of the Int and Int32 helpers, UInt32's helpers and UInt8's shift and bit helpers,
 * built with the unmodified production fragments (integer_runtime.c) under ASan
 * and UBSan with no recovery. Each case is one argument; a case that passes returns
 * 0 and prints nothing. The edge tables hold expected values computed by hand,
 * not by the helpers' own arithmetic: a UBSan report on a shift or an overflow
 * aborts the case, so a missing guard fails here. The case one_path instead
 * compares the blocks that the helpers run, which no operand may choose. */
#include <assert.h>
#ifdef NDEBUG
#error the cases keep their work inside assert, so NDEBUG would skip it
#endif
#include <stdint.h>
#include <string.h>

/* The compiler's coverage hook, called at each basic block. Mixing the blocks'
 * addresses tells two paths apart, also where they have as many blocks. The
 * probe is built at -O0: an optimizer may copy a function into each of its
 * callers, which would give one path two sets of addresses. Clang
 * leaves the hook itself uninstrumented by its name, GCC by the attribute. */
static uintptr_t path;
#if defined(__GNUC__) && !defined(__clang__)
__attribute__((no_sanitize_coverage))
#endif
void __sanitizer_cov_trace_pc(void);
void __sanitizer_cov_trace_pc(void) {
    path = path * 31 + (uintptr_t)__builtin_return_address(0);
}

#include "integer_runtime.c"

struct wide_pair_case {
    int64_t first;
    int64_t second;
    int64_t expected;
};

static int int_add_subtract_multiply_wrap_at_both_ends(void) {
    static const struct wide_pair_case adds[] = {
        {INT64_MAX, 1, INT64_MIN},
        {INT64_MIN, -1, INT64_MAX},
        {INT64_MAX, INT64_MAX, -2},
        {INT64_MIN, INT64_MIN, 0},
        {INT64_MAX, INT64_MIN, -1},
        {7, -9, -2},
    };
    static const struct wide_pair_case subtractions[] = {
        {INT64_MIN, 1, INT64_MAX},
        {0, INT64_MIN, INT64_MIN},
        {INT64_MAX, -1, INT64_MIN},
        {INT64_MIN, INT64_MIN, 0},
        {INT64_MAX, INT64_MIN, -1},
        {5, 9, -4},
    };
    static const struct wide_pair_case products[] = {
        {INT64_MAX, INT64_MAX, 1},
        {INT64_MIN, INT64_MIN, 0},
        {INT64_MIN, -1, INT64_MIN},
        {INT64_C(4294967296), INT64_C(4294967296), 0},
        {INT64_C(4294967296), INT64_C(2147483648), INT64_MIN},
        {-3, 7, -21},
    };
    for (size_t index = 0; index < sizeof adds / sizeof adds[0]; index++) {
        assert(blorp_int_add(adds[index].first, adds[index].second) == adds[index].expected);
    }
    for (size_t index = 0; index < sizeof subtractions / sizeof subtractions[0]; index++) {
        assert(blorp_int_subtract(subtractions[index].first, subtractions[index].second) ==
               subtractions[index].expected);
    }
    for (size_t index = 0; index < sizeof products / sizeof products[0]; index++) {
        assert(blorp_int_multiply(products[index].first, products[index].second) ==
               products[index].expected);
    }
    return 0;
}

typedef int64_t (*operation)(int64_t first, int64_t second);

static uintptr_t path_of(operation run, int64_t first, int64_t second) {
    path = 0;
    (void)run(first, second);
    return path;
}

static int64_t int32_wrap_of_sum(int64_t first, int64_t second) {
    return blorp_int32_wrap(first + second);
}

struct sign_case {
    operation run;
    int64_t first;
    int64_t for_positive;
    int64_t for_negative;
};

/* Cryptography needs arithmetic whose time does not depend on its operands, so
 * a result's sign must not choose a path. */
static int no_result_chooses_the_path_that_computes_it(void) {
    static const struct sign_case cases[] = {
        {blorp_int_add, 3, 4, -4},
        {blorp_int_subtract, 3, -4, 4},
        {blorp_int_multiply, 3, 4, -4},
        {blorp_int_shift_left, 1, 62, 63},
        {int32_wrap_of_sum, 3, 4, -4},
    };
    for (size_t index = 0; index < sizeof cases / sizeof cases[0]; index++) {
        const struct sign_case *one = &cases[index];
        assert(one->run(one->first, one->for_positive) > 0);
        assert(one->run(one->first, one->for_negative) < 0);
        const uintptr_t positive = path_of(one->run, one->first, one->for_positive);
        /* The hook ran: without it, equal paths would say nothing. */
        assert(positive != 0);
        assert(positive == path_of(one->run, one->first, one->for_negative));
    }
    return 0;
}

struct wrap_case {
    int64_t value;
    int32_t expected;
};

static int int32_wrap_keeps_the_low_32_bits(void) {
    static const struct wrap_case cases[] = {
        {0, 0},
        {INT32_MAX, INT32_MAX},
        {(int64_t)INT32_MAX + 1, INT32_MIN},
        {INT32_MIN, INT32_MIN},
        {(int64_t)INT32_MIN - 1, INT32_MAX},
        {INT64_C(4294967296), 0},
        {INT64_C(4294967297), 1},
        {INT64_C(-4294967297), -1},
        {INT64_C(6442450944), INT32_MIN},
        {INT64_MAX, -1},
        {INT64_MIN, 0},
    };
    for (size_t index = 0; index < sizeof cases / sizeof cases[0]; index++) {
        assert(blorp_int32_wrap(cases[index].value) == cases[index].expected);
    }
    return 0;
}

struct pair_case {
    int32_t first;
    int32_t second;
    int32_t expected;
};

static int int32_add_subtract_multiply_wrap_at_both_ends(void) {
    static const struct pair_case adds[] = {
        {INT32_MAX, 1, INT32_MIN},
        {INT32_MIN, -1, INT32_MAX},
        {INT32_MAX, INT32_MAX, -2},
        {INT32_MIN, INT32_MIN, 0},
        {INT32_MAX, INT32_MIN, -1},
        {7, -9, -2},
    };
    static const struct pair_case subtractions[] = {
        {INT32_MIN, 1, INT32_MAX},
        {0, INT32_MIN, INT32_MIN},
        {INT32_MAX, -1, INT32_MIN},
        {INT32_MIN, INT32_MIN, 0},
        {INT32_MAX, INT32_MIN, -1},
        {5, 9, -4},
    };
    static const struct pair_case products[] = {
        {INT32_MAX, INT32_MAX, 1},
        {INT32_MIN, INT32_MIN, 0},
        {INT32_MIN, -1, INT32_MIN},
        {65536, 65536, 0},
        {46341, 46341, -2147479015},
        {-3, 7, -21},
    };
    for (size_t index = 0; index < sizeof adds / sizeof adds[0]; index++) {
        assert(blorp_int32_add(adds[index].first, adds[index].second) == adds[index].expected);
    }
    for (size_t index = 0; index < sizeof subtractions / sizeof subtractions[0]; index++) {
        assert(blorp_int32_subtract(subtractions[index].first, subtractions[index].second) ==
               subtractions[index].expected);
    }
    for (size_t index = 0; index < sizeof products / sizeof products[0]; index++) {
        assert(blorp_int32_multiply(products[index].first, products[index].second) ==
               products[index].expected);
    }
    return 0;
}

static int int32_division_and_remainder_are_defined_for_every_operand(void) {
    static const int32_t dividends[] = {INT32_MIN, -1, 0, 7, INT32_MAX};
    for (size_t index = 0; index < sizeof dividends / sizeof dividends[0]; index++) {
        assert(blorp_int32_divide(dividends[index], 0) == 0);
        assert(blorp_int32_remainder(dividends[index], 0) == 0);
    }
    /* The one overflowing quotient wraps, and its remainder is 0. */
    assert(blorp_int32_divide(INT32_MIN, -1) == INT32_MIN);
    assert(blorp_int32_remainder(INT32_MIN, -1) == 0);
    assert(blorp_int32_divide(INT32_MAX, -1) == -INT32_MAX);
    assert(blorp_int32_divide(INT32_MIN, 1) == INT32_MIN);
    assert(blorp_int32_divide(INT32_MIN, INT32_MAX) == -1);
    assert(blorp_int32_remainder(INT32_MIN, INT32_MAX) == -1);
    assert(blorp_int32_remainder(INT32_MAX, INT32_MIN) == INT32_MAX);
    /* Truncated toward zero, and the remainder takes the dividend's sign. */
    assert(blorp_int32_divide(7, 2) == 3);
    assert(blorp_int32_divide(-7, 2) == -3);
    assert(blorp_int32_remainder(7, -2) == 1);
    assert(blorp_int32_remainder(-7, 2) == -1);
    return 0;
}

struct shift_case {
    uint8_t value;
    int64_t count;
    uint8_t expected;
};

/* A count outside 0 to 7 gives 0. A uint8_t is promoted to int before it
 * shifts, so a count of 32 or more, or a negative one, is undefined without
 * the guard. */
static int uint8_shifts_give_zero_outside_the_byte(void) {
    static const struct shift_case lefts[] = {
        {0x81, 0, 0x81},
        {0x81, 1, 0x02},
        {0xFF, 4, 0xF0},
        {0x81, 7, 0x80},
        {0xFF, 8, 0},
        {0xFF, 31, 0},
        {0xFF, 32, 0},
        {0xFF, 64, 0},
        {0xFF, -1, 0},
        {0xFF, INT64_MIN, 0},
        {0xFF, INT64_MAX, 0},
    };
    static const struct shift_case rights[] = {
        {0x81, 0, 0x81},
        {0x81, 1, 0x40},
        {0xFF, 4, 0x0F},
        {0x81, 7, 0x01},
        {0xFF, 8, 0},
        {0xFF, 31, 0},
        {0xFF, 32, 0},
        {0xFF, 64, 0},
        {0xFF, -1, 0},
        {0xFF, INT64_MIN, 0},
        {0xFF, INT64_MAX, 0},
    };
    for (size_t index = 0; index < sizeof lefts / sizeof lefts[0]; index++) {
        assert(blorp_uint8_shift_left(lefts[index].value, lefts[index].count) == lefts[index].expected);
    }
    for (size_t index = 0; index < sizeof rights / sizeof rights[0]; index++) {
        assert(blorp_uint8_shift_right(rights[index].value, rights[index].count) == rights[index].expected);
    }
    return 0;
}

static int uint8_and_or_xor_keep_the_byte(void) {
    assert(blorp_uint8_bit_and(0xF0, 0x3C) == 0x30);
    assert(blorp_uint8_bit_or(0xF0, 0x3C) == 0xFC);
    assert(blorp_uint8_bit_xor(0xF0, 0x3C) == 0xCC);
    assert(blorp_uint8_bit_and(0xFF, 0xFF) == 0xFF);
    assert(blorp_uint8_bit_or(0, 0) == 0);
    assert(blorp_uint8_bit_xor(0xFF, 0xFF) == 0);
    assert(blorp_uint8_bit_xor(0xFF, 0) == 0xFF);
    return 0;
}

struct word_case {
    uint32_t first;
    uint32_t second;
    uint32_t expected;
};

static int uint32_add_subtract_multiply_wrap_modulo_2_to_32(void) {
    static const struct word_case adds[] = {
        {UINT32_MAX, 1, 0},
        {UINT32_MAX, UINT32_MAX, UINT32_MAX - 1},
        {UINT32_C(2147483648), UINT32_C(2147483648), 0},
        {7, 9, 16},
    };
    static const struct word_case subtractions[] = {
        {0, 1, UINT32_MAX},
        {0, UINT32_MAX, 1},
        {5, 9, UINT32_MAX - 3},
    };
    static const struct word_case products[] = {
        {UINT32_MAX, UINT32_MAX, 1},
        {65536, 65536, 0},
        {100000, 100000, UINT32_C(1410065408)},
    };
    for (size_t index = 0; index < sizeof adds / sizeof adds[0]; index++) {
        assert(blorp_uint32_add(adds[index].first, adds[index].second) == adds[index].expected);
    }
    for (size_t index = 0; index < sizeof subtractions / sizeof subtractions[0]; index++) {
        assert(blorp_uint32_subtract(subtractions[index].first, subtractions[index].second) ==
               subtractions[index].expected);
    }
    for (size_t index = 0; index < sizeof products / sizeof products[0]; index++) {
        assert(blorp_uint32_multiply(products[index].first, products[index].second) ==
               products[index].expected);
    }
    return 0;
}

static int uint32_division_and_remainder_by_zero_give_zero(void) {
    assert(blorp_uint32_divide(UINT32_MAX, 0) == 0);
    assert(blorp_uint32_remainder(UINT32_MAX, 0) == 0);
    assert(blorp_uint32_divide(UINT32_MAX, UINT32_MAX) == 1);
    assert(blorp_uint32_divide(UINT32_MAX, 3) == UINT32_C(1431655765));
    assert(blorp_uint32_remainder(UINT32_MAX, 10) == 5);
    return 0;
}

struct word_shift_case {
    uint32_t value;
    int64_t count;
    uint32_t expected;
};

/* A count of 32 or more, or a negative one, is undefined in C without the
 * guard. */
static int uint32_shifts_give_zero_outside_the_word(void) {
    static const struct word_shift_case lefts[] = {
        {UINT32_C(0x80000001), 0, UINT32_C(0x80000001)},
        {UINT32_C(0x80000001), 1, 2},
        {UINT32_C(0x80000001), 31, UINT32_C(0x80000000)},
        {UINT32_MAX, 32, 0},
        {UINT32_MAX, 64, 0},
        {UINT32_MAX, -1, 0},
        {UINT32_MAX, INT64_MIN, 0},
        {UINT32_MAX, INT64_MAX, 0},
    };
    static const struct word_shift_case rights[] = {
        {UINT32_C(0x80000001), 0, UINT32_C(0x80000001)},
        {UINT32_C(0x80000001), 1, UINT32_C(0x40000000)},
        {UINT32_C(0x80000001), 31, 1},
        {UINT32_MAX, 32, 0},
        {UINT32_MAX, 64, 0},
        {UINT32_MAX, -1, 0},
        {UINT32_MAX, INT64_MIN, 0},
        {UINT32_MAX, INT64_MAX, 0},
    };
    for (size_t index = 0; index < sizeof lefts / sizeof lefts[0]; index++) {
        assert(blorp_uint32_shift_left(lefts[index].value, lefts[index].count) == lefts[index].expected);
    }
    for (size_t index = 0; index < sizeof rights / sizeof rights[0]; index++) {
        assert(blorp_uint32_shift_right(rights[index].value, rights[index].count) == rights[index].expected);
    }
    assert(blorp_uint32_bit_and(UINT32_C(0xF0F01234), 0xFF) == 0x34);
    assert(blorp_uint32_bit_or(UINT32_C(0xF0F01234), 1) == UINT32_C(0xF0F01235));
    assert(blorp_uint32_bit_xor(UINT32_C(0xF0F01234), UINT32_MAX) == UINT32_C(0x0F0FEDCB));
    return 0;
}

int main(int argc, char **argv) {
    assert(argc == 2);
    const char *name = argv[1];
    if (strcmp(name, "int_add_subtract_multiply") == 0) {
        return int_add_subtract_multiply_wrap_at_both_ends();
    } else if (strcmp(name, "one_path") == 0) {
        return no_result_chooses_the_path_that_computes_it();
    } else if (strcmp(name, "int32_wrap") == 0) {
        return int32_wrap_keeps_the_low_32_bits();
    } else if (strcmp(name, "int32_add_subtract_multiply") == 0) {
        return int32_add_subtract_multiply_wrap_at_both_ends();
    } else if (strcmp(name, "int32_division") == 0) {
        return int32_division_and_remainder_are_defined_for_every_operand();
    } else if (strcmp(name, "uint8_shifts") == 0) {
        return uint8_shifts_give_zero_outside_the_byte();
    } else if (strcmp(name, "uint8_bits") == 0) {
        return uint8_and_or_xor_keep_the_byte();
    } else if (strcmp(name, "uint32_add_subtract_multiply") == 0) {
        return uint32_add_subtract_multiply_wrap_modulo_2_to_32();
    } else if (strcmp(name, "uint32_division") == 0) {
        return uint32_division_and_remainder_by_zero_give_zero();
    } else if (strcmp(name, "uint32_shifts") == 0) {
        return uint32_shifts_give_zero_outside_the_word();
    }
    return 1;
}
