#!@bash@
# Copies (or unpacks) the player's game into the data folder, translates it
# and builds the hot module, without a window: the RecompLauncher setup
# (docs/launcher.md). Without GAME it reuses the copy already there, which
# rebuilds only what a new version of the program needs.
#
#   resettlered4-setup [GAME]   GAME: the folder holding Exe/S4_Main.exe, or
#                               GOG's offline installer
set -euo pipefail

data=${RESETTLERED4_DATA:-${XDG_DATA_HOME:-$HOME/.local/share}/ReSettlered4}
stamp=$data/cache/nix-game-source
game=${1:-}

if [ -n "$game" ]; then
    game=$(realpath "$game")
    # --prepare with a game copies it again on every call: skip that when the
    # same source is already in place
    if [ -e "$data/game/.recomplauncher-prepared" ] && [ "$(cat "$stamp" 2>/dev/null)" = "$game" ]; then
        game=
    fi
fi

mkdir -p "$data/cache"
if [ -n "$game" ]; then
    @prog@ --prepare --game="$game" --user-dir "$data"
    printf '%s\n' "$game" > "$stamp"
else
    exec @prog@ --prepare --user-dir "$data"
fi
