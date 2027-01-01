/* Native probe of the Float32 helpers, built with the unmodified production
 * fragments (float32_runtime.c) under ASan and UBSan with no recovery. Each
 * case is one argument; a case that passes returns 0 and prints nothing. The
 * expected values are written as exact hexadecimal constants, not computed by
 * the helpers' own arithmetic. */
#include <assert.h>
#ifdef NDEBUG
#error the cases keep their work inside assert, so NDEBUG would skip it
#endif
#include <stdint.h>
#include <string.h>

#include "float32_runtime.c"

/* Equal bit for bit, so that a zero's sign and NaN count. */
static int same_float(float found, float expected) {
    if (isnan(expected)) {
        return isnan(found);
    }
    uint32_t found_bits = 0;
    uint32_t expected_bits = 0;
    memcpy(&found_bits, &found, sizeof found_bits);
    memcpy(&expected_bits, &expected, sizeof expected_bits);
    return found_bits == expected_bits;
}

struct narrow_case {
    double value;
    float expected;
};

/* 0x1.ffffffp127 is halfway between FLT_MAX and 2^128: from it up a value
 * rounds to an infinity, and below it to FLT_MAX. A cast of either end, of an
 * infinity or of NaN would be undefined in C without Annex F. */
static int narrowing_takes_the_ends_and_nan_itself(void) {
    const struct narrow_case cases[] = {
        {0x1.fffffep127, 0x1.fffffep127f},
        {-0x1.fffffep127, -0x1.fffffep127f},
        {0x1.fffffefffffffp127, 0x1.fffffep127f},
        {0x1.ffffff0000000p127, INFINITY},
        {-0x1.ffffff0000000p127, -INFINITY},
        {0x1p128, INFINITY},
        {DBL_MAX, INFINITY},
        {-DBL_MAX, -INFINITY},
        {INFINITY, INFINITY},
        {-INFINITY, -INFINITY},
        {NAN, NAN},
        {0.1, 0x1.99999ap-4f},
        {0x1p-150, 0.0f},
        {0x1.0000000000001p-150, 0x1p-149f},
        {-0x1p-150, -0.0f},
        {DBL_TRUE_MIN, 0.0f},
        {-0.0, -0.0f},
    };
    for (size_t index = 0; index < sizeof cases / sizeof cases[0]; index++) {
        assert(same_float(blorp_float_to_float32(cases[index].value), cases[index].expected));
    }
    return 0;
}

static int widening_is_exact(void) {
    assert(blorp_float32_to_float(0x1.fffffep127f) == 0x1.fffffep127);
    assert(blorp_float32_to_float(0x1p-149f) == 0x1p-149);
    assert(blorp_float32_to_float(0x1.99999ap-4f) == 0x1.99999ap-4);
    assert(blorp_float32_to_float(-INFINITY) == -INFINITY);
    assert(isnan(blorp_float32_to_float(NAN)));
    return 0;
}

struct int_case {
    int64_t value;
    float expected;
};

/* Every int64_t is within float's range, so the conversion rounds once. */
static int int_conversion_rounds_once_at_every_end(void) {
    const struct int_case cases[] = {
        {0, 0.0f},
        {16777216, 0x1p24f},
        {16777217, 0x1p24f},
        {16777219, 0x1.000004p24f},
        {-16777217, -0x1p24f},
        {INT64_MAX, 0x1p63f},
        {INT64_MIN, -0x1p63f},
    };
    for (size_t index = 0; index < sizeof cases / sizeof cases[0]; index++) {
        assert(same_float(blorp_int_to_float32(cases[index].value), cases[index].expected));
    }
    return 0;
}

/* A zero divisor gives positive zero, as Float's does, even for NaN and an
 * infinity; otherwise division and remainder are C's. */
