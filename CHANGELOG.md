# Changelog

**English** · [Español](CHANGELOG.es.md) · [日本語](CHANGELOG.ja.md)

## 1.2.7 — 2026-12-30

- **A computer ssh has no way to is shown in grey:** if after three failed measurements neither the computer nor the gateway on
  the way answers a ping (a VPN that is disconnected, for example), its clock turns grey, keeps the last numbers and says
  "SSH not reachable", instead of staying with the error. The colours come back with the next answer.
- An answer may say so too, with `"no_ssh":true` next to `"off":true`.

## 1.2.6 — 2026-12-23

- **A computer that is switched off is shown in grey:** after three failed measurements in a row, Faro pings it from the
  last stop before it (this computer, or the jump host ssh goes through) and pings the gateway on the way. If only the
  computer is silent, its clock turns grey, keeps the last numbers and says when they were taken; if the way is silent
  too, the error stays. The colours come back with the next answer.
- An answer may say when its numbers were taken (`"measured"`, in Unix time) and that they belong to a computer that is off
  (`"off":true`), as in Faro for Windows 1.2.6.
- The last numbers of each computer are kept (`last.ini`), so they are there when Faro starts again; and after a failure
  that may mean a computer is off, the next tries come one minute apart.

## 1.2.5 — 2026-12-20

- **Session pings make up for a window opened at another time:** when a ping finds a window open, it
  works out the day that follows and, if one more ping in the minute after that window ends gives the working hours
  more fresh limits than the plan alone, it leaves that ping in a line of the crontab block for that day and time, which the next ping takes out. The log says `open 06:00 retry 06:01`, and the
  Settings show the time of the extra ping. Changing the plan removes it.

## 1.2.4 — 2026-12-16

- **Session pings follow Claude's windows to the minute:** a 5-hour window now resets five hours after the message that
  opens it, not at the full hour, and the clock and the suggested times count it that way.
- **Measuring a Windows computer over SSH no longer waits for its input to end:** Faro hands the probe to PowerShell on
  the command line.
- **Updates** always offer the amd64 package, the only one published.

## 1.2.3 — 2026-12-16

- **Safer updates:** the author's signature now covers the program and its version as well as the file, so Faro installs
  only the very version it offered you. A release without the new signature (`.sigv2`) only offers the download page.

## 1.2.2 — 2026-12-16

- **Your crontab is safe:** when it cannot be read, Faro changes nothing and says so, and lines that are not in UTF-8
  stay as they are. The pings' block does nothing once Faro is uninstalled.
- **Safer updates:** the package is copied out of the reach of other programs and checked once more before it is
  installed, so nothing can replace it while you type your password. Only `https://` addresses are used.
- **Session pings spend less:** each one runs Claude Code without your settings or hooks and keeps no session, so it is
  only the one word it says it is. On a computer that has just woken up, a ping waits a little for the network instead
  of failing, and the reason of a ping that failed is one sentence.
- **Looking for new versions** waits for your answer to the question of the first start, and a question closed without
  an answer comes back. A daily check that fails for want of a network is tried again an hour later, and Check for
  updates answers also while the daily check is running.
- **Clearer reasons when a measurement fails:** a sign-in that was revoked says to run `claude auth login`, and a
  Windows computer without a network says so. A warning printed by Claude Code while it renews the sign-in no longer
  makes the measurement fail.
- A click on the widget no longer makes the copies on the other screens blink, and minimized copies come back with the
  widget.
- `--lang`, `--theme`, `--opacity` and `--colours` also reach a Faro that is already running, and `--help` names the two
  High contrast themes.
- "Find out by itself" also recognises a Windows computer whose SSH server starts PowerShell.
- **Session pings** keeps the plan only once the crontab was accepted, the box with the end of your hours shows the time
  Faro corrected it to, and the texts on the clock can be read with a dark desktop theme.
- A long name in Japanese is cut between characters, so its computer is still there at the next start; **Measure
  every** and **Background** show the nearest choice when `faro.ini` has another number.
- The package recommends `cron` and brings this changelog.

## 1.2.1 — 2026-12-14

- **Two High contrast themes**, black and white: a solid background, full-strength text and bright colours for low,
  middle and high use, in Settings and in the menu.

## 1.2.0 — 2026-12-14

- **Session pings**, in Settings: one word to Claude at the times you choose, Monday to Friday or any days, so the
  5-hour windows open before your day and reset inside it. A 24-hour clock draws your hours and the windows the pings
  open, each in its colour, with how many fresh limits your hours get; its dots and the ends of your hours can be
  dragged, and **Suggest** picks the times for your hours. The pings run from your crontab, and each one
  first measures this computer and sends nothing when a window is already open.
- **The pings' badge** on the widget, before the buttons: the time of the next ping, or "ping off"; a click on it
  opens Session pings.
- **Resizable windows:** Settings, a computer, Session pings and About grow from any border or corner up to about a
  third larger than their normal size, never smaller than it and never past their screen. About is now a window of
  its own, with the link to the project page.

## 1.1.1 — 2026-12-14

- **The background's opacity**, in Settings: as the theme, solid, or from 90 % down to 30 %.
- **Two Retro themes**, dark and light, drawn like the screen of an old handheld console: hard pixels, a monospaced
  font, a framed panel, and bars and rings made of blocks.
- **Colours**, in Settings: the three colours of low, middle and high use, as the theme or one of six sets.

## 1.1.0 — 2026-12-14

- **The size of the widget on each screen**, from 75 % to 200 %, in Settings: choose the screen, then its size. It
  changes at once, and each copy on another screen takes the size chosen for its own screen. A widget that grows past
  the edge of its screen is brought back inside it.
- User guides with pictures at a higher resolution.

## 1.0.0 — 2026-12-14

First release.

- A desktop widget that shows, for each computer in its list, how much of the Claude plan signed in there has been
  used: the 5-hour session, the week and each model's weekly limit (Fable, for example), with two rings and the times
  of the next resets.
- Measures this computer directly and other computers (Windows, Linux, macOS) over SSH; the sign-in token never leaves
  its computer, and only percentages and times come back. The order of the computers on the widget is yours.
- Warns three days ahead that the sign-in of Claude Code on a computer is about to end.
- Interface in English, Spanish and Japanese; four themes (Night, Ocean, Paper, Sand) and an icon in six colours.
- Optionally on every screen (X11): a copy of the widget on each screen, each remembered where it was left; Reset
  position brings them back into sight.
- Starts with the session, stays above other windows if asked (X11), and closes completely.
- A Debian package; updates itself, checking the author's signature of each new package, and installs it with
  `pkexec apt-get install`.
