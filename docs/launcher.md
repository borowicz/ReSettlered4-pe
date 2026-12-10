# Launcher

Players get one program per system and no build tools. It holds no code of
the game: it translates the player's copy of Die Siedler IV Gold on their
machine, has a bundled compiler optimize the parts that run most, and
starts it. `make tcc` builds it as `build/resettlered4-tcc`. ReSettlered
II's launcher is the model (`../ReSettlered`, `docs/launcher.md` there).

| In the package (our code) | Made on the player's machine |
|---|---|
| Runtime (Win32, DirectX, sound, input), recompiler (C, with Capstone), libtcc | `gen/`, the translated modules |
| Launcher window, fonts | `gen/hot/`, the optimized module |
| Patches, configs, headers (addresses, no game bytes) | `game/`, when unpacked from GOG's installer |
| GCC and binutils (Windows, Linux) or clang and lld (macOS) | |

Nothing made from the game is distributed.

## First start

1. The player chooses the folder Die Siedler IV is installed in (the one
   holding `Exe/S4_Main.exe`) or GOG's offline installer. A copy Heroic or
   Lutris installed is offered first, with "Use this copy".
2. An installed game stays where it is and is only read. An installer is
   unpacked into `game/` in the data folder (see below).
3. The recompiler checks every module against the configs' sha256, so
   another version or a changed file is refused with its message.
4. The game is translated into `gen/` and the hot module is built. Each
   step has a bar with the time taken and about how long is left.

### GOG's offline installer

