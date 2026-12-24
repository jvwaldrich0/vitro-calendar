// SPDX-License-Identifier: GPL-3.0-or-later
import QtQuick

// The name and the color of a calendar.
Sheet {
    id: sheet
    required property var app
    property var calendar: ({})
    property string color
    property bool busy: false
    Connections { target: sheet.app.mirror; function onFailed() { sheet.busy = false; } }
    readonly property bool named: calendar.kind !== "dav" // else its server names it
    title: calendar.id ? named ? qsTr("Calendar") : calendar.name : qsTr("New calendar")
    glyph: "calendar-month"
    tint: color || Theme.accent
    cardWidth: 380
    first: named ? name.input : null
    onDismissed: app.rest()
    onAccepted: save()
    function show(calendar) {
        sheet.calendar = calendar ?? {};
        name.text = sheet.calendar.name ?? "";
        color = sheet.calendar.color ?? Say.colors[(app.state.calendars ?? []).length % Say.colors.length];
        open = true;
    }
    function save() {
        if (busy)
            return;
        busy = true;
        app.mirror.tell("SaveCalendar", Object.assign({ name: name.text, color: color }, calendar.id ? { id: calendar.id } : {}), () => { open = busy = false; app.rest(); });
    }
    TextBox { id: name; visible: sheet.named; width: parent.width; hint: qsTr("Name") }
    Flow {
        width: parent.width
        spacing: 8
        Repeater {
            model: Say.colors.includes(sheet.color) || !sheet.color ? Say.colors : [sheet.color, ...Say.colors]
            Rectangle {
                id: dot
                required property string modelData
                readonly property bool on: modelData === sheet.color
                width: 32
                height: 32
                radius: 16
                antialiasing: true
                color: modelData
                border.width: activeFocus ? 3 : 0
                border.color: Theme.text
                activeFocusOnTab: true
                Accessible.role: Accessible.RadioButton
                Accessible.name: qsTr("Color %1").arg(modelData)
                Accessible.checked: on
                Accessible.onPressAction: sheet.color = modelData
                Keys.onSpacePressed: sheet.color = modelData
                Glyph { visible: dot.on; anchors.centerIn: parent; size: 18; name: "check"; color: "#ffffff" }
                MouseArea { anchors.fill: parent; onClicked: sheet.color = dot.modelData }
            }
        }
    }
    buttons: [
        PillButton { primary: true; text: sheet.calendar.id ? qsTr("Save") : qsTr("Create"); onClicked: sheet.save() },
        PillButton { text: qsTr("Cancel"); onClicked: sheet.dismiss() }
    ]
}
