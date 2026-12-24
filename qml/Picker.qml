// SPDX-License-Identifier: GPL-3.0-or-later
import QtQuick

// A list to choose from by mouse or by typing. As a menu it opens where the mouse is.
Item {
    id: picker
    property var items: [] // [{ name, symbol, color, glyph, off, danger, line }]
    property int current: -1
    property var done: null
    property bool open: false
    property point at: Qt.point(-1, -1) // in the middle without it
    property string title
    readonly property bool searchable: items.length > 14
    readonly property var found: {
        const wanted = plain(search.text);
        return items.map((item, index) => Object.assign({ index: index }, item)).filter(item => plain(item.name + " " + (item.symbol ?? "")).includes(wanted));
    }
    readonly property bool menu: at.x >= 0
    anchors.fill: parent
    visible: open || shown > 0
    enabled: open
    property real shown: open ? 1 : 0
    Behavior on shown { NumberAnimation { duration: Theme.quick; easing.type: Easing.OutCubic } }
    z: 50

    function plain(text) {
        return text.normalize("NFD").replace(/[\u0300-\u036f]/g, "").toLowerCase();
    }
    function show(items, current, done, at, title) {
        search.text = "";
        picker.items = items;
        picker.current = current;
        picker.done = done;
        picker.at = at ?? Qt.point(-1, -1);
        picker.title = title ?? "";
        open = true;
        list.currentIndex = current;
        list.positionViewAtIndex(Math.max(0, current), ListView.Contain);
        search.forceActiveFocus();
    }
    function pick(item) {
        if (!item || item.off)
            return;
        close();
        done(item.index);
    }
    signal closed
    function close() {
        open = false;
        closed();
    }
    function step(by) {
        for (let i = (list.currentIndex < 0 && by < 0 ? found.length : list.currentIndex) + by; i >= 0 && i < found.length; i += by)
            if (!found[i].off) {
                list.currentIndex = i;
                return;
            }
    }

    MouseArea {
        anchors.fill: parent
        hoverEnabled: true
        acceptedButtons: Qt.AllButtons
        onPressed: picker.close()
        onWheel: {}
    }
    Rectangle {
        id: card
        readonly property int row: picker.menu ? 32 : 34
        readonly property int head: (picker.searchable ? 42 : 6) + (picker.title ? 26 : 0)
        width: picker.menu ? Math.max(200, widest.width + side.width + 72) : 320
        height: Math.min(picker.height - 40, head + Math.max(1, picker.found.length) * row + 6)
        x: picker.menu ? Math.max(8, Math.min(picker.at.x, picker.width - width - 8)) : (picker.width - width) / 2
        y: picker.menu ? Math.max(8, Math.min(picker.at.y, picker.height - height - 8)) : (picker.height - height) / 2
        radius: 16
        opacity: picker.shown
        scale: 0.94 + 0.06 * picker.shown
        transformOrigin: picker.menu ? Item.TopLeft : Item.Center
        color: Theme.popup
        border.color: Theme.line
        MouseArea { anchors.fill: parent }

        TextMetrics {
            id: widest
            font.pixelSize: 13
            text: picker.items.reduce((a, b) => (b.name.length > a.length ? b.name : a), "")
        }
        TextMetrics {
            id: side
            font.pixelSize: 11
            text: picker.items.reduce((a, b) => ((b.symbol ?? "").length > a.length ? b.symbol : a), "")
        }
        Text {
            visible: picker.title !== ""
            x: 16
            y: 11
            text: picker.title
            textFormat: Text.PlainText
            color: Theme.dim
            font.pixelSize: 12
        }
        Glyph {
            visible: picker.searchable
            x: 14
            y: card.head - 29
            size: 16
            name: "search"
            color: Theme.dim
        }
        TextInput {
            id: search
            x: 38
            y: card.head - 33
            opacity: picker.searchable ? 1 : 0
            width: parent.width - 52
            height: 24
            verticalAlignment: TextInput.AlignVCenter
            readOnly: !picker.searchable
            color: Theme.text
            selectionColor: Qt.alpha(Theme.accent, 0.5)
            font.pixelSize: 14
            Accessible.name: qsTr("Search")
            onTextChanged: list.currentIndex = text === "" ? picker.current : 0
            Keys.onUpPressed: picker.step(-1)
            Keys.onDownPressed: picker.step(1)
            Keys.onReturnPressed: picker.pick(picker.found[list.currentIndex])
            Keys.onEnterPressed: picker.pick(picker.found[list.currentIndex])
            Keys.onEscapePressed: picker.close()
        }
        ListView {
            acceptedButtons: Qt.NoButton // else a click while it still moves would only stop it
            id: list
            anchors { fill: parent; margins: 6; topMargin: card.head }
            clip: true
            boundsBehavior: Flickable.StopAtBounds
            highlightMoveDuration: 0
            model: picker.found
            delegate: Rectangle {
                id: item
                required property int index
                required property var modelData
                readonly property bool chosen: modelData.index === picker.current
                width: list.width
                height: card.row
                radius: 10
                opacity: modelData.off ? 0.38 : 1
                color: !modelData.off && (ListView.isCurrentItem || area.containsMouse) ? Theme.hover : "transparent"
                Behavior on color { ColorAnimation { duration: Theme.quick / 2 } }
                Accessible.role: Accessible.ListItem
                Accessible.name: modelData.name
                Accessible.onPressAction: picker.pick(modelData)
                Rectangle { // between groups
                    visible: item.modelData.line === true
                    y: -0.5
                    x: 8
                    width: parent.width - 16
                    height: 1
                    color: Theme.line
                }
                Rectangle {
                    visible: !!item.modelData.color
                    x: 11
                    anchors.verticalCenter: parent.verticalCenter
                    width: 10
                    height: 10
                    radius: 4
                    color: item.modelData.color ?? "transparent"
                }
                Image {
                    visible: !!item.modelData.icon
                    x: 8
                    anchors.verticalCenter: parent.verticalCenter
                    width: 18
                    height: 18
                    sourceSize: Qt.size(18 * Screen.devicePixelRatio, 18 * Screen.devicePixelRatio)
                    source: item.modelData.icon ? "image://icon/" + item.modelData.icon : ""
                }
                Glyph {
                    visible: !!item.modelData.glyph
                    x: 9
                    anchors.verticalCenter: parent.verticalCenter
                    size: 16
                    name: item.modelData.glyph ?? ""
                    color: item.modelData.danger ? Theme.danger : Theme.dim
                }
                Text {
                    anchors { left: parent.left; leftMargin: item.modelData.glyph || item.modelData.icon || item.modelData.color ? 34 : 12; right: symbol.left; rightMargin: 8; verticalCenter: parent.verticalCenter }
                    elide: Text.ElideRight
                    text: item.modelData.name
                    textFormat: Text.PlainText
                    color: item.modelData.danger ? Theme.danger : item.chosen ? Theme.accent : Theme.text
                    font.pixelSize: 13
                }
                Text {
                    id: symbol
                    anchors { right: parent.right; rightMargin: item.chosen ? 32 : 10; verticalCenter: parent.verticalCenter }
                    text: item.modelData.symbol ?? ""
                    textFormat: Text.PlainText
                    color: Theme.faint
                    font.pixelSize: 11
                }
                Glyph {
                    visible: item.chosen
                    anchors { right: parent.right; rightMargin: 8; verticalCenter: parent.verticalCenter }
                    name: "check"
                    size: 16
                    color: Theme.accent
                }
                MouseArea {
                    id: area
                    anchors.fill: parent
                    hoverEnabled: true
                    onClicked: picker.pick(item.modelData)
                }
            }
        }
    }
}
