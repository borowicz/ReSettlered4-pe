/* USER32 windows, the message queue and timers. Window procedures are guest
 * code, called from inside the native function that sends, in Windows' order. */
#include <stdio.h>
#include <string.h>
#include <strings.h>

#include "host.h"
#include "rt.h"

enum {
    WM_CREATE = 0x01, WM_DESTROY = 0x02, WM_MOVE = 0x03, WM_SIZE = 0x05, WM_ACTIVATE = 0x06,
    WM_SETFOCUS = 0x07, WM_KILLFOCUS = 0x08, WM_CLOSE = 0x10, WM_QUIT = 0x12,
    WM_ERASEBKGND = 0x14, WM_SHOWWINDOW = 0x18, WM_ACTIVATEAPP = 0x1c, WM_SETCURSOR = 0x20,
    WM_GETMINMAXINFO = 0x24, WM_NCCREATE = 0x81, WM_NCDESTROY = 0x82, WM_NCCALCSIZE = 0x83,
    WM_NCACTIVATE = 0x86, WM_TIMER = 0x113,
};

enum { WS_CHILD = 0x40000000, WS_VISIBLE = 0x10000000 };
enum { GWL_EXSTYLE = -20, GWL_STYLE = -16, GWL_ID = -12, GWL_USERDATA = -21, GWL_HINSTANCE = -6,
       GWL_HWNDPARENT = -8, GWL_WNDPROC = -4 };
enum { GCL_HICON = -14, GCL_HCURSOR = -12, GCL_HBRBACKGROUND = -10, GCL_WNDPROC = -24,
       GCL_STYLE = -26, GCL_CBWNDEXTRA = -18, GCL_CBCLSEXTRA = -20, GCL_HMODULE = -16,
       GCL_HICONSM = -34 };
#define CW_USEDEFAULT 0x80000000u

typedef struct {
    char name[64];
    uint16_t atom;
    uint32_t style, proc, cls_extra, wnd_extra, instance, icon, cursor, brush, icon_sm;
    uint32_t extra;             /* guest memory for cbClsExtra */
} WndClass;

#define MAX_CLASSES 32
static WndClass classes[MAX_CLASSES];
static int nclasses;

/* a class name argument: an atom below 0x10000 or a guest string */
static WndClass *find_class(uint32_t name)
{
    for (int i = 0; i < nclasses; i++)
        if (name < 0x10000 ? classes[i].atom == name : !strcasecmp(classes[i].name, gstr(name)))
            return &classes[i];
    return NULL;
}

static uint16_t register_class(uint32_t style, uint32_t proc, uint32_t cls_extra, uint32_t wnd_extra,
                               uint32_t instance, uint32_t icon, uint32_t cursor, uint32_t brush,
                               uint32_t name, uint32_t icon_sm)
{
    if (name < 0x10000)
        fatal("RegisterClass with an atom as the class name (0x%x), called from 0x%08x", name, RD(ESP));
    if (find_class(name)) {
        win_set_last_error(1410);       /* ERROR_CLASS_ALREADY_EXISTS */
        return 0;
    }
    if (nclasses == MAX_CLASSES)
        fatal("more than %d window classes", MAX_CLASSES);
    if (strlen(gstr(name)) >= sizeof classes[0].name)
        fatal("window class name \"%s\" too long", gstr(name));
    WndClass *c = &classes[nclasses];
    *c = (WndClass){.style = style, .proc = proc, .cls_extra = cls_extra, .wnd_extra = wnd_extra,
                    .instance = instance, .icon = icon, .cursor = cursor, .brush = brush,
                    .icon_sm = icon_sm};
    strcpy(c->name, gstr(name));
    c->atom = (uint16_t)(0xc000 + nclasses);
    if (cls_extra)
        c->extra = heap_alloc(process_heap(), cls_extra, true);
    nclasses++;
    DEBUG("window class \"%s\": procedure 0x%08x (%s)", c->name, proc, module_name_at(proc));
    return c->atom;
}

/* RegisterClassExA(const WNDCLASSEXA *) */
static void u_RegisterClassExA(void)
{
    uint32_t w = ARG(0);
    if (RD(w) != 48)
        fatal("RegisterClassExA: cbSize %u, expected 48", RD(w));
    RET_STD(1, register_class(RD(w + 4), RD(w + 8), RD(w + 12), RD(w + 16), RD(w + 20), RD(w + 24),
                              RD(w + 28), RD(w + 32), RD(w + 40), RD(w + 44)));
}

/* RegisterClassA(const WNDCLASSA *) */
static void u_RegisterClassA(void)
{
    uint32_t w = ARG(0);
    RET_STD(1, register_class(RD(w), RD(w + 4), RD(w + 8), RD(w + 12), RD(w + 16), RD(w + 20), RD(w + 24),
                              RD(w + 28), RD(w + 36), 0));
}

typedef struct {
    bool used;
    WndClass *cls;
    uint32_t proc, style, exstyle, parent, id, instance, userdata;
    int32_t x, y, w, h;
    bool visible, disabled;
    uint32_t extra;             /* guest memory for cbWndExtra */
    char title[128];
} Window;

#define MAX_WINDOWS 64
#define HWND_BASE 0x00010010u
static Window windows[MAX_WINDOWS];
static uint32_t active_hwnd, focus_hwnd;

