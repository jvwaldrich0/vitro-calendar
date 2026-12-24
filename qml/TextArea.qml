// SPDX-License-Identifier: GPL-3.0-or-later
import QtQuick

// Text of more than one line, which grows up to a limit.
Rectangle {
    id: box
    property alias text: edit.text
    property alias input: edit
    property string hint
    property int most: 120
    property int least: 38
    property bool enterSends: true
    property bool bare: false // without a box until it is edited
    property bool big: false
    signal accepted
    implicitWidth: 200
    implicitHeight: Math.max(least, Math.min(most, edit.implicitHeight + 18))
    radius: 19
    color: bare && !edit.activeFocus ? "transparent" : Theme.field
    border.width: edit.activeFocus ? 1.5 : bare ? 0 : 1
    border.color: edit.activeFocus ? Theme.accent : Theme.line

    Flickable {
        acceptedButtons: Qt.NoButton // else a click while it still moves would only stop it
        id: flick
        anchors { fill: parent; leftMargin: 15; rightMargin: 12; topMargin: 9; bottomMargin: 9 }
        clip: true
        contentHeight: edit.implicitHeight
        boundsBehavior: Flickable.StopAtBounds
        TextEdit {
            id: edit
            width: flick.width
            height: Math.max(implicitHeight, flick.height)
            wrapMode: TextEdit.Wrap
            textFormat: TextEdit.PlainText
            selectByMouse: true
            activeFocusOnTab: true
            color: Theme.text
            selectionColor: Qt.alpha(Theme.accent, 0.5)
            selectedTextColor: Theme.text
            font.pixelSize: box.big ? 19 : 13
            font.weight: box.big ? Font.DemiBold : Font.Normal
            Accessible.role: Accessible.EditableText
            Accessible.name: box.hint
            onCursorRectangleChanged: {
                if (cursorRectangle.y < flick.contentY)
                    flick.contentY = cursorRectangle.y;
                else if (cursorRectangle.y + cursorRectangle.height > flick.contentY + flick.height)
                    flick.contentY = cursorRectangle.y + cursorRectangle.height - flick.height;
            }
            Keys.onPressed: event => {
                const enter = event.key === Qt.Key_Return || event.key === Qt.Key_Enter;
                if (enter && (event.modifiers & Qt.ControlModifier || box.enterSends && !(event.modifiers & Qt.ShiftModifier))) {
                    event.accepted = true;
                    box.accepted();
                } else if (enter) {
                    event.accepted = true;
                    insert(cursorPosition, "\n");
                } else if (event.key === Qt.Key_Tab) {
                    event.accepted = true;
                    nextItemInFocusChain().forceActiveFocus();
                }
            }
        }
        Text {
            visible: edit.text === "" && edit.preeditText === ""
            width: flick.width
            elide: Text.ElideRight
            text: box.hint
            textFormat: Text.PlainText
            color: Theme.faint
            font.pixelSize: box.big ? 19 : 13
        }
    }
    HoverHandler { cursorShape: Qt.IBeamCursor }
}
