# Changelog

What changed for players in each release, built from the commits between
the release tags. The packages are on the
[releases page](https://github.com/fthomys/ReSettlered4/releases).

## v1.0.6 (2026-12-09)

- Releases show their version before the revision, in the launcher and on
  the game's main menu: `v1.0.6 (2601b5e)`.
- With Nix, `nix run github:fthomys/ReSettlered4` builds and starts the
  game ([#2](https://github.com/fthomys/ReSettlered4/pull/2)). A Home
  Manager module comes with it, see [docs/nix.md](docs/nix.md). Nix builds
  show the revision alone.
- `LEGAL.md` says what must never be shared and whom rights holders write
  to. It covers the main repository; forks are their owners' matter.

## v1.0.5 (2026-12-09)

- The launcher speaks Italian
  ([#1](https://github.com/fthomys/ReSettlered4/pull/1)). Choose it with
  the language button at the top right.
- The launcher starts in the first of your system's preferred languages
  it speaks, not only when that language comes first in the list.
- A GitHub button on the launcher's main page opens the project's page.

## v1.0.4 (2026-12-09)

- The game no longer stops with "message queue full" when the mouse
  moves a lot while the game is busy, as mice with a high polling rate
  do on a 4K screen.

## v1.0.3 (2026-12-09)

- RecompLauncher sets up the game from your GOG installation folder or
  offline installer and starts it directly. It keeps the files it needs
  to rebuild after updates.
- Change graphics settings and back up saves in RecompLauncher. It
  handles updates for the copies it manages.
- macOS packages include a portable zip for Apple Silicon and Intel Macs.

## v1.0.2 (2026-12-09)

- Discord Rich Presence shows the main menu or the game type, map and
  time played. Disable it in Settings in the launcher or in the game.
- The game has been tested on Apple Silicon. The README lists the DMGs
  for Apple Silicon and Intel Macs.

## v1.0.1 (2026-12-08)

- Linux packages for ARM machines: an AppImage and a tar.gz named
  `linux-aarch64`; the updater takes the file of its own architecture.
- The launcher links to the other ReSettlered projects, for now
  ReSettlered II.
- The release notes say how to install on macOS and where the data folder
  is.

## v1.0.0 (2026-12-08)

The first release: the launcher for Windows, Linux and macOS translates
your own copy of Die Siedler IV Gold from GOG (`S4_Main.exe` 2.50.1516).

- The game drawn by the graphics card through SDL_GPU, with the software
  renderer as the fallback; objects stay on the card whenever the
  landscape is.
- The game's graphics panel rebuilt: every size of the monitor,
  fullscreen, borderless or a window, changed at once in a running game;
  above 1024 lines the side panel's small map grows to the bottom.
- The game's language of your choice from your copy's languages.
- Patches: grab the map with the right button, right-button dragging with
  border scrolling on, skip the intro.
- A ReSettlered IV button above Exit in the game's main menu, with the
  patches, the frame rate display and VSync.
- The launcher takes the game folder or GOG's offline installer, which it
  unpacks itself, and offers a copy Heroic or Lutris installed.
- A bundled compiler builds the parts of the game that run most (GCC on
  Windows and Linux, clang on macOS), with the time left shown.
- Packages: a Windows installer and zip, Linux AppImage and tar.gz, macOS
  DMGs for Apple Silicon and Intel, with updates from GitHub.
