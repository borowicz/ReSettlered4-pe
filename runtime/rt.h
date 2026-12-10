/* Declarations shared by the runtime's files. */
#ifndef S4R_RT_H
#define S4R_RT_H

#include <stdarg.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "cpu.h"
#include "module.h"

#ifdef __MINGW32__
#define RT_PRINTF(a, b) __attribute__((format(gnu_printf, a, b)))
#else
#define RT_PRINTF(a, b) __attribute__((format(printf, a, b)))
#endif

/* guest memory map */
#define STACK_TOP 0x00200000u           /* main thread, grows down */
#define STACK_SIZE 0x00100000u
#define TEB_ADDR 0x7ffde000u
#define PEB_ADDR 0x7ffdf000u
#define REGION_LO 0x40000000u           /* VirtualAlloc and the heaps */
#define REGION_HI 0x78000000u
#define NATIVE_LO 0xfff00000u           /* magic addresses of native functions */
#define NATIVE_SLOT 4u
#define NATIVE_MAX ((0u - NATIVE_LO) / NATIVE_SLOT)
#define RT_RETURN 0xffeffff0u           /* return address of calls the runtime makes */
#define NATIVE_HMODULE 0x7f000000u      /* pseudo handles of native DLLs, 64 KiB apart */

/* Where the game believes it is installed: paths below it map to the game
 * folder (read-only) and the user folder. */
#define GUEST_ROOT "C:\\Settlers4"

/* main.c */
typedef struct {
    const char *game_dir;
    const char *user_dir;
    bool headless;
    const char *screenshot;     /* BMP file for the last frame */
    unsigned exit_after_ms;     /* tests: leave after this long, 0 never */
    const char *gen_dir;        /* make tcc: the generated sources to compile */
    bool fps;                   /* log the frames shown per second */
    const char *wav;            /* tests: a copy of the sound output */
    int display;                /* the window opens on this display (1 = SDL's first), 0 the primary */
    const char *script;         /* the launcher window's test script */
    bool launched;              /* started by the launcher window: it shows the errors */
    int verbose;                /* -v: 1 debug lines too, 2 trace lines too (the launcher's Log setting) */
    char **argv;                /* the command line, for a restart */
} Options;
extern Options opt;
/* The game's exit code that has the launcher start it again (the Patches page in the
 * game); without the launcher, rt_restart starts the program itself. */
#define RT_EXIT_RESTART 75
void rt_restart(void);
/* version.c: the git revision ("+" for changes not committed) and the
 * commit's time in seconds */
extern const char rt_revision[];
extern const long long rt_revision_time;
/* version string for players: release tag plus revision, otherwise rt_revision */
extern const char rt_version[];
/* "ReSettlered IV - Windows x86_64 - <rt_version>", as the launcher and the game's main menu show it */
const char *rt_build_line(void);
_Noreturn void fatal(const char *fmt, ...) RT_PRINTF(1, 2);
void rt_log(const char *fmt, ...) RT_PRINTF(1, 2);
/* as in ReSettlered II: the game's own debug output (DEBUG) and every native call (TRACE)
 * only after -v, as they are many lines and each one is written through at once */
#define DEBUG(...) do { if (opt.verbose >= 1) rt_log(__VA_ARGS__); } while (0)
#define TRACE(...) do { if (opt.verbose >= 2) rt_log(__VA_ARGS__); } while (0)
/* The guest call stack (shadow stack) for error messages. */
void print_backtrace(void);

/* mem.c */
void mem_init(void);
void mem_commit(uint32_t base, uint32_t size);
/* VirtualAlloc-style regions at 64 KiB granularity; 0 when full */
uint32_t region_alloc(uint32_t want_base, uint32_t size);
bool region_free(uint32_t base);
/* the heaps HeapCreate hands out; 0 is the process heap */
uint32_t heap_create(void);
uint32_t heap_alloc(uint32_t heap, uint32_t size, bool zero);
bool heap_free(uint32_t heap, uint32_t p);
uint32_t heap_realloc(uint32_t heap, uint32_t p, uint32_t size, bool zero);
uint32_t heap_size(uint32_t heap, uint32_t p);
/* HEAP_REALLOC_IN_PLACE_ONLY: false when the block cannot grow */
bool heap_resize(uint32_t p, uint32_t size);
uint32_t process_heap(void);
/* runtime allocations in guest memory that live as long as the process, or until freed */
uint32_t guest_alloc(uint32_t size);
void guest_free(uint32_t p);
uint32_t guest_strdup(const char *s);
/* guest string helpers (bounded by the 4 GiB space) */
const char *gstr(uint32_t p);
void gstrcpy(uint32_t dst, const char *src);

