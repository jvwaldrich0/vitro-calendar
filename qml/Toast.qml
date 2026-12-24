// SPDX-License-Identifier: GPL-3.0-or-later
import QtQuick

// What just happened, for a moment.
Rectangle {
    id: toast
    property string glyph
    property string action
    property var run: null
    property real lift: 20
    property real rest: parent.height - height - lift
    readonly property bool shown: hide.running || hover.hovered
    function show(text, glyph, action, run) {
        words.text = text;
        toast.glyph = glyph || "check-circle";
        toast.action = action ?? "";
        toast.run = run ?? null;
        hide.interval = action ? 9000 : 3200;
        hide.restart();
    }
    anchors.horizontalCenter: parent.horizontalCenter
    y: shown ? rest : parent.height + 10
    opacity: shown ? 1 : 0
    visible: opacity > 0
    width: Math.min(parent.width - 32, words.implicitWidth + 56 + (button.visible ? button.width + 14 : 0))
    height: words.height + 20
    radius: Math.min(19, height / 2)
    color: Theme.dark ? "#0b0b0d" : "#1d1d20"
    border.color: Qt.rgba(1, 1, 1, 0.14)
    Behavior on y { NumberAnimation { duration: Theme.slow; easing.type: Easing.OutCubic } }
    Behavior on opacity { NumberAnimation { duration: Theme.calm } }
    Accessible.role: Accessible.AlertMessage
    Accessible.name: words.text
    HoverHandler { id: hover }
    Timer { id: hide }
    Glyph {
        x: 14
        anchors.verticalCenter: parent.verticalCenter
        size: 17
        name: toast.glyph
        color: toast.glyph === "error" ? "#ff6b63" : "#f5f5f7"
    }
    Text {
        id: words
        x: 40
        anchors.verticalCenter: parent.verticalCenter
        width: Math.min(implicitWidth, toast.parent.width - 32 - 56 - (button.visible ? button.width + 14 : 0))
        wrapMode: Text.Wrap
        maximumLineCount: 3
        elide: Text.ElideRight
        textFormat: Text.PlainText
        color: "#f5f5f7"
        font.pixelSize: 13
    }
    Text {
        id: button
        visible: toast.action !== ""
        anchors { right: parent.right; rightMargin: 16; verticalCenter: parent.verticalCenter }
        text: toast.action
        color: "#5aa9ff"
        font.pixelSize: 13
        font.weight: Font.DemiBold
        MouseArea {
            anchors { fill: parent; margins: -10 }
            cursorShape: Qt.PointingHandCursor
            onClicked: { hide.stop(); toast.run?.(); }
        }
    }
}
