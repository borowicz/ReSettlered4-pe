/* Guest filesystem access. Writable user data is resolved relative to a
 * directory handle on POSIX; guest components are never followed as symlinks. */
#include <ctype.h>
#include <dirent.h>
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <limits.h>
#include <string.h>
#include <strings.h>
#include <sys/stat.h>
#ifdef _WIN32
#ifndef _WIN32_WINNT
#define _WIN32_WINNT 0x0601
#endif
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <winternl.h>
#include <wchar.h>
#include <fcntl.h>
#include <io.h>
#include <process.h>
#define VFS_GETPID _getpid
#else
#include <fcntl.h>
#include <unistd.h>
#include <sys/types.h>
#define VFS_GETPID getpid
#if !defined(O_NOFOLLOW) || !defined(AT_SYMLINK_NOFOLLOW) || !defined(O_DIRECTORY)
#error "POSIX VFS confinement requires O_NOFOLLOW, AT_SYMLINK_NOFOLLOW and O_DIRECTORY"
#endif
#endif

#include "rt.h"

static char cwd[640] = GUEST_ROOT "\\Exe";

const char *vfs_cwd(void) { return cwd; }
static bool guest_rel(const char *path, char *rel, size_t n);

bool vfs_absolute(const char *guest, char *out, size_t n)
{
    char rel[600];
    if (!guest_rel(guest, rel, sizeof rel))
        return false;
    int len = snprintf(out, n, "%s%s%s", GUEST_ROOT, rel[0] ? "\\" : "", rel);
    return len >= 0 && (size_t)len < n;
}

/* rel below the guest root, with '/' separators. */
static bool guest_rel(const char *path, char *rel, size_t n)
{
    char full[1024];
    int len;
    if (isalpha((unsigned char)path[0]) && path[1] == ':')
        len = snprintf(full, sizeof full, "%s", path);
    else if (path[0] == '\\' || path[0] == '/')
        len = snprintf(full, sizeof full, "C:%s", path);
    else
        len = snprintf(full, sizeof full, "%s\\%s", cwd, path);
    if (len < 0 || (size_t)len >= sizeof full)
        return false;

    size_t root_len = strlen(GUEST_ROOT);
    if (strncasecmp(full, GUEST_ROOT, root_len) ||
        (full[root_len] && full[root_len] != '\\' && full[root_len] != '/'))
        return false;

    char *parts[64];
    size_t count = 0;
    char buf[1024];
    snprintf(buf, sizeof buf, "%s", full + root_len);
    for (char *save = NULL, *p = strtok_r(buf, "\\/", &save);
         p; p = strtok_r(NULL, "\\/", &save)) {
        if (!strcmp(p, "."))
            continue;
        if (!strcmp(p, "..")) {
            if (count)
                count--;
            continue;
        }
        if (count == sizeof parts / sizeof *parts)
            return false;
        parts[count++] = p;
    }

    size_t used = 0;
    if (!n)
        return false;
    rel[0] = 0;
    for (size_t i = 0; i < count; i++) {
        int wrote = snprintf(rel + used, n - used, "%s%s", i ? "/" : "", parts[i]);
        if (wrote < 0 || (size_t)wrote >= n - used)
            return false;
        used += (size_t)wrote;
    }
    return true;
}

/* Case-insensitive path matching is retained for the game's Windows paths. */
static bool match_path(const char *dir, const char *rel, char *out, size_t n)
{
    int len = snprintf(out, n, "%s", dir);
    if (len < 0 || (size_t)len >= n)
        return false;

    struct stat st;
    bool exists = !stat(dir, &st) && S_ISDIR(st.st_mode);
    char buf[600];
    snprintf(buf, sizeof buf, "%s", rel);
    for (char *save = NULL, *p = strtok_r(buf, "/", &save);
         p; p = strtok_r(NULL, "/", &save)) {
        const char *name = p;
        if (exists) {
            DIR *d = opendir(out);
            bool found = false;
            if (d) {
                for (struct dirent *e; (e = readdir(d));) {
                    if (!strcasecmp(e->d_name, p)) {
                        size_t used = strlen(out);
                        int wrote = snprintf(out + used, used < n ? n - used : 0,
                                              "/%s", e->d_name);
                        if (wrote < 0 || (size_t)wrote >= n - used) {
                            closedir(d);
                            return false;
                        }
                        found = true;
                        break;
                    }
                }
                closedir(d);
            }
            if (found)
                continue;
            exists = false;
        }
        size_t used = strlen(out);
        int wrote = snprintf(out + used, used < n ? n - used : 0, "/%s", name);
        if (wrote < 0 || (size_t)wrote >= n - used)
            return false;
    }
    return exists;
}

bool vfs_lookup_game(const char *guest, char *host, size_t n)
{
    char rel[600];
    return guest_rel(guest, rel, sizeof rel) &&
           match_path(opt.game_dir, rel, host, n);
}

static bool wild_match(const char *pattern, const char *name);

#ifndef _WIN32

/* Find an existing child with the guest's case-insensitive spelling. Refuse
 * ambiguous case-folded names and every symlink/reparse-like POSIX link. */
static int find_case_name(int dirfd, const char *part, char *actual, size_t n)
{
    /* openat(".") creates a new open-file description with an independent
     * directory offset; dup(dirfd) would share readdir's offset. */
    int scan_fd = openat(dirfd, ".", O_RDONLY | O_DIRECTORY | O_CLOEXEC);
    if (scan_fd < 0)
        return -1;
    DIR *dir = fdopendir(scan_fd);
    if (!dir) {
        close(scan_fd);
        return -1;
    }

    bool found = false;
    char candidate[600];
    errno = 0;
    for (struct dirent *entry; (entry = readdir(dir));) {
        if (strcasecmp(entry->d_name, part))
            continue;
        if (found) {
            closedir(dir);
            errno = EEXIST;
            return -1;
        }
        int len = snprintf(candidate, sizeof candidate, "%s", entry->d_name);
        if (len < 0 || (size_t)len >= sizeof candidate || (size_t)len >= n) {
            closedir(dir);
            errno = ENAMETOOLONG;
            return -1;
        }
        found = true;
    }
    int read_error = errno;
    closedir(dir);
    if (read_error) {
        errno = read_error;
        return -1;
    }
    if (!found)
        return 0;

    struct stat st;
    if (fstatat(dirfd, candidate, &st, AT_SYMLINK_NOFOLLOW))
        return -1;
    if (S_ISLNK(st.st_mode)) {
        errno = ELOOP;
        return -1;
    }
    snprintf(actual, n, "%s", candidate);
    return 1;
}

/* Open the user-data parent directory by walking from a pinned root fd. */
static int open_user_parent(const char *guest, bool create_dirs,
                            char *leaf, size_t leaf_size)
{
    char rel[600];
    if (!opt.user_dir || !guest_rel(guest, rel, sizeof rel) || !rel[0]) {
        errno = EINVAL;
        return -1;
    }

    char *last = strrchr(rel, '/');
    char *leaf_input = rel;
    if (last) {
        *last = 0;
        leaf_input = last + 1;
    }
    if (!*leaf_input || strlen(leaf_input) >= leaf_size) {
        errno = ENAMETOOLONG;
        return -1;
    }

    int dirfd = open(opt.user_dir, O_RDONLY | O_DIRECTORY | O_CLOEXEC);
    if (dirfd < 0)
        return -1;
    struct stat root_st;
    if (fstat(dirfd, &root_st)) {
        int saved = errno;
        close(dirfd);
        errno = saved;
        return -1;
    }

    char *save = NULL;
    for (char *part = last ? strtok_r(rel, "/", &save) : NULL;
         part; part = strtok_r(NULL, "/", &save)) {
        char actual[600];
        int found = find_case_name(dirfd, part, actual, sizeof actual);
        if (found < 0) {
            close(dirfd);
            return -1;
        }
        if (!found && create_dirs) {
            if (mkdirat(dirfd, part, 0755) && errno != EEXIST) {
                close(dirfd);
                return -1;
            }
            found = find_case_name(dirfd, part, actual, sizeof actual);
            if (found < 0) {
                close(dirfd);
                return -1;
            }
        }
        if (!found) {
            close(dirfd);
            errno = ENOENT;
            return -1;
        }

        int next = openat(dirfd, actual,
                          O_RDONLY | O_DIRECTORY | O_CLOEXEC | O_NOFOLLOW);
        if (next < 0) {
            close(dirfd);
            return -1;
        }
        struct stat next_st;
        if (fstat(next, &next_st)) {
            int saved = errno;
            close(next);
            close(dirfd);
            errno = saved;
            return -1;
        }
        if (next_st.st_dev != root_st.st_dev) {
            close(next);
            close(dirfd);
            errno = EXDEV;
            return -1;
        }
        close(dirfd);
        dirfd = next;
    }

    char actual_leaf[600];
    int found = find_case_name(dirfd, leaf_input, actual_leaf, sizeof actual_leaf);
    if (found < 0) {
        close(dirfd);
        return -1;
    }
    snprintf(leaf, leaf_size, "%s", found ? actual_leaf : leaf_input);
    return dirfd;
}

