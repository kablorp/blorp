/* Native probe of fs.append_text and fs.append_bytes, built with the unmodified
 * production fragments and the List[UInt8] layout. Each case is one argument,
 * after which comes a directory the case may write in; a case that passes
 * returns 0 and prints nothing.
 *
 * stat, open, write, close and the flush calls are renamed in the included runtime
 * text to wrappers that pass through, or inject the next failure a case asks
 * for. An append makes no flush, which the wrappers count. */
#define _POSIX_C_SOURCE 200809L
#define _XOPEN_SOURCE 700
#ifdef __APPLE__
#define _DARWIN_C_SOURCE /* before any header, or F_BARRIERFSYNC stays hidden */
#endif
#include <assert.h>
#ifdef NDEBUG
#error the cases keep their work inside assert, so NDEBUG would skip it
#endif
/* Every header whose declarations the renaming macros would rewrite. */
#include <errno.h>
#include <fcntl.h>
#include <sys/select.h>
#include <stdarg.h>
#include <stdio.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

static int probe_open(const char *path, int flags, ...);
static int probe_close(int descriptor);
static ssize_t probe_write(int descriptor, const void *bytes, size_t count);
static int probe_fsync(int descriptor);
static int probe_stat(const char *path, struct stat *status);
/* Function-like, so struct stat keeps its name. */
#define stat(path, status) probe_stat(path, status)
#define open probe_open
#define close probe_close
#define write probe_write
#define fsync probe_fsync
#ifdef __APPLE__
static int probe_fcntl(int descriptor, int command, ...);
#define fcntl probe_fcntl
#endif
#include "fs_append_runtime.c"
#undef stat
#undef open
#undef close
#undef write
#undef fsync
#ifdef __APPLE__
#undef fcntl
#endif

typedef struct blorp_l_0_b *bytes_list;

/* The errno the next such call fails with, once, or 0. */
static int stat_failure, open_failure, write_failure, close_failure;
/* How many writes still pass only half of their request through. */
static int short_writes;
static int opens, closes, flushes;

static int take(int *failure) {
    const int error = *failure;
    *failure = 0;
    return error;
}

static int probe_stat(const char *path, struct stat *status) {
    const int injected = take(&stat_failure);
    if (injected != 0) {
        errno = injected;
        return -1;
    }
    return stat(path, status);
}

static int probe_open(const char *path, int flags, ...) {
    int mode = 0;
    if ((flags & O_CREAT) != 0) {
        va_list arguments;
        va_start(arguments, flags);
        mode = va_arg(arguments, int);
        va_end(arguments);
    }
    const int injected = take(&open_failure);
    if (injected != 0) {
        errno = injected;
        return -1;
    }
    const int result = open(path, flags, mode);
    if (result >= 0) opens++;
    return result;
}

static int probe_close(int descriptor) {
    closes++;
    const int injected = take(&close_failure);
    const int result = close(descriptor);
    if (injected != 0) {
        errno = injected;
        return -1;
    }
    return result;
}

static ssize_t probe_write(int descriptor, const void *bytes, size_t count) {
    const int injected = take(&write_failure);
    if (injected != 0) {
        errno = injected;
        return -1;
    }
    if (short_writes > 0 && count > 1) {
        short_writes--;
        count /= 2;
    }
    return write(descriptor, bytes, count);
}

static int probe_fsync(int descriptor) {
    flushes++;
    return fsync(descriptor);
}

#ifdef __APPLE__
static int probe_fcntl(int descriptor, int command, ...) {
    assert(command == F_BARRIERFSYNC);
    flushes++;
    return fcntl(descriptor, F_BARRIERFSYNC);
}
#endif

static struct blorp_string *text_of(const char *bytes, size_t length) {
    return blorp_string_from_bytes(bytes, (int64_t)length);
}

static char *path_in(const char *directory, const char *name) {
    static char paths[4][4096];
    static int next = 0;
    char *path = paths[next++ % 4];
    const int written = snprintf(path, sizeof paths[0], "%s/%s", directory, name);
    assert(written > 0 && (size_t)written < sizeof paths[0]);
    return path;
}

/* The code of appending `text` to `path`: 0 for success. */
static int64_t append(const char *path, const char *text) {
    struct blorp_string *name = text_of(path, strlen(path));
    struct blorp_string *contents = text_of(text, strlen(text));
    int64_t error = 0;
    const uint8_t succeeded = blorp_fs_append_text(name, contents, &error);
    assert((succeeded == BLORP_FS_SUCCEEDED) == (error == 0));
    blorp_string_release(contents);
    blorp_string_release(name);
    return error;
}

