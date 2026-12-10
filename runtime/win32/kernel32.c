/* KERNEL32 for the game; it reports Windows XP SP2, the newest system the
 * game was released for. */
#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#ifdef _WIN32
#define VFS_STRCASECMP _stricmp
#else
#include <strings.h>
#define VFS_STRCASECMP strcasecmp
#endif
#include <sys/stat.h>
#include <time.h>
#ifdef _WIN32
#include <io.h>
#define VFS_FDOPEN _fdopen
#define VFS_CLOSE _close
#else
#include <unistd.h>
#define VFS_FDOPEN fdopen
#define VFS_CLOSE close
#endif

#include "host.h"
#include "rt.h"

#define ERROR_INVALID_HANDLE 6
#define ERROR_NOT_ENOUGH_MEMORY 8
#define ERROR_INVALID_PARAMETER 87
#define ERROR_INSUFFICIENT_BUFFER 122
#define ERROR_MOD_NOT_FOUND 126
#define ERROR_PROC_NOT_FOUND 127
#define ERROR_ENVVAR_NOT_FOUND 203

#define STD_HANDLE_BASE 0x10u   /* stdin, stdout, stderr: 0x10, 0x14, 0x18 */

uint32_t current_teb(void) { return cpu.sbase[SEG_FS]; }
uint32_t win_last_error(void) { return RD(current_teb() + 0x34); }
void win_set_last_error(uint32_t e) { WD(current_teb() + 0x34, e); }

static uint32_t env_a, env_w, cmdline_a, cmdline_w;
static uint32_t exception_filter;

static const char *const native_dlls[] = {
    "kernel32", "user32", "gdi32", "advapi32", "shell32", "ole32", "oleaut32", "winmm", "version",
    "ddraw", "dsound", "dinput", "wsock32", "ws2_32", "ntdll", "imm32", "comctl32", "comdlg32", "dbghelp",
};
#define NNATIVE_DLLS (sizeof native_dlls / sizeof *native_dlls)

static int native_dll_index(const char *name)
{
    const char *s = strrchr(name, '\\');
    s = s ? s + 1 : name;
    size_t n = strcspn(s, ".");
    for (size_t i = 0; i < NNATIVE_DLLS; i++)
        if (strlen(native_dlls[i]) == n && !strncasecmp(native_dlls[i], s, n))
            return (int)i;
    return -1;
}

static uint32_t module_handle(const char *name)
{
    uint32_t h = module_by_name(name);
    if (h)
        return module_is_loaded(h) ? h : 0;
    int i = native_dll_index(name);
    return i < 0 ? 0 : NATIVE_HMODULE + (uint32_t)i * 0x10000;
}

static int handle_native_dll(uint32_t h)
{
    if (h < NATIVE_HMODULE || (h - NATIVE_HMODULE) % 0x10000)
        return -1;
    uint32_t i = (h - NATIVE_HMODULE) / 0x10000;
    return i < NNATIVE_DLLS ? (int)i : -1;
}

/* the path the game sees for a module: GUEST_ROOT\Exe\name */
static void module_path(uint32_t h, char *out, size_t n)
{
    for (size_t i = 0; i < nloaded; i++)
        if (loaded[i].info->base == h) {
            snprintf(out, n, "%s\\%s", GUEST_ROOT, loaded[i].info->file);
            for (char *p = out; *p; p++)
                if (*p == '/')
                    *p = '\\';
            return;
        }
    int k = handle_native_dll(h);
    snprintf(out, n, "C:\\WINDOWS\\system32\\%s.dll", k >= 0 ? native_dlls[k] : "unknown");
}

static void k_GetVersion(void) { RET_STD(0, 0x0a280105u); }  /* 5.1.2600, NT */

static void k_GetVersionExA(void)
{
    uint32_t p = ARG(0), size = RD(p);
    if (size != 148 && size != 156) {
        win_set_last_error(ERROR_INSUFFICIENT_BUFFER);
        RET_STD(1, 0);
        return;
    }
    memset(MEM + p + 4, 0, size - 4);
    WD(p + 4, 5);
    WD(p + 8, 1);
    WD(p + 12, 2600);
    WD(p + 16, 2);              /* VER_PLATFORM_WIN32_NT */
    gstrcpy(p + 20, "Service Pack 2");
    if (size == 156)
        WW(p + 148, 2);         /* wServicePackMajor */
    RET_STD(1, 1);
}

static void k_GetModuleHandleA(void)
{
    uint32_t name = ARG(0);
    uint32_t h = name ? module_handle(gstr(name)) : gen_modules[0].base;
    if (!h)
        win_set_last_error(ERROR_MOD_NOT_FOUND);
    RET_STD(1, h);
}

static void k_LoadLibraryA(void)
{
    const char *name = gstr(ARG(0));
    uint32_t h = module_load_library(name);
    if (!h)
        h = module_handle(name);
    if (!h)
        fatal("LoadLibraryA(\"%s\"): not a translated module. Add it to config/modules.json if the game "
              "ships it, or to the native DLLs if it is part of Windows.",
              name);
    RET_STD(1, h);
}

static void k_FreeLibrary(void) { RET_STD(1, 1); }
static void k_DisableThreadLibraryCalls(void) { RET_STD(1, 1); }

static void k_GetProcAddress(void)
{
    uint32_t h = ARG(0), np = ARG(1);
    const char *name = np >= 0x10000 ? gstr(np) : NULL;
    uint16_t ord = (uint16_t)(np < 0x10000 ? np : 0);
    uint32_t a = 0;
    int k = handle_native_dll(h);
    if (k >= 0)
        a = native_address(native_dlls[k], name, ord);
    else
        a = module_export(h, name, ord);
    if (!a)
        win_set_last_error(ERROR_PROC_NOT_FOUND);
    TRACE("GetProcAddress(0x%x, %s) = 0x%x", h, name ? name : "#ord", a);
    RET_STD(2, a);
}

static void k_GetModuleFileNameA(void)
{
    uint32_t h = ARG(0), buf = ARG(1), size = ARG(2);
    char path[300];
    module_path(h ? h : gen_modules[0].base, path, sizeof path);
    uint32_t n = (uint32_t)strlen(path);
    if (!size) {
        RET_STD(3, 0);
        return;
    }
    if (n >= size)
        n = size - 1;
    memcpy(MEM + buf, path, n);
    WB(buf + n, 0);
    RET_STD(3, n);
}

/* Windows folders: outside the game's root, so nothing exists in them */
static void copy_dir_name(const char *dir, uint32_t buf, uint32_t size)
{
    uint32_t n = (uint32_t)strlen(dir);
    if (size <= n) {
        RET_STD(2, n + 1);
        return;
    }
    gstrcpy(buf, dir);
    RET_STD(2, n);
}

static void k_GetWindowsDirectoryA(void) { copy_dir_name("C:\\WINDOWS", ARG(0), ARG(1)); }
static void k_GetSystemDirectoryA(void) { copy_dir_name("C:\\WINDOWS\\system32", ARG(0), ARG(1)); }

static void k_GetCommandLineA(void) { RET_STD(0, cmdline_a); }
static void k_GetCommandLineW(void) { RET_STD(0, cmdline_w); }

static void k_GetStartupInfoA(void)
{
    uint32_t p = ARG(0);
    memset(MEM + p, 0, 68);
    WD(p, 68);
    RET_STD(1, 0);
}

static void k_GetStdHandle(void)
{
    int32_t n = (int32_t)ARG(0);
    RET_STD(1, n >= -12 && n <= -10 ? STD_HANDLE_BASE + 4u * (uint32_t)(-10 - n) : 0xffffffffu);
}

static void k_SetHandleCount(void) { RET_STD(1, ARG(0)); }
static void k_GetCurrentProcess(void) { RET_STD(0, 0xffffffffu); }
static void k_GetCurrentThread(void) { RET_STD(0, 0xfffffffeu); }
static void k_GetCurrentProcessId(void) { RET_STD(0, 1); }
static void k_GetCurrentThreadId(void) { RET_STD(0, thread_current_id()); }

/* The priority is remembered and has no effect: the game raises it around
 * its CPU clock measurement and restores it afterwards. */
static int32_t thread_priority;

static void k_GetThreadPriority(void) { RET_STD(1, (uint32_t)thread_priority); }

static void k_SetThreadPriority(void)
{
    thread_priority = (int32_t)ARG(1);
    RET_STD(2, 1);
}

static void k_ExitProcess(void)
{
    rt_log("ExitProcess(%u)", ARG(0));
    exit((int)ARG(0));
}

static void k_TerminateProcess(void)
{
    rt_log("TerminateProcess(%u)", ARG(1));
    exit((int)ARG(1));
}

static void k_GetLastError(void) { RET_STD(0, win_last_error()); }

static void k_SetLastError(void)
{
    win_set_last_error(ARG(0));
    RET_STD(1, 0);
}

static void k_SetUnhandledExceptionFilter(void)
{
    uint32_t old = exception_filter;
    exception_filter = ARG(0);
    RET_STD(1, old);
}