static int open_user_directory(const char *guest)
{
    char rel[600];
    if (!opt.user_dir || !guest_rel(guest, rel, sizeof rel)) {
        errno = EINVAL;
        return -1;
    }

    int root = open(opt.user_dir, O_RDONLY | O_DIRECTORY | O_CLOEXEC);
    if (root < 0)
        return -1;
    struct stat root_st;
    if (fstat(root, &root_st)) {
        int saved = errno;
        close(root);
        errno = saved;
        return -1;
    }
    if (!rel[0])
        return root;

    char leaf[600];
    int parent = open_user_parent(guest, false, leaf, sizeof leaf);
    if (parent < 0) {
        int saved = errno;
        close(root);
        errno = saved;
        return -1;
    }
    int dirfd = openat(parent, leaf,
                       O_RDONLY | O_DIRECTORY | O_CLOEXEC | O_NOFOLLOW);
    int saved = errno;
    close(parent);
    if (dirfd >= 0) {
        struct stat dir_st;
        if (fstat(dirfd, &dir_st)) {
            saved = errno;
            close(dirfd);
            dirfd = -1;
        } else if (dir_st.st_dev != root_st.st_dev) {
            saved = EXDEV;
            close(dirfd);
            dirfd = -1;
        }
    }
    close(root);
    errno = saved;
    return dirfd;
}

static bool info_from_stat(const struct stat *st, VfsInfo *info)
{
    if (!S_ISREG(st->st_mode) && !S_ISDIR(st->st_mode)) {
        errno = EACCES;
        return false;
    }
    info->is_dir = S_ISDIR(st->st_mode);
    info->size = (uint64_t)st->st_size;
    info->mtime = (int64_t)st->st_mtime;
    return true;
}

bool vfs_info(const char *guest, VfsInfo *info)
{
    if (opt.user_dir) {
        char rel[600];
        if (!guest_rel(guest, rel, sizeof rel))
            return false;

        if (!rel[0]) {
            int root = open(opt.user_dir, O_RDONLY | O_DIRECTORY | O_CLOEXEC);
            if (root >= 0) {
                struct stat root_st;
                if (fstat(root, &root_st)) {
                    int saved = errno;
                    close(root);
                    errno = saved;
                    return false;
                }
                bool ok = info_from_stat(&root_st, info);
                close(root);
                return ok;
            }
            if (errno != ENOENT)
                return false;
        } else {
            char leaf[600];
            int parent = open_user_parent(guest, false, leaf, sizeof leaf);
            if (parent >= 0) {
                struct stat st, parent_st;
                int result = fstatat(parent, leaf, &st, AT_SYMLINK_NOFOLLOW);
                int saved = errno;
                if (!result && fstat(parent, &parent_st)) {
                    saved = errno;
                    close(parent);
                    errno = saved;
                    return false;
                }
                close(parent);
                if (!result) {
                    if (S_ISLNK(st.st_mode)) {
                        errno = ELOOP;
                        return false;
                    }
                    if (st.st_dev != parent_st.st_dev) {
                        errno = EXDEV;
                        return false;
                    }
                    if (S_ISREG(st.st_mode) && st.st_nlink != 1) {
                        errno = EMLINK;
                        return false;
                    }
                    return info_from_stat(&st, info);
                }
                if (saved != ENOENT) {
                    errno = saved;
                    return false;
                }
            } else if (errno != ENOENT) {
                return false;
            }
        }
    }

    char host[700];
    struct stat st;
    if (!vfs_lookup_game(guest, host, sizeof host) || stat(host, &st))
        return false;
    return info_from_stat(&st, info);
}

static int open_user_file(const char *guest, int flags, mode_t mode,
                          bool create_dirs)
{
    char leaf[600];
    int parent = open_user_parent(guest, create_dirs, leaf, sizeof leaf);
    if (parent < 0)
        return -1;

    int fd = openat(parent, leaf, flags | O_CLOEXEC | O_NOFOLLOW, mode);
    int saved = errno;
    if (fd < 0) {
        close(parent);
        errno = saved;
        return -1;
    }

    struct stat st, parent_st;
    if (fstat(fd, &st) || fstat(parent, &parent_st)) {
        saved = errno;
        close(fd);
        close(parent);
        errno = saved;
        return -1;
    }
    if (!S_ISREG(st.st_mode) || st.st_nlink != 1 ||
        st.st_dev != parent_st.st_dev) {
        int error = st.st_nlink != 1 ? EMLINK : EACCES;
        close(fd);
        close(parent);
        errno = error;
        return -1;
    }
    close(parent);
    return fd;
}

int vfs_open(const char *guest, VfsOpenMode mode)
{
    if (mode == VFS_OPEN_READ) {
        int fd;
        if (opt.user_dir) {
            fd = open_user_file(guest, O_RDONLY, 0, false);
            if (fd >= 0)
                return fd;
            if (errno != ENOENT)
                return -1;
        }

        char host[700];
        if (!vfs_lookup_game(guest, host, sizeof host))
            return -1;
        fd = open(host, O_RDONLY | O_CLOEXEC);
        if (fd < 0)
            return -1;
        struct stat st;
        if (fstat(fd, &st)) {
            int saved = errno;
            close(fd);
            errno = saved;
            return -1;
        }
        if (!S_ISREG(st.st_mode)) {
            close(fd);
            errno = EACCES;
            return -1;
        }
        return fd;
    }

    int flags;
    bool create_dirs = mode != VFS_OPEN_UPDATE;
    bool truncate = false;
    switch (mode) {
    case VFS_OPEN_UPDATE:
        flags = O_RDWR;
        break;
    case VFS_OPEN_WRITE:
        /* Validate O_NOFOLLOW, file type and link count before truncating. */
        flags = O_RDWR | O_CREAT;
        truncate = true;
        break;
    case VFS_OPEN_NEW:
        flags = O_RDWR | O_CREAT | O_EXCL;
        break;
    default:
        errno = EINVAL;
        return -1;
    }
    int fd = open_user_file(guest, flags, 0600, create_dirs);
    if (fd >= 0 && truncate && ftruncate(fd, 0)) {
        int saved = errno;
        close(fd);
        errno = saved;
        return -1;
    }
    return fd;
}

bool vfs_mkdir(const char *guest)
{
    char leaf[600];
    int parent = open_user_parent(guest, true, leaf, sizeof leaf);
    if (parent < 0)
        return false;

    char actual[600];
    int found = find_case_name(parent, leaf, actual, sizeof actual);
    if (found < 0) {
        close(parent);
        return false;
    }
    if (found) {
        struct stat st, parent_st;
        bool ok = !fstat(parent, &parent_st) &&
                  !fstatat(parent, actual, &st, AT_SYMLINK_NOFOLLOW) &&
                  st.st_dev == parent_st.st_dev && S_ISDIR(st.st_mode);
        close(parent);
        return ok;
    }

    bool ok = !mkdirat(parent, leaf, 0755);
    if (!ok && errno == EEXIST) {
        struct stat st, parent_st;
        ok = !fstat(parent, &parent_st) &&
             !fstatat(parent, leaf, &st, AT_SYMLINK_NOFOLLOW) &&
             st.st_dev == parent_st.st_dev && S_ISDIR(st.st_mode);
    }
    close(parent);
    return ok;
}

