<p align="center"><img src="assets/icons/faro-blue.png" width="128" alt="Faro"></p>

<h1 align="center">Faro for Linux</h1>
<p align="center"><b>How much of your Claude plan is left, on every computer you use.</b></p>

<p align="center"><b>English</b> · <a href="README.es.md">Español</a> · <a href="README.ja.md">日本語</a></p>

<p align="center"><img src="docs/images/widget_en.png" width="460" alt="The Faro widget with three computers"></p>

Gabriel Castiglia · version 1.2.7 · GPL-2.0-only

> **Made for 64-bit Linux (x86-64) with GTK 4.14 or later**: Debian 13, Ubuntu 24.04, Linux Mint 22 or newer;
> tested on Debian 13 with Xfce 4.20 (X11), and built on Linux Mint 22.3. On Wayland the widget works, but the
> desktop decides where it stands, and the options marked (X11) do nothing.
> Faro is not made or endorsed by Anthropic. It reads the usage through an endpoint that Anthropic does not document
> (the one Claude Code itself uses for `/usage`), which may change or disappear without notice; if it does, Faro
> says so and shows nothing until a new version follows it.

Faro is a small widget for the desktop, written in C with GTK 4, that shows, for each computer in its list, how much
of the Claude plan signed in there has been used: the 5-hour session, the week, and the weekly limit of a model when
the plan has one (Fable, for example). It measures this computer directly and other computers over SSH (Linux, macOS
or Windows), every few minutes, and the computers' order on the widget is yours to choose. Its interface is in
English, Spanish and Japanese, in eight colour themes. *Faro* is Spanish for lighthouse. Windows version:
[github.com/Gabriel-Castiglia/faro-windows](https://github.com/Gabriel-Castiglia/faro-windows).

## What the widget shows

- **One block per computer**, in the order of the list in Settings: its name and its plan (Pro, Max 5x, Team 5x...).
- **Session 5 h:** how much of the current 5-hour window has been used, and when it resets. "No session open" when
  no window is running.
- **Week:** how much of the weekly limit has been used, and when it resets.
- **A row for each model with a weekly limit of its own**, when the plan has one: Fable, for example.
- **The two rings:** the week outside, the session inside, with the session's percentage in the middle. Green below
  50 %, amber from 50 %, red from 80 %.
- **The status line:** when the numbers were measured; why the last measurement failed (the numbers above are then the
  last good ones); and, three days ahead, that the sign-in of Claude Code on that computer is about to end, with what
  to run there (`claude auth login`). A computer that is switched off turns grey and keeps its last numbers: that is what
  it shows when three measurements in a row fail and it does not answer a ping, but the way to it does. If the way does
  not answer either (a VPN that is disconnected), the clock turns grey too and says "SSH not reachable".
- **The pings' badge**, in the header: a green dot and the time of the next session ping (with its day when it is
  not today), or a grey dot and "ping off". A click on it opens [Session pings](#session-pings).
- **The header:** Measure now, Settings, Minimize and Close, which ends Faro. Hovering a button names it.

The widget can be dragged anywhere: anywhere but a button moves it, and on X11 Faro opens there the next time. A right
click opens its menu (Measure now, Settings, Reset position, Theme, Icon, Language, Check for updates, About,
Close). The widget stays out of the taskbar; minimized, it shows there, so that it can be found again.

## Download and install

- **Debian package:** `faro_<version>_amd64.deb` from [Releases](https://github.com/Gabriel-Castiglia/faro-linux/releases/latest).
  Open it with the software installer of your desktop, or:

  ```sh
  sudo apt install ./faro_1.2.5_amd64.deb
  ```

  Faro appears in the applications menu (Accessories) and as the command `faro`.
- **Start it with the session:** Settings → "Start Faro when I log in" (on by default; it adds
  `~/.config/autostart/faro.desktop`, which every desktop reads).
- **Uninstall:** `sudo apt remove faro`. Your settings (`~/.config/faro`) stay; delete that folder to remove them too,
  and `~/.config/autostart/faro.desktop` if Faro started with the session.
- **Other distributions:** [build it from source](#build) and `sudo make install`. A copy not installed from the
  package does not update itself.
- **User guides** (PDF; Word in [`docs/`](docs)): [English](docs/faro_guide_en.pdf) ·
  [Español](docs/faro_guide_es.pdf) · [日本語](docs/faro_guide_ja.pdf). The package installs all three in
  `/usr/share/doc/faro`.

## Computers

The first start shows this computer. **Settings → Add...** adds another; **Edit...** (or a double click) changes one;
**Move up** and **Move down** set the order on the widget; **Remove** takes one off the list.

<p align="center"><img src="docs/images/settings_en.png" width="560" alt="The Settings window"></p>

<p align="center"><img src="docs/images/editor_en.png" width="460" alt="Editing a computer reached over SSH"></p>

- **This computer:** Faro runs a small Python script here (python3). Claude Code must be signed in here with a Claude
  account (Pro, Max or Team), as `claude` does when you sign in with your subscription.
- **Another computer, over SSH:** its name or IP address, the user (empty: yours), the port and a key file (empty:
  your usual key). Faro uses the OpenSSH client, with a key that has no passphrase or one already loaded in the SSH
  agent: `ssh user@computer` must already log in without asking anything. The first connection to a computer records
  its host key, and a key that changes later is refused. That computer needs Claude Code signed in, and python3 when
  it is Linux or macOS; a Windows computer needs its OpenSSH server and `curl.exe`, which comes with Windows.
- **Its system:** "Find out by itself" asks the computer once per session; Windows, or Linux and macOS, skips that.
- **Test** measures with what the window holds now, before it is saved, and says what came back or why it failed.

## Settings

The windows of Settings, of a computer, of Session pings and About can be resized from any border or corner: from
their normal size (never smaller, so no text is cut) up to about a third larger, and never past the screen they are
on. On Wayland the compositor decides how large a window may grow.

| Setting | What it does |
|---|---|
| Language | English, Japanese or Spanish, at once. Also in the menu. |
| Theme | Night, Ocean, Retro and High contrast (dark), Paper, Sand, Retro and High contrast (light). The two High contrast themes are solid black or white, with full-strength text and bright colours. The two Retro themes look like the screen of an old handheld console: hard pixels, a monospaced font and bars made of blocks. Also in the menu. |
| Background | How much of the desktop shows through the widget: as the theme (slightly see-through), solid, or an opacity from 90 % down to 30 %. It changes at once. |
| Colours | The three colours of low, middle and high use: as the theme, or one of six sets (green · yellow · red, blue · yellow · red, blue · orange · red, cyan · yellow · magenta, teal · orange · pink, purple · orange · red). Retro dark takes its tint from the first colour, and is blue unless another set is chosen. |
| Measure every | 1, 2, 5, 10, 15, 30 or 60 minutes. Measure now measures at any time. |
| Icon | The colour of the icon tile: night, blue, teal, amber, red or purple. Also in the menu. |
| Size on screen, Size | The size of the widget on each screen, from 75 % to 200 %: choose the screen (the widget's own comes first), then its size. It changes at once; each copy on another screen has the size chosen for its own screen. |
| Start Faro when I log in | Adds Faro to `~/.config/autostart`. |
| Keep the widget above other windows (X11) | Off: the widget stays among the other windows. |
| Show the widget on every screen (X11) | A copy of the widget on each of the other screens. Each copy can be dragged on its own, and Faro remembers where it was left on each screen; a copy appears at once on a screen that is connected later. |
| Look for new versions of Faro once a day | See [Updates](#updates). |
| Reset position | Puts the widget (and each copy) back near the top right corner of its screen, for one lost out of sight. Also in the menu. |
| Session pings... | Opens the window that schedules the session pings: see [Session pings](#session-pings). |

<p align="center"><img src="docs/images/themes_en.png" width="620" alt="The eight themes: Night, Ocean, Paper, Sand, Retro dark, Retro light, High contrast black and High contrast white"></p>

The icon in six colours, each also at 256 px in [`assets/icons`](assets/icons) (`faro-<colour>.png`) for anyone who
wants to use it:

<p align="center"><img src="docs/images/icon_palette.png" width="620" alt="The icon in its six colours"></p>

## Session pings

The 5-hour window of the plan opens with the first message and resets five hours later, to the minute.
**Settings → Session pings...** sends that first message at times you choose, so that the windows open before your
day and reset inside it: each reset brings a fresh limit.

<p align="center"><img src="docs/images/pings_en.png" width="620" alt="The Session pings window, with its clock"></p>

- **Open the 5-hour windows at set times, from this computer** turns it on; the first time, Faro suggests the times
  for your hours.
- **Days** and **Your hours**: the days the pings run and the hours you work.
- **Pings:** up to six times. Each line names the window it opens and how much of it falls in your hours; a ping that
  comes while a window is already open says it sends nothing. **Suggest** makes the first window reset one hour into
  your day and puts each next ping a minute or more after a reset: for 09:00 to 18:00, 05:00, 10:01 and 15:03, which
  give three fresh limits instead of two.
- **The clock** shows a day, midnight at the top: the green band is your hours, and inside it the 5-hour windows, each
  in its colour, bright where it covers your hours; grey is a window your own first message opens. The red hand, and the
  time in red under the counts, are this computer's clock, which the pings follow. In the middle, how many fresh limits your hours get with the pings, and without them. Drag a dot to move its
  ping (in steps of five minutes; the time box under the list sets any minute), drag an end of the green band to
  change your hours, and double-click the clock to add a ping.
- **OK** keeps the plan and writes it to your crontab (a block marked *Faro session pings*), which runs
  `faro --ping` at each time while the computer is on; it needs `cron` running, as most distributions have it. A ping missed while the computer was off is not sent later: it would open the window at the wrong hour.
- **Each ping first measures this computer** and sends nothing when a window is already open, so two computers signed
  in to the same account never send it twice. Otherwise it runs `claude -p hi --model haiku`: one word, with the
  smallest model, without your settings or hooks and without keeping a session. On a computer that has just woken
  up, it waits a little for the network.
- **When the window it finds open ends at an awkward time**, the ping works out the day that follows, counting a
  window from your first message at any time of the working hours. If one more ping, in the minute after that window
  ends, gives the working hours more fresh limits than the plan alone, it leaves it in a line of the crontab block
  for that day and time, which the next ping takes out. Changing the plan removes it. The log then says `open 06:00
  retry 06:01`, and the Settings show that time.
- Under the clock, the last ping (`~/.config/faro/pings.log`): sent, nothing sent because a window was open until a given time, or
  failed and why. Turning the pings off removes the block from the crontab; turn them off before uninstalling Faro.
  A block left there does nothing once Faro is gone, and `crontab -e` takes it out.

## Privacy and how Faro measures

- Each computer measures **its own** Claude account. Faro sends it a short script (Python for Linux and macOS,
  PowerShell for Windows) over the program's standard input; the script reads the sign-in of Claude Code on that
  computer (`.credentials.json` in `~/.claude` or in the folder `CLAUDE_CONFIG_DIR` names, or the macOS keychain), asks `api.anthropic.com` for the usage from
  there, and sends back **only percentages and times**, as one line of JSON. The sign-in token never leaves its
  computer, and nothing is written there.
- When the token is about to expire, the script renews it the way Claude Code does, by running `claude -p /usage` on
  that computer (a local command that spends nothing from the plan).
- Measuring spends nothing from the plan. Session pings, when turned on, are the only messages Faro sends to
  Claude: one word each, through Claude Code, and only when no window is open. Faro talks to no other server, except GitHub for the update check if you
  allow it, which asks only for the number of the latest version.
- `~/.config/faro/faro.ini` keeps the settings and the list of computers (names, addresses, users, ports and the paths
  of key files; never a key, a password or a token).

## Updates

- **Check for updates** in the menu asks GitHub for the latest release; if you said yes when Faro first started
  (Settings can change it), Faro does it by itself once a day.
- When the release is newer, one question: **Update now**, **What's new** (opens the release page) or **Later**.
- **Update now** downloads `faro_<version>_amd64.deb` and the author's signature of it,
  `faro_<version>_amd64.deb.sigv2` (ECDSA P-256, checked against two keys built into Faro). The signature is for this
  program, this version and this very file, so the package of another program or of another version does not pass
  either; a file the signature does not validate is deleted and never installed. `pkexec` asks for your password, makes
  sure that the package is still the one that was checked, and installs it with `apt-get`; then Faro starts again.
- A copy not installed from the package only offers the download page, and so does a release without that signature.

## Command line

| Option | What it does |
|---|---|
| `--lang=en`, `ja` or `es` | The language of the interface, kept in `faro.ini`. |
| `--theme=night`, `ocean`, `paper`, `sand`, `retro-dark`, `retro-light`, `contrast-black` or `contrast-white` | The theme, kept in `faro.ini`. |
| `--opacity=<percent>` | The background's opacity, from 20 to 100 (solid); `0` goes back to the theme's. Kept in `faro.ini`. |
| `--colours=<n>` | The colour set, 1 to 6 in the order of Settings; `0` goes back to the theme's. Kept in `faro.ini`. |
| `--settings` | Opens the Settings window as Faro starts. |
| `--demo` | Shows three invented computers with invented numbers, beside a Faro that may already be running; measures and saves nothing. The pictures of this README are taken with it. |
| `--picture=FILE` | Draws the widget with the invented computers of `--demo` into a PNG at twice the size, and exits. |
| `--ping` | Measures this computer and, when no 5-hour window is open, sends the session ping; writes the result to `~/.config/faro/pings.log`. The crontab runs it. |
| `--selftest` | Checks without a window the reading of the probes' answers, times, plan names, ssh names, the session pings' windows, the versions, the release data and the signatures. Exit code = failures. |
| `--version` | Prints the version and exits. |

`man faro` says the same.

<!-- end of the user guide -->

## Build

Needs GCC, make, pkg-config and the development files of GTK 4, json-glib, libsoup 3 and GnuTLS:

```sh
sudo apt install build-essential pkg-config libgtk-4-dev libjson-glib-dev libsoup-3.0-dev libgnutls28-dev
make            # -> build/bin/faro
make check      # the self-test and the audit of the sources
make deb        # -> out/faro_<version>_amd64.deb (needs dpkg-dev)
make guides     # the user guides (needs python3-docx and LibreOffice)
```

The version is written only in `src/version.h`; the program, the package and the guides read it from there. The two
probes (`src/probe_posix.py`, `src/probe_windows.ps1`) are built into the program by `tools/embed_probes.py`.

A release carries the package and two signatures of it, each the base64 of an ECDSA P-256 / SHA-256 signature (r||s):

- `faro_<version>_amd64.deb.sigv2`, which Faro checks, signs the line `faro-linux <version> <sha256>` in UTF-8, with
  one space between its parts and no line break at the end: the version is the tag without its `v`, and `<sha256>` the
  SHA-256 of the package in lower-case hexadecimal;
- `faro_<version>_amd64.deb.sig`, which Faro 1.2.2 and earlier check, signs the bytes of the package.

Tested on Debian 13 (GTK 4.18, Xfce 4.20) and built on Linux Mint 22.3 (GTK 4.14, GCC 13.3). **Every screen** has not
been tried with several physical screens under X11.

## Checks

| Check | What it proves |
|---|---|
| `faro --selftest` | The parts that need no network and no window: the probes' answers (good ones, model limits, no session, every error), ISO times with offsets, plan names, the names allowed on an ssh command line (no option can be slipped in), version comparison, the release JSON and the author's signature (known signatures; a changed byte, another program, another version or another package refused). |
| `tools/audit_sources.py` | Copyright and licence header (GPL-2.0-only, SPDX) in every source file, comments in English, line endings, the version written only in `src/version.h`, every interface text in the three languages with the same placeholders, no word of the Windows build, and no function or global left unused. |
| `lintian` | The Debian package, with no error and no warning. |

## Licence

Free software under the **GNU General Public License, version 2 only** (GPL-2.0-only), with no warranty — see
[`LICENSE`](LICENSE). © 2026 Gabriel Castiglia. Plain C with GTK 4, no third-party code.
Icon: a lighthouse drawn for Faro (2026), under the GPL-2.0 like the rest.
