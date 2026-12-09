/* Local Discord IPC runs on a worker so the desktop client cannot stall the game. */
#include <errno.h>
#include <limits.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#else
#include <poll.h>
#include <sys/socket.h>
#include <sys/un.h>
#include <unistd.h>
#endif

#include <SDL3/SDL.h>

#include "patchlist.h"

#define CLIENT_ID "1579965924369244344"
#define RETRY_MS 20000
#define TICK_MS 250
#define TEXT_SIZE 128

enum { OP_HANDSHAKE, OP_FRAME, OP_CLOSE, OP_PING, OP_PONG };

typedef struct {
    bool enabled;
    const char *details;
    char map[TEXT_SIZE];
    int64_t start;
    unsigned version;
} Activity;

static SDL_Mutex *lock;
static Activity wanted;

static const struct {
    const char *menu, *single, *campaign, *multi;
} labels[] = {
    [0] = {"In the main menu", "Single player", "Campaign", "Multiplayer"},
    [1] = {"Im Hauptmenü", "Einzelspieler", "Kampagne", "Mehrspieler"},
    [2] = {"Dans le menu principal", "Partie solo", "Campagne", "Multijoueur"},
    [3] = {"En el menú principal", "Un jugador", "Campaña", "Multijugador"},
    [4] = {"Nel menu principale", "Giocatore singolo", "Campagna", "Multigiocatore"},
    [5] = {"W menu głównym", "Gra jednoosobowa", "Kampania", "Gra wieloosobowa"},
    [8] = {"I huvudmenyn", "En spelare", "Kampanj", "Flera spelare"},
    [9] = {"I hovedmenuen", "Enkeltspiller", "Kampagne", "Flerspiller"},
    [10] = {"I hovedmenyen", "Enspiller", "Kampanje", "Flerspiller"},
    [11] = {"A főmenüben", "Egyjátékos mód", "Kampány", "Többjátékos mód"},
    [13] = {"V hlavní nabídce", "Hra pro jednoho", "Kampaň", "Hra pro více hráčů"},
    [14] = {"Päävalikossa", "Yksinpeli", "Kampanja", "Moninpeli"},
    [16] = {"В главном меню", "Одиночная игра", "Кампания", "Сетевая игра"},
};

static void map_name(char out[TEXT_SIZE], const char *path, unsigned language)
{
    size_t len = strlen(path);
    if (len <= 4 || SDL_strcasecmp(path + len - 4, ".map"))
        return;
    len -= 4;
    size_t ascii = 0;
    while (ascii < len && (unsigned char)path[ascii] < 0x80)
        ascii++;
    if (ascii == len) {
        size_t keep = SDL_min(len, TEXT_SIZE - 1);
        memcpy(out, path, keep);
        out[keep] = 0;
        return;
    }

    static const char *const encodings[] = {
        [5] = "CP1250", [6] = "CP949", [7] = "CP950", [11] = "CP1250", [12] = "CP1255",
        [13] = "CP1250", [16] = "CP1251", [17] = "CP874", [18] = "CP932",
    };
    const char *encoding = language < SDL_arraysize(encodings) ? encodings[language] : NULL;
    char *utf8 = SDL_iconv_string("UTF-8", encoding ? encoding : "CP1252", path, len);
    if (utf8) {
        SDL_utf8strlcpy(out, utf8, TEXT_SIZE);
        SDL_free(utf8);
    } else {
        out[0] = 0;
    }
}

void discord_scene(unsigned language, const char *type, const char *path)
{
    if (!lock)
        return;
    unsigned lang = language < SDL_arraysize(labels) && labels[language].menu ? language : 0;
    const char *details = labels[lang].menu;
    char map[TEXT_SIZE] = "";
    int64_t start = 0;
    if (type) {
        details = labels[lang].single;
        if (SDL_strcasestr(path, "\\Campaign\\") || SDL_strcasestr(path, "/Campaign/"))
            details = labels[lang].campaign;
        else if (SDL_strcasestr(type, "multiplayer"))
            details = labels[lang].multi;
        const char *base = path;
        for (const char *p = path; *p; p++)
            if (*p == '\\' || *p == '/')
                base = p + 1;
        map_name(map, base, language);
        start = time(NULL);
    }
    SDL_LockMutex(lock);
    if (wanted.details != details || type) {
        wanted.details = details;
        memcpy(wanted.map, map, sizeof map);
        wanted.start = start;
        wanted.version++;
    }
    SDL_UnlockMutex(lock);
}