bool vfs_delete(const char *guest)
{
    char leaf[600];
    int parent = open_user_parent(guest, false, leaf, sizeof leaf);
    if (parent < 0)
        return false;

    struct stat st, parent_st;
    bool ok = !fstat(parent, &parent_st) &&
              !fstatat(parent, leaf, &st, AT_SYMLINK_NOFOLLOW) &&
              st.st_dev == parent_st.st_dev && st.st_nlink == 1 &&
              !S_ISLNK(st.st_mode) && !S_ISDIR(st.st_mode);
    if (ok)
        ok = !unlinkat(parent, leaf, 0);
    close(parent);
    return ok;
}

bool vfs_copy_up(const char *guest)
{
    char leaf[600];
    int parent = open_user_parent(guest, true, leaf, sizeof leaf);
    if (parent < 0)
        return false;

    struct stat st, parent_st;
    if (!fstatat(parent, leaf, &st, AT_SYMLINK_NOFOLLOW)) {
        int error = 0;
        if (fstat(parent, &parent_st))
            error = errno;
        else if (st.st_dev != parent_st.st_dev)
            error = EXDEV;
        else if (S_ISLNK(st.st_mode))
            error = ELOOP;
        else if (!S_ISREG(st.st_mode))
            error = EACCES;
        else if (st.st_nlink != 1)
            error = EMLINK;
        close(parent);
        if (error) {
            errno = error;
            return false;
        }
        return true;
    }
    if (errno != ENOENT) {
        close(parent);
        return false;
    }

    int in = vfs_open(guest, VFS_OPEN_READ);
    if (in < 0) {
        bool no_source = errno == ENOENT;
        close(parent);
        return no_source;
    }

    char temp[900];
    int out = -1;
    for (unsigned attempt = 0; attempt < 100; attempt++) {
        int len = snprintf(temp, sizeof temp, "%s.copy-up.%lu.%u",
                           leaf, (unsigned long)VFS_GETPID(), attempt);
        if (len < 0 || (size_t)len >= sizeof temp) {
            errno = ENAMETOOLONG;
            break;
        }
        out = openat(parent, temp, O_WRONLY | O_CREAT | O_EXCL |
                     O_CLOEXEC | O_NOFOLLOW, 0600);
        if (out >= 0 || errno != EEXIST)
            break;
    }
    if (out < 0) {
        close(in);
        close(parent);
        return false;
    }

    bool ok = true;
    char buffer[65536];
    for (;;) {
        ssize_t got = read(in, buffer, sizeof buffer);
        if (got < 0) {
            if (errno == EINTR)
                continue;
            ok = false;
            break;
        }
        if (!got)
            break;
        ssize_t written = 0;
        while (written < got) {
            ssize_t n = write(out, buffer + written, (size_t)(got - written));
            if (n < 0 && errno == EINTR)
                continue;
            if (n <= 0) {
                ok = false;
                break;
            }
            written += n;
        }
        if (!ok)
            break;
    }

    if (ok && fsync(out))
        ok = false;
    if (close(in))
        ok = false;
    if (close(out))
        ok = false;

    if (ok) {
        if (!linkat(parent, temp, parent, leaf, 0)) {
            if (unlinkat(parent, temp, 0)) {
                int saved = errno;
                unlinkat(parent, leaf, 0);
                errno = saved;
                ok = false;
            }
        } else if (errno == EEXIST) {
            struct stat existing, parent_st;
            int error = 0;
            if (fstat(parent, &parent_st))
                error = errno;
            else if (fstatat(parent, leaf, &existing, AT_SYMLINK_NOFOLLOW))
                error = errno;
            else if (existing.st_dev != parent_st.st_dev)
                error = EXDEV;
            else if (S_ISLNK(existing.st_mode))
                error = ELOOP;
            else if (!S_ISREG(existing.st_mode))
                error = EACCES;
            else if (existing.st_nlink != 1)
                error = EMLINK;
            if (error) {
                errno = error;
                ok = false;
            } else if (unlinkat(parent, temp, 0)) {
                ok = false;
            }
        } else {
            ok = false;
        }
    }
    if (!ok)
        unlinkat(parent, temp, 0);
    close(parent);
    return ok;
}

static bool list_user_into(const char *guest_dir, const char *pattern,
                           char ***names, size_t *count)
{
    int fd = open_user_directory(guest_dir);
    if (fd < 0)
        return false;
    DIR *dir = fdopendir(fd);
    if (!dir) {
        close(fd);
        return false;
    }

    struct stat dir_st;
    if (fstat(dirfd(dir), &dir_st)) {
        closedir(dir);
        return false;
    }
    bool ok = true;
    for (;;) {
        errno = 0;
        struct dirent *entry = readdir(dir);
        if (!entry) {
            if (errno)
                ok = false;
            break;
        }
        if (!strcmp(entry->d_name, ".") || !strcmp(entry->d_name, "..") ||
            !wild_match(pattern, entry->d_name))
            continue;
        struct stat st;
        if (fstatat(dirfd(dir), entry->d_name, &st, AT_SYMLINK_NOFOLLOW) ||
            S_ISLNK(st.st_mode) || st.st_dev != dir_st.st_dev ||
            (S_ISREG(st.st_mode) && st.st_nlink != 1))
            continue;
        bool duplicate = false;
        for (size_t i = 0; i < *count; i++)
            if (!strcasecmp((*names)[i], entry->d_name)) {
                duplicate = true;
                break;
            }
        if (duplicate)
            continue;
        char **next = realloc(*names, (*count + 1) * sizeof **names);
        if (!next) {
            ok = false;
            break;
        }
        *names = next;
        (*names)[*count] = strdup(entry->d_name);
        if (!(*names)[*count]) {
            ok = false;
            break;
        }
        (*count)++;
    }
    closedir(dir);
    return ok;
}

#else /* _WIN32: handle-relative user-data access. */

#ifndef FILE_OPEN_REPARSE_POINT
#define FILE_OPEN_REPARSE_POINT 0x00200000
#endif
#ifndef FILE_ADD_FILE
#define FILE_ADD_FILE 0x00000002
#endif
#ifndef FILE_ADD_SUBDIRECTORY
#define FILE_ADD_SUBDIRECTORY 0x00000004
#endif
#ifndef FILE_DIRECTORY_FILE
#define FILE_DIRECTORY_FILE 0x00000001
#endif
#ifndef FILE_NON_DIRECTORY_FILE
#define FILE_NON_DIRECTORY_FILE 0x00000040
#endif
#ifndef FILE_SYNCHRONOUS_IO_NONALERT
#define FILE_SYNCHRONOUS_IO_NONALERT 0x00000020
#endif
#ifndef FILE_OPEN
#define FILE_OPEN 0x00000001
#endif
#ifndef FILE_CREATE
#define FILE_CREATE 0x00000002
#endif
#ifndef OBJ_CASE_INSENSITIVE
#define OBJ_CASE_INSENSITIVE 0x00000040
#endif

typedef NTSTATUS (NTAPI *VfsNtCreateFileFn)(
    PHANDLE, ACCESS_MASK, POBJECT_ATTRIBUTES, PIO_STATUS_BLOCK,
    PLARGE_INTEGER, ULONG, ULONG, ULONG, ULONG, PVOID, ULONG);

static VfsNtCreateFileFn vfs_nt_create_file;
static INIT_ONCE vfs_nt_init_once = INIT_ONCE_STATIC_INIT;

static BOOL CALLBACK win_nt_init_callback(PINIT_ONCE once, PVOID parameter,
                                          PVOID *context)
{
    (void)once;
    (void)parameter;
    (void)context;
    HMODULE ntdll = GetModuleHandleW(L"ntdll.dll");
    if (ntdll)
        vfs_nt_create_file = (VfsNtCreateFileFn)GetProcAddress(ntdll, "NtCreateFile");
    return TRUE;
}

static bool win_nt_init(void)
{
    if (!InitOnceExecuteOnce(&vfs_nt_init_once, win_nt_init_callback, NULL, NULL) ||
        !vfs_nt_create_file) {
        errno = ENOSYS;
        return false;
    }
    return true;
}