static Window *win(uint32_t hwnd)
{
    uint32_t i = (hwnd - HWND_BASE) / 4;
    if (hwnd < HWND_BASE || (hwnd - HWND_BASE) % 4 || i >= MAX_WINDOWS || !windows[i].used)
        return NULL;
    return &windows[i];
}

/* a window handle the game passes: stops on one that never existed */
static Window *need_win(uint32_t hwnd, const char *fn)
{
    Window *w = win(hwnd);
    if (!w)
        fatal("%s: no window 0x%08x, called from 0x%08x", fn, hwnd, RD(ESP));
    return w;
}

/* A mode change can pass a bad handle, and cleanup can pass a stale one. */
static Window *query_win(uint32_t hwnd, const char *fn)
{
    Window *w = win(hwnd);
    if (!w) {
        rt_log("%s: no window 0x%08x, called from 0x%08x; fails as on Windows", fn, hwnd, RD(ESP));
        win_set_last_error(1400);       /* ERROR_INVALID_WINDOW_HANDLE */
    }
    return w;
}

/* Calls the window procedure now; false when it left through an exception
 * (guest_call), and the native function must then return at once. */
static bool send(uint32_t hwnd, uint32_t msg, uint32_t wp, uint32_t lp, uint32_t *result)
{
    Window *w = win(hwnd);
    if (!w) {
        *result = 0;
        return true;
    }
    TRACE("message 0x%04x to 0x%08x (0x%x, 0x%x)", msg, hwnd, wp, lp);
    PUSH32(lp);
    PUSH32(wp);
    PUSH32(msg);
    PUSH32(hwnd);
    if (!guest_call(w->proc))
        return false;
    *result = EAX;
    return true;
}

/* CreateWindowExA(exstyle, class, name, style, x, y, w, h, parent, menu,
 * instance, param) */
static void u_CreateWindowExA(void)
{
    uint32_t exstyle = ARG(0), clsname = ARG(1), name = ARG(2), style = ARG(3);
    int32_t x = (int32_t)ARG(4), y = (int32_t)ARG(5), cx = (int32_t)ARG(6), cy = (int32_t)ARG(7);
    uint32_t parent = ARG(8), menu = ARG(9), instance = ARG(10), param = ARG(11);
    WndClass *c = find_class(clsname);
    if (!c)
        fatal("CreateWindowExA: class %s not registered, called from 0x%08x",
              clsname < 0x10000 ? "(atom)" : gstr(clsname), RD(ESP));
    int i = 0;
    while (i < MAX_WINDOWS && windows[i].used)
        i++;
    if (i == MAX_WINDOWS)
        fatal("more than %d windows", MAX_WINDOWS);
    if ((uint32_t)x == CW_USEDEFAULT)
        x = y = 0;
    if ((uint32_t)cx == CW_USEDEFAULT)
        cx = 640, cy = 480;
    uint32_t hwnd = HWND_BASE + 4 * (uint32_t)i;
    Window *w = &windows[i];
    *w = (Window){.used = true, .cls = c, .proc = c->proc, .style = style & ~(uint32_t)WS_VISIBLE,
                  .exstyle = exstyle, .parent = parent, .id = (style & WS_CHILD) ? menu : 0,
                  .instance = instance, .x = x, .y = y, .w = cx, .h = cy};
    if (name)
        snprintf(w->title, sizeof w->title, "%s", gstr(name));
    if (c->wnd_extra)
        w->extra = heap_alloc(process_heap(), c->wnd_extra, true);
    DEBUG("CreateWindowExA(\"%s\", \"%s\", style 0x%08x, %d,%d %dx%d) = 0x%08x", c->name, w->title, style,
           x, y, cx, cy, hwnd);

    /* CREATESTRUCTA on the guest stack, for WM_NCCREATE and WM_CREATE */
    ESP -= 48;
    uint32_t cs = ESP;
    WD(cs, param);
    WD(cs + 4, instance);
    WD(cs + 8, menu);
    WD(cs + 12, parent);
    WD(cs + 16, (uint32_t)cy);
    WD(cs + 20, (uint32_t)cx);
    WD(cs + 24, (uint32_t)y);
    WD(cs + 28, (uint32_t)x);
    WD(cs + 32, style);
    WD(cs + 36, name);
    WD(cs + 40, clsname);
    WD(cs + 44, exstyle);
    uint32_t r;
    if (!send(hwnd, WM_NCCREATE, 0, cs, &r))
        return;
    bool ok = r != 0;
    if (ok) {
        if (!send(hwnd, WM_CREATE, 0, cs, &r))
            return;
        ok = r != 0xffffffffu;
    }
    ESP += 48;
    if (!ok) {
        rt_log("CreateWindowExA: the window procedure refused the window");
        w->used = false;
        RET_STD(12, 0);
        return;
    }
    if (style & WS_VISIBLE) {
        /* as ShowWindow(SW_SHOW) below */
        w->visible = true;
        if (!send(hwnd, WM_SHOWWINDOW, 1, 0, &r))
            return;
    }
    RET_STD(12, hwnd);
}