static void k_OutputDebugStringA(void)
{
    if (opt.verbose >= 1) {
        /* the game ends most strings with a line break and sends some empty */
        char text[1024];
        snprintf(text, sizeof text, "%s", gstr(ARG(0)));
        size_t n = strlen(text);
        while (n && (text[n - 1] == '\n' || text[n - 1] == '\r'))
            text[--n] = 0;
        if (n)
            rt_log("debug: %s", text);
    }
    RET_STD(1, 0);
}

static void k_IsBadPtr(void) { RET_STD(2, 0); }

/* GetProfileStringA(section, key, default, buffer, size): no win.ini, so the
 * default comes back, cut to the buffer as Windows does (Miles asks for "MSS"). */
static void k_GetProfileStringA(void)
{
    uint32_t def = ARG(2), out = ARG(3), n = ARG(4);
    if (!ARG(0) || !ARG(1))
        fatal("GetProfileStringA listing a section, called from 0x%08x", RD(ESP));
    const char *v = def ? gstr(def) : "";
    size_t len = strlen(v);
    if (n == 0) {
        RET_STD(5, 0);
        return;
    }
    if (len > n - 1)
        len = n - 1;
    memcpy(MEM + out, v, len);
    WB(out + (uint32_t)len, 0);
    TRACE("GetProfileStringA(\"%s\", \"%s\") = default \"%s\"", gstr(ARG(0)), gstr(ARG(1)), v);
    RET_STD(5, len);
}

static void k_GetComputerNameA(void)
{
    /* a fixed name: the host's is none of the game's business */
    static const char name[] = "SETTLERS";
    uint32_t buf = ARG(0), size = ARG(1);
    if (RD(size) < sizeof name) {
        WD(size, sizeof name);
        win_set_last_error(111);    /* ERROR_BUFFER_OVERFLOW */
        RET_STD(2, 0);
        return;
    }
    gstrcpy(buf, name);
    WD(size, sizeof name - 1);
    RET_STD(2, 1);
}

/* MMX only (PF_MMX_INSTRUCTIONS_AVAILABLE), as cpuid reports: SSE is not
 * translated, and the FPU has no errata */
static void k_IsProcessorFeaturePresent(void) { RET_STD(1, ARG(0) == 3); }

static void k_GetSystemInfo(void)
{
    uint32_t p = ARG(0);
    memset(MEM + p, 0, 36);
    WD(p + 4, 0x1000);          /* page size */
    WD(p + 8, 0x10000);
    WD(p + 12, 0x7ffeffff);
    WD(p + 16, 1);              /* processor mask */
    WD(p + 20, 1);              /* processors */
    WD(p + 24, 586);            /* PROCESSOR_INTEL_PENTIUM */
    WD(p + 28, 0x10000);        /* allocation granularity */
    WW(p + 32, 6);
    WW(p + 34, 0x0502);
    RET_STD(1, 0);
}

static void k_GlobalMemoryStatus(void)
{
    /* a 2003 machine with 512 MiB: the game sizes caches by it */
    uint32_t p = ARG(0);
    WD(p, 32);
    WD(p + 4, 30);
    WD(p + 8, 0x20000000);
    WD(p + 12, 0x10000000);
    WD(p + 16, 0x40000000);
    WD(p + 20, 0x30000000);
    WD(p + 24, 0x7ffe0000);
    WD(p + 28, 0x70000000);
    RET_STD(1, 0);
}

static void k_GetEnvironmentVariableA(void)
{
    win_set_last_error(ERROR_ENVVAR_NOT_FOUND);
    RET_STD(3, 0);
}

static void k_SetEnvironmentVariableA(void) { RET_STD(2, 1); }
static void k_GetEnvironmentStrings(void) { RET_STD(0, env_a); }
static void k_GetEnvironmentStringsW(void) { RET_STD(0, env_w); }
static void k_FreeEnvironmentStrings(void) { RET_STD(1, 1); }

static void k_GetFileAttributesA(void)
{
    const char *path = gstr(ARG(0));
    uint32_t a = vfs_attributes(path);
    TRACE("GetFileAttributesA(\"%s\") = 0x%x", path, a);
    if (a == 0xffffffffu)
        win_set_last_error(2);  /* ERROR_FILE_NOT_FOUND */
    RET_STD(1, a);
}

/* Attributes are not stored, so this only checks that the file exists; the
 * game clears read-only on its Gfx files at start. */
static void k_SetFileAttributesA(void)
{
    const char *path = gstr(ARG(0));
    bool ok = vfs_attributes(path) != 0xffffffffu;
    TRACE("SetFileAttributesA(\"%s\", 0x%x) = %d", path, ARG(1), ok);
    if (!ok)
        win_set_last_error(2);  /* ERROR_FILE_NOT_FOUND */
    RET_STD(2, ok);
}

static void k_SetCurrentDirectoryA(void)
{
    const char *path = gstr(ARG(0));
    bool ok = vfs_chdir(path);
    TRACE("SetCurrentDirectoryA(\"%s\") = %d", path, ok);
    if (!ok)
        win_set_last_error(3);  /* ERROR_PATH_NOT_FOUND */
    RET_STD(1, ok);
}

static void k_GetCurrentDirectoryA(void)
{
    uint32_t size = ARG(0), buf = ARG(1);
    uint32_t n = (uint32_t)strlen(vfs_cwd());
    if (size <= n) {
        RET_STD(2, n + 1);
        return;
    }
    gstrcpy(buf, vfs_cwd());
    RET_STD(2, n);
}

#define MEM_COMMIT 0x1000u
#define MEM_RESERVE 0x2000u
#define MEM_DECOMMIT 0x4000u
#define MEM_RELEASE 0x8000u
#define HEAP_ZERO_MEMORY 0x8u
#define HEAP_REALLOC_IN_PLACE_ONLY 0x10u

static void k_VirtualAlloc(void)
{
    uint32_t addr = ARG(0), size = ARG(1), type = ARG(2);
    uint32_t r;
    if (addr && !(type & MEM_RESERVE)) {
        /* commit inside a reserved region: regions are committed whole */
        r = addr & ~0xfffu;
    } else {
        r = region_alloc(addr & ~0xffffu, size + (addr & 0xffffu));
        if (r)
            r += addr & 0xffffu & ~0xfffu;
    }
    if (!r)
        win_set_last_error(ERROR_NOT_ENOUGH_MEMORY);
    TRACE("VirtualAlloc(0x%x, 0x%x, 0x%x) = 0x%x", addr, size, type, r);
    RET_STD(4, r);
}

static void k_VirtualFree(void)
{
    uint32_t addr = ARG(0), size = ARG(1), type = ARG(2);
    bool ok = true;
    if (type & MEM_RELEASE)
        ok = region_free(addr);
    else if ((type & MEM_DECOMMIT) && size)
        memset(MEM + addr, 0, size);
    RET_STD(3, ok);
}

static void k_HeapCreate(void) { RET_STD(3, heap_create()); }
static void k_HeapDestroy(void) { RET_STD(1, 1); }
static void k_GetProcessHeap(void) { RET_STD(0, process_heap()); }

/* Every global block is fixed and its handle is its address: the callers
 * lock right after allocating, and NT never moves a locked block either. */
/* No error dialogs exist to suppress; the mode is only remembered. Miles
 * sets it around loading its plugins. */
static uint32_t error_mode;

static void k_SetErrorMode(void)
{
    uint32_t old = error_mode;
    error_mode = ARG(0);
    RET_STD(1, old);
}

static void k_GlobalAlloc(void)
{
    uint32_t flags = ARG(0), size = ARG(1);
    if (flags & ~(uint32_t)(0x2 | 0x40))    /* GMEM_MOVEABLE, GMEM_ZEROINIT */
        fatal("GlobalAlloc with flags 0x%x, called from 0x%08x", flags, RD(ESP));
    uint32_t p = heap_alloc(process_heap(), size ? size : 1, flags & 0x40);
    if (!p)
        win_set_last_error(8);  /* ERROR_NOT_ENOUGH_MEMORY */
    RET_STD(2, p);
}

static void k_GlobalLock(void) { RET_STD(1, ARG(0)); }
static void k_GlobalUnlock(void) { RET_STD(1, 0); }   /* no lock count left */
static void k_GlobalHandle(void) { RET_STD(1, ARG(0)); }

static void k_GlobalFree(void)
{
    if (ARG(0) && !heap_free(process_heap(), ARG(0))) {
        win_set_last_error(6);  /* ERROR_INVALID_HANDLE */
        RET_STD(1, ARG(0));
        return;
    }
    RET_STD(1, 0);
}

static void k_HeapAlloc(void)
{
    uint32_t p = heap_alloc(ARG(0), ARG(2), ARG(1) & HEAP_ZERO_MEMORY);
    if (!p)
        win_set_last_error(ERROR_NOT_ENOUGH_MEMORY);
    RET_STD(3, p);
}

static void k_HeapFree(void) { RET_STD(3, heap_free(ARG(0), ARG(2))); }

