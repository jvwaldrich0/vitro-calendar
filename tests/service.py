#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
"""The service from outside, with the real clock, on a bus and in a folder of its own, with a desktop that is made up.
It makes no sound and shows nothing. Needs python-gobject.
usage: service.py path/to/vitro-calendard"""
import atexit, datetime, json, os, pathlib, random, shutil, signal, sqlite3, subprocess, sys, tempfile, time

daemon, app = os.path.abspath(sys.argv[1]), "io.github.jvwaldrich0.VitroCalendar"
if "VITRO_CALENDAR_HOME" not in os.environ:
    # nothing of the person's session goes in: neither its bus, nor its keyring, nor its systemd
    home = tempfile.mkdtemp(prefix="vitro-calendar-")
    clean = {"PATH": os.environ["PATH"], "HOME": home, "XDG_DATA_HOME": home + "/data", "XDG_CONFIG_HOME": home + "/config", "XDG_DATA_DIRS": home, "XDG_RUNTIME_DIR": home,
             "QT_FORCE_STDERR_LOGGING": "1", "VITRO_CALENDAR_HOME": home, "LC_ALL": os.environ.get("LC_ALL", "C.UTF-8"), **({"TZ": os.environ["TZ"]} if "TZ" in os.environ else {})}
    # a bus that starts no other program
    pathlib.Path(home, "bus.conf").write_text(f'''<!DOCTYPE busconfig PUBLIC "-//freedesktop//DTD D-Bus Bus Configuration 1.0//EN" "http://www.freedesktop.org/standards/dbus/1.0/busconfig.dtd">
<busconfig><type>session</type><listen>unix:dir={home}</listen><policy context="default"><allow send_destination="*" eavesdrop="true"/><allow eavesdrop="true"/><allow own="*"/></policy></busconfig>''')
    code = subprocess.run(["dbus-run-session", f"--config-file={home}/bus.conf", "--", sys.executable, *sys.argv], env=clean).returncode
    shutil.rmtree(home)
    sys.exit(code)

from gi.repository import Gio, GLib  # noqa: E402

home = pathlib.Path(os.environ["VITRO_CALENDAR_HOME"])
kept = home / "data/vitro-calendar/calendar.db"
log = open(home / "log", "w+")
bus = Gio.bus_get_sync(Gio.BusType.SESSION)
loop = GLib.MainContext.default()


class Desktop:
    """The notifications: what was shown, and with what buttons."""
    xml = """<node><interface name="org.freedesktop.Notifications">
      <method name="Notify"><arg type="s" direction="in"/><arg type="u" direction="in"/><arg type="s" direction="in"/><arg type="s" direction="in"/><arg type="s" direction="in"/><arg type="as" direction="in"/><arg type="a{sv}" direction="in"/><arg type="i" direction="in"/><arg type="u" direction="out"/></method>
      <method name="CloseNotification"><arg type="u" direction="in"/></method></interface></node>"""

    def __init__(self):
        self.shown, self.closed, self.count = {}, [], 0
        bus.register_object("/org/freedesktop/Notifications", Gio.DBusNodeInfo.new_for_xml(self.xml).interfaces[0], self.called)
        self.name = None

    def come(self):
        self.name = Gio.bus_own_name_on_connection(bus, "org.freedesktop.Notifications", 0, None, None)

    def go(self):
        Gio.bus_unown_name(self.name)
        self.shown = {}

    def called(self, _bus, _from, _path, _interface, method, args, call):
        args = args.unpack()
        if method == "Notify":
            self.count += 1
            self.shown[self.count] = {"title": args[3], "text": args[4], "actions": args[5], "hints": args[6], "timeout": args[7]}
            call.return_value(GLib.Variant("(u)", (self.count,)))
        else:
            self.shown.pop(args[0], None)
            self.closed.append(args[0])
            call.return_value(None)

    def say(self, signal_name, *args):
        bus.emit_signal(None, "/org/freedesktop/Notifications", "org.freedesktop.Notifications", signal_name, GLib.Variant("(us)" if signal_name == "ActionInvoked" else "(uu)", args))

    def press(self, number, what):
        self.say("ActionInvoked", number, next(a for a in self.shown[number]["actions"] if a.startswith(what)))


