# Development

The rules for changes are in [CONTRIBUTING.md](../CONTRIBUTING.md).

## Setup

You need your own copy of Die Siedler IV Gold (the GOG version,
`S4_Main.exe` 2.50.1516). Nothing of the game is part of this repository.

| System | What to install |
|---|---|
| Windows | MSYS2, and in its **UCRT64** shell `pacman -S --needed make git zip mingw-w64-ucrt-x86_64-gcc mingw-w64-ucrt-x86_64-pkgconf mingw-w64-ucrt-x86_64-sdl3 mingw-w64-ucrt-x86_64-python` |
| Linux | gcc or clang, make, pkg-config, SDL3 3.4.20 or newer, Python 3; `patchelf` and `appimagetool` for the packages. Without SDL3's development package (Fedora Atomic and other read-only systems) the build takes the headers in `third_party/SDL3` and links the installed `libSDL3.so.0`. |
| macOS | `xcode-select --install`, then `brew install sdl3 pkgconf llvm lld` |
| All | `pip install pefile capstone pillow` for the analysis scripts and screenshots |
| Nix | `nix develop` brings all of the Linux row and the Python packages ([nix.md](nix.md)) |

From PowerShell or another shell on Windows:
`MSYSTEM=UCRT64 /c/msys64/usr/bin/bash.exe -lc "cd /c/path/to/checkout && make"`.

Link the installed game into the checkout as `orig` (git ignores `orig*`):

```
New-Item -ItemType Junction -Path orig -Target "C:\GOG Games\Settlers 4 Gold"   # Windows
ln -s /path/to/settlers4 orig                                                  # Linux, macOS
```

On Windows remove the junction only with `cmd /c rmdir orig`, which
deletes the link and leaves the game alone.

## Building

```
make                  # the recompiler, gen/ from the game, build/resettlered4 (all cores)
make GAME=/other/copy # another copy of the game (paths without spaces)
make tcc              # build/resettlered4-tcc, the launcher program
make shaders          # runtime/shaders/ into runtime/gpu_shaders.h (committed)
make dist             # the package for this system in dist/ (tools/package.sh)
make clean            # build/
make clean-gen        # gen/
tools/gcc-bundle.sh build/gcc                              # gcc beside the TinyCC program, for the hot module
tools/hot-module.sh gen build/tcc resettlered4-tcc.exe     # the hot module by hand, for runs with --gen gen
```

`make` reruns the recompiler when `recomp/`, Capstone or `config/*.json`
change, and rebuilds only the generated files whose text changed. On 16
cores the recompiler takes about 6 s, the generated code about 1.5
minutes, and linking the 200 MB program about 75 s. A generated object is
written under a temporary name first, so Ctrl+C cannot leave a broken
one.

If `build/resettlered4(-tcc).exe` is locked, the game is running: never
end it. Link a check program instead:
`make TCC_BIN=build/resettlered4-check.exe build/resettlered4-check.exe`.

### Packages

`make dist` bundles the host's GCC and binutils (clang on macOS), records
their sources in `licenses/gcc/`, and links a small module with them
before archiving. Set `GCC=gcc-11` for the compiler the Ubuntu CI uses.
The Windows installer is made from `dist/ReSettlered4` by Inno Setup 6.7
or newer: `ISCC /DVersion=VERSION /DSource=..\..\dist\ReSettlered4
/DOutput=..\..\dist installer.iss` in `packaging/windows`.

An x86-64 Linux with qemu-user in binfmt builds and runs the aarch64
package in `podman run --arch arm64 ubuntu:22.04`, slowly. An AppImage
runs there only as a copy with bytes 8 to 10 set to zero, since qemu's
binfmt mask wants zeros where AppImages keep their `AI\x02` mark.

### Shaders

The GPU shaders are compiled ahead of time for every SDL_GPU backend:
SPIR-V for Vulkan (`glslc`), MSL for Metal and HLSL for Direct3D 12
(`spirv-cross`), and the HLSL to DXBC (`fxc` from the Windows SDK; `FXC`
if it is elsewhere). The result is committed, so only a shader change
needs these tools (MSYS2: `mingw-w64-ucrt-x86_64-shaderc`,
`mingw-w64-ucrt-x86_64-spirv-cross`).

## Running

