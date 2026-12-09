# Privacy

ReSettlered IV collects no data about you or your games. It goes online
only in the cases below, and only to GitHub. The game's own network code
gets no connection, since the runtime gives it no network functions.

| When | To | What happens |
|---|---|---|
| The standalone launcher starts with updates enabled | `api.github.com` | checks the package's chosen channel for a new release |
| You press **Update** | `github.com` (release downloads) | downloads the new package |
| You press a button that opens a web page (another ReSettlered project, a release's page) | your browser | opens the page |

Each request carries the program's name, `ReSettlered4`, as its user
agent. GitHub sees your IP address, as with any website; its own privacy
statement applies there.

## Discord

When the Discord desktop app is running, the game sends your activity to
it over a local connection. The activity identifies ReSettlered IV and
its process. It shows the main menu or the kind of game, the map's
filename without the folder or extension when available, and the time
since you started or loaded the map. Discord can show this on your profile.
**Discord status** is off by default and starts only after you enable it.
You can opt in from the launcher's **Settings**, or under **ReSettlered IV**,
**Settings** in the game's main menu. Turning it off in the game clears the
activity right away. An explicit setting already saved in `settings.ini`
continues to take precedence over the default.

## Your files

ReSettlered IV writes saved games, settings and logs to its local data
folder. When you report a bug, you choose what to attach. When you use
RecompLauncher, its save sync and reporting features can use files from
the [managed data folder](docs/launcher.md#recomplauncher).