class Window:
    """What is asked to show itself."""
    def __init__(self):
        self.asked = []
        xml = f'<node><interface name="{app}.Window"><method name="Show"><arg type="x" direction="in"/><arg type="s" direction="in"/></method></interface></node>'
        bus.register_object("/Window", Gio.DBusNodeInfo.new_for_xml(xml).interfaces[0], self.called)
        Gio.bus_own_name_on_connection(bus, app + ".Window", 0, None, None)

    def called(self, _bus, _from, _path, _interface, _method, args, call):
        self.asked.append(args.unpack())
        call.return_value(None)


def wait(until, seconds=5, what=""):
    end = time.monotonic() + seconds
    while time.monotonic() < end:
        while loop.iteration(False):
            pass
        if until():
            return
        time.sleep(0.01)
    raise AssertionError(what or "waited in vain")


def call(method, signature="", *args):
    done = {}

    def answered(source, result):
        try:
            done["ok"] = source.call_finish(result).unpack()
        except GLib.Error as error:
            done["error"] = error.message
    bus.call(app, "/Calendar", app, method, GLib.Variant(f"({signature})", args) if signature else None, None, 0, 8000, None, answered)
    wait(lambda: done, 9, method)
    if "error" in done:
        raise RuntimeError(done["error"])
    out = done["ok"][0] if done["ok"] else None
    return json.loads(out) if isinstance(out, str) and out[:1] == "{" else out


def state():
    return call("State")


def start():
    one = subprocess.Popen([daemon], stderr=log)
    atexit.register(one.kill)
    wait(lambda: bus.call_sync("org.freedesktop.DBus", "/", "org.freedesktop.DBus", "NameHasOwner", GLib.Variant("(s)", (app,)), None, 0, -1).unpack()[0], 10, "the service didn't start")
    return one


def kill(one):
    one.send_signal(signal.SIGKILL)
    one.wait()


def ticks(one):  # of the processor, and how often it was woken
    stat = pathlib.Path(f"/proc/{one.pid}/stat").read_text().rsplit(")", 1)[1].split()
    switches = sum(int(line.split()[1]) for task in pathlib.Path(f"/proc/{one.pid}/task").iterdir() for line in (task / "status").read_text().splitlines() if "voluntary_ctxt" in line)
    return int(stat[11]) + int(stat[12]), switches


def save(**fields):
    return call("Save", "s", json.dumps(fields))


def events(first, last):
    return call("Events", "ss", first, last)["events"]


def refused(method, signature, *args):
    try:
        call(method, signature, *args)
    except RuntimeError as error:
        return str(error)
    raise AssertionError(f"{method} said yes")


desktop, window = Desktop(), Window()
desktop.come()
one = start()

# it starts empty, with one calendar, no account and no connection
now = state()
assert [c["events"] for c in now["calendars"]] == [0] and not now["accounts"] and not now["notices"], now
sockets = [os.readlink(f) for f in pathlib.Path(f"/proc/{one.pid}/fd").iterdir() if os.path.islink(f)]
inet = {line.split()[9] for name in ("tcp", "tcp6", "udp", "udp6") for line in pathlib.Path(f"/proc/{one.pid}/net/{name}").read_text().splitlines()[1:]}
assert not [s for s in sockets if s.startswith("socket:[") and s[8:-1] in inet], "it has a connection"

# what was answered survives the worst end, every time
for i in range(8):
    made = save(title=f"Event {i}", start=f"2027-03-0{i + 1}T09:00", end=f"2027-03-0{i + 1}T10:00")
    kill(one)
    with sqlite3.connect(f"file:{kept}?mode=ro", uri=True) as db:
        assert made["id"] in [row[0] for row in db.execute("SELECT id FROM items")], i
    one = start()
assert [e["title"] for e in events("2027-03-01", "2027-03-31")] == [f"Event {i}" for i in range(8)]
for path in kept.parent.rglob("*"):
    assert path.stat().st_mode & 0o77 == 0 or path.is_dir(), path