static void win_nt_errno(NTSTATUS status)
{
    switch ((uint32_t)status) {
    case 0xC000000Fu: /* STATUS_NO_SUCH_FILE */
    case 0xC0000034u: /* STATUS_OBJECT_NAME_NOT_FOUND */
    case 0xC000003Au: /* STATUS_OBJECT_PATH_NOT_FOUND */
        errno = ENOENT;
        break;
    case 0xC0000035u: /* STATUS_OBJECT_NAME_COLLISION */
        errno = EEXIST;
        break;
    case 0xC0000022u: /* STATUS_ACCESS_DENIED */
        errno = EACCES;
        break;
    case 0xC0000043u: /* STATUS_SHARING_VIOLATION */
        errno = EBUSY;
        break;
    case 0xC0000103u: /* STATUS_NOT_A_DIRECTORY */
        errno = ENOTDIR;
        break;
    case 0xC00000BAu: /* STATUS_FILE_IS_A_DIRECTORY */
        errno = EISDIR;
        break;
    case 0xC000050Bu: /* STATUS_REPARSE_POINT_ENCOUNTERED */
        errno = ELOOP;
        break;
    case 0xC000007Fu: /* STATUS_DISK_FULL */
        errno = ENOSPC;
        break;
    case 0xC000009Au: /* STATUS_INSUFFICIENT_RESOURCES */
        errno = ENOMEM;
        break;
    case 0xC000000Du: /* STATUS_INVALID_PARAMETER */
        errno = EINVAL;
        break;
    default:
        errno = EIO;
        break;
    }
}

static void win_error_errno(DWORD error)
{
    switch (error) {
    case ERROR_FILE_NOT_FOUND:
    case ERROR_PATH_NOT_FOUND:
        errno = ENOENT;
        break;
    case ERROR_FILE_EXISTS:
    case ERROR_ALREADY_EXISTS:
        errno = EEXIST;
        break;
    case ERROR_ACCESS_DENIED:
        errno = EACCES;
        break;
    case ERROR_SHARING_VIOLATION:
        errno = EBUSY;
        break;
    case ERROR_DISK_FULL:
        errno = ENOSPC;
        break;
    case ERROR_DIR_NOT_EMPTY:
        errno = ENOTEMPTY;
        break;
    default:
        errno = EIO;
        break;
    }
}

static bool win_utf8_wide(const char *text, WCHAR *wide, size_t capacity)
{
    if (!text || !wide || !capacity || capacity > INT_MAX) {
        errno = EINVAL;
        return false;
    }
    int count = MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, text, -1,
                                    wide, (int)capacity);
    if (!count) {
        win_error_errno(GetLastError());
        return false;
    }
    return true;
}

/* opt.user_dir is host configuration. Its parent path is trusted; the final
 * configured root component is opened without following a reparse point. */
static bool win_nt_root_name(const char *path, WCHAR *nt_name, size_t capacity)
{
    WCHAR input[32760], full[32760];
    if (!win_utf8_wide(path, input, sizeof input / sizeof *input))
        return false;

    DWORD count = GetFullPathNameW(input, (DWORD)(sizeof full / sizeof *full),
                                   full, NULL);
    if (!count || count >= sizeof full / sizeof *full) {
        win_error_errno(GetLastError());
        return false;
    }
    for (WCHAR *p = full; *p; p++)
        if (*p == L'/')
            *p = L'\\';

    size_t full_length = wcslen(full);
    while (full_length > 1 && full[full_length - 1] == L'\\') {
        bool drive_root = full_length == 3 && full[1] == L':';
        bool extended_drive_root = full_length == 7 &&
            !wcsncmp(full, L"\\\\?\\", 4) && full[5] == L':';
        if (drive_root || extended_drive_root)
            break;
        full[--full_length] = 0;
    }

    const WCHAR *suffix = NULL;
    const WCHAR *prefix = L"\\??\\";
    size_t prefix_len = 4;
    if (!wcsncmp(full, L"\\\\?\\UNC\\", 8)) {
        prefix = L"\\??\\UNC\\";
        prefix_len = 8;
        suffix = full + 8;
    } else if (!wcsncmp(full, L"\\\\?\\", 4)) {
        suffix = full + 4;
    } else if (full[0] == L'\\' && full[1] == L'\\') {
        prefix = L"\\??\\UNC\\";
        prefix_len = 8;
        suffix = full + 2;
    } else if (full[1] == L':' && full[2] == L'\\') {
        suffix = full;
    } else {
        errno = EINVAL;
        return false;
    }

    size_t suffix_len = wcslen(suffix);
    if (prefix_len + suffix_len + 1 > capacity ||
        prefix_len + suffix_len > USHRT_MAX / sizeof(WCHAR)) {
        errno = ENAMETOOLONG;
        return false;
    }
    memcpy(nt_name, prefix, prefix_len * sizeof(WCHAR));
    memcpy(nt_name + prefix_len, suffix, (suffix_len + 1) * sizeof(WCHAR));
    return true;
}

static HANDLE win_nt_create(HANDLE root, const WCHAR *name, ACCESS_MASK access,
                            ULONG disposition, ULONG options, ULONG attributes,
                            ULONG share)
{
    if (!win_nt_init())
        return INVALID_HANDLE_VALUE;
    if (!name || !name[0]) {
        errno = EINVAL;
        return INVALID_HANDLE_VALUE;
    }

    size_t chars = wcslen(name);
    if (chars > USHRT_MAX / sizeof(WCHAR)) {
        errno = ENAMETOOLONG;
        return INVALID_HANDLE_VALUE;
    }

    UNICODE_STRING unicode;
    unicode.Buffer = (PWSTR)name;
    unicode.Length = (USHORT)(chars * sizeof(WCHAR));
    unicode.MaximumLength = unicode.Length;

    OBJECT_ATTRIBUTES object;
    memset(&object, 0, sizeof object);
    object.Length = sizeof object;
    object.RootDirectory = root;
    object.ObjectName = &unicode;
    object.Attributes = OBJ_CASE_INSENSITIVE;

    IO_STATUS_BLOCK io;
    memset(&io, 0, sizeof io);
    HANDLE handle = INVALID_HANDLE_VALUE;
    NTSTATUS status = vfs_nt_create_file(
        &handle, access | SYNCHRONIZE, &object, &io, NULL, attributes, share,
        disposition, options | FILE_SYNCHRONOUS_IO_NONALERT, NULL, 0);
    if (status < 0) {
        win_nt_errno(status);
        return INVALID_HANDLE_VALUE;
    }
    return handle;
}

static bool win_handle_info(HANDLE handle, BY_HANDLE_FILE_INFORMATION *info)
{
    if (!GetFileInformationByHandle(handle, info)) {
        win_error_errno(GetLastError());
        return false;
    }
    return true;
}

static bool win_check_handle(HANDLE handle, DWORD volume, int directory_mode,
                             BY_HANDLE_FILE_INFORMATION *info)
{
    BY_HANDLE_FILE_INFORMATION local;
    if (!info)
        info = &local;
    if (!win_handle_info(handle, info))
        return false;

    if (info->dwFileAttributes & FILE_ATTRIBUTE_REPARSE_POINT) {
        errno = ELOOP;
        return false;
    }
    if (info->dwVolumeSerialNumber != volume) {
        errno = EXDEV;
        return false;
    }

    bool is_directory = (info->dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) != 0;
    if (directory_mode == 1 && !is_directory) {
        errno = ENOTDIR;
        return false;
    }
    if (directory_mode == 0 && is_directory) {
        errno = EISDIR;
        return false;
    }
    if (!is_directory && info->nNumberOfLinks != 1) {
        errno = EMLINK;
        return false;
    }
    if (info->dwFileAttributes & FILE_ATTRIBUTE_DEVICE) {
        errno = EACCES;
        return false;
    }
    return true;
}

#define VFS_WIN_DIR_CACHE_MAX 1024

typedef struct {
    char guest_path[600];
    HANDLE handle;
    DWORD volume;
} WinDirCacheEntry;

