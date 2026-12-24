// SPDX-License-Identifier: GPL-3.0-or-later
import QtQuick

// An event on a row of days.
Rectangle {
    id: pill
    required property var app
    property var bar: ({})
    readonly property var event: { app.mirror.stamp; return app.mirror.at(bar.event); }
    property bool small: false
    readonly property color tint: app.color(event)
    readonly property bool task: !!event.task
    signal dragged(point at)
    signal dropped(var at) // null when it was let go
    radius: small ? 2 : 6
    topLeftRadius: bar.begins ? radius : 0
    bottomLeftRadius: topLeftRadius
    topRightRadius: bar.ends ? radius : 0
    bottomRightRadius: topRightRadius
    color: small ? tint : task ? (area.containsMouse ? Theme.hover : bar.wide ? Theme.row : "transparent") : bar.wide ? Qt.alpha(tint, area.containsMouse ? 0.42 : 0.3) : area.containsMouse ? Theme.hover : "transparent"
    opacity: area.moving ? 0.5 : event.done ? 0.6 : event.cancelled || event.tentative ? 0.65 : 1
    border.width: activeFocus ? 2 : task && !small && bar.wide ? 1 : 0
    border.color: activeFocus ? Theme.accent : Qt.alpha(tint, 0.6)
    activeFocusOnTab: !small
    Accessible.role: Accessible.Button
    Accessible.name: Say.title(event) + ", " + Say.when(event)
    Accessible.onPressAction: app.look(event)
    Keys.onReturnPressed: app.look(pill.event)
    Keys.onSpacePressed: task ? app.done(pill.event) : app.look(pill.event)
    Keys.onDeletePressed: app.remove(pill.event)
    Rectangle { visible: !pill.small && !pill.bar.wide && !pill.task; x: 5; anchors.verticalCenter: parent.verticalCenter; width: 7; height: 7; radius: 3.5; antialiasing: true; color: pill.tint }
    Text {
        visible: !pill.small
        anchors { left: parent.left; leftMargin: pill.task ? 20 : pill.bar.wide ? 7 : 16; right: hour.visible ? hour.left : parent.right; rightMargin: 4; verticalCenter: parent.verticalCenter }
        elide: Text.ElideRight
        text: Say.title(pill.event)
        textFormat: Text.PlainText
        color: pill.event.overdue ? Theme.danger : Theme.text
        font.pixelSize: 11
        font.strikeout: pill.event.cancelled === true || pill.event.done === true
    }
    Text { id: hour; visible: !pill.small && (!pill.bar.wide || pill.event.overdue === true) && pill.width > 110; anchors { right: parent.right; rightMargin: 4; verticalCenter: parent.verticalCenter } text: !visible ? "" : pill.event.overdue ? pill.app.mirror.write(pill.event.date, "short") : pill.app.mirror.time(pill.event.start); color: Theme.dim; font.pixelSize: 10; font.features: ({ "tnum": 1 }) }
    MouseArea {
        id: area
        property real from
        property real fromY
        property bool moving: false
        enabled: !pill.small
        anchors.fill: parent
        hoverEnabled: true
        acceptedButtons: Qt.LeftButton | Qt.RightButton
        cursorShape: moving ? Qt.ClosedHandCursor : Qt.ArrowCursor
        onPressed: mouse => { from = mouse.x; fromY = mouse.y; }
        onPositionChanged: mouse => {
            if (pressed && !pill.event.readOnly && (pressedButtons & Qt.LeftButton) && (moving || Math.hypot(mouse.x - from, mouse.y - fromY) > 6)) {
                moving = true;
                pill.dragged(Qt.point(mouse.x, mouse.y));
            }
        }
        onReleased: if (moving) pill.dropped({ from: from })
        onCanceled: { moving = false; pill.dropped(null); }
        onClicked: mouse => { if (moving) moving = false; else if (mouse.button === Qt.RightButton) pill.app.eventMenu(pill.event, mapToItem(null, mouse.x, mouse.y)); else pill.app.look(pill.event); }
        onContainsMouseChanged: if (!pressed) moving = false
    }
    Check { visible: pill.task && !pill.small; x: 4; anchors.verticalCenter: parent.verticalCenter; width: 12; height: 12; tint: pill.tint; done: pill.event.done === true; label: qsTr("Done: %1").arg(Say.title(pill.event)); onToggled: pill.app.done(pill.event) }
}
