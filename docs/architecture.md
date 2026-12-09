# Architecture

ReSettlered IV turns the x86 code of Die Siedler IV Gold into C before the
build and links it with a native runtime. Nothing is emulated: the game's
functions run as compiled C, and the Windows functions they import are C
functions of the runtime.

```
player's game folder ──> recomp ──> gen/*.c ──┐
                          (Capstone)          ├──> cc ──> build/resettlered4
                         runtime/*.c ─────────┘
```

## Modules

`config/modules.json` lists the PE files to translate, in load order, each
with a config file in `config/` matched by sha256: the executable, the
game's own DLLs, the Microsoft C and C++ runtimes it ships, Miles
(`mss32.dll`) and Bink (`binkw32.dll`). The Windows DLLs are implemented
natively in `runtime/win32/`.

Each module gets a fixed base at translation time: its preferred base, the
config's `"base"`, or the next free 64 KiB slot if it has relocations.
The recompiler relocates the image to that base before analysing it, so
the generated code holds final absolute addresses; the runtime applies the
same relocation when it maps the player's file (`common/pe.c` is shared by
both, so the two cannot disagree).

| Module | Base | Size |
|---|---|---|
| `S4_Main.exe` | 0x00400000 | 0x636000 (no relocations, cannot move) |
| `BB_Support.dll` | 0x18000000 | 0x9000 |
| `EventEngine.dll` | 0x18400000 | 0x6000 |
| `GuiEngine2.dll` | 0x18800000 | 0x13000 |
| `GfxEngine.dll` | 0x18c00000 | 0xc6000 |
| `SoundEngine.dll` | 0x19000000 | 0x9000 |
| `VideoEngine.dll` | 0x19400000 | 0x5000 |
| `EconomyAI.dll` | 0x19800000 | 0x1c000 |
| `MapAccess.dll` | 0x19c00000 | 0xc000 |
| `S4_BBGCClient.dll` | 0x1a400000 | 0x16000 |
| `MapGenerator.dll` | 0x1a800000 | 0x12000 |
| `RTComp.dll` | 0x10000000 | 0x1e000 |
| `Utility.dll` | 0x10020000 (relocated) | 0x19000 |
| `SaveGameAccess.dll` | 0x1ac00000 | 0xb000 |
| `mss32.dll` | 0x21100000 | 0x5e000 |
| `mssv29.asi` | 0x26400000 | 0x2c000 |
| `mssv12.asi` | 0x26600000 | 0x27000 |
| `mp3dec.asi` | 0x26f00000 | 0x2a000 |
| `binkw32.dll` | 0x30000000 | 0x6c000 |
| `MSVCRT.DLL` | 0x78000000 | 0x44000 |
| `MSVCIRT.DLL` | 0x780a0000 | 0x12000 |
| `MSVCP60.DLL` | 0x780c0000 | 0x61000 |

How much of each module is translated: [coverage.md](coverage.md). All bases are
the preferred ones except `Utility.dll`'s, which wants the same base as
`RTComp.dll` and moves to the next free slot, as Windows would move it.

A module marked `"on_demand": true` in `modules.json` is mapped at start
like the others, but its `DllMain` runs only at the first `LoadLibraryA`
of it, and `GetModuleHandleA` does not find it before. These are the
DLLs the game and Miles load themselves: the three Miles plugins,
`RTComp.dll`, `Utility.dll` and `SaveGameAccess.dll`.

## The recompiler (`recomp/`)

`recomp GAME_DIR OUT_DIR [CONFIG_DIR]`, run by `make`.

1. **Load** (`recomp.c`): find each file case-insensitively, check its
   sha256 against the config, parse and map it (`common/pe.c`).
