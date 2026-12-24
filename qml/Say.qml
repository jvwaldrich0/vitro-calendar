// SPDX-License-Identifier: GPL-3.0-or-later
pragma Singleton
import QtQuick

// What events, repetitions and reminders are called.
QtObject {
    property var mirror // set by the window
    readonly property var colors: ["#3b82f6", "#10a37f", "#e5484d", "#f59e0b", "#8b5cf6", "#ec4899", "#14b8a6", "#78716c"]

    function title(event) { return event.title || qsTr("Untitled"); }
    function hours(event) { // "9:30 – 10:00"
        if (event.allDay)
            return qsTr("All day");
        return event.task || event.start === event.end ? mirror.time(event.start) : mirror.time(event.start) + " – " + mirror.time(event.end);
    }
    function task(one) { // "9:30 · Home", "since 21/12 · Home"
        return [one.overdue ? qsTr("since %1").arg(mirror.write(one.date, "short")) : one.allDay ? qsTr("Task") : hours(one), one.listName].filter(t => t).join("  ·  ");
    }
    function when(event) {
        if (event.task && !event.date)
            return qsTr("Some day");
        const first = event.start.slice(0, 10), last = event.end.slice(0, 10);
        if (event.allDay)
            return first === last ? mirror.write(first, "long") : mirror.span(first, last);
        return first === last ? mirror.write(first, "long") + ", " + hours(event) : mirror.write(first, "short") + ", " + mirror.time(event.start) + " – " + mirror.write(last, "short") + ", " + mirror.time(event.end);
    }
    function days(list) { // 0 is Monday
        if (list.length === 7)
            return qsTr("every day");
        if (list.length === 5 && !list.includes(5) && !list.includes(6))
            return qsTr("Monday to Friday");
        return week().filter(day => list.includes(day)).map(day => dayName(day)).join(", ");
    }
    function week() { return [0, 1, 2, 3, 4, 5, 6].map(i => (mirror.weekStart - 1 + i) % 7); }
    function dayName(day, how) { return mirror.write(mirror.shift("2024-01-01", day), how ?? "weekday"); } // that was a Monday
    function nth(day) { // of the month, "third Friday"; in some languages the days of the weekend have another gender
        const which = Math.floor((mirror.number(day) - 1) / 7), end = mirror.weekday(day) > 5, name = dayName(mirror.weekday(day) - 1, "weekdayLong");
        return [end ? qsTr("first %1", "weekend") : qsTr("first %1"), end ? qsTr("second %1", "weekend") : qsTr("second %1"), end ? qsTr("third %1", "weekend") : qsTr("third %1"), end ? qsTr("fourth %1", "weekend") : qsTr("fourth %1"), ""][which]?.arg(name) ?? "";
    }
    function last(day) { return (mirror.weekday(day) > 5 ? qsTr("last %1", "weekend") : qsTr("last %1")).arg(dayName(mirror.weekday(day) - 1, "weekdayLong")); }
    function repeat(rule, start) {
        if (!rule || !Object.keys(rule).length)
            return qsTr("Doesn't repeat");
        if (rule.other)
            return qsTr("Repeats in its own way");
        const day = start.slice(0, 10), n = rule.interval ?? 1;
        let text = "";
        if (rule.freq === "daily")
            text = n > 1 ? qsTr("Every %n day(s)", "", n) : qsTr("Every day");
        else if (rule.freq === "weekly")
            text = (n > 1 ? qsTr("Every %n week(s)", "", n) : qsTr("Every week")) + ": " + days(rule.days?.length ? rule.days : [mirror.weekday(day) - 1]);
        else if (rule.freq === "monthly")
            text = (n > 1 ? qsTr("Every %n month(s)", "", n) : qsTr("Every month")) + ": " + monthly(rule.by, day);
        else
            text = (n > 1 ? qsTr("Every %n year(s)", "", n) : qsTr("Every year")) + (rule.by === "nth" || rule.by === "lastNth" ? ": " + monthly(rule.by, day) : "");
        if (rule.until)
            text += ", " + qsTr("until %1").arg(mirror.write(rule.until, "short"));
        else if (rule.count)
            text += ", " + qsTr("%n time(s)", "", rule.count);
        return text;
    }
    function monthly(by, day) { return by === "nth" ? nth(day) : by === "lastNth" ? last(day) : by === "last" ? qsTr("last day") : qsTr("day %1").arg(mirror.number(day)); }
    function reminder(minutes, allDay) {
        if (allDay) { // from midnight of its day
            const time = mirror.clock(-minutes), before = Math.ceil(minutes / 1440);
            return minutes <= 0 && minutes > -1440 ? qsTr("On the day, %1").arg(time) : minutes < 0 ? qsTr("%1 after it starts").arg(mirror.duration(-minutes)) : before === 1 ? qsTr("The day before, %1").arg(time) : qsTr("%n day(s) before, %1", "", before).arg(time);
        }
        return minutes === 0 ? qsTr("When it starts") : minutes < 0 ? qsTr("%1 after it starts").arg(mirror.duration(-minutes)) : qsTr("%1 before").arg(mirror.duration(minutes));
    }
    function answer(name) { return ({ accepted: qsTr("going"), declined: qsTr("not going"), tentative: qsTr("maybe") })[name] ?? ""; }
    function capital(text) { return text.charAt(0).toUpperCase() + text.slice(1); }
    function name(text) { return "“" + (text || qsTr("Untitled")) + "”"; }
    function notice(one) {
        return ({ recovered: one.day ? qsTr("The file with your calendars was damaged. This is the copy of %1: see if everything is there.").arg(mirror.write(one.day, "short")) : qsTr("The file with your calendars was damaged. Its second copy is in use, and nothing should be missing."),
            lost: qsTr("The file with your calendars was damaged, and there was no copy yet. It is still in the folder of Vitro Calendar."),
            back: qsTr("%1 was deleted here, but changed on the server after that. It is back.").arg(name(one.title)),
            kept: qsTr("%1 was deleted on the server, but changed here. It was kept, and goes back to the server.").arg(name(one.title)),
            refused: qsTr("The server didn't accept %1. %2").arg(name(one.title)).arg(one.problem ?? ""),
            revoke: qsTr("The Google account left this computer, but Google couldn't be told. You can take the permission back yourself, at myaccount.google.com/connections."),
            folder: qsTr("The calendar %1 isn't on the server any more. What it had was kept here.").arg(name(one.name)) })[one.kind] ?? "";
    }
}
