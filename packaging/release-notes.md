## Install

ReSettlered IV plays The Settlers IV Gold Edition as a native program. The
game is not included: you need your own copy, the Gold Edition from GOG.

- Windows: the setup (`-setup.exe`) installs for your user; the zip runs
  from any folder. The program is not signed: if SmartScreen stops it,
  choose "More info", then "Run anyway".
- Linux: take `-linux-x86_64` on a PC, `-linux-aarch64` on an ARM machine.
  Make the `.AppImage` executable (`chmod +x`) and start it, or unpack the
  `.tar.gz` and start `resettlered4` in it.
- macOS 11 or newer: open the `-macos-arm64.dmg` (Apple Silicon) or the
  `-macos-x86_64.dmg` (Intel) and drag ReSettlered4.app into
  Applications. The app is not signed: open it once, then allow it under
  System Settings, Privacy & Security ("Open Anyway").
  The macOS zip is the portable download for RecompLauncher.

The first start asks for the folder the game is installed in. Saved games,
settings and the log go to the data folder (`%APPDATA%\ReSettlered4`,
`~/.local/share/ReSettlered4`, `~/Library/Application Support/ReSettlered4`).