static void k_HeapReAlloc(void)
{
    uint32_t h = ARG(0), flags = ARG(1), p = ARG(2), size = ARG(3);
    uint32_t r;
    if (flags & HEAP_REALLOC_IN_PLACE_ONLY) {
        uint32_t old = heap_size(h, p);
        r = heap_resize(p, size) ? p : 0;
        if (r && (flags & HEAP_ZERO_MEMORY) && size > old)
            memset(MEM + p + old, 0, size - old);
    } else {
        r = heap_realloc(h, p, size, flags & HEAP_ZERO_MEMORY);
    }
    if (!r)
        win_set_last_error(ERROR_NOT_ENOUGH_MEMORY);
    RET_STD(4, r);
}

static void k_HeapSize(void) { RET_STD(3, heap_size(ARG(0), ARG(2))); }
static void k_HeapValidate(void) { RET_STD(3, 1); }

#define TLS_SLOTS 0xe10u
static uint64_t tls_used;

static void k_TlsAlloc(void)
{
    for (uint32_t i = 0; i < 64; i++)
        if (!(tls_used >> i & 1)) {
            tls_used |= 1ull << i;
            WD(current_teb() + TLS_SLOTS + 4 * i, 0);
            RET_STD(0, i);
            return;
        }
    RET_STD(0, 0xffffffffu);
}

static void k_TlsFree(void)
{
    uint32_t i = ARG(0);
    if (i < 64)
        tls_used &= ~(1ull << i);
    RET_STD(1, i < 64);
}

static void k_TlsGetValue(void)
{
    uint32_t i = ARG(0);
    if (i >= 64) {
        win_set_last_error(ERROR_INVALID_PARAMETER);
        RET_STD(1, 0);
        return;
    }
    win_set_last_error(0);
    RET_STD(1, RD(current_teb() + TLS_SLOTS + 4 * i));
}

static void k_TlsSetValue(void)
{
    uint32_t i = ARG(0);
    if (i < 64)
        WD(current_teb() + TLS_SLOTS + 4 * i, ARG(1));
    RET_STD(2, i < 64);
}

/* kernel objects by handle; named mutexes are the game's single-instance check */
#define HANDLE_BASE 0x100u
#define MAX_HANDLES 1024
enum { H_FREE, H_MUTEX, H_FILE, H_FIND, H_PROCESS, H_THREAD, H_SNAPSHOT, H_MAPPING, H_EVENT };
typedef struct {
    int type;
    char *name;
    FILE *f;                    /* H_FILE, H_MAPPING (its own stream) */
    uint32_t size;              /* H_MAPPING */
    int thread;                 /* H_THREAD: index in thread.c */
    bool manual, signaled;      /* H_EVENT */
    uint32_t owner, count;      /* H_MUTEX: owning thread id and recursion */
    char **found;               /* H_FIND: matching names, host spelling */
    size_t nfound, next;
    char *dir;                  /* H_FIND: guest directory of the pattern */
} KObject;
static KObject objects[MAX_HANDLES];

static uint32_t handle_new(int type, const char *name)
{
    for (uint32_t i = 0; i < MAX_HANDLES; i++)
        if (objects[i].type == H_FREE) {
            objects[i].type = type;
            objects[i].name = name ? strdup(name) : NULL;
            return HANDLE_BASE + 4 * i;
        }
    fatal("more than %d open handles", MAX_HANDLES);
}

static KObject *handle_get(uint32_t h)
{
    if (h < HANDLE_BASE || (h - HANDLE_BASE) % 4 || (h - HANDLE_BASE) / 4 >= MAX_HANDLES)
        return NULL;
    KObject *o = &objects[(h - HANDLE_BASE) / 4];
    return o->type == H_FREE ? NULL : o;
}

/* MSVCRT's _open closes a handle of unknown type again, so files must
 * say FILE_TYPE_DISK */
static void k_GetFileType(void)
{
    uint32_t h = ARG(0);
    KObject *o = handle_get(h);
    uint32_t type = 0;                                          /* FILE_TYPE_UNKNOWN */
    if (h >= STD_HANDLE_BASE && h <= STD_HANDLE_BASE + 8)
        type = 2;                                               /* FILE_TYPE_CHAR */
    else if (o && o->type == H_FILE)
        type = 1;                                               /* FILE_TYPE_DISK */
    else
        win_set_last_error(6);                                  /* ERROR_INVALID_HANDLE */
    RET_STD(1, type);
}

static KObject *named_object(int type, const char *name)
{
    for (uint32_t i = 0; name && i < MAX_HANDLES; i++)
        if (objects[i].type == type && objects[i].name && !strcmp(objects[i].name, name))
            return &objects[i];
    return NULL;
}

static void k_CreateMutexA(void)
{
    uint32_t name = ARG(2);
    const char *n = name ? gstr(name) : NULL;
    win_set_last_error(named_object(H_MUTEX, n) ? 183 : 0);   /* ERROR_ALREADY_EXISTS */
    uint32_t h = handle_new(H_MUTEX, n);
    if (ARG(1)) {
        handle_get(h)->owner = thread_current_id();
        handle_get(h)->count = 1;
    }
    RET_STD(3, h);
}

static void k_OpenMutexA(void)
{
    const char *n = gstr(ARG(2));
    if (!named_object(H_MUTEX, n)) {
        win_set_last_error(2);  /* ERROR_FILE_NOT_FOUND */
        RET_STD(3, 0);
        return;
    }
    RET_STD(3, handle_new(H_MUTEX, n));
}

static void k_ReleaseMutex(void)
{
    KObject *o = handle_get(ARG(0));
    if (!o || o->type != H_MUTEX || o->owner != thread_current_id()) {
        win_set_last_error(288);    /* ERROR_NOT_OWNER */
        RET_STD(1, 0);
        return;
    }
    if (!--o->count)
        o->owner = 0;
    RET_STD(1, 1);
}

/* the thread a handle names: the pseudo handle -2 is the running one */
static int thread_of(uint32_t h, const char *fn)
{
    if (h == 0xfffffffeu)
        return thread_by_id(thread_current_id());
    KObject *o = handle_get(h);
    if (!o || o->type != H_THREAD)
        fatal("%s of 0x%08x, not a thread, called from 0x%08x", fn, h, RD(ESP));
    return o->thread;
}

/* CreateThread(security, stack size, start, param, flags, id *) */
static void k_CreateThread(void)
{
    uint32_t flags = ARG(4), idp = ARG(5), id;
    if (flags & ~(uint32_t)(0x4 | 0x10000))     /* CREATE_SUSPENDED, STACK_SIZE_PARAM_IS_A_RESERVATION */
        fatal("CreateThread with flags 0x%x, called from 0x%08x", flags, RD(ESP));
    int i = thread_create(ARG(2), ARG(3), ARG(1), flags & 0x4, &id);
    uint32_t h = handle_new(H_THREAD, NULL);
    handle_get(h)->thread = i;
    if (idp)
        WD(idp, id);
    RET_STD(6, h);
}

static void k_ExitThread(void) { thread_exit(ARG(0)); }

static void k_GetExitCodeThread(void)
{
    uint32_t code;
    bool done = thread_done(thread_of(ARG(0), "GetExitCodeThread"), &code);
    WD(ARG(1), done ? code : 259);  /* STILL_ACTIVE */
    RET_STD(2, 1);
}

static void k_ResumeThread(void) { RET_STD(1, (uint32_t)thread_suspend(thread_of(ARG(0), "ResumeThread"), -1)); }
static void k_SuspendThread(void) { RET_STD(1, (uint32_t)thread_suspend(thread_of(ARG(0), "SuspendThread"), 1)); }

/* CreateEventA(security, manual reset, initially signaled, name) */
static void k_CreateEventA(void)
{
    if (ARG(3))
        fatal("CreateEventA with a name (\"%s\"), called from 0x%08x", gstr(ARG(3)), RD(ESP));
    uint32_t h = handle_new(H_EVENT, NULL);
    handle_get(h)->manual = ARG(1) != 0;
    handle_get(h)->signaled = ARG(2) != 0;
    RET_STD(4, h);
}

static KObject *event_of(uint32_t h, const char *fn)
{
    KObject *o = handle_get(h);
    if (!o || o->type != H_EVENT)
        fatal("%s of 0x%08x, not an event, called from 0x%08x", fn, h, RD(ESP));
    return o;
}

static void k_SetEvent(void)
{
    event_of(ARG(0), "SetEvent")->signaled = true;
    RET_STD(1, 1);
}

static void k_ResetEvent(void)
{
    event_of(ARG(0), "ResetEvent")->signaled = false;
    RET_STD(1, 1);
}

/* whether a wait on the object would succeed now */
static bool object_ready(uint32_t h)
{
    KObject *o = handle_get(h);
    if (!o && h != 0xfffffffeu)
        fatal("wait on unknown handle 0x%x", h);
    switch (o ? o->type : H_THREAD) {
    case H_EVENT: return o->signaled;
    case H_MUTEX: return !o->owner || o->owner == thread_current_id();
    case H_THREAD: return thread_done(o ? o->thread : thread_by_id(thread_current_id()), NULL);
    default: fatal("wait on handle 0x%x of type %d", h, o->type);
    }
}

