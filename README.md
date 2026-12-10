<p align="center">
  <img src="assets/logo.png" alt="ReSettlered IV logo: a gold blackletter R with a Roman IV" width="180">
</p>

<h1 align="center">ReSettlered IV</h1>

<p align="center">
  <b><em>The Settlers IV Gold</em> (<em>Die Siedler IV Gold</em>, the GOG version) for Windows, Linux and macOS.
  The game's own code is translated to C and runs without Wine or an emulator.</b>
</p>

<p align="center">
  <a href="https://github.com/fthomys/ReSettlered4/releases/latest"><img alt="Latest release" src="https://img.shields.io/github/v/release/fthomys/ReSettlered4?label=latest&labelColor=341804&color=FBC433"></a>
  <a href="https://github.com/fthomys/ReSettlered4/releases/latest"><img alt="Downloads of the latest release" src="https://img.shields.io/github/downloads/fthomys/ReSettlered4/latest/total?label=latest%20downloads&labelColor=341804&color=FBC433"></a>
  <a href="https://github.com/fthomys/ReSettlered4/releases"><img alt="All downloads" src="https://img.shields.io/github/downloads/fthomys/ReSettlered4/total?label=all%20downloads&labelColor=341804&color=FBC433"></a>
  <a href="https://github.com/fthomys/ReSettlered4/releases/tag/nightly"><img alt="Date of the nightly build" src="https://img.shields.io/github/release-date-pre/fthomys/ReSettlered4?label=nightly&labelColor=341804&color=FBC433"></a>
  <br>
  <img alt="Platform: Windows 10 and 11" src="https://img.shields.io/badge/platform-Windows%2010%2F11-FBC433?labelColor=341804">
  <img alt="Platform: Linux on x86-64 and arm64" src="https://img.shields.io/badge/platform-Linux%20x86--64%20%2F%20arm64-FBC433?labelColor=341804&logo=linux&logoColor=white">
  <img alt="Platform: macOS on Apple Silicon" src="https://img.shields.io/badge/platform-macOS%20arm64-FBC433?labelColor=341804&logo=apple&logoColor=white">
  <br>
  <a href="https://github.com/fthomys/ReSettlered4/commits/main"><img alt="Last commit" src="https://img.shields.io/github/last-commit/fthomys/ReSettlered4?label=last%20commit&labelColor=341804&color=FBC433"></a>
  <a href="https://github.com/fthomys/ReSettlered4/issues"><img alt="Open issues" src="https://img.shields.io/github/issues/fthomys/ReSettlered4?label=open%20issues&labelColor=341804&color=FBC433"></a>
  <a href="LICENSE"><img alt="License: GPL-3.0-or-later" src="https://img.shields.io/badge/license-GPL--3.0--or--later-FBC433?labelColor=341804"></a>
</p>

<p align="center">
  <a href="https://github.com/fthomys/ReSettlered4/releases/latest"><img alt="Download the latest release for Windows" src="https://img.shields.io/badge/%E2%AC%87%20download-latest%20for%20Windows-FBC433?style=for-the-badge&labelColor=341804"></a>
  <a href="https://github.com/fthomys/ReSettlered4/releases/latest"><img alt="Download the latest release for Linux" src="https://img.shields.io/badge/%E2%AC%87%20download-latest%20for%20Linux-FBC433?style=for-the-badge&labelColor=341804"></a>
  <a href="https://github.com/fthomys/ReSettlered4/releases/latest"><img alt="Download the latest release for macOS" src="https://img.shields.io/badge/%E2%AC%87%20download-latest%20for%20macOS%20%28DMG%29-FBC433?style=for-the-badge&labelColor=341804"></a>
</p>

<p align="center">
  <a href="https://recomplauncher.com"><picture><source media="(prefers-color-scheme: dark)" srcset="https://recomplauncher.com/assets/press/launcher/badge-light.svg"><img alt="Get it on RecompLauncher" src="https://recomplauncher.com/assets/press/launcher/badge-dark.svg" height="48"></picture></a>
</p>

<p align="center">
  <b><a href="https://github.com/fthomys/ReSettlered4/releases">Releases</a></b> ·
  <a href="CHANGELOG.md">Changelog</a> ·
  <a href="docs/README.md">Docs</a> ·
  <a href="CONTRIBUTING.md">Contributing</a> ·
  <a href="CREDITS.md">Credits</a> ·
  <a href="PRIVACY.md">Privacy</a> ·
  <a href="LEGAL.md">Legal</a> ·
  <a href="https://github.com/fthomys/ReSettlered4/issues">Issues</a>
</p>

> [!IMPORTANT]
> **No game files are included.** You need your own copy of *The Settlers
> IV Gold* from GOG (`S4_Main.exe` 2.50.1516), installed or as GOG's offline
> installer. The packages hold only the launcher and a compiler; the
> launcher translates the game on your machine.

## Features

### Graphics
- The graphics card draws the game through SDL_GPU (Direct3D 12, Vulkan
  or Metal). Without a usable card the game's own software renderer takes
  over.
- The game's graphics panel offers every size your monitor has, as
  fullscreen, borderless window or window, and changes it during a game.
  Above 1024 lines the side panel's small map reaches down to the bottom
  of the screen.

### Language
- The game runs in any language your copy has texts for, chosen in the
  launcher.

