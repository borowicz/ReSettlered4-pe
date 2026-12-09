/* Updates of the launcher program from GitHub, as in ReSettlered II.
 *
 * Two channels: stable reads the latest release, nightly the pre-release tagged
 * "nightly" that the CI makes anew for every push to main (.github/workflows/build.yml).
 * Each release's notes end with a line the CI writes,
 *   <!-- resettlered-build sha=abc1234 time=1733420000 version=v0.2.0 -->
 * so a build knows whether a release is newer than itself: a commit other than its
 * own, made later than its own. A package carries its version in version.txt
 * (tools/package.sh); which channel it follows by default comes from there.
 *
 * The system's curl talks to GitHub (Windows 10 and 11 and macOS ship it, Linux systems
 * nearly always have it), so the program needs no TLS code. It runs as a background process,
 * which opens no console window on Windows and gives no exit code, so curl writes what
 * it fetched and its error message into files.
 *
 * Installing: on Windows the installer runs silently over the installed program and
 * starts it again; the launcher quits at once so the installer can replace its files.
 * On Linux an AppImage is replaced in place and restarted, and an unpacked tar.gz folder
 * is swapped with a new one whose leftover is removed at the next start. On macOS the
 * app is copied out of the DMG next to the old one, the two swap places and the new one
 * is started, as in ReSettlered II. A zip on Windows, or a location this user cannot
 * write, is not replaced: the launcher offers the release's page instead. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdint.h>
#include <limits.h>

#include <SDL3/SDL.h>

#ifndef _WIN32
#include <sys/stat.h>
#include <unistd.h>
#endif

#include "../recomp/recomp.h"
#include "../common/sha256.h"
#include "rt.h"
#include "update.h"

#define API "https://api.github.com/repos/fthomys/ReSettlered4"

#if defined(_WIN32)
#define ASSET_SUFFIX "-windows-x86_64-setup.exe"
#elif defined(__APPLE__) && defined(__aarch64__)
#define ASSET_SUFFIX "-macos-arm64.dmg"
#elif defined(__APPLE__)
#define ASSET_SUFFIX "-macos-x86_64.dmg"
#else
#define LINUX_FOLDERS 1
#define PROGRAM "resettlered4"
#define PACKAGE_FOLDER "ReSettlered4" /* the tar.gz's top folder */
#endif

static SDL_AtomicInt state;
static SDL_Thread *thread;
static int channel;
static char dir[1100];              /* <data folder>/update/ */
static char version[96], page[400], err[600];
static char url[1200], file[1400];
static long long size;
static char asset_sha256[65];

static void fail(const char *fmt, const char *arg)
{
    snprintf(err, sizeof err, fmt, arg ? arg : "");
    rt_log("update: %s", err);
    SDL_SetAtomicInt(&state, UPD_FAILED);
}

static bool parse_asset_digest(const Json *value, char out[65])
{
    return value && value->type == J_STR && strlen(value->str) == 71 &&
           !memcmp(value->str, "sha256:", 7) &&
           sha256_parse_hex(value->str + 7, out);
}

static bool official_asset_url(const char *value)
{
    static const char prefix[] =
        "https://github.com/fthomys/ReSettlered4/releases/download/";
    if (!value || strchr(value, '\\r') || strchr(value, '\\n'))
        return false;
    if (!strncmp(value, prefix, sizeof prefix - 1))
        return value[sizeof prefix - 1] != 0;

    /* S4R_UPDATE_URL is an explicit fixture override used by updater tests.
     * Keep fixtures on GitHub Releases URLs; never allow an arbitrary host. */
    const char *override = SDL_getenv("S4R_UPDATE_URL");
    static const char github[] = "https://github.com/";
    static const char release_path[] = "/releases/download/";
    if (!override || !override[0] || strncmp(value, github, sizeof github - 1))
        return false;

    const char *owner = value + sizeof github - 1;
    const char *repo = strchr(owner, '/');
    const char *release = repo ? strchr(repo + 1, '/') : NULL;
    if (!repo || repo == owner || !release || release == repo + 1 ||
        strncmp(release, release_path, sizeof release_path - 1))
        return false;

    const char *tag_and_asset = release + sizeof release_path - 1;
    const char *asset = strchr(tag_and_asset, '/');
    return asset && asset != tag_and_asset && asset[1] != 0;
}