/* what a successful wait does to the object */
static void object_take(uint32_t h)
{
    KObject *o = handle_get(h);
    if (!o)
        return;
    if (o->type == H_EVENT && !o->manual)
        o->signaled = false;
    else if (o->type == H_MUTEX) {
        o->owner = thread_current_id();
        o->count++;
    }
}

typedef struct {
    uint32_t handles, n;
    bool all;
} WaitSet;

static bool wait_ready(void *ctx)
{
    WaitSet *w = ctx;
    uint32_t ready = 0;
    for (uint32_t i = 0; i < w->n; i++)
        ready += object_ready(RD(w->handles + 4 * i));
    return w->all ? ready == w->n : ready > 0;
}

static uint64_t wait_deadline(uint32_t ms) { return ms == 0xffffffffu ? 0 : host_time_us() + (uint64_t)ms * 1000 + (ms == 0); }

/* WAIT_OBJECT_0 + index, or WAIT_TIMEOUT (0x102) */
static uint32_t wait_objects(uint32_t handles, uint32_t n, bool all, uint32_t ms)
{
    WaitSet w = {handles, n, all};
    if (!wait_ready(&w) && (ms == 0 || !thread_wait(wait_deadline(ms), wait_ready, &w)))
        return 0x102;
    for (uint32_t i = 0; i < n; i++) {
        uint32_t h = RD(handles + 4 * i);
        if (object_ready(h)) {
            object_take(h);
            if (!all)
                return i;
        }
    }
    return 0;
}

static void k_WaitForSingleObject(void)
{
    /* the handle is the argument on the guest stack: a one-element array */
    RET_STD(2, wait_objects(ESP + 4, 1, false, ARG(1)));
}

/* WaitForMultipleObjects(count, handles, wait all, ms) */
static void k_WaitForMultipleObjects(void)
{
    RET_STD(4, wait_objects(ARG(1), ARG(0), ARG(2) != 0, ARG(3)));
}

/* State in the guest's RTL_CRITICAL_SECTION (LockCount +4, RecursionCount +8,
 * OwningThread +12); only a thread that gave way inside one makes another wait. */
static bool cs_free(void *ctx) { return RD((uint32_t)(uintptr_t)ctx + 12) == 0; }

static void k_EnterCriticalSection(void)
{
    uint32_t cs = ARG(0), me = thread_current_id();
    if (RD(cs + 12) != me) {
        if (RD(cs + 12))
            thread_wait(0, cs_free, (void *)(uintptr_t)cs);
        WD(cs + 12, me);
        WD(cs + 8, 0);
    }
    WD(cs + 8, RD(cs + 8) + 1);
    WD(cs + 4, RD(cs + 8) - 1);
    RET_STD(1, 0);
}

static void k_LeaveCriticalSection(void)
{
    uint32_t cs = ARG(0);
    if (RD(cs + 12) != thread_current_id() || !RD(cs + 8))
        fatal("LeaveCriticalSection of 0x%08x not held by this thread, called from 0x%08x", cs, RD(ESP));
    WD(cs + 8, RD(cs + 8) - 1);
    if (!RD(cs + 8)) {
        WD(cs + 12, 0);
        WD(cs + 4, 0xffffffffu);
    } else {
        WD(cs + 4, RD(cs + 8) - 1);
    }
    RET_STD(1, 0);
}

static void k_CloseHandle(void)
{
    KObject *o = handle_get(ARG(0));
    if (!o) {
        win_set_last_error(ERROR_INVALID_HANDLE);
        RET_STD(1, 0);
        return;
    }
    if (o->f)
        fclose(o->f);
    free(o->name);
    memset(o, 0, sizeof *o);
    RET_STD(1, 1);
}

static void k_DuplicateHandle(void)
{
    uint32_t src = ARG(1), out = ARG(3);
    uint32_t h;
    if (src == 0xffffffffu)
        h = handle_new(H_PROCESS, NULL);
    else if (src == 0xfffffffeu) {
        h = handle_new(H_THREAD, NULL);
        handle_get(h)->thread = thread_by_id(thread_current_id());
    }
    else if (handle_get(src) && handle_get(src)->type == H_MUTEX)
        h = handle_new(H_MUTEX, handle_get(src)->name);
    else
        fatal("DuplicateHandle of handle 0x%x from 0x%08x is not implemented", src, RD(ESP));
    if (out)
        WD(out, h);
    RET_STD(7, 1);
}

/* Toolhelp module lists: the translated modules, for BB_Support's trace */
static void k_CreateToolhelp32Snapshot(void)
{
    if (!(ARG(0) & 0x8))        /* TH32CS_SNAPMODULE */
        fatal("CreateToolhelp32Snapshot(0x%x) from 0x%08x is not implemented", ARG(0), RD(ESP));
    RET_STD(2, handle_new(H_SNAPSHOT, NULL));
}

static void module_entry(void)
{
    KObject *o = handle_get(ARG(0));
    uint32_t e = ARG(1);
    if (!o || o->type != H_SNAPSHOT || o->next >= nloaded) {
        win_set_last_error(18); /* ERROR_NO_MORE_FILES */
        RET_STD(2, 0);
        return;
    }
    const ModuleInfo *m = loaded[o->next++].info;
    memset(MEM + e + 4, 0, 548 - 4);
    WD(e + 4, 1);
    WD(e + 8, 1);
    WD(e + 12, 1);
    WD(e + 16, 1);
    WD(e + 20, m->base);
    WD(e + 24, m->size);
    WD(e + 28, m->base);
    snprintf((char *)MEM + e + 32, 256, "%s", m->name);
    module_path(m->base, (char *)MEM + e + 288, 260);
    RET_STD(2, 1);
}

static void k_Module32First(void)
{
    KObject *o = handle_get(ARG(0));
    if (o)
        o->next = 0;
    module_entry();
}

static void k_Module32Next(void) { module_entry(); }

static void k_InitializeCriticalSection(void)
{
    uint32_t cs = ARG(0);
    memset(MEM + cs, 0, 24);
    WD(cs + 4, 0xffffffffu);    /* LockCount */
    RET_STD(1, 0);
}

static void k_CriticalSectionNop(void) { RET_STD(1, 0); }

static void k_InterlockedIncrement(void)
{
    uint32_t p = ARG(0), v = RD(p) + 1;
    WD(p, v);
    RET_STD(1, v);
}

static void k_InterlockedDecrement(void)
{
    uint32_t p = ARG(0), v = RD(p) - 1;
    WD(p, v);
    RET_STD(1, v);
}

static void k_InterlockedExchange(void)
{
    uint32_t p = ARG(0), old = RD(p);
    WD(p, ARG(1));
    RET_STD(2, old);
}

static void k_InterlockedCompareExchange(void)
{
    uint32_t p = ARG(0), old = RD(p);
    if (old == ARG(2))
        WD(p, ARG(1));
    RET_STD(3, old);
}

#define GENERIC_WRITE 0x40000000u
#define CREATE_NEW 1
#define CREATE_ALWAYS 2
#define OPEN_EXISTING 3
#define OPEN_ALWAYS 4
#define TRUNCATE_EXISTING 5

static FILE *file_of(uint32_t h)
{
    KObject *o = handle_get(h);
    return o && o->type == H_FILE ? o->f : NULL;
}

static FILE *open_vfs_file(const char *path, VfsOpenMode mode, const char *fd_mode)
{
    int fd = vfs_open(path, mode);
    if (fd < 0)
        return NULL;
    FILE *f = VFS_FDOPEN(fd, fd_mode);
    if (!f)
        VFS_CLOSE(fd);
    return f;
}

static void k_CreateFileA(void)
{
    const char *path = gstr(ARG(0));
    uint32_t access = ARG(1), disp = ARG(4);
    char canonical[600];
    bool path_valid = vfs_absolute(path, canonical, sizeof canonical);
    VfsInfo info;
    bool exists = path_valid && vfs_info(path, &info);
    bool is_dir = exists && info.is_dir;
    FILE *f = NULL;
    uint32_t err = 0;
    if (is_dir)
        err = 5;                /* ERROR_ACCESS_DENIED */
    else if (!exists && (disp == OPEN_EXISTING || disp == TRUNCATE_EXISTING))
        err = 2;                /* ERROR_FILE_NOT_FOUND */
    else if (exists && disp == CREATE_NEW)
        err = 80;               /* ERROR_FILE_EXISTS */
    else if (!(access & GENERIC_WRITE)) {
        f = exists ? open_vfs_file(path, VFS_OPEN_READ, "rb") : NULL;
        if (!f)
            err = exists ? 5 : 2;
    } else {
        bool truncate = disp == CREATE_ALWAYS || disp == TRUNCATE_EXISTING || !exists;
        if (disp == CREATE_NEW) {
            f = open_vfs_file(path, VFS_OPEN_NEW, "r+b");
        } else if (truncate) {
            f = open_vfs_file(path, VFS_OPEN_WRITE, "w+b");
        } else if (!vfs_copy_up(path)) {
            err = 5;
        } else {
            f = open_vfs_file(path, VFS_OPEN_UPDATE, "r+b");
        }
        if (!f && !err)
            err = 5;
    }
    TRACE("CreateFileA(\"%s\", 0x%x, %u) = %s", path, access, disp,
          f ? "opened" : "failed");
    if (!f) {
        win_set_last_error(err);
        RET_STD(7, 0xffffffffu);
        return;
    }
    /* OPEN_ALWAYS and CREATE_ALWAYS report whether the file was there. */
    win_set_last_error(exists && (disp == OPEN_ALWAYS || disp == CREATE_ALWAYS) ? 183 : 0);
    uint32_t h = handle_new(H_FILE, canonical);
    handle_get(h)->f = f;
    RET_STD(7, h);
}

