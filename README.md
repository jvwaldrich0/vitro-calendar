<div align="center">

<img src="data/icon.svg" alt="" width="96">

# Vitro Calendar

**Your calendars on this computer, and the same as on your server. Month, week, day and agenda, in dark and light glass, for KDE Plasma 6.**

![KDE Plasma 6](https://img.shields.io/badge/KDE_Plasma-6-1D99F3?logo=kde&logoColor=white)
![Qt 6](https://img.shields.io/badge/Qt-6-41CD52?logo=qt&logoColor=white)
[![GPL-3.0-or-later](https://img.shields.io/badge/license-GPL--3.0--or--later-green)](LICENSE)

<img src="docs/dark.webp" alt="A month with events of four calendars and tasks beside them, in dark glass" width="860">
<img src="docs/light.webp" alt="A week with its hours, events and tasks, in light glass" width="860">

</div>

Made to sit next to [Vitro](https://github.com/jvwaldrich0/vitro). It works with any Plasma theme, and follows your colors and accent.

- **Month, week, day and agenda.** Drag an event to another day or hour, pull its end, or draw a new one on the hours.
- **Repetitions** changed as you mean it: *only this one*, *this one and the next ones*, *all of them*.
- **[Google Calendar](#google-calendar)** in both directions, and **CalDAV**: Nextcloud, Fastmail, iCloud, Radicale and others. It works offline, and sends the changes when the server is back.
- **[Your tasks](#tasks)** of Vitro Tasks beside the events: check them, move them, make new ones.
- **Read-only calendars** from an `.ics` address, like the ones for holidays, or for a team.
- **Reminders** with this window closed too, with *Join* for online meetings and *Remind in 10 minutes*.
- **Undo** for every change, with `Ctrl+Z`.
- Holidays of your country, the birthdays of [Vitro Contacts](https://github.com/jvwaldrich0/vitro-contacts), search, time zones, import and export.
- 12 or 24 hours and the first day of the week as your system has them.
- **Any width**: a narrow window has everything too.

## No event gets lost

A small service of your user, `vitro-calendard`, keeps the events and talks to the servers. The window only shows them.

- A change is confirmed only after it is on the disk.
- **Changed here and on the server?** Nothing is thrown away. You see both versions and choose one, or keep both.
- **Deleted on one side and changed on the other?** The change stays, and you are told.
- **Suddenly most of a calendar is missing on the server?** It stays here until you say that it is right.
- **Refused by the server?** The event stays here with the reason, and you can try again.
- What this app doesn't know about an event, like the fields of another program, stays in it when you change it.

## Accounts

*+ Calendar → Account of a server.* The address of the site is enough. If you log in there with two steps, make a password for this app on the site.

- The password goes to the keyring of your desktop (KWallet or GNOME Keyring), never to a file, an export or a backup.
- The certificate of the server is always checked. A connection without encryption is only made after you say so.
- It synchronizes 2 seconds after a change here, when the network is back, and every 15 minutes. An address is read every hour.
- **Invitations are shown, but can't be answered or changed**: that would write to the other people. Do it on the site of your calendar.

### Google Calendar

Google only lets in programs that are registered. This one comes without a registration, so it uses yours: a client ID, which is free and takes some minutes, once.

1. [Make it at Google](https://console.cloud.google.com/auth/overview/personal), of the type **Desktop app**, and download its JSON file. *Personal mode* is for an app that only your own account uses, and has none of the limits below. For an account of a company, *Internal* has none either.
2. In the same project, enable the [Google Calendar API](https://console.cloud.google.com/apis/library/calendar-json.googleapis.com), for the list of your calendars, and the [CalDAV API](https://console.cloud.google.com/apis/library/caldav.googleapis.com), for their events.
3. Here: *+ Calendar → Google Calendar → Choose the file*. Your browser opens, and you allow it there.

All your calendars come with their names and colors, and the ones that you can only read stay that way. The sign-in and the client ID are only in the keyring; the file isn't needed after that.

- **Asked to sign in again every week?** Google ends the sign-in after 7 days when the project is of the type *External* and still *Testing*. In *Google Auth Platform → Audience*, choose *Publish app*, or use a project in Personal mode. What you change in the meantime waits, and isn't lost.
- **An account of a company** can be refused by its administrator. Then choose *Only to read* while the browser is open.
- Taking the account away gives the permission back to Google. That counts for the whole project: another program that uses the same client ID, like Dynamic Island, has to sign in again.
- Without any registration there is still the *secret address in iCal format*, in the settings of each calendar at Google: use it as *Calendar from an address*. It is read-only, and Google can take hours to show a change there.

## Tasks

With [Vitro Tasks](https://github.com/jvwaldrich0/vitro-tasks) installed, its tasks are in every view, with a round check in the color of their list. What you change in one program shows in the other at once.

- Check a task, drag it to another day or hour, change its text, delete it, make a new one (`Ctrl+Shift+N`), or open it in Vitro Tasks. Undo works too.
- Tasks without a date wait at the side, under *Tasks for some day*. Drag one to a day.
- Late tasks are in today, in red, with the date they had. A repeating one is only on its next date.
- Vitro Tasks stays the only one that keeps them. They aren't in the calendar's file, its exports or backups, and don't go to Google. Reminders and Todoist stay with Vitro Tasks.
- If Vitro Tasks stops, the calendar says so, and never shows a change as saved when it wasn't.

Without Vitro Tasks there is nothing about tasks here. *Also show → Tasks* hides them.

## Your data

Everything stays in `~/.local/share/vitro-calendar/`: `calendar.db`, a twin of it, and in `backups/` one copy for each of the last 14 days it was used. If the file ever breaks, the service puts it aside, goes on from the last good copy and tells you.

*Import* takes any `.ics` file. An event that is here already isn't added twice, and you can undo all of it. *Export* writes one.

```sh
systemctl --user status vitro-calendar    # is it running
journalctl --user -u vitro-calendar       # what it said
```

### Claude and other assistants

`vitro-calendard --mcp` is a local [MCP](https://modelcontextprotocol.io) server. It reads your calendars and events, and can't change them. For Claude Code:

```sh
claude mcp add --scope user vitro-calendar -- ~/.local/bin/vitro-calendard --mcp
```

It opens no port and needs no key, but what the assistant reads goes to whoever runs it.

### Dynamic Island

[Dynamic Island](https://github.com/jvwaldrich0/dynamic-island) shows these events beside its own, in its calendar and next events, each of them once, and the reminders appear there. A Google account that is signed in here isn't read a second time by the island. This is in [a pull request](https://github.com/jvwaldrich0/dynamic-island/pull/56), not in a release yet.

## How light

Measured in a virtual screen without a graphics card:

| | 18 events | 10,018 events |
|---|---|---|
| The service, waiting | 9 MB, doesn't wake up once in 20 seconds | 13 MB, 40 MB right after importing them |
| Start of the window | 0.18 to 0.24 s | 0.19 to 0.20 s |
| The window | 70 MB, 0% when nothing changes | 73 MB, 0% |
| Import the 10,000 | | 0.6 s |
| Search, or save a change | | 6 ms, 4 ms |
| First synchronization with a CalDAV server on the same computer, then one change | | 11 s, 0.4 s |

With ten tasks beside the events the window takes 7 MB more, and still doesn't wake up. Memory is PSS, where what is shared with other programs is divided among them. There was no other calendar on the computer to compare it with.

## Not here

Answering invitations, sharing calendars, finding a free hour, attachments, the weather, an account of Microsoft or of the desktop (Akonadi, GNOME Online Accounts), printing, and more than one time zone beside the hours. Merkuro and GNOME Calendar have some of these. Repetitions in a way that the form doesn't have are shown right, and can only be replaced.

## Install

You need Qt 6.9 or later with SQLite, KWindowSystem and KHolidays 6, libical, libpsl, libsecret, CMake and a C++20 compiler. On Arch Linux:

```sh
sudo pacman -S --needed base-devel git cmake qt6-declarative qt6-svg qt6-tools kwindowsystem kholidays libical libpsl libsecret
git clone https://github.com/jvwaldrich0/vitro-calendar
cd vitro-calendar
./install.sh
```

It installs for your user only, in `~/.local`, and starts the service with an empty calendar. Without an account it makes no connection. It doesn't become the default app for `.ics` files. `./install.sh --remove` stops it, takes it out and leaves your calendars.

## Keyboard

| Keys | |
|---|---|
| `Ctrl+1` to `Ctrl+4`, or `M`, `W`, `D`, `A` | Month, week, day, agenda |
| `Ctrl+N` | New event on the chosen day |
| `Ctrl+Shift+N` | New task |
| `Space` | Mark the task as done, or not done |
| Arrows, `Page Up`, `Page Down` | Another day, another month, week or day |
| `T` or `Home` | Today |
| `Tab`, `Enter`, `Delete` | Go through the events, open, delete |
| `Ctrl+F` | Search |
| `Ctrl+Z` | Undo |
| `Ctrl+I`, `Ctrl+E` | Import, export |
| `F5` | Synchronize |
| `Ctrl+,` | Preferences |
| `Ctrl+W`, `Ctrl+Q` | Close the window; the service goes on |

Days and hours can be typed: `930` is 9:30, `17` in a date is the 17th.

## Status

Early, and developed on one machine: Arch Linux, Plasma 6.7, Qt 6.12.

- The repetitions were compared with another implementation (python-dateutil) in thousands of made-up rules, and the tests go through daylight saving, leap days, moved and missing days, unknown time zones and far years, in three locales and five time zones.
- Synchronization was tested against a real server (Radicale, with TLS and a real keyring) and against one made to misbehave: slow, failing at any request, with garbage, redirects, a lost history or an empty list.
- Google Calendar was tested **only against an imitation of it**: signing in, tokens that end or are taken back, too many requests, a switched-off API, and all the failures above. It follows Google's documentation, which says little about its CalDAV.
- Tasks were tested with the real service of Vitro Tasks and sample tasks, in both directions, also with it killed, out of disk space, or answering wrong.
- The service was killed at any moment, and had its files damaged and its disk full. The tests also passed with the address and undefined behaviour checks of the compiler.
- Tested on X11 and on Wayland (KWin), in virtual screens.
- Not tried: **a real Google account, and the servers of Nextcloud, Fastmail and iCloud**, KWallet with a real login, a real graphics card, a screen reader.

The interface is in English, Portuguese and Spanish; the languages are in `i18n/`. To run the tests: `cmake --build build --target tst_dates tst_store tst_sync tst_google tst_board tst_birthdays tst_tasks && ctest --test-dir build`. They show nothing and stay on this computer. The one of the tasks needs the service of Vitro Tasks, in `VITRO_TASKSD=/path/to/vitro-tasksd`, and is skipped without it.

## License

[GPL-3.0-or-later](LICENSE). See [AUTHORS](AUTHORS).
