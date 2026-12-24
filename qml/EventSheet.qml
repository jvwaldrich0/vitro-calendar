// SPDX-License-Identifier: GPL-3.0-or-later
import QtQuick

// An event: a new one, one to change, or one that can only be read.
Sheet {
    id: sheet
    required property var app
    readonly property var mirror: app.mirror
    property var event: ({}) // as it is kept; without id it is a new one
    readonly property bool fresh: !event.id
    readonly property bool fixed: !!event.readOnly
    property bool allDay
    property string from // days
    property string to
    property string zone // empty: the one of here
    property string calendar
    property var repeat: ({})
    property var reminders: []
    property bool custom: false // the repetition in detail
    property string problem
    readonly property string start: allDay ? from : from + "T" + (mirror.readTime(fromTime.text) || "00:00")
    readonly property string end: allDay ? to : to + "T" + (mirror.readTime(toTime.text) || "00:00")
    readonly property var calendars: (app.state.calendars ?? []).filter(c => (!c.readOnly && !c.gone) || c.id === event.calendar)
    readonly property var folder: (app.state.calendars ?? []).find(c => c.id === calendar) ?? ({})
    cardWidth: 520
    dismissable: !popup.open && !choice.open
    title: fresh ? qsTr("New event") : fixed ? Say.title(event) : qsTr("Event")
    subtitle: fixed ? Say.when(event) : ""
    glyph: fixed ? "event" : ""
    tint: folder.color ?? Theme.accent
    first: fixed ? null : title_.input
    onDismissed: app.rest()
    onAccepted: fixed ? dismiss() : save()

    function show(event) {
        sheet.event = event;
        const own = !!event.zone && !event.floating && mirror.known(event.zone) && !mirror.sameZone(event.zone, event.start);
        zone = own ? event.zone : "";
        const a = own ? event.zoneStart : event.start, b = own ? event.zoneEnd : event.end;
        allDay = event.allDay;
        from = a.slice(0, 10);
        to = b.slice(0, 10);
        fromTime.text = allDay ? mirror.clock(540) : mirror.time(a);
        toTime.text = allDay ? mirror.clock(600) : mirror.time(b);
        title_.text = event.title ?? "";
        place.text = event.place ?? "";
        notes.text = event.notes ?? "";
        calendar = event.calendar;
        repeat = event.repeat ?? {};
        reminders = event.reminders ?? [];
        custom = false;
        problem = "";
        was = kept();
        open = true;
    }
    property var was: ({})
    function kept() { return { start: start, end: end, allDay: allDay, zone: zone, title: title_.text, place: place.text, notes: notes.text, calendar: calendar, repeat: JSON.stringify(repeat), reminders: JSON.stringify(reminders) }; }
    readonly property bool wrong: !fixed && open && ((!allDay && (!mirror.readTime(fromTime.text) || !mirror.readTime(toTime.text))) || end < start)

    function setFrom(day) { // the end goes along
        const long = mirror.apart(from, to);
        from = day;
        to = mirror.shift(day, long);
    }
    property string lastTime
    function movedTime() { // the end keeps its distance
        const now = mirror.readTime(fromTime.text), before = mirror.readTime(lastTime);
        if (!now || !before || !mirror.readTime(toTime.text))
            return;
        const long = mirror.between(from + "T" + before, end), then = mirror.later(from + "T" + now, long);
        if (long < 0)
            return;
        to = then.slice(0, 10);
        toTime.text = mirror.time(then);
        lastTime = fromTime.text;
    }
    function setAllDay(on) {
        allDay = on;
        const usual = app.state.settings.remind;
        if (JSON.stringify(reminders) === JSON.stringify(fresh ? event.reminders : null) || !reminders.length)
            reminders = fresh && usual >= 0 ? [on ? 900 : usual] : reminders;
    }
    function save() {
        if (fromTime.input.activeFocus)
            movedTime();
        if (wrong) {
            problem = end < start ? qsTr("It ends before it starts.") : qsTr("The time isn't right.");
            return;
        }
        const now = kept(), out = {};
        if (fresh || ["start", "end", "allDay", "zone"].some(k => now[k] !== was[k]))
            // nobody changed the zone: the one that it has. An unknown one is the same moment here.
            Object.assign(out, { start: start, end: end, allDay: allDay, zone: zone || (zone === was.zone && mirror.known(event.zone ?? "") && !event.floating ? event.zone : "") });
        for (const key of ["title", "place", "notes", "calendar"])
            if (fresh || now[key] !== was[key])
                out[key] = now[key];
        if (fresh ? now.repeat !== "{}" : now.repeat !== was.repeat)
            out.repeat = Object.assign({ weekStart: mirror.weekStart - 1 }, repeat);
        if (Object.keys(repeat).length === 0 && out.repeat)
            out.repeat = {};
        if (fresh || now.reminders !== was.reminders)
            out.reminders = reminders;
        if (!Object.keys(out).length)
            return dismiss();
        if (fresh)
            app.write(out, null, () => { open = false; app.rest(); });
        else
            app.write(Object.assign({ id: event.id, key: event.key }, out), event, () => { open = false; app.rest(); });
    }
    function chooseRepeat(at) {
        const day = from, last = mirror.number(mirror.shift(day, 1)) === 1, nth = Math.floor((mirror.number(day) - 1) / 7), end = mirror.shift(mirror.monthOf(day), -1, 1);
        const all = [{}, { freq: "daily" }, { freq: "weekly", days: [mirror.weekday(day) - 1] }];
        if (mirror.weekday(day) < 6)
            all.push({ freq: "weekly", days: [0, 1, 2, 3, 4] });
        all.push({ freq: "monthly", by: "day" });
        if (last)
            all.push({ freq: "monthly", by: "last" });
        if (nth < 4)
            all.push({ freq: "monthly", by: "nth" });
        if (mirror.apart(day, end) < 7)
            all.push({ freq: "monthly", by: "lastNth" });
        all.push({ freq: "yearly" });
        const items = all.map(rule => ({ name: Say.repeat(rule, day), rule: rule }));
        items.push({ name: qsTr("Another…"), line: true });
        choice.show(items, -1, i => {
            custom = i === all.length;
            if (!custom)
                repeat = all[i];
            else if (!repeat.freq)
                repeat = { freq: "weekly", interval: 2, days: [mirror.weekday(day) - 1] };
        }, at);
    }
    function setRule(changes) { repeat = Object.assign({}, repeat, changes); }
    function addReminder(at) {
        const all = (allDay ? [-540, 900, 360, 2340, 9540] : [0, 5, 10, 15, 30, 60, 120, 1440, 2880, 10080]).filter(m => !reminders.includes(m));
        choice.show(all.map(m => ({ name: Say.reminder(m, allDay) })), -1, i => { reminders = [...reminders, all[i]].sort((a, b) => a - b); }, at);
    }
    component Words: Text { width: parent.width; wrapMode: Text.Wrap; lineHeight: 1.12; textFormat: Text.PlainText; color: Theme.dim; font.pixelSize: 12 }
    component Line: Row { // something to read, with its sign
        id: line
        property string glyph
        property string text
        visible: text !== ""
        width: parent.width
        spacing: 10
        Glyph { y: 1; size: 16; name: line.glyph; color: Theme.dim }
        TextEdit { width: line.width - 26; wrapMode: TextEdit.Wrap; readOnly: true; selectByMouse: true; text: line.text; textFormat: TextEdit.PlainText; color: Theme.text; selectionColor: Qt.alpha(Theme.accent, 0.5); font.pixelSize: 13; Accessible.name: line.text }
    }
    component Day: TextBox { // a date to type or to choose
        id: box
        property string day
        signal chosen(string day)
        onDayChanged: text = sheet.mirror.write(day, "short")
        room: 24
        function read() {
            const found = sheet.mirror.readDay(text, day);
            if (found && found !== day)
                chosen(found);
            text = sheet.mirror.write(day, "short");
        }
        input.onEditingFinished: read()
        GlyphButton { anchors { right: parent.right; rightMargin: 5; verticalCenter: parent.verticalCenter } activeFocusOnTab: false; glyph: "calendar-month"; label: qsTr("Choose the day"); onClicked: popup.show(box.day, mapToItem(sheet, -200, 30), day => box.chosen(day)) }
    }

    Rectangle { // what is the matter with it
        visible: words_.text !== ""
        width: parent.width
        height: words_.height + 18
        radius: 12
        color: Qt.alpha(Theme.warning, 0.14)
        Words { id: words_; x: 12; y: 9; width: parent.width - 24; color: Theme.text
            text: sheet.problem || (sheet.event.refused ? qsTr("The server didn't accept %1. %2").arg(Say.name(sheet.event.title)).arg(sheet.event.refused) : sheet.event.conflict ? qsTr("It was also changed on the server. Choose which one stays.") : sheet.event.zoneLost ? qsTr("The time zone of this event isn't known. It is shown at the hour that is written in it.") : "")
        }
    }
    PillButton { visible: !!sheet.event.link; primary: true; glyph: "videocam"; text: qsTr("Join the meeting"); onClicked: sheet.mirror.visit(sheet.event.link) }

    // ---- to read
    Column {
        visible: sheet.fixed
        width: parent.width
        spacing: 9
        Line { glyph: "public"; text: sheet.event.zone && !sheet.event.floating && sheet.mirror.known(sheet.event.zone) && !sheet.mirror.sameZone(sheet.event.zone, sheet.event.start) ? sheet.mirror.time(sheet.event.zoneStart) + " – " + sheet.mirror.time(sheet.event.zoneEnd) + ", " + sheet.mirror.zoneName(sheet.event.zone) : "" }
        Line { glyph: "repeat"; text: sheet.event.repeats ? Say.repeat(sheet.event.repeat, sheet.event.start) : "" }
        Line { glyph: "location-on"; text: sheet.event.place ?? "" }
        Line { glyph: "notifications"; text: (sheet.event.reminders ?? []).map(m => Say.reminder(m, sheet.event.allDay)).join(", ") }
        Line { glyph: "calendar-month"; text: sheet.folder.name ?? "" }
        Line { glyph: "subject"; text: (sheet.event.notes ?? "").slice(0, 20000) }
        Line { glyph: "lock"; text: sheet.event.why === "invitation" ? qsTr("An invitation. Changing it or answering it would write to the other people, so that is for the site of your calendar.") : sheet.event.why ? qsTr("This calendar can only be read.") : "" }
    }

    // ---- to write
    TextBox { id: title_; visible: !sheet.fixed; width: parent.width; hint: qsTr("Title"); input.font.pixelSize: 15 }
    Flow {
        id: times
        visible: !sheet.fixed
        width: parent.width
        spacing: 8
        readonly property bool wide: width > 471
        readonly property real day: wide ? (width - 16) * 0.38 : width * 0.62 - 8
        Row {
            spacing: 8
            Day { width: times.wide ? (sheet.allDay ? 150 : 128) : sheet.allDay ? times.width / 2 - 4 : times.width - 96; day: sheet.from; hint: qsTr("Start"); onChosen: day => sheet.setFrom(day) }
            TextBox { id: fromTime; visible: !sheet.allDay; width: 88; hint: qsTr("Start"); input.onActiveFocusChanged: if (input.activeFocus) sheet.lastTime = text; else { sheet.movedTime(); const t = sheet.mirror.readTime(text); if (t) text = sheet.mirror.time("2000-01-01T" + t); } }
        }
        Text { visible: times.wide; height: 40; verticalAlignment: Text.AlignVCenter; text: "–"; color: Theme.dim }
        Row {
            spacing: 8
            TextBox { id: toTime; visible: !sheet.allDay && times.wide; width: 88; hint: qsTr("End"); input.onActiveFocusChanged: if (!input.activeFocus) { const t = sheet.mirror.readTime(text); if (t) text = sheet.mirror.time("2000-01-01T" + t); } onAccepted: sheet.save() }
            Day { width: times.wide ? (sheet.allDay ? 150 : 128) : sheet.allDay ? times.width / 2 - 4 : times.width - 96; day: sheet.to; hint: qsTr("End"); onChosen: day => sheet.to = day }
            TextBox { visible: !sheet.allDay && !times.wide; width: 88; hint: qsTr("End"); text: toTime.text; onEdited: toTime.text = text }
        }
    }
    Flow {
        visible: !sheet.fixed
        width: parent.width
        spacing: 6
        Chip { enter: false; glyph: sheet.allDay ? "check" : "today"; text: qsTr("All day"); set: sheet.allDay; tint: Theme.accent; Accessible.checked: set; onClicked: sheet.setAllDay(!sheet.allDay) }
        Chip {
            enter: false
            visible: !sheet.allDay
            glyph: "public"
            text: sheet.zone ? sheet.mirror.zoneName(sheet.zone) : qsTr("Time of here")
            set: sheet.zone !== ""
            tint: Theme.accent
            onClicked: {
                const all = [{ name: qsTr("Time of here"), symbol: sheet.mirror.zoneName(sheet.app.state.zone ?? ""), zone: "" }, ...sheet.mirror.zones()];
                choice.show(all, all.findIndex(z => z.zone === sheet.zone), i => sheet.zone = all[i].zone);
            }
        }
        Chip { enter: false; visible: !sheet.event.exception; glyph: "repeat"; text: Say.repeat(sheet.repeat, sheet.from); set: Object.keys(sheet.repeat).length > 0; tint: Theme.accent; onClicked: sheet.chooseRepeat(mapToItem(sheet, 0, 30)) }
        Chip { enter: false; glyph: "calendar-month"; text: sheet.folder.name ?? ""; set: true; tint: sheet.folder.color ?? Theme.accent; onClicked: choice.show(sheet.calendars.map(c => ({ name: c.name, color: c.color, symbol: (sheet.app.state.accounts ?? []).find(a => a.id === c.account)?.name ?? "" })), sheet.calendars.findIndex(c => c.id === sheet.calendar), i => sheet.calendar = sheet.calendars[i].id, mapToItem(sheet, 0, 30)) }
    }
    Words { visible: text !== ""; text: !sheet.fixed && sheet.zone && !sheet.allDay && !sheet.wrong ? qsTr("Here: %1").arg(sheet.mirror.elsewhere(sheet.start, sheet.zone)) : "" }
    Rectangle { // a repetition in detail
        visible: sheet.custom && !sheet.fixed
        width: parent.width
        height: detail.height + 20
        radius: 14
        color: Theme.row
        border.color: Theme.edge
        Column {
            id: detail
            x: 12
            y: 10
            width: parent.width - 24
            spacing: 8
            Flow {
                width: parent.width
                spacing: 6
                TextBox { id: every; width: 92; height: 32; numeric: true; label: qsTr("Every"); text: sheet.repeat.interval ?? 1; onEdited: if (+text > 0) sheet.setRule({ interval: Math.min(999, +text) }) }
                Repeater {
                    model: [{ freq: "daily", name: qsTr("days") }, { freq: "weekly", name: qsTr("weeks") }, { freq: "monthly", name: qsTr("months") }, { freq: "yearly", name: qsTr("years") }]
                    Chip { required property var modelData; enter: false; height: 32; radius: 16; text: modelData.name; set: sheet.repeat.freq === modelData.freq; tint: Theme.accent; onClicked: sheet.repeat = Object.assign({ freq: modelData.freq, interval: sheet.repeat.interval ?? 1 }, sheet.repeat.until ? { until: sheet.repeat.until } : {}, sheet.repeat.count ? { count: sheet.repeat.count } : {}, modelData.freq === "weekly" ? { days: [sheet.mirror.weekday(sheet.from) - 1] } : {}, modelData.freq === "monthly" ? { by: "day" } : {}) }
                }
            }
            Flow {
                visible: sheet.repeat.freq === "weekly"
                width: parent.width
                spacing: 5
                Repeater {
                    model: Say.week()
                    Chip {
                        required property int modelData
                        readonly property bool own: modelData === sheet.mirror.weekday(sheet.from) - 1 // of the event itself
                        enter: false
                        text: Say.dayName(modelData)
                        set: own || (sheet.repeat.days ?? []).includes(modelData)
                        tint: Theme.accent
                        onClicked: if (!own) sheet.setRule({ days: set ? sheet.repeat.days.filter(d => d !== modelData) : [...(sheet.repeat.days ?? []), modelData].sort() })
                    }
                }
            }
            Flow {
                visible: sheet.repeat.freq === "monthly"
                width: parent.width
                spacing: 5
                Repeater {
                    model: ["day", "last", "nth", "lastNth"].filter(by => by === "day" || (by === "last" ? sheet.mirror.number(sheet.mirror.shift(sheet.from, 1)) === 1 : by === "nth" ? sheet.mirror.number(sheet.from) < 29 : sheet.mirror.apart(sheet.from, sheet.mirror.shift(sheet.mirror.monthOf(sheet.from), -1, 1)) < 7))
                    Chip { required property string modelData; enter: false; text: Say.capital(Say.monthly(modelData, sheet.from)); set: (sheet.repeat.by ?? "day") === modelData; tint: Theme.accent; onClicked: sheet.setRule({ by: modelData }) }
                }
            }
            Flow {
                width: parent.width
                spacing: 6
                Chip { enter: false; height: 32; radius: 16; text: qsTr("For ever"); set: !sheet.repeat.until && !sheet.repeat.count; tint: Theme.accent; onClicked: { const rule = Object.assign({}, sheet.repeat); delete rule.until; delete rule.count; sheet.repeat = rule; } }
                Chip { enter: false; height: 32; radius: 16; text: sheet.repeat.until ? qsTr("Until %1").arg(sheet.mirror.write(sheet.repeat.until, "short")) : qsTr("Until a day"); set: !!sheet.repeat.until; tint: Theme.accent; onClicked: popup.show(sheet.repeat.until ?? sheet.mirror.shift(sheet.from, 0, 3), mapToItem(sheet, 0, 34), day => sheet.setRule({ until: day, count: 0 })) }
                TextBox { width: 118; height: 32; numeric: true; unit: qsTr("times"); text: sheet.repeat.count || ""; hint: "10"; onEdited: if (+text > 0) { const rule = Object.assign({}, sheet.repeat, { count: Math.min(+text, 99999) }); delete rule.until; sheet.repeat = rule; } }
            }
        }
    }
    Flow {
        visible: !sheet.fixed
        width: parent.width
        spacing: 6
        Repeater {
            model: sheet.reminders
            Chip { required property int modelData; enter: false; glyph: "notifications"; text: Say.reminder(modelData, sheet.allDay) + "  ✕"; Accessible.name: qsTr("Take away: %1").arg(Say.reminder(modelData, sheet.allDay)); set: true; tint: Theme.accent; onClicked: sheet.reminders = sheet.reminders.filter(m => m !== modelData) }
        }
        Chip { enter: false; visible: sheet.reminders.length < 5; glyph: "notifications"; text: qsTr("Remind me"); onClicked: sheet.addReminder(mapToItem(sheet, 0, 30)) }
        Text { visible: (sheet.event.otherReminders ?? 0) > 0; height: 28; verticalAlignment: Text.AlignVCenter; text: qsTr("and %n of another program", "", sheet.event.otherReminders ?? 0); color: Theme.dim; font.pixelSize: 11 }
    }
    TextBox { id: place; visible: !sheet.fixed; width: parent.width; hint: qsTr("Place") }
    TextArea { id: notes; visible: !sheet.fixed; width: parent.width; hint: qsTr("Notes"); enterSends: false; radius: 12; most: 160; least: 64 }
    Column { // who else
        visible: (sheet.event.people ?? []).length > 0
        width: parent.width
        spacing: 3
        Words { text: qsTr("%n person(s)", "", (sheet.event.people ?? []).length) + (sheet.event.organizer ? ", " + qsTr("invited by %1").arg(sheet.event.organizer.name || sheet.event.organizer.mail) : "") }
        Repeater {
            model: (sheet.event.people ?? []).slice(0, 30)
            Item {
                id: who
                required property var modelData
                width: parent.width
                height: 22
                Glyph { anchors.verticalCenter: parent.verticalCenter; size: 14; name: who.modelData.answer === "accepted" ? "check-circle" : who.modelData.answer === "declined" ? "close" : "person"; color: who.modelData.answer === "accepted" ? Theme.good : Theme.dim }
                Text { x: 22; anchors.verticalCenter: parent.verticalCenter; width: parent.width - 110; elide: Text.ElideRight; text: who.modelData.name || who.modelData.mail; textFormat: Text.PlainText; color: Theme.text; font.pixelSize: 12 }
                Text { anchors { right: parent.right; verticalCenter: parent.verticalCenter } text: Say.answer(who.modelData.answer); color: Theme.dim; font.pixelSize: 11 }
            }
        }
    }
    buttons: [
        PillButton { visible: !sheet.fixed; primary: true; text: sheet.fresh ? qsTr("Create") : qsTr("Save"); onClicked: sheet.save() },
        PillButton { visible: sheet.fixed; primary: true; text: qsTr("Done"); onClicked: sheet.dismiss() },
        PillButton { visible: !sheet.fixed; text: qsTr("Cancel"); onClicked: sheet.dismiss() },
        PillButton { visible: !!sheet.event.conflict; glyph: "merge"; text: qsTr("Compare"); onClicked: { sheet.open = false; sheet.app.compare(sheet.event.id); } },
        PillButton { visible: !sheet.fresh && !sheet.fixed; danger: true; glyph: "delete"; text: qsTr("Delete"); onClicked: sheet.app.remove(sheet.event, () => { sheet.open = false; sheet.app.rest(); }) }
    ]
    DatePopup { id: popup; parent: sheet; mirror: sheet.mirror; onClosed: title_.input.forceActiveFocus() }
    Picker { id: choice; parent: sheet; onClosed: title_.input.forceActiveFocus() }
}
