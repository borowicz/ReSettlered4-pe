/* The game's file system: paths below GUEST_ROOT come from the user folder, which takes
 * every write, then the game folder, only ever read; names match without case everywhere. */
#include <ctype.h>
#include <dirent.h>
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/stat.h>
#ifdef _WIN32
#include <process.h>
#define VFS_GETPID _getpid
#else
#include <unistd.h>
#define VFS_GETPID getpid
#endif

#include "rt.h"

static char cwd[640] = GUEST_ROOT "\\Exe";

const char *vfs_cwd(void) { return cwd; }

/* rel below the root, with '/' separators, or NULL if outside it */
static bool guest_rel(const char *path, char *rel, size_t n)
{
    char full[1024];
    int len;
    if (isalpha((unsigned char)path[0]) && path[1] == ':')
        len = snprintf(full, sizeof full, "%s", path);
    else if (path[0] == '\\' || path[0] == '/')
        len = snprintf(full, sizeof full, "C:%s", path);  /* the root's drive */
    else
        len = snprintf(full, sizeof full, "%s\\%s", cwd, path);
    /* a cut-off path would name another file */
    if (len < 0 || (size_t)len >= sizeof full)
        return false;
    size_t rl = strlen(GUEST_ROOT);
    if (strncasecmp(full, GUEST_ROOT, rl) || (full[rl] && full[rl] != '\\' && full[rl] != '/'))
        return false;
    /* split into parts, resolving "." and ".." */
    char *parts[64];
    int np = 0;
    char buf[1024];
    snprintf(buf, sizeof buf, "%s", full + rl);
    for (char *save = NULL, *p = strtok_r(buf, "\\/", &save); p; p = strtok_r(NULL, "\\/", &save)) {
        if (!strcmp(p, "."))
            continue;
        if (!strcmp(p, "..")) {
            if (np)
                np--;
            continue;
        }
        if (np == 64)
            return false;
        parts[np++] = p;
    }
    size_t o = 0;
    rel[0] = 0;
    for (int i = 0; i < np; i++)
        o += (size_t)snprintf(rel + o, o < n ? n - o : 0, "%s%s", i ? "/" : "", parts[i]);
    return o < n;
}

/* dir/rel with every part matched case-insensitively; parts that do not
 * exist are appended as given. Returns whether the whole path exists. */
static bool match_path(const char *dir, const char *rel, char *out, size_t n)
{
    snprintf(out, n, "%s", dir);
    /* the user folder may not exist yet: then not even the root is there */
    struct stat st;
    bool exists = !stat(dir, &st) && S_ISDIR(st.st_mode);
    char buf[600];
    snprintf(buf, sizeof buf, "%s", rel);
    for (char *save = NULL, *p = strtok_r(buf, "/", &save); p; p = strtok_r(NULL, "/", &save)) {
        const char *name = p;
        if (exists) {
            DIR *d = opendir(out);
            bool found = false;
            if (d) {
                for (struct dirent *e; (e = readdir(d));)
                    if (!strcasecmp(e->d_name, p)) {
                        size_t l = strlen(out);
                        snprintf(out + l, n - l, "/%s", e->d_name);
                        found = true;
                        break;
                    }
                closedir(d);
            }
            if (found)
                continue;
            exists = false;
        }
        size_t l = strlen(out);
        snprintf(out + l, n - l, "/%s", name);
    }
    return exists;
}

bool vfs_lookup(const char *guest, char *host, size_t n)
{
    char rel[600];
    if (!guest_rel(guest, rel, sizeof rel))
        return false;
    if (opt.user_dir && match_path(opt.user_dir, rel, host, n))
        return true;
    return match_path(opt.game_dir, rel, host, n);
}

bool vfs_lookup_game(const char *guest, char *host, size_t n)
{
    char rel[600];
    return guest_rel(guest, rel, sizeof rel) && match_path(opt.game_dir, rel, host, n);
}

static void make_dirs(char *path)
{
    for (char *p = path + 1; *p; p++)
        if (*p == '/') {
            *p = 0;
#ifdef _WIN32
            mkdir(path);
#else
            mkdir(path, 0755);
#endif
            *p = '/';
        }
}

bool vfs_write_path(const char *guest, char *host, size_t n)
{
    char rel[600];
    if (!opt.user_dir) {
        /* only a headless run without --user-dir gets here (main.c) */
        rt_log("cannot write %s: no user folder (--user-dir)", guest);
        return false;
    }
    if (!guest_rel(guest, rel, sizeof rel))
        return false;
    match_path(opt.user_dir, rel, host, n);
    make_dirs(host);
    return true;
}

