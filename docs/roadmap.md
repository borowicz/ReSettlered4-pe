# Roadmap

The milestones in order, as a checklist: `[x]` done, `[ ]` open. The
owner decides the order. Tick a box in the commit that finishes it, and
add what a commit leaves open. Measurements are in
[tests/performance.md](tests/performance.md), the graphics work in
[graphics.md](graphics.md), the launcher and the packages in
[launcher.md](launcher.md).

## 1 to 3. Start-up, exceptions, a window: done

- [x] `S4_Main.exe`, the MSVC runtime, the game's own DLLs, Miles and
      Bink translated: 16 modules, no untranslated instructions
- [x] SEH and C++ exceptions through the translated MSVCRT; the GOG
      install's registry keys in memory
- [x] `USER32` windows, DirectDraw 7, a Direct3D 7 device, `GDI32` text;
      the game reaches its main menu (`docs/game-notes.md`, Start-up)

## 4. Playable single player: in progress

Reached when a free game and a campaign mission can be started, saved,
loaded and finished without a stop.

- [x] Mouse and keyboard reach the game's window; right-button scrolling
- [x] Patch infrastructure; free games start and play
- [x] Saving and loading; the first missions of the campaigns, the Add On
      and the Mission CD start
- [x] The game language: the copy's `Config/MiscData1.cfg` decides it,
      the launcher's setting switches it (`game_language`)
- [x] No "reinstall the game" message on campaigns, since the user
      folder takes what the game writes
- [x] Exit on the GOG copy, which has no demo page; the cursor is cleaned
      up after the game window closes
- [X] The other menu screens (options, statistics, the end of a game)
- [X] Keyboard in a game: shortcuts, typing a name

## 5. The compiler: current

Releases hold nothing made from the game, so the player's machine
translates and compiles it. TinyCC alone is too slow for the game's
renderer: a frame at 1280x1024 took 50 ms against gcc's 11.8 ms, and a
full `-O1` build of `gen/` costs about 5.5 minutes of CPU time. So the
launcher's translation step has the compiler in the package (gcc on
Windows and Linux, clang on macOS) compile the hot functions (`"hot"` in
the configs, `gen/hot/`) on three quarters of the cores, and TinyCC
compiles the rest at every start. No compiler runs while the game is
played. Without that compiler or without a hot list everything runs on
TinyCC.

- [x] TinyCC's memory, stack and x87 helpers as macros; x87 registers as
      `double` on every host
- [x] Miles' MP3 decoder is not the bottleneck: 4 to 11 % of TinyCC's
      time on the desktop; `MusicEnabled = 0` only mutes the music stream
- [x] The hot list measured with `--profile`; the recompiler takes in the
      functions they jump into
- [x] The hot module built by the gcc beside the program
      (`module_build_hot`), shown in the launcher's translation step;
      gcc starts without console windows on Windows (`host_run_hidden`)
- [x] GCC in the Windows and Linux packages, with its licence notices and
      sources in `licenses/gcc/`; the CI links a small module before
      packing
- [x] `tools/hot-module.sh` links on Windows again
- [x] Log levels as in ReSettlered II (launcher Settings, `-v`)
- [ ] Run the updated Windows and Ubuntu 22.04 CI jobs
- [X] Installer test with `gcc/`: install, the first start builds
      `%APPDATA%\ReSettlered4\gen\hot\hot.dll`, play, uninstall clean
- [X] The laptop again with the current build (Intel, Linux)
- [ ] Software renderer: the mix stays about 15 % behind gcc; cause open
      (a guess: the module reaches `cpu` through a register)
- [ ] The hot list from more situations: a long game, campaigns, many
      settlers, fights, the other menus (`--profile` on the TinyCC build
      without the module, then `tools/hotlist.py 0.99 REPORTS...`)
- [ ] Cache TinyCC's compile of the rest (about 5 s at every start)
- [X] Linux with a real graphics driver: package, launcher, `hot.so`.
      WSL's software Vulkan (lavapipe) crashes at about 55 fps on the GPU
      path, with gcc's build as well

## 6. Sound, music and video

- [x] Cooperative guest threads, DirectSound on SDL audio, Miles, MP3
      music, Bink videos with sound