/* false: a window procedure left through an exception (see send) */
static bool destroy_window(uint32_t hwnd)
{
    Window *w = win(hwnd);
    uint32_t r;
    DEBUG("DestroyWindow(0x%08x)", hwnd);
    if (w->visible) {
        w->visible = false;
        if (!send(hwnd, WM_SHOWWINDOW, 0, 0, &r))
            return false;
    }
    if (!send(hwnd, WM_DESTROY, 0, 0, &r) || !send(hwnd, WM_NCDESTROY, 0, 0, &r))
        return false;
    w->used = false;
    if (active_hwnd == hwnd)
        active_hwnd = 0;
    if (focus_hwnd == hwnd)
        focus_hwnd = 0;
    return true;
}

static void u_DestroyWindow(void)
{
    need_win(ARG(0), "DestroyWindow");
    if (destroy_window(ARG(0)))
        RET_STD(1, 1);
}

/* The first activation of the application's window, in Windows' order:
 * the game learns from WM_ACTIVATEAPP and WM_ACTIVATE that it is in front. */
static bool activate(uint32_t hwnd)
{
    uint32_t r;
    if (active_hwnd == hwnd)
        return true;
    active_hwnd = hwnd;
    if (!send(hwnd, WM_ACTIVATEAPP, 1, 0, &r) || !send(hwnd, WM_NCACTIVATE, 1, 0, &r) ||
        !send(hwnd, WM_ACTIVATE, 1, 0, &r))     /* WA_ACTIVE */
        return false;
    focus_hwnd = hwnd;
    return send(hwnd, WM_SETFOCUS, 0, 0, &r);
}

static void u_ShowWindow(void)
{
    uint32_t hwnd = ARG(0), cmd = ARG(1), r;
    Window *w = need_win(hwnd, "ShowWindow");
    bool was = w->visible, show = cmd != 0 && cmd != 6 && cmd != 2;   /* SW_HIDE, SW_MINIMIZE, SW_SHOWMINIMIZED */
    TRACE("ShowWindow(0x%08x, %u)", hwnd, cmd);
    if (show != was) {
        w->visible = show;
        if (!send(hwnd, WM_SHOWWINDOW, show, 0, &r))
            return;
        if (show) {
            if (!(w->style & WS_CHILD) && !activate(hwnd))
                return;
            if (!send(hwnd, WM_SIZE, 0, ((uint32_t)w->h << 16) | (uint16_t)w->w, &r) ||
                !send(hwnd, WM_MOVE, 0, ((uint32_t)w->y << 16) | (uint16_t)w->x, &r))
                return;
        }
    }
    RET_STD(2, was);
}

static void u_DefWindowProcA(void)
{
    uint32_t hwnd = ARG(0), msg = ARG(1), r = 0;
    switch (msg) {
    case WM_NCCREATE:
        r = 1;
        break;
    case WM_CLOSE:
        if (win(hwnd) && !destroy_window(hwnd))
            return;
        break;
    case WM_ERASEBKGND:
        r = 1;
        break;
    case WM_NCACTIVATE:
        r = 1;
        break;
    default:
        break;
    }
    RET_STD(4, r);
}

/* Returns whether the window was disabled before. WM_ENABLE is sent only
 * on a change. */
static void u_EnableWindow(void)
{
    uint32_t hwnd = ARG(0), r;
    if (!hwnd) {
        /* the game does this in fullscreen mode (0x582db3); Windows fails it */
        win_set_last_error(1400);   /* ERROR_INVALID_WINDOW_HANDLE */
        RET_STD(2, 0);
        return;
    }
    Window *w = need_win(hwnd, "EnableWindow");
    bool was = w->disabled, disable = !ARG(1);
    w->disabled = disable;
    if (was != disable && !send(hwnd, 0x0a, !disable, 0, &r))  /* WM_ENABLE */
        return;
    RET_STD(2, was);
}

static void u_IsWindow(void) { RET_STD(1, win(ARG(0)) != NULL); }

static void u_IsWindowVisible(void)
{
    Window *w = win(ARG(0));
    RET_STD(1, w && w->visible);
}

static void u_IsIconic(void)
{
    need_win(ARG(0), "IsIconic");
    RET_STD(1, 0);
}

static void u_GetActiveWindow(void) { RET_STD(0, active_hwnd); }
static void u_GetForegroundWindow(void) { RET_STD(0, active_hwnd); }

/* Creation order stands in for the z-order; top-level windows are siblings,
 * child windows those with the same parent. */
static bool siblings(const Window *a, const Window *b)
{
    bool ca = a->style & WS_CHILD, cb = b->style & WS_CHILD;
    return ca == cb && (!ca || a->parent == b->parent);
}

static uint32_t next_window(int from, const Window *like, uint32_t parent)
{
    for (int i = from; i < MAX_WINDOWS; i++) {
        const Window *w = &windows[i];
        if (!w->used)
            continue;
        if (like ? siblings(w, like) : parent ? (w->style & WS_CHILD) && w->parent == parent : !(w->style & WS_CHILD))
            return HWND_BASE + 4 * (uint32_t)i;
    }
    return 0;
}

/* GetTopWindow(parent): the first child, the first top-level window for NULL */
static void u_GetTopWindow(void)
{
    if (ARG(0))
        need_win(ARG(0), "GetTopWindow");
    RET_STD(1, next_window(0, NULL, ARG(0)));
}

