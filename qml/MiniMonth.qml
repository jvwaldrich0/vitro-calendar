// SPDX-License-Identifier: GPL-3.0-or-later
import QtQuick

// A small month to choose a day.
Column {
    id: small
    required property var mirror
    property string day // the chosen one
    property string month: mirror.monthOf(day)
    readonly property string first: mirror.weekOf(month)
    readonly property real cell: width / 7
    signal picked(string day)
    onDayChanged: month = mirror.monthOf(day)
    Item {
        width: parent.width
        height: 28
        Text { x: 8; anchors.verticalCenter: parent.verticalCenter; text: small.mirror.write(small.month, "month"); color: Theme.text; font.pixelSize: 12; font.weight: Font.DemiBold }
        GlyphButton { anchors { right: parent.right; rightMargin: 26 } glyph: "chevron-left"; label: qsTr("Previous month"); onClicked: small.month = small.mirror.shift(small.month, 0, -1) }
        GlyphButton { anchors.right: parent.right; glyph: "chevron-right"; label: qsTr("Next month"); onClicked: small.month = small.mirror.shift(small.month, 0, 1) }
    }
    Grid {
        columns: 7
        Repeater {
            model: 7
            Text { required property int index; width: small.cell; height: 20; horizontalAlignment: Text.AlignHCenter; verticalAlignment: Text.AlignVCenter; text: small.mirror.write(small.mirror.shift(small.first, index), "narrow"); color: Theme.faint; font.pixelSize: 10 }
        }
        Repeater {
            model: 42
            Item {
                id: one
                required property int index
                readonly property string iso: small.mirror.shift(small.first, index)
                readonly property bool on: iso === small.day
                readonly property bool now: iso === small.mirror.today
                width: small.cell
                height: 25
                Accessible.role: Accessible.Button
                Accessible.name: small.mirror.write(iso, "long")
                Accessible.onPressAction: small.picked(iso)
                Rectangle { anchors.centerIn: parent; width: 24; height: 24; radius: 12; antialiasing: true; color: one.on ? Theme.accent : area.containsMouse ? Theme.hover : "transparent"; border.width: one.now && !one.on ? 1.5 : 0; border.color: Theme.accent }
                Text { anchors.centerIn: parent; text: small.mirror.number(one.iso); color: one.on ? "#ffffff" : one.iso.slice(0, 7) === small.month.slice(0, 7) ? Theme.text : Theme.faint; font.pixelSize: 11; font.features: ({ "tnum": 1 }) }
                MouseArea { id: area; anchors.fill: parent; hoverEnabled: true; onClicked: small.picked(one.iso) }
            }
        }
    }
}
