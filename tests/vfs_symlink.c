/* Regression tests for POSIX VFS symlink confinement. */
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

#include "../runtime/vfs.c"

static void check(bool ok, const char *message)
{
    if (!ok) {
        fprintf(stderr, "FAIL: %s\n", message);
        exit(1);
    }
}

static void write_text(const char *path, const char *text)
{
    FILE *f = fopen(path, "wb");
    check(f != NULL, "open fixture for writing");
    size_t n = strlen(text);
    check(fwrite(text, 1, n, f) == n, "write fixture");
    check(fclose(f) == 0, "close fixture");
}

static void expect_text(const char *path, const char *expected)
{
    char actual[128] = {0};
    FILE *f = fopen(path, "rb");
    check(f != NULL, "open protected target");
    size_t n = fread(actual, 1, sizeof actual - 1, f);
    check(!ferror(f), "read protected target");
    check(fclose(f) == 0, "close protected target");
    check(n == strlen(expected) && !memcmp(actual, expected, n),
          "protected target contents remain unchanged");
}

static bool has_name(char **names, size_t count, const char *name)
{
    for (size_t i = 0; i < count; i++)
        if (!strcasecmp(names[i], name))
            return true;
    return false;
}

static void free_names(char **names, size_t count)
{
    for (size_t i = 0; i < count; i++)
        free(names[i]);
    free(names);
}