static bool hash_download(const char *path, char digest[65], uint64_t *file_size)
{
    SDL_IOStream *stream = SDL_IOFromFile(path, "rb");
    if (!stream)
        return false;

    Sha256Context ctx;
    sha256_init(&ctx);
    uint8_t buffer[64 * 1024];
    uint64_t total = 0;
    bool ok = true;

    for (;;) {
        size_t n = SDL_ReadIO(stream, buffer, sizeof buffer);
        SDL_IOStatus status = SDL_GetIOStatus(stream);
        if (n) {
            if (UINT64_MAX - total < (uint64_t)n) {
                ok = false;
                break;
            }
            total += (uint64_t)n;
            sha256_update(&ctx, buffer, n);
        }
        if (status == SDL_IO_STATUS_ERROR || status == SDL_IO_STATUS_NOT_READY ||
            status == SDL_IO_STATUS_READONLY || status == SDL_IO_STATUS_WRITEONLY) {
            ok = false;
            break;
        }
        if (!n) {
            if (status != SDL_IO_STATUS_EOF)
                ok = false;
            break;
        }
    }

    if (!SDL_CloseIO(stream))
        ok = false;
    if (!ok) {
        memset(&ctx, 0, sizeof ctx);
        return false;
    }

    sha256_final(&ctx, digest);
    if (file_size)
        *file_size = total;
    return true;
}

#ifdef LINUX_FOLDERS
static const char *appimage_path(void)
{
    const char *a = SDL_getenv("APPIMAGE");
    return a && a[0] ? a : NULL;
}

/* the program's folder without its last separator */
static void program_folder(char *out, size_t n)
{
    snprintf(out, n, "%s", SDL_GetBasePath());
    size_t len = strlen(out);
    while (len > 1 && out[len - 1] == '/')
        out[--len] = 0;
}
#endif

static const char *asset_suffix(void)
{
#if defined(_WIN32)
    return "-windows-x86_64-setup.exe";
#elif defined(__APPLE__) && defined(__aarch64__)
    return "-macos-arm64.dmg";
#elif defined(__APPLE__)
    return "-macos-x86_64.dmg";
#elif defined(__aarch64__)
    return appimage_path() ? "-linux-aarch64.AppImage" : "-linux-aarch64.tar.gz";
#else
    return appimage_path() ? "-linux-x86_64.AppImage" : "-linux-x86_64.tar.gz";
#endif
}

/* version.txt beside the program, "" without one */
static const char *package_version(void)
{
    static char v[96];
    static bool read;
    if (!read) {
        read = true;
        char path[1200];
        snprintf(path, sizeof path, "%sversion.txt", SDL_GetBasePath());
        char *text = SDL_LoadFile(path, NULL);
        if (text) {
            snprintf(v, sizeof v, "%s", text);
            v[strcspn(v, "\r\n")] = 0;
            SDL_free(text);
        }
    }
    return v;
}

#ifdef __APPLE__
/* the .app around this program, from .../X.app/Contents/Resources/ */
static bool own_bundle(char *out, size_t n)
{
    const char *base = SDL_GetBasePath();
    const char *end = strstr(base, ".app/Contents/Resources");
    if (!end)
        return false;
    snprintf(out, n, "%.*s.app", (int)(end - base), base);
    return strchr(out, '/') != NULL;
}

static SDL_EnumerationResult SDLCALL find_app(void *data, const char *d, const char *name)
{
    size_t len = strlen(name);
    if (len > 4 && !strcmp(name + len - 4, ".app")) {
        snprintf(data, 1400, "%s%s", d, name);
        return SDL_ENUM_SUCCESS;
    }
    return SDL_ENUM_CONTINUE;
}
#endif

bool update_managed(void)
{
    const char *managed = SDL_getenv("RECOMPLAUNCHER");
    return managed && !strcmp(managed, "1");
}

bool update_packaged(void)
{
    return !update_managed() && (SDL_getenv("S4R_UPDATE_URL") || package_version()[0]);
}

