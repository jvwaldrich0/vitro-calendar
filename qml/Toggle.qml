// SPDX-License-Identifier: GPL-3.0-or-later
import QtQuick

Rectangle {
    id: toggle
    property bool on: false
    property string label
    signal toggled(bool on)
    implicitWidth: 38
    implicitHeight: 22
    radius: 11
    opacity: enabled ? 1 : 0.45
    color: on ? Theme.accent : Theme.dark ? Qt.rgba(1, 1, 1, 0.16) : Qt.rgba(0, 0, 0, 0.16)
    border.width: activeFocus ? 2 : 0
    border.color: Theme.text
    activeFocusOnTab: true
    Behavior on color { ColorAnimation { duration: Theme.quick } }
    Accessible.role: Accessible.CheckBox
    Accessible.name: label
    Accessible.checked: on
    Accessible.onPressAction: toggled(!on)
    Keys.onSpacePressed: toggled(!on)
    Rectangle {
        x: toggle.on ? parent.width - width - 2 : 2
        y: 2
        width: 18
        height: 18
        radius: 9
        color: "#ffffff"
        Behavior on x { NumberAnimation { duration: Theme.quick; easing.type: Easing.OutCubic } }
    }
    MouseArea { anchors.fill: parent; anchors.margins: -4; onClicked: toggle.toggled(!toggle.on) }
}
