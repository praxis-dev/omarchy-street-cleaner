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

An app you want in the background, a messenger for example, can be marked
**Let it stay**: it stays in the list, dimmed, and "Quit all" skips it.

## How it decides

An app is listed when all of this holds:

- it was started as an app (from the launcher, or over D-Bus as Telegram
  is), not as a service someone set up;
- it has an entry in the app launcher, or is one of the known apps;
- none of its processes owns a window, a panel or an overlay in Hyprland;
- it has been running for more than 8 seconds.

Quit asks the app to quit (SIGTERM), the way logging out does, so it can save
its work. If it is still there after 5 seconds, the button turns into
**Force quit**.

## Install

```sh
git clone https://github.com/praxis-dev/omarchy-street-cleaner
cd omarchy-street-cleaner
bin/install            # builds an Arch package and installs it (asks for sudo)
bin/install --user     # or: copies it into ~/.local, no sudo
```

Then start **Street Cleaner** from the app launcher (`Super + Space`).
Remove it with `sudo pacman -R street-cleaner`, or `bin/install --remove`
for the copy in `~/.local`.

Needs Hyprland and Qt 6 (`qt6-base`, `qt6-declarative`, `qt6-svg`,
`qt6-wayland`), all part of Omarchy.

## Keys

| Key | Action |
|-----|--------|
| `↑` `↓` | Pick an app |
| `Space` | Quit the picked app |
| `A` | Quit all, except those allowed to stay |
| `L` | Let the picked app stay, or stop allowing it |
| `N` | Show known apps that are not installed |
| `R` | Look again now |
| `?` | Show the shortcuts |
| `Q` | Close Street Cleaner |

## From a terminal

```sh
street-cleaner list          # one line per app running without a window
street-cleaner list --json   # the same as JSON
```

## Add a known app

The list is `src/catalog.json`. Each entry has a name, the program and
launcher names it goes by (`match`, lowercase), and its habit: `tray`,
`setting`, `helper` or `background`. Pull requests are welcome.

## Develop

```sh
bin/build   # builds build/street-cleaner
bin/test    # runs the tests
```

The app follows the Omarchy theme and language; English and Russian are
included. The apps you let stay are saved in
`~/.config/street-cleaner/allowed.json`.

## License

MIT
