# Contributing

Pull requests go against `main` and say what they change. How to build,
test and debug: [docs/development.md](docs/development.md).

## Rules

- Game code is recompiled; Win32, DirectX and the hardware are native C
  in `runtime/`. Wine, DOSBox or a CPU interpreter never run the game; an
  interpreter or tracer is fine as a debugging tool.
- Game logic is not rewritten. Fixes and features are small patches on
  top, switchable, with the original behaviour kept available.
- Never commit anything of the game or made from it:
  `orig*/`, `gen/`, `build/`, the game's executables, DLLs and data, no
  extracted assets, no screenshots of its artwork, no maps or music.
- Never guess an address or a structure. Find it in the binary, write
  it into [docs/game-notes.md](docs/game-notes.md), then use it.
  Game-specific addresses go into `config/*.json` (one file per module and
  version, matched by sha256), never into `runtime/`. Addresses in docs and
  comments are the GOG version's.
- Missed code stops loudly: a guest call or jump to an untranslated address
  or a missing import stops with the address and the import's name, so the
  config grows by evidence.
- The code stays portable: Windows and Linux first, then macOS, and
  nothing may close the door to Android.
- Tests use a scratch data folder (`--user-dir`), never a player's
  real data, and never write into the game folder.

## Before a commit

1. `make` and `make tcc` build without warnings in `runtime/` and
   `patches/`.
2. A free game starts headless and looks right in its screenshot; a visual
   change is looked at.
3. When the analysis or a config changed, the recompiler is rerun for
   [docs/coverage.md](docs/coverage.md)'s numbers.
4. The docs say what the change did, in the same commit (see below).

## Style

- C11 with GNU extensions. Comments say why, not what, in a line or two.
- Plain, factual prose in docs and comments. No em or en dashes.
- Commit messages are one line that describes the change.

## Docs

- A page says how things are now. When something changes, change the text
  in place; history is in git, not in the docs.
- Every fact lives on one page; others link to it.
- Facts go into tables and lists; prose stays at a few sentences per
  section.
- [docs/roadmap.md](docs/roadmap.md) is the checklist of what is planned:
  `[ ]` open, `[x]` done in one line, ticked in the commit that finishes
  it.
- [CHANGELOG.md](CHANGELOG.md) gets a section in the commit before each
  release tag: what changed for players, from `git log <last tag>..HEAD`.
  The release's notes are made from that section
  ([launcher.md](docs/launcher.md#packages-and-ci)), under the heading
  `## v1.0.7 (2026-12-09)`.
- [docs/game-notes.md](docs/game-notes.md) holds what is known about the
  game (see its first paragraph for what goes in). Measurements go into
  `docs/tests/`.