/* FILE_ATTRIBUTE_* of a guest path, or 0xffffffff */
uint32_t vfs_attributes(const char *guest)
{
    char host[700];
    struct stat st;
    if (!vfs_lookup(guest, host, sizeof host) || stat(host, &st))
        return 0xffffffffu;
    return S_ISDIR(st.st_mode) ? 0x10 : 0x80;   /* DIRECTORY, NORMAL */
}

/* SetCurrentDirectory: only directories below the root exist */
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

/* DOS wildcards, case-insensitive; "*.*" matches names without a dot too */
static bool wild_match(const char *pat, const char *s)
{
    if (!strcmp(pat, "*.*"))
        return true;
    for (; *pat; pat++, s++) {
        if (*pat == '*') {
            for (const char *t = s;; t++) {
                if (wild_match(pat + 1, t))
                    return true;
                if (!*t)
                    return false;
            }
        }
        if (!*s)
            return false;
        if (*pat != '?' && tolower((unsigned char)*pat) != tolower((unsigned char)*s))
            return false;
    }
    return !*s;
}

static void list_into(const char *hostdir, const char *pat, char ***names, size_t *n)
{
    DIR *d = opendir(hostdir);
    if (!d)
        return;
    for (struct dirent *e; (e = readdir(d));) {
        if (!wild_match(pat, e->d_name))
            continue;
        bool dup = false;
        for (size_t i = 0; i < *n && !dup; i++)
            dup = !strcasecmp((*names)[i], e->d_name);
        if (dup)
            continue;
        *names = realloc(*names, (*n + 1) * sizeof **names);
        (*names)[(*n)++] = strdup(e->d_name);
    }
    closedir(d);
}

size_t vfs_find(const char *guest_pattern, char ***names, char *guest_dir, size_t dirn)
{
    *names = NULL;
    size_t n = 0;
    const char *slash = guest_pattern;
    for (const char *p = guest_pattern; *p; p++)
        if (*p == '\\' || *p == '/')
            slash = p + 1;
    const char *pat = slash;
    snprintf(guest_dir, dirn, "%.*s", (int)(slash - guest_pattern), guest_pattern);
    char rel[600], host[700];
    const char *dir = guest_dir[0] ? guest_dir : ".";
    if (!guest_rel(dir, rel, sizeof rel))
        return 0;
    if (opt.user_dir && match_path(opt.user_dir, rel, host, sizeof host))
        list_into(host, pat, names, &n);
    if (match_path(opt.game_dir, rel, host, sizeof host))
        list_into(host, pat, names, &n);
    return n;
}

/* Create the copy-up temporary beside the destination, without ever
 * truncating an existing file. The exclusive mode also avoids collisions
 * between simultaneous copy-up operations in this process. */
static FILE *open_copy_up_temp(const char *host, char *temp, size_t n)
{
    for (unsigned attempt = 0; attempt < 100; attempt++) {
        int len = snprintf(temp, n, "%s.copy-up.%lu.%u", host,
                           (unsigned long)VFS_GETPID(), attempt);
        if (len < 0 || (size_t)len >= n) {
            errno = ENAMETOOLONG;
            return NULL;
        }
        FILE *out = fopen(temp, "wbx");
        if (out)
            return out;
        if (errno != EEXIST)
            return NULL;
    }
    errno = EEXIST;
    return NULL;
}

bool vfs_copy_up(const char *guest, char *host, size_t n)
{
    char src[700], temp[800];
    if (!vfs_write_path(guest, host, n))
        return false;

    struct stat st;
    if (!stat(host, &st))
        return true;
    if (errno != ENOENT)
        return false;

    /* A file not present in the game layer is a new file, not a failed copy. */
    if (!vfs_lookup(guest, src, sizeof src) || !strcmp(src, host))
        return true;

    FILE *in = fopen(src, "rb");
    if (!in)
        return false;
    FILE *out = open_copy_up_temp(host, temp, sizeof temp);
    if (!out) {
        fclose(in);
        return false;
    }

    bool ok = true;
    char buf[65536];
    for (;;) {
        size_t got = fread(buf, 1, sizeof buf, in);
        if (got && fwrite(buf, 1, got, out) != got) {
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

bool vfs_mkdir(const char *guest)
{
    char host[700];
    if (!vfs_write_path(guest, host, sizeof host))
        return false;
#ifdef _WIN32
    return !mkdir(host) || errno == EEXIST;
#else
    return !mkdir(host, 0755) || errno == EEXIST;
#endif
}

/* only the user folder's copy can go: the game folder is never touched */
bool vfs_delete(const char *guest)
{
    char host[700];
    struct stat st;
    if (!vfs_write_path(guest, host, sizeof host) || stat(host, &st))
        return false;
    return !remove(host);
}
