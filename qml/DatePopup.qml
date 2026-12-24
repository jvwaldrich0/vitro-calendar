// SPDX-License-Identifier: GPL-3.0-or-later
import QtQuick

// A small month over a sheet.
Item {
    id: popup
    required property var mirror
    property bool open: false
    property var done: null
    anchors.fill: parent
    z: 50
    visible: opacity > 0
    enabled: open
    opacity: open ? 1 : 0
    Behavior on opacity { NumberAnimation { duration: Theme.quick } }
    function show(day, at, done) {
        popup.done = done;
        month.day = day;
        month.month = mirror.monthOf(day);
        card.x = Math.max(8, Math.min(at.x, width - card.width - 8));
        card.y = Math.max(8, Math.min(at.y, height - card.height - 8));
        open = true;
        card.forceActiveFocus();
    }
    signal closed
    function close() { open = false; closed(); }
    function pick(day) { close(); done(day); }
    MouseArea { anchors.fill: parent; hoverEnabled: true; onPressed: popup.close(); onWheel: {} }
    Rectangle {
        id: card
        width: 252
        height: month.height + 20
        radius: 16
        color: Theme.popup
        border.color: Theme.line
        MouseArea { anchors.fill: parent }
        Keys.onEscapePressed: popup.close()
        Keys.onReturnPressed: popup.pick(month.day)
        Keys.onLeftPressed: month.day = popup.mirror.shift(month.day, -1)
        Keys.onRightPressed: month.day = popup.mirror.shift(month.day, 1)
        Keys.onUpPressed: month.day = popup.mirror.shift(month.day, -7)
        Keys.onDownPressed: month.day = popup.mirror.shift(month.day, 7)
        MiniMonth { id: month; x: 10; y: 10; width: parent.width - 20; mirror: popup.mirror; onPicked: day => popup.pick(day) }
    }
}