static WinDirCacheEntry win_dir_cache[VFS_WIN_DIR_CACHE_MAX];
static size_t win_dir_cache_count;
static SRWLOCK win_dir_cache_lock = SRWLOCK_INIT;

static HANDLE win_open_directory_component(HANDLE parent, const WCHAR *name,
                                           DWORD volume);
static HANDLE win_create_directory_component(HANDLE parent, const WCHAR *name,
                                              DWORD volume);

static HANDLE win_open_user_root(DWORD *volume)
{
    if (!opt.user_dir || !opt.user_dir[0]) {
        errno = EINVAL;
        return INVALID_HANDLE_VALUE;
    }

    AcquireSRWLockExclusive(&win_dir_cache_lock);
    for (size_t i = 0; i < win_dir_cache_count; i++) {
        if (!win_dir_cache[i].guest_path[0]) {
            if (volume)
                *volume = win_dir_cache[i].volume;
            HANDLE root = win_dir_cache[i].handle;
            ReleaseSRWLockExclusive(&win_dir_cache_lock);
            return root;
        }
    }

    WCHAR name[32760];
    if (!win_nt_root_name(opt.user_dir, name, sizeof name / sizeof *name)) {
        ReleaseSRWLockExclusive(&win_dir_cache_lock);
        return INVALID_HANDLE_VALUE;
    }

    HANDLE root = win_nt_create(
        NULL, name,
        FILE_READ_ATTRIBUTES | FILE_LIST_DIRECTORY | FILE_TRAVERSE |
            FILE_ADD_FILE | FILE_ADD_SUBDIRECTORY,
        FILE_OPEN, FILE_OPEN_REPARSE_POINT, FILE_ATTRIBUTE_NORMAL,
        FILE_SHARE_READ);
    if (root == INVALID_HANDLE_VALUE) {
        ReleaseSRWLockExclusive(&win_dir_cache_lock);
        return root;
    }

    BY_HANDLE_FILE_INFORMATION info;
    if (!win_handle_info(root, &info)) {
        CloseHandle(root);
        ReleaseSRWLockExclusive(&win_dir_cache_lock);
        return INVALID_HANDLE_VALUE;
    }
    if (info.dwFileAttributes & FILE_ATTRIBUTE_REPARSE_POINT) {
        CloseHandle(root);
        ReleaseSRWLockExclusive(&win_dir_cache_lock);
        errno = ELOOP;
        return INVALID_HANDLE_VALUE;
    }
    if (!(info.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY)) {
        CloseHandle(root);
        ReleaseSRWLockExclusive(&win_dir_cache_lock);
        errno = ENOTDIR;
        return INVALID_HANDLE_VALUE;
    }
    if (win_dir_cache_count == VFS_WIN_DIR_CACHE_MAX) {
        CloseHandle(root);
        ReleaseSRWLockExclusive(&win_dir_cache_lock);
        errno = EMFILE;
        return INVALID_HANDLE_VALUE;
    }

    WinDirCacheEntry *entry = &win_dir_cache[win_dir_cache_count++];
    entry->guest_path[0] = 0;
    entry->handle = root;
    entry->volume = info.dwVolumeSerialNumber;
    if (volume)
        *volume = entry->volume;
    ReleaseSRWLockExclusive(&win_dir_cache_lock);
    return root;
}

/* Directory handles stay open for the process lifetime. Their share mode
 * excludes WRITE and DELETE, preventing an ancestor from being changed into
 * a reparse point or moved after a file descriptor has been returned. */
static HANDLE win_cache_directory(HANDLE parent, const WCHAR *name,
                                  const char *guest_path, bool create,
                                  DWORD volume)
{
    AcquireSRWLockExclusive(&win_dir_cache_lock);
    for (size_t i = 0; i < win_dir_cache_count; i++) {
        if (!_stricmp(win_dir_cache[i].guest_path, guest_path)) {
            HANDLE cached = win_dir_cache[i].handle;
            ReleaseSRWLockExclusive(&win_dir_cache_lock);
            return cached;
        }
    }

    HANDLE directory = win_open_directory_component(parent, name, volume);
    if (directory == INVALID_HANDLE_VALUE && create && errno == ENOENT) {
        directory = win_create_directory_component(parent, name, volume);
        if (directory == INVALID_HANDLE_VALUE && errno == EEXIST)
            directory = win_open_directory_component(parent, name, volume);
    }
    if (directory == INVALID_HANDLE_VALUE) {
        ReleaseSRWLockExclusive(&win_dir_cache_lock);
        return INVALID_HANDLE_VALUE;
    }
    if (win_dir_cache_count == VFS_WIN_DIR_CACHE_MAX) {
        CloseHandle(directory);
        ReleaseSRWLockExclusive(&win_dir_cache_lock);
        errno = EMFILE;
        return INVALID_HANDLE_VALUE;
    }

    WinDirCacheEntry *entry = &win_dir_cache[win_dir_cache_count++];
    snprintf(entry->guest_path, sizeof entry->guest_path, "%s", guest_path);
    entry->handle = directory;
    entry->volume = volume;
    ReleaseSRWLockExclusive(&win_dir_cache_lock);
    return directory;
}

/* Guest ANSI paths use the runtime's emulated code page 1252, which
 * maps each byte directly to the same Unicode code point. opt.user_dir is
 * host UTF-8 and is converted separately by win_utf8_wide(). */
static bool win_guest_wide(const char *text, WCHAR *wide, size_t capacity)
{
    if (!text || !wide || !capacity) {
        errno = EINVAL;
        return false;
    }
    size_t length = strlen(text);
    if (length + 1 > capacity) {
        errno = ENAMETOOLONG;
        return false;
    }
    for (size_t i = 0; i < length; i++)
        wide[i] = (WCHAR)(unsigned char)text[i];
    wide[length] = 0;
    return true;
}

/* Return a name only when it is representable by the emulated ANSI path API. */
static bool win_wide_guest(const WCHAR *wide, size_t length,
                           char *text, size_t capacity)
{
    if (!wide || !text || length + 1 > capacity) {
        errno = ENAMETOOLONG;
        return false;
    }
    for (size_t i = 0; i < length; i++) {
        if (wide[i] > 0xff || !wide[i] || wide[i] == L'/' ||
            wide[i] == L'\\' || wide[i] == L':') {
            errno = EILSEQ;
            return false;
        }
        text[i] = (char)(unsigned char)wide[i];
    }
    text[length] = 0;
    return true;
}

static bool win_component_wide(const char *component, WCHAR *wide, size_t capacity)
{
    if (!component || !component[0] || strchr(component, '/') ||
        strchr(component, '\\') || strchr(component, ':')) {
        errno = EINVAL;
        return false;
    }
    if (!win_guest_wide(component, wide, capacity))
        return false;
    if (!wide[0] || !wcscmp(wide, L".") || !wcscmp(wide, L"..")) {
        errno = EINVAL;
        return false;
    }
    return true;
}

static HANDLE win_open_directory_component(HANDLE parent, const WCHAR *name,
                                           DWORD volume)
{
    HANDLE child = win_nt_create(
        parent, name,
        FILE_READ_ATTRIBUTES | FILE_LIST_DIRECTORY | FILE_TRAVERSE |
            FILE_ADD_FILE | FILE_ADD_SUBDIRECTORY,
        FILE_OPEN, FILE_OPEN_REPARSE_POINT, FILE_ATTRIBUTE_NORMAL,
        FILE_SHARE_READ);
    if (child == INVALID_HANDLE_VALUE)
        return child;

    if (!win_check_handle(child, volume, 1, NULL)) {
        CloseHandle(child);
        return INVALID_HANDLE_VALUE;
    }
    return child;
}

static HANDLE win_create_directory_component(HANDLE parent, const WCHAR *name,
                                              DWORD volume)
{
    HANDLE child = win_nt_create(
        parent, name,
        FILE_READ_ATTRIBUTES | FILE_LIST_DIRECTORY | FILE_TRAVERSE |
            FILE_ADD_FILE | FILE_ADD_SUBDIRECTORY,
        FILE_CREATE, FILE_DIRECTORY_FILE, FILE_ATTRIBUTE_DIRECTORY,
        FILE_SHARE_READ);
    if (child == INVALID_HANDLE_VALUE)
        return child;

    if (!win_check_handle(child, volume, 1, NULL)) {
        CloseHandle(child);
        return INVALID_HANDLE_VALUE;
    }
    return child;
}

