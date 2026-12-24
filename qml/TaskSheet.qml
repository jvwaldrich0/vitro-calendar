// SPDX-License-Identifier: GPL-3.0-or-later
import QtQuick

// A task of Vitro Tasks: what a calendar needs of it. The rest is there.
Sheet {
    id: sheet
    required property var app
    readonly property var mirror: app.mirror
    readonly property var tasks: mirror.tasks
    property var task: ({}) // as in Tasks::dated(); without task it is a new one
    readonly property bool fresh: !task.task
    property string day // empty: some day
    property string list
    property string problem
    readonly property var its: tasks.lists.find(l => l.id === list) ?? tasks.lists[0] ?? ({})
    property var was: ({})
    cardWidth: 460
    dismissable: !popup.open && !choice.open
    title: fresh ? qsTr("New task") : qsTr("Task")
    first: title_.input
    onDismissed: app.rest()
    onAccepted: save()

    function show(task) {
        sheet.task = task;
        title_.text = task.title ?? "";
        day = task.date ?? "";
        time.text = task.time ? mirror.time("2000-01-01T" + task.time) : "";
        list = task.list || "inbox";
        problem = "";
        was = kept();
        open = true;
    }
    function kept() { return { text: title_.text.trim(), date: day, time: day && time.text.trim() ? mirror.readTime(time.text) : "", project: list }; }
    function save() {
        const now = kept(), out = {};
        if (!now.text)
            return problem = qsTr("A task needs a title.");
        if (day && time.text.trim() && !now.time)
            return problem = qsTr("The time isn't right.");
        for (const key in now)
            if (fresh || now[key] !== was[key])
                out[key] = now[key];
        if (!Object.keys(out).length)
            return dismiss();
        const then = wrong => {
            if (wrong)
                return problem = wrong;
            open = false;
            app.rest();
            app.undoable(fresh ? qsTr("Created") : qsTr("Saved"), app.ofTasks);
        };
        fresh ? tasks.create(out, then) : tasks.edit(task.task, out, then);
    }
    Rectangle {
        visible: sheet.problem !== ""
        width: parent.width
        height: words.height + 18
        radius: 12
        color: Qt.alpha(Theme.warning, 0.14)
        Text { id: words; x: 12; y: 9; width: parent.width - 24; wrapMode: Text.Wrap; textFormat: Text.PlainText; text: sheet.problem; color: Theme.text; font.pixelSize: 12 }
    }
    Kind { visible: sheet.fresh; task: true; onOther: { sheet.open = false; sheet.app.create(sheet.day || sheet.mirror.today, undefined, undefined, title_.text); } }
    TextBox { id: title_; width: parent.width; hint: qsTr("What has to be done?"); input.font.pixelSize: 15 }
    Row {
        width: parent.width
        spacing: 8
        DayBox { width: 150; mirror: sheet.mirror; popup: popup; place: sheet; day: sheet.day; hint: qsTr("Some day"); onChosen: day => sheet.day = day }
        TextBox { id: time; visible: sheet.day !== ""; width: 96; hint: qsTr("Time"); input.onActiveFocusChanged: if (!input.activeFocus) { const t = sheet.mirror.readTime(text); if (t) text = sheet.mirror.time("2000-01-01T" + t); } }
        GlyphButton { visible: sheet.day !== ""; anchors.verticalCenter: parent.verticalCenter; glyph: "close"; label: qsTr("Without a day"); onClicked: { sheet.day = ""; time.text = ""; } }
    }
    Flow {
        width: parent.width
        spacing: 6
        Chip { enter: false; glyph: "checklist"; text: sheet.its.name ?? ""; set: true; tint: sheet.its.color ?? Theme.accent; onClicked: choice.show(sheet.tasks.lists, sheet.tasks.lists.findIndex(l => l.id === sheet.list), i => sheet.list = sheet.tasks.lists[i].id, mapToItem(sheet, 0, 30)) }
    }
    Text { visible: sheet.task.repeats === true; width: parent.width; wrapMode: Text.Wrap; text: qsTr("It repeats: %1. Its next day comes when this one is done.").arg(sheet.task.repeat ?? ""); textFormat: Text.PlainText; color: Theme.dim; font.pixelSize: 12 }
    buttons: [
        PillButton { primary: true; text: sheet.fresh ? qsTr("Create") : qsTr("Save"); onClicked: sheet.save() },
        PillButton { visible: sheet.fresh; text: qsTr("Cancel"); onClicked: sheet.dismiss() },
        PillButton { visible: !sheet.fresh; glyph: "open-in-new"; text: qsTr("Open in Vitro Tasks"); onClicked: { sheet.tasks.open(sheet.task.task); sheet.dismiss(); } },
        PillButton { visible: !sheet.fresh; danger: true; glyph: "delete"; text: qsTr("Delete"); onClicked: { sheet.open = false; sheet.app.remove(sheet.task); sheet.app.rest(); } }
    ]
    DatePopup { id: popup; parent: sheet; mirror: sheet.mirror; onClosed: title_.input.forceActiveFocus() }
    Picker { id: choice; parent: sheet; onClosed: title_.input.forceActiveFocus() }
}
