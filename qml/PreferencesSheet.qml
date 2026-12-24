// SPDX-License-Identifier: GPL-3.0-or-later
import QtQuick

Sheet {
    id: sheet
    required property var app
    readonly property var settings: app.state.settings ?? ({ remind: 10 })
    glyph: "settings"
    light: true
    title: qsTr("Preferences")
    subtitle: "Vitro Calendar " + Qt.application.version
    onAccepted: open = false
    onDismissed: app.rest()
    component Words: Text { width: parent.width; wrapMode: Text.Wrap; lineHeight: 1.12; color: Theme.dim; font.pixelSize: 12 }
    component Group: Rectangle {
        default property alias content: inside.data
        width: parent.width
        height: inside.height + 24
        radius: 14
        color: Theme.row
        border.color: Theme.edge
        Column { id: inside; x: 14; y: 12; width: parent.width - 28; spacing: 8 }
    }
    Group {
        Text { text: qsTr("Remind me of new events"); color: Theme.text; font.pixelSize: 13 }
        Flow {
            width: parent.width
            spacing: 6
            Repeater {
                model: [-1, 0, 5, 10, 15, 30, 60]
                Chip { required property int modelData; text: modelData < 0 ? qsTr("Don't") : Say.reminder(modelData, false); tint: Theme.accent; set: sheet.settings.remind === modelData; onClicked: sheet.app.mirror.tell("SetSettings", { remind: modelData }) }
            }
        }
    }
    Group {
        Text { text: qsTr("New events go to"); color: Theme.text; font.pixelSize: 13 }
        Flow {
            width: parent.width
            spacing: 6
            Repeater {
                model: (sheet.app.state.calendars ?? []).filter(c => !c.readOnly && !c.gone)
                Chip { required property var modelData; glyph: "calendar-month"; text: modelData.name; tint: modelData.color; set: sheet.settings.calendar === modelData.id; onClicked: sheet.app.mirror.tell("SetSettings", { calendar: modelData.id }) }
            }
        }
    }
    Group {
        Words { text: qsTr("A service of the system keeps your calendars on this computer, reminds you with or without this window, and makes a copy each day.") }
        Flow {
            width: parent.width
            spacing: 8
            PillButton { glyph: "upload"; text: qsTr("Export"); onClicked: { sheet.open = false; sheet.app.saveFile(""); } }
            PillButton { glyph: "download"; text: qsTr("Import"); onClicked: { sheet.open = false; sheet.app.loadFile(""); } }
        }
    }
    buttons: PillButton { primary: true; text: qsTr("Done"); onClicked: sheet.dismiss() }
}