/* Keep every directory handle in the chain open until the operation ends.
 * Omitting FILE_SHARE_DELETE on these handles prevents ancestors from being
 * renamed or replaced while a descendant handle is in use. */
typedef struct {
    HANDLE handles[66];
    size_t count;
    DWORD volume;
    char leaf[600];
    char full_path[600];
} WinUserParent;

static HANDLE win_parent_current(const WinUserParent *parent)
{
    return parent->count ? parent->handles[parent->count - 1] : INVALID_HANDLE_VALUE;
}

static void win_parent_close(WinUserParent *parent)
{
    /* Handles are process-lifetime cache entries and must not be closed here. */
    parent->count = 0;
}

static bool win_open_user_parent(const char *guest, bool create_dirs,
                                 WinUserParent *parent)
{
    memset(parent, 0, sizeof *parent);
    char rel[600];
    if (!opt.user_dir || !guest_rel(guest, rel, sizeof rel)) {
        errno = EINVAL;
        return false;
    }

    HANDLE root = win_open_user_root(&parent->volume);
    if (root == INVALID_HANDLE_VALUE)
        return false;
    parent->handles[parent->count++] = root;
    snprintf(parent->full_path, sizeof parent->full_path, "%s", rel);

    if (!rel[0])
        return true;

    char *last = strrchr(rel, '/');
    char *leaf_name = rel;
    if (last) {
        *last = 0;
        leaf_name = last + 1;
    }
    if (!leaf_name[0] || strlen(leaf_name) >= sizeof parent->leaf) {
        errno = ENAMETOOLONG;
        return false;
    }
    snprintf(parent->leaf, sizeof parent->leaf, "%s", leaf_name);

    if (last) {
        char prefix[600] = "";
        char *save = NULL;
        for (char *part = strtok_r(rel, "/", &save); part;
             part = strtok_r(NULL, "/", &save)) {
            if (parent->count >= sizeof parent->handles / sizeof *parent->handles) {
                errno = ENAMETOOLONG;
                return false;
            }

            size_t used = strlen(prefix);
            int len = snprintf(prefix + used, sizeof prefix - used, "%s%s",
                               used ? "/" : "", part);
            if (len < 0 || (size_t)len >= sizeof prefix - used) {
                errno = ENAMETOOLONG;
                return false;
            }

            WCHAR name[600];
            if (!win_component_wide(part, name, sizeof name / sizeof *name))
                return false;

            HANDLE next = win_cache_directory(win_parent_current(parent), name,
                                              prefix, create_dirs, parent->volume);
            if (next == INVALID_HANDLE_VALUE)
                return false;
            parent->handles[parent->count++] = next;
        }
    }
    return true;
}

static bool win_open_user_directory(const char *guest, WinUserParent *directory)
{
    if (!win_open_user_parent(guest, false, directory))
        return false;
    if (!directory->leaf[0])
        return true;

    if (directory->count >= sizeof directory->handles / sizeof *directory->handles) {
        errno = ENAMETOOLONG;
        return false;
    }

    WCHAR name[600];
    if (!win_component_wide(directory->leaf, name, sizeof name / sizeof *name))
        return false;
    HANDLE child = win_cache_directory(win_parent_current(directory), name,
                                       directory->full_path, false,
                                       directory->volume);
    if (child == INVALID_HANDLE_VALUE)
        return false;
    directory->handles[directory->count++] = child;
    directory->leaf[0] = 0;
    return true;
}

static HANDLE win_open_user_object(const char *guest, bool create_dirs,
                                   bool create_file, bool exclusive,
                                   ACCESS_MASK access, bool allow_directory,
                                   bool truncate, DWORD *volume_out)
{
    WinUserParent parent;
    if (!win_open_user_parent(guest, create_dirs, &parent))
        return INVALID_HANDLE_VALUE;

    HANDLE directory = win_parent_current(&parent);
    if (!parent.leaf[0]) {
        HANDLE duplicate = INVALID_HANDLE_VALUE;
        if (allow_directory &&
            DuplicateHandle(GetCurrentProcess(), directory, GetCurrentProcess(),
                            &duplicate, 0, FALSE, DUPLICATE_SAME_ACCESS)) {
            if (volume_out)
                *volume_out = parent.volume;
            win_parent_close(&parent);
            return duplicate;
        }
        win_parent_close(&parent);
        errno = EISDIR;
        return INVALID_HANDLE_VALUE;
    }

    WCHAR name[600];
    if (!win_component_wide(parent.leaf, name, sizeof name / sizeof *name)) {
        win_parent_close(&parent);
        return INVALID_HANDLE_VALUE;
    }

    const ULONG open_options = FILE_OPEN_REPARSE_POINT;
    const ULONG create_options = FILE_NON_DIRECTORY_FILE;
    const ULONG share = FILE_SHARE_READ | FILE_SHARE_WRITE;
    HANDLE file;
    if (exclusive) {
        file = win_nt_create(directory, name, access, FILE_CREATE, create_options,
                             FILE_ATTRIBUTE_NORMAL, share);
    } else {
        file = win_nt_create(directory, name, access, FILE_OPEN, open_options,
                             FILE_ATTRIBUTE_NORMAL, share);
        if (file == INVALID_HANDLE_VALUE && create_file && errno == ENOENT) {
            file = win_nt_create(directory, name, access, FILE_CREATE, create_options,
                                 FILE_ATTRIBUTE_NORMAL, share);
            if (file == INVALID_HANDLE_VALUE && errno == EEXIST)
                file = win_nt_create(directory, name, access, FILE_OPEN, open_options,
                                     FILE_ATTRIBUTE_NORMAL, share);
        }
    }

    if (file != INVALID_HANDLE_VALUE) {
        if (!win_check_handle(file, parent.volume, allow_directory ? -1 : 0, NULL)) {
            CloseHandle(file);
            file = INVALID_HANDLE_VALUE;
        } else if (truncate) {
            LARGE_INTEGER zero;
            zero.QuadPart = 0;
            if (!SetFilePointerEx(file, zero, NULL, FILE_BEGIN) || !SetEndOfFile(file)) {
                win_error_errno(GetLastError());
                CloseHandle(file);
                file = INVALID_HANDLE_VALUE;
            }
        }
    }

    if (file != INVALID_HANDLE_VALUE && volume_out)
        *volume_out = parent.volume;
    win_parent_close(&parent);
    return file;
}

static int win_fd_from_handle(HANDLE handle, int flags)
{
    int fd = _open_osfhandle((intptr_t)handle, flags);
    if (fd < 0)
        CloseHandle(handle);
    return fd;
}

int vfs_open(const char *guest, VfsOpenMode mode)
{
    HANDLE handle = INVALID_HANDLE_VALUE;
    int flags = _O_BINARY;
    ACCESS_MASK access = FILE_READ_DATA | FILE_READ_ATTRIBUTES;

    switch (mode) {
    case VFS_OPEN_READ:
        flags |= _O_RDONLY;
        break;
    case VFS_OPEN_UPDATE:
        flags |= _O_RDWR;
        access |= FILE_WRITE_DATA;
        break;
    case VFS_OPEN_WRITE:
        flags |= _O_RDWR;
        access |= FILE_WRITE_DATA;
        break;
    case VFS_OPEN_NEW:
        flags |= _O_RDWR;
        access |= FILE_WRITE_DATA;
        break;
    default:
        errno = EINVAL;
        return -1;
    }

    if (mode == VFS_OPEN_READ) {
        if (opt.user_dir) {
            handle = win_open_user_object(guest, false, false, false,
                                          access, false, false, NULL);
            if (handle != INVALID_HANDLE_VALUE)
                return win_fd_from_handle(handle, flags);
            if (errno != ENOENT)
                return -1;
        }

        char host[700];
        int fd;
        if (!vfs_lookup_game(guest, host, sizeof host))
            return -1;
        fd = _open(host, _O_RDONLY | _O_BINARY);
        return fd;
    }

    if (!opt.user_dir) {
        errno = EACCES;
        return -1;
    }
    bool create_dirs = mode == VFS_OPEN_WRITE || mode == VFS_OPEN_NEW;
    bool create_file = mode == VFS_OPEN_WRITE;
    bool exclusive = mode == VFS_OPEN_NEW;
    bool truncate = mode == VFS_OPEN_WRITE;
    handle = win_open_user_object(guest, create_dirs, create_file, exclusive,
                                  access, false, truncate, NULL);
    return handle == INVALID_HANDLE_VALUE ? -1 : win_fd_from_handle(handle, flags);
}