/* Read-only mappings: a view is a copy of the file in a fresh region. The
 * mapping reopens the file, since the game may close its handle meanwhile. */
#define PAGE_READONLY 0x02u
#define FILE_MAP_READ 0x04u

/* CreateFileMappingA(file, security, protect, size high, size low, name) */
static void k_CreateFileMappingA(void)
{
    KObject *file = handle_get(ARG(0));
    uint32_t protect = ARG(2), hi = ARG(3), lo = ARG(4);
    if (!file || file->type != H_FILE)
        fatal("CreateFileMappingA of 0x%08x (not a file), called from 0x%08x", ARG(0), RD(ESP));
    if ((protect & 0xff) != PAGE_READONLY || ARG(5))
        fatal("CreateFileMappingA with protection 0x%x%s, called from 0x%08x", protect, ARG(5) ? " and a name" : "",
              RD(ESP));
    FILE *f = open_vfs_file(file->name, VFS_OPEN_READ, "rb");
    if (!f) {
        win_set_last_error(5);
        RET_STD(6, 0);
        return;
    }
    fseek(f, 0, SEEK_END);
    long end = ftell(f);
    uint32_t size = hi || lo ? lo : (uint32_t)end;
    if (hi || end < 0 || size > (uint32_t)end) {
        /* growing a file through a read-only mapping fails on Windows too */
        fclose(f);
        win_set_last_error(8);  /* ERROR_NOT_ENOUGH_MEMORY */
        RET_STD(6, 0);
        return;
    }
    uint32_t h = handle_new(H_MAPPING, file->name);
    handle_get(h)->f = f;
    handle_get(h)->size = size;
    RET_STD(6, h);
}

/* MapViewOfFile(mapping, access, offset high, offset low, bytes) */
static void k_MapViewOfFile(void)
{
    KObject *m = handle_get(ARG(0));
    uint32_t access = ARG(1), off = ARG(3), n = ARG(4);
    if (!m || m->type != H_MAPPING)
        fatal("MapViewOfFile of 0x%08x (not a mapping), called from 0x%08x", ARG(0), RD(ESP));
    if (access != FILE_MAP_READ || ARG(2))
        fatal("MapViewOfFile with access 0x%x at 0x%x%08x, called from 0x%08x", access, ARG(2), off, RD(ESP));
    if (off > m->size || (n && n > m->size - off)) {
        win_set_last_error(5);
        RET_STD(5, 0);
        return;
    }
    if (!n)
        n = m->size - off;
    uint32_t view = region_alloc(0, n ? n : 1);
    if (!view) {
        win_set_last_error(8);
        RET_STD(5, 0);
        return;
    }
    if (fseek(m->f, (long)off, SEEK_SET) || fread(MEM + view, 1, n, m->f) != n)
        fatal("MapViewOfFile: cannot read %u bytes of %s", n, m->name);
    TRACE("MapViewOfFile(%s, +0x%x, 0x%x) = 0x%08x", m->name, off, n, view);
    RET_STD(5, view);
}

static void k_UnmapViewOfFile(void)
{
    if (!region_free(ARG(0))) {
        win_set_last_error(487);    /* ERROR_INVALID_ADDRESS */
        RET_STD(1, 0);
        return;
    }
    RET_STD(1, 1);
}

static void k_ReadFile(void)
{
    uint32_t h = ARG(0), buf = ARG(1), n = ARG(2), done = ARG(3);
    FILE *f = file_of(h);
    if (!f) {
        if (h >= STD_HANDLE_BASE && h <= STD_HANDLE_BASE + 8) {
            if (done)
                WD(done, 0);
            RET_STD(5, 1);
            return;
        }
        win_set_last_error(ERROR_INVALID_HANDLE);
        RET_STD(5, 0);
        return;
    }
    size_t got = fread(MEM + buf, 1, n, f);
    if (done)
        WD(done, (uint32_t)got);
    RET_STD(5, 1);
}

static void k_WriteFile(void)
{
    uint32_t h = ARG(0), buf = ARG(1), n = ARG(2), done = ARG(3);
    FILE *f = file_of(h);
    if (!f && h >= STD_HANDLE_BASE + 4 && h <= STD_HANDLE_BASE + 8)
        f = stderr;             /* the game's console output goes to the log */
    if (!f) {
        win_set_last_error(ERROR_INVALID_HANDLE);
        RET_STD(5, 0);
        return;
    }
    size_t put = fwrite(MEM + buf, 1, n, f);
    if (done)
        WD(done, (uint32_t)put);
    RET_STD(5, put == n);
}

static void k_SetFilePointer(void)
{
    uint32_t h = ARG(0), hi = ARG(2), how = ARG(3);
    int32_t dist = (int32_t)ARG(1);
    FILE *f = file_of(h);
    if (!f) {
        win_set_last_error(ERROR_INVALID_HANDLE);
        RET_STD(4, 0xffffffffu);
        return;
    }
    if (hi && RD(hi) != 0 && RD(hi) != 0xffffffffu)
        fatal("SetFilePointer beyond 4 GiB on %s", handle_get(h)->name);
    int whence = how == 0 ? SEEK_SET : how == 1 ? SEEK_CUR : SEEK_END;
    if (fseek(f, dist, whence)) {
        win_set_last_error(131);    /* ERROR_NEGATIVE_SEEK */
        RET_STD(4, 0xffffffffu);
        return;
    }
    if (hi)
        WD(hi, 0);
    RET_STD(4, (uint32_t)ftell(f));
}

static void k_GetFileSize(void)
{
    uint32_t h = ARG(0), hi = ARG(1);
    FILE *f = file_of(h);
    if (!f) {
        win_set_last_error(ERROR_INVALID_HANDLE);
        RET_STD(2, 0xffffffffu);
        return;
    }
    long pos = ftell(f);
    fseek(f, 0, SEEK_END);
    long size = ftell(f);
    fseek(f, pos, SEEK_SET);
    if (hi)
        WD(hi, 0);
    RET_STD(2, (uint32_t)size);
}

static void k_FlushFileBuffers(void)
{
    FILE *f = file_of(ARG(0));
    if (f)
        fflush(f);
    RET_STD(1, 1);
}

static void k_SetEndOfFile(void)
{
    fatal("SetEndOfFile on %s is not implemented", handle_get(ARG(0)) ? handle_get(ARG(0))->name : "?");
}

/* CopyFileA(from, to, fail if exists): the copy lands in the user folder
 * like every write; the source may be in the game folder */
static void k_CopyFileA(void)
{
    const char *from = gstr(ARG(0)), *to = gstr(ARG(1));
    uint32_t err = 0;
    char from_absolute[600], to_absolute[600];
    bool same_path = vfs_absolute(from, from_absolute, sizeof from_absolute) &&
                     vfs_absolute(to, to_absolute, sizeof to_absolute) &&
                     !VFS_STRCASECMP(from_absolute, to_absolute);
    FILE *in = same_path ? NULL : open_vfs_file(from, VFS_OPEN_READ, "rb");
    FILE *out = NULL;
    VfsInfo destination;
    bool destination_exists = vfs_info(to, &destination);

    if (same_path)
        err = 5;                /* ERROR_ACCESS_DENIED: source and destination are identical */
    else if (!in)
        err = 2;                /* ERROR_FILE_NOT_FOUND */
    else if (ARG(2) && destination_exists)
        err = 80;               /* ERROR_FILE_EXISTS */
    else
        out = open_vfs_file(to, ARG(2) ? VFS_OPEN_NEW : VFS_OPEN_WRITE, "wb");
    if (!out && !err)
        err = 5;                /* ERROR_ACCESS_DENIED */

    char buf[65536];
    while (!err) {
        size_t n = fread(buf, 1, sizeof buf, in);
        if (n && fwrite(buf, 1, n, out) != n) {
            err = 112;          /* ERROR_DISK_FULL */
            break;
        }
        if (ferror(in)) {
            err = 5;
            break;
        }
        if (feof(in))
            break;
        if (!n) {
            err = 5;
            break;
        }
    }
    if (in && fclose(in) && !err)
        err = 5;
    if (out && fclose(out) && !err)
        err = 112;
    TRACE("CopyFileA(\"%s\", \"%s\") = %u", from, to, err);
    if (err)
        win_set_last_error(err);
    RET_STD(3, !err);
}