`runtime/inno.c` reads `setup_the_settlers_4_gold_2.50.1516_v2_(30536).exe`
itself, so no innoextract and no C++ come into the build: its Inno Setup
5.6.2 headers (LZMA, with the LZMA SDK's decoder), GOG's script calls to
the game's 513 files, each part inflated with tinf and checked against the
installer's MD5s. Unpacking 723 MB takes about 14 s. Another Inno version,
an encrypted installer, `.bin` parts or a compressed chunk stop with the
reason. The format is in
[game-notes.md](game-notes.md#gog-offline-installer).

`runtime/elsewhere.c` finds a copy other launchers installed: Heroic's
`gog_store/installed.json` (also its Flatpak's config folder) and Lutris's
`lutris/games/*.yml`, each folder taken when it or the one above holds
`Exe/S4_Main.exe`.

## RecompLauncher

The portable Windows zip, Linux AppImage and tar.gz, and macOS zip carry
[`recomplauncher.json`](../recomplauncher.json). Easy Setup copies the
required files from the installed GOG game or unpacks the offline installer
into `recompdata/game/`. It translates the game and builds the hot module
without opening a window. Later releases rebuild from the retained copy.

| In `recompdata/` | What it holds |
|---|---|
| `cache/gen/` | Translated code and hot module |
| `Save/`, `Config/` | Saved games and the game's own settings |
| `settings.ini` | ReSettlered IV settings, including the choices in RecompLauncher |
| `resettlered4.log` | The current game log |

The program takes the data folder from `RECOMPLAUNCHER_DATA` or an explicit
`--user-dir DIR`. The setup command is `--prepare --game=PATH`, with the
game argument omitted when reusing the retained copy. RecompLauncher starts
the game directly and handles updates when `RECOMPLAUNCHER=1`.

## Pages

The window is 800x600 design pixels scaled to the display, in one of its
[languages](#languages). With the game folder known, the pages are the
game's own menus, put together from `Gfx/0.gfx` of the player's copy (`runtime/s4pics.c`,
formats in [game-notes.md](game-notes.md#menu-pictures)). Before that,
`runtime/drawn.c` draws the same shapes in code: rock, a parchment scroll,
wooden bars.

| Page | What it holds |
|---|---|
| Main | the game's main menu: Play, Settings, Patches, Tools, Other projects, GitHub (the project's page), and Quit where the game has Exit; the line with system, revision (in a release the version, with the revision in brackets) and edition where the game writes its copyright |
| Settings | language, game language, drawing (graphics card or software), log level (normal, detailed `-v`, everything `-v -v`), show frame rate, VSync, [Discord status](../PRIVACY.md#discord), update channel |
| Patches | the patches of `runtime/patchlist.h` in ink on the game's parchment, as many as the sheet holds |
| Tools | another game folder, unpacking a GOG installer, translating again, opening the saved games, the data folder and the log, checking for updates |
| Other projects | a window listing ReSettlered II with "Open on GitHub" (`projects[]` in `launcher.c`) |

The game language opens a scroll with "As installed" and every language
the copy has texts for that the runtime can show, each in its own name.
The choice goes to `game_language`.

Pages go back, and the Patches page turns its sheets, with the gems of the
bar at the bottom right, as the game's own pages do (pictures 65 to 68 of
`Gfx/0.gfx`). Without the game's pictures there are Back and Next
buttons. Windows above a page (translating, an error, the languages) are
the game's parchment scroll. One click presses one button only.

The same Patches page opens inside the game: the ReSettlered IV button
above Exit in the game's main menu (`patches/s4/menu.c`) leads to Settings
(show frame rate, VSync and [Discord status](../PRIVACY.md#discord),
applied at once) and Patches, drawn into the
game's window (`video_game_menu`, `launcher_game_menu`). A patch read only
at start (`at_start` in `patchlist.h`, such as `skip_intro`) offers Restart
now: the game ends with code 75 and the launcher starts it again.

## Languages

| Language | Code | Texts |
|---|---|---|
| English | `en` | `runtime/launcher_en.c` |
| German | `de` | `runtime/launcher_de.c` |
| Italian | `it` | `runtime/launcher_it.c` |

The window starts in the first of the system's preferred languages it
speaks, else in English. A choice in the window goes to `launcher_language`
as the code. Each file ends with its `Language` (`runtime/launcher.h`):
code, own name, date format, decimal comma and the texts.

A new language takes three steps:

1. Copy `runtime/launcher_en.c` to `runtime/launcher_<code>.c`, translate
   the texts and fill in the `Language` at its end.
2. Declare it in `runtime/launcher.h` and add it to `languages[]` in
   `runtime/launcher.c`.
3. Add its row to the table above.

`tools/check_texts.py` runs with `make`. It stops the build when a text
takes other printf arguments than the English one or English does not have
it. A text a language lacks is listed as not translated yet; the window
shows the English one in its place.
The font holds Latin-1 and the characters listed in `runtime/ui.c`; a
language that needs more adds them there.

## The game as a process

Play translates first when `gen/source.txt` is out of date, then starts
the program again with the window's options and `-g GAME --gen DATA/gen
--launched`. The window hides, reads what the game prints, and shows a
`[fatal]` line or an exit code other than 0 in its error window when the
game ends. Both append to `resettlered4.log`.

The translation runs as `resettlered4-tcc --translate GAME OUT` in a
process of its own: the recompiler never frees its memory, and a crash in
the analysis ends only that process. `gen/source.txt` names the program's
revision and `S4_Main.exe`'s sha256; while both match, the next start
skips the translation. A build from uncommitted changes carries the
program file's time in that stamp, so it translates once per build.

## Compiling the game

TinyCC compiles all of `gen/` at every start (about 5 s). Its code alone
is too slow for Siedler IV (45 to 51 fps in a free game at 1280x1024), so
after each translation the bundled compiler builds the measured hot
functions into `gen/hot/hot.dll` or `hot.so` (6 to 9 s, three quarters of
the cores). With it the game runs at 117 to 146 fps, close to an all-gcc
build ([tests/performance.md](tests/performance.md)). Nothing is compiled
while the game is played.

- The hot lists are measured with `--profile`, kept per module in the
  configs (`"hot"`), with every function they jump into
  ([development.md](development.md#measuring)).
- gcc runs with `-nostdinc` (TinyCC's headers) and `-nostdlib` at `-O1`.
  On Windows the module imports the runtime from the program and the C
  functions from `ucrtbase.dll` through import libraries `dlltool` makes
  from `exports[]` in `module_tcc.c`; its entry point is in `link.c`. On
  Linux the program exports its symbols with `-rdynamic`.
- On Windows gcc starts through `host_run_hidden` (`CREATE_NO_WINDOW`), so
  no console window opens per file.
- macOS brings Homebrew's clang and ld64.lld (`tools/clang-bundle.sh`),
  linked with `-undefined dynamic_lookup` against a `libSystem.tbd` stub
  the program writes, since a Mac without Apple's tools has no SDK.
- `gen/hot/built.txt` or `failed.txt` hold `gen/source.txt`'s text, so
  nothing is built twice. After a failure the game runs on TinyCC alone
  and the launcher says so once; every translation tries again.
- On Windows `libiconv-2.dll` must lie next to `SDL3.dll`: found through
  `PATH` instead (Git's, say), it garbled the command line of the
  translating process.

## Packages and CI

`.github/workflows/build.yml` builds `make tcc` and packs it with
`tools/package.sh` (`make dist` does the same locally). Every push to
`main` replaces the pre-release `nightly`; a tag `v*` makes a release, one
with a hyphen (`v0.2.0-rc1`) a pre-release. Each package build compiles
and links a small module with the bundled compiler before archiving.

`tools/release-notes.sh` writes a release's notes: the version's section
of `CHANGELOG.md`, then `packaging/release-notes.md`, then GitHub's new
contributors and its link to the commits. A tag whose version has no
section stops the run before the builds; a pre-release needs none.
`tools/release-notes.sh v1.0.7` prints the notes before you tag, and every
run shows the newest section's notes on its page. The notes end with a
hidden line naming the commit and its time, for the updates.

| System | Package |
|---|---|
| Windows | an Inno Setup installer (`packaging/windows/installer.iss`) into `%LOCALAPPDATA%\Programs\ReSettlered4` without administrator rights, German or English, asking on uninstall before it deletes the data folder; and a zip. Both carry `gcc/`. |
| Linux | an AppImage (`packaging/linux/resettlered4.desktop`) and a tar.gz with SDL3 in `lib/`, for x86_64 (`ubuntu-22.04`) and aarch64 (`ubuntu-22.04-arm`), with GCC 11 |
| macOS | `ReSettlered4.app` in a DMG and zip for arm64 (`macos-15`) and x86_64 (`macos-15-intel`): `tcc/` and `version.txt` in `Contents/Resources`, SDL3 (for macOS 11) in `Contents/Frameworks`, `clang/`, signed ad hoc |

`licenses/gcc/sources.txt` records the exact compiler sources; notices
come from the installed packages or MSYS2's source archives.

## Updates

`runtime/update.c`, after ReSettlered II's. Unless the player chose a
channel in Settings, a package follows where it came from: `version.txt`
beside the program says `v...` (releases) or `nightly-...`. A program
without it, built from the source, never looks.

- The launcher asks the GitHub API for the channel's release at every
  start and compares the commit line the CI writes into its notes. The
  system's `curl` fetches; the update page shows MB loaded, percent, MB/s
  and the time left.
- One Update button. Windows runs the installer silently over the
  installed program (only where `unins000.exe` lies beside it). Linux
  renames a new AppImage over `$APPIMAGE`, or unpacks the tar.gz beside
  the program's folder and swaps the folders. macOS swaps the app from the
  DMG. Where the package cannot replace itself (the zip, a folder this user
  cannot write), Update opens the release's page.
- A build older than the one that ran last says so once (`last_build` in
  `settings.ini`).
- Tests point the launcher at a stand-in folder with `S4R_UPDATE_URL`.

## Decisions

- The game stays where it is installed: it has 729 MB, and the runtime
  only reads the game folder. GOG's installer is unpacked into the data
  folder instead.
- The installer is read by our own C code, not a shipped innoextract, so no
  C++ comes into the build and Android stays possible.
- The launcher's pages are the game's own menus from the player's copy,
  with a drawn stand-in for the first start.
- A compiler ships in the package; the hot list is measured, never
  guessed; nothing compiles while the game is played.
- Unsigned packages, like ReSettlered II's.