2. **Analyse** (`an.c`): recursive descent with Capstone from the entry
   point, the exports and the config's `extra_entries`. Then rounds of
   speculative exploration of candidate addresses:
   - a DLL's candidates are its relocated dwords that point into code;
   - `S4_Main.exe` has no relocations, so its candidates are aligned
     dwords in the data sections and immediates in known code. Only a
     candidate on a 16-byte boundary right after the end of another
     function (or alignment filler, or a section start) may become a new
     function: VC6 aligns functions that way, and one wrongly accepted
     candidate would block real code by overlapping it.
   A candidate is accepted only if everything it reaches decodes, stays in
   code and does not overlap known instructions, and contains no
   instruction compilers do not emit (a list in `an.c`). `wait` is on that
   list unless an x87 instruction or another `wait` stands next to it:
   `fstcw` and `fstsw` are `wait` plus the store, and the CRT linked into
   the Miles plugins puts a `wait` after stores to raise pending FPU
   exceptions.

   Two passes seed code that nothing calls directly:
   - C++ exception handling (`eh_seeds`): every `mov eax, FuncInfo; jmp`
     handler stub whose FuncInfo starts with the magic 0x1993052x, the
     unwind funclets of its unwind map, the catch blocks of its try map,
     and each catch block's continuation (the `mov eax, addr; ret` the
     block ends with).
   - Import thunks (`thunk_seeds`): `jmp [IAT slot]` after filler, a `ret`
     or another thunk. Data points at them (an imported copy constructor
     in a `ThrowInfo`), and they are 6 bytes apart, not 16-byte aligned.