static void k_DeleteFileA(void)
{
    const char *path = gstr(ARG(0));
    bool ok = vfs_delete(path);
    TRACE("DeleteFileA(\"%s\") = %d", path, ok);
    if (!ok)
        win_set_last_error(2);
    RET_STD(1, ok);
}

static void k_CreateDirectoryA(void)
{
    const char *path = gstr(ARG(0));
    bool ok = vfs_mkdir(path);
    TRACE("CreateDirectoryA(\"%s\") = %d", path, ok);
    if (!ok)
        win_set_last_error(3);
    RET_STD(2, ok);
}

/* WIN32_FIND_DATAA for the next name of a search; false at the end */
static bool find_fill(KObject *o, uint32_t data)
{
    while (o->next < o->nfound) {
        const char *name = o->found[o->next++];
        char guest[600];
        snprintf(guest, sizeof guest, "%s%s", o->dir, name);
        VfsInfo st;
        if (!vfs_info(guest, &st))
            continue;
        memset(MEM + data, 0, 320);
        WD(data, st.is_dir ? 0x10 : 0x80);
        uint64_t ft = (uint64_t)st.mtime * 10000000ull + 116444736000000000ull;
        for (int k = 0; k < 3; k++) {
            WD(data + 4 + 8 * k, (uint32_t)ft);
            WD(data + 8 + 8 * k, (uint32_t)(ft >> 32));
        }
        WD(data + 32, (uint32_t)(st.size >> 32));
        WD(data + 28, (uint32_t)st.size);
        snprintf((char *)MEM + data + 44, 260, "%s", name);
        return true;
    }
    return false;
}

static void k_FindFirstFileA(void)
{
    const char *pat = gstr(ARG(0));
    char dir[600];
    char **names;
    size_t n = vfs_find(pat, &names, dir, sizeof dir);
    TRACE("FindFirstFileA(\"%s\"): %zu", pat, n);
    uint32_t h = handle_new(H_FIND, pat);
    KObject *o = handle_get(h);
    o->found = names;
    o->nfound = n;
    o->dir = strdup(dir);
    if (!find_fill(o, ARG(1))) {
        for (size_t i = 0; i < o->nfound; i++)
            free(o->found[i]);
        free(o->found);
        free(o->dir);
        free(o->name);
        memset(o, 0, sizeof *o);
        win_set_last_error(2);
        RET_STD(2, 0xffffffffu);
        return;
    }
    RET_STD(2, h);
}

static void k_FindNextFileA(void)
{
    KObject *o = handle_get(ARG(0));
    if (!o || o->type != H_FIND) {
        win_set_last_error(ERROR_INVALID_HANDLE);
        RET_STD(2, 0);
        return;
    }
    if (!find_fill(o, ARG(1))) {
        win_set_last_error(18);     /* ERROR_NO_MORE_FILES */
        RET_STD(2, 0);
        return;
    }
    RET_STD(2, 1);
}

static void k_FindClose(void)
{
    KObject *o = handle_get(ARG(0));
    if (!o || o->type != H_FIND) {
        RET_STD(1, 0);
        return;
    }
    for (size_t i = 0; i < o->nfound; i++)
        free(o->found[i]);
    free(o->found);
    free(o->dir);
    free(o->name);
    memset(o, 0, sizeof *o);
    RET_STD(1, 1);
}

static uint64_t start_us;

static void k_GetTickCount(void) { RET_STD(0, (uint32_t)((host_time_us() - start_us) / 1000)); }

static void k_QueryPerformanceFrequency(void)
{
    uint32_t p = ARG(0);
    WD(p, 1000000);
    WD(p + 4, 0);
    RET_STD(1, 1);
}

static void k_QueryPerformanceCounter(void)
{
    uint32_t p = ARG(0);
    uint64_t t = host_time_us();
    WD(p, (uint32_t)t);
    WD(p + 4, (uint32_t)(t >> 32));
    RET_STD(1, 1);
}

/* Sleep(ms): the other guest threads run meanwhile; Sleep(0) gives way */
static void k_Sleep(void)
{
    uint32_t ms = ARG(0);
    if (ms == 0)
        thread_yield();
    else
        thread_wait(ms == 0xffffffffu ? 0 : host_time_us() + (uint64_t)ms * 1000, NULL, NULL);
    RET_STD(1, 0);
}

static void put_systemtime(uint32_t p, const struct tm *tm, unsigned ms)
{
    WW(p, (uint16_t)(tm->tm_year + 1900));
    WW(p + 2, (uint16_t)(tm->tm_mon + 1));
    WW(p + 4, (uint16_t)tm->tm_wday);
    WW(p + 6, (uint16_t)tm->tm_mday);
    WW(p + 8, (uint16_t)tm->tm_hour);
    WW(p + 10, (uint16_t)tm->tm_min);
    WW(p + 12, (uint16_t)tm->tm_sec);
    WW(p + 14, (uint16_t)ms);
}

static void k_GetLocalTime(void)
{
    time_t t = time(NULL);
    struct tm tm = *localtime(&t);
    put_systemtime(ARG(0), &tm, (unsigned)(host_time_us() / 1000 % 1000));
    RET_STD(1, 0);
}

static void k_GetSystemTime(void)
{
    time_t t = time(NULL);
    struct tm tm = *gmtime(&t);
    put_systemtime(ARG(0), &tm, (unsigned)(host_time_us() / 1000 % 1000));
    RET_STD(1, 0);
}

/* Minutes to add to local time for UTC: the host's offset now, without
 * daylight saving rules, shared by both functions so the times agree. */
static long tz_bias_minutes(void)
{
    time_t now = time(NULL);
    struct tm lt = *localtime(&now), gt = *gmtime(&now);
    lt.tm_isdst = 0;
    return (long)difftime(mktime(&gt), mktime(&lt)) / 60;
}

static void k_GetTimeZoneInformation(void)
{
    memset(MEM + ARG(0), 0, 172);
    WD(ARG(0), (uint32_t)(int32_t)tz_bias_minutes());
    RET_STD(1, 0);              /* TIME_ZONE_ID_UNKNOWN */
}

static uint64_t get_filetime(uint32_t p) { return RD(p) | (uint64_t)RD(p + 4) << 32; }

static void put_filetime(uint32_t p, uint64_t ft)
{
    WD(p, (uint32_t)ft);
    WD(p + 4, (uint32_t)(ft >> 32));
}

/* FileTimeToLocalFileTime(utc, local): 100 ns units */
static void k_FileTimeToLocalFileTime(void)
{
    put_filetime(ARG(1), get_filetime(ARG(0)) - (uint64_t)(int64_t)tz_bias_minutes() * 600000000ull);
    RET_STD(2, 1);
}

/* FileTimeToSystemTime(filetime, SYSTEMTIME *): the calendar date of a
 * FILETIME, no time zone involved */
static void k_FileTimeToSystemTime(void)
{
    uint64_t ft = get_filetime(ARG(0));
    if (ft >> 63) {
        win_set_last_error(87);
        RET_STD(2, 0);
        return;
    }
    time_t t = (time_t)((int64_t)(ft / 10000000ull) - 11644473600ll);
    const struct tm *tm = gmtime(&t);   /* NULL before 1970 on some hosts */
    if (!tm) {
        win_set_last_error(87);
        RET_STD(2, 0);
        return;
    }
    put_systemtime(ARG(1), tm, (unsigned)(ft / 10000ull % 1000));
    RET_STD(2, 1);
}

static void k_GetSystemTimeAsFileTime(void)
{
    /* 100 ns units since 1601 */
    uint64_t ft = (uint64_t)time(NULL) * 10000000ull + 116444736000000000ull;
    WD(ARG(0), (uint32_t)ft);
    WD(ARG(0) + 4, (uint32_t)(ft >> 32));
    RET_STD(1, 0);
}

/* Code page 1252 taken as Latin-1: 0x80-0x9f (euro sign, curly quotes)
 * become C1 controls. */

static void k_GetACP(void) { RET_STD(0, 1252); }
static void k_GetOEMCP(void) { RET_STD(0, 850); }

static void k_GetCPInfo(void)
{
    uint32_t p = ARG(1);
    memset(MEM + p, 0, 20);
    WD(p, 1);                   /* MaxCharSize */
    WB(p + 4, '?');
    RET_STD(2, 1);
}

static void k_IsValidCodePage(void) { RET_STD(1, ARG(0) == 1252 || ARG(0) == 850 || ARG(0) == 437); }