static bool win_info_from_handle(HANDLE handle, DWORD volume, VfsInfo *info)
{
    BY_HANDLE_FILE_INFORMATION st;
    if (!win_check_handle(handle, volume, -1, &st))
        return false;

    ULARGE_INTEGER size, ticks;
    size.HighPart = st.nFileSizeHigh;
    size.LowPart = st.nFileSizeLow;
    ticks.HighPart = st.ftLastWriteTime.dwHighDateTime;
    ticks.LowPart = st.ftLastWriteTime.dwLowDateTime;

    const uint64_t epoch_delta = 116444736000000000ull;
    info->is_dir = (st.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) != 0;
    info->size = info->is_dir ? 0 : size.QuadPart;
    info->mtime = ticks.QuadPart >= epoch_delta
        ? (int64_t)((ticks.QuadPart - epoch_delta) / 10000000ull) : 0;
    return true;
}

bool vfs_info(const char *guest, VfsInfo *info)
{
    if (opt.user_dir) {
        DWORD volume = 0;
        HANDLE handle = win_open_user_object(guest, false, false, false,
                                              FILE_READ_ATTRIBUTES, true, false, &volume);
        if (handle != INVALID_HANDLE_VALUE) {
            bool ok = win_info_from_handle(handle, volume, info);
            CloseHandle(handle);
            return ok;
        }
        if (errno != ENOENT)
            return false;
    }

    char host[700];
    struct stat st;
    if (!vfs_lookup_game(guest, host, sizeof host) || stat(host, &st))
        return false;
    info->is_dir = S_ISDIR(st.st_mode);
    info->size = (uint64_t)st.st_size;
    info->mtime = (int64_t)st.st_mtime;
    return S_ISREG(st.st_mode) || S_ISDIR(st.st_mode);
}

bool vfs_mkdir(const char *guest)
{
    if (!opt.user_dir) {
        errno = EACCES;
        return false;
    }

    WinUserParent parent;
    if (!win_open_user_parent(guest, true, &parent))
        return false;
    if (!parent.leaf[0]) {
        win_parent_close(&parent);
        errno = EEXIST;
        return false;
    }

    WCHAR name[600];
    if (!win_component_wide(parent.leaf, name, sizeof name / sizeof *name)) {
        win_parent_close(&parent);
        return false;
    }

    HANDLE directory = win_cache_directory(win_parent_current(&parent), name,
                                           parent.full_path, true,
                                           parent.volume);
    bool ok = directory != INVALID_HANDLE_VALUE;
    win_parent_close(&parent);
    return ok;
}

bool vfs_delete(const char *guest)
{
    if (!opt.user_dir) {
        errno = EACCES;
        return false;
    }

    WinUserParent parent;
    if (!win_open_user_parent(guest, false, &parent))
        return false;
    if (!parent.leaf[0]) {
        win_parent_close(&parent);
        errno = EISDIR;
        return false;
    }

    WCHAR name[600];
    if (!win_component_wide(parent.leaf, name, sizeof name / sizeof *name)) {
        win_parent_close(&parent);
        return false;
    }

    HANDLE file = win_nt_create(
        win_parent_current(&parent), name, DELETE | FILE_READ_ATTRIBUTES,
        FILE_OPEN, FILE_OPEN_REPARSE_POINT, FILE_ATTRIBUTE_NORMAL,
        FILE_SHARE_READ | FILE_SHARE_WRITE);
    bool ok = file != INVALID_HANDLE_VALUE;
    if (ok) {
        ok = win_check_handle(file, parent.volume, 0, NULL) && win_mark_delete(file);
        CloseHandle(file);
    }
    win_parent_close(&parent);
    return ok;
}

static bool win_publish_copy_up(HANDLE temp, HANDLE parent, const WCHAR *leaf)
{
    size_t chars = wcslen(leaf);
    if (chars > (MAXDWORD - offsetof(FILE_RENAME_INFO, FileName)) / sizeof(WCHAR)) {
        errno = ENAMETOOLONG;
        return false;
    }
    DWORD bytes = (DWORD)(offsetof(FILE_RENAME_INFO, FileName) + chars * sizeof(WCHAR));
    FILE_RENAME_INFO *rename_info = calloc(1, bytes);
    if (!rename_info) {
        errno = ENOMEM;
        return false;
    }
    rename_info->ReplaceIfExists = FALSE;
    rename_info->RootDirectory = parent;
    rename_info->FileNameLength = (DWORD)(chars * sizeof(WCHAR));
    memcpy(rename_info->FileName, leaf, chars * sizeof(WCHAR));
    bool ok = SetFileInformationByHandle(temp, FileRenameInfo, rename_info, bytes) != 0;
    DWORD error = ok ? ERROR_SUCCESS : GetLastError();
    free(rename_info);
    if (!ok)
        win_error_errno(error);
    return ok;
}

bool vfs_copy_up(const char *guest)
{
    if (!opt.user_dir) {
        errno = EACCES;
        return false;
    }

    HANDLE existing = win_open_user_object(guest, false, false, false,
                                           FILE_READ_ATTRIBUTES, false, false, NULL);
    if (existing != INVALID_HANDLE_VALUE) {
        CloseHandle(existing);
        return true;
    }
    if (errno != ENOENT)
        return false;

    int source_fd = vfs_open(guest, VFS_OPEN_READ);
    if (source_fd < 0)
        return errno == ENOENT;

    WinUserParent parent;
    if (!win_open_user_parent(guest, true, &parent)) {
        _close(source_fd);
        return false;
    }
    if (!parent.leaf[0]) {
        win_parent_close(&parent);
        _close(source_fd);
        errno = EISDIR;
        return false;
    }

    WCHAR leaf_wide[600];
    if (!win_component_wide(parent.leaf, leaf_wide,
                            sizeof leaf_wide / sizeof *leaf_wide)) {
        win_parent_close(&parent);
        _close(source_fd);
        return false;
    }

    WCHAR temp_wide[800];
    HANDLE temp = INVALID_HANDLE_VALUE;
    for (unsigned attempt = 0; attempt < 100; attempt++) {
        char temp_name[760];
        int len = snprintf(temp_name, sizeof temp_name, "%s.copy-up.%lu.%u",
                           parent.leaf, (unsigned long)VFS_GETPID(), attempt);
        if (len < 0 || (size_t)len >= sizeof temp_name) {
            errno = ENAMETOOLONG;
            break;
        }
        if (!win_component_wide(temp_name, temp_wide,
                                sizeof temp_wide / sizeof *temp_wide))
            break;
        temp = win_nt_create(
            win_parent_current(&parent), temp_wide,
            DELETE | FILE_WRITE_DATA | FILE_READ_ATTRIBUTES,
            FILE_CREATE, FILE_NON_DIRECTORY_FILE, FILE_ATTRIBUTE_NORMAL,
            FILE_SHARE_READ | FILE_SHARE_WRITE);
        if (temp != INVALID_HANDLE_VALUE || errno != EEXIST)
            break;
    }
    if (temp == INVALID_HANDLE_VALUE) {
        win_parent_close(&parent);
        _close(source_fd);
        return false;
    }

    bool ok = true;
    char buffer[65536];
    for (;;) {
        int got = _read(source_fd, buffer, sizeof buffer);
        if (got < 0) {
            ok = false;
            break;
        }
        if (!got)
            break;

        int written = 0;
        while (written < got) {
            DWORD amount = 0;
            if (!WriteFile(temp, buffer + written, (DWORD)(got - written),
                           &amount, NULL) || !amount) {
                win_error_errno(GetLastError());
                ok = false;
                break;
            }
            written += (int)amount;
        }
        if (!ok)
            break;
    }
    if (_close(source_fd))
        ok = false;
    if (ok && !FlushFileBuffers(temp)) {
        win_error_errno(GetLastError());
        ok = false;
    }
    if (ok)
        ok = win_publish_copy_up(temp, win_parent_current(&parent), leaf_wide);

    DWORD publish_error = (DWORD)errno;
    if (!ok) {
        win_mark_delete(temp);
        /* A competing writer may have published a valid user override. */
        if (publish_error == EEXIST) {
            HANDLE raced = win_open_user_object(guest, false, false, false,
                                                 FILE_READ_ATTRIBUTES, false, false, NULL);
            if (raced != INVALID_HANDLE_VALUE) {
                CloseHandle(raced);
                ok = true;
            }
        }
    }
    CloseHandle(temp);
    win_parent_close(&parent);
    return ok;
}

