/* Native probe of the clock natives, built with the
 * unmodified production fragments. Each case is one argument, after which comes a
 * directory the case does not use; a case that passes returns 0 and prints nothing
 * on standard output. Each case is its own process and takes the clock's origin with
 * blorp_clock_start, as a program's main does, when it wants one.
 *
 * clock_gettime and nanosleep are renamed around the included runtime,
 * so a case can make the next call fail with an injected errno, script the
 * readings clock_gettime returns, or have nanosleep record its request and
 * return without sleeping; otherwise each wrapper passes the call through. */
#define _POSIX_C_SOURCE 200809L
#define _XOPEN_SOURCE 700
#ifdef __APPLE__
#define _DARWIN_C_SOURCE
#endif
#include <assert.h>
#ifdef NDEBUG
#error the cases keep their work inside assert, so NDEBUG would skip it
#endif
#include <errno.h>
#include <signal.h>
#include <stdio.h>
#include <string.h>
#include <sys/time.h>
#include <time.h>
#include <unistd.h>

/* The errno the next call of each wrapped function fails with, or 0 to pass it through. */
static int clock_failure = 0;
static int sleep_failure = 0;
static int sleep_calls = 0;

/* The readings clock_gettime returns next, in order, while any remain. */
enum { SCRIPTED_READINGS_CAPACITY = 4 };
static struct timespec scripted_readings[SCRIPTED_READINGS_CAPACITY];
static int scripted_reading_count = 0;
static int scripted_reading_next = 0;

/* When set, nanosleep records its request in last_sleep_request and returns at once. */
static int sleep_is_pretended = 0;
static struct timespec last_sleep_request;

static int probe_clock_gettime(clockid_t clock, struct timespec *now);
static int probe_nanosleep(const struct timespec *request, struct timespec *remaining);
#define clock_gettime probe_clock_gettime
#define nanosleep probe_nanosleep
#include "clock_runtime.c"
#undef clock_gettime
#undef nanosleep

static int probe_clock_gettime(clockid_t clock, struct timespec *now) {
    if (clock_failure != 0) {
        errno = clock_failure;
        return -1;
    }
    if (scripted_reading_next < scripted_reading_count) {
        *now = scripted_readings[scripted_reading_next++];
        return 0;
    }
    return clock_gettime(clock, now);
}

static int probe_nanosleep(const struct timespec *request, struct timespec *remaining) {
    sleep_calls++;
    if (sleep_failure != 0) {
        errno = sleep_failure;
        return -1;
    }
    if (sleep_is_pretended) {
        last_sleep_request = *request;
        return 0;
    }
    return nanosleep(request, remaining);
}

enum { NANOSECONDS_PER_MILLISECOND = 1000000 };

static int64_t elapsed(void) {
    int64_t nanoseconds = -1;
    int64_t error = 0;
    assert(blorp_clock_elapsed(&nanoseconds, &error) == BLORP_FS_SUCCEEDED);
    assert(nanoseconds >= 0);
    return nanoseconds;
}

static void sleep_for(int64_t nanoseconds) {
    int64_t error = 0;
    assert(blorp_clock_sleep(nanoseconds, &error) == BLORP_FS_SUCCEEDED);
}

/* Readings only grow. */
static int elapsed_starts_near_zero(void) {
    blorp_clock_start();
    int64_t previous = elapsed();
    for (int i = 0; i < 10000; i++) {
        const int64_t now = elapsed();
        assert(now >= previous);
        previous = now;
    }
    return 0;
}

/* Time that passes before the first reading counts, which a first-reading
 * origin would lose. */
static int elapsed_counts_from_the_start(void) {
    blorp_clock_start();
    sleep_for(20 * NANOSECONDS_PER_MILLISECOND);
    assert(elapsed() >= 20 * NANOSECONDS_PER_MILLISECOND);
    return 0;
}

static int sleep_lasts_its_duration(void) {
    const int64_t start = elapsed();
    sleep_for(20 * NANOSECONDS_PER_MILLISECOND);
    assert(elapsed() - start >= 20 * NANOSECONDS_PER_MILLISECOND);
    return 0;
}

/* Seconds and a fraction split into the timespec's two fields, and the largest
 * count does not overflow the split. */
static int sleep_of_a_second_and_more(void) {
    sleep_is_pretended = 1;
    sleep_for(1000 * NANOSECONDS_PER_MILLISECOND + 5 * NANOSECONDS_PER_MILLISECOND);
    assert(last_sleep_request.tv_sec == 1 && last_sleep_request.tv_nsec == 5 * NANOSECONDS_PER_MILLISECOND);
    sleep_for(INT64_MAX);
    assert(last_sleep_request.tv_sec == 9223372036 && last_sleep_request.tv_nsec == 854775807);
    return 0;
}

static int sleep_of_zero_or_less_returns_at_once(void) {
    sleep_for(0);
    sleep_for(-5);
    sleep_for(INT64_MIN);
    assert(sleep_calls == 0);
    return 0;
}

static void on_alarm(int number) {
    (void)number;
}