/* GetWindow(hwnd, cmd) */
static void u_GetWindow(void)
{
    Window *w = need_win(ARG(0), "GetWindow");
    int i = (int)((ARG(0) - HWND_BASE) / 4);
    uint32_t r;
    switch (ARG(1)) {
    case 0: r = next_window(0, w, 0); break;                   /* GW_HWNDFIRST */
    case 2: r = next_window(i + 1, w, 0); break;               /* GW_HWNDNEXT */
    case 4: r = (w->style & WS_CHILD) ? 0 : w->parent; break;  /* GW_OWNER */
    case 5: r = next_window(0, NULL, ARG(0)); break;           /* GW_CHILD */
    default: fatal("GetWindow(0x%08x, %u), called from 0x%08x", ARG(0), ARG(1), RD(ESP));
    }
    RET_STD(2, r);
}

/* every window belongs to the one guest thread of the one process */
static void u_GetWindowThreadProcessId(void)
{
    need_win(ARG(0), "GetWindowThreadProcessId");
    if (ARG(1))
        WD(ARG(1), 1);
    RET_STD(2, 1);
}

static void u_GetWindowLongA(void)
{
    Window *w = need_win(ARG(0), "GetWindowLongA");
    int32_t i = (int32_t)ARG(1);
    uint32_t v;
    switch (i) {
    case GWL_WNDPROC: v = w->proc; break;
    case GWL_STYLE: v = w->style | (w->visible ? WS_VISIBLE : 0); break;
    case GWL_EXSTYLE: v = w->exstyle; break;
    case GWL_USERDATA: v = w->userdata; break;
    case GWL_ID: v = w->id; break;
    case GWL_HINSTANCE: v = w->instance; break;
    case GWL_HWNDPARENT: v = w->parent; break;
    default:
        if (i < 0 || (uint32_t)i + 4 > w->cls->wnd_extra)
            fatal("GetWindowLongA: index %d, called from 0x%08x", i, RD(ESP));
        v = RD(w->extra + (uint32_t)i);
    }
    RET_STD(2, v);
}

static void u_SetWindowLongA(void)
{
    Window *w = need_win(ARG(0), "SetWindowLongA");
    int32_t i = (int32_t)ARG(1);
    uint32_t v = ARG(2), old;
    switch (i) {
    case GWL_WNDPROC: old = w->proc; w->proc = v; break;
    case GWL_STYLE: old = w->style; w->style = v & ~(uint32_t)WS_VISIBLE; break;
    case GWL_EXSTYLE: old = w->exstyle; w->exstyle = v; break;
    case GWL_USERDATA: old = w->userdata; w->userdata = v; break;
    case GWL_ID: old = w->id; w->id = v; break;
    default:
        if (i < 0 || (uint32_t)i + 4 > w->cls->wnd_extra)
            fatal("SetWindowLongA: index %d, called from 0x%08x", i, RD(ESP));
        old = RD(w->extra + (uint32_t)i);
        WD(w->extra + (uint32_t)i, v);
    }
    TRACE("SetWindowLongA(0x%08x, %d, 0x%x)", ARG(0), i, v);
    RET_STD(3, old);
}

static uint32_t *class_field(WndClass *c, int32_t i)
{
    switch (i) {
    case GCL_WNDPROC: return &c->proc;
    case GCL_STYLE: return &c->style;
    case GCL_HICON: return &c->icon;
    case GCL_HICONSM: return &c->icon_sm;
    case GCL_HCURSOR: return &c->cursor;
    case GCL_HBRBACKGROUND: return &c->brush;
    case GCL_HMODULE: return &c->instance;
    case GCL_CBWNDEXTRA: return &c->wnd_extra;
    case GCL_CBCLSEXTRA: return &c->cls_extra;
    default: return NULL;
    }
}

static void u_GetClassLongA(void)
{
    Window *w = need_win(ARG(0), "GetClassLongA");
    uint32_t *f = class_field(w->cls, (int32_t)ARG(1));
    if (!f)
        fatal("GetClassLongA: index %d, called from 0x%08x", (int32_t)ARG(1), RD(ESP));
    RET_STD(2, *f);
}

static void u_SetClassLongA(void)
{
    Window *w = query_win(ARG(0), "SetClassLongA");
    if (!w) {
        RET_STD(3, 0);
        return;
    }
    int32_t i = (int32_t)ARG(1);
    uint32_t *f = class_field(w->cls, i);
    if (!f || i == GCL_CBWNDEXTRA || i == GCL_CBCLSEXTRA)
        fatal("SetClassLongA: index %d, called from 0x%08x", i, RD(ESP));
    uint32_t old = *f;
    *f = ARG(2);
    RET_STD(3, old);
}

/* RECT: left, top, right, bottom */
static void put_rect(uint32_t r, int32_t l, int32_t t, int32_t rr, int32_t b)
{
    WD(r, (uint32_t)l);
    WD(r + 4, (uint32_t)t);
    WD(r + 8, (uint32_t)rr);
    WD(r + 12, (uint32_t)b);
}

/* The windows have no frame: the client area is the whole window. */
static void u_GetClientRect(void)
{
    Window *w = query_win(ARG(0), "GetClientRect");
    if (!w) {
        RET_STD(2, 0);
        return;
    }
    put_rect(ARG(1), 0, 0, w->w, w->h);
    RET_STD(2, 1);
}