static void expect_contents(const char *path, const void *expected, size_t length) {
    char found[256];
    FILE *file = fopen(path, "rb");
    assert(file != NULL);
    const size_t read = fread(found, 1, sizeof found, file);
    assert(fclose(file) == 0);
    assert(read == length && memcmp(found, expected, length) == 0);
}

static struct stat status_of(const char *path) {
    struct stat status;
    assert(lstat(path, &status) == 0);
    return status;
}

static int absent(const char *path) {
    struct stat status;
    return lstat(path, &status) < 0 && errno == ENOENT;
}

static void appends(const char *directory) {
    const char *empty = path_in(directory, "append_empty");
    assert(append(empty, "") == 0);
    assert(S_ISREG(status_of(empty).st_mode) && status_of(empty).st_size == 0);
    opens = closes = 0;

    const char *path = path_in(directory, "append_log");
    (void)umask(027);
    assert(append(path, "one\n") == 0);
    const struct stat created = status_of(path);
    assert((created.st_mode & 07777) == 0640);
    assert(chmod(path, 0604) == 0);
    const char *linked = path_in(directory, "append_hard_link");
    assert(link(path, linked) == 0);
    assert(append(path, "two\n") == 0);
    assert(append(path, "") == 0);
    const struct stat after = status_of(path);
    assert(after.st_ino == created.st_ino && (after.st_mode & 07777) == 0604);
    expect_contents(linked, "one\ntwo\n", 8);
    assert(opens == 3 && closes == 3 && flushes == 0);
}

static void bytes(const char *directory) {
    static const unsigned char payload[] = {0x00, 0xff, 'H', 'i', 0x00, 0x80};
    const char *path = path_in(directory, "append_bytes.bin");
    struct blorp_string *name = text_of(path, strlen(path));
    bytes_list data = blorp_memory_allocate(sizeof *data + sizeof payload);
    assert(data != NULL);
    atomic_init(&data->references, 1);
    data->length = (int64_t)sizeof payload;
    data->capacity = sizeof payload;
    memcpy(data->values, payload, sizeof payload);
    int64_t error = 0;
    assert(blorp_fs_append_bytes(name, data, &error) == BLORP_FS_SUCCEEDED);
    data->length = 0;
    assert(blorp_fs_append_bytes(name, data, &error) == BLORP_FS_SUCCEEDED);
    expect_contents(path, payload, sizeof payload);
    blorp_list_drop_0_b(data);
    blorp_string_release(name);
}

static void symlinks(const char *directory) {
    const char *target = path_in(directory, "append_target");
    const char *followed = path_in(directory, "append_followed");
    assert(append(target, "a") == 0);
    assert(symlink(target, followed) == 0);
    assert(append(followed, "b") == 0);
    assert(S_ISLNK(status_of(followed).st_mode));
    expect_contents(target, "ab", 2);

    const char *nowhere = path_in(directory, "append_nowhere");
    const char *dangling = path_in(directory, "append_dangling");
    assert(symlink(nowhere, dangling) == 0);
    assert(append(dangling, "x") == BLORP_FS_NOT_FOUND);
    assert(absent(nowhere) && S_ISLNK(status_of(dangling).st_mode));
}

/* A reader waiting on the FIFO for its first writer sees neither data nor end
 * of input. A writer that opened and closed would leave it the latter. */
static void assert_waiting_reader_is_undisturbed(const char *fifo) {
    const int reader = open(fifo, O_RDONLY | O_NONBLOCK);
    assert(reader >= 0);
    assert(append(fifo, "x") == BLORP_FS_NOT_A_REGULAR_FILE);
    /* select, because macOS's poll misses a FIFO writer's close. */
    fd_set ready;
    FD_ZERO(&ready);
    FD_SET(reader, &ready);
    struct timeval none = {0, 0};
    const int selected = select(reader + 1, &ready, NULL, NULL, &none);
    assert(selected >= 0);
    if (selected > 0) {
        char byte;
        assert(read(reader, &byte, 1) < 0 && errno == EAGAIN);
    }
    assert(close(reader) == 0);
}