```
build/resettlered4 -g orig --user-dir SCRATCH/user                          # a window
build/resettlered4 -g orig --headless --user-dir SCRATCH/user \
    --exit-after 25000 --screenshot SCRATCH/shot.bmp > SCRATCH/run.log 2>&1
build/resettlered4-tcc -g orig --gen gen --headless --user-dir SCRATCH/u    # TinyCC, gen/ as make wrote it
SDL_VIDEO_DRIVER=offscreen build/resettlered4-tcc --user-dir SCRATCH/u --script FILE   # the launcher window
```

`SCRATCH` is a folder outside the checkout. Never use a player's data
(`%APPDATA%\ReSettlered4`) or write into the game folder. Screenshots show
the game's artwork: look at them, never commit them. BMP to PNG:
`python -c "from PIL import Image; Image.open('shot.bmp').save('shot.png')"`.

| Option | Meaning |
|---|---|
| `-g DIR` | the game's install folder (holding `Exe/`, `Gfx/`, ...) |
| `--user-dir DIR` | where everything the game writes goes; default the system's data folder, none when headless |
| `--set KEY=N` | a setting or patch over `settings.ini` (`runtime/patchlist.h`); repeatable. `--set skip_intro=1` skips the three startup videos |
| `--headless` | no window; sound goes to SDL's dummy driver |
| `--log FILE` | also write the log to a file |
| `-v`, `-v -v` | the game's own debug output and the runtime's repeating lines; then every native call with its caller (hundreds of MB a minute) |
| `--screenshot F` | write the last frame to `F` (BMP) at exit and on a stop |
| `--exit-after MS` | leave after `MS` milliseconds |
| `--click MS:X,Y` | left click at `X,Y` (display mode pixels) after `MS` ms; repeatable, works headless |
| `--drag MS:X,Y:DX,DY` | press the right button at `X,Y`, move by `DX,DY` every 16 ms for a second, release |
| `--type MS:TEXT` | type `TEXT` as key presses and `WM_CHAR`; `|` is Enter |
| `--wav FILE` | also write the sound to `FILE` (48 kHz, 16-bit stereo) |
| `--fps` | log the frames shown per second every five seconds |
| `--profile MS:FILE` | from `MS` ms on, sample the running game function every millisecond; the report goes to `FILE` at exit |
| `--display N` | open the window on display `N` |
| `--gen DIR` | `resettlered4-tcc`: compile the generated sources in `DIR` instead of translating |
| `--script FILE` | `resettlered4-tcc` without `-g`: a script for the launcher window (`click X Y`, `key NAME`, `choose PATH`, `shot FILE.bmp`, `quit`; `choose` answers the next dialog, so it comes before the click that opens one) |
| `--launched` | set by the launcher for the game it starts: the log is appended to, and a stop shows no message box |

### Click chains

The logo videos and the intro play first; a left click skips each, so
chains start with `--click 3000:300,300 --click 5000:300,300 --click
7000:300,300`, or use `--set skip_intro=1` (main menu within 8 s). The
main menu is up 15 to 20 s into a headless run.

| What | Clicks |
|---|---|
| A free game on the first map (runs from about 60 s) | `--click 22000:630,254 --click 27000:550,420 --click 33000:700,548 --click 40000:700,548 --click 47000:700,548 --exit-after 120000` |
| Saving it | `--click 68000:22,60 --click 70000:90,521 --type 72000:test1 --click 75000:40,573` |
| Loading from the main menu | `--click 22000:630,394 --click 27000:360,345 --click 31000:340,121 --click 33000:700,548` |
| The first Roman mission | `--click 22000:630,254 --click 27000:440,170 --click 32000:295,163 --click 37000:700,548` |

The graphics panel's chains are in [graphics.md](graphics.md#testing).

### Window tests

While someone plays on the first monitor, a test window goes to the
second: `--display 2` with `SDL_WINDOW_ACTIVATE_WHEN_SHOWN=0`, input only
through `--click` and `--drag`, never SendInput.

### Measuring

- `--fps` prints frame rates; `--profile MS:FILE` lists every function
  with its sample count.
- The hot list: profile the TinyCC build without the module (rename
  `gen/hot/hot.dll`), then `python tools/hotlist.py 0.99 REPORTS...`. The
  profiler counts a function reached by a jump for the function that
  jumped; the recompiler takes such targets in.
- Results go into [tests/performance.md](tests/performance.md).

### Linux in WSL