static void k_MultiByteToWideChar(void)
{
    uint32_t src = ARG(2), dst = ARG(4), dstlen = ARG(5);
    int32_t srclen = (int32_t)ARG(3);
    uint32_t n = srclen < 0 ? (uint32_t)strlen(gstr(src)) + 1 : (uint32_t)srclen;
    if (!dstlen) {
        RET_STD(6, n);
        return;
    }
    if (dstlen < n) {
        win_set_last_error(ERROR_INSUFFICIENT_BUFFER);
        RET_STD(6, 0);
        return;
    }
    for (uint32_t i = 0; i < n; i++)
        WW(dst + 2 * i, RB(src + i));
    RET_STD(6, n);
}

static void k_WideCharToMultiByte(void)
{
    uint32_t src = ARG(2), dst = ARG(4), dstlen = ARG(5), used_default = ARG(7);
    int32_t srclen = (int32_t)ARG(3);
    uint32_t n = 0;
    if (srclen < 0) {
        while (RW(src + 2 * n))
            n++;
        n++;
    } else {
        n = (uint32_t)srclen;
    }
    if (used_default)
        WD(used_default, 0);
    if (!dstlen) {
        RET_STD(8, n);
        return;
    }
    if (dstlen < n) {
        win_set_last_error(ERROR_INSUFFICIENT_BUFFER);
        RET_STD(8, 0);
        return;
    }
    for (uint32_t i = 0; i < n; i++) {
        uint16_t c = RW(src + 2 * i);
        if (c > 0xff && used_default)
            WD(used_default, 1);
        WB(dst + i, c > 0xff ? '?' : (uint8_t)c);
    }
    RET_STD(8, n);
}

/* CT_CTYPE1 bits of a Latin-1 character */
static uint16_t ctype1(unsigned c)
{
    enum { C1_UPPER = 1, C1_LOWER = 2, C1_DIGIT = 4, C1_SPACE = 8, C1_PUNCT = 0x10, C1_CNTRL = 0x20, C1_BLANK = 0x40,
           C1_XDIGIT = 0x80, C1_ALPHA = 0x100 };
    if (c < 0x80) {
        uint16_t t = 0;
        if (isupper((int)c)) t |= C1_UPPER | C1_ALPHA;
        if (islower((int)c)) t |= C1_LOWER | C1_ALPHA;
        if (isdigit((int)c)) t |= C1_DIGIT;
        if (isspace((int)c)) t |= C1_SPACE;
        if (ispunct((int)c)) t |= C1_PUNCT;
        if (iscntrl((int)c)) t |= C1_CNTRL;
        if (c == ' ' || c == '\t') t |= C1_BLANK;
        if (isxdigit((int)c)) t |= C1_XDIGIT;
        return t;
    }
    if (c < 0xa0)
        return C1_CNTRL;
    if (c == 0xa0)
        return C1_SPACE | C1_BLANK;
    if (c >= 0xc0 && c <= 0xde && c != 0xd7)
        return C1_UPPER | C1_ALPHA;
    if (c >= 0xdf && c != 0xf7)
        return C1_LOWER | C1_ALPHA;
    return C1_PUNCT;
}

static unsigned latin1_lower(unsigned c)
{
    return (c >= 'A' && c <= 'Z') || (c >= 0xc0 && c <= 0xde && c != 0xd7) ? c + 0x20 : c;
}

static unsigned latin1_upper(unsigned c)
{
    return (c >= 'a' && c <= 'z') || (c >= 0xe0 && c <= 0xfe && c != 0xf7) ? c - 0x20 : c;
}

static void string_types(uint32_t type, uint32_t src, int32_t len, uint32_t out, bool wide)
{
    if (type != 1)
        fatal("GetStringType with type %u is not implemented", type);
    uint32_t n = 0;
    if (len < 0) {
        while (wide ? RW(src + 2 * n) : RB(src + n))
            n++;
        n++;
    } else {
        n = (uint32_t)len;
    }
    for (uint32_t i = 0; i < n; i++) {
        unsigned c = wide ? RW(src + 2 * i) : RB(src + i);
        WW(out + 2 * i, c > 0xff ? 0x100 : ctype1(c));
    }
}

static void k_GetStringTypeA(void)
{
    string_types(ARG(1), ARG(2), (int32_t)ARG(3), ARG(4), false);
    RET_STD(5, 1);
}

static void k_GetStringTypeW(void)
{
    string_types(ARG(0), ARG(1), (int32_t)ARG(2), ARG(3), true);
    RET_STD(4, 1);
}

#define LCMAP_LOWERCASE 0x100u
#define LCMAP_UPPERCASE 0x200u

static uint32_t map_string(uint32_t flags, uint32_t src, int32_t len, uint32_t dst, uint32_t dstlen, bool wide)
{
    if (flags & ~(LCMAP_LOWERCASE | LCMAP_UPPERCASE))
        fatal("LCMapString with flags 0x%x is not implemented", flags);
    uint32_t n = 0;
    if (len < 0) {
        while (wide ? RW(src + 2 * n) : RB(src + n))
            n++;
        n++;
    } else {
        n = (uint32_t)len;
    }
    if (!dstlen)
        return n;
    if (dstlen < n) {
        win_set_last_error(ERROR_INSUFFICIENT_BUFFER);
        return 0;
    }
    for (uint32_t i = 0; i < n; i++) {
        unsigned c = wide ? RW(src + 2 * i) : RB(src + i);
        if (c <= 0xff)
            c = flags & LCMAP_LOWERCASE ? latin1_lower(c) : flags & LCMAP_UPPERCASE ? latin1_upper(c) : c;
        if (wide)
            WW(dst + 2 * i, (uint16_t)c);
        else
            WB(dst + i, (uint8_t)c);
    }
    return n;
}

static void k_LCMapStringA(void)
{
    RET_STD(6, map_string(ARG(1), ARG(2), (int32_t)ARG(3), ARG(4), ARG(5), false));
}

static void k_LCMapStringW(void)
{
    RET_STD(6, map_string(ARG(1), ARG(2), (int32_t)ARG(3), ARG(4), ARG(5), true));
}

static void k_GetUserDefaultLCID(void) { RET_STD(0, 0x0407); }   /* de-DE */

/* The answers for de-DE, matching GetUserDefaultLCID. Only the types the
 * game and its DLLs have asked for are known; any other stops loudly. */
static void k_GetLocaleInfoA(void)
{
    uint32_t type = ARG(1) & 0xffff, out = ARG(2), n = ARG(3);
    const char *v;
    switch (type) {
    case 0x01: v = "0407"; break;               /* LOCALE_ILANGUAGE */
    case 0x03: v = "DEU"; break;                /* LOCALE_SABBREVLANGNAME */
    default:
        fatal("GetLocaleInfoA: locale type 0x%x unknown, called from 0x%08x", ARG(1), RD(ESP));
    }
    uint32_t len = (uint32_t)strlen(v) + 1;
    TRACE("GetLocaleInfoA(0x%x, 0x%x) = \"%s\"", ARG(0), ARG(1), v);
    if (n != 0 && n < len) {
        win_set_last_error(122);                /* ERROR_INSUFFICIENT_BUFFER */
        RET_STD(4, 0);
        return;
    }
    if (n != 0)
        memcpy(MEM + out, v, len);
    RET_STD(4, len);
}

/* exceptions are dispatched in seh.c */

static void k_UnhandledExceptionFilter(void) { fatal("UnhandledExceptionFilter called from 0x%08x", RD(ESP)); }

