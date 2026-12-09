/* Standalone tests for the VFS copy-up path. No SDL or game files required. */
#define S4R_RT_H
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <stdarg.h>
#include <string.h>
#include <errno.h>
#include <dirent.h>
#include <strings.h>
#include <sys/stat.h>
#include <unistd.h>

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

/* Compile the production implementation into this isolated test translation unit. */
#include "../runtime/vfs.c"

static void check(bool condition, const char *message)
{
    if (!condition) {
        fprintf(stderr, "FAIL: %s\n", message);
        exit(1);
    }
}

static void write_bytes(const char *path, const void *bytes, size_t size)
{
    FILE *f = fopen(path, "wb");
    check(f != NULL, "open file for writing");
    check(fwrite(bytes, 1, size, f) == size, "write complete file");
    check(fclose(f) == 0, "close written file");
}

static void expect_bytes(const char *path, const void *expected, size_t size)
{
    unsigned char actual[128];
    check(size <= sizeof actual, "test payload fits buffer");
    FILE *f = fopen(path, "rb");
    check(f != NULL, "open copied file");
    size_t got = fread(actual, 1, sizeof actual, f);
    check(!ferror(f), "read copied file");
    check(fclose(f) == 0, "close copied file");
    check(got == size && memcmp(actual, expected, size) == 0,
          "copied bytes match source");
}

static size_t directory_entries(const char *path)
{
    DIR *dir = opendir(path);
    check(dir != NULL, "open user directory");
    size_t count = 0;
    for (struct dirent *entry; (entry = readdir(dir));)
        if (strcmp(entry->d_name, ".") && strcmp(entry->d_name, ".."))
            count++;
    closedir(dir);
    return count;
}

int main(void)
{
    char root[] = "/tmp/resettlered4-vfs-copy-up.XXXXXX";
    check(mkdtemp(root) != NULL, "create temporary test root");

    char game[512], user[512], source[512], destination[512], missing[512], bad_source[512];
    snprintf(game, sizeof game, "%s/game", root);
    snprintf(user, sizeof user, "%s/user", root);
    snprintf(source, sizeof source, "%s/legacy.dat", game);
    snprintf(destination, sizeof destination, "%s/legacy.dat", user);
    snprintf(missing, sizeof missing, "%s/new.dat", user);
    snprintf(bad_source, sizeof bad_source, "%s/unreadable-entry", game);
    check(mkdir(game, 0700) == 0, "create game directory");
    check(mkdir(user, 0700) == 0, "create user directory");

    opt.game_dir = game;
    opt.user_dir = user;

    static const unsigned char original[] = {0, 1, 2, 0x7f, 0x80, 0xfe, 0xff};
    write_bytes(source, original, sizeof original);

    check(vfs_copy_up("C:\\Settlers4\\legacy.dat"),
          "copy-up an existing game file");
    expect_bytes(destination, original, sizeof original);

    static const char edited[] = "user changes must win";
    write_bytes(destination, edited, sizeof edited - 1);
    check(vfs_copy_up("C:\\Settlers4\\legacy.dat"),
          "copy-up preserves an existing user file");
    FILE *edited_file = fopen(destination, "rb");
    check(edited_file != NULL, "reopen user override");
    char actual[64] = {0};
    size_t edited_size = fread(actual, 1, sizeof actual, edited_file);
    check(!ferror(edited_file), "read user override");
    check(fclose(edited_file) == 0, "close user override");
    check(edited_size == sizeof edited - 1 &&
          memcmp(actual, edited, sizeof edited - 1) == 0,
          "existing user override is not overwritten");

    check(vfs_copy_up("C:\\Settlers4\\new.dat"),
          "a new guest file can be created without a source copy");
    check(access(missing, F_OK) != 0 && errno == ENOENT,
          "missing game file does not create an empty copy");

    char failed_destination[512];
    snprintf(failed_destination, sizeof failed_destination, "%s/unreadable-entry", user);
    check(mkdir(bad_source, 0700) == 0, "create directory used as invalid file source");
    check(!vfs_copy_up("C:\\Settlers4\\unreadable-entry"),
          "copy-up fails when the source cannot be read as a file");
    check(access(failed_destination, F_OK) != 0 && errno == ENOENT,
          "failed copy-up leaves no partial destination");
    check(directory_entries(user) == 1,
          "failed copy-up removes its temporary file");

    const char exclusive_guest[] = "C:\\Settlers4\\exclusive.dat";
    char exclusive_path[512];
    snprintf(exclusive_path, sizeof exclusive_path, "%s/exclusive.dat", user);
    int exclusive_fd = vfs_open(exclusive_guest, VFS_OPEN_NEW);
    check(exclusive_fd >= 0, "exclusive create succeeds for a new file");
    static const char exclusive_bytes[] = "first writer wins";
    check(write(exclusive_fd, exclusive_bytes, sizeof exclusive_bytes - 1) ==
          (ssize_t)(sizeof exclusive_bytes - 1), "write exclusive file");
    check(close(exclusive_fd) == 0, "close exclusive file");
    check(vfs_open(exclusive_guest, VFS_OPEN_NEW) < 0,
          "exclusive create does not overwrite an existing file");
    expect_bytes(exclusive_path, exclusive_bytes, sizeof exclusive_bytes - 1);

    /* A headless invocation may omit --user-dir; immutable game data stays readable. */
    opt.user_dir = NULL;
    int game_fd = vfs_open("C:\\Settlers4\\legacy.dat", VFS_OPEN_READ);
    check(game_fd >= 0, "read-only game data remains available without a user directory");
    unsigned char game_bytes[sizeof original];
    check(read(game_fd, game_bytes, sizeof game_bytes) == (ssize_t)sizeof game_bytes,
          "read the complete game-layer fixture without a user directory");
    check(close(game_fd) == 0, "close game-layer descriptor");
    check(memcmp(game_bytes, original, sizeof original) == 0,
          "without a user directory, reads fall back to the game layer");
    VfsInfo game_info;
    check(vfs_info("C:\\Settlers4\\legacy.dat", &game_info) &&
          !game_info.is_dir && game_info.size == sizeof original,
          "metadata also falls back to the game layer without a user directory");
    opt.user_dir = user;

    check(unlink(source) == 0, "remove game fixture");
    check(unlink(destination) == 0, "remove user fixture");
    check(unlink(exclusive_path) == 0, "remove exclusive-create fixture");
    check(rmdir(bad_source) == 0, "remove invalid-source fixture");
    check(rmdir(game) == 0, "remove game directory");
    check(rmdir(user) == 0, "remove user directory");
    check(rmdir(root) == 0, "remove temporary test root");

    puts("PASS: VFS copy-up tests");
    return 0;
}