assert kept.parent.stat().st_mode & 0o77 == 0, "others can look in"

# killed at any moment, while changes come one after the other: whole, and with all that was answered
for turn in range(12):
    answered, asked = [], {"n": 0, "open": 0}

    def send():
        n = asked["n"]
        asked["n"] += 1
        asked["open"] += 1

        def done(source, result):
            asked["open"] -= 1
            try:
                source.call_finish(result)
                answered.append(n)
            except GLib.Error:
                pass
        bus.call(app, "/Calendar", app, "Save", GLib.Variant("(s)", (json.dumps({"title": f"t{turn}-{n}", "start": "2027-04-01T09:00", "end": "2027-04-01T10:00"}),)), None, Gio.DBusCallFlags.NO_AUTO_START, 3000, None, done)
    end = time.monotonic() + random.uniform(0.005, 0.12)
    while time.monotonic() < end:
        if asked["open"] < 50:
            send()
        loop.iteration(False)
    kill(one)
    wait(lambda: not asked["open"], 5, "the bus owes an answer")
    one = start()
    there = {e["title"] for e in events("2027-04-01", "2027-04-01")}
    missing = [n for n in answered if f"t{turn}-{n}" not in there]
    assert not missing, (turn, missing)
    assert not state()["notices"], state()["notices"]  # it wasn't damaged
print(f"{len(events('2027-04-01', '2027-04-01'))} events in 12 violent ends")

second = subprocess.run([daemon], capture_output=True, text=True, timeout=20)
assert second.returncode == 1 and "already running" in second.stderr, second
for args in ('{"title": "no date"}', "rubbish", '{"id": 99999, "title": "x"}', '{"start": "2027-13-01T00:00", "end": "2027-13-01T00:00"}'):
    assert refused("Save", "s", args)
assert refused("Remove", "xss", 99999, "", "all") and refused("Undo", "s", "nothing")
assert call("Events", "ss", "x", "y") == {"events": [], "cut": True}

# a reminder at its moment, once, with its buttons
desktop.shown.clear()
soon = datetime.datetime.now().replace(microsecond=0) + datetime.timedelta(seconds=63)
iso = lambda t: t.isoformat()
made = save(title="Call <b>Ana</b>", place="Room 1", start=iso(soon), end=iso(soon + datetime.timedelta(hours=1)), reminders=[1])
began = time.time()
wait(lambda: desktop.shown, 6, "no reminder")
late = (time.time() - soon.timestamp() + 60) * 1000
assert -5 < late < 300, late
number, shown = next(iter(desktop.shown.items()))
assert shown["title"] == "Call <b>Ana</b>" and "Room 1" in shown["text"] and shown["timeout"] == 0, shown
time.sleep(0.3)
kill(one)
one = start()
time.sleep(0.5)
wait(lambda: True)
assert desktop.count == 1, "it came twice"
desktop.press(number, "snooze")  # of the one of before
time.sleep(0.3)
with sqlite3.connect(f"file:{kept}?mode=ro", uri=True) as db:
    assert abs(db.execute("SELECT max(later) FROM reminders").fetchone()[0] / 1000 - time.time() - 600) < 5
call("Remove", "xss", made["id"], made["key"], "all")

# it can't be shown: it isn't lost
desktop.go()
soon = datetime.datetime.now().replace(microsecond=0) + datetime.timedelta(seconds=62)
made = save(title="Nobody there", start=iso(soon), end=iso(soon + datetime.timedelta(hours=1)), reminders=[1])
time.sleep(2.5)
before = desktop.count
desktop.come()
wait(lambda: desktop.count > before, 5, "lost")
desktop.say("ActionInvoked", desktop.count, "default")
wait(lambda: window.asked, what="no window")
assert window.asked[-1] == (made["id"], made["key"]), window.asked

# idle: nothing at all, also with events and reminders to come
time.sleep(0.7)
before = ticks(one)
time.sleep(5)
after = ticks(one)
assert after == before, f"it works while there is nothing to do: {before} {after}"

