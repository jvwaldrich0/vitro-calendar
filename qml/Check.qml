// SPDX-License-Identifier: GPL-3.0-or-later
import QtQuick

// The circle that completes a task, in the color of its list.
Item {
    id: check
    property bool done: false
    property color tint: Theme.dim
    property string label
    signal toggled
    implicitWidth: 16
    implicitHeight: 16
    Accessible.role: Accessible.CheckBox
    Accessible.name: label
    Accessible.checked: done
    Accessible.onPressAction: toggled()
    Rectangle {
        anchors.fill: parent
        radius: width / 2
        antialiasing: true
        color: check.done ? check.tint : area.containsMouse ? Qt.alpha(check.tint, 0.3) : "transparent"
        border.width: 1.6
        border.color: check.tint
        Behavior on color { ColorAnimation { duration: Theme.quick } }
    }
    Glyph { anchors.centerIn: parent; visible: check.done || area.containsMouse; name: "check"; size: parent.width - 3; color: check.done ? "#ffffff" : check.tint }
    MouseArea { id: area; anchors { fill: parent; margins: -4 } hoverEnabled: true; onClicked: check.toggled() }
}
