/* Deterministic failure-injection tests for the POSIX VFS copy-up path.
 * The production implementation is included with only its POSIX I/O calls
 * redirected to test wrappers. No SDL or game files are required. */
#include <ctype.h>
#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <stdarg.h>
#include <string.h>
#include <strings.h>
#include <sys/stat.h>
#include <sys/types.h>
#include <unistd.h>

static uint64_t fail_read_after = UINT64_MAX;
static uint64_t fail_write_after = UINT64_MAX;
static size_t max_write_size;
static bool fail_fsync;
static int fail_close_call = -1;
static uint64_t read_total;
static uint64_t write_total;
static unsigned close_calls;
static bool io_started;

static ssize_t injected_read(int fd, void *buffer, size_t count)
{
    io_started = true;
    if (read_total >= fail_read_after) {
        errno = EIO;
        return -1;
    }
    if (fail_read_after != UINT64_MAX) {
        uint64_t remaining = fail_read_after - read_total;
        if (count > remaining)
            count = (size_t)remaining;
    }
    ssize_t n = read(fd, buffer, count);
    if (n > 0)
        read_total += (uint64_t)n;
    return n;
}

static ssize_t injected_write(int fd, const void *buffer, size_t count)
{
    if (write_total >= fail_write_after) {
        errno = ENOSPC;
        return -1;
    }
    if (fail_write_after != UINT64_MAX) {
        uint64_t remaining = fail_write_after - write_total;
        if (count > remaining)
            count = (size_t)remaining;
    }
    if (max_write_size && count > max_write_size)
        count = max_write_size;
    ssize_t n = write(fd, buffer, count);
    if (n > 0)
        write_total += (uint64_t)n;
    return n;
}

static int injected_fsync(int fd)
{
    if (fail_fsync) {
        errno = EIO;
        return -1;
    }
    return fsync(fd);
}

static int injected_close(int fd)
{
    bool inject = io_started && (int)close_calls++ == fail_close_call;
    int result = close(fd);
    if (result)
        return result;
    if (inject) {
        errno = EIO;
        return -1;
    }
    return 0;
}

#define read injected_read
#define write injected_write
#define fsync injected_fsync
#define close injected_close

#define S4R_RT_H
#define GUEST_ROOT "C:\\Settlers4"
typedef enum { VFS_OPEN_READ, VFS_OPEN_UPDATE, VFS_OPEN_WRITE, VFS_OPEN_NEW } VfsOpenMode;
typedef struct { bool is_dir; uint64_t size; int64_t mtime; } VfsInfo;
typedef struct {
    const char *game_dir;
    const char *user_dir;
} Options;
Options opt;

void rt_log(const char *fmt, ...)
{
    (void)fmt;
}

/* Compile exactly the production path with deterministic syscall wrappers. */
#include "../runtime/vfs.c"

#undef read
#undef write
#undef fsync
#undef close

static void check(bool condition, const char *message)
{
    if (!condition) {
        fprintf(stderr, "FAIL: %s\n", message);
        exit(1);
    }
}

static void reset_injection(void)
{
    fail_read_after = UINT64_MAX;
    fail_write_after = UINT64_MAX;
    max_write_size = 0;
    fail_fsync = false;
    fail_close_call = -1;
    read_total = 0;
    write_total = 0;
    close_calls = 0;
    io_started = false;
}

static void write_bytes(const char *path, const void *bytes, size_t size)
{
    FILE *file = fopen(path, "wb");
    check(file != NULL, "open source fixture");
    check(fwrite(bytes, 1, size, file) == size, "write complete source fixture");
    check(fclose(file) == 0, "close source fixture");
}

static void expect_bytes(const char *path, const void *expected, size_t size)
{
    unsigned char *actual = malloc(size ? size : 1);
    check(actual != NULL, "allocate verification buffer");
    FILE *file = fopen(path, "rb");
    check(file != NULL, "open copied fixture");
    size_t got = fread(actual, 1, size, file);
    check(!ferror(file), "read copied fixture");
    check(fclose(file) == 0, "close copied fixture");
    check(got == size && !memcmp(actual, expected, size),
          "copied bytes match source after short writes");
    free(actual);
}

static size_t directory_entries(const char *path)
{
    DIR *dir = opendir(path);
    check(dir != NULL, "open user directory");
    size_t count = 0;
    for (struct dirent *entry; (entry = readdir(dir));)
        if (strcmp(entry->d_name, ".") && strcmp(entry->d_name, ".."))
            count++;
    check(closedir(dir) == 0, "close user directory");
    return count;
}