void discord_set_enabled(bool enabled)
{
    if (!lock)
        return;
    SDL_LockMutex(lock);
    if (enabled != wanted.enabled) {
        wanted.enabled = enabled;
        wanted.version++;
    }
    SDL_UnlockMutex(lock);
}

#ifdef _WIN32
typedef HANDLE Conn;
#define NO_CONN INVALID_HANDLE_VALUE

static Conn conn_open(const char *path)
{
    return CreateFileA(path, GENERIC_READ | GENERIC_WRITE, 0, NULL, OPEN_EXISTING, 0, NULL);
}

static void conn_close(Conn c)
{
    CloseHandle(c);
}

static bool conn_write(Conn c, const void *p, size_t n)
{
    DWORD w;
    return WriteFile(c, p, (DWORD)n, &w, NULL) && w == n;
}

/* A synchronous pipe can only be polled with PeekNamedPipe. */
static int conn_wait(Conn c, int timeout_ms)
{
    uint64_t end = SDL_GetTicks() + (uint64_t)timeout_ms;
    for (;;) {
        DWORD avail;
        if (!PeekNamedPipe(c, NULL, 0, NULL, &avail, NULL))
            return -1;
        if (avail)
            return avail > INT_MAX ? INT_MAX : (int)avail;
        if (SDL_GetTicks() >= end)
            return 0;
        SDL_Delay(5);
    }
}

/* Limit reads to the bytes already in the pipe. */
static bool conn_read(Conn c, void *p, size_t n, uint64_t end)
{
    uint8_t *b = p;
    while (n) {
        uint64_t now = SDL_GetTicks();
        int avail = now < end ? conn_wait(c, (int)(end - now)) : 0;
        if (avail <= 0)
            return false;
        DWORD r, want = (DWORD)(n < (size_t)avail ? n : (size_t)avail);
        if (!ReadFile(c, b, want, &r, NULL) || r == 0)
            return false;
        b += r;
        n -= r;
    }
    return true;
}

static int self_pid(void)
{
    return (int)GetCurrentProcessId();
}
#else
typedef int Conn;
#define NO_CONN (-1)

static Conn conn_open(const char *path)
{
    struct sockaddr_un a = {.sun_family = AF_UNIX};
    if (strlen(path) >= sizeof a.sun_path)
        return -1;
    strcpy(a.sun_path, path);
    int fd = socket(AF_UNIX, SOCK_STREAM, 0);
    if (fd < 0)
        return -1;
    if (connect(fd, (struct sockaddr *)&a, sizeof a) != 0) {
        close(fd);
        return -1;
    }
#ifdef SO_NOSIGPIPE
    int one = 1;
    setsockopt(fd, SOL_SOCKET, SO_NOSIGPIPE, &one, sizeof one);
#endif
    return fd;
}

static void conn_close(Conn c)
{
    close(c);
}

static bool conn_write(Conn fd, const void *p, size_t n)
{
    const uint8_t *b = p;
    while (n) {
#ifdef MSG_NOSIGNAL
        ssize_t w = send(fd, b, n, MSG_NOSIGNAL);
#else
        ssize_t w = send(fd, b, n, 0);
#endif
        if (w < 0 && errno == EINTR)
            continue;
        if (w <= 0)
            return false;
        b += w;
        n -= (size_t)w;
    }
    return true;
}

static int conn_wait(Conn fd, int timeout_ms)
{
    struct pollfd p = {fd, POLLIN, 0};
    int r;
    while ((r = poll(&p, 1, timeout_ms)) < 0 && errno == EINTR)
        ;
    return r < 0 ? -1 : r > 0;
}