### Discord
- Discord shows when you are in the main menu or playing a map. The switch
  is in the launcher's **Settings** and in the game's **ReSettlered IV** menu.
  See [what the game shares](PRIVACY.md#discord).

### Patches
- The right button grabs the map as in ReSettlered II, also with
  scrolling at the screen's border on.
- Skip intro starts the game in the main menu, without the logos and the
  opening film.
- With a patch off, that part plays as in the original. The switches are
  in the launcher and behind the ReSettlered IV button above Exit in the
  game's main menu, which also has the frame rate display and VSync.

### Launcher
- It takes the game folder or GOG's offline installer, which it unpacks
  itself, so Linux and macOS need no Windows. A copy Heroic or Lutris
  installed is offered first. An installed game is only read.
- It translates the game on your computer, and a bundled compiler (GCC on
  Windows and Linux, clang on macOS) builds the parts that run most
  often. A bar shows how long that still takes.
- It looks for updates on GitHub, on the channel the package came from
  (releases or nightly).
- Its pages are the game's own menus, put together from the pictures of
  your copy.

Not there yet: campaigns played through to their end, multiplayer and
the map editor. Everything open is in the [roadmap](docs/roadmap.md).

## Quick start

### RecompLauncher

In RecompLauncher's **Easy Setup**, choose your GOG game folder or offline
installer. After setup, press **Play** to open the game directly. See
[RecompLauncher](docs/launcher.md#recomplauncher) for the data folder and packages.

### Windows
1. Download `ReSettlered4-<version>-windows-x86_64-setup.exe` from the
   [latest release](https://github.com/fthomys/ReSettlered4/releases/latest)
   and run it. If SmartScreen warns, choose **More info**, then **Run
   anyway**.
2. Start ReSettlered IV and press **Game folder…** (the folder with `Exe`
   in it) or **GOG installer…**. The launcher translates the game and
   optimizes it, which takes about a minute the first time.
3. Press **Play**.

The `.zip` of the same release runs from any folder; for an update it
opens the release's page.

### Linux
1. Download `ReSettlered4-<version>-linux-x86_64.AppImage`
   (`-linux-aarch64` on an ARM machine), make it executable (`chmod +x`)
   and start it. Or unpack the `.tar.gz` and start `resettlered4` in it.
2. Choose your game folder or GOG's offline installer, then press
   **Play**.

With Nix: `nix run github:fthomys/ReSettlered4`. A Home Manager module
is there too, see [docs/nix.md](docs/nix.md).

### macOS
1. Download `ReSettlered4-<version>-macos-arm64.dmg` (Apple Silicon) or
   `-macos-x86_64.dmg` (Intel), open it and drag ReSettlered4.app into
   Applications.
2. Open it. macOS refuses the unsigned app the first time: allow it under
   System Settings, Privacy & Security, **Open Anyway**.
3. Choose your game folder or GOG's offline installer, then press
   **Play**.

The game runs on Apple Silicon. The Intel DMG has not been tried on an
Intel Mac yet.

## Common problems

- If the launcher refuses the game folder, the copy is another version or
  a file was changed; only the GOG version 2.50.1516 works. The folder
  must hold `Exe/S4_Main.exe`.
- "The faster code could not be built." means the game runs, only
  slower. Translating again under **Tools** tries once more.
- If the game is slow or the picture is wrong, switch between graphics
  card and software under **Settings**, **Drawing**.

If it is none of these, see [Reporting problems](#reporting-problems).

## Where your saves, logs and settings are

Everything ReSettlered IV writes goes into its data folder. Your game
folder is only read.

| System | Data folder |
|---|---|
| Windows | `%APPDATA%\ReSettlered4\` |
| Linux | `~/.local/share/ReSettlered4/` |
| macOS | `~/Library/Application Support/ReSettlered4/` |

| What | Where in it |
|---|---|
| Saved games | `Save/` |
| The game's settings | `Config/` (`GameSettings.cfg`, and `MiscData1.cfg` when you chose a game language) |
| ReSettlered IV's settings and patches | `settings.ini` |
| Log | `resettlered4.log`; the start before is in `resettlered4-previous.log` |
| A game unpacked from GOG's installer | `game/` |
| The translation and the optimized module | `gen/`, `gen/hot/` |

## Reporting problems

[Open an issue](https://github.com/fthomys/ReSettlered4/issues/new) with
`resettlered4.log` from the start where it happened (**Tools**, **Open
log** in the launcher), your system and your graphics card. Never attach
game files or the `game/` and `gen/` folders.

## For developers

```
make                    # recompile the modules and build build/resettlered4, the game linked in
make tcc                # build/resettlered4-tcc, the launcher program of the packages
build/resettlered4 -g orig --user-dir SCRATCH/user
```

Building on each system, the options, tests and what to do when it stops:
[docs/development.md](docs/development.md). How it works:
[docs/architecture.md](docs/architecture.md). The rules for changes:
[CONTRIBUTING.md](CONTRIBUTING.md). All pages: [docs/](docs/README.md).

## License

GPL-3.0-or-later, see [LICENSE](LICENSE). Third-party code keeps its own
license, see [CREDITS.md](CREDITS.md). The game is not part of this
project: what stays under its copyright and must never be shared is in
[LEGAL.md](LEGAL.md).

## AI disclosure

Most of this project was written by AI. Claude (Anthropic), working in
Claude Code, wrote the bulk of the recompiler, the runtime, the patches and
the documentation. The maintainer set the goals, tested the game and
decided what went in. `CLAUDE.md` and `.claude/memory/` are the notes
Claude works from in this repository.