3. **Jump tables**: VC6 `cmp reg, N; ja; jmp [reg*4 + table]`, with or
   without a byte table in between. A table may start with one unused slot
   (MSVCRT's `memmove`). A table jump in the generated code accepts any
   table target of its function, because `memmove` indexes one table with
   negative values and reads its neighbour. `cmp reg, N; jae; neg reg;
   jmp [reg*4 + end]` is a table of N slots ending at `end` (MSVCRT's
   `memmove`, 0x7800584b). Where no bounds check marks the table at all
   (MSVCRT's `memcpy` tail at 0x7801022c), its targets are listed in the
   config's `extra_entries`. A call to the import thunk of a function that
   never returns (`_CxxThrowException`, `ExitProcess`, ...) ends the code
   like a direct call to it.
   A pointer from the data of a module without relocations into code the
   analysis already knows becomes a function entry only on a 16-byte
   boundary: any number there can look like a code address, and one that
   lands inside a function cuts it in two.
4. **Generate** (`codegen.c`): one C function per guest function,
   `f_XXXXXXXX_orig`, with `f_XXXXXXXX` as a weak alias so a patch can
   replace it. x87 instructions use `runtime/fpu.h`, MMX instructions
   `runtime/mmx.h`. For TinyCC, which never inlines, the memory, stack
   and x87 load and store helpers there are macros. Instructions the generator does not support become a
   loud `rt_unimpl` call; in the current modules these are the 738
   3DNow! instructions of `mp3dec.asi`, on paths that never run. Flags
   are computed only where something reads them; a jump or fall-through
   into another function counts that function's flags on entry as read.

Output in `gen/`: `funcs.h`, `code_NNN.c` (150 functions per file),
`hot/code_NNN.c` (the hot functions, 8 per file, see Start),
`functable.c` (address to function, sorted), `modules.c` (name, file,
sha256, base, size, entry of each module), `analysis.log` (rejected
candidates with the reason, how the code bytes split into reached,
padding, data and not reached, every stretch of 16 bytes or more of code
the analysis did not reach, and those a pointer in the data names). The
recompiler prints the coverage per module, the share of the code with
padding and data left out (collected in `coverage.md`).

## The runtime (`runtime/`)

### Guest memory

All guest memory is one 4 GiB reservation at host address
0x100000000000, so a guest address `a` is `MEM + a` and generated code
needs no translation table.

| Guest range | Use |
|---|---|
| 0x00100000..0x00200000 | main thread stack (`ESP` starts at 0x001ffff0) |
| 0x00400000..0x00a36000 | `S4_Main.exe` |
| 0x00f00000 | heap handles (nothing stored there) |
| 0x40000000..0x78000000 | `VirtualAlloc` regions and the heaps |
| 0x78000000.. | translated DLLs |
| 0x7f000000.. | pseudo module handles of native DLLs, 64 KiB apart |
| 0x7ffde000 | thread information block (`fs` base) |
| 0x7ffdf000 | process environment block |
| 0xffeffff0 | return address of calls the runtime makes into the guest |
| 0xfff00000.. | magic addresses of native functions, 4 bytes apart |

Heaps (`mem.c`) keep their free lists on the host and only an 8-byte
header in guest memory, so a guest overrun damages its neighbour, as on
Windows, but not the allocator.

### Calls and returns

The `cpu` struct holds the registers. A guest `call` pushes the return
address on the guest stack, as the hardware would, and on a shadow stack of
expected return addresses, then calls the C function. `RET` sets
`cpu.last_ret` to the address it popped. If that differs from the expected
one (a `push addr; ret`, an unwinding `longjmp`), `rt_ret_mismatch` either
unwinds the host stack to the frame that expects it or runs the code at
that address as a continuation.

Indirect calls and jumps go through `rt_call` and `rt_jump`
(`dispatch.c`): a binary search in `gen_functable`, or a native function
if the address is in the magic range.

A native function calls back into guest code (a window procedure, an
exception handler, a DLL entry point) with `guest_call()`: it pushes the
arguments, then `guest_call` pushes `RT_RETURN` as the return address.

### The CPU

The runtime presents a Pentium MMX class CPU: `cpuid` leaf 1 reports FPU,
TSC and MMX (no CMOV, no SSE, which the generator does not translate),
`rdtsc` counts at 1 GHz. `EFLAGS` keeps the AC and ID bits that `popfd`
writes, because the game detects `cpuid` by toggling ID. The MMX
registers `cpu.mm[0..7]` are separate from the x87 stack; on real
hardware they alias, which matters only to code that mixes both without
`emms`.

### Exceptions

`RaiseException` (`win32/seh.c`) builds an `EXCEPTION_RECORD` and a
`CONTEXT` on the guest stack and calls the handlers on the `fs:[0]`
chain, as Windows does; MSVCRT's `__CxxFrameHandler` (translated) does
the C++ part. A catch block ends by returning its continuation address;
MSVCRT then resets `ESP` and jumps there, which is a return into an outer
guest frame. The shadow stack unwinds the host stack to that frame, and
every native function in between sees `guest_call()` return false and
returns at once. `RtlUnwind` calls the handlers with the unwinding flag
and pops the chain.

### Imports

The loader (`loader.c`) binds every import of every translated module:

- to an export of another translated module (forwarders followed);
- otherwise to a magic address from `native_address()` (`win32/native.c`).
  Every import gets one, implemented or not, so loading never fails.

A native function reads its stdcall arguments from the guest stack
(`ARG(n)`), sets `EAX` and pops its arguments (`RET_STD`). Implemented so
far: the parts of `KERNEL32` the C runtime and the game's start-up use
(`win32/kernel32.c`), `WINMM`'s timer (`winmm.c`), `VERSION`
(`version.c`), `ADVAPI32`'s registry in memory (`advapi32.c`), a few
`DBGHELP` calls (`dbghelp.c`), and from `USER32` the string formatting,
`MessageBoxA`, icons, cursors and bitmaps (`user32.c`) and the window
model (`window.c`). Resources of the loaded modules (version, icons,
cursors, bitmaps) are found with `module_resource()` in `loader.c`.
File mappings are read-only copies of the file in a fresh memory region:
the game maps its `.gfx` sets and `0.snd` whole and only reads them.

OLEAUT32 (`oleaut32.c`) has BSTRs and VARIANTs for MapAccess and
SaveGameAccess. Imports by ordinal get the name Windows exports at that
ordinal (`native.c`), so `oleaut32!#2` is `SysAllocString`.

`ShellExecuteA` resolves local HTML and PDF documents through the game
filesystem and opens them through SDL. If the document is missing,
the guest gets the shell's file-not-found result.

COM objects (`com.c`) live in guest memory: a vtable pointer and the
index of the host object. Every vtable slot is a native address named
`Interface::Method`, so a method nobody implemented stops with its name.
DirectDraw 7 (`ddraw.c`) keeps RGB565 surfaces in guest memory and shows
whatever reaches the primary surface. Direct3D 7 (`d3d.c`) has a HAL
device with the caps and texture formats GfxEngine's capability check
asks for (`game-notes.md`, Graphics start). It keeps the device state
and copies textures (`Load`); textures are DirectDraw surfaces with
their own 16-bit format. `DrawPrimitive` draws on the graphics card
(`gpu.c`, SDL_GPU) and stops on any state the shaders do not do.

A surface Direct3D draws into becomes owned by the card: its pixels are
uploaded once and from then on live there, and blits into it (the
panels, colour fills, GfxEngine's copy of its scene surface to the back
buffer, which takes the back buffer to the card too) are drawn as quads.
A `Lock` or `GetDC` on such a surface downloads its pixels into guest
memory and gives it back to the CPU; the next Direct3D use uploads only
what the CPU changed (GfxEngine does this every frame with hardware
landscape and software objects). The selection outline patch uses the
same GPU fills as DirectDraw to avoid a scene download during a drag.
A blit of such a surface onto itself
(GfxEngine moves its scene while the map scrolls) goes through a
temporary texture, since one pass cannot read and draw the same one.
SDL_GPU picks Direct3D 12 on Windows; Vulkan (`SDL_GPU_DRIVER=vulkan`)
works in a window but not headless, where SDL's offscreen video driver
offers no Vulkan. `Flip` moves the card's textures along
the chain like the pixels, and a
primary on the card is presented by `video.c` through its renderer,
which then runs on the same SDL_GPU device (`SDL_CreateGPURenderer`, only
with `software_render` off). Textures are uploaded as RGBA8 through a
table per format and colour key, and only the part changed since the
last upload (locks, blits and `Load` mark it). `gpu.c` collects a frame's
draws and records them into one command buffer, a copy pass and render
passes each time a texture still in use must change, and submits at the
present. The shaders (`runtime/shaders/`) are compiled ahead of time for
Vulkan, Direct3D 12 and Metal (`make shaders`).
DirectSound (`dsound.c`) is a software device: buffers live in guest
memory, so `Lock` returns pointers into them, and it reports no hardware
buffers and no 3D, so Miles mixes in software into one streaming
secondary buffer. `audio.c` opens one SDL audio stream (48 kHz, stereo,
float); on SDL's audio thread the playing buffers are resampled
(linear), scaled by volume and pan, and summed, and their play cursors
move by what SDL took, so the cursor Miles polls is where the host
really is. The mixer reads only under `audio_lock` (the stream's lock),
which the guest side also takes to change a buffer. Headless runs use
SDL's dummy driver, which consumes sound at the real rate, and `--wav`
writes a copy of the output for checking.

### Picture and text

`video.c` opens an SDL3 window at the game's display mode, scaled by the
largest whole factor that fits 80% of the desktop, with black bars when
the window's shape differs. Each present uploads the primary surface as
an RGB565 texture and pumps SDL's events into the message queue.
`--screenshot` writes the last frame as a BMP at exit and on a stop;
`--exit-after MS` ends a test run.

`gdi32.c` draws GDI into the game's pixels: memory DCs over 32-bit
bitmaps, DCs over DirectDraw surfaces (`IDirectDrawSurface7::GetDC`),
`BitBlt` between them, and text. The game asks only for Arial; the
runtime renders Liberation Sans, which has Arial's metrics, with
stb_truetype (`third_party/`), both built into the program by
`tools/bin2c.c`. Weights from 600 up take the bold face, as Windows does
with Arial's two faces; `ANTIALIASED_QUALITY` fonts are blended, others
are drawn at half coverage. Bytes above 0x7f are read in the code page
of the font's charset, as Windows does: 1250 for `EASTEUROPE_CHARSET`
(GuiEngine2 asks for it in Polish, Czech and Hungarian), 1251 for
`RUSSIAN_CHARSET`, 1252 otherwise; another charset stops loudly.

### Windows and messages

`win32/window.c` keeps window classes, windows and one message queue in
host memory. Window procedures are guest code, called with `guest_call`
from inside the native function that sends the message, in the order
Windows uses: `CreateWindowExA` sends `WM_NCCREATE` and `WM_CREATE` with a
`CREATESTRUCTA` on the guest stack; the first `ShowWindow` of a top-level
window sends `WM_SHOWWINDOW`, the activation messages (`WM_ACTIVATEAPP`,
`WM_NCACTIVATE`, `WM_ACTIVATE`, `WM_SETFOCUS`), `WM_SIZE` and `WM_MOVE`.
`PeekMessageA` and `GetMessageA` return posted messages, then `WM_QUIT`,
then due `WM_TIMER`s. A window has no frame: its client area is the
whole window. Mouse motion and buttons from SDL become `WM_MOUSEMOVE`
and the button messages, in display mode pixels, sent as Windows does to
the window with the capture or else the visible top-level window under
the pointer. The queue holds one pending `WM_MOUSEMOVE` per window with
the latest position, as Windows does. The game's window stays hidden until DirectDraw's exclusive
fullscreen `SetDisplayMode` makes it cover the screen and shows it
(`window_cover_screen`), as the real DirectDraw does. Keys become
`WM_KEYDOWN`/`WM_KEYUP` (`WM_SYSKEY*` with Alt) with Windows virtual key
codes and scan codes, typed text `WM_CHAR` in code page 1252; they go to
the main window, since the game's window is never activated.
`GetKeyState` and `GetAsyncKeyState` read one key table that the mouse
buttons share. `GetCursorPos`, `SetCursorPos` and `ClipCursor` work on
the pointer position (`SetCursorPos` also moves the host pointer, which
the game's right-button scrolling relies on), and `ShowCursor`/`SetCursor` show or hide the host
pointer. In a headless run there is no input except `--click`;
`GetMessageA` with nothing to wait for stops loudly.

### Loud stops

Missing code stops the program with the address and what was expected:

- a call to an import without an implementation:
  `missing import kernel32!OpenMutexA, called from 0x0058283b`;
- a call or jump to an address the analysis did not translate, with the
  nearest function below and a hint to add it to `extra_entries`;
- a jump table slot that points somewhere unknown;
- an untranslated instruction, `int`, a divide error, a memory fault in
  guest memory (with the guest address).

Every stop prints the registers and the guest call stack from the shadow
stack. `-v` logs every native call with its caller.

### Start

`main.c` first calls `module_load()`, which hands the runtime the tables
of the generated code (`gen_functable`, `gen_modules`): the build with
`make` links `gen/` in (`module_static.c`); the build `make tcc`
(`build/resettlered4-tcc`, the program for players, docs/launcher.md)
translates the game itself first (`module_prepare`: the linked-in
recompiler in a process of its own, into `gen/` in the user folder,
skipped while `gen/source.txt` matches) and compiles `gen/` and
`patches/s4/` with libtcc into memory at start (`module_tcc.c`, as in
ReSettlered II's launcher), reaching the runtime only through an export
table. The functions a config lists as `"hot"` go to `gen/hot/`; when
gcc has built them into `gen/hot/hot.dll` or `hot.so` from the same
`gen/` (`hot/built.txt` equal to `source.txt`), the program loads that
module, TinyCC compiles the rest with `gen/hot/stubs.c` (a weak `f_X`
calling the module's `f_X_orig`, so a patch still wins), and the hot
code calls every game function through a slot (`gen/hot/calls.h`,
`link.c`) that `module_load` fills after TinyCC has linked: the module's
own function, or what TinyCC linked when a patch replaces it or the
function is cold. The module takes the runtime's variables by dllimport
from the program (Windows: the program exports its symbols, the
module's import library comes from `dlltool`) or from the program's
dynamic symbols (Linux, `-rdynamic`). Without a current module TinyCC
compiles `gen/hot/` as well. The program builds the module itself with
the gcc in `gcc/` beside it (`module_build_hot`), after a translation,
in the launcher's translation step or in `module_prepare`. Started without `-g`, that program opens its launcher window
instead (`module_launcher`, `runtime/launcher.c` and `ui.c`, linked
into it only; docs/launcher.md), which starts the game as a process of
its own and draws its pages from the game's menu pictures
(`runtime/s4pics.c`). Its first start takes an installed folder, a copy
Heroic or Lutris installed (`runtime/elsewhere.c`), or GOG's offline
installer, which `runtime/inno.c` unpacks into the data folder with the
LZMA SDK's decoder and tinf (`third_party/lzma`, `third_party/tinf`). `settings.c` keeps text values too (the launcher's `game_dir`)
and writes `settings.ini` when the window changes a value; `patchlist.h`
gives each patch a group for the window's pages. The log goes to
`resettlered4.log` in the user folder, which `main.c` creates first. TinyCC
needs a few allowances in the generated code: `GAME_ALIAS` after each
body (it takes an alias only after the function it names), `RT_DATA`
(dllimport) on the runtime's variables on Windows, and plain C for
`BSWAP32` and `PARITY`. Then `main.c` reserves memory, `load_modules()` maps and binds, then each DLL's
entry point runs with `DLL_PROCESS_ATTACH` after those of the modules it
imports from (`MSVCRT`, then `MSVCP60`), and finally the executable's
entry point. Modules loaded on demand wait for their `LoadLibraryA`.

### Files

The game believes it is installed at `C:\Settlers4` and starts in
`C:\Settlers4\Exe`. `vfs.c` maps paths below that root to the player's
game folder for reading and to the user folder (`--user-dir`) for
everything written; a file the game opens for writing is copied into the
user folder first. Without `--user-dir` a windowed run uses the system's
per-user data folder (`SDL_GetPrefPath`: `%APPDATA%\ReSettlered4`,
`~/.local/share/ReSettlered4`, `~/Library/Application
Support/ReSettlered4`); a headless run without it has no user folder, and
every write fails with a log line. Names match case-insensitively on every host. Paths
outside the root do not exist. The runtime never writes to the game
folder.

### Patches

`runtime/mod.h` is the interface, as in ReSettlered II: `MOD`,
`MOD_REPLACE(addr)` (defines the strong `f_<addr>`, which wins over the
weak alias), `MOD_ORIGINAL(addr)`, `MOD_RETURN`. `mod.c` checks at start
that every replacement names a real function and is linked in.
`patches/s4/` holds the patches that come with the recompiler; they name
game addresses only through `patches/s4/gog/addr.h`, which the Makefile
puts on the include path. Each patch is a switch in
`runtime/patchlist.h`, read from `settings.ini` in the user folder or
`--set key=value` (`settings.c`); a patch that is off falls through to
the original function.

For a change inside a function, `MOD_HOOK(addr)` runs before the game's
instruction at `addr` with the registers as they are there. A module's
config lists the place under `"hooks"` together with the addresses the
hook may send the game on to; the recompiler then emits a call to
`mod_hook` before that instruction and a `goto` for each target (an
unlisted target stops with `rt_bad_hook`), and writes the list of places
into `functable.c`, so `mod.c` refuses a hook no config prepared. A
target is entered without the flags the skipped path set, so targets are
chosen where the code sets its own.

| Patch | Key | Default | What |
|---|---|---|---|
| `render.c` | `software_render` | off | on, or without a card SDL_GPU can use (`render_on_gpu`), GfxEngine is started (`InitEngine`, `RebuildRenderEnvironment`) with the LandscapeHardware and ObjectHardware flags cleared, so the game draws with its own software renderer; the settings stay untouched |
| `selection.c` | `gpu_selection_outline` | on | draws the selection outline on the scene surface while it is on the card (GfxEngine hook at 0x18c15915) |
| `scroll.c` | `drag_scroll` | on | dragging with the right button scrolls also when scrolling at the screen border is on, which the game otherwise allows only outside fullscreen (a hook at 0x4c8287) |
| `scroll.c` | `drag_board` | on | the right button grabs the map as in ReSettlered II: the map follows the pointer, which moves freely and stays where it was let go; the game's scroll mode still runs, so letting go is no right click (hooks at 0x4c82dc, 0x4c8378, 0x4c83cc, 0x4c8762) |
| `objects.c` | `no_render_mix` | always on | with the landscape on the card the objects go there too (the objects bit of the render flags, hook at 0x4ec3ec); the game writes the flags back into its settings, so `GameSettings.cfg` and the options show it. Without it a fresh data folder would start in the game's own mix, which reads every frame back from the card |
| `display.c` | `modern_display` | always on | the in-game graphics panel (dialog 0x24 of the GUI set) rebuilt in a copy of the set (hook at 0x4c6333): three rows of the monitor's sizes with arrows, fullscreen, borderless or window, one renderer switch, texture quality, filtering, Apply; its labels, refresh and clicks (`f_00565150`, `f_00564dd0`, hook at 0x565446). Apply writes `display_width`, `display_height`, `display_mode` to `settings.ini` and `Screenmode = 3`; GfxEngine's mode 3 becomes that size when a map starts (hook at 0x18c106c7 in GfxEngine), the display mode is shown at once (`runtime/video.c`). Without a chosen size mode 3 stays 1280x1024 |
| `intro.c` | `skip_intro` | off | none of the three startup videos (Ubisoft logo, Blue Byte logo, `S4.bik`) is queued, the game starts in the main menu (hook at 0x4eb2d4) |
| `menu.c` | always on | | the game's main menu (dialog 0 of `Menu\GUISetStartscreens.dat`, copied at `IGuiEngine::Init` 0x188075d0): ReSettlered IV's line one line above the copyright, and a ReSettlered IV button above Exit (Exit moves one row down) that opens ReSettlered IV's menu in the game's window, with Settings (Show frame rate, VSync) and the launcher's Patches page (`video_game_menu`, `launcher_game_menu`); the click comes through the dialog's callback 0x540420 |
| `language.c` | `game_language` | unset | the game's language, an index of `Txt/S4_Texts.dat<n>`: the user folder gets a copy of the game's `Config/MiscData1.cfg` with that `Language` value, which the game reads in place of its own; unset, a copy the patch made is removed and the copy's own language counts |

### Threads

The Discord connection runs on an SDL worker in `runtime/discord.c`.
It uses a named pipe on Windows and a Unix socket on Linux and macOS.
The game thread publishes changes to a mutex-protected activity. The
`discord` setting in `settings.ini` controls the connection. For the
activity fields and switch, see [Privacy](../PRIVACY.md#discord).

Cooperative guest threads (`thread.c`): each guest
thread runs on a host coroutine of the one host thread (`host.h`:
Windows fibers, `ucontext` elsewhere), with its own CPU state, shadow
stack (`rt_shadow` is a pointer the switch swaps), guest stack and TEB
(SEH chain, TLS slots, last error; `current_teb()` follows the FS base).
Only one runs at a time, so neither guest memory nor the runtime needs
locks, and SDL stays on its thread.

A thread gives way in `thread_wait()`: `Sleep`, waits for events,
mutexes and threads (`WaitForSingleObject`, `WaitForMultipleObjects`), a
critical section another thread holds (its state lives in the guest's
`RTL_CRITICAL_SECTION`), and every `PeekMessageA`. With more than one
runnable thread a host timer sets `rt_yield_pending` every 4 ms, and
`YIELD_CHECK` at the generated code's loop back-edges switches there;
that is safe because the guest's registers live in `cpu`. Switching
stores the running thread's state and loads the next one's. Alone, the
main thread pays nothing (measured: same frame rate as before). In a
game, Miles' mixer thread and its stream thread run next to the main
thread, and Bink starts two threads per video; the frame rate stays
the same (about 70 fps at 1280x1024).