static bool conn_read(Conn fd, void *p, size_t n, uint64_t end)
{
    uint8_t *b = p;
    while (n) {
        uint64_t now = SDL_GetTicks();
        if (now >= end || conn_wait(fd, (int)(end - now)) <= 0)
            return false;
        ssize_t r = read(fd, b, n);
        if (r < 0 && errno == EINTR)
            continue;
        if (r <= 0)
            return false;
        b += r;
        n -= (size_t)r;
    }
    return true;
}

static int self_pid(void)
{
    return (int)getpid();
}
#endif

static bool send_frame(Conn fd, uint32_t op, const char *json, size_t len)
{
    uint8_t buf[2048];
    if (len > sizeof buf - 8)
        return false;
    memcpy(buf, &op, 4);            /* little endian, as Discord wants it */
    uint32_t n = (uint32_t)len;
    memcpy(buf + 4, &n, 4);
    memcpy(buf + 8, json, len);
    /* in one write: a message-mode pipe keeps it one message */
    return conn_write(fd, buf, len + 8);
}

/* Bound the response size and the time a partial frame can hold the connection. */
#define FRAME_MAX 65536

#define FRAME_MS  3000

/* One frame within timeout_ms: 1 read, 0 nothing came, -1 connection gone.
 * Payloads longer than the buffer are cut. */
static int read_frame(Conn fd, int timeout_ms, uint32_t *op, char *json, size_t size)
{
    int r = conn_wait(fd, timeout_ms);
    if (r == 0)
        return 0;
    uint64_t end = SDL_GetTicks() + FRAME_MS;
    uint32_t head[2];
    if (r < 0 || !conn_read(fd, head, sizeof head, end))
        return -1;
    *op = head[0];
    if (head[1] > FRAME_MAX)
        return -1;
    size_t len = head[1], keep = len < size - 1 ? len : size - 1;
    if (!conn_read(fd, json, keep, end))
        return -1;
    json[keep] = 0;
    for (char skip[256]; len > keep;) {
        size_t n = len - keep < sizeof skip ? len - keep : sizeof skip;
        if (!conn_read(fd, skip, n, end))
            return -1;
        keep += n;
    }
    return 1;
}

static Conn find_discord(void)
{
    const char *test = getenv("S4R_DISCORD_DIR");
#ifdef _WIN32
    for (int i = 0; i < 10; i++) {
        char path[512];
        snprintf(path, sizeof path, "%sdiscord-ipc-%d", test ? test : "\\\\.\\pipe\\", i);
        Conn c = conn_open(path);
        if (c != NO_CONN)
            return c;
    }
    return NO_CONN;
#else
    const char *bases[] = {test, test ? NULL : getenv("XDG_RUNTIME_DIR"),
                           test ? NULL : getenv("TMPDIR"), test ? NULL : "/tmp"};
    static const char *const sandboxes[] = {
        "", "app/com.discordapp.Discord/", "snap.discord/", "snap.discord-canary/",
        ".flatpak/dev.vencord.Vesktop/xdg-run/",
    };
    for (size_t b = 0; b < sizeof bases / sizeof bases[0]; b++) {
        if (!bases[b])
            continue;
        for (size_t s = 0; s < sizeof sandboxes / sizeof sandboxes[0]; s++)
            for (int i = 0; i < 10; i++) {
                char path[512];
                snprintf(path, sizeof path, "%s/%sdiscord-ipc-%d", bases[b], sandboxes[s], i);
                Conn c = conn_open(path);
                if (c != NO_CONN)
                    return c;
            }
    }
    return NO_CONN;
#endif
}

static Conn open_discord(void)
{
    Conn fd = find_discord();
    if (fd == NO_CONN)
        return NO_CONN;
    const char *hello = "{\"v\":1,\"client_id\":\"" CLIENT_ID "\"}";
    char reply[2048];
    uint32_t op;
    if (!send_frame(fd, OP_HANDSHAKE, hello, strlen(hello))
        || read_frame(fd, 3000, &op, reply, sizeof reply) != 1
        || op != OP_FRAME || !strstr(reply, "\"READY\"")) {
        DEBUG("discord: no handshake");
        conn_close(fd);
        return NO_CONN;
    }
    DEBUG("discord: connected");
    return fd;
}

