// SPDX-License-Identifier: GPL-3.0-or-later
import QtQuick

// A line of text with its name in front.
Rectangle {
    id: box
    property string label
    property alias text: input.text
    property alias input: input
    property bool secret: false
    property string hint
    property int room: 0 // at the right, for buttons
    property bool fixed: false // letters of the same width
    property bool numeric: false
    property string unit
    property bool atRight: numeric || label !== "" // beside its name
    signal accepted
    signal edited
    implicitWidth: 200
    implicitHeight: 40
    radius: 12
    opacity: enabled ? 1 : 0.45
    color: Theme.field
    border.width: input.activeFocus ? 1.5 : 1
    border.color: input.activeFocus ? Theme.accent : Theme.line

    Text {
        id: name
        anchors { left: parent.left; leftMargin: 12; verticalCenter: parent.verticalCenter }
        text: box.label
        textFormat: Text.PlainText
        color: Theme.dim
        font.pixelSize: 12
    }
    TextInput {
        id: input
        anchors { left: name.right; leftMargin: name.text ? 12 : 0; right: unit.left; rightMargin: (unit.text ? 6 : 0) + box.room; verticalCenter: parent.verticalCenter }
        clip: true
        horizontalAlignment: box.atRight ? TextInput.AlignRight : TextInput.AlignLeft
        activeFocusOnTab: true
        selectByMouse: true
        color: Theme.text
        selectionColor: Qt.alpha(Theme.accent, 0.5)
        selectedTextColor: Theme.text
        font.pixelSize: 14
        font.family: box.fixed && !box.secret && text !== "" ? "monospace" : Qt.application.font.family
        font.features: ({ "tnum": 1 })
        echoMode: box.secret ? TextInput.Password : TextInput.Normal
        validator: box.numeric ? digits : null
        Accessible.role: Accessible.EditableText
        Accessible.name: box.label || box.hint
        Accessible.passwordEdit: box.secret
        onTextEdited: box.edited()
        onAccepted: box.accepted()
        onActiveFocusChanged: if (activeFocus) selectAll()
        Text { x: input.leftPadding; visible: input.text === "" && input.preeditText === ""; width: parent.width - x; anchors.verticalCenter: parent.verticalCenter; elide: Text.ElideRight; horizontalAlignment: input.horizontalAlignment; text: box.hint; textFormat: Text.PlainText; color: Theme.faint; font.pixelSize: 13 }
        RegularExpressionValidator { id: digits; regularExpression: /[0-9]{0,12}/ }
    }
    Text {
        id: unit
        anchors { right: parent.right; rightMargin: 12; verticalCenter: parent.verticalCenter }
        text: box.unit
        color: Theme.dim
        font.pixelSize: 12
    }
    MouseArea {
        anchors.fill: parent
        z: -1
        onPressed: input.forceActiveFocus()
    }
    HoverHandler { cursorShape: Qt.IBeamCursor }
}