static void u_GetWindowRect(void)
{
    Window *w = query_win(ARG(0), "GetWindowRect");
    if (!w) {
        RET_STD(2, 0);
        return;
    }
    put_rect(ARG(1), w->x, w->y, w->x + w->w, w->y + w->h);
    RET_STD(2, 1);
}

static void u_ClientToScreen(void)
{
    Window *w = query_win(ARG(0), "ClientToScreen");
    if (!w) {
        RET_STD(2, 0);
        return;
    }
    uint32_t p = ARG(1);
    WD(p, RD(p) + (uint32_t)w->x);
    WD(p + 4, RD(p + 4) + (uint32_t)w->y);
    RET_STD(2, 1);
}

static void u_ScreenToClient(void)
{
    Window *w = query_win(ARG(0), "ScreenToClient");
    if (!w) {
        RET_STD(2, 0);
        return;
    }
    uint32_t p = ARG(1);
    WD(p, RD(p) - (uint32_t)w->x);
    WD(p + 4, RD(p + 4) - (uint32_t)w->y);
    RET_STD(2, 1);
}

/* False when a window procedure left through an exception */
static bool set_window_pos(uint32_t hwnd, int32_t x, int32_t y, int32_t cx, int32_t cy, uint32_t flags)
{
    uint32_t r;
    Window *w = need_win(hwnd, "SetWindowPos");
    TRACE("SetWindowPos(0x%08x, %d,%d %dx%d, 0x%x)", hwnd, x, y, cx, cy, flags);
    bool move = !(flags & 2), size = !(flags & 1);              /* SWP_NOMOVE, SWP_NOSIZE */
    if (move) {
        w->x = x;
        w->y = y;
    }
    if (size) {
        w->w = cx;
        w->h = cy;
    }
    if (size && !send(hwnd, WM_SIZE, 0, ((uint32_t)w->h << 16) | (uint16_t)w->w, &r))
        return false;
    if (move && !send(hwnd, WM_MOVE, 0, ((uint32_t)w->y << 16) | (uint16_t)w->x, &r))
        return false;
    if ((flags & 0x40) && !w->visible) {                        /* SWP_SHOWWINDOW */
        w->visible = true;
        if (!send(hwnd, WM_SHOWWINDOW, 1, 0, &r))
            return false;
    } else if ((flags & 0x80) && w->visible) {                  /* SWP_HIDEWINDOW */
        w->visible = false;
        if (!send(hwnd, WM_SHOWWINDOW, 0, 0, &r))
            return false;
    }
    return true;
}

/* SetWindowPos(hwnd, after, x, y, cx, cy, flags) */
static void u_SetWindowPos(void)
{
    if (set_window_pos(ARG(0), (int32_t)ARG(2), (int32_t)ARG(3), (int32_t)ARG(4), (int32_t)ARG(5), ARG(6)))
        RET_STD(7, 1);
}

/* Exclusive fullscreen shows the window over the screen without activating it
 * (SWP_SHOWWINDOW | SWP_NOACTIVATE); mouse input needs a visible window. */
bool window_cover_screen(uint32_t hwnd, int w, int h)
{
    if (!win(hwnd))
        return true;
    return set_window_pos(hwnd, 0, 0, w, h, 0x40 | 0x10);
}

typedef struct {
    uint32_t hwnd, msg, wp, lp, time;
    int32_t x, y;
} Msg;

#define QUEUE_MAX 256
static Msg queue[QUEUE_MAX];
static unsigned qhead, qlen;
static bool quit_posted;
static uint32_t quit_code;

static uint32_t msg_time(void) { return (uint32_t)(host_time_us() / 1000); }

/* the pointer in screen pixels, as GetCursorPos and every message report it */
static int32_t cursor_x, cursor_y;

static void post_to(uint32_t hwnd, uint32_t msg, uint32_t wp, uint32_t lp)
{
    if (!hwnd)
        return;
    if (qlen == QUEUE_MAX)
        fatal("message queue full (%u messages); is the game still pumping it?", QUEUE_MAX);
    queue[(qhead + qlen++) % QUEUE_MAX] = (Msg){hwnd, msg, wp, lp, msg_time(), cursor_x, cursor_y};
}

/* The first top-level window, for messages from the host (closing) when
 * no window is active, as with the game's hidden fullscreen window */
static uint32_t main_window(void)
{
    if (active_hwnd)
        return active_hwnd;
    for (int i = 0; i < MAX_WINDOWS; i++)
        if (windows[i].used && !(windows[i].style & WS_CHILD))
            return HWND_BASE + 4 * (uint32_t)i;
    return 0;
}

void window_post(uint32_t msg, uint32_t wp, uint32_t lp) { post_to(main_window(), msg, wp, lp); }

static uint32_t cursor_handle;
static int cursor_count;        /* ShowCursor's display count: shown when >= 0 */
static bool clip_on;
static int32_t clip_rect[4];
static uint32_t buttons;        /* MK_LBUTTON 1, MK_RBUTTON 2, MK_MBUTTON 0x10 */