int main(void)
{
    char root[] = "/tmp/resettlered4-vfs-symlink.XXXXXX";
    check(mkdtemp(root) != NULL, "create temporary test root");
    char game[512], user[512], outside[512], target[512];
    char link_parent[512], link_leaf[512], game_parent[512], game_leaf[512];
    char new_outside[512], safe_dir[512], safe_file[512], copy_source[512], copy_dest[512];
    char hard_target[512], hard_user[512];

    snprintf(game, sizeof game, "%s/game", root);
    snprintf(user, sizeof user, "%s/user", root);
    snprintf(outside, sizeof outside, "%s/outside", root);
    snprintf(game_parent, sizeof game_parent, "%s/parent", game);
    check(mkdir(game, 0700) == 0, "create game directory");
    check(mkdir(user, 0700) == 0, "create user directory");
    check(mkdir(outside, 0700) == 0, "create external directory");
    check(mkdir(game_parent, 0700) == 0, "create game fallback directory");

    snprintf(target, sizeof target, "%s/victim.txt", outside);
    snprintf(link_parent, sizeof link_parent, "%s/parent", user);
    snprintf(link_leaf, sizeof link_leaf, "%s/leaf.txt", user);
    snprintf(game_leaf, sizeof game_leaf, "%s/leaf.txt", game_parent);
    snprintf(new_outside, sizeof new_outside, "%s/created", outside);
    snprintf(safe_dir, sizeof safe_dir, "%s/safe/nested", user);
    snprintf(safe_file, sizeof safe_file, "%s/file.txt", safe_dir);
    snprintf(copy_source, sizeof copy_source, "%s/copy.dat", game);
    snprintf(copy_dest, sizeof copy_dest, "%s/copy.dat", user);
    snprintf(hard_target, sizeof hard_target, "%s/hard-target.txt", outside);
    snprintf(hard_user, sizeof hard_user, "%s/hardlink.txt", user);

    write_text(target, "outside must remain unchanged");
    write_text(hard_target, "hardlink target remains unchanged");
    check(link(hard_target, hard_user) == 0, "create hardlink into user data");
    write_text(game_leaf, "game-layer fallback must not occur");
    check(symlink(outside, link_parent) == 0, "create parent-directory symlink");
    check(symlink(target, link_leaf) == 0, "create leaf symlink");
    char root_link[512];
    snprintf(root_link, sizeof root_link, "%s/root-link", user);
    check(symlink(target, root_link) == 0, "create root-level symlink");

    opt.game_dir = game;
    opt.user_dir = user;

    check(vfs_open("C:\\Settlers4\\parent\\leaf.txt", VFS_OPEN_READ) < 0,
          "read must reject a symlinked parent instead of falling back to game data");
    check(vfs_open("C:\\Settlers4\\leaf.txt", VFS_OPEN_READ) < 0,
          "read must reject a symlink leaf");
    VfsInfo info;
    check(!vfs_info("C:\\Settlers4\\leaf.txt", &info),
          "metadata lookup must reject a symlink leaf");
    check(vfs_open("C:\\Settlers4\\leaf.txt", VFS_OPEN_WRITE) < 0,
          "truncate/create must reject a symlink leaf");
    check(!vfs_copy_up("C:\\Settlers4\\parent\\new-copy.txt"),
          "copy-up must reject a symlinked parent");
    check(!vfs_mkdir("C:\\Settlers4\\parent\\created"),
          "mkdir must reject a symlinked parent");
    check(access(new_outside, F_OK) != 0 && errno == ENOENT,
          "mkdir must not create directories outside the user root");
    check(!vfs_delete("C:\\Settlers4\\leaf.txt"),
          "delete must not operate on a symlink target");
    check(vfs_open("C:\\Settlers4\\hardlink.txt", VFS_OPEN_READ) < 0,
          "read must reject a hardlink to an inode outside user data");
    check(vfs_open("C:\\Settlers4\\hardlink.txt", VFS_OPEN_WRITE) < 0,
          "write must reject a hardlink to an inode outside user data");
    check(!vfs_info("C:\\Settlers4\\hardlink.txt", &info),
          "metadata lookup must reject hardlinked user files");
    check(!vfs_delete("C:\\Settlers4\\hardlink.txt"),
          "delete must reject a hardlink to an external inode");
    expect_text(target, "outside must remain unchanged");
    expect_text(hard_target, "hardlink target remains unchanged");

    int fd = vfs_open("C:\\Settlers4\\safe\\nested\\file.txt", VFS_OPEN_WRITE);
    check(fd >= 0, "normal writes create missing directories safely");
    FILE *f = fdopen(fd, "wb");
    check(f != NULL, "wrap safe file descriptor");
    check(fwrite("inside", 1, 6, f) == 6, "write inside user root");
    check(fclose(f) == 0, "close safe file");
    check(access(safe_file, F_OK) == 0, "safe file exists in user layer");
    check(vfs_info("C:\\Settlers4\\safe\\nested\\file.txt", &info) &&
          !info.is_dir && info.size == 6,
          "safe metadata lookup reports the created file");

    write_text(copy_source, "copy-up source");
    check(vfs_copy_up("C:\\Settlers4\\copy.dat"),
          "copy-up succeeds for a normal file");
    expect_text(copy_dest, "copy-up source");

    char **names = NULL, guest_dir[600];
    size_t count = vfs_find("C:\\Settlers4\\*.*", &names, guest_dir, sizeof guest_dir);
    check(has_name(names, count, "parent") &&
          !has_name(names, count, "leaf.txt") &&
          !has_name(names, count, "root-link") &&
          !has_name(names, count, "hardlink.txt"),
          "directory enumeration excludes user links but retains the game-layer entry");
    free_names(names, count);

    char **linked_names = NULL, linked_dir[600];
    size_t linked_count = vfs_find("C:\\Settlers4\\parent\\*.*",
                                   &linked_names, linked_dir, sizeof linked_dir);
    check(!has_name(linked_names, linked_count, "leaf.txt"),
          "enumeration below a rejected user symlink does not fall back to game data");
    free_names(linked_names, linked_count);

    check(vfs_delete("C:\\Settlers4\\safe\\nested\\file.txt"),
          "delete removes a normal user-layer file");
    check(unlink(target) == 0, "remove protected target");
    check(unlink(hard_user) == 0, "remove hardlink from user data");
    check(unlink(hard_target) == 0, "remove hardlink target");
    check(unlink(link_parent) == 0, "remove parent symlink");
    check(unlink(link_leaf) == 0, "remove leaf symlink");
    check(unlink(root_link) == 0, "remove root-level symlink");
    check(unlink(safe_file) != 0, "deleted safe file is absent");
    check(rmdir(safe_dir) == 0, "remove nested safe directory");
    char safe_parent[512];
    snprintf(safe_parent, sizeof safe_parent, "%s/safe", user);
    check(rmdir(safe_parent) == 0, "remove safe directory");
    check(unlink(copy_source) == 0, "remove copy-up source");
    check(unlink(copy_dest) == 0, "remove copy-up destination");
    check(unlink(game_leaf) == 0, "remove game fixture");
    check(rmdir(game_parent) == 0, "remove game subdirectory");
    check(rmdir(outside) == 0, "remove external directory");
    check(rmdir(user) == 0, "remove user directory");
    check(rmdir(game) == 0, "remove game directory");
    check(rmdir(root) == 0, "remove temporary test root");
    puts("PASS: VFS symlink confinement tests");
    return 0;
}
