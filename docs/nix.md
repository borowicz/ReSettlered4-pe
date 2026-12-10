# Nix

`flake.nix` builds the program for players (`make tcc`) from the
repository, for x86_64-linux and aarch64-linux. Like the packages of
`make dist`, it holds no code of the game: each player's copy is
translated on their machine. The hot module is built with nixpkgs' gcc
and binutils instead of a bundled copy.

| Output | What it does |
|---|---|
| `nix run` | the launcher window, data in `~/.local/share/ReSettlered4` |
| `nix run .#setup -- GAME` | copies or unpacks the game into the data folder, translates it and builds the hot module, without a window |
| `nix run .#play` | starts the game `setup` prepared, past the launcher window |
| `nix develop` | the build tools of [development.md](development.md#setup), with gdb, shaderc, spirv-cross and the Python packages |
| `packages.default` | `resettlered4`, `resettlered4-setup`, `resettlered4-play`, desktop entry and icons |
| `homeManagerModules.default` | `programs.resettlered4`, below |

`GAME` is the folder holding `Exe/S4_Main.exe` or GOG's offline
installer. `setup` and `play` use the RecompLauncher layout
([launcher.md](launcher.md#recomplauncher)) in
`$RESETTLERED4_DATA`, default `$XDG_DATA_HOME/ReSettlered4`. `setup`
copies the game again only when `GAME` changes; without `GAME` it reuses
the copy and rebuilds only what a new version of the program needs.

The launcher does not offer updates in this build: it has no
`version.txt`, so `nix flake update` brings new versions. On a system
other than NixOS the GPU drivers come from the host, which needs
nixGL or similar.

## Home Manager

```nix
{
  inputs.resettlered4.url = "github:fthomys/ReSettlered4";
  # in the Home Manager configuration:
  imports = [ inputs.resettlered4.homeManagerModules.default ];
  programs.resettlered4 = {
    enable = true;
    game = "/home/me/Games/Settlers 4 Gold";
    settings.skip_intro = 1;
  };
}
```

| Option | Default | Meaning |
|---|---|---|
| `enable` | `false` | install the program |
| `package` | this flake's | the package |
| `dataDir` | `$XDG_DATA_HOME/ReSettlered4` | saved games, settings, the game copy and the translated code |
| `game` | `null` | game folder or GOG installer; when set, the user service `resettlered4-setup` prepares it and the desktop entry "ReSettlered IV (play)" starts it |
| `setup.onLogin` | `true` | run the service at login too, not only on a switch; it returns at once when nothing changed |
| `settings` | `{ }` | `--set KEY=N` for every entry (`runtime/patchlist.h`) |
| `extraArgs` | `[ ]` | more arguments for the launcher window and `resettlered4-play` |

The first setup takes minutes: `journalctl --user -u resettlered4-setup`
shows its progress.