static void clamp_cursor(void)
{
    if (!clip_on)
        return;
    if (cursor_x < clip_rect[0])
        cursor_x = clip_rect[0];
    if (cursor_x >= clip_rect[2])
        cursor_x = clip_rect[2] - 1;
    if (cursor_y < clip_rect[1])
        cursor_y = clip_rect[1];
    if (cursor_y >= clip_rect[3])
        cursor_y = clip_rect[3] - 1;
}

static uint32_t capture_hwnd;

/* Key state by virtual key: bit 7 down, bit 0 toggled (GetKeyState). The
 * mouse buttons are keys too: VK_LBUTTON 1, VK_RBUTTON 2, VK_MBUTTON 4. */
static uint8_t key_state[256];

void window_key_state(int vk, bool down)
{
    if (vk <= 0 || vk > 255)
        return;
    if (down && !(key_state[vk] & 0x80))
        key_state[vk] ^= 1;
    key_state[vk] = (uint8_t)((key_state[vk] & 1) | (down ? 0x80 : 0));
}

/* WM_KEYDOWN/UP (WM_SYSKEY* while Alt is held) with lParam as Windows sets it,
 * to the main window: the game's window is never activated. */
void window_key(int vk, int scancode, bool extended, bool down, bool repeat)
{
    window_key_state(vk, down);
    bool alt = key_state[0x12] & 0x80;
    uint32_t msg = (alt || vk == 0x12 ? 0x104 : 0x100) + !down;
    uint32_t lp = 1 | (uint32_t)(scancode & 0xff) << 16 | (extended ? 1u << 24 : 0) | (alt ? 1u << 29 : 0);
    if (!down)
        lp |= 3u << 30;
    else if (repeat)
        lp |= 1u << 30;
    post_to(main_window(), msg, (uint32_t)vk, lp);
}

/* typed text, one Windows-1252 character */
void window_char(uint8_t c) { post_to(main_window(), 0x102, c, 1); }   /* WM_CHAR */

/* GetKeyState(vk): negative while down, bit 0 toggled, as of the last read of
 * the queue, when Windows updates it too. */
static void u_GetKeyState(void)
{
    uint8_t k = key_state[ARG(0) & 0xff];
    RET_STD(1, (k & 0x80 ? 0xff80u : 0) | (k & 1));
}

/* GetAsyncKeyState(vk): 0x8000 while down */
static void u_GetAsyncKeyState(void) { RET_STD(1, key_state[ARG(0) & 0xff] & 0x80 ? 0x8000u : 0); }

/* to the window with the capture, else the visible top-level window under the
 * pointer, in client coordinates */
static void post_mouse(uint32_t msg)
{
    uint32_t hwnd = capture_hwnd;
    for (int i = 0; !hwnd && i < MAX_WINDOWS; i++) {
        const Window *w = &windows[i];
        if (w->used && w->visible && !(w->style & WS_CHILD) && cursor_x >= w->x && cursor_y >= w->y &&
            cursor_x < w->x + w->w && cursor_y < w->y + w->h)
            hwnd = HWND_BASE + 4 * (uint32_t)i;
    }
    const Window *w = win(hwnd);
    if (!w)
        return;
    int32_t cx = cursor_x - w->x, cy = cursor_y - w->y;
    uint32_t lp = ((uint32_t)(uint16_t)cy << 16) | (uint16_t)cx;
    /* Windows keeps one pending WM_MOUSEMOVE with the latest position: a fast
     * mouse must not fill the queue while the game draws without reading it. */
    Msg *last = qlen ? &queue[(qhead + qlen - 1) % QUEUE_MAX] : NULL;
    if (msg == 0x200 && last && last->msg == 0x200 && last->hwnd == hwnd) {
        *last = (Msg){hwnd, msg, buttons, lp, msg_time(), cursor_x, cursor_y};
        return;
    }
    post_to(hwnd, msg, buttons, lp);
}

/* video.c reports the pointer in display mode pixels, which are screen
 * pixels: the display mode is the screen. */
void window_mouse_move(int x, int y)
{
    cursor_x = x;
    cursor_y = y;
    clamp_cursor();
    post_mouse(0x200);          /* WM_MOUSEMOVE */
}

/* button 0 left, 1 right, 2 middle */
void window_mouse_button(int button, bool down)
{
    static const uint32_t mk[3] = {0x1, 0x2, 0x10}, down_msg[3] = {0x201, 0x204, 0x207};
    if (button < 0 || button > 2)
        return;
    static const int vk[3] = {1, 2, 4};
    if (down)
        buttons |= mk[button];
    else
        buttons &= ~mk[button];
    window_key_state(vk[button], down);
    post_mouse(down_msg[button] + !down);
}

static void u_SetCapture(void)
{
    uint32_t old = capture_hwnd;
    need_win(ARG(0), "SetCapture");
    capture_hwnd = ARG(0);
    RET_STD(1, old);
}

static void u_ReleaseCapture(void)
{
    capture_hwnd = 0;
    RET_STD(0, 1);
}

void window_cursor(int *x, int *y)
{
    *x = cursor_x;
    *y = cursor_y;
}

bool window_mouse_down(int button) { return button >= 0 && button <= 2 && (buttons & (button == 2 ? 0x10u : 1u << button)); }

