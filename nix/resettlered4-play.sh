#!@bash@
# Starts the game resettlered4-setup prepared, past the launcher window.
# Further arguments go to the program (--set KEY=N, --display N, ...).
set -euo pipefail

data=${RESETTLERED4_DATA:-${XDG_DATA_HOME:-$HOME/.local/share}/ReSettlered4}
if [ ! -e "$data/game/.recomplauncher-prepared" ]; then
    echo "resettlered4-play: no game in $data yet, run resettlered4-setup GAME first" >&2
    exit 1
fi
exec @prog@ --game "$data/game" --gen "$data/cache/gen" --user-dir "$data" "$@"
