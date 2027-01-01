/* Native probe of system.environment_variable, built with the unmodified
 * production fragments. Each case is one argument; a case that passes returns 0
 * and prints nothing.
 *
 * getenv in the included runtime text is renamed to a scripted wrapper, so a
 * case can deterministically test present ASCII/UTF-8, present empty value,
 * absent, invalid names (without calling getenv), invalid UTF-8 bytes, and
 * values exceeding maximum_capacity via blorp_system_environment_variable_within. */
#define _POSIX_C_SOURCE 200809L
#define _XOPEN_SOURCE 700
#define _DEFAULT_SOURCE
#ifdef __APPLE__
#define _DARWIN_C_SOURCE
#endif
#include <assert.h>
#ifdef NDEBUG
#error the cases keep their work inside assert, so NDEBUG would skip it
#endif
#include <errno.h>
#include <fcntl.h>
#include <limits.h>
#include <stdarg.h>
#include <stdatomic.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/types.h>
#include <sys/wait.h>
#include <unistd.h>
#if defined(__APPLE__) && defined(__has_include)
#if __has_include(<execinfo.h>) && __has_include(<mach-o/dyld.h>)
#include <execinfo.h>
#include <mach-o/dyld.h>
#endif
#elif defined(__linux__) && defined(__has_include)
#if __has_include(<execinfo.h>) && __has_include(<link.h>) && __has_include(<sys/auxv.h>)
#include <execinfo.h>
#include <link.h>
#include <sys/auxv.h>
#endif
#endif

static int scripted_active;
static const char *scripted_name;
static const char *scripted_value;
static int getenv_calls;

static char *scripted_getenv(const char *name) {
    if (!scripted_active) {
        return getenv(name);
    }
    getenv_calls++;
    if (scripted_name != NULL && strcmp(name, scripted_name) == 0) {
        return (char *)scripted_value;
    }
    return NULL;
}

#define getenv scripted_getenv
#include "fs_environment_variable_runtime.c"
#undef getenv

static int expect_failure(const char *name_bytes, int64_t name_length, int64_t expected_code, int expected_calls) {
    struct blorp_string *name = blorp_string_from_bytes(name_bytes, name_length);
    struct blorp_string *value = NULL;
    int64_t error = 0;
    getenv_calls = 0;
    scripted_active = 1;
    const uint8_t ok = blorp_system_environment_variable(name, &value, &error);
    scripted_active = 0;
    blorp_string_release(name);
    assert(ok == BLORP_FS_FAILED);
    assert(value == NULL);
    return error == expected_code && getenv_calls == expected_calls ? 0 : 1;
}

static int expect_success(const char *name_text, const char *expected_value) {
    scripted_name = name_text;
    scripted_value = expected_value;
    struct blorp_string *name = blorp_string_from_bytes(name_text, (int64_t)strlen(name_text));
    struct blorp_string *value = NULL;
    int64_t error = 0;
    getenv_calls = 0;
    scripted_active = 1;
    const uint8_t ok = blorp_system_environment_variable(name, &value, &error);
    scripted_active = 0;
    blorp_string_release(name);
    assert(ok == BLORP_FS_SUCCEEDED);
    assert(value != NULL && error == 0);
    const size_t expected_length = strlen(expected_value);
    const int same = value->length == (int64_t)expected_length
        && memcmp(value->bytes, expected_value, expected_length + 1) == 0;
    blorp_string_release(value);
    return same && getenv_calls == 1 ? 0 : 1;
}

static int case_too_large(void) {
    scripted_name = "BIG";
    scripted_value = "12345678";
    struct blorp_string *exact_name = blorp_string_from_bytes("BIG", 3);
    struct blorp_string *exact_value = NULL;
    int64_t exact_error = 0;
    getenv_calls = 0;
    scripted_active = 1;
    const uint8_t exact_ok = blorp_system_environment_variable_within(exact_name, &exact_value, &exact_error, 8);
    scripted_active = 0;
    blorp_string_release(exact_name);
    assert(exact_ok == BLORP_FS_SUCCEEDED);
    assert(exact_value != NULL && exact_error == 0);
    assert(exact_value->length == 8 && memcmp(exact_value->bytes, "12345678", 9) == 0);
    assert(getenv_calls == 1);
    blorp_string_release(exact_value);

    scripted_value = "123456789";
    struct blorp_string *name = blorp_string_from_bytes("BIG", 3);
    struct blorp_string *value = NULL;
    int64_t error = 0;
    getenv_calls = 0;
    scripted_active = 1;
    const uint8_t ok = blorp_system_environment_variable_within(name, &value, &error, 8);
    scripted_active = 0;
    blorp_string_release(name);
    assert(ok == BLORP_FS_FAILED);
    assert(value == NULL);
    return error == 4 && getenv_calls == 1 ? 0 : 1;
}

int main(int argc, char **argv) {
    blorp_memory_start();
    assert(argc >= 2);
    const char *case_name = argv[1];
    /* One allocation outside the cases so strict accounting always balances. */
    blorp_string_release(blorp_string_from_bytes(case_name, (int64_t)strlen(case_name)));
    int status = 2;
    if (strcmp(case_name, "present") == 0) status = expect_success("BLORP_MODE", "fast");
    if (strcmp(case_name, "non_ascii") == 0) status = expect_success("GREETING", "caf\303\251 \360\237\230\200");
    if (strcmp(case_name, "empty_value") == 0) status = expect_success("EMPTY", "");
    if (strcmp(case_name, "absent") == 0) status = expect_failure("MISSING", 7, 1, 1);
    if (strcmp(case_name, "empty_name") == 0) status = expect_failure("", 0, 2, 0);
    if (strcmp(case_name, "equals_in_name") == 0) status = expect_failure("A=B", 3, 2, 0);
    if (strcmp(case_name, "nul_in_name") == 0) status = expect_failure("A\0B", 3, 2, 0);
    if (strcmp(case_name, "invalid_utf8") == 0) {
        scripted_name = "BAD";
        scripted_value = "ok\xc0\x80";
        status = expect_failure("BAD", 3, 3, 1);
    }
    if (strcmp(case_name, "too_large") == 0) status = case_too_large();
    return blorp_memory_finish(status);
}
