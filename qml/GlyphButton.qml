// SPDX-License-Identifier: GPL-3.0-or-later
import QtQuick

Item {
    id: button
    property string glyph
    property string label // what it does, for screen readers
    property bool active: false
    property bool spinning: false
    property bool above: false // where the label comes out
    property color tint: Theme.dim
    property real size: 17
    signal clicked
    opacity: enabled ? 1 : 0.35
    implicitWidth: 28
    implicitHeight: 28
    Accessible.role: Accessible.Button
    Accessible.name: label
    Accessible.onPressAction: clicked()
    activeFocusOnTab: true
    Keys.onSpacePressed: clicked()
    Keys.onReturnPressed: clicked()

    Rectangle {
        anchors.fill: parent
        radius: height / 2
        border.width: button.activeFocus ? 2 : 0
        border.color: Theme.accent
        color: button.active ? Qt.alpha(Theme.accent, 0.22) : area.containsMouse ? Theme.hover : "transparent"
        Behavior on color { ColorAnimation { duration: Theme.quick } }
    }
    Glyph {
        anchors.centerIn: parent
        name: button.glyph
        size: button.size
        scale: area.pressed ? 0.82 : 1
        Behavior on scale { NumberAnimation { duration: Theme.quick; easing.type: Easing.OutCubic } }
        Behavior on color { ColorAnimation { duration: Theme.quick } }
        color: button.active ? Theme.accent : area.containsMouse && button.tint === Theme.dim ? Theme.text : button.tint
        RotationAnimation on rotation {
            running: button.spinning
            loops: Animation.Infinite
            from: 0
            to: 360
            duration: 1100
            onStopped: button.children[1].rotation = 0
        }
    }
    MouseArea {
        id: area
        anchors.fill: parent
        hoverEnabled: true
        onClicked: { tip.hide(); button.clicked(); }
    }
    Tip { id: tip; shown: area.containsMouse; text: button.label; above: button.above }
}
