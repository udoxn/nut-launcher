# Nut Launcher

![Nut Launcher showing the command help](screenshots/preview.png)

English | [日本語](README.ja.md)

A Spotlight-like launcher for the Xfce panel. Press a shortcut and a search box appears in the middle of the screen: launch apps, switch windows, open files, calculate, run commands, keep a clipboard history and set timers.

Written in C with GTK 3 as an xfce4-panel plugin. It has no runtime dependencies beyond Xfce itself, and runs as a separate process, so it cannot take the panel down with it.

- Target: Xfce 4.20 on X11 (developed on Debian 13)
- Languages: English, Japanese (follows the system locale, or pick one in Properties)

## Build and install

Build dependencies (Debian / Ubuntu):

```sh
sudo apt install build-essential pkgconf gettext \
  libxfce4panel-2.0-dev libxfce4util-dev libxfconf-0-dev libgtk-3-dev libx11-dev
```

```sh
make
sudo make install
xfce4-panel -r        # only needed when updating an installed version
```

Then right-click the panel → Panel → Add New Items… → **Nut Launcher**.

When the plugin is first added it registers **Super+Space** as its shortcut (unless that key is already taken). Change it in the plugin's Properties (also opened by the gear at the right end of the search box), together with the language, panel icon color (automatic / white / black), launcher theme (follow the desktop / light / dark), background opacity, web search engine, and more.

To uninstall, remove the item from the panel (this also removes the shortcut), then run `sudo make uninstall`.

## Usage

Type `?` in the launcher to see every feature, one per row, the most used first (the list scrolls; Alt+1–9 picks one of the first nine). Pressing Enter on a help row puts that command into the search box and shows its examples; the keys of the current mode are listed at the bottom.

| Input | Action |
|---|---|
| any text | Applications, open windows, files in your home folder, system actions (lock screen; log out, restart, shut down or suspend through the session's dialog) |
| `1+2*3`, `sqrt(2)`, `=pi` | Calculator. Enter copies the result |
| `example.com` | Open the URL |
| `>command` | Run a shell command in the background; a notification appears if it fails (Shift+Enter runs it in a terminal) |
| `?text` | Web search |
| `gh text`, `yt text`, `man ls` | Quick links: your own keywords for searching a site or running a command. `links` lists them |
| `~/`, `/` | Open a path (Tab completes) |
| `t 5m`, `t 1h30m meeting`, `t 15:30` | Start a timer (up to 5 at once). A bare number means minutes. `t ` alone lists running timers; Enter cancels one |
| `e text` | Search emoji by name or keyword (`e fire`, `e heart`). Enter copies it; `e ` alone lists your most used |
| `cb text` | Search the clipboard history. Enter copies, Shift+Delete removes the entry |

Keys: ↑↓ / Tab / Ctrl+N,P to select, Enter to run, Alt+1–9 to run a row directly, Ctrl+Enter to open a file's folder, Esc to close.

Applications you launch often move up the list (`~/.local/share/nut-launcher/usage.ini`). App names match in the system language and in English; for Japanese, hiragana and katakana are treated alike.

### Windows

Open windows appear in normal results (matched by title and WM_CLASS). Enter brings the window to the front, switching workspace if needed.

### Quick links

Keywords of your own: `gh nut-launcher` searches GitHub, `man ls` opens the manual in a terminal. Each one is a URL or a command in which `%s` is replaced with the words typed after the keyword (URL-escaped, or passed to the command as one quoted argument); without `%s` the keyword alone opens it. Typing a keyword or a link's name also offers it among the normal results. Edit them in Properties → "Edit quick links…" (keywords of the built-in commands such as `t`, `e`, `cb` or `links` are refused). Type `links` to see them all. They are stored in `~/.config/nut-launcher/quicklinks.ini`; GitHub, YouTube, Wikipedia, Debian packages and `man` are there as examples until you change them.

### Timers

Each running timer gets a small window at the top right of the screen, stacked downwards, showing the time left with buttons to pause/resume and delete it. The windows never take the keyboard focus and follow the launcher theme. When a timer ends you get a desktop notification and a sound. End times are wall-clock based, so timers stay correct across suspend, and they are saved to `~/.local/share/nut-launcher/timers.ini` so they survive panel restarts, paused ones included.

### Emoji

Names and keywords come from the IBus emoji dictionaries already on the system (`ibus-data`), in the UI language plus English, so `e 猫` and `e cat` both work. Without IBus it falls back to Unicode's `emoji-test.txt` (`unicode-data`, English names). The data is loaded on first use and freed after 10 minutes unused.

### Clipboard history

Kept in memory only (up to 200 entries, never written to disk). Text copied by password managers (marked with `x-kde-passwordManagerHint`) is never recorded, even when a clipboard manager such as clipman offers it again later. Can be turned off in Properties.

## Source layout

- `src/plugin.c` panel button, properties dialog, shortcut registration (an entry in xfconf `xfce4-keyboard-shortcuts` that runs `xfce4-panel --plugin-event=nut-launcher:popup:bool:true`)
- `src/launcher.c` popup window
- `src/apps.c` cached `.desktop` applications (rebuilt only when they change)
- `src/files.c` index of the home folder, built on a worker thread (skips hidden folders, `node_modules`, `vendor`, …)
- `src/windows.c` window list and switching via EWMH, plain Xlib
- `src/clip.c` clipboard history
- `src/emoji.c` emoji search (reads IBus `.dict` GVariant files directly; no libibus)
- `src/timer.c` timers (notifications via org.freedesktop.Notifications over GDBus), `src/timerwin.c` their windows
- `src/cmd.c` runs shell commands and reports failures
- `src/links.c` quick links, `src/linkedit.c` their editor
- `src/calc.c` expression parser, `src/match.c` text normalization and scoring, `src/history.c` launch counts
- `po/` translations

`./nut-launcher-test` runs the popup without the panel; `./nut-launcher-test -q text…` prints search results and timings. To use the translations of the uninstalled build, run it with `NUT_LOCALEDIR=po/locale`.

## Tests

```sh
make check                    # unit tests, built with AddressSanitizer/UBSan
make check-ui                 # popup, clipboard and windows on a virtual display
make fuzz                     # fuzz the text parsers for 60 s
make fuzz FUZZ_SECONDS=600
```

`tests/test-core.c` covers the calculator, timer parsing, text folding/matching, emoji ranking, file/application search, usage history, timers and shell commands (failures, daemons, terminal wrapper) (emoji tests are skipped without `ibus-data`). `tests/test-ui.c` drives the real popup on a virtual X server with and without compositing; it needs `xvfb`, `xfwm4` and `dbus-daemon` and never touches your own display, clipboard or settings. `tests/fuzz-parsers.c` feeds random input to everything typed text passes through; with `clang` installed it is a libFuzzer target, otherwise a small built-in driver is used. A crashing input is saved as `build/fuzz-crash-*` and can be replayed with `build/fuzz-parsers <file>`.

## Translations

Translations use gettext. To add a language (for example German):

```sh
make pot                                 # po/nut-launcher.pot from the sources
msginit -i po/nut-launcher.pot -l de -o po/de.po
echo de >> po/LINGUAS
```

After changing strings in the source, `make update-po` refreshes every `.po` file. Languages listed in `po/LINGUAS` show up automatically in the Language setting.

The Language setting only affects the plugin's own process (via `$LANGUAGE`). Applications started from the launcher still get your normal language.

## License

GPL-2.0-or-later. See [LICENSE](LICENSE).

Spotlight is a trademark of Apple Inc. This project is not affiliated with, endorsed by, or sponsored by Apple Inc.
