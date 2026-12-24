// SPDX-License-Identifier: GPL-3.0-or-later
import QtCore
import QtQuick
import QtQuick.Dialogs

// Calendars to a file, and from one.
Sheet {
    id: sheet
    required property var app
    property string path
    property string calendar
    property var inside: ({}) // see Service::Look
    property bool busy: false
    readonly property url documents: StandardPaths.writableLocation(StandardPaths.DocumentsLocation)
    readonly property var calendars: (app.state.calendars ?? []).filter(c => !c.readOnly && !c.gone)
    glyph: "download"
    dismissable: !busy
    title: qsTr("Import")
    subtitle: path.split("/").pop()
    onAccepted: bring(false)
    onDismissed: app.rest()

    function save(calendar) {
        const name = (app.state.calendars ?? []).find(c => c.id === calendar)?.name.replace(/[\/\\:*?"<>|\x00-\x1f]/g, "") || "vitro-calendar";
        out.active = true;
        out.item.calendar = calendar;
        out.item.selectedFile = documents + "/" + encodeURIComponent(name + "-" + app.mirror.today) + ".ics";
        out.item.open();
    }
    function load(calendar) { sheet.calendar = calendar || app.state.settings.calendar; from.active = true; from.item.open(); }
    function look(path) {
        sheet.path = path;
        busy = true;
        app.mirror.act("Look", [path, calendar], found => {
            busy = false;
            if (found.problem)
                return app.toast(found.problem, "error");
            inside = found;
            open = true;
        });
    }
    function bring(update) {
        if (busy)
            return;
        busy = true;
        app.mirror.act("Import", [path, calendar, update], out => {
            busy = open = false;
            app.rest();
            if (out.problem)
                return app.toast(out.problem, "error");
            const said = [qsTr("%n added", "", out.added), out.updated ? qsTr("%n updated", "", out.updated) : "", out.kept ? qsTr("%n already here", "", out.kept) : "", out.bad ? qsTr("%n not understood", "", out.bad) : ""].filter(t => t).join(", ");
            out.undo ? app.undoable(said, out.undo) : app.toast(said);
        });
    }
    Connections { target: sheet.app.mirror; function onFailed() { sheet.busy = false; } }
    Loader { // made when it is needed: the dialog of KDE takes a while
        id: out
        active: false
        sourceComponent: FileDialog { property string calendar; currentFolder: sheet.documents; title: qsTr("Export"); fileMode: FileDialog.SaveFile; defaultSuffix: "ics"; nameFilters: [qsTr("Calendars (*.ics)")]; onAccepted: sheet.app.mirror.act("Export", [sheet.app.mirror.local(selectedFile), calendar], count => sheet.app.toast(qsTr("Exported: %n event(s)", "", +count))) }
    }
    Loader {
        id: from
        active: false
        sourceComponent: FileDialog { currentFolder: sheet.documents; title: qsTr("Import"); nameFilters: [qsTr("Calendars (*.ics *.ical *.ifb *.icalendar)"), qsTr("All files (*)")]; onAccepted: sheet.look(sheet.app.mirror.local(selectedFile)) }
    }
    component Words: Text { width: parent.width; wrapMode: Text.Wrap; lineHeight: 1.12; textFormat: Text.PlainText; color: Theme.text; font.pixelSize: 13 }
    Words { text: [qsTr("%n new event(s)", "", sheet.inside.fresh ?? 0), sheet.inside.same ? qsTr("%n already here", "", sheet.inside.same) : "", sheet.inside.changed ? qsTr("%n here in another version", "", sheet.inside.changed) : ""].filter(t => t).join(", ") + "." }
    Text { text: qsTr("To the calendar"); color: Theme.dim; font.pixelSize: 12 }
    Flow {
        width: parent.width
        spacing: 6
        Repeater {
            model: sheet.calendars
            Chip { required property var modelData; enabled: !sheet.busy; glyph: "calendar-month"; text: modelData.name; tint: modelData.color; set: sheet.calendar === modelData.id; onClicked: { sheet.calendar = modelData.id; sheet.look(sheet.path); } }
        }
    }
    buttons: [
        PillButton { primary: true; enabled: !sheet.busy && (sheet.inside.fresh ?? 0) > 0; text: sheet.busy ? qsTr("Working…") : qsTr("Bring the new ones"); onClicked: sheet.bring(false) },
        PillButton { visible: (sheet.inside.changed ?? 0) > 0; enabled: !sheet.busy; text: qsTr("Also update the others"); onClicked: sheet.bring(true) },
        PillButton { enabled: !sheet.busy; text: qsTr("Cancel"); onClicked: sheet.dismiss() }
    ]
}