static void expect_failed_copy(const char *guest, const char *destination,
                               const char *message)
{
    size_t before = directory_entries(opt.user_dir);
    check(!vfs_copy_up(guest), message);
    reset_injection();
    check(access(destination, F_OK) != 0 && errno == ENOENT,
          "failed copy-up does not publish a partial destination");
    check(directory_entries(opt.user_dir) == before,
          "failed copy-up removes its temporary file");
}

int main(void)
{
    char root[] = "/tmp/resettlered4-vfs-copy-up-faults.XXXXXX";
    check(mkdtemp(root) != NULL, "create temporary test root");

    char game[512], user[512];
    snprintf(game, sizeof game, "%s/game", root);
    snprintf(user, sizeof user, "%s/user", root);
    check(mkdir(game, 0700) == 0, "create game directory");
    check(mkdir(user, 0700) == 0, "create user directory");
    opt.game_dir = game;
    opt.user_dir = user;

    const size_t payload_size = 150123;
    unsigned char *payload = malloc(payload_size);
    check(payload != NULL, "allocate copy-up payload");
    for (size_t i = 0; i < payload_size; i++)
        payload[i] = (unsigned char)((i * 37u + 11u) & 0xffu);

    char source[512], destination[512], guest[600];

    /* A short successful write must be retried until the whole file is copied. */
    snprintf(source, sizeof source, "%s/short-write.dat", game);
    snprintf(destination, sizeof destination, "%s/short-write.dat", user);
    write_bytes(source, payload, payload_size);
    snprintf(guest, sizeof guest, "%s\\short-write.dat", GUEST_ROOT);
    reset_injection();
    max_write_size = 13;
    check(vfs_copy_up(guest), "copy-up succeeds when the host returns short writes");
    reset_injection();
    expect_bytes(destination, payload, payload_size);
    check(unlink(source) == 0, "remove short-write source");
    check(unlink(destination) == 0, "remove short-write destination");

    /* Simulate a disk-full condition after a partial destination write. */
    snprintf(source, sizeof source, "%s/write-failure.dat", game);
    snprintf(destination, sizeof destination, "%s/write-failure.dat", user);
    write_bytes(source, payload, payload_size);
    snprintf(guest, sizeof guest, "%s\\write-failure.dat", GUEST_ROOT);
    reset_injection();
    fail_write_after = 32768;
    expect_failed_copy(guest, destination, "copy-up propagates a disk-full write failure");
    check(unlink(source) == 0, "remove write-failure source");

    /* Simulate an input read error after data has already reached the temp file. */
    snprintf(source, sizeof source, "%s/read-failure.dat", game);
    snprintf(destination, sizeof destination, "%s/read-failure.dat", user);
    write_bytes(source, payload, payload_size);
    snprintf(guest, sizeof guest, "%s\\read-failure.dat", GUEST_ROOT);
    reset_injection();
    fail_read_after = 32768;
    expect_failed_copy(guest, destination, "copy-up propagates a source read failure");
    check(unlink(source) == 0, "remove read-failure source");

    /* The completed temporary file must not be published if fsync fails. */
    snprintf(source, sizeof source, "%s/fsync-failure.dat", game);
    snprintf(destination, sizeof destination, "%s/fsync-failure.dat", user);
    write_bytes(source, payload, payload_size);
    snprintf(guest, sizeof guest, "%s\\fsync-failure.dat", GUEST_ROOT);
    reset_injection();
    fail_fsync = true;
    expect_failed_copy(guest, destination, "copy-up propagates fsync failure");
    check(unlink(source) == 0, "remove fsync-failure source");

    /* close() can report delayed write errors even after all writes succeeded. */
    snprintf(source, sizeof source, "%s/close-failure.dat", game);
    snprintf(destination, sizeof destination, "%s/close-failure.dat", user);
    write_bytes(source, payload, payload_size);
    snprintf(guest, sizeof guest, "%s\\close-failure.dat", GUEST_ROOT);
    reset_injection();
    fail_close_call = 1; /* close(in) is call 0, close(out) is call 1 */
    expect_failed_copy(guest, destination, "copy-up propagates output close failure");
    check(unlink(source) == 0, "remove close-failure source");

    free(payload);
    check(rmdir(user) == 0, "remove user directory");
    check(rmdir(game) == 0, "remove game directory");
    check(rmdir(root) == 0, "remove temporary test root");
    puts("PASS: VFS copy-up fault-injection tests");
    return 0;
}
