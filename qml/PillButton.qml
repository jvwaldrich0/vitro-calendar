// SPDX-License-Identifier: GPL-3.0-or-later
import QtQuick

Rectangle {
    id: button
    property string text
    property string glyph
    property bool primary: false
    property bool danger: false
    signal clicked
    readonly property color tint: danger ? Theme.danger : Theme.accent
    implicitWidth: row.width + 28
    implicitHeight: 32
    radius: height / 2
    opacity: enabled ? 1 : 0.4
    color: primary ? (area.pressed ? Qt.darker(tint, 1.15) : area.containsMouse ? Qt.lighter(tint, 1.08) : tint) : area.pressed ? Theme.line : area.containsMouse ? Theme.hover : Theme.action
    Behavior on color { ColorAnimation { duration: Theme.quick } }
    Behavior on opacity { NumberAnimation { duration: Theme.quick } }
    scale: area.pressed ? 0.96 : 1
    Behavior on scale { NumberAnimation { duration: Theme.quick; easing.type: Easing.OutCubic } }
    activeFocusOnTab: true
    border.width: activeFocus ? 2 : 0
    border.color: primary ? Theme.text : Theme.accent
    Accessible.role: Accessible.Button
    Accessible.name: text
    Accessible.onPressAction: if (enabled) clicked()
    Keys.onSpacePressed: clicked()
    Keys.onReturnPressed: clicked()
    Keys.onEnterPressed: clicked()

    Row {
        id: row
        anchors.centerIn: parent
        spacing: 6
        Glyph {
            visible: button.glyph !== ""
            anchors.verticalCenter: parent.verticalCenter
            name: button.glyph
            size: 16
            color: label.color
        }
        Text {
            id: label
            anchors.verticalCenter: parent.verticalCenter
            text: button.text
            textFormat: Text.PlainText
            color: button.primary ? "#ffffff" : button.danger ? Theme.danger : Theme.text
            font.pixelSize: 13
            font.weight: Font.Medium
        }
    }
    MouseArea {
        id: area
        anchors.fill: parent
        hoverEnabled: true
        onClicked: button.clicked()
    }
}