const NativeExport kernel32_exports[] = {
    {"kernel32", "GetVersion", k_GetVersion},
    {"kernel32", "GetVersionExA", k_GetVersionExA},
    {"kernel32", "GetModuleHandleA", k_GetModuleHandleA},
    {"kernel32", "LoadLibraryA", k_LoadLibraryA},
    {"kernel32", "FreeLibrary", k_FreeLibrary},
    {"kernel32", "DisableThreadLibraryCalls", k_DisableThreadLibraryCalls},
    {"kernel32", "GetProcAddress", k_GetProcAddress},
    {"kernel32", "GetModuleFileNameA", k_GetModuleFileNameA},
    {"kernel32", "GetWindowsDirectoryA", k_GetWindowsDirectoryA},
    {"kernel32", "GetSystemDirectoryA", k_GetSystemDirectoryA},
    {"kernel32", "GetCommandLineA", k_GetCommandLineA},
    {"kernel32", "GetCommandLineW", k_GetCommandLineW},
    {"kernel32", "GetStartupInfoA", k_GetStartupInfoA},
    {"kernel32", "GetStdHandle", k_GetStdHandle},
    {"kernel32", "GetFileType", k_GetFileType},
    {"kernel32", "SetHandleCount", k_SetHandleCount},
    {"kernel32", "GetCurrentProcess", k_GetCurrentProcess},
    {"kernel32", "GetCurrentThread", k_GetCurrentThread},
    {"kernel32", "GetCurrentProcessId", k_GetCurrentProcessId},
    {"kernel32", "GetCurrentThreadId", k_GetCurrentThreadId},
    {"kernel32", "GetThreadPriority", k_GetThreadPriority},
    {"kernel32", "SetThreadPriority", k_SetThreadPriority},
    {"kernel32", "ExitProcess", k_ExitProcess},
    {"kernel32", "TerminateProcess", k_TerminateProcess},
    {"kernel32", "GetLastError", k_GetLastError},
    {"kernel32", "SetLastError", k_SetLastError},
    {"kernel32", "SetUnhandledExceptionFilter", k_SetUnhandledExceptionFilter},
    {"kernel32", "UnhandledExceptionFilter", k_UnhandledExceptionFilter},
    {"kernel32", "OutputDebugStringA", k_OutputDebugStringA},
    {"kernel32", "IsBadReadPtr", k_IsBadPtr},
    {"kernel32", "GetComputerNameA", k_GetComputerNameA},
    {"kernel32", "CopyFileA", k_CopyFileA},
    {"kernel32", "CreateFileMappingA", k_CreateFileMappingA},
    {"kernel32", "MapViewOfFile", k_MapViewOfFile},
    {"kernel32", "UnmapViewOfFile", k_UnmapViewOfFile},
    {"kernel32", "GetProfileStringA", k_GetProfileStringA},
    {"kernel32", "IsBadWritePtr", k_IsBadPtr},
    {"kernel32", "IsProcessorFeaturePresent", k_IsProcessorFeaturePresent},
    {"kernel32", "GetSystemInfo", k_GetSystemInfo},
    {"kernel32", "GlobalMemoryStatus", k_GlobalMemoryStatus},
    {"kernel32", "GetEnvironmentVariableA", k_GetEnvironmentVariableA},
    {"kernel32", "SetEnvironmentVariableA", k_SetEnvironmentVariableA},
    {"kernel32", "GetEnvironmentStrings", k_GetEnvironmentStrings},
    {"kernel32", "GetEnvironmentStringsA", k_GetEnvironmentStrings},
    {"kernel32", "GetEnvironmentStringsW", k_GetEnvironmentStringsW},
    {"kernel32", "FreeEnvironmentStringsA", k_FreeEnvironmentStrings},
    {"kernel32", "FreeEnvironmentStringsW", k_FreeEnvironmentStrings},
    {"kernel32", "GetFileAttributesA", k_GetFileAttributesA},
    {"kernel32", "SetFileAttributesA", k_SetFileAttributesA},
    {"kernel32", "SetCurrentDirectoryA", k_SetCurrentDirectoryA},
    {"kernel32", "CreateFileA", k_CreateFileA},
    {"kernel32", "ReadFile", k_ReadFile},
    {"kernel32", "WriteFile", k_WriteFile},
    {"kernel32", "SetFilePointer", k_SetFilePointer},
    {"kernel32", "GetFileSize", k_GetFileSize},
    {"kernel32", "FlushFileBuffers", k_FlushFileBuffers},
    {"kernel32", "SetEndOfFile", k_SetEndOfFile},
    {"kernel32", "DeleteFileA", k_DeleteFileA},
    {"kernel32", "CreateDirectoryA", k_CreateDirectoryA},
    {"kernel32", "FindFirstFileA", k_FindFirstFileA},
    {"kernel32", "FindNextFileA", k_FindNextFileA},
    {"kernel32", "FindClose", k_FindClose},
    {"kernel32", "GetCurrentDirectoryA", k_GetCurrentDirectoryA},
    {"kernel32", "VirtualAlloc", k_VirtualAlloc},
    {"kernel32", "VirtualFree", k_VirtualFree},
    {"kernel32", "HeapCreate", k_HeapCreate},
    {"kernel32", "HeapDestroy", k_HeapDestroy},
    {"kernel32", "GetProcessHeap", k_GetProcessHeap},
    {"kernel32", "HeapAlloc", k_HeapAlloc},
    {"kernel32", "SetErrorMode", k_SetErrorMode},
    {"kernel32", "GlobalAlloc", k_GlobalAlloc},
    {"kernel32", "GlobalLock", k_GlobalLock},
    {"kernel32", "GlobalUnlock", k_GlobalUnlock},
    {"kernel32", "GlobalHandle", k_GlobalHandle},
    {"kernel32", "GlobalFree", k_GlobalFree},
    {"kernel32", "HeapFree", k_HeapFree},
    {"kernel32", "HeapReAlloc", k_HeapReAlloc},
    {"kernel32", "HeapSize", k_HeapSize},
    {"kernel32", "HeapValidate", k_HeapValidate},
    {"kernel32", "TlsAlloc", k_TlsAlloc},
    {"kernel32", "TlsFree", k_TlsFree},
    {"kernel32", "TlsGetValue", k_TlsGetValue},
    {"kernel32", "TlsSetValue", k_TlsSetValue},
    {"kernel32", "CreateMutexA", k_CreateMutexA},
    {"kernel32", "OpenMutexA", k_OpenMutexA},
    {"kernel32", "ReleaseMutex", k_ReleaseMutex},
    {"kernel32", "CloseHandle", k_CloseHandle},
    {"kernel32", "WaitForSingleObject", k_WaitForSingleObject},
    {"kernel32", "DuplicateHandle", k_DuplicateHandle},
    {"kernel32", "CreateToolhelp32Snapshot", k_CreateToolhelp32Snapshot},
    {"kernel32", "Module32First", k_Module32First},
    {"kernel32", "Module32Next", k_Module32Next},
    {"kernel32", "InitializeCriticalSection", k_InitializeCriticalSection},
    {"kernel32", "DeleteCriticalSection", k_CriticalSectionNop},
    {"kernel32", "EnterCriticalSection", k_EnterCriticalSection},
    {"kernel32", "LeaveCriticalSection", k_LeaveCriticalSection},
    {"kernel32", "CreateThread", k_CreateThread},
    {"kernel32", "ExitThread", k_ExitThread},
    {"kernel32", "GetExitCodeThread", k_GetExitCodeThread},
    {"kernel32", "ResumeThread", k_ResumeThread},
    {"kernel32", "SuspendThread", k_SuspendThread},
    {"kernel32", "CreateEventA", k_CreateEventA},
    {"kernel32", "SetEvent", k_SetEvent},
    {"kernel32", "ResetEvent", k_ResetEvent},
    {"kernel32", "WaitForMultipleObjects", k_WaitForMultipleObjects},
    {"kernel32", "InterlockedIncrement", k_InterlockedIncrement},
    {"kernel32", "InterlockedDecrement", k_InterlockedDecrement},
    {"kernel32", "InterlockedExchange", k_InterlockedExchange},
    {"kernel32", "InterlockedCompareExchange", k_InterlockedCompareExchange},
    {"kernel32", "GetTickCount", k_GetTickCount},
    {"kernel32", "QueryPerformanceFrequency", k_QueryPerformanceFrequency},
    {"kernel32", "QueryPerformanceCounter", k_QueryPerformanceCounter},
    {"kernel32", "Sleep", k_Sleep},
    {"kernel32", "GetLocalTime", k_GetLocalTime},
    {"kernel32", "GetSystemTime", k_GetSystemTime},
    {"kernel32", "GetSystemTimeAsFileTime", k_GetSystemTimeAsFileTime},
    {"kernel32", "GetTimeZoneInformation", k_GetTimeZoneInformation},
    {"kernel32", "FileTimeToLocalFileTime", k_FileTimeToLocalFileTime},
    {"kernel32", "FileTimeToSystemTime", k_FileTimeToSystemTime},
    {"kernel32", "GetACP", k_GetACP},
    {"kernel32", "GetOEMCP", k_GetOEMCP},
    {"kernel32", "GetCPInfo", k_GetCPInfo},
    {"kernel32", "IsValidCodePage", k_IsValidCodePage},
    {"kernel32", "MultiByteToWideChar", k_MultiByteToWideChar},
    {"kernel32", "WideCharToMultiByte", k_WideCharToMultiByte},
    {"kernel32", "GetStringTypeA", k_GetStringTypeA},
    {"kernel32", "GetStringTypeW", k_GetStringTypeW},
    {"kernel32", "LCMapStringA", k_LCMapStringA},
    {"kernel32", "LCMapStringW", k_LCMapStringW},
    {"kernel32", "GetUserDefaultLCID", k_GetUserDefaultLCID},
    {"kernel32", "GetLocaleInfoA", k_GetLocaleInfoA},
    {NULL, NULL, NULL},
};

static uint32_t guest_wstrdup(const char *s)
{
    uint32_t n = (uint32_t)strlen(s) + 1, p = guest_alloc(2 * n);
    for (uint32_t i = 0; i < n; i++)
        WW(p + 2 * i, (uint8_t)s[i]);
    return p;
}

void kernel32_init(void)
{
    start_us = host_time_us();
    char cmd[300];
    snprintf(cmd, sizeof cmd, "\"%s\\%s\"", GUEST_ROOT, gen_modules[0].file);
    for (char *p = cmd; *p; p++)
        if (*p == '/')
            *p = '\\';
    cmdline_a = guest_strdup(cmd);
    cmdline_w = guest_wstrdup(cmd);
    /* an empty environment, so nothing of the host's leaks into the game */
    env_a = guest_alloc(2);
    env_w = guest_alloc(4);
}
