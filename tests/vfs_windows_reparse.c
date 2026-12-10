/* Windows VFS reparse-point confinement regression tests.
 * Standalone: no game installation or SDL runtime is required. */
#ifndef _WIN32_WINNT
#define _WIN32_WINNT 0x0601
#endif
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <winioctl.h>
#include <io.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <wchar.h>

#define S4R_VFS_TESTING 1
#define S4R_RT_H
#define GUEST_ROOT "C:\\Settlers4"

typedef enum {
    VFS_OPEN_READ, VFS_OPEN_UPDATE, VFS_OPEN_WRITE, VFS_OPEN_NEW
} VfsOpenMode;
typedef struct {
    bool is_dir;
    uint64_t size;
    int64_t mtime;
} VfsInfo;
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

void vfs_test_shutdown(void);

#define SYMBOLIC_LINK_FLAG_DIRECTORY 0x1
#define SYMBOLIC_LINK_FLAG_ALLOW_UNPRIVILEGED_CREATE 0x2

typedef BOOLEAN (WINAPI *CreateSymbolicLinkWFn)(LPCWSTR, LPCWSTR, DWORD);

static void check(bool condition, const char *message)
{
    if (!condition) {
        fprintf(stderr, "FAIL: %s (GetLastError=%lu, errno=%d)\n",
                message, (unsigned long)GetLastError(), errno);
        exit(1);
    }
}

static void join_path(WCHAR *out, size_t capacity,
                      const WCHAR *directory, const WCHAR *name)
{
    size_t a = wcslen(directory), b = wcslen(name);
    check(a + b + 2 <= capacity, "path buffer capacity");
    memcpy(out, directory, a * sizeof(WCHAR));
    out[a] = L'\\';
    memcpy(out + a + 1, name, (b + 1) * sizeof(WCHAR));
}

static void path_utf8(const WCHAR *wide, char *out, size_t capacity)
{
    check(capacity <= INT_MAX, "UTF-8 output capacity");
    int n = WideCharToMultiByte(CP_UTF8, WC_ERR_INVALID_CHARS, wide, -1,
                                out, (int)capacity, NULL, NULL);
    check(n > 0, "convert test path to UTF-8");
}

static void make_directory(const WCHAR *path)
{
    check(CreateDirectoryW(path, NULL) != 0, "create fixture directory");
}

static void write_file(const WCHAR *path, const char *text)
{
    HANDLE file = CreateFileW(path, GENERIC_WRITE, FILE_SHARE_READ | FILE_SHARE_WRITE,
                              NULL, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, NULL);
    check(file != INVALID_HANDLE_VALUE, "open fixture for writing");
    DWORD length = (DWORD)strlen(text), written = 0;
    check(WriteFile(file, text, length, &written, NULL) && written == length,
          "write complete fixture");
    check(CloseHandle(file) != 0, "close fixture after writing");
}

static bool file_equals(const WCHAR *path, const char *expected)
{
    HANDLE file = CreateFileW(path, GENERIC_READ,
                              FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
                              NULL, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, NULL);
    if (file == INVALID_HANDLE_VALUE)
        return false;
    char actual[512] = {0};
    DWORD got = 0;
    bool ok = ReadFile(file, actual, sizeof actual - 1, &got, NULL) != 0;
    CloseHandle(file);
    return ok && got == strlen(expected) && !memcmp(actual, expected, got);
}

static bool exists(const WCHAR *path)
{
    DWORD attributes = GetFileAttributesW(path);
    return attributes != INVALID_FILE_ATTRIBUTES;
}

static void expect_absent(const WCHAR *path, const char *message)
{
    check(!exists(path), message);
}

static void expect_vfs_open_rejected(const char *guest, const char *message)
{
    int fd = vfs_open(guest, VFS_OPEN_READ);
    if (fd >= 0)
        _close(fd);
    check(fd < 0, message);
}

static void expect_vfs_write_rejected(const char *guest, const char *message)
{
    int fd = vfs_open(guest, VFS_OPEN_WRITE);
    if (fd >= 0)
        _close(fd);
    check(fd < 0, message);
}

static bool has_name(char **names, size_t count, const char *name)
{
    for (size_t i = 0; i < count; i++)
        if (!_stricmp(names[i], name))
            return true;
    return false;
}