# killed when it had only begun to write
kill(one)
(kept.parent / "calendar.db-journal").touch()
one = start()

# a disk where nothing can be written: it says no and nothing changes
before = events("2027-03-01", "2027-03-31")
os.chmod(kept.parent, 0o500)
if os.access(kept.parent, os.W_OK):
    print("root can write anywhere: the refused change wasn't tried")
else:
    assert refused("Save", "s", json.dumps({"id": before[0]["id"], "key": before[0]["key"], "title": "x"}))
    assert events("2027-03-01", "2027-03-31") == before
os.chmod(kept.parent, 0o700)

# out to a file, and back into another calendar; never twice
path = home / "out.ics"
total = call("Export", "ss", str(path), "")
other = call("SaveCalendar", "s", json.dumps({"name": "Other", "color": "#aa0000"}))
look = call("Look", "ss", str(path), other)
assert look["events"] == look["fresh"] == total and not look["problem"], look
done = call("Import", "ssb", str(path), other, False)
assert done["added"] == total and not done["bad"], done
again = call("Import", "ssb", str(path), other, True)
assert again["added"] == again["updated"] == 0 and again["kept"] == total, again
call("Undo", "s", done["undo"])
assert next(c["events"] for c in state()["calendars"] if c["id"] == other) == 0
assert call("Import", "ssb", "/dev/zero", other, False)["added"] == 0

# the database is damaged: it goes on from the twin, and with that one gone too, from the copy of the day
kill(one)
kept.write_bytes(b"\0" * 5000)
one = start()
assert [n["kind"] for n in state()["notices"]] == ["recovered"] and events("2027-03-01", "2027-03-31") == before
call("ClearNotice", "s", "")
kill(one)
copies = sorted((kept.parent / "backups").glob("20*.db"))
assert len(copies) in (1, 2), copies
with sqlite3.connect(copies[-1]) as db:
    had = db.execute("SELECT count(*) FROM items").fetchone()[0]
for name in ("calendar.db", "calendar.db.twin"):
    kept.with_name(name).write_bytes(b"\0" * 5000)
one = start()
assert [n["kind"] for n in state()["notices"]] == ["recovered"], state()["notices"]
assert len(list(kept.parent.glob("*.broken-*"))) == 3
assert len(events("2027-03-01", "2027-04-30")) == had > 0

# the assistant reads, and that is all
messages = [{"id": 1, "method": "initialize", "params": {"protocolVersion": "2025-06-18"}}, {"method": "notifications/initialized"}, {"id": 2, "method": "tools/list"},
            {"id": 3, "method": "tools/call", "params": {"name": "list_events", "arguments": {"from": "2027-03-01", "to": "2027-03-31", "text": "event 0"}}}, {"id": 4, "method": "tools/call", "params": {"name": "list_calendars"}},
            {"id": 5, "method": "tools/call", "params": {"name": "delete_event"}}, {"id": 6, "method": "tools/call", "params": {"name": "list_events", "arguments": {"from": "rubbish"}}}]
asked = subprocess.Popen([daemon, "--mcp"], stdin=subprocess.PIPE, stdout=subprocess.PIPE, text=True)
said = [json.loads(line) for line in asked.communicate("".join(json.dumps({"jsonrpc": "2.0", **m}) + "\n" for m in messages) + "rubbish\n", timeout=30)[0].splitlines()]
assert [m["id"] for m in said] == [1, 2, 3, 4, 5, 6, None] and all(t["annotations"]["readOnlyHint"] for t in said[1]["result"]["tools"])
found = json.loads(said[2]["result"]["content"][0]["text"])
assert [(e["title"], e["start"]) for e in found["events"]] == [("Event 0", "2027-03-01T09:00")], found
assert "error" in said[4] and said[5]["result"]["isError"] and "error" in said[6]
kill(one)
log.seek(0)
text = log.read()
assert "Call <b>Ana" not in text, "events are in the log"
print(f"ok (the reminder was {late:.0f} ms late)")
