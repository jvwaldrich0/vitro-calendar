// SPDX-License-Identifier: GPL-3.0-or-later
import QtQuick

// The name of what is under the mouse, below it.
Rectangle {
    id: tip
    property bool shown: false
    property string text
    property bool above: false
    readonly property real wanted: parent ? (parent.width - width) / 2 : 0
    property bool up: false
    visible: opacity > 0
    opacity: up ? 1 : 0
    Behavior on opacity { NumberAnimation { duration: Theme.quick } }
    z: 100
    y: above ? -height - 8 : (parent?.height ?? 0) + 6
    width: name.implicitWidth + 18
    height: 24
    radius: 8
    color: Theme.dark ? "#0b0b0d" : "#2c2c30"
    border.color: Qt.rgba(1, 1, 1, 0.12)

    onShownChanged: shown && text !== "" ? wait.restart() : hide()
    function hide() {
        wait.stop();
        up = false;
    }
    Timer {
        id: wait
        interval: 450
        onTriggered: {
            // inside of what cuts it: a list or the window
            let around = tip.parent;
            while (around.parent && !around.clip)
                around = around.parent;
            const left = tip.parent.mapToItem(around, tip.wanted, 0).x, margin = around.parent ? 2 : 8;
            tip.x = tip.wanted + Math.max(0, margin - left) - Math.max(0, left + tip.width + margin - around.width);
            tip.up = true;
        }
    }
    Text {
        id: name
        anchors.centerIn: parent
        text: tip.text
        textFormat: Text.PlainText
        color: "#f5f5f7"
        font.pixelSize: 11
    }
}