static void entry_kinds(const char *directory) {
    assert(append(directory, "x") == BLORP_FS_IS_A_DIRECTORY);
    const char *fifo = path_in(directory, "append_fifo");
    assert(mkfifo(fifo, 0600) == 0);
    /* Refused without an open, with a reader or without one. */
    const int opens_before = opens;
    assert(append(fifo, "x") == BLORP_FS_NOT_A_REGULAR_FILE);
    assert_waiting_reader_is_undisturbed(fifo);
    assert(opens == opens_before);
    assert(append("/dev/null", "x") == BLORP_FS_NOT_A_REGULAR_FILE);

    assert(append(path_in(directory, "append_slashed/"), "x") == BLORP_FS_NOT_FOUND);
    assert(absent(path_in(directory, "append_slashed")));
    const char *file = path_in(directory, "append_file");
    assert(append(file, "kept") == 0);
    assert(append(path_in(directory, "append_file/"), "x") == BLORP_FS_NOT_A_DIRECTORY);
    assert(append(path_in(directory, "append_file/child"), "x") == BLORP_FS_NOT_A_DIRECTORY);
    assert(append(path_in(directory, "append_missing/child"), "x") == BLORP_FS_NOT_FOUND);
    expect_contents(file, "kept", 4);
    assert(append("", "x") == BLORP_FS_NOT_FOUND);

    struct blorp_string *with_nul = text_of("a\0b", 3);
    int64_t error = 0;
    assert(blorp_fs_append_text(with_nul, with_nul, &error) == BLORP_FS_FAILED);
    assert(error == BLORP_FS_PATH_CONTAINS_NUL);
    blorp_string_release(with_nul);
    assert(opens == closes);
}

/* The stat finds nothing and the exclusive create finds an entry, as when
 * another process makes one between the two: a shared log is appended to, and a
 * FIFO is refused by the fstat of what was opened. */
static void created_meanwhile(const char *directory) {
    const char *path = path_in(directory, "append_shared_log");
    assert(append(path, "theirs\n") == 0);
    stat_failure = ENOENT;
    assert(append(path, "ours\n") == 0);
    expect_contents(path, "theirs\nours\n", 12);

    const char *fifo = path_in(directory, "append_swapped_fifo");
    assert(mkfifo(fifo, 0600) == 0);
    const int reader = open(fifo, O_RDONLY | O_NONBLOCK);
    assert(reader >= 0);
    stat_failure = ENOENT;
    assert(append(fifo, "x") == BLORP_FS_NOT_A_REGULAR_FILE);
    char byte;
    assert(read(reader, &byte, 1) == 0);
    assert(close(reader) == 0);
    assert(opens == closes);
}

static void failures(const char *directory) {
    const char *path = path_in(directory, "append_failures");
    short_writes = 3;
    assert(append(path, "0123456789") == 0);
    open_failure = EINTR;
    write_failure = EINTR;
    assert(append(path, "a") == 0);
    expect_contents(path, "0123456789a", 11);

    write_failure = ENOSPC;
    assert(append(path, "b") == BLORP_FS_NO_SPACE);
    close_failure = EDQUOT;
    assert(append(path, "") == BLORP_FS_NO_SPACE);
    assert(opens == closes && flushes == 0);
}

static void permission_kinds(const char *directory) {
    const char *path = path_in(directory, "append_read_only");
    assert(append(path, "kept") == 0);
    assert(chmod(path, 0400) == 0);
    assert(append(path, "x") == BLORP_FS_PERMISSION_DENIED);
    expect_contents(path, "kept", 4);
    const char *folder = path_in(directory, "append_locked");
    assert(mkdir(folder, 0500) == 0);
    assert(append(path_in(directory, "append_locked/new"), "x") == BLORP_FS_PERMISSION_DENIED);
    assert(chmod(folder, 0700) == 0);
}

int main(int argc, char **argv) {
    assert(argc == 3);
    blorp_memory_start();
    const char *name = argv[1];
    /* The work directory is shared by the cases, so each uses names of its own. */
    if (strcmp(name, "append") == 0) {
        appends(argv[2]);
    } else if (strcmp(name, "bytes") == 0) {
        bytes(argv[2]);
    } else if (strcmp(name, "symlinks") == 0) {
        symlinks(argv[2]);
    } else if (strcmp(name, "entry_kinds") == 0) {
        entry_kinds(argv[2]);
    } else if (strcmp(name, "created_meanwhile") == 0) {
        created_meanwhile(argv[2]);
    } else if (strcmp(name, "failures") == 0) {
        failures(argv[2]);
    } else if (strcmp(name, "permission_kinds") == 0) {
        permission_kinds(argv[2]);
    } else {
        return blorp_memory_finish(1);
    }
    return blorp_memory_finish(0);
}
