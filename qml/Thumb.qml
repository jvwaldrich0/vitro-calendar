// SPDX-License-Identifier: GPL-3.0-or-later
import QtQuick

// Where a list is, at its right edge or below it.
Rectangle {
    id: thumb
    required property Flickable list
    property bool flat: false
    readonly property real share: flat ? list.width / list.contentWidth : list.height / list.contentHeight
    readonly property real long: Math.max(30, share * (flat ? list.width : list.height))
    readonly property real at: flat ? list.contentX / (list.contentWidth - list.width) : (list.contentY - list.originY) / (list.contentHeight - list.height)
    parent: list.parent
    visible: list.visible && share < 0.999
    x: flat ? list.x + at * (list.width - long) : list.x + list.width - 1
    y: flat ? list.y + list.height + 3 : list.y + at * (list.height - long)
    width: flat ? long : 5
    height: flat ? 5 : long
    radius: 2.5
    color: area.pressed || area.containsMouse ? Theme.faint : Theme.line
    MouseArea {
        id: area
        anchors { fill: parent; margins: -3 }
        hoverEnabled: true
        preventStealing: true
        property real from
        onPressed: mouse => { from = thumb.flat ? mouse.x : mouse.y; }
        onPositionChanged: mouse => {
            if (!pressed)
                return;
            if (thumb.flat)
                thumb.list.contentX = Math.max(0, Math.min(1, (thumb.x - thumb.list.x + mouse.x - from) / (thumb.list.width - thumb.width))) * (thumb.list.contentWidth - thumb.list.width);
            else
                thumb.list.contentY = thumb.list.originY + Math.max(0, Math.min(1, (thumb.y - thumb.list.y + mouse.y - from) / (thumb.list.height - thumb.height))) * (thumb.list.contentHeight - thumb.list.height);
        }
    }
}