static size_t json_string(char *out, size_t size, const char *s)
{
    size_t n = 0;
    if (n + 1 < size)
        out[n++] = '"';
    for (; *s && n + 8 < size; s++) {
        unsigned char c = (unsigned char)*s;
        if (c == '"' || c == '\\') {
            out[n++] = '\\';
            out[n++] = (char)c;
        } else if (c < 0x20) {
            n += (size_t)snprintf(out + n, size - n, "\\u%04x", c);
        } else {
            out[n++] = (char)c;
        }
    }
    if (n + 1 < size)
        out[n++] = '"';
    out[n] = 0;
    return n;
}

static bool send_activity(Conn fd, const Activity *a)
{
    static unsigned nonce;
    char json[2048], activity[1792] = "null";
    if (a) {
        char details[6 * TEXT_SIZE + 8], map[6 * TEXT_SIZE + 8];
        char times[64] = "";
        json_string(details, sizeof details, a->details);
        json_string(map, sizeof map, a->map);
        if (a->start)
            snprintf(times, sizeof times, ",\"timestamps\":{\"start\":%lld}", (long long)a->start);
        bool has_map = SDL_utf8strlen(a->map) >= 2;
        int n = snprintf(activity, sizeof activity, "{\"details\":%s%s%s%s,"
                         "\"assets\":{\"large_image\":\"logo\",\"large_text\":\"ReSettlered IV\"}}",
                         details, has_map ? ",\"state\":" : "", has_map ? map : "", times);
        if (n < 0 || (size_t)n >= sizeof activity)
            return false;
    }
    int n = snprintf(json, sizeof json,
                     "{\"cmd\":\"SET_ACTIVITY\",\"args\":{\"pid\":%d,\"activity\":%s},\"nonce\":\"%u\"}",
                     self_pid(), activity, ++nonce);
    return n > 0 && (size_t)n < sizeof json && send_frame(fd, OP_FRAME, json, (size_t)n);
}

static bool read_replies(Conn fd)
{
    char json[2048];
    uint32_t op;
    int r;
    while ((r = read_frame(fd, 0, &op, json, sizeof json)) == 1) {
        if (op == OP_PING && !send_frame(fd, OP_PONG, json, strlen(json)))
            return false;
        if (op == OP_CLOSE)
            return false;
        if (op == OP_FRAME && strstr(json, "\"evt\":\"ERROR\""))
            DEBUG("discord: %s", json);
    }
    return r == 0;
}

static int run(void *unused)
{
    (void)unused;
    Conn fd = NO_CONN;
    unsigned sent = 0;
    uint64_t next_try = 0;
    for (;;) {
        SDL_Delay(TICK_MS);
        Activity a;
        SDL_LockMutex(lock);
        a = wanted;
        SDL_UnlockMutex(lock);
        if (!a.enabled || !a.details) {
            if (fd != NO_CONN) {
                send_activity(fd, NULL);
                conn_close(fd);
                fd = NO_CONN;
                DEBUG("discord: disconnected");
            }
            next_try = 0;           /* switched on again, connect at once */
            continue;
        }
        if (fd == NO_CONN) {
            if (SDL_GetTicks() < next_try)
                continue;
            next_try = SDL_GetTicks() + RETRY_MS;
            fd = open_discord();
            if (fd == NO_CONN)
                continue;
            sent = a.version - 1;
        }
        bool ok = read_replies(fd);
        if (ok && sent != a.version) {
            ok = send_activity(fd, &a);
            sent = a.version;
        }
        if (!ok) {
            conn_close(fd);
            fd = NO_CONN;
            DEBUG("discord: connection lost");
        }
    }
    return 0;
}

void discord_init(void)
{
    if (opt.headless && !getenv("S4R_DISCORD_DIR"))
        return;
    wanted.enabled = settings_get(SET_DISCORD, 0) != 0;
    lock = SDL_CreateMutex();
    SDL_Thread *t = lock ? SDL_CreateThread(run, "discord", NULL) : NULL;
    if (!t) {
        DEBUG("discord: no thread: %s", SDL_GetError());
        SDL_DestroyMutex(lock);
        lock = NULL;
        return;
    }
    SDL_DetachThread(t);
}