static void u_SetCursor(void)
{
    uint32_t old = cursor_handle;
    cursor_handle = ARG(0);
    video_show_cursor(cursor_handle && cursor_count >= 0);
    RET_STD(1, old);
}

static void u_ShowCursor(void)
{
    cursor_count += ARG(0) ? 1 : -1;
    video_show_cursor(cursor_handle && cursor_count >= 0);
    RET_STD(1, (uint32_t)cursor_count);
}

static void u_GetCursorPos(void)
{
    WD(ARG(0), (uint32_t)cursor_x);
    WD(ARG(0) + 4, (uint32_t)cursor_y);
    RET_STD(1, 1);
}

/* Moves the host pointer too: while scrolling, the game puts the pointer back
 * in the middle every frame (0x4c7d52) and reads how far it moved since. */
static void u_SetCursorPos(void)
{
    cursor_x = (int32_t)ARG(0);
    cursor_y = (int32_t)ARG(1);
    clamp_cursor();
    video_warp_mouse(cursor_x, cursor_y);
    RET_STD(2, 1);
}

static void u_ClipCursor(void)
{
    uint32_t r = ARG(0);
    clip_on = r != 0;
    for (int i = 0; r && i < 4; i++)
        clip_rect[i] = (int32_t)RD(r + 4 * (uint32_t)i);
    clamp_cursor();
    RET_STD(1, 1);
}

static void u_PostQuitMessage(void)
{
    rt_log("PostQuitMessage(%u)", ARG(0));
    quit_posted = true;
    quit_code = ARG(0);
    RET_STD(1, 0);
}

/* WM_TIMER is made when the queue is read */

typedef struct {
    bool used;
    uint32_t hwnd, id, proc, period_ms;
    uint64_t due_us;
} Timer;

#define MAX_TIMERS 32
static Timer timers[MAX_TIMERS];

/* SetTimer(hwnd, id, elapse, proc) */
static void u_SetTimer(void)
{
    uint32_t hwnd = ARG(0), id = ARG(1), ms = ARG(2), proc = ARG(3);
    static uint32_t next_thread_timer = 0x7000;
    if (!hwnd) {
        /* a thread timer (Miles): Windows picks the id; one queue serves all guest
         * threads, so it fires for the main thread, which reads it */
        if (!proc)
            fatal("SetTimer without a window or a TimerProc, called from 0x%08x", RD(ESP));
        if (!id)
            id = next_thread_timer++;
    }
    int free_slot = -1;
    for (int i = 0; i < MAX_TIMERS; i++) {
        if (timers[i].used && timers[i].hwnd == hwnd && timers[i].id == id) {
            free_slot = i;
            break;
        }
        if (!timers[i].used && free_slot < 0)
            free_slot = i;
    }
    if (free_slot < 0)
        fatal("more than %d timers", MAX_TIMERS);
    if (ms < 10)
        ms = 10;                /* USER_TIMER_MINIMUM */
    timers[free_slot] = (Timer){true, hwnd, id, proc, ms, host_time_us() + (uint64_t)ms * 1000};
    TRACE("SetTimer(0x%08x, %u, %u ms, 0x%08x)", hwnd, id, ms, proc);
    RET_STD(4, id);
}

static void u_KillTimer(void)
{
    for (int i = 0; i < MAX_TIMERS; i++)
        if (timers[i].used && timers[i].hwnd == ARG(0) && timers[i].id == ARG(1)) {
            timers[i].used = false;
            RET_STD(2, 1);
            return;
        }
    RET_STD(2, 0);
}

/* the earliest due timer, or -1 */
static int next_timer(void)
{
    int best = -1;
    for (int i = 0; i < MAX_TIMERS; i++)
        if (timers[i].used && (best < 0 || timers[i].due_us < timers[best].due_us))
            best = i;
    return best;
}

/* Take the next message for the filter (hwnd 0: any; min = max = 0: any).
 * Windows' order: posted messages, then WM_QUIT, then WM_TIMER. */
static bool take(Msg *m, uint32_t hwnd, uint32_t lo, uint32_t hi, bool remove)
{
    video_pump();
    for (unsigned k = 0; k < qlen; k++) {
        Msg *q = &queue[(qhead + k) % QUEUE_MAX];
        if ((hwnd && q->hwnd != hwnd) || ((lo || hi) && (q->msg < lo || q->msg > hi)))
            continue;
        *m = *q;
        if (remove) {
            for (unsigned j = k; j + 1 < qlen; j++)
                queue[(qhead + j) % QUEUE_MAX] = queue[(qhead + j + 1) % QUEUE_MAX];
            qlen--;
        }
        return true;
    }
    if (quit_posted && (!(lo || hi) || (WM_QUIT >= lo && WM_QUIT <= hi))) {
        *m = (Msg){0, WM_QUIT, quit_code, 0, msg_time(), 0, 0};
        if (remove)
            quit_posted = false;
        return true;
    }
    int t = next_timer();
    if (t >= 0 && timers[t].due_us <= host_time_us() && (!hwnd || timers[t].hwnd == hwnd) &&
        (!(lo || hi) || (WM_TIMER >= lo && WM_TIMER <= hi))) {
        *m = (Msg){timers[t].hwnd, WM_TIMER, timers[t].id, timers[t].proc, msg_time(), 0, 0};
        if (remove)
            timers[t].due_us = host_time_us() + (uint64_t)timers[t].period_ms * 1000;
        return true;
    }
    return false;
}