static void free_names(char **names, size_t count)
{
    for (size_t i = 0; i < count; i++)
        free(names[i]);
    free(names);
}

typedef struct {
    DWORD ReparseTag;
    WORD ReparseDataLength;
    WORD Reserved;
    WORD SubstituteNameOffset;
    WORD SubstituteNameLength;
    WORD PrintNameOffset;
    WORD PrintNameLength;
    WCHAR PathBuffer[1];
} MountPointBuffer;

static bool apply_junction(HANDLE handle, const WCHAR *target)
{
    WCHAR substitute[32760];
    int written = _snwprintf(substitute, sizeof substitute / sizeof *substitute,
                             L"\\??\\%ls", target);
    if (written < 0 || (size_t)written >= sizeof substitute / sizeof *substitute)
        return false;

    size_t sub_bytes = wcslen(substitute) * sizeof(WCHAR);
    size_t print_bytes = wcslen(target) * sizeof(WCHAR);
    size_t path_bytes = sub_bytes + sizeof(WCHAR) + print_bytes + sizeof(WCHAR);
    size_t data_bytes = 8 + path_bytes;
    size_t total_bytes = offsetof(MountPointBuffer, PathBuffer) + path_bytes;
    if (data_bytes > USHRT_MAX || total_bytes > MAXDWORD)
        return false;

    MountPointBuffer *buffer = calloc(1, total_bytes);
    if (!buffer)
        return false;
    buffer->ReparseTag = IO_REPARSE_TAG_MOUNT_POINT;
    buffer->ReparseDataLength = (WORD)data_bytes;
    buffer->SubstituteNameOffset = 0;
    buffer->SubstituteNameLength = (WORD)sub_bytes;
    buffer->PrintNameOffset = (WORD)(sub_bytes + sizeof(WCHAR));
    buffer->PrintNameLength = (WORD)print_bytes;

    BYTE *path = (BYTE *)buffer->PathBuffer;
    memcpy(path, substitute, sub_bytes + sizeof(WCHAR));
    memcpy(path + sub_bytes + sizeof(WCHAR), target, print_bytes + sizeof(WCHAR));

    DWORD returned = 0;
    DWORD input_bytes = (DWORD)(8 + data_bytes);
    bool ok = DeviceIoControl(handle, FSCTL_SET_REPARSE_POINT, buffer,
                              input_bytes, NULL, 0, &returned, NULL) != 0;
    free(buffer);
    return ok;
}

static bool create_junction(const WCHAR *junction, const WCHAR *target)
{
    if (!CreateDirectoryW(junction, NULL))
        return false;
    HANDLE handle = CreateFileW(junction, GENERIC_WRITE, 0, NULL, OPEN_EXISTING,
                                FILE_FLAG_BACKUP_SEMANTICS |
                                    FILE_FLAG_OPEN_REPARSE_POINT,
                                NULL);
    if (handle == INVALID_HANDLE_VALUE) {
        RemoveDirectoryW(junction);
        return false;
    }

    bool ok = apply_junction(handle, target);
    CloseHandle(handle);
    if (!ok)
        RemoveDirectoryW(junction);
    return ok;
}

static bool try_set_junction(const WCHAR *junction, const WCHAR *target)
{
    HANDLE handle = CreateFileW(junction, GENERIC_WRITE, 0, NULL, OPEN_EXISTING,
                                FILE_FLAG_BACKUP_SEMANTICS |
                                    FILE_FLAG_OPEN_REPARSE_POINT,
                                NULL);
    if (handle == INVALID_HANDLE_VALUE)
        return false;
    bool ok = apply_junction(handle, target);
    CloseHandle(handle);
    return ok;
}

static void remove_file_if_present(const WCHAR *path)
{
    if (exists(path))
        DeleteFileW(path);
}

static void remove_directory_if_present(const WCHAR *path)
{
    if (exists(path))
        RemoveDirectoryW(path);
}

static DWORD WINAPI initialize_vfs_nt(void *context)
{
    (void)context;
    return win_nt_init() ? 0 : 1;
}