static int zero_divisors_give_positive_zero(void) {
    assert(same_float(blorp_float32_divide(1.0f, 0.0f), 0.0f));
    assert(same_float(blorp_float32_divide(-1.0f, -0.0f), 0.0f));
    assert(same_float(blorp_float32_divide(NAN, 0.0f), 0.0f));
    assert(same_float(blorp_float32_remainder(INFINITY, 0.0f), 0.0f));
    assert(same_float(blorp_float32_remainder(-5.5f, 0.0f), 0.0f));
    assert(same_float(blorp_float32_divide(1.0f, 3.0f), 0x1.555556p-2f));
    assert(same_float(blorp_float32_remainder(5.5f, 2.0f), 1.5f));
    assert(isnan(blorp_float32_divide(NAN, 1.0f)));
    return 0;
}

/* Each operation rounds to binary32: 2^24 + 1 is not a binary32. */
static int arithmetic_rounds_to_binary32(void) {
    assert(same_float(blorp_float32_add(0x1p24f, 1.0f), 0x1p24f));
    assert(same_float(blorp_float32_add(0x1p24f, 2.0f), 0x1.000002p24f));
    assert(same_float(blorp_float32_subtract(1.0f, 0x1p-25f), 1.0f));
    assert(same_float(blorp_float32_multiply(0x1.fffffep127f, 2.0f), INFINITY));
    assert(same_float(blorp_float32_multiply(0x1p-149f, 0.5f), 0.0f));
    return 0;
}

/* A Float's bits are the int64_t with the same two's complement bits. Each
 * pattern comes back unchanged, so a NaN keeps its sign and payload, quiet or
 * signalling. */
static int float_bits_round_trip_exactly(void) {
    const int64_t patterns[] = {
        0,
        INT64_MIN,
        INT64_C(4607182418800017408),
        INT64_C(-4610560118520545280),
        1,
        INT64_C(9218868437227405312),
        INT64_C(9221120237041090561),
        INT64_C(9218868437227405313),
        INT64_C(-2251799813685248),
        -1,
    };
    for (size_t index = 0; index < sizeof patterns / sizeof patterns[0]; index++) {
        assert(blorp_float_to_bits(blorp_float_from_bits(patterns[index])) == patterns[index]);
    }
    assert(blorp_float_to_bits(0.0) == 0);
    assert(blorp_float_to_bits(-0.0) == INT64_MIN);
    assert(blorp_float_to_bits(1.0) == INT64_C(4607182418800017408));
    assert(blorp_float_to_bits(-2.5) == INT64_C(-4610560118520545280));
    assert(blorp_float_to_bits(0x1p-1074) == 1);
    assert(blorp_float_to_bits(INFINITY) == INT64_C(9218868437227405312));
    assert(blorp_float_from_bits(INT64_C(4607182418800017408)) == 1.0);
    assert(blorp_float_from_bits(1) == 0x1p-1074);
    assert(isnan(blorp_float_from_bits(-1)));
    return 0;
}

/* A Float32's bits read as an int32_t, so a negative value gives a negative
 * Int; back from an Int, only its low 32 bits count. */
static int float32_bits_sign_extend_and_take_the_low_bits(void) {
    assert(blorp_float32_to_bits(1.0f) == 1065353216);
    assert(blorp_float32_to_bits(-0.0f) == INT32_MIN);
    assert(blorp_float32_to_bits(-2.5f) == -1071644672);
    assert(blorp_float32_to_bits(0x1p-149f) == 1);
    assert(blorp_float32_to_bits(INFINITY) == 2139095040);
    assert(same_float(blorp_float32_from_bits(1065353216), 1.0f));
    assert(same_float(blorp_float32_from_bits(-1082130432), -1.0f));
    assert(same_float(blorp_float32_from_bits(INT64_C(4294967296) + 1065353216), 1.0f));
    assert(same_float(blorp_float32_from_bits(INT64_MIN), 0.0f));
    assert(same_float(blorp_float32_from_bits(INT64_C(2147483648)), -0.0f));
    const int64_t patterns[] = {0, INT32_MIN, 1, 2143289345, 2139095041, -4194304, -1};
    for (size_t index = 0; index < sizeof patterns / sizeof patterns[0]; index++) {
        assert(blorp_float32_to_bits(blorp_float32_from_bits(patterns[index])) == patterns[index]);
    }
    return 0;
}