/* loader.c */
typedef struct {
    const ModuleInfo *info;
    void *pe;                   /* PEFile *, opaque here */
    uint8_t *raw;
    size_t raw_size;
} LoadedModule;
extern LoadedModule loaded[];
extern size_t nloaded;
void load_modules(void);
/* HMODULE of a module by file name (case-insensitive, with or without
 * ".dll"), or 0 */
uint32_t module_by_name(const char *name);
const char *module_name_at(uint32_t addr);
/* an export of a translated module, or 0 */
uint32_t module_export(uint32_t hmodule, const char *name, uint16_t ordinal);
/* what GetProcAddress needs for any DLL: translated export, native
 * function, or a stub that stops with the name when called */
uint32_t resolve_import(const char *dll, const char *name, uint16_t ordinal);
/* FindResource and LoadResource in one: data and size of a module's resource, 0 if
 * missing; type and name are ids below 0x10000 or guest strings, name 0 the first. */
uint32_t module_resource(uint32_t hmodule, uint32_t type, uint32_t name, uint32_t *size);
void run_dll_mains(void);
void teb_init(uint32_t teb, uint32_t stack_lo, uint32_t stack_hi, uint32_t thread_id);

/* thread.c: cooperative guest threads */
void threads_init(uint32_t main_teb);
uint32_t thread_current_id(void);
/* Blocks the running thread until ready(ctx) holds or the deadline (host_time_us, 0
 * none) passes, letting the others run; with neither it gives way once. True if ready. */
bool thread_wait(uint64_t deadline_us, bool (*ready)(void *ctx), void *ctx);
void thread_yield(void);
int thread_create(uint32_t start, uint32_t param, uint32_t stack_size, bool suspended, uint32_t *id_out);
_Noreturn void thread_exit(uint32_t code);
int thread_by_id(uint32_t id);
bool thread_done(int index, uint32_t *exit_code);
int thread_suspend(int index, int delta);
/* settings.c, mod.c */
void settings_load(void);
void settings_override(const char *key_value);
/* the launcher window: a setting as text (the game folder), and writing
 * settings.ini */
const char *settings_get_str(const char *key);
void settings_set(const char *key, int value);
void settings_set_str(const char *key, const char *text);
void discord_init(void);
void discord_scene(unsigned language, const char *type, const char *path);
void discord_set_enabled(bool enabled);
void mods_init(void);
/* a patch replaces the game function at addr (MOD_REPLACE) */
bool mod_replaced(uint32_t addr);
uint32_t module_load_library(const char *name);
bool module_is_loaded(uint32_t base);
_Noreturn void run_entry(void);

/* vfs.c: guest filesystem access */
typedef enum {
    VFS_OPEN_READ,       /* user layer first, then read-only game layer */
    VFS_OPEN_UPDATE,     /* existing user-layer file, read/write */
    VFS_OPEN_WRITE,      /* create/truncate in user layer */
    VFS_OPEN_NEW         /* create exclusively in user layer */
} VfsOpenMode;
typedef struct {
    bool is_dir;
    uint64_t size;
    int64_t mtime;
} VfsInfo;
const char *vfs_cwd(void);
bool vfs_absolute(const char *guest, char *absolute, size_t n);
/* Returns an owned host fd, or -1. User-layer paths are resolved without following links. */
int vfs_open(const char *guest, VfsOpenMode mode);
bool vfs_info(const char *guest, VfsInfo *info);
/* Path helper for immutable files shipped in the game folder only. */
bool vfs_lookup_game(const char *guest, char *host, size_t n);
uint32_t vfs_attributes(const char *guest);
bool vfs_chdir(const char *guest);
/* names in the directory of a wildcard pattern, user and game folder merged */
size_t vfs_find(const char *guest_pattern, char ***names, char *guest_dir, size_t dirn);
/* Copy the game-layer file into the user layer without following user-layer links. */
bool vfs_copy_up(const char *guest);
bool vfs_mkdir(const char *guest);
bool vfs_delete(const char *guest);