int update_default_channel(void)
{
    /* v0.1.0 is a release; nightly-..., and a tag with a hyphen, are pre-releases */
    const char *v = package_version();
    return v[0] == 'v' && !strchr(v, '-') ? UPDATE_STABLE : UPDATE_NIGHTLY;
}

bool update_possible(void)
{
    if (update_managed())
        return false;
    if (SDL_getenv("S4R_UPDATE_URL"))
        return true;            /* a stand-in for tests */
    if (!package_version()[0])
        return false;
#if defined(_WIN32)
    /* the installer leaves its uninstaller next to the program; a zip has none */
    char path[1200];
    snprintf(path, sizeof path, "%sunins000.exe", SDL_GetBasePath());
    return SDL_GetPathInfo(path, NULL);
#elif defined(__APPLE__)
    /* the app from the DMG, in a folder this user can write (Applications for an admin) */
    char bundle[1200];
    if (!own_bundle(bundle, sizeof bundle))
        return false;
    *strrchr(bundle, '/') = 0;
    return access(bundle, W_OK) == 0;
#else
    const char *a = appimage_path();
    if (a) {
        /* the AppImage is replaced by renaming a file next to it */
        char parent[1200];
        snprintf(parent, sizeof parent, "%s", a);
        char *slash = strrchr(parent, '/');
        if (!slash)
            return access(".", W_OK) == 0;
        *slash = 0;
        return access(parent[0] ? parent : "/", W_OK) == 0;
    }
    char base[1200], parent[1200];
    program_folder(base, sizeof base);
    snprintf(parent, sizeof parent, "%s", base);
    char *slash = strrchr(parent, '/');
    if (!slash || slash == parent)
        return false;
    *slash = 0;
    return access(base, W_OK) == 0 && access(parent, W_OK) == 0;
#endif
}

/* Runs a program and waits for it; false when it could not start. */
static bool run(const char *const *args)
{
    SDL_PropertiesID props = SDL_CreateProperties();
    SDL_SetPointerProperty(props, SDL_PROP_PROCESS_CREATE_ARGS_POINTER, (void *)args);
#ifdef _WIN32
    /* no console window for curl on Windows */
    SDL_SetBooleanProperty(props, SDL_PROP_PROCESS_CREATE_BACKGROUND_BOOLEAN, true);
#else
    /* BACKGROUND double-forks on POSIX so SDL_WaitProcess would block forever */
    SDL_SetNumberProperty(props, SDL_PROP_PROCESS_CREATE_STDOUT_NUMBER, SDL_PROCESS_STDIO_NULL);
    SDL_SetNumberProperty(props, SDL_PROP_PROCESS_CREATE_STDERR_NUMBER, SDL_PROCESS_STDIO_NULL);
#endif
    SDL_Process *p = SDL_CreateProcessWithProperties(props);
    SDL_DestroyProperties(props);
    if (!p)
        return false;
    SDL_WaitProcess(p, true, NULL);
    SDL_DestroyProcess(p);
    return true;
}

/* Fetches from into out with the system's curl, waiting for it; false with the
 * reason in e. accept: the Accept header's value. */
static bool net_fetch(const char *from, const char *out, const char *accept, char *e, size_t esz)
{
    char errfile[1300];
    snprintf(errfile, sizeof errfile, "%s.err", out);
    SDL_RemovePath(out);
    SDL_RemovePath(errfile);
    char header[200];
    snprintf(header, sizeof header, "Accept: %s", accept);
    const char *args[] = {"curl", "-fsSL", "--connect-timeout", "15", "-A", "ReSettlered4",
                          "-H", header, "-o", out, "--stderr", errfile, from, NULL};
    if (!run(args)) {
        snprintf(e, esz, "curl: %s", SDL_GetError());
        return false;
    }
    SDL_PathInfo info;
    bool ok = SDL_GetPathInfo(out, &info) && info.size > 0;
    char *msg = ok ? NULL : SDL_LoadFile(errfile, NULL);
    if (!ok) {
        if (msg)
            msg[strcspn(msg, "\r\n")] = 0;
        snprintf(e, esz, "%s", msg && msg[0] ? msg : "curl gave nothing");
    }
    SDL_free(msg);
    SDL_RemovePath(errfile);
    return ok;
}

