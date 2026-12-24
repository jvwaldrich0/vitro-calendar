// SPDX-License-Identifier: GPL-3.0-or-later
import QtCore
import QtQuick
import QtQuick.Window

Window {
    id: window
    required property var mirror // Mirror
    readonly property var state: mirror.state
    readonly property bool filled: visibility === Window.Maximized || visibility === Window.FullScreen
    readonly property bool compact: width < 760 // the views are below, and the calendars come from the side
    readonly property int sideWidth: compact ? 0 : 232
    readonly property bool seen: visible && visibility !== Window.Minimized
    readonly property bool sheetOpen: [event, task, account, google, calendar, conflict, preferences, files, search, question, picker, drawer].some(s => s.open)

    property string view: "month"
    property string day: mirror.today // the chosen one, and the views are around it
    property int agendaDays: 90
    property int minute: mirror.minutes()
    readonly property int beside: view === "day" ? 1 : compact ? 3 : 7 // days in the view of hours
    readonly property var views: [{ key: "month", name: qsTr("Month"), glyph: "calendar-month" }, { key: "week", name: compact ? qsTr("3 days") : qsTr("Week"), glyph: "view-week" }, { key: "day", name: qsTr("Day"), glyph: "view-day" }, { key: "agenda", name: qsTr("Agenda"), glyph: "view-agenda" }]
    readonly property string heading: {
        const first = view === "week" && beside === 7 ? mirror.weekOf(day) : day;
        return view === "month" ? mirror.write(day, "month") : view === "week" ? mirror.span(first, mirror.shift(first, beside - 1)) : view === "day" ? mirror.write(day, "long") : qsTr("From %1").arg(day === mirror.today ? qsTr("today") : mirror.write(day, "short"));
    }
    // what the person should know or decide, one after the other
    readonly property var troubles: {
        const out = [], calendars = state.calendars ?? [], act = (method, args) => () => mirror.act(method, args);
        for (const one of calendars.filter(c => c.doubt))
            out.push({ text: qsTr("The server suddenly has %1 fewer events in %2, of %3. Nothing was removed here. Were they really deleted?").arg(one.doubt.gone).arg(Say.name(one.name)).arg(one.doubt.all), actions: [{ name: qsTr("Keep them"), act: act("Answer", [one.id, false]) }, { name: qsTr("Remove them here too"), danger: true, act: act("Answer", [one.id, true]) }] });
        for (const one of state.conflicts ?? [])
            out.push({ text: qsTr("%1 was changed here and on the server.").arg(Say.name(one.mine.title || one.theirs.title)), actions: [{ name: qsTr("Compare"), act: () => conflict.show(one) }] });
        for (const one of (state.accounts ?? []).filter(a => a.state === "password"))
            out.push({ text: one.name + ": " + (one.problem || qsTr("The server doesn't accept this name and password.")), actions: [{ name: one.kind === "google" ? qsTr("Sign in again") : qsTr("Type the password"), act: () => password(one) }] });
        for (const one of (state.accounts ?? []).filter(a => a.page))
            out.push({ text: one.name + ": " + one.problem, actions: [{ name: qsTr("Open its page"), act: () => mirror.visit(one.page) }, { name: qsTr("Try again"), act: act("SyncNow", []) }] });
        for (const one of state.refused ?? [])
            out.push({ text: qsTr("The server didn't accept %1. %2").arg(Say.name(one.title)).arg(one.problem), actions: [{ name: qsTr("Try again"), act: act("Retry", [one.id]) }] });
        for (const one of (state.notices ?? []).filter(n => n.kind !== "refused" || !(state.refused ?? []).length))
            out.push({ text: Say.notice(one), actions: [], close: act("ClearNotice", [one.id]) });
        if (mirror.tasks.shown && (mirror.tasks.state === "stopped" || mirror.tasks.state === "silent"))
            out.push({ text: mirror.tasks.state === "stopped" ? qsTr("Vitro Tasks isn't running, so its tasks aren't here.") : qsTr("Vitro Tasks doesn't answer. Its tasks here may be old."), actions: [{ name: mirror.tasks.state === "stopped" ? qsTr("Start it") : qsTr("Try again"), act: () => mirror.tasks.state === "stopped" ? mirror.tasks.start() : mirror.tasks.refresh() }, { name: qsTr("Hide the tasks"), act: () => mirror.tasks.shown = false }] });
        if (mirror.cut)
            out.push({ text: qsTr("There are too many events here to show all of them."), actions: [] });
        return out;
    }

    flags: Qt.Window | Qt.FramelessWindowHint
    color: "transparent"
    title: heading + " — Vitro Calendar"
    width: 1120
    height: 740
    minimumWidth: 340
    minimumHeight: 560
    visible: true
    Settings {
        property alias view: window.view
        property alias holidays: extras.holidays
        property alias tasks: extras.tasks
        property alias birthdays: extras.birthdays
    }
    QtObject { id: extras; property bool holidays: true; property bool tasks: true; property bool birthdays: true; onHolidaysChanged: window.mirror.holidays = holidays; onTasksChanged: window.mirror.tasks.shown = tasks; onBirthdaysChanged: window.mirror.birthdays.shown = birthdays }
    Connections { target: window.mirror; function onExtrasChanged() { extras.holidays = window.mirror.holidays; } }
    Connections { target: window.mirror.birthdays; function onChanged() { extras.birthdays = window.mirror.birthdays.shown; } }
    Connections { target: window.mirror.tasks; function onChanged() { extras.tasks = window.mirror.tasks.shown; } }

    function come(id, key) {
        visibility === Window.Minimized ? showNormal() : show();
        raise();
        requestActivate();
        if (id)
            mirror.act("Event", [id, key], full => { if (full.id) { day = full.start.slice(0, 10); event.show(full); } });
    }
    function need() { mirror.load(mirror.shift(mirror.monthOf(day), -8), mirror.shift(mirror.monthOf(day), view === "agenda" ? agendaDays + 31 : 14, 1)); }
    onDayChanged: need()
    onViewChanged: need()
    onAgendaDaysChanged: need()
    function tick() { // the line of now, only while it is seen
        minute = mirror.minutes();
        beat.interval = 60050 - Date.now() % 60000;
        seen ? beat.restart() : beat.stop();
    }
    Timer { id: beat; onTriggered: window.tick() }
    onSeenChanged: tick()

    function rest() { home.forceActiveFocus(); }
    function toast(text, glyph, action, run) { note.show(text, glyph, action, run); }
    function open(key, on) {
        if (on)
            day = on;
        if (view !== key)
            swap.restart();
        view = key;
        rest();
    }
    function go(to) { // to another day, and the page moves when it is another one
        if (!to || to === day)
            return;
        slide.way = to > day ? 1 : -1;
        const before = heading;
        day = to;
        if (before !== heading)
            step.restart();
    }
    function turn(by) { go(view === "month" ? mirror.shift(day, 0, by) : mirror.shift(day, by * (view === "agenda" ? 7 : beside))); }
    function color(event) { return event.task || event.person ? event.color ?? Theme.dim : (state.calendars ?? []).find(c => c.id === event.calendar)?.color ?? Theme.accent; }
    function menu(all, at) { picker.show(all, -1, i => all[i].act(), at); }
    function ask(title, text, answers, glyph) { question.ask(title, text, answers, glyph); }

    // ---- Events
    function look(one) {
        if (one.task)
            return task.show(one);
        if (one.person)
            return mirror.birthdays.open(one.person);
        mirror.act("Event", [one.id, one.key], full => { full.id ? event.show(full) : toast(qsTr("This event isn't there any more."), "error"); });
    }
    function create(on, from, to, title) { // minutes; without them the next whole hour, or 9:00 of another day
        if (!(state.calendars ?? []).some(c => !c.readOnly && !c.gone))
            return toast(qsTr("There is no calendar that can be changed."), "error");
        day = on;
        const start = from ?? (on === mirror.today ? Math.min(1380, Math.floor(minute / 60) * 60 + 60) : 540), usual = state.settings.remind;
        event.show({ title: title, start: mirror.later(on + "T00:00", start), end: mirror.later(on + "T00:00", to ?? start + 60), allDay: false, calendar: state.settings.calendar, reminders: usual >= 0 ? [usual] : [] });
    }
    // ---- Tasks, of Vitro Tasks
    readonly property string ofTasks: "tasks" // what undo is about
    function createTask(on, time, title) {
        if (mirror.tasks.fine)
            task.show({ title: title ?? "", date: on ?? "", time: time ?? "" });
    }
    function done(one) {
        mirror.tasks.setDone(one.task, !one.done, wrong => wrong ? toast(wrong, "error") : undoable(one.done ? qsTr("Not done: %1").arg(one.title) : one.repeats ? qsTr("Done, and it goes on: %1").arg(one.title) : qsTr("Done: %1").arg(one.title), ofTasks, "check-circle"));
    }
    function plan(one, on, time) { // for a day; time: another hour, "" is none
        const to = Object.assign({ date: on }, time === undefined ? {} : { time: time });
        if (one.date !== on || (time !== undefined && one.time !== time))
            mirror.tasks.edit(one.task, to, wrong => wrong ? toast(wrong, "error") : undoable(qsTr("%1: %2").arg(one.title).arg(on ? mirror.write(on, "relative") + (time ? ", " + mirror.time(on + "T" + time) : "") : qsTr("some day")), ofTasks, "task-alt"));
    }
    // one that is carried from the side to a day
    property var carried: null
    property point carriedAt
    property var spot: null // {day, minutes}: where it would land; minutes are -1 over a whole day
    function carry(one, at) {
        carried = one;
        carriedAt = at;
        const page = shownPage.item, p = page ? page.mapFromItem(null, at.x, at.y) : null;
        spot = p && page.contains(p) ? page.spot(p.x, p.y) : null;
    }
    function land() {
        const one = carried, to = spot;
        carried = spot = null;
        if (one && to)
            to.minutes < 0 ? plan(one, to.day) : plan(one, to.day, mirror.later(to.day + "T00:00", to.minutes).slice(11));
    }
    property string lastUndo
    function undoable(text, token, glyph) {
        lastUndo = token;
        toast(text, glyph, qsTr("Undo"), undo);
    }
    function undo() {
        const token = lastUndo;
        lastUndo = "";
        if (token === ofTasks)
            mirror.tasks.undo(wrong => wrong ? toast(wrong, "error") : toast(qsTr("Undone")));
        else if (token)
            mirror.act("Undo", [token], () => toast(qsTr("Undone")));
    }
    function scopes(act, event, one) { // of an event that repeats
        return [...(one ? [{ name: qsTr("Only this one"), note: Say.when(event), act: () => act("one") }] : []), { name: qsTr("This one and the next ones"), act: () => act("following") }, { name: qsTr("All of them"), act: () => act("all") }];
    }
    property bool writing: false // Enter twice is still one event
    function write(fields, event, then) { // fields as for Service::Save; event is what it was
        const send = more => {
            if (writing)
                return;
            writing = true;
            mirror.tell("Save", Object.assign({}, fields, more), out => {
                writing = false;
                written(out, more);
            });
        };
        const written = (out, more) => {
            if (out.lost)
                return ask(qsTr("Changed days of this series"), qsTr("%n day(s) of it had a change of their own, which this takes away.", "", out.lost), [{ name: qsTr("Change all the same"), danger: true, act: () => send(Object.assign({}, more, { force: true })) }], "warning");
            then?.();
            undoable(event ? qsTr("Saved") : qsTr("Created"), out.undo);
        };
        if (event?.repeats)
            ask(qsTr("Change a series"), Say.name(event.title), scopes(scope => send({ scope: scope }), event, !fields.repeat && !fields.calendar), "repeat");
        else
            send({});
    }
    function move(one, days, minutes, stretch) { // stretch: of the end only
        if (!days && !minutes && !stretch)
            return;
        if (one.task)
            return one.allDay ? plan(one, mirror.shift(one.start, days)) : (to => plan(one, to.slice(0, 10), to.slice(11)))(mirror.later(one.start, days * 1440 + minutes));
        mirror.act("Event", [one.id, one.key], full => {
            if (!full.id)
                return;
            const own = !full.allDay && !!full.zone && !full.floating && mirror.known(full.zone), start = own ? full.zoneStart : full.start, end = own ? full.zoneEnd : full.end, by = days * 1440 + minutes;
            write(full.allDay ? { id: full.id, key: full.key, allDay: true, start: mirror.shift(start, days), end: mirror.shift(end, days) }
                : { id: full.id, key: full.key, allDay: false, zone: own ? full.zone : "", start: mirror.later(start, by), end: mirror.later(end, by + stretch) }, full);
        });
    }
    function remove(one, then) {
        if (one.task)
            return mirror.tasks.remove(one.task, wrong => wrong ? toast(wrong, "error") : undoable(qsTr("Deleted: %1").arg(Say.title(one)), ofTasks, "delete"));
        if (one.readOnly)
            return toast(qsTr("This event can't be changed."), "lock");
        const go = scope => mirror.act("Remove", [one.id, one.key, scope], out => { then?.(); undoable(qsTr("Deleted: %1").arg(Say.title(one)), out.undo, "delete"); rest(); });
        one.repeats ? ask(qsTr("Delete from a series"), Say.name(one.title), scopes(go, one, true), "delete") : go("all");
    }
    function eventMenu(one, at) {
        if (one.task)
            return menu([{ name: one.done ? qsTr("Mark as not done") : qsTr("Mark as done"), glyph: "check-circle", act: () => done(one) }, { name: qsTr("Edit"), glyph: "edit", act: () => look(one) },
                { name: qsTr("Today"), glyph: "today", off: one.date === mirror.today, line: true, act: () => plan(one, mirror.today) }, { name: qsTr("Tomorrow"), glyph: "chevron-right", act: () => plan(one, mirror.shift(mirror.today, 1)) }, { name: qsTr("Without a day"), glyph: "close", off: !one.date, act: () => plan(one, "", "") },
                { name: qsTr("Open in Vitro Tasks"), glyph: "open-in-new", line: true, act: () => mirror.tasks.open(one.task) }, { name: qsTr("Delete"), glyph: "delete", danger: true, act: () => remove(one) }], at);
        menu([{ name: one.readOnly ? qsTr("Open") : qsTr("Edit"), glyph: one.readOnly ? "event" : "edit", act: () => look(one) },
            ...(one.link ? [{ name: qsTr("Join the meeting"), glyph: "videocam", act: () => mirror.visit(one.link) }] : []),
            { name: qsTr("Delete"), glyph: "delete", danger: true, line: true, off: !!one.readOnly, act: () => remove(one) }], at);
    }

    // ---- Calendars
    function password(one) { one.kind === "google" ? google.show(one) : account.show("password", one); }
    function compare(id) { const one = (state.conflicts ?? []).find(c => c.id === id); if (one) conflict.show(one); }
    function saveFile(id) { files.save(id); }
    function loadFile(id) { files.load(id); }
    function addMenu(at) {
        menu([{ name: qsTr("New calendar here"), glyph: "calendar-add-on", act: () => calendar.show(null) }, { name: "Google Calendar", glyph: "calendar-month", line: true, act: () => google.show(null) }, { name: qsTr("Account of a server"), glyph: "cloud", act: () => account.show("dav") },
            { name: qsTr("Calendar from an address"), glyph: "rss-feed", act: () => account.show("ics") }, { name: qsTr("Import a file"), glyph: "download", line: true, act: () => loadFile("") }], at);
    }
    function calendarMenu(one, at) {
        const own = one.kind === "local", gone = !!one.gone;
        menu([{ name: one.kind === "dav" ? qsTr("Color") : qsTr("Name and color"), glyph: "edit", act: () => calendar.show(one) }, { name: qsTr("Import a file"), glyph: "download", off: one.readOnly, act: () => loadFile(one.id) }, { name: qsTr("Export"), glyph: "upload", act: () => saveFile(one.id) },
            ...(one.kind === "ics" ? [{ name: qsTr("Take away"), glyph: "delete", danger: true, line: true, act: () => dropAccount((state.accounts ?? []).find(a => a.id === one.account)) }]
                : [{ name: qsTr("Delete"), glyph: "delete", danger: true, line: true, off: !own && !gone, act: () => ask(qsTr("Delete %1").arg(Say.name(one.name)), one.events ? qsTr("It has %n event(s). A copy of everything is made before.", "", one.events) : "", [{ name: qsTr("Delete it"), glyph: "delete", danger: true, act: () => mirror.act("RemoveCalendar", [one.id]) }], "delete") }])], at);
    }
    function accountMenu(one, at) {
        menu([{ name: qsTr("Synchronize now"), glyph: "sync", act: () => mirror.act("SyncNow") }, ...(one.kind === "dav" ? [{ name: qsTr("Change the password"), glyph: "key", act: () => password(one) }] : one.kind === "google" ? [{ name: one.looks ? qsTr("Allow changes") : qsTr("Sign in again"), glyph: "key", act: () => password(one) }] : []),
            { name: qsTr("Take away"), glyph: "delete", danger: true, line: true, act: () => dropAccount(one) }], at);
    }
    function dropAccount(one) {
        ask(qsTr("Take %1 away").arg(Say.name(one.name)), (one.unsent ? qsTr("%n change(s) didn't get to the server yet, and would be lost.", "", one.unsent) + " " : "") + (one.kind === "google" ? qsTr("Its events leave this computer, and the permission is given back to Google. In your account there nothing changes. Another program with the same client ID has to sign in again.") : qsTr("Its events and its password leave this computer. On the server nothing changes.")), [{ name: qsTr("Take it away"), glyph: "delete", danger: true, act: () => mirror.act("RemoveAccount", [one.id]) }], one.unsent ? "warning" : "delete");
    }

    Component.onCompleted: { Theme.pace = mirror.pace; Say.mirror = mirror; mirror.holidays = extras.holidays; mirror.tasks.shown = extras.tasks; mirror.birthdays.shown = extras.birthdays; mirror.tasks.refresh(); need(); tick(); }
    Connections { target: window.mirror; function onFailed(text) { window.writing = false; window.toast(text, "error"); } function onDayChanged() { window.tick(); } }
    Frame { id: frame; window: window; radius: 12 }

    component Key: Shortcut { enabled: !window.sheetOpen }
    Shortcut { sequences: [StandardKey.Quit, StandardKey.Close]; onActivated: window.close() }
    Key { sequences: [StandardKey.New]; onActivated: window.create(window.day) }
    Key { sequence: "Ctrl+Shift+N"; onActivated: window.createTask(window.day) }
    Key { sequence: "Ctrl+,"; onActivated: preferences.open = true }
    Key { sequences: [StandardKey.Find]; onActivated: search.open = true }
    Key { sequences: [StandardKey.Undo]; onActivated: window.undo() }
    Key { sequence: "Ctrl+I"; onActivated: window.loadFile("") }
    Key { sequence: "Ctrl+E"; onActivated: window.saveFile("") }
    Key { sequences: [StandardKey.Refresh]; onActivated: window.mirror.act("SyncNow") }
    Key { sequences: ["T", "Home"]; onActivated: window.go(window.mirror.today) }
    Key { sequence: "PgUp"; onActivated: window.turn(-1) }
    Key { sequence: "PgDown"; onActivated: window.turn(1) }
    Repeater {
        model: window.views.length
        Item { required property int index; Key { sequences: ["Ctrl+" + (index + 1), "MWDA"[index]]; onActivated: window.open(window.views[index].key) } }
    }

    Rectangle {
        anchors.fill: parent
        radius: window.filled ? 0 : 12
        color: Theme.glass(frame.blur)
        border.width: window.filled ? 0 : 1
        border.color: Theme.dark ? Qt.rgba(1, 1, 1, 0.13) : Qt.rgba(0, 0, 0, 0.1)
    }
    Rectangle {
        visible: !window.compact
        anchors { left: parent.left; top: parent.top; bottom: parent.bottom; margins: window.filled ? 0 : 1 }
        width: window.sideWidth - 1
        topLeftRadius: window.filled ? 0 : 11
        bottomLeftRadius: topLeftRadius
        color: Theme.side()
        Rectangle { anchors.right: parent.right; width: 1; height: parent.height; color: Theme.line }
    }
    MouseArea { // any empty spot moves the window
        anchors.fill: parent
        property point from
        onPressed: mouse => { from = Qt.point(mouse.x, mouse.y); window.rest(); }
        onPositionChanged: mouse => {
            if (pressed && Math.hypot(mouse.x - from.x, mouse.y - from.y) > 5)
                window.startSystemMove();
        }
        onDoubleClicked: mouse => {
            if (mouse.y < 48)
                window.filled ? window.showNormal() : window.showMaximized();
        }
    }
    Item {
        id: home
        focus: true
        Keys.onLeftPressed: window.go(window.mirror.shift(window.day, -1))
        Keys.onRightPressed: window.go(window.mirror.shift(window.day, 1))
        Keys.onUpPressed: window.go(window.mirror.shift(window.day, window.view === "month" ? -7 : -1))
        Keys.onDownPressed: window.go(window.mirror.shift(window.day, window.view === "month" ? 7 : 1))
        Keys.onReturnPressed: window.view === "day" ? window.create(window.day) : window.open("day", window.day)
    }
    Loader { // beside
        active: !window.compact
        enabled: !window.sheetOpen // or Tab would leave the sheet
        anchors { left: parent.left; leftMargin: 10; top: parent.top; topMargin: 50; bottom: parent.bottom; bottomMargin: 12 }
        width: window.sideWidth - 20
        sourceComponent: Side { app: window }
    }

    Item {
        id: main
        enabled: !window.sheetOpen
        anchors { fill: parent; leftMargin: window.sideWidth + (window.compact ? 10 : 18); rightMargin: window.compact ? 10 : 16; topMargin: 12; bottomMargin: window.compact ? 64 : 12 }
        Text { id: head; x: window.compact ? 78 : 2; width: parent.width - x - tools.width - 8; height: 30; elide: Text.ElideRight; verticalAlignment: Text.AlignVCenter; text: window.compact && window.view === "month" ? window.mirror.write(window.day, "monthShort") + " " + window.day.slice(0, 4) : window.compact && window.view === "day" ? window.mirror.write(window.day, "weekday") + ", " + window.mirror.write(window.day, "short") : window.heading; color: Theme.text; font.pixelSize: window.compact ? 14 : 17; font.weight: Font.DemiBold }
        Row {
            id: tools
            anchors.right: parent.right
            y: 1
            spacing: 2
            GlyphButton { glyph: "chevron-left"; size: 20; label: qsTr("Before"); onClicked: window.turn(-1) }
            PillButton { visible: !window.compact; implicitHeight: 28; text: qsTr("Today"); onClicked: { window.go(window.mirror.today); window.rest(); } }
            GlyphButton { visible: window.compact; glyph: "today"; label: qsTr("Today"); onClicked: window.go(window.mirror.today) }
            GlyphButton { glyph: "chevron-right"; size: 20; label: qsTr("After"); onClicked: window.turn(1) }
            Item { visible: !window.compact; width: 10; height: 1 }
            Rectangle {
                visible: !window.compact
                width: choices.width + 4
                height: 28
                radius: 14
                color: Theme.action
                Row {
                    id: choices
                    x: 2
                    y: 2
                    Repeater {
                        model: window.views
                        Rectangle {
                            id: one
                            required property var modelData
                            readonly property bool on: window.view === modelData.key
                            width: label.width + 22
                            height: 24
                            radius: 12
                            color: on ? Qt.alpha(Theme.accent, Theme.dark ? 0.34 : 0.22) : press.containsMouse ? Theme.hover : "transparent"
                            Behavior on color { ColorAnimation { duration: Theme.quick } }
                            border.width: activeFocus ? 2 : 0
                            border.color: Theme.accent
                            activeFocusOnTab: true
                            Accessible.role: Accessible.PageTab
                            Accessible.name: modelData.name
                            Accessible.onPressAction: window.open(modelData.key)
                            Keys.onReturnPressed: window.open(modelData.key)
                            Keys.onSpacePressed: window.open(modelData.key)
                            Text { id: label; anchors.centerIn: parent; text: one.modelData.name; color: Theme.text; font.pixelSize: 12; font.weight: one.on ? Font.DemiBold : Font.Normal }
                            MouseArea { id: press; anchors.fill: parent; hoverEnabled: true; onClicked: window.open(one.modelData.key) }
                        }
                    }
                }
            }
            Item { visible: !window.compact; width: 10; height: 1 }
            GlyphButton { visible: window.compact; glyph: "visibility"; label: qsTr("Calendars"); onClicked: drawer.open = true }
            GlyphButton { glyph: "search"; label: qsTr("Search"); onClicked: search.open = true }
            GlyphButton { visible: !window.compact; glyph: "settings"; label: qsTr("Preferences"); onClicked: preferences.open = true }
            GlyphButton { glyph: "add"; size: 21; tint: Theme.accent; label: qsTr("New event"); onClicked: window.create(window.day) }
        }
        Rectangle { // what has to be known or decided
            id: bar
            readonly property var one: window.troubles[0] ?? null
            property var last: ({ text: "", actions: [] })
            onOneChanged: if (one) last = one
            y: 40
            width: parent.width
            height: one ? inside.height + 16 : 0
            Behavior on height { NumberAnimation { duration: Theme.calm; easing.type: Easing.OutCubic } }
            clip: true
            radius: 12
            color: Qt.alpha(Theme.warning, 0.14)
            border.width: one ? 1 : 0
            border.color: Qt.alpha(Theme.warning, 0.35)
            Accessible.role: Accessible.AlertMessage
            Accessible.name: last.text
            Glyph { x: 12; y: 10; size: 18; name: "warning"; color: Theme.warning }
            Flow {
                id: inside
                x: 40
                y: 8
                width: parent.width - 80
                spacing: 8
                Text { width: Math.min(implicitWidth, inside.width); height: Math.max(implicitHeight, 24); verticalAlignment: Text.AlignVCenter; wrapMode: Text.Wrap; lineHeight: 1.12; text: bar.last.text + (window.troubles.length > 1 ? " " + qsTr("(and %n more)", "", window.troubles.length - 1) : ""); textFormat: Text.PlainText; color: Theme.text; font.pixelSize: 12 }
                Repeater { model: bar.last.actions; PillButton { required property var modelData; implicitHeight: 24; danger: modelData.danger === true; text: modelData.name; onClicked: modelData.act() } }
            }
            GlyphButton { visible: !!bar.last.close; anchors { right: parent.right; rightMargin: 6 } y: 5; glyph: "close"; label: qsTr("I saw it"); onClicked: bar.last.close() }
        }
        Item {
            id: holder
            anchors { fill: parent; topMargin: bar.y + bar.height + (bar.height > 0 ? 10 : 2) }
            clip: step.running
            Item {
                id: pages
                width: parent.width
                height: parent.height
                transform: Translate { id: slide; property int way: 1 }
                Loader { id: shownPage; anchors.fill: parent; sourceComponent: ({ month: monthPage, week: weekPage, day: dayPage, agenda: agendaPage })[window.view] ?? monthPage }
            }
            ParallelAnimation {
                id: step
                NumberAnimation { target: pages; property: "opacity"; from: 0.15; to: 1; duration: Theme.slow; easing.type: Easing.OutCubic }
                NumberAnimation { target: slide; property: "x"; from: 46 * slide.way; to: 0; duration: Theme.slow; easing.type: Easing.OutCubic }
            }
            ParallelAnimation {
                id: swap
                NumberAnimation { target: pages; property: "opacity"; from: 0.15; to: 1; duration: Theme.calm; easing.type: Easing.OutCubic }
                NumberAnimation { target: slide; property: "y"; from: 10; to: 0; duration: Theme.calm; easing.type: Easing.OutCubic }
            }
            Component { id: monthPage; Month { app: window } }
            Component { id: weekPage; Week { app: window; days: window.beside } }
            Component { id: dayPage; Week { app: window; days: 1 } }
            Component { id: agendaPage; Agenda { app: window } }
        }
    }
    Row { // the views, below
        visible: window.compact
        enabled: !window.sheetOpen
        anchors { bottom: parent.bottom; bottomMargin: 7; horizontalCenter: parent.horizontalCenter }
        height: 50
        spacing: 4
        Repeater {
            model: window.views
            Rectangle {
                id: narrow
                required property var modelData
                readonly property bool on: window.view === modelData.key
                width: Math.min(120, (window.width - 28) / 4)
                height: 50
                radius: 11
                color: on ? Qt.alpha(Theme.accent, Theme.dark ? 0.24 : 0.16) : "transparent"
                border.width: activeFocus ? 2 : 0
                border.color: Theme.accent
                activeFocusOnTab: window.compact
                Accessible.role: Accessible.PageTab
                Accessible.name: modelData.name
                Accessible.onPressAction: window.open(modelData.key)
                Keys.onReturnPressed: window.open(modelData.key)
                Keys.onSpacePressed: window.open(modelData.key)
                Glyph { anchors.horizontalCenter: parent.horizontalCenter; y: 7; size: 20; name: narrow.modelData.glyph; color: narrow.on ? Theme.accent : Theme.dim }
                Text { width: parent.width - 6; x: 3; y: 30; horizontalAlignment: Text.AlignHCenter; elide: Text.ElideRight; text: narrow.modelData.name; color: narrow.on ? Theme.text : Theme.dim; font.pixelSize: 11 }
                MouseArea { anchors.fill: parent; onClicked: window.open(narrow.modelData.key) }
            }
        }
    }
    WindowButtons { x: 18; y: 17.5; window: window }

    Item { // the calendars over a narrow window
        id: drawer
        property bool open: false
        property real shown: open ? 1 : 0
        Behavior on shown { NumberAnimation { duration: Theme.calm; easing.type: Easing.OutCubic } }
        anchors.fill: parent
        visible: shown > 0
        z: 5
        onOpenChanged: open ? drawer.forceActiveFocus() : window.rest()
        Keys.onEscapePressed: open = false
        Connections { target: window; function onCompactChanged() { drawer.open = false; } }
        MouseArea { anchors.fill: parent; hoverEnabled: true; onClicked: drawer.open = false; onWheel: {} }
        Rectangle { anchors.fill: parent; radius: window.filled ? 0 : 12; color: Theme.dark ? Qt.rgba(0, 0, 0, 0.5) : Qt.rgba(0, 0, 0, 0.24); opacity: drawer.shown }
        Rectangle {
            x: parent.width - width * drawer.shown - 8
            y: 8
            width: 252
            height: parent.height - 16
            radius: 16
            opacity: drawer.shown
            color: Theme.sheet
            border.color: Theme.line
            MouseArea { anchors.fill: parent }
            Loader { active: drawer.visible; anchors { fill: parent; margins: 12 } sourceComponent: Side { app: window } }
            GlyphButton { anchors { right: parent.right; bottom: parent.bottom; margins: 12 } glyph: "settings"; above: true; label: qsTr("Preferences"); onClicked: { drawer.open = false; preferences.open = true; } }
        }
    }
    Rectangle { // what is carried
        visible: !!window.carried
        z: 50
        x: Math.min(window.carriedAt.x + 8, window.width - width - 4)
        y: window.carriedAt.y - 12
        width: Math.min(200, its.implicitWidth + 34)
        height: 24
        radius: 12
        color: Theme.popup
        border.color: window.carried?.color ?? Theme.line
        opacity: window.spot ? 1 : 0.7
        Text { id: its; x: 14; width: parent.width - 24; anchors.verticalCenter: parent.verticalCenter; elide: Text.ElideRight; text: (window.spot?.minutes ?? -1) >= 0 ? window.mirror.clock(window.spot.minutes) + "  " + (window.carried?.title ?? "") : window.carried?.title ?? ""; textFormat: Text.PlainText; color: Theme.text; font.pixelSize: 11 }
    }
    Toast { id: note; z: 60; lift: window.compact ? 70 : 24 }
    EventSheet { id: event; app: window; z: 10 }
    TaskSheet { id: task; app: window; z: 10 }
    CalendarSheet { id: calendar; app: window; z: 10 }
    AccountSheet { id: account; app: window; z: 10 }
    GoogleSheet { id: google; app: window; z: 10 }
    ConflictSheet { id: conflict; app: window; z: 10 }
    PreferencesSheet { id: preferences; app: window; z: 10 }
    ImportSheet { id: files; app: window; z: 10 }
    SearchSheet { id: search; app: window; z: 10 }
    AskSheet { id: question; app: window }
    Picker { id: picker; onClosed: if (!drawer.open) window.rest() }

    Repeater { // the edges resize the window
        model: window.filled ? [] : [Qt.TopEdge, Qt.BottomEdge, Qt.LeftEdge, Qt.RightEdge, Qt.TopEdge | Qt.LeftEdge, Qt.TopEdge | Qt.RightEdge, Qt.BottomEdge | Qt.LeftEdge, Qt.BottomEdge | Qt.RightEdge]
        MouseArea {
            required property int modelData
            readonly property bool atLeft: modelData & Qt.LeftEdge
            readonly property bool atRight: modelData & Qt.RightEdge
            readonly property bool atTop: modelData & Qt.TopEdge
            readonly property bool atBottom: modelData & Qt.BottomEdge
            readonly property bool corner: (atLeft || atRight) && (atTop || atBottom)
            readonly property int thick: corner ? 10 : 5
            x: atRight ? window.width - thick : atLeft ? 0 : 10
            y: atBottom ? window.height - thick : atTop ? 0 : 10
            width: atLeft || atRight ? thick : window.width - 20
            height: atTop || atBottom ? thick : window.height - 20
            cursorShape: !corner ? (atLeft || atRight ? Qt.SizeHorCursor : Qt.SizeVerCursor) : atLeft === atTop ? Qt.SizeFDiagCursor : Qt.SizeBDiagCursor
            onPressed: window.startSystemResize(modelData)
        }
    }
}