- [ ] The campaign videos
- [ ] The volume sliders react late (a guess: Miles mixes far ahead into
      its 0.78 s buffer)

## 7. Hardware renderer

The game's Direct3D 7 path runs on the graphics card through SDL_GPU
(`runtime/gpu.c`) by default; the software renderer takes over when no
card is usable or `software_render` is on.

- [x] Direct3D 12 and Vulkan in a window, scrolling, the small view's
      zoom, the first Roman mission
- [x] The drag-selection outline drawn on the card, without downloading
      the scene every frame
- [X] Drag-selection frame times on a physical graphics card, in a window
- [X] Metal confirmed as the drawing path on a Mac (the game runs there; the
      frame rate display names graphics card or software)
- [X] More maps and missions on the card
- [ ] Does the game draw settlers between simulation ticks, or does a
      higher frame rate only smooth scrolling?

## 8. A whole game

- [ ] All campaigns, the Mission CD and the Add On played through
- [ ] Long games without a stop; performance on a full map
- [ ] Map editor

## 9. ReSettlered features

- [x] `drag_scroll` and `drag_board` (grabbing the map with the right
      button)
- [x] `skip_intro`: none of the three startup videos (launcher's Patches
      page, off by default)
- [x] `no_render_mix` and `modern_display`, always on and not on the
      Patches page; the owner tests
- [x] ReSettlered IV's line above the copyright on the game's main menu
      (`patches/s4/menu.c`)
- [x] The Patches page in the launcher, on the game's parchment, in pages
      turned with the gems
- [x] The ReSettlered IV menu in the game: a button above Exit leads to
      Settings (show frame rate, VSync on by default against tearing, both
      applied at once) and Patches; a patch read only at start offers
      Restart now (exit code 75). The owner tests it in a window
- [x] [Discord status](../PRIVACY.md#discord) with the main menu, game
      type, map and time played, with a switch in the launcher and the game
- [x] The 800x600 menus scaled into the chosen size with SDL's pixel art
      mode, so fullscreen does not switch modes between menu and map
- [x] A build from uncommitted changes translates once after each build,
      not at every start
- [X] The in-game graphics options rebuilt with modern resolutions
      ([graphics.md](graphics.md)): the monitor's modes plus 800x600 to
      1280x1024 as radios paged with arrows; fullscreen, borderless window
      or window; one renderer switch (card or software) with texture
      quality and filtering; Apply for resolution and display mode
  - [x] 1. The size from `settings.ini` (`display_width`,
        `display_height`) as GfxEngine's mode 3 (hook at 0x18c106c7)
  - [x] 2. The display modes in `runtime/video.c` (`display_mode`), the
        monitor's modes from SDL
  - [ ] 2b. The three display modes on a real screen (`--set
        display_mode=0`, `1`, `2`)
  - [x] 3. The panel's layout: dialog 0x24 rewritten when the GUI set
        loads (hook at 0x4c6333), six more controls
  - [x] 4. The panel's logic: labels (`f_00565150`), refresh
        (`f_00564dd0`), clicks (0x565446)
  - [x] 4b. A new size at once in a running game, through the game's own
        `RebuildRenderEnvironment`
  - [x] 4c. The copy of the GUI set freed once GuiEngine has the next
        map's
  - [ ] 4d. The size change on a real screen, in each display mode, and
        loading a saved game afterwards
  - [x] 5. Above 1024 lines the small view's box grows to the screen's
        bottom
  - [X] 5b. The grown box on a real screen; the magnifiers and the
        crosshair with a taller view
  - [x] 6. The panel's texts in every language of the game the runtime
        shows
  - [X] 7. A look at the panel with each people played (Vikings, Mayas,
        Trojans)
- [ ] With all twelve rows of the menu column in use (menu state 15) the
      Patches button has no row and stays hidden
- [ ] The render mix itself faster: GfxEngine locks its 3D surface every
      frame (0x18c04924) and the runtime reads it back from the card
- [ ] The launcher's pages without the game's pictures (Back and Next
      buttons) looked at
- [ ] Scrolling with the keyboard and the middle button
- [ ] Maybe a language choice inside the game, as a patch
- [ ] Raise the settler cap with an optional patch. A player reports that
      new residences stop producing settlers late in the game.

## 10. Releases and ports

- [x] The program translates the player's copy; the launcher window in
      the look of Siedler IV, with a window that links ReSettlered II
- [x] Windows installer and zip, Linux AppImage and tar.gz for x86-64 and
      aarch64 (`make dist`); CI with the nightly pre-release and releases
      for `v*` tags
- [x] Updates from the GitHub releases on the package's channel
      (`runtime/update.c`): the installer on Windows, `$APPIMAGE` or the
      tar.gz's folder replaced on Linux, the release's page otherwise.
      Tested against a stand-in on Windows and Linux
- [x] GOG's offline installer as a source (`runtime/inno.c`), and a copy
      Heroic or Lutris installed (`runtime/elsewhere.c`)
- [x] RecompLauncher Easy Setup, settings and portable release packages
- [x] Nix flake: package, `nix run` (launcher, setup, play), devShell,
      Home Manager module ([nix.md](nix.md))
- [ ] The Nix package with a real game: setup, hot module, play; aarch64
- [ ] The installer's wizard pages looked at on screen
- [X] The Linux AppImage and tar.gz with a real graphics driver
- [ ] Linux aarch64 on real hardware (so far run headless under qemu)
- [X] Updates against the real releases, on Windows (installer) and on
      Linux (AppImage and tar.gz)
- [ ] Other builds of GOG's installer (`.bin` parts, compressed chunks,
      another Inno Setup version): each stops with the reason today
