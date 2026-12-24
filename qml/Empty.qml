// SPDX-License-Identifier: GPL-3.0-or-later
import QtQuick

// What a page says when it has nothing.
Column {
    id: empty
    property bool shown: false
    property string glyph
    property string text
    property string action
    signal act
    visible: opacity > 0
    enabled: shown
    opacity: shown ? 1 : 0
    Behavior on opacity { NumberAnimation { duration: Theme.slow } }
    anchors.horizontalCenter: parent.horizontalCenter
    y: Math.max(170, parent.height * 0.5 - 40)
    width: Math.min(320, parent.width - 30)
    spacing: 12
    Glyph { anchors.horizontalCenter: parent.horizontalCenter; size: 42; name: empty.glyph; color: Theme.faint }
    Text { width: parent.width; horizontalAlignment: Text.AlignHCenter; wrapMode: Text.Wrap; text: empty.text; color: Theme.dim; font.pixelSize: 13 }
    PillButton { anchors.horizontalCenter: parent.horizontalCenter; primary: true; glyph: "add"; text: empty.action; onClicked: empty.act() }
}