Ubuntu in WSL 2 runs the headless tests on a Windows desktop. Work in
`/var/tmp`, since WSL's `/tmp` empties when WSL stops. SDL3 built there
with `-DSDL_UNIX_CONSOLE_BUILD=ON` is headless only. `wsl.exe` expands
`$NAME` before `bash -c` sees it, so put commands into a script file; from
Git Bash, `MSYS_NO_PATHCONV=1` keeps `/mnt/c/...` paths. WSL's software
Vulkan (lavapipe) crashes on the GPU path at about 55 fps;
`--set software_render=1` avoids it.

## When it stops

The runtime stops loudly at the first thing it cannot do and prints the
registers, the guest call stack and the host call stack.

| Message | What to do |
|---|---|
| `missing import DLL!Name, called from ADDR` | Look at what the caller expects (around `ADDR`), write it into `docs/game-notes.md`, then implement `Name` in `runtime/win32/<dll>.c` and add it to that file's export table (`USER32`'s windows and messages: `window.c`; `GetDC`, `ReleaseDC`, `DrawTextA`: `gdi32.c`; COM methods in `ddraw.c` or `d3d.c`) |
| `call to untranslated address ADDR` | The analysis missed code. Check that `ADDR` is code, then add it to `extra_entries` in the module's config. Called from the runtime during an exception, it is a handler the C++ EH pass (`eh_seeds` in `recomp/an.c`) should have found: fix the pass |
| `jump table at ADDR selected TARGET, which the analysis did not find` | The table's bounds are wrong; see `find_table` in `recomp/an.c` |
| `untranslated instruction at ADDR` | Extend `recomp/codegen.c` |
| `LoadLibraryA("x.dll"): not a translated module` | Add the DLL to `config/modules.json` with `"on_demand": true` (a DLL the game ships) or to the native DLL list in `runtime/win32/kernel32.c` |
| `host fault (signal N) at ADDR, host code at PC (module+offset)` | The program itself crashed; the host call stack names the modules. Code no module holds is TinyCC's |

Unknown flags or modes stop with `fatal()` instead of being guessed.

## Reading the generated code

Every guest function `X` is `f_X_orig` in some `gen/code_NNN.c`, with the
instruction above each statement:

```
    /* 00582835: call dword ptr [0x5c1348] ; KERNEL32.dll!OpenMutexA */
```

`grep -l "/\* 18c10369:" gen/*.c gen/hot/*.c` finds an address; the
function holding it is the nearest entry below it in `gen/functable.c`.
The hot functions are in `gen/hot/code_NNN.c`. `gen/analysis.log` lists
rejected candidates and every unreached gap of 16 bytes or more; a gap
that starts with a function prologue is a missed function.
`python tools/pescan.py orig` prints headers, sections, imports, exports
and hashes of every PE file of the game. A class name: a vtable's slot -1
points to the complete object locator, +12 of that to the type
descriptor, +8 of that to the name (`.?AVCStateSlideshow@@`).

## Pitfalls

- A native function that calls guest code uses `guest_call()`. If it
  returns false, an exception unwound past it and it must return at once,
  without `RET_STD`.
- `RET_STD` does not return: write `return;` after it on early exits.
  `ARG(0)` is the first argument, at `ESP+4`.
- COM objects live in guest memory as `[vtable][host index]`
  (`COM_INDEX(obj)`); vtables come from `com_vtable(dll, iface, names)` in
  the public header's order.
- TinyCC never inlines. The helpers that run for nearly every guest
  instruction (`RD`, `WD`, `PUSH32`, `FPUSH` and the like) are macros
  under `__TINYC__` in `runtime/cpu.h` and `fpu.h`; new ones should be too.
- TinyCC folds `MEM` plus a constant into one 64-bit address with a 32-bit
  displacement, so for TinyCC `MEM` is a `static const` pointer.
- The runtime and TinyCC's code share `cpu`: `fpreg` (`double` on every
  host) must stay the same type in both.
- The patches of the TinyCC build reach the runtime only through
  `exports[]` in `runtime/module_tcc.c`; a function missing there stops
  the start with "unresolved reference".
- Text with backslashes goes through the Write and Edit tools, not shell
  heredocs, which eat them; check new files for NUL bytes.
- Code pages: GDI text follows the font's charset (1252, 1250, 1251);
  elsewhere 0x80 to 0x9f are treated as Latin-1.
