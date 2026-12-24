// SPDX-License-Identifier: GPL-3.0-or-later
import QtQuick

// The days that have something, one after the other.
Item {
    id: page
    required property var app
    property string from: app.day
    property int days: app.agendaDays
    readonly property var mirror: app.mirror
    readonly property var rows: { mirror.stamp; return mirror.agenda(from, days); }
    function spot(x, y) { // for what comes from the side
        const p = mapToItem(list.contentItem, x, y), row = list.indexAt(10, p.y);
        return row < 0 ? null : { day: rows[row].day, minutes: -1 };
    }
    ListView {
        id: list
        anchors.fill: parent
        clip: true
        acceptedButtons: Qt.NoButton
        boundsBehavior: Flickable.StopAtBounds
        model: page.rows
        cacheBuffer: 200
        delegate: Item {
            id: row
            required property var modelData
            readonly property var event: { page.mirror.stamp; return modelData.event < 0 ? null : page.mirror.at(modelData.event); }
            readonly property bool now: modelData.day === page.mirror.today
            readonly property int side: page.days === 1 ? 0 : page.app.compact ? 58 : 130
            width: list.width
            height: 52 + (modelData.first && page.days > 1 ? 10 : 0)
            Rectangle { visible: row.modelData.first && page.days > 1; y: 4; width: parent.width - 8; height: 1; color: Theme.edge }
            Column {
                visible: row.modelData.first && page.days > 1
                y: 16
                width: row.side - 8
                Text { width: parent.width; elide: Text.ElideRight; text: page.app.compact ? page.mirror.write(row.modelData.day, "weekday") + " " + page.mirror.number(row.modelData.day) : page.mirror.write(row.modelData.day, "relative"); color: row.now ? Theme.accent : Theme.text; font.pixelSize: 13; font.weight: Font.DemiBold }
                Text { width: parent.width; elide: Text.ElideRight; text: page.app.compact ? page.mirror.write(row.modelData.day, "monthShort") : page.mirror.write(row.modelData.day, "weekday") + ", " + page.mirror.number(row.modelData.day) + " " + page.mirror.write(row.modelData.day, "monthShort"); color: Theme.dim; font.pixelSize: 11 }
            }
            Text { visible: !row.event; x: row.side + 8; anchors { bottom: parent.bottom; bottomMargin: 17 } width: parent.width - x - 10; elide: Text.ElideRight; text: row.modelData.holiday; textFormat: Text.PlainText; color: Theme.danger; font.pixelSize: 13 }
            Loader {
                active: !!row.event
                x: row.side
                y: parent.height - 49
                width: parent.width - row.side - 8
                height: 46
                sourceComponent: Rectangle {
                    id: card
                    radius: 12
                    color: area.containsMouse || (page.app.spot?.day === row.modelData.day) ? Theme.hover : Theme.card
                    border.width: activeFocus ? 2 : 1
                    border.color: activeFocus ? Theme.accent : Theme.edge
                    opacity: row.event.done ? 0.6 : row.event.cancelled || row.event.tentative ? 0.65 : 1
                    activeFocusOnTab: true
                    Accessible.role: Accessible.Button
                    Accessible.name: Say.title(row.event) + ", " + Say.when(row.event)
                    Accessible.onPressAction: page.app.look(row.event)
                    Keys.onReturnPressed: page.app.look(row.event)
                    Keys.onSpacePressed: row.event.task ? page.app.done(row.event) : page.app.look(row.event)
                    Keys.onDeletePressed: page.app.remove(row.event)
                    Keys.onDownPressed: nextItemInFocusChain(true).forceActiveFocus()
                    Keys.onUpPressed: nextItemInFocusChain(false).forceActiveFocus()
                    onActiveFocusChanged: if (activeFocus) list.positionViewAtIndex(list.indexAt(10, row.y + 5), ListView.Contain)
                    Rectangle { visible: !row.event.task; x: 8; y: 9; width: 4; height: parent.height - 18; radius: 2; color: page.app.color(row.event) }
                    Text { id: name; x: row.event.task ? 34 : 22; y: 7; width: parent.width - x - 12 - marks.width; elide: Text.ElideRight; text: Say.title(row.event); textFormat: Text.PlainText; color: Theme.text; font.pixelSize: 13; font.weight: Font.Medium; font.strikeout: row.event.cancelled === true || row.event.done === true }
                    Text { x: name.x; y: 25; width: name.width; elide: Text.ElideRight; textFormat: Text.PlainText; color: row.event.overdue ? Theme.danger : Theme.dim; font.pixelSize: 11; font.features: ({ "tnum": 1 })
                        text: row.event.task ? Say.task(row.event) : (row.event.start.slice(0, 10) === row.event.end.slice(0, 10) || row.event.allDay ? Say.hours(row.event) : Say.when(row.event)) + (row.event.place ? "  ·  " + row.event.place : "")
                    }
                    Row {
                        id: marks
                        anchors { right: parent.right; rightMargin: 12; verticalCenter: parent.verticalCenter }
                        spacing: 6
                        Glyph { visible: row.event.repeats === true; size: 14; name: "repeat"; color: Theme.faint }
                        Glyph { visible: row.event.reminds === true; size: 14; name: "notifications"; color: Theme.faint }
                        Glyph { visible: row.event.invitation === true; size: 14; name: "group"; color: Theme.faint }
                        Glyph { visible: !!row.event.link; size: 14; name: "videocam"; color: Theme.faint }
                    }
                    MouseArea { id: area; anchors.fill: parent; hoverEnabled: true; acceptedButtons: Qt.LeftButton | Qt.RightButton; onClicked: mouse => { mouse.button === Qt.RightButton ? page.app.eventMenu(row.event, mapToItem(null, mouse.x, mouse.y)) : page.app.look(row.event); } }
                    Check { visible: !!row.event.task; x: 10; anchors.verticalCenter: parent.verticalCenter; tint: page.app.color(row.event); done: row.event.done === true; label: qsTr("Done: %1").arg(Say.title(row.event)); onToggled: page.app.done(row.event) }
                }
            }
        }
        footer: Item {
            width: list.width
            height: page.days > 1 && page.days < 700 && page.rows.length ? 50 : 0
            visible: height > 0
            PillButton { anchors.centerIn: parent; text: qsTr("Show more"); onClicked: page.app.agendaDays += 90 }
        }
    }
    Thumb { list: list }
    Text { visible: page.days === 1 && !page.rows.length; width: parent.width; y: 20; horizontalAlignment: Text.AlignHCenter; text: qsTr("Nothing on this day"); color: Theme.dim; font.pixelSize: 13 }
    Empty { shown: page.days > 1 && !page.rows.length && page.mirror.ready; glyph: "calendar-month"; text: qsTr("Nothing in the next %n day(s).", "", page.days); action: qsTr("New event"); onAct: page.app.create(page.app.day) }
}