/* false with err set when nothing came */
static bool fetch(const char *from, const char *out, bool json)
{
    char e[600];
    if (net_fetch(from, out, json ? "application/vnd.github+json" : "*/*", e, sizeof e))
        return true;
    fail("%s", e);
    return false;
}

static int SDLCALL check_thread(void *data)
{
    (void)data;
    const char *base = SDL_getenv("S4R_UPDATE_URL");
    snprintf(url, sizeof url, "%s/releases/%s", base ? base : API, channel == UPDATE_NIGHTLY ? "tags/nightly" : "latest");
    char out[1200];
    snprintf(out, sizeof out, "%srelease.json", dir);
    if (!fetch(url, out, true))
        return 0;
    size_t text_size = 0;
    char *text = SDL_LoadFile(out, &text_size);
    char perr[200];
    snprintf(perr, sizeof perr, "%s", SDL_GetError());
    Json *j = text ? json_parse_n(text, text_size, perr, sizeof perr) : NULL;
    SDL_free(text);
    if (!j) {
        fail("GitHub's answer: %s", perr);
        return 0;
    }
    const Json *body = json_get(j, "body"), *assets = json_get(j, "assets"), *html = json_get(j, "html_url");
    const char *mark = body && body->type == J_STR ? strstr(body->str, "resettlered-build ") : NULL;
    char sha[16] = "";
    long long t = 0;
    version[0] = 0;
    snprintf(page, sizeof page, "%s", html && html->type == J_STR ? html->str : "");
    if (!mark || sscanf(mark, "resettlered-build sha=%15s time=%lld version=%95s", sha, &t, version) != 3) {
        json_free(j);
        fail("%s", "the release does not say which build it is");
        return 0;
    }
    url[0] = 0;
    asset_sha256[0] = 0;
    size = 0;
    unsigned matches = 0;
    bool malformed_asset = false;
    const char *suffix = asset_suffix();
    size_t suflen = strlen(suffix);
    for (size_t i = 0; assets && assets->type == J_ARR && i < assets->n; i++) {
        const Json *asset = assets->items[i];
        const Json *name = json_get(asset, "name");
        size_t len = name && name->type == J_STR ? strlen(name->str) : 0;
        if (len <= suflen || strcmp(name->str + len - suflen, suffix))
            continue;

        matches++;
        if (matches > 1 || strpbrk(name->str, "/\\") || strstr(name->str, "..")) {
            malformed_asset = true;
            continue;
        }

        const Json *link = json_get(asset, "browser_download_url");
        const Json *asset_size = json_get(asset, "size");
        const Json *digest = json_get(asset, "digest");
        char parsed_digest[65];
        if (!link || link->type != J_STR || !official_asset_url(link->str) ||
            !asset_size || asset_size->type != J_NUM ||
            asset_size->num <= 0.0 || asset_size->num > 9007199254740991.0 ||
            (double)(long long)asset_size->num != asset_size->num ||
            !parse_asset_digest(digest, parsed_digest)) {
            malformed_asset = true;
            continue;
        }

        int url_len = snprintf(url, sizeof url, "%s", link->str);
        int file_len = snprintf(file, sizeof file, "%s%s", dir, name->str);
        if (url_len < 0 || (size_t)url_len >= sizeof url ||
            file_len < 0 || (size_t)file_len >= sizeof file) {
            malformed_asset = true;
            url[0] = 0;
            file[0] = 0;
            continue;
        }

        size = (long long)asset_size->num;
        memcpy(asset_sha256, parsed_digest, sizeof asset_sha256);
    }
    if (malformed_asset || matches != 1 || !url[0]) {
        json_free(j);
        fail("%s", matches > 1 || malformed_asset ?
             "the release has missing, duplicate or invalid asset integrity metadata" :
             "the release has no supported update asset");
        return 0;
    }
    json_free(j);
    /* the same commit, or one older than this build: nothing to do */
    size_t own = strcspn(rt_revision, "+");
    bool same = own >= 7 && !strncmp(sha, rt_revision, own < strlen(sha) ? own : strlen(sha));
    rt_log("update: %s offers %s (%s), this is %s", channel == UPDATE_NIGHTLY ? "nightly" : "stable", version, sha,
           rt_revision);
    SDL_SetAtomicInt(&state, same || t <= rt_revision_time || !url[0] ? UPD_CURRENT : UPD_AVAILABLE);
    return 0;
}

