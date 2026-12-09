/* Guest filesystem access. Writable user data is resolved relative to a
 * directory handle on POSIX; guest components are never followed as symlinks. */
#include <ctype.h>
#include <dirent.h>
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/stat.h>
#ifdef _WIN32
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
    for (struct dirent *entry; (entry = readdir(dir));) {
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

#else /* _WIN32: path-based fallback; hardened reparse-point handling is separate. */

static bool legacy_lookup(const char *guest, char *host, size_t n)
{
    char rel[600];
    if (!guest_rel(guest, rel, sizeof rel))
        return false;
    if (opt.user_dir && match_path(opt.user_dir, rel, host, n))
        return true;
    return match_path(opt.game_dir, rel, host, n);
}

static void legacy_make_dirs(char *path)
{
    for (char *p = path + 1; *p; p++)
        if (*p == '/') {
            *p = 0;
            mkdir(path);
            *p = '/';
        }
}

static bool legacy_write_path(const char *guest, char *host, size_t n)
{
    char rel[600];
    if (!opt.user_dir || !guest_rel(guest, rel, sizeof rel))
        return false;
    int len = snprintf(host, n, "%s/%s", opt.user_dir, rel);
    if (len < 0 || (size_t)len >= n)
        return false;
    legacy_make_dirs(host);
    return true;
}

int vfs_open(const char *guest, VfsOpenMode mode)
{
    char host[700];
    int flags;
    switch (mode) {
    case VFS_OPEN_READ:
        if (!legacy_lookup(guest, host, sizeof host))
            return -1;
        flags = _O_RDONLY | _O_BINARY;
        break;
    case VFS_OPEN_UPDATE:
        if (!legacy_write_path(guest, host, sizeof host))
            return -1;
        flags = _O_RDWR | _O_BINARY;
        break;
    case VFS_OPEN_WRITE:
        if (!legacy_write_path(guest, host, sizeof host))
            return -1;
        flags = _O_RDWR | _O_CREAT | _O_TRUNC | _O_BINARY;
        break;
    case VFS_OPEN_NEW:
        if (!legacy_write_path(guest, host, sizeof host))
            return -1;
        flags = _O_RDWR | _O_CREAT | _O_EXCL | _O_BINARY;
        break;
    default:
        errno = EINVAL;
        return -1;
    }
    return _open(host, flags, _S_IREAD | _S_IWRITE);
}

bool vfs_info(const char *guest, VfsInfo *info)
{
    char host[700];
    struct stat st;
    if (!legacy_lookup(guest, host, sizeof host) || stat(host, &st))
        return false;
    info->is_dir = S_ISDIR(st.st_mode);
    info->size = (uint64_t)st.st_size;
    info->mtime = (int64_t)st.st_mtime;
    return S_ISREG(st.st_mode) || S_ISDIR(st.st_mode);
}

bool vfs_mkdir(const char *guest)
{
    char host[700];
    return legacy_write_path(guest, host, sizeof host) &&
           (!mkdir(host) || errno == EEXIST);
}

bool vfs_delete(const char *guest)
{
    char host[700];
    return legacy_write_path(guest, host, sizeof host) && !remove(host);
}

bool vfs_copy_up(const char *guest)
{
    char host[700], src[700], temp[800];
    if (!legacy_write_path(guest, host, sizeof host))
        return false;
    struct stat st;
    if (!stat(host, &st))
        return true;
    if (errno != ENOENT)
        return false;
    if (!legacy_lookup(guest, src, sizeof src) || !strcmp(src, host))
        return true;
    FILE *in = fopen(src, "rb");
    if (!in)
        return false;
    FILE *out = NULL;
    for (unsigned attempt = 0; attempt < 100; attempt++) {
        int len = snprintf(temp, sizeof temp, "%s.copy-up.%lu.%u",
                           host, (unsigned long)VFS_GETPID(), attempt);
        if (len < 0 || (size_t)len >= sizeof temp) {
            errno = ENAMETOOLONG;
            break;
        }
        out = fopen(temp, "wbx");
        if (out || errno != EEXIST)
            break;
    }
    if (!out) {
        fclose(in);
        return false;
    }
    bool ok = true;
    char buffer[65536];
    for (;;) {
        size_t got = fread(buffer, 1, sizeof buffer, in);
        if (got && fwrite(buffer, 1, got, out) != got) {
            ok = false;
            break;
        }
        if (ferror(in)) {
            ok = false;
            break;
        }
        if (feof(in))
            break;
        if (!got) {
            ok = false;
            break;
        }
    }
    if (fflush(out))
        ok = false;
    if (fclose(in))
        ok = false;
    if (fclose(out))
        ok = false;
    if (ok && rename(temp, host))
        ok = false;
    if (!ok)
        remove(temp);
    return ok;
}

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
#ifndef _WIN32
    (void)list_user_into(dir, pattern, names, &count);
#else
    if (opt.user_dir && match_path(opt.user_dir, rel, host, sizeof host))
        list_into(host, pattern, names, &count);
#endif
    if (match_path(opt.game_dir, rel, host, sizeof host))
        list_into(host, pattern, names, &count);
    return count;
}