static bool win_append_name(char ***names, size_t *count, const char *name)
{
    for (size_t i = 0; i < *count; i++)
        if (!strcasecmp((*names)[i], name))
            return true;

    char **next = realloc(*names, (*count + 1) * sizeof **names);
    if (!next)
        return false;
    *names = next;
    (*names)[*count] = _strdup(name);
    if (!(*names)[*count])
        return false;
    (*count)++;
    return true;
}

static bool win_list_user_into(const char *guest_dir, const char *pattern,
                               char ***names, size_t *count)
{
    WinUserParent directory_chain;
    if (!win_open_user_directory(guest_dir, &directory_chain))
        return false;
    HANDLE directory = win_parent_current(&directory_chain);
    DWORD volume = directory_chain.volume;

    union {
        ULONGLONG alignment;
        BYTE bytes[64 * 1024];
    } buffer;
    FILE_INFO_BY_HANDLE_CLASS info_class = FileIdBothDirectoryRestartInfo;
    bool ok = true;
    for (;;) {
        if (!GetFileInformationByHandleEx(directory, info_class,
                                          buffer.bytes, sizeof buffer.bytes)) {
            DWORD error = GetLastError();
            if (error == ERROR_NO_MORE_FILES)
                break;
            win_error_errno(error);
            ok = false;
            break;
        }
        info_class = FileIdBothDirectoryInfo;

        FILE_ID_BOTH_DIR_INFO *entry = (FILE_ID_BOTH_DIR_INFO *)buffer.bytes;
        for (;;) {
            if (!(entry->FileAttributes & FILE_ATTRIBUTE_REPARSE_POINT) &&
                entry->FileNameLength &&
                entry->FileNameLength % sizeof(WCHAR) == 0) {
                size_t chars = entry->FileNameLength / sizeof(WCHAR);
                if (chars < 600) {
                    WCHAR name_wide[600];
                    memcpy(name_wide, entry->FileName, entry->FileNameLength);
                    name_wide[chars] = 0;
                    if (wcscmp(name_wide, L".") && wcscmp(name_wide, L"..")) {
                        char name[600];
                        if (win_wide_guest(name_wide, chars, name, sizeof name) &&
                            wild_match(pattern, name)) {
                            HANDLE child = win_nt_create(
                                directory, name_wide,
                                FILE_READ_ATTRIBUTES, FILE_OPEN,
                                FILE_OPEN_REPARSE_POINT,
                                FILE_ATTRIBUTE_NORMAL,
                                FILE_SHARE_READ | FILE_SHARE_WRITE);
                            if (child != INVALID_HANDLE_VALUE) {
                                if (win_check_handle(child, volume, -1, NULL))
                                    ok = win_append_name(names, count, name);
                                CloseHandle(child);
                            } else if (errno == ENOMEM) {
                                ok = false;
                            }
                        }
                    }
                }
            }

            if (!ok || !entry->NextEntryOffset)
                break;
            entry = (FILE_ID_BOTH_DIR_INFO *)((BYTE *)entry + entry->NextEntryOffset);
        }
        if (!ok)
            break;
    }

    win_parent_close(&directory_chain);
    return ok;
}

#ifdef S4R_VFS_TESTING
void vfs_test_shutdown(void)
{
    AcquireSRWLockExclusive(&win_dir_cache_lock);
    for (size_t i = 0; i < win_dir_cache_count; i++) {
        if (win_dir_cache[i].handle != INVALID_HANDLE_VALUE)
            CloseHandle(win_dir_cache[i].handle);
    }
    win_dir_cache_count = 0;
    ReleaseSRWLockExclusive(&win_dir_cache_lock);
}
#endif

#endif

uint32_t vfs_attributes(const char *guest)
{
    VfsInfo info;
    if (!vfs_info(guest, &info))
        return 0xffffffffu;
    return info.is_dir ? 0x10 : 0x80;
}

bool vfs_chdir(const char *guest)
{
    char rel[600];
    if (!guest_rel(guest, rel, sizeof rel) || vfs_attributes(guest) != 0x10)
        return false;
    snprintf(cwd, sizeof cwd, "%s%s%s", GUEST_ROOT, rel[0] ? "\\" : "", rel);
    for (char *p = cwd; *p; p++)
        if (*p == '/')
            *p = '\\';
    return true;
}

/* DOS wildcards, case-insensitive; "*.*" matches names without a dot too. */
static bool wild_match(const char *pattern, const char *name)
{
    if (!strcmp(pattern, "*.*"))
        return true;
    for (; *pattern; pattern++, name++) {
        if (*pattern == '*') {
            for (const char *tail = name;; tail++) {
                if (wild_match(pattern + 1, tail))
                    return true;
                if (!*tail)
                    return false;
            }
        }
        if (!*name)
            return false;
        if (*pattern != '?' &&
            tolower((unsigned char)*pattern) != tolower((unsigned char)*name))
            return false;
    }
    return !*name;
}

static void list_into(const char *hostdir, const char *pattern,
                      char ***names, size_t *count)
{
    DIR *dir = opendir(hostdir);
    if (!dir)
        return;
    for (struct dirent *entry; (entry = readdir(dir));) {
        if (!wild_match(pattern, entry->d_name))
            continue;
        bool duplicate = false;
        for (size_t i = 0; i < *count; i++)
            if (!strcasecmp((*names)[i], entry->d_name)) {
                duplicate = true;
                break;
            }
        if (duplicate)
            continue;
        char **next = realloc(*names, (*count + 1) * sizeof **names);
        if (!next)
            break;
        *names = next;
        (*names)[*count] = strdup(entry->d_name);
        if (!(*names)[*count])
            break;
        (*count)++;
    }
    closedir(dir);
}

size_t vfs_find(const char *guest_pattern, char ***names, char *guest_dir,
                size_t dir_size)
{
    *names = NULL;
    size_t count = 0;
    const char *slash = guest_pattern;
    for (const char *p = guest_pattern; *p; p++)
        if (*p == '\\' || *p == '/')
            slash = p + 1;
    const char *pattern = slash;
    char raw_dir[600];
    int len = snprintf(raw_dir, sizeof raw_dir, "%.*s",
                       (int)(slash - guest_pattern), guest_pattern);
    if (len < 0 || (size_t)len >= sizeof raw_dir)
        return 0;
    const char *dir = raw_dir[0] ? raw_dir : ".";
    char rel[600], host[700];
    if (!guest_rel(dir, rel, sizeof rel))
        return 0;
    len = snprintf(guest_dir, dir_size, "%s%s%s\\",
                   GUEST_ROOT, rel[0] ? "\\" : "", rel);
    if (len < 0 || (size_t)len >= dir_size)
        return 0;
    bool allow_game_layer = true;
    if (opt.user_dir && opt.user_dir[0]) {
#ifndef _WIN32
        if (!list_user_into(dir, pattern, names, &count))
            allow_game_layer = errno == ENOENT;
#else
        if (!win_list_user_into(dir, pattern, names, &count))
            allow_game_layer = errno == ENOENT;
#endif
    }
    if (allow_game_layer && match_path(opt.game_dir, rel, host, sizeof host))
        list_into(host, pattern, names, &count);
    return count;
}
