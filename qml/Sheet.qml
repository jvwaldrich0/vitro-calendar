// SPDX-License-Identifier: GPL-3.0-or-later
import QtQuick

// A question or a form over the window.
Item {
    id: sheet
    property string title
    property string subtitle
    property string glyph
    property color tint: Theme.accent
    property int cardWidth: 460
    property bool open: false
    property bool dismissable: true // by Escape
    property bool light: false // also by a click outside, where there is nothing to lose
    property Item first // what gets the keyboard
    default property alias content: column.data
    property alias buttons: row.data
    signal dismissed
    signal accepted // Enter
    anchors.fill: parent
    visible: open || shown > 0
    enabled: open
    property real shown: open ? 1 : 0
    Behavior on shown { NumberAnimation { duration: Theme.calm; easing.type: Easing.OutCubic } }
    onOpenChanged: if (open) (first ?? card).forceActiveFocus()

    // what gets the keyboard has to be seen
    readonly property Item typing: Window.activeFocusItem
    onTypingChanged: {
        for (let i = typing; i; i = i.parent)
            if (i === column) {
                const top = typing.mapToItem(column, 0, 0).y, bottom = top + typing.height;
                body.contentY = Math.max(0, Math.min(body.contentHeight - body.height, Math.max(bottom + 12 - body.height, Math.min(body.contentY, top - 4))));
                return;
            }
    }

    function dismiss() {
        if (!dismissable)
            return;
        open = false;
        dismissed();
    }

    Rectangle {
        anchors.fill: parent
        radius: Window.window?.filled ? 0 : 12
        color: Theme.dark ? Qt.rgba(0, 0, 0, 0.5) : Qt.rgba(0, 0, 0, 0.24)
        opacity: sheet.shown
    }
    MouseArea {
        anchors.fill: parent
        hoverEnabled: true
        acceptedButtons: Qt.AllButtons
        onClicked: if (sheet.light) sheet.dismiss()
        onWheel: {}
    }
    Rectangle {
        id: card
        anchors.centerIn: parent
        width: Math.min(sheet.cardWidth, sheet.width - 32)
        height: Math.min(sheet.height - 32, head.height + column.height + (row.visibleChildren.length ? row.height + 16 : 0) + 20 + 14 + 20)
        radius: 20
        opacity: sheet.shown
        scale: 0.95 + 0.05 * sheet.shown
        color: Theme.sheet
        border.color: Theme.line
        Keys.onEscapePressed: sheet.dismiss()
        Keys.onReturnPressed: sheet.accepted()
        Keys.onEnterPressed: sheet.accepted()
        Accessible.role: Accessible.Dialog
        Accessible.name: sheet.title
        MouseArea { anchors.fill: parent; acceptedButtons: Qt.AllButtons; onPressed: card.forceActiveFocus() }

        Item {
            id: head
            x: 20
            y: 20
            width: parent.width - 40
            height: Math.max(sheet.glyph ? 36 : 0, words.height)
            Rectangle {
                visible: sheet.glyph !== ""
                width: 36
                height: 36
                radius: 12
                color: Qt.alpha(sheet.tint, 0.2)
                Glyph { anchors.centerIn: parent; name: sheet.glyph; size: 20; color: sheet.tint }
            }
            Column {
                id: words
                x: sheet.glyph ? 48 : 0
                width: parent.width - x
                anchors.verticalCenter: parent.verticalCenter
                spacing: 2
                Text {
                    width: parent.width
                    wrapMode: Text.Wrap
                    text: sheet.title
                    textFormat: Text.PlainText
                    color: Theme.text
                    font.pixelSize: 16
                    font.weight: Font.DemiBold
                }
                Text {
                    visible: text !== ""
                    width: parent.width
                    elide: Text.ElideRight
                    text: sheet.subtitle
                    textFormat: Text.PlainText
                    color: Theme.dim
                    font.pixelSize: 12
                }
            }
        }
        Flickable {
            id: body
            anchors { fill: parent; leftMargin: 16; rightMargin: 8; topMargin: 20 + head.height + 10; bottomMargin: row.visibleChildren.length ? row.height + 32 : 16 }
            contentHeight: column.height + 8
            clip: contentHeight > height + 1
            interactive: clip
            boundsBehavior: Flickable.StopAtBounds
            Column { id: column; x: 4; y: 4; width: body.width - 16; spacing: 10 }
        }
        Thumb { list: body }
        Flow { // the last one is at the right, and what has no room goes below
            id: row
            anchors { left: parent.left; leftMargin: 20; right: parent.right; rightMargin: 20; bottom: parent.bottom; bottomMargin: 20 }
            layoutDirection: Qt.RightToLeft
            spacing: 8
        }
    }
}