/* A NaN sign always counts as positive, even for a negative NaN bit pattern. */
static int copy_sign_treats_nan_sign_as_positive(void) {
    const float pos_nan = blorp_float32_from_bits(2143289345);
    const float neg_nan = blorp_float32_from_bits(-4194304);
    assert(same_float(blorp_float32_copy_sign(3.5f, -1.0f), -3.5f));
    assert(same_float(blorp_float32_copy_sign(-3.5f, 1.0f), 3.5f));
    assert(same_float(blorp_float32_copy_sign(0.0f, -1.0f), -0.0f));
    assert(same_float(blorp_float32_copy_sign(-0.0f, 1.0f), 0.0f));
    assert(same_float(blorp_float32_copy_sign(1.0f, -0.0f), -1.0f));
    assert(same_float(blorp_float32_copy_sign(-1.0f, 0.0f), 1.0f));
    assert(same_float(blorp_float32_copy_sign(-3.5f, pos_nan), 3.5f));
    assert(same_float(blorp_float32_copy_sign(-3.5f, neg_nan), 3.5f));
    assert(same_float(blorp_float32_copy_sign(-0.0f, neg_nan), 0.0f));
    assert(same_float(blorp_float32_copy_sign(-INFINITY, neg_nan), INFINITY));
    assert(isnan(blorp_float32_copy_sign(pos_nan, -1.0f)));
    return 0;
}

/* Saturates at INT64_MAX/INT64_MIN and maps NaN to 0 without float-cast-overflow UB. */
static int to_int_saturates_and_handles_nan(void) {
    const float neg_nan = blorp_float32_from_bits(-4194304);
    assert(blorp_float32_to_int(0.0f) == 0);
    assert(blorp_float32_to_int(-0.0f) == 0);
    assert(blorp_float32_to_int(1.9f) == 1);
    assert(blorp_float32_to_int(-1.9f) == -1);
    assert(blorp_float32_to_int(0x1.fffffep62f) == INT64_C(9223371487098961920));
    assert(blorp_float32_to_int(0x1p63f) == INT64_MAX);
    assert(blorp_float32_to_int(INFINITY) == INT64_MAX);
    assert(blorp_float32_to_int(FLT_MAX) == INT64_MAX);
    assert(blorp_float32_to_int(-0x1p63f) == INT64_MIN);
    assert(blorp_float32_to_int(-0x1.000002p63f) == INT64_MIN);
    assert(blorp_float32_to_int(-INFINITY) == INT64_MIN);
    assert(blorp_float32_to_int(-FLT_MAX) == INT64_MIN);
    assert(blorp_float32_to_int(NAN) == 0);
    assert(blorp_float32_to_int(neg_nan) == 0);
    return 0;
}

int main(int argc, char **argv) {
    assert(argc == 2);
    const char *name = argv[1];
    if (strcmp(name, "narrowing") == 0) {
        return narrowing_takes_the_ends_and_nan_itself();
    } else if (strcmp(name, "widening") == 0) {
        return widening_is_exact();
    } else if (strcmp(name, "int_conversion") == 0) {
        return int_conversion_rounds_once_at_every_end();
    } else if (strcmp(name, "zero_divisors") == 0) {
        return zero_divisors_give_positive_zero();
    } else if (strcmp(name, "arithmetic") == 0) {
        return arithmetic_rounds_to_binary32();
    } else if (strcmp(name, "float_bits") == 0) {
        return float_bits_round_trip_exactly();
    } else if (strcmp(name, "float32_bits") == 0) {
        return float32_bits_sign_extend_and_take_the_low_bits();
    } else if (strcmp(name, "copy_sign") == 0) {
        return copy_sign_treats_nan_sign_as_positive();
    } else if (strcmp(name, "to_int") == 0) {
        return to_int_saturates_and_handles_nan();
    }
    return 1;
}
