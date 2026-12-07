# Street Cleaner

![Street Cleaner listing apps that run without a window](screenshot.png)

Some apps keep running after you close their window: Telegram and Discord
hide in the tray, ChatGPT stays with no trace at all. Street Cleaner is a
small app for [Omarchy](https://omarchy.org) that shows two lists:

- **Still running without a window**: every app that is running right now
  and has no window, with the memory it holds and how long it has been
  running. Quit one, or all of them at once.
- **Known for staying**: 67 apps with this habit (messengers, launchers,
  sync clients, browsers), which of them are installed here, and what each
  is doing now.

It comes in two forms that show the same thing: a **panel in the bar**, a
crosshair with the number of apps to quit, and a **window** you open from the
app launcher. Both take their colors and font from the current Omarchy
theme.

![The Street Cleaner panel in the bar](panel/preview.png)

An app you want in the background, a messenger for example, can be marked
**Let it stay**: it stays in the list, dimmed, and "Quit all" skips it.

## How it decides

An app is listed when all of this holds:

- it was started as an app (from the launcher, or over D-Bus as Telegram
  is), not as a service someone set up;
- it has an entry in the app launcher, or is one of the known apps;
- none of its processes owns a window, a panel or an overlay in Hyprland;
- it has been running for more than 8 seconds.

An app started from inside another app, such as ChatGPT opened by a file
downloaded in Chromium, counts as an app of its own: the window of the app
that started it does not cover for it.

Each app shows the memory it holds (its own memory, in RAM or in swap) with
its share of the machine's memory, and the share of the whole processor (all
cores) it is using right now. A line at the top gives the machine's totals,
to read each app against.

Quit asks the app itself to quit (SIGTERM to its main process, the way
logging out does), so it can save its work and close its own helpers. If
it is still there after 5 seconds, the button turns into **Force quit**,
which kills every process of the app.

## Install

```sh
git clone https://github.com/praxis-dev/omarchy-street-cleaner
cd omarchy-street-cleaner
bin/install            # builds an Arch package, installs it (asks for
                       # sudo) and links the bar panel
bin/install --user     # or: copies it into ~/.local and links the bar
                       # panel, no sudo
```

Then add **Street Cleaner** to the bar in the bar settings, and start the
window from the app launcher (`Super + Space`). Remove it with
`sudo pacman -R street-cleaner` and `bin/install --remove` (which removes
the copy in `~/.local` and the panel link).

## The bar panel

The crosshair shows a number when apps are running without a window, and
stands alone when every running app has one. Click it for the panel; middle-click quits all.

**Memory in the bar**, a checkbox in the panel (key `M`), adds how much of
the machine's memory is in use, in percent: `80%`, the figure of the panel's
top line. Three buttons under it choose where it stands: left of the
crosshair, right of it, or instead of it. While it is on, the panel looks at
least every 30 seconds, so the figure stays current.

**Run in the background**, a checkbox in the window (key `B`), decides
whether Street Cleaner stays after its window is closed. On: the crosshair
is in the bar and keeps count. Off: there is no icon in the bar and nothing
of Street Cleaner runs once the window is closed.

| Key | Action |
|-----|--------|
| `↑` `↓` | Pick an app |
| `Enter` | Quit the picked app (force quit once it has ignored a quit) |
| `O` | Open the picked app's window again |
| `A` | Quit all, except those allowed to stay |
| `L` | Let the picked app stay, or stop allowing it |
| `K` | Autokill, on or off |
| `M` | Memory in the bar, on or off |
| `N` | Show known apps that are not installed |
| `R` | Look again now |

The panel is the folder `panel/`, an Omarchy plugin
(`praxis-dev.street-cleaner`) that runs the `street-cleaner` program for
its data, so the program must be installed too.

Needs Hyprland and Qt 6 (`qt6-base`, `qt6-declarative`, `qt6-svg`,
`qt6-wayland`), all part of Omarchy.

## Keys in the window

| Key | Action |
|-----|--------|
| `↑` `↓` | Pick an app |
| `Space` | Quit the picked app |
| `O` | Open the picked app's window again |
| `A` | Quit all, except those allowed to stay |
| `L` | Let the picked app stay, or stop allowing it |
| `N` | Show known apps that are not installed |
| `R` | Look again now |
| `B` | Run in the background, on or off |
| `K` | Autokill, on or off |
| `?` | Show the shortcuts |
| `Q` | Close Street Cleaner |

## From a terminal

```sh
street-cleaner list          # one line per app running without a window
street-cleaner list --json   # leftovers and known apps as JSON
street-cleaner quit <unit>   # ask one app to quit; the unit is in the JSON
street-cleaner force <unit>  # kill it
street-cleaner open <name>   # open an app's window again; the name is the
                             # `desktop` value in the JSON
street-cleaner sweep         # quit all, except those allowed to stay
street-cleaner allow <key>   # let an app stay; `disallow` takes it back
street-cleaner background on # keep the bar icon; `off` removes it
street-cleaner autokill on   # quit apps when their last window closes
```

## Autokill

**Autokill**, a checkbox in the panel and in the window (key `K`), quits an
app by itself a few seconds after its last window is closed. It is off
until you turn it on, and it is careful about what it touches:

- it applies to every app running without a window, including those already
  there when you turn it on;
- only after the app has been without a window for four seconds, so an app
  that swaps one window for another is not caught in between;
- never an app you marked **Let it stay**: mark your messenger, and autokill
  leaves it in the tray.

It asks the app to quit, as the Quit button does; it does not force. The bar
panel does the work, so autokill needs **Run in the background**.

## What it costs

Street Cleaner is built to be nearly free while you are not looking at it.

- Nothing of it stays running. The bar panel is part of the Omarchy shell,
  and for each look it starts `street-cleaner`, a small program without the
  window's libraries, which answers in about 12 ms and exits.
- The panel looks when a window opens or closes (Hyprland tells it), and
  otherwise every two minutes as a safety net (every 30 seconds with
  **Memory in the bar** on). Only while the panel is open
  does it look every two seconds.
- One look reads the unit of each of your processes and stops there for
  everything that is not an app, asks Hyprland for its windows over its
  socket, and takes the launcher entries from a cache that is rebuilt only
  when an app is installed or removed.
- The window looks every two seconds while it is the active window and
  every thirty otherwise.

## Add a known app

The list is `src/catalog.json`. Each entry has a name, the program and
launcher names it goes by (`match`, lowercase), and its habit: `tray`,
`setting`, `helper` or `background`. Pull requests are welcome.

## Develop

```sh
bin/build   # builds build/street-cleaner (the commands) and
            # build/street-cleaner-window (the window)
bin/test    # runs the program's tests
node --test panel/tests/ && omarchy plugin validate panel   # the panel's
```

Panel changes show after `omarchy restart shell`.

The app follows the Omarchy theme and language; English and Russian are
included. The apps you let stay are saved in
`~/.config/street-cleaner/allowed.json`.

## License

MIT