/* dispatch.c */
GuestFn find_function(uint32_t addr);
/* the start of the translated function at or below addr, 0 if none */
uint32_t function_before(uint32_t addr);
/* --profile MS:FILE (profile.c): from MS milliseconds on, sample which
 * function runs; the report goes to FILE at exit */
void profile_start(unsigned from_ms, const char *path);
/* Calls guest code at target with its arguments pushed. False when a catch resumed an
 * outer frame: the caller returns at once, leaving cpu.last_ret, so the frames unwind. */
bool guest_call(uint32_t target);

/* win32/native.c */
typedef void (*NativeFn)(void);
typedef struct {
    const char *dll, *name;
    NativeFn fn;
} NativeExport;
/* the magic address for dll!name: always succeeds; calling an address
 * whose function is not implemented stops with its name */
uint32_t native_address(const char *dll, const char *name, uint16_t ordinal);
void native_call(uint32_t addr);
bool is_native(uint32_t addr);
const char *native_name(uint32_t addr);

/* Arguments of a stdcall or cdecl native function: ARG(0) is the first. */
#define ARG(n) RD(ESP + 4 + 4 * (n))
/* return from a stdcall function with nargs dword arguments */
#define RET_STD(nargs, val) do { EAX = (uint32_t)(val); cpu.last_ret = RD(ESP); ESP += 4 + 4 * (nargs); } while (0)
#define RET_CDECL(val) do { EAX = (uint32_t)(val); cpu.last_ret = RD(ESP); ESP += 4; } while (0)

/* win32/: the native DLLs */
extern const NativeExport winmm_exports[];
extern const NativeExport version_exports[];
extern const NativeExport advapi32_exports[];
extern const NativeExport seh_exports[];
extern const NativeExport user32_exports[];
extern const NativeExport window_exports[];
extern const NativeExport ddraw_exports[];
extern const NativeExport d3d_exports[];
extern const NativeExport gdi32_exports[];
extern const NativeExport dsound_exports[];
extern const NativeExport oleaut32_exports[];
extern const NativeExport shell32_exports[];
bool shell_open_path(const char *path);
/* a device-dependent bitmap from a DIB in guest memory (BITMAPINFOHEADER,
 * colors, bits), as LoadBitmapA makes of a resource */
uint32_t gdi_bitmap_from_dib(uint32_t bitmapinfo);
/* a DC drawing into RGB565 pixels (IDirectDrawSurface7::GetDC), and its
 * release: false if hdc is not a DC of those pixels */
uint32_t gdi_surface_dc(uint32_t pixels, uint32_t pitch, int w, int h);
bool gdi_release_surface_dc(uint32_t hdc, uint32_t pixels);
/* a DirectDraw surface made for Direct3D rendering (DDSCAPS_3DDEVICE) */
bool ddraw_is_3d_surface(uint32_t obj);
bool ddraw_is_texture(uint32_t obj);
struct GpuTex *ddraw_gpu_target(uint32_t obj);
struct GpuTex *ddraw_gpu_texture(uint32_t obj);
bool ddraw_load(uint32_t dst, int dx, int dy, uint32_t src, uint32_t rect);
bool ddraw_gpu_outline(uint32_t obj, uint32_t rect, uint16_t color);
/* post a message to the active top-level window (input from the host) */
void window_post(uint32_t msg, uint32_t wp, uint32_t lp);
/* host mouse input in display mode pixels; button 0 left, 1 right, 2 middle */
void window_mouse_move(int x, int y);
/* host key state by Windows virtual key code */
void window_key_state(int vk, bool down);
void window_key(int vk, int scancode, bool extended, bool down, bool repeat);
void window_char(uint8_t c);
/* DirectDraw exclusive fullscreen: the window covers the screen and shows;
 * false when a window procedure left through an exception */
bool window_cover_screen(uint32_t hwnd, int w, int h);
void window_mouse_button(int button, bool down);
bool window_mouse_down(int button);
void window_cursor(int *x, int *y);
extern const NativeExport dbghelp_exports[];

/* win32/com.c */
/* the vtable of iface (built once): methods is NULL-terminated, in the
 * interface's order; each entry is the native "iface::method" */