static bool start_detached(const char *const *args)
{
    SDL_PropertiesID props = SDL_CreateProperties();
    SDL_SetPointerProperty(props, SDL_PROP_PROCESS_CREATE_ARGS_POINTER, (void *)args);
    SDL_SetBooleanProperty(props, SDL_PROP_PROCESS_CREATE_BACKGROUND_BOOLEAN, true);
    SDL_Process *p = SDL_CreateProcessWithProperties(props);
    SDL_DestroyProperties(props);
    if (!p)
        return false;
    SDL_DestroyProcess(p);      /* it runs on after this program quits */
    return true;
}

#ifdef LINUX_FOLDERS
/* where an update unpacks, and the folder it moves the old version to */
static void swap_folders(char *staging, size_t sn, char *old, size_t on)
{
    char base[1200];
    program_folder(base, sizeof base);
    const char *name = strrchr(base, '/');
    snprintf(staging, sn, "%.*s/.%s.update", (int)(name - base), base, name + 1);
    snprintf(old, on, "%s.old", base);
}

static void remove_tree(const char *path)
{
    const char *args[] = {"rm", "-rf", path, NULL};
    if (SDL_GetPathInfo(path, NULL))
        run(args);
}
#endif

void update_tidy(void)
{
#ifdef LINUX_FOLDERS
    if (update_managed() || !package_version()[0] || appimage_path())
        return;
    char staging[1300], old[1300];
    swap_folders(staging, sizeof staging, old, sizeof old);
    remove_tree(staging);
    remove_tree(old);
#endif
}

static bool install(void)
{
#if defined(_WIN32)
    /* /RELAUNCH=1 makes packaging/windows/installer.iss start the program after a
     * silent install */
    const char *args[] = {file, "/SILENT", "/SUPPRESSMSGBOXES", "/NORESTART", "/SP-", "/CLOSEAPPLICATIONS",
                          "/RELAUNCH=1", NULL};
    if (!start_detached(args)) {
        fail("cannot start the installer: %s", SDL_GetError());
        return false;
    }
    return true;
#elif defined(__APPLE__)
    char bundle[1200], mnt[1200], app[1400] = "", fresh[1300], old[1300];
    if (!own_bundle(bundle, sizeof bundle)) {
        fail("%s", "this program is not inside an app");
        return false;
    }
    snprintf(mnt, sizeof mnt, "%smnt", dir);
    snprintf(fresh, sizeof fresh, "%s.new", bundle);
    snprintf(old, sizeof old, "%s.old", bundle);
    SDL_CreateDirectory(mnt);
    const char *attach[] = {"hdiutil", "attach", "-nobrowse", "-readonly", "-noautoopen", "-mountpoint", mnt, file,
                            NULL};
    const char *detach[] = {"hdiutil", "detach", "-quiet", mnt, NULL};
    const char *rm_fresh[] = {"rm", "-rf", fresh, NULL}, *rm_old[] = {"rm", "-rf", old, NULL};
    run(rm_fresh);
    run(rm_old);
    if (!run(attach) || !SDL_EnumerateDirectory(mnt, find_app, app) || !app[0]) {
        run(detach);
        fail("%s", "cannot open the downloaded DMG");
        return false;
    }
    const char *copy[] = {"ditto", app, fresh, NULL};
    bool copied = run(copy);
    run(detach);
    if (!copied || !SDL_GetPathInfo(fresh, NULL) || rename(bundle, old)) {
        fail("cannot replace %s", bundle);
        return false;
    }
    if (rename(fresh, bundle)) {
        /* the old app steps back in, or the player is left without one */
        rename(old, bundle);
        fail("cannot replace %s", bundle);
        return false;
    }
    run(rm_old);
    const char *open[] = {"open", "-n", bundle, NULL};
    start_detached(open);
    return true;
#else
    const char *target = appimage_path();
    if (target) {
        if (chmod(file, 0755) || rename(file, target)) {
            SDL_RemovePath(file);
            fail("cannot replace %s", target);
            return false;
        }
        const char *args[] = {target, NULL};
        start_detached(args);
        return true;
    }
    char base[1200], staging[1300], old[1300], fresh[1400], program[1300];
    program_folder(base, sizeof base);
    swap_folders(staging, sizeof staging, old, sizeof old);
    remove_tree(staging);
    remove_tree(old);
    SDL_CreateDirectory(staging);
    const char *unpack[] = {"tar", "-xzf", file, "-C", staging, NULL};
    snprintf(fresh, sizeof fresh, "%s/%s", staging, PACKAGE_FOLDER);
    snprintf(program, sizeof program, "%s/%s", fresh, PROGRAM);
    if (!run(unpack) || !SDL_GetPathInfo(program, NULL)) {
        fail("%s", "cannot unpack the download");
        return false;
    }
    /* a running program may lose its folder on Linux: what it has open stays */
    if (rename(base, old) != 0) {
        fail("cannot move %s", base);
        return false;
    }
    if (rename(fresh, base) != 0) {
        rename(old, base);
        fail("cannot put the new version into %s", base);
        return false;
    }
    snprintf(program, sizeof program, "%s/%s", base, PROGRAM);
    const char *args[] = {program, NULL};
    start_detached(args);
    return true;
#endif
}