/* An alarm every 5 ms interrupts the 60 ms sleep, installed without SA_RESTART so
 * nanosleep returns EINTR; each time the sleep resumes for what remains. */
static int sleep_resumes_after_a_signal(void) {
    struct sigaction action;
    memset(&action, 0, sizeof action);
    action.sa_handler = on_alarm;
    assert(sigemptyset(&action.sa_mask) == 0);
    assert(sigaction(SIGALRM, &action, NULL) == 0);
    const int64_t start = elapsed();
    const struct itimerval often = {{0, 5000}, {0, 5000}};
    assert(setitimer(ITIMER_REAL, &often, NULL) == 0);
    sleep_for(60 * NANOSECONDS_PER_MILLISECOND);
    const struct itimerval never = {{0, 0}, {0, 0}};
    assert(setitimer(ITIMER_REAL, &never, NULL) == 0);
    assert(elapsed() - start >= 60 * NANOSECONDS_PER_MILLISECOND);
    assert(sleep_calls > 1);
    return 0;
}

/* The origin is {0, 0} and the next reading is the one given. */
static int64_t elapsed_after_origin_zero_at(time_t seconds, long nanoseconds) {
    scripted_readings[0] = (struct timespec){0, 0};
    scripted_readings[1] = (struct timespec){seconds, nanoseconds};
    scripted_reading_count = 2;
    blorp_clock_start();
    return elapsed();
}

/* A reading past INT64_MAX nanoseconds, about 292 years, saturates. */
static int elapsed_saturates_at_int64_max(void) {
    assert(elapsed_after_origin_zero_at(9223372036, 0) == INT64_MAX);
    return 0;
}

/* The last whole second below the saturation point still counts exactly. */
static int elapsed_is_exact_below_the_saturation_point(void) {
    assert(elapsed_after_origin_zero_at(9223372034, 999999999) == INT64_C(9223372034999999999));
    return 0;
}

static int clock_failure_is_the_errno_negated(void) {
    int64_t nanoseconds = 0;
    int64_t error = 0;
    clock_failure = EINVAL;
    blorp_clock_start();
    assert(blorp_clock_elapsed(&nanoseconds, &error) == BLORP_FS_FAILED);
    assert(error == -(int64_t)EINVAL);
    /* The origin was not taken, so every later reading fails the same way. */
    clock_failure = 0;
    error = 0;
    assert(blorp_clock_elapsed(&nanoseconds, &error) == BLORP_FS_FAILED);
    assert(error == -(int64_t)EINVAL);
    return 0;
}

static int clock_failure_after_the_origin_is_the_errno_negated(void) {
    blorp_clock_start();
    int64_t nanoseconds = 0;
    int64_t error = 0;
    clock_failure = EFAULT;
    assert(blorp_clock_elapsed(&nanoseconds, &error) == BLORP_FS_FAILED);
    assert(error == -(int64_t)EFAULT);
    return 0;
}

static int sleep_failure_is_the_errno_negated(void) {
    int64_t error = 0;
    sleep_failure = EINVAL;
    assert(blorp_clock_sleep(NANOSECONDS_PER_MILLISECOND, &error) == BLORP_FS_FAILED);
    assert(error == -(int64_t)EINVAL);
    assert(sleep_calls == 1);
    return 0;
}

int main(int argc, char **argv) {
    assert(argc == 3);
    blorp_memory_start();
    const char *name = argv[1];
    int failed = 1;
    if (strcmp(name, "elapsed_starts_near_zero") == 0) {
        failed = elapsed_starts_near_zero();
    } else if (strcmp(name, "elapsed_counts_from_the_start") == 0) {
        failed = elapsed_counts_from_the_start();
    } else if (strcmp(name, "elapsed_saturates_at_int64_max") == 0) {
        failed = elapsed_saturates_at_int64_max();
    } else if (strcmp(name, "elapsed_is_exact_below_the_saturation_point") == 0) {
        failed = elapsed_is_exact_below_the_saturation_point();
    } else if (strcmp(name, "sleep_lasts_its_duration") == 0) {
        failed = sleep_lasts_its_duration();
    } else if (strcmp(name, "sleep_of_a_second_and_more") == 0) {
        failed = sleep_of_a_second_and_more();
    } else if (strcmp(name, "sleep_of_zero_or_less_returns_at_once") == 0) {
        failed = sleep_of_zero_or_less_returns_at_once();
    } else if (strcmp(name, "sleep_resumes_after_a_signal") == 0) {
        failed = sleep_resumes_after_a_signal();
    } else if (strcmp(name, "clock_failure_is_the_errno_negated") == 0) {
        failed = clock_failure_is_the_errno_negated();
    } else if (strcmp(name, "clock_failure_after_the_origin_is_the_errno_negated") == 0) {
        failed = clock_failure_after_the_origin_is_the_errno_negated();
    } else if (strcmp(name, "sleep_failure_is_the_errno_negated") == 0) {
        failed = sleep_failure_is_the_errno_negated();
    }
    return blorp_memory_finish(failed);
}