uint32_t com_vtable(const char *dll, const char *iface, const char *const *methods);
/* a new object: +0 the vtable, +4 index, the caller's host-side handle */
uint32_t com_new(uint32_t vtable, uint32_t index);
void com_free(uint32_t obj);
#define COM_INDEX(obj) RD((obj) + 4)
bool guid_is(uint32_t guid, const uint8_t want[16]);

/* audio.c */
#define AUDIO_RATE 48000
bool audio_open(void (*mix)(float *out, int frames));
void audio_lock(void);
void audio_unlock(void);

/* gpu.c: the graphics card through SDL_GPU */
typedef struct GpuTex GpuTex;
typedef struct {
    bool blend;                 /* SRCALPHA / INVSRCALPHA */
    bool linear, wrap;          /* sampler: linear filter, wrapping addresses */
    bool flat, specular;        /* flat shading, add the specular colour */
    int scissor[4];             /* x, y, width, height in target pixels */
} GpuState;
struct SDL_GPUDevice *gpu_device(void);      /* NULL without a usable card */
/* whether GfxEngine's Direct3D path draws on the card: software_render
 * off and a card SDL_GPU can use (patches/s4/render.c asks too) */
bool render_on_gpu(void);
GpuTex *gpu_tex_new(int w, int h);
void gpu_tex_free(GpuTex *t);
struct SDL_GPUTexture *gpu_tex_handle(GpuTex *t);
void gpu_tex_upload(GpuTex *t, const uint32_t *rgba, int x, int y, int w, int h);
/* D3DTLVERTEX triangle list (32 bytes a vertex); tex NULL draws white */
void gpu_draw_tl(GpuTex *target, GpuTex *tex, const void *vertices, uint32_t n, const GpuState *st);
void gpu_fill(GpuTex *target, int x0, int y0, int x1, int y1, uint32_t bgra);
void gpu_blit(GpuTex *target, int dx0, int dy0, int dx1, int dy1, GpuTex *src, int sx0, int sy0, int sx1, int sy1,
              bool keyed);
void gpu_flush(void);
void gpu_download_rgb565(GpuTex *t, uint16_t *out);

/* video.c */
void video_set_mode(int w, int h);
/* the sizes the rebuilt graphics panel offers, smallest first: the game's three and the
 * monitor's own from 800x600 on; returns how many */
int video_display_modes(int (*sizes)[2], int max);
/* the display mode the panel chose, at once; the current display mode's size */
void video_show_as_chosen(void);
void video_mode_size(int *w, int *h);
/* show a frame of RGB565 pixels from guest memory */
void video_present_rgb565(uint32_t pixels, int pitch, int w, int h);
/* show a frame the card drew (the Direct3D path) */
void video_present_gpu(GpuTex *t, int w, int h);
void video_gpu_freed(GpuTex *t);
/* window events into USER32's queue; called while the game reads it */
void video_pump(void);
void video_show_cursor(bool show);
/* the launcher's Patches page in the game's window until it is left (patches/s4/menu.c) */
void video_game_menu(void);
void video_apply_vsync(void);    /* the vsync setting on the game window, at once */
/* SetCursorPos: the host pointer to a display mode pixel */
void video_warp_mouse(int x, int y);
/* --screenshot: the last frame as a BMP file (at exit and on a stop) */
void video_save_screenshot(void);
/* the system's per-user folder of ReSettlered IV, no trailing separator (%APPDATA%,
 * ~/.local/share, ~/Library/Application Support) */
char *video_pref_path(void);
/* the logo as a window's icon (video.c; the launcher's window too) */
struct SDL_Window;
void video_window_icon(struct SDL_Window *w);
/* --click MS:X,Y: a scripted left click for tests, in display mode pixels */
void video_add_click(unsigned ms, int x, int y);
void video_add_drag(unsigned ms, int x, int y, int dx, int dy);
/* --type MS:TEXT: scripted typing for tests, '|' is Enter */
void video_add_typing(unsigned ms, const char *text);

/* win32/kernel32.c */
extern const NativeExport kernel32_exports[];
void kernel32_init(void);
uint32_t win_last_error(void);
void win_set_last_error(uint32_t e);
/* TEB of the running guest thread */
uint32_t current_teb(void);

#endif