static void test_concurrent_nt_init(void)
{
    HANDLE threads[8];
    for (size_t i = 0; i < sizeof threads / sizeof *threads; i++) {
        threads[i] = CreateThread(NULL, 0, initialize_vfs_nt, NULL, 0, NULL);
        check(threads[i] != NULL, "start concurrent NT initializer");
    }
    DWORD result = WaitForMultipleObjects(
        (DWORD)(sizeof threads / sizeof *threads), threads, TRUE, 10000);
    check(result == WAIT_OBJECT_0, "concurrent NT initialization completes");
    for (size_t i = 0; i < sizeof threads / sizeof *threads; i++) {
        DWORD code = 1;
        check(GetExitCodeThread(threads[i], &code) != 0 && code == 0,
              "concurrent NT initialization resolves NtCreateFile");
        CloseHandle(threads[i]);
    }
}

int main(void)
{
    test_concurrent_nt_init();
    WCHAR temp_path[MAX_PATH], temp_file[MAX_PATH], root[MAX_PATH];
    WCHAR game[MAX_PATH], user[MAX_PATH], outside[MAX_PATH], root_junction[MAX_PATH];
    WCHAR game_root_file[MAX_PATH];
    WCHAR victim[MAX_PATH], secret[MAX_PATH], hard_target[MAX_PATH], hardlink[MAX_PATH];
    WCHAR file_link[MAX_PATH], hidden_link[MAX_PATH], dir_link[MAX_PATH], hidden_dir[MAX_PATH];
    WCHAR junction[MAX_PATH], game_link_file[MAX_PATH], game_dir[MAX_PATH];
    WCHAR game_dir_victim[MAX_PATH], game_junction[MAX_PATH], game_junction_victim[MAX_PATH];
    WCHAR safe_dir[MAX_PATH], safe_file[MAX_PATH], normal_file[MAX_PATH], ansi_file[MAX_PATH];
    WCHAR copy_source[MAX_PATH], copy_destination[MAX_PATH], created_outside[MAX_PATH];
    WCHAR created_dir_outside[MAX_PATH], pinned_dir[MAX_PATH], moved_pinned[MAX_PATH];

    DWORD temp_length = GetTempPathW(MAX_PATH, temp_path);
    check(temp_length && temp_length < MAX_PATH, "get temporary directory");
    check(GetTempFileNameW(temp_path, L"s4v", 0, temp_file) != 0,
          "create unique temporary name");
    check(DeleteFileW(temp_file) != 0, "remove temporary file placeholder");
    make_directory(temp_file);
    wcscpy(root, temp_file);

    join_path(game, MAX_PATH, root, L"game");
    join_path(user, MAX_PATH, root, L"user");
    join_path(outside, MAX_PATH, root, L"outside");
    join_path(root_junction, MAX_PATH, root, L"user-root-junction");
    join_path(game_root_file, MAX_PATH, game, L"root-check.txt");
    make_directory(game);
    make_directory(user);
    make_directory(outside);

    join_path(victim, MAX_PATH, outside, L"victim.txt");
    join_path(secret, MAX_PATH, outside, L"secret-only-outside.txt");
    join_path(hard_target, MAX_PATH, outside, L"hard-target.txt");
    join_path(hardlink, MAX_PATH, user, L"hardlink.txt");
    join_path(file_link, MAX_PATH, user, L"file-link.txt");
    join_path(hidden_link, MAX_PATH, user, L"hidden-link.txt");
    join_path(dir_link, MAX_PATH, user, L"dir-link");
    join_path(hidden_dir, MAX_PATH, user, L"hidden-dir");
    join_path(junction, MAX_PATH, user, L"junction");
    join_path(game_link_file, MAX_PATH, game, L"file-link.txt");
    join_path(game_dir, MAX_PATH, game, L"dir-link");
    join_path(game_dir_victim, MAX_PATH, game_dir, L"victim.txt");
    join_path(game_junction, MAX_PATH, game, L"junction");
    join_path(game_junction_victim, MAX_PATH, game_junction, L"victim.txt");
    join_path(safe_dir, MAX_PATH, user, L"safe");
    join_path(safe_file, MAX_PATH, safe_dir, L"nested-file.txt");
    join_path(normal_file, MAX_PATH, user, L"normal.txt");
    join_path(ansi_file, MAX_PATH, user, L"caf\u00e9.txt");
    join_path(copy_source, MAX_PATH, game, L"copy-source.txt");
    join_path(copy_destination, MAX_PATH, user, L"copy-source.txt");
    join_path(created_outside, MAX_PATH, outside, L"created.txt");
    join_path(created_dir_outside, MAX_PATH, outside, L"created-dir");
    join_path(pinned_dir, MAX_PATH, user, L"pinned");
    join_path(moved_pinned, MAX_PATH, outside, L"moved-pinned");

    write_file(victim, "outside victim must not change");
    write_file(secret, "outside-only secret");
    write_file(hard_target, "hardlink target must not change");
    write_file(game_link_file, "game fallback for file-link");
    write_file(game_root_file, "root reparse must not fall back");
    make_directory(game_dir);
    write_file(game_dir_victim, "game fallback through dir-link");
    make_directory(game_junction);
    write_file(game_junction_victim, "game fallback through junction");
    write_file(copy_source, "copy-up from game layer");

    char game_utf8[1024], user_utf8[1024];
    path_utf8(game, game_utf8, sizeof game_utf8);
    path_utf8(user, user_utf8, sizeof user_utf8);
    opt.game_dir = game_utf8;
    opt.user_dir = user_utf8;

    /* The configured root is a separate host-trust boundary. Reject a root
     * that is itself a reparse point before caching any user-data handle. */
    check(create_junction(root_junction, outside),
          "create root reparse-point fixture");
    char root_junction_utf8[1024];
    path_utf8(root_junction, root_junction_utf8, sizeof root_junction_utf8);
    opt.user_dir = root_junction_utf8;
    expect_vfs_open_rejected("C:\\Settlers4\\root-check.txt",
                             "configured user root reparse point is rejected");
    VfsInfo root_info;
    check(!vfs_info("C:\\Settlers4\\root-check.txt", &root_info),
          "metadata does not fall back through a reparse-point root");
    check(!vfs_mkdir("C:\\Settlers4\\should-not-exist"),
          "mkdir rejects a reparse-point user root");
    opt.user_dir = user_utf8;

    check(CreateHardLinkW(hardlink, hard_target, NULL) != 0,
          "create external hard-link fixture");

    HMODULE kernel = GetModuleHandleW(L"kernel32.dll");
    CreateSymbolicLinkWFn create_symbolic_link = kernel
        ? (CreateSymbolicLinkWFn)GetProcAddress(kernel, "CreateSymbolicLinkW") : NULL;
    bool file_symlink = false, directory_symlink = false, hidden_file_symlink = false,
         hidden_directory_symlink = false;
    DWORD symlink_error = ERROR_CALL_NOT_IMPLEMENTED;
    if (create_symbolic_link) {
        file_symlink = create_symbolic_link(file_link, victim,
            SYMBOLIC_LINK_FLAG_ALLOW_UNPRIVILEGED_CREATE) != 0;
        if (!file_symlink) {
            symlink_error = GetLastError();
            file_symlink = create_symbolic_link(file_link, victim, 0) != 0;
        }
        directory_symlink = create_symbolic_link(dir_link, outside,
            SYMBOLIC_LINK_FLAG_DIRECTORY | SYMBOLIC_LINK_FLAG_ALLOW_UNPRIVILEGED_CREATE) != 0;
        if (!directory_symlink) {
            symlink_error = GetLastError();
            directory_symlink = create_symbolic_link(dir_link, outside,
                                                       SYMBOLIC_LINK_FLAG_DIRECTORY) != 0;
        }
        hidden_file_symlink = create_symbolic_link(hidden_link, secret,
            SYMBOLIC_LINK_FLAG_ALLOW_UNPRIVILEGED_CREATE) != 0;
        if (!hidden_file_symlink)
            hidden_file_symlink = create_symbolic_link(hidden_link, secret, 0) != 0;
        hidden_directory_symlink = create_symbolic_link(hidden_dir, outside,
            SYMBOLIC_LINK_FLAG_DIRECTORY |
                SYMBOLIC_LINK_FLAG_ALLOW_UNPRIVILEGED_CREATE) != 0;
        if (!hidden_directory_symlink)
            hidden_directory_symlink = create_symbolic_link(hidden_dir, outside,
                                                              SYMBOLIC_LINK_FLAG_DIRECTORY) != 0;
    }

    /* Junction creation is mandatory: unlike symlink fixtures, it is not skipped. */
    check(create_junction(junction, outside),
          "create NTFS junction fixture (junction coverage is mandatory)");

    if (file_symlink) {
        expect_vfs_open_rejected("C:\\Settlers4\\file-link.txt",
                                 "file symlink is rejected, not read through");
        VfsInfo info;
        check(!vfs_info("C:\\Settlers4\\file-link.txt", &info),
              "metadata lookup rejects file symlink");
        expect_vfs_write_rejected("C:\\Settlers4\\file-link.txt",
                                  "write does not truncate a symlink target");
        check(!vfs_delete("C:\\Settlers4\\file-link.txt"),
              "delete rejects file symlink");
        check(!vfs_copy_up("C:\\Settlers4\\file-link.txt"),
              "copy-up rejects file symlink");
        check(file_equals(victim, "outside victim must not change"),
              "file symlink target content is unchanged");
    } else {
        printf("SKIP: file symlink fixture unavailable (error=%lu)\n",
               (unsigned long)symlink_error);
    }

    if (directory_symlink) {
        expect_vfs_open_rejected("C:\\Settlers4\\dir-link\\victim.txt",
                                 "directory symlink parent is rejected, not traversed");
        expect_vfs_write_rejected("C:\\Settlers4\\dir-link\\created.txt",
                                  "write through directory symlink is rejected");
        check(!vfs_mkdir("C:\\Settlers4\\dir-link\\created-dir"),
              "mkdir through directory symlink is rejected");
        check(!vfs_delete("C:\\Settlers4\\dir-link\\victim.txt"),
              "delete through directory symlink is rejected");
        check(!vfs_copy_up("C:\\Settlers4\\dir-link\\victim.txt"),
              "copy-up through directory symlink is rejected");
        expect_absent(created_outside,
                      "directory symlink write did not create an outside file");
        expect_absent(created_dir_outside,
                      "directory symlink mkdir did not create an outside directory");
    } else {
        printf("SKIP: directory symlink fixture unavailable (error=%lu)\n",
               (unsigned long)symlink_error);
    }

    expect_vfs_open_rejected("C:\\Settlers4\\junction\\victim.txt",
                             "junction traversal is rejected and does not use game fallback");
    expect_vfs_write_rejected("C:\\Settlers4\\junction\\created.txt",
                              "write through junction is rejected");
    check(!vfs_mkdir("C:\\Settlers4\\junction\\created-dir"),
          "mkdir through junction is rejected");
    check(!vfs_delete("C:\\Settlers4\\junction\\victim.txt"),
          "delete through junction is rejected");
    check(!vfs_copy_up("C:\\Settlers4\\junction\\victim.txt"),
          "copy-up through junction is rejected");
    expect_absent(created_outside, "junction write did not create outside file");
    expect_absent(created_dir_outside, "junction mkdir did not create outside directory");
    check(file_equals(victim, "outside victim must not change"),
          "junction target content is unchanged");

    expect_vfs_open_rejected("C:\\Settlers4\\hardlink.txt",
                             "read of external hard link is rejected");
    VfsInfo hard_info;
    check(!vfs_info("C:\\Settlers4\\hardlink.txt", &hard_info),
          "metadata of external hard link is rejected");
    expect_vfs_write_rejected("C:\\Settlers4\\hardlink.txt",
                              "write rejects hard link before truncation");
    check(!vfs_delete("C:\\Settlers4\\hardlink.txt"),
          "delete rejects external hard link");
    check(!vfs_copy_up("C:\\Settlers4\\hardlink.txt"),
          "copy-up rejects external hard link");
    check(file_equals(hard_target, "hardlink target must not change"),
          "hard-link target content is unchanged");

    int fd = vfs_open("C:\\Settlers4\\safe\\nested-file.txt", VFS_OPEN_WRITE);
    check(fd >= 0, "normal nested write creates directories using handles");
    const char normal[] = "normal user data";
    check(_write(fd, normal, (unsigned)(sizeof normal - 1)) == (int)(sizeof normal - 1),
          "write normal user file");
    check(_close(fd) == 0, "close normal user file");
    check(file_equals(safe_file, normal), "normal nested file exists in user layer");

    int normal_fd = vfs_open("C:\\Settlers4\\normal.txt", VFS_OPEN_WRITE);
    check(normal_fd >= 0, "normal file create succeeds");
    check(_write(normal_fd, "normal", 6) == 6, "write normal file");
    check(_close(normal_fd) == 0, "close normal file");
    check(file_equals(normal_file, "normal"), "normal file contents are correct");

    write_file(ansi_file, "ANSI filename");
    const char ansi_guest[] = "C:\\Settlers4\\caf\xe9.txt";
    int ansi_fd = vfs_open(ansi_guest, VFS_OPEN_READ);
    check(ansi_fd >= 0, "guest code-page 1252 filename opens correctly");
    char ansi_contents[32] = {0};
    int ansi_bytes = _read(ansi_fd, ansi_contents, sizeof ansi_contents - 1);
    check(ansi_bytes == 13 && !memcmp(ansi_contents, "ANSI filename", 13),
          "read non-ASCII guest filename contents");
    check(_close(ansi_fd) == 0, "close non-ASCII guest filename");
    
    check(vfs_copy_up("C:\\Settlers4\\copy-source.txt"),
          "copy-up from trusted game layer succeeds");
    check(file_equals(copy_destination, "copy-up from game layer"),
          "copy-up publishes complete contents");
    check(vfs_delete("C:\\Settlers4\\normal.txt"),
          "delete of a normal user file succeeds");
    expect_absent(normal_file, "deleted normal user file is absent");

    char **names = NULL, guest_dir[600];
    size_t count = vfs_find("C:\\Settlers4\\*.*", &names, guest_dir, sizeof guest_dir);
    if (hidden_file_symlink)
        check(!has_name(names, count, "hidden-link.txt"),
              "enumeration omits an unpaired file symlink");
    if (hidden_directory_symlink)
        check(!has_name(names, count, "hidden-dir"),
              "enumeration omits an unpaired directory symlink");
    check(!has_name(names, count, "hardlink.txt"),
          "enumeration omits a hard link with an outside alias");
    check(has_name(names, count, ansi_guest + strlen("C:\\Settlers4\\")),
          "enumeration returns filenames in the emulated ANSI code page");
    free_names(names, count);

    char **junction_names = NULL, junction_dir[600];
    size_t junction_count = vfs_find("C:\\Settlers4\\junction\\*.*",
                                     &junction_names, junction_dir,
                                     sizeof junction_dir);
    check(!has_name(junction_names, junction_count, "secret-only-outside.txt"),
          "enumeration below junction does not expose outside-only names");
    check(!has_name(junction_names, junction_count, "victim.txt"),
          "rejected user junction does not fall back to same-path game entries");
    free_names(junction_names, junction_count);

    /* A cached directory handle without FILE_SHARE_DELETE pins the subtree.
     * Moving it out of the root must fail while the VFS is active. */
    check(vfs_mkdir("C:\\Settlers4\\pinned"),
          "create and cache directory for rename-confinement test");
    check(!try_set_junction(pinned_dir, outside),
          "cached directory cannot be converted into a reparse point");
    check(!MoveFileW(pinned_dir, moved_pinned),
          "cached directory cannot be moved outside the user-data root");
    vfs_test_shutdown();
    check(MoveFileW(pinned_dir, moved_pinned),
          "directory can be moved after test cache handles are closed");

    remove_file_if_present(copy_destination);
    remove_file_if_present(copy_source);
    remove_file_if_present(normal_file);
    remove_file_if_present(ansi_file);
    remove_file_if_present(safe_file);
    remove_directory_if_present(safe_dir);
    remove_directory_if_present(moved_pinned);
    remove_file_if_present(game_link_file);
    remove_file_if_present(game_root_file);
    remove_file_if_present(game_dir_victim);
    remove_directory_if_present(game_dir);
    remove_file_if_present(game_junction_victim);
    remove_directory_if_present(game_junction);
    if (file_symlink)
        remove_file_if_present(file_link);
    if (hidden_file_symlink)
        remove_file_if_present(hidden_link);
    if (directory_symlink)
        remove_directory_if_present(dir_link);
    if (hidden_directory_symlink)
        remove_directory_if_present(hidden_dir);
    remove_file_if_present(hardlink);
    remove_file_if_present(victim);
    remove_file_if_present(secret);
    remove_file_if_present(hard_target);
    remove_directory_if_present(junction);
    remove_directory_if_present(root_junction);
    remove_directory_if_present(outside);
    remove_directory_if_present(user);
    remove_directory_if_present(game);
    check(RemoveDirectoryW(root) != 0, "remove temporary test root");

    puts("PASS: Windows VFS reparse-point confinement tests");
    return 0;
}