static int SDLCALL install_thread(void *data)
{
    (void)data;
    if (!fetch(url, file, false))
        return 0;

    char actual_digest[65];
    uint64_t downloaded_size = 0;
    if (!asset_sha256[0] || size <= 0 ||
        !hash_download(file, actual_digest, &downloaded_size) ||
        downloaded_size != (uint64_t)size ||
        strcmp(actual_digest, asset_sha256)) {
        SDL_RemovePath(file);
        fail("%s", "the downloaded update failed its SHA-256 integrity check");
        return 0;
    }

    SDL_SetAtomicInt(&state, UPD_INSTALLING);
    rt_log("update: installing %s", version);
    if (install())
        SDL_SetAtomicInt(&state, UPD_RESTART);
    return 0;
}

static void start(SDL_ThreadFunction fn, UpdateState s)
{
    if (thread)
        return;
    SDL_SetAtomicInt(&state, s);
    thread = SDL_CreateThread(fn, "update", NULL);
    if (!thread)
        fail("cannot start a thread: %s", SDL_GetError());
}

void update_check(int ch, const char *data_dir)
{
    if (ch == UPDATE_OFF || thread || update_managed())
        return;
    channel = ch;
    snprintf(dir, sizeof dir, "%s/update/", data_dir);
    SDL_CreateDirectory(dir);
    start(check_thread, UPD_CHECKING);
}

void update_start(void)
{
    if (update_state() != UPD_AVAILABLE || !update_possible())
        return;
#ifdef LINUX_FOLDERS
    /* next to the AppImage, so the finished file can be renamed over it */
    const char *a = appimage_path();
    if (a)
        snprintf(file, sizeof file, "%s.update", a);
#endif
    start(install_thread, UPD_DOWNLOADING);
}

UpdateState update_state(void)
{
    UpdateState s = SDL_GetAtomicInt(&state);
    if (thread && s != UPD_CHECKING && s != UPD_DOWNLOADING && s != UPD_INSTALLING) {
        SDL_WaitThread(thread, NULL);
        thread = NULL;
    }
    return s;
}

const char *update_version(void) { return version; }
const char *update_page(void) { return page; }
const char *update_error(void) { return err; }

bool update_downloaded(long long *done, long long *total)
{
    SDL_PathInfo info;
    if (SDL_GetAtomicInt(&state) != UPD_DOWNLOADING || size <= 0 || !SDL_GetPathInfo(file, &info))
        return false;
    *done = (long long)info.size;
    *total = size;
    return true;
}