- [ ] macOS
  - [x] Builds on Apple Silicon; the TinyCC build reaches the main menu
        headless, from the packaged app too
  - [x] DMG with `ReSettlered4.app` for arm64 and x86_64, built by the
        CI since v1.0.0, with updates from one DMG to the next
  - [x] The game played on Apple Silicon
  - [ ] The packaged app on a Mac without the Xcode tools
  - [ ] An update from one DMG to the next, for real
  - [x] clang and ld64.lld from Homebrew in the package for the hot
        module (`tools/clang-bundle.sh`), tried with Apple's own tools in
        their place
  - [ ] The bundled clang and lld themselves: the CI's smoke test, then a
        Mac without Apple's tools (Gatekeeper on the tools inside the app)
  - [ ] The Intel DMG on an Intel Mac
- [ ] Android, experimental (TinyCC only, as in ReSettlered II), before
      multiplayer

## 11. Multiplayer (optional, after Android)

- [ ] LAN games over the game's own Winsock code
- [ ] Reproduce and fix the reported LAN desync (unverified) against the
      AI in GOG's Gold Edition. After 30 to 60 minutes, a desync error
      appears and each player's game continues separately.
- [ ] A microphone for the voice chat (reports no device today)

## Known gaps

- [ ] Coverage: 52 KiB of `S4_Main.exe`'s code not reached, 82 bytes of
      it named by a pointer in the data; `MapAccess.dll` and
      `SaveGameAccess.dll` about half, 8.4 KiB of functions in each that
      nothing calls ([coverage.md](coverage.md))
- [ ] Code page 1252 is treated as Latin-1 outside GDI text
- [ ] Typed text (`WM_CHAR`) is 1252 only; Polish, Czech and Hungarian
      need 1250
- [ ] Korean, Chinese, Hebrew, Japanese and Thai need fonts and code
      pages
- [ ] The FPU's precision control is not modelled (the game runs at 24
      bits, `docs/game-notes.md`, FPU mode)
- [ ] A fresh user folder without `Config/GameSettings.cfg` in the game
      folder gets hardware landscape with software objects, the slow mode
- [ ] `Gfx\0.p24` is missing in the GOG copy (the game logs it and goes
      on)

## Open questions

- [ ] Does the GOG `S4_Main.exe` still check for a CD, and where?
- [ ] When does `SoundEngine` call `DirectSoundEnumerateA` (DSOUND #2)?
- [ ] The formats of `gfx.lib`, `game.lib`, the `.gfx` and index files,
      `.snd`, `.map`
- [ ] Do loose files in `Config\`, `GameData\`, `Menu\` and `Script\`
      override the copies in `game.lib`?
- [ ] Readable names in the generated code (demangled exports, RTTI class
      names, a names list per config): the owner to decide
