// SPDX-License-Identifier: GPL-3.0-or-later
import QtQuick

// Events by their words: what comes first, and then what was.
Sheet {
    id: sheet
    required property var app
    property var found: []
    light: true
    title: qsTr("Search")
    first: words.input
    cardWidth: 520
    onDismissed: app.rest()
    onAccepted: if (found.length) choose(found[list.currentIndex] ?? found[0])
    onOpenChanged: if (open) { words.text = ""; found = []; }
    function choose(event) { open = false; if (event.start) app.day = event.start.slice(0, 10); app.rest(); app.look(event); }
    function look() { app.mirror.act("Search", [words.text], out => { found = [...app.mirror.tasks.find(words.text, app.mirror.today), ...JSON.parse(out)]; list.currentIndex = 0; }); }
    TextBox {
        id: words
        width: parent.width
        hint: qsTr("Title, place or notes")
        onEdited: text.trim().length > 1 ? wait.restart() : sheet.found = []
        input.Keys.onDownPressed: list.incrementCurrentIndex()
        input.Keys.onUpPressed: list.decrementCurrentIndex()
        Timer { id: wait; interval: 120; onTriggered: sheet.look() }
    }
    Item {
        width: parent.width
        height: Math.min(360, Math.max(60, sheet.found.length * 48))
        ListView {
            id: list
            anchors.fill: parent
            clip: true
            acceptedButtons: Qt.NoButton
            boundsBehavior: Flickable.StopAtBounds
            highlightMoveDuration: 0
            model: sheet.found
            delegate: Rectangle {
                id: row
                required property var modelData
                width: list.width - 8
                height: 46
                radius: 11
                color: ListView.isCurrentItem || area.containsMouse ? Theme.hover : "transparent"
                Accessible.role: Accessible.ListItem
                Accessible.name: Say.title(modelData) + ", " + Say.when(modelData)
                Accessible.onPressAction: sheet.choose(modelData)
                Rectangle { x: 8; y: 9; width: 4; height: 28; radius: 2; color: sheet.app.color(row.modelData) }
                Text { x: 22; y: 6; width: parent.width - 30; elide: Text.ElideRight; text: Say.title(row.modelData); textFormat: Text.PlainText; color: Theme.text; font.pixelSize: 13 }
                Text { x: 22; y: 25; width: parent.width - 30; elide: Text.ElideRight; text: (row.modelData.task ? Say.task(row.modelData) + "  ·  " : "") + Say.when(row.modelData) + (row.modelData.place ? "  ·  " + row.modelData.place : ""); textFormat: Text.PlainText; color: Theme.dim; font.pixelSize: 11 }
                MouseArea { id: area; anchors.fill: parent; hoverEnabled: true; onClicked: sheet.choose(row.modelData) }
            }
        }
        Thumb { list: list }
        Text { visible: !sheet.found.length && words.text.trim().length > 1 && !wait.running; anchors.centerIn: parent; text: qsTr("Nothing found"); color: Theme.dim; font.pixelSize: 13 }
    }
}