/* MSG: hwnd, message, wParam, lParam, time, pt.x, pt.y */
static void put_msg(uint32_t p, const Msg *m)
{
    WD(p, m->hwnd);
    WD(p + 4, m->msg);
    WD(p + 8, m->wp);
    WD(p + 12, m->lp);
    WD(p + 16, m->time);
    WD(p + 20, (uint32_t)m->x);
    WD(p + 24, (uint32_t)m->y);
}

/* PeekMessageA(msg, hwnd, min, max, remove) */
static void u_PeekMessageA(void)
{
    Msg m;
    /* the game polls the queue every frame: the moment for the other guest
     * threads (Miles' mixer) to run */
    thread_yield();
    bool got = take(&m, ARG(1), ARG(2), ARG(3), ARG(4) & 1);    /* PM_REMOVE */
    if (got)
        put_msg(ARG(0), &m);
    RET_STD(5, got);
}

/* GetMessageA(msg, hwnd, min, max): waits for a message */
static void u_GetMessageA(void)
{
    Msg m;
    while (!take(&m, ARG(1), ARG(2), ARG(3), true)) {
        /* the other guest threads run while this one waits; host input
         * comes through take() */
        int t = next_timer();
        if (t < 0 && opt.headless)
            fatal("GetMessageA waits for input, but this run has no window to give any "
                  "(called from 0x%08x)", RD(ESP));
        uint64_t soon = host_time_us() + 10000;
        thread_wait(t >= 0 && timers[t].due_us < soon ? timers[t].due_us : soon, NULL, NULL);
    }
    put_msg(ARG(0), &m);
    RET_STD(4, m.msg != WM_QUIT);
}

/* WM_CHAR comes from the host's text input (window_char): nothing to translate */
static void u_TranslateMessage(void) { RET_STD(1, 0); }

static void u_DispatchMessageA(void)
{
    uint32_t p = ARG(0), hwnd = RD(p), msg = RD(p + 4), wp = RD(p + 8), lp = RD(p + 12), r = 0;
    if (msg == WM_TIMER && lp) {
        /* TimerProc(hwnd, WM_TIMER, id, time) */
        PUSH32(msg_time());
        PUSH32(wp);
        PUSH32(msg);
        PUSH32(hwnd);
        if (!guest_call(lp))
            return;
    } else if (!send(hwnd, msg, wp, lp, &r)) {
        return;
    }
    RET_STD(1, r);
}

const NativeExport window_exports[] = {
    {"user32", "RegisterClassA", u_RegisterClassA},
    {"user32", "RegisterClassExA", u_RegisterClassExA},
    {"user32", "CreateWindowExA", u_CreateWindowExA},
    {"user32", "DestroyWindow", u_DestroyWindow},
    {"user32", "ShowWindow", u_ShowWindow},
    {"user32", "DefWindowProcA", u_DefWindowProcA},
    {"user32", "EnableWindow", u_EnableWindow},
    {"user32", "IsWindow", u_IsWindow},
    {"user32", "IsWindowVisible", u_IsWindowVisible},
    {"user32", "IsIconic", u_IsIconic},
    {"user32", "GetActiveWindow", u_GetActiveWindow},
    {"user32", "GetForegroundWindow", u_GetForegroundWindow},
    {"user32", "GetWindowLongA", u_GetWindowLongA},
    {"user32", "SetCursor", u_SetCursor},
    {"user32", "SetCapture", u_SetCapture},
    {"user32", "GetKeyState", u_GetKeyState},
    {"user32", "GetAsyncKeyState", u_GetAsyncKeyState},
    {"user32", "ReleaseCapture", u_ReleaseCapture},
    {"user32", "ShowCursor", u_ShowCursor},
    {"user32", "GetCursorPos", u_GetCursorPos},
    {"user32", "SetCursorPos", u_SetCursorPos},
    {"user32", "ClipCursor", u_ClipCursor},
    {"user32", "GetTopWindow", u_GetTopWindow},
    {"user32", "GetWindow", u_GetWindow},
    {"user32", "GetWindowThreadProcessId", u_GetWindowThreadProcessId},
    {"user32", "SetWindowLongA", u_SetWindowLongA},
    {"user32", "GetClassLongA", u_GetClassLongA},
    {"user32", "SetClassLongA", u_SetClassLongA},
    {"user32", "GetClientRect", u_GetClientRect},
    {"user32", "GetWindowRect", u_GetWindowRect},
    {"user32", "ClientToScreen", u_ClientToScreen},
    {"user32", "ScreenToClient", u_ScreenToClient},
    {"user32", "SetWindowPos", u_SetWindowPos},
    {"user32", "PostQuitMessage", u_PostQuitMessage},
    {"user32", "SetTimer", u_SetTimer},
    {"user32", "KillTimer", u_KillTimer},
    {"user32", "PeekMessageA", u_PeekMessageA},
    {"user32", "GetMessageA", u_GetMessageA},
    {"user32", "TranslateMessage", u_TranslateMessage},
    {"user32", "DispatchMessageA", u_DispatchMessageA},
    {NULL, NULL, NULL},
};
