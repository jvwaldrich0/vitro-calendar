// SPDX-License-Identifier: GPL-3.0-or-later
import QtQuick

// Days beside each other, with their hours.
Item {
    id: page
    required property var app
    required property int days
    readonly property var mirror: app.mirror
    readonly property string first: days === 7 ? mirror.weekOf(app.day) : app.day
    readonly property int gap: app.compact ? 42 : 54
    readonly property real cell: (width - gap - 8) / days
    readonly property real hour: 50
    property bool tall: false // all that is over the days
    readonly property var bars: { mirror.stamp; return mirror.bars(first, days, false); }
    readonly property int lanes: bars.reduce((most, bar) => Math.max(most, bar.lane + 1), 0)
    readonly property int shown: tall || lanes <= 3 ? lanes : 2
    readonly property int head: days === 1 ? 26 : 50
    readonly property int holidays: { mirror.stamp; return [...Array(days).keys()].some(i => mirror.holiday(mirror.shift(first, i))) ? 16 : 0; }

    function spot(x, y) { // for what comes from the side
        const column = Math.floor((x - gap) / cell);
        if (column < 0 || column >= days)
            return null;
        return { day: mirror.shift(first, column), minutes: y < list.y ? -1 : Math.max(0, Math.min(1425, Math.round((y - list.y + list.contentY) / hour * 4 - 0.5) * 15)) };
    }

    Component.onCompleted: list.contentY = Math.max(0, Math.min(list.contentHeight - list.height, ((first <= mirror.today && mirror.today <= mirror.shift(first, days - 1) ? Math.max(1, mirror.minutes() / 60 - 2) : 7.5) * hour)))

    Repeater {
        model: page.days
        Item {
            id: top
            required property int index
            readonly property string iso: page.mirror.shift(page.first, index)
            readonly property bool now: iso === page.mirror.today
            readonly property string holiday: { page.mirror.stamp; return page.mirror.holiday(iso); }
            x: page.gap + index * page.cell
            width: page.cell
            height: page.head + page.holidays
            Accessible.role: Accessible.Button
            Accessible.name: page.mirror.write(iso, "long") + (holiday ? ", " + holiday : "")
            Accessible.onPressAction: page.app.open("day", iso)
            Text { visible: page.days > 1; width: parent.width; y: 1; horizontalAlignment: Text.AlignHCenter; text: page.mirror.write(top.iso, "weekday"); color: top.now ? Theme.accent : Theme.dim; font.pixelSize: 11 }
            Rectangle { visible: page.days > 1; anchors.horizontalCenter: parent.horizontalCenter; y: 17; width: 28; height: 28; radius: 14; antialiasing: true; color: top.now ? Theme.accent : press.containsMouse ? Theme.hover : top.iso === page.app.day ? Qt.alpha(Theme.accent, 0.18) : "transparent" }
            Text { visible: page.days > 1; anchors.horizontalCenter: parent.horizontalCenter; y: 17; height: 28; verticalAlignment: Text.AlignVCenter; text: page.mirror.number(top.iso); color: top.now ? "#ffffff" : top.holiday ? Theme.danger : Theme.text; font.pixelSize: 15; font.weight: Font.DemiBold }
            Text { visible: page.days === 1; y: 1; text: page.mirror.write(top.iso, "weekdayLong"); color: top.now ? Theme.accent : Theme.dim; font.pixelSize: 13 }
            Text { visible: top.holiday !== ""; y: page.head - 2; x: page.days === 1 ? 0 : 3; width: parent.width - 6; horizontalAlignment: page.days === 1 ? Text.AlignLeft : Text.AlignHCenter; elide: Text.ElideRight; text: top.holiday; textFormat: Text.PlainText; color: Theme.dim; font.pixelSize: 10 }
            MouseArea { id: press; anchors.fill: parent; enabled: page.days > 1; hoverEnabled: true; onClicked: page.app.open("day", top.iso) }
        }
    }
    Item {
        id: strip
        y: page.head + page.holidays
        width: parent.width
        height: Math.min(page.shown * 23 + (page.lanes > 0 ? 6 : 0) + (page.lanes > 3 ? 18 : 0), page.height * 0.45)
        clip: true
        Repeater {
            model: page.bars.filter(bar => bar.lane < page.shown)
            Pill {
                required property var modelData
                app: page.app
                bar: modelData
                x: page.gap + bar.day * page.cell + (bar.begins ? 2 : 0)
                y: 2 + bar.lane * 23
                width: bar.days * page.cell - (bar.begins ? 2 : 0) - (bar.ends ? 2 : 0)
                height: 21
                property int to: 0
                onDragged: at => { const p = mapToItem(page, at.x, at.y); if (task) page.app.spot = page.spot(p.x, p.y); to = Math.floor((mapToItem(page, at.x, 0).x - page.gap) / page.cell); }
                onDropped: at => {
                    const hour = page.app.spot;
                    page.app.spot = null;
                    if (at && task && hour?.minutes >= 0) // down into the hours
                        page.app.plan(event, hour.day, page.mirror.later(hour.day + "T00:00", hour.minutes).slice(11));
                    else if (at)
                        page.app.move(event, to - bar.day - Math.floor(at.from / page.cell), 0, 0);
                }
            }
        }
        Text {
            visible: page.lanes > 3
            anchors { left: parent.left; leftMargin: page.gap + 6; bottom: parent.bottom; bottomMargin: 2 }
            text: page.tall ? qsTr("Show less") : qsTr("%n more", "", page.bars.filter(bar => bar.lane >= page.shown).length)
            color: Theme.dim
            font.pixelSize: 11
            Accessible.role: Accessible.Button
            Accessible.name: text
            MouseArea { anchors { fill: parent; margins: -3 } onClicked: page.tall = !page.tall }
        }
    }
    Rectangle { x: page.gap; y: strip.y + strip.height; width: page.width - page.gap; height: 1; color: Theme.line }
    Flickable {
        id: list
        anchors { fill: parent; topMargin: strip.y + strip.height + 1 }
        contentHeight: 24 * page.hour + 10
        clip: true
        acceptedButtons: Qt.NoButton
        boundsBehavior: Flickable.StopAtBounds
        Repeater {
            model: 23
            Item {
                required property int index
                y: (index + 1) * page.hour
                width: list.width
                Text { width: page.gap - 8; y: -7; horizontalAlignment: Text.AlignRight; text: page.mirror.clock((parent.index + 1) * 60, true); color: Theme.faint; font.pixelSize: 10; font.features: ({ "tnum": 1 }) }
                Rectangle { x: page.gap; width: list.width - page.gap; height: 1; color: Theme.edge }
            }
        }
        Repeater {
            model: page.days
            Item {
                id: column
                required property int index
                readonly property string iso: page.mirror.shift(page.first, index)
                readonly property var boxes: { page.mirror.stamp; return page.mirror.boxes(iso); }
                x: page.gap + index * page.cell
                width: page.cell
                height: 24 * page.hour
                Rectangle { width: 1; height: parent.height; color: Theme.edge }
                Rectangle { // where a task would land
                    readonly property var its: page.app.spot?.day === column.iso ? page.app.spot : null
                    visible: !!its
                    x: 2
                    y: its?.minutes > 0 ? its.minutes / 60 * page.hour : 0
                    width: parent.width - 6
                    height: its?.minutes >= 0 ? page.hour / 2 : parent.height
                    radius: 8
                    color: Qt.alpha(Theme.accent, its?.minutes >= 0 ? 0.25 : 0.12)
                }
                MouseArea { // on an empty hour: an event as long as it is drawn
                    id: draw
                    property int a: -1
                    property int b: -1
                    function at(y, up) { return Math.max(0, Math.min(1440, (up ? Math.ceil : Math.floor)(y / page.hour * 4) * 15)); }
                    anchors.fill: parent
                    onPressed: mouse => { a = Math.floor(at(mouse.y) / 30) * 30; b = -1; page.app.rest(); }
                    onPositionChanged: mouse => { if (b >= 0 || Math.abs(mouse.y / page.hour * 60 - a) > 34) b = mouse.y / page.hour * 60 > a ? Math.max(a + 15, at(mouse.y, true)) : Math.min(a - 15, at(mouse.y)); }
                    onReleased: { if (b >= 0) page.app.create(column.iso, Math.min(a, b), Math.max(a, b)); else page.app.day = column.iso; b = -1; }
                    onCanceled: b = -1
                    onDoubleClicked: page.app.create(column.iso, a, a + 60)
                    Rectangle { visible: draw.b >= 0; x: 2; width: parent.width - 6; y: Math.min(draw.a, draw.b) / 60 * page.hour; height: Math.abs(draw.b - draw.a) / 60 * page.hour; radius: 8; color: Qt.alpha(Theme.accent, 0.25); border.color: Theme.accent
                        Text { x: 7; y: 4; text: page.mirror.clock(Math.min(draw.a, draw.b)) + " – " + page.mirror.clock(Math.max(draw.a, draw.b)); color: Theme.text; font.pixelSize: 11 }
                    }
                }
                Repeater {
                    model: column.boxes
                    Rectangle {
                        id: box
                        required property var modelData
                        readonly property var event: { page.mirror.stamp; return page.mirror.at(modelData.event); }
                        readonly property color tint: page.app.color(event)
                        readonly property bool task: !!event.task
                        readonly property real share: (page.cell - 5) / modelData.columns
                        readonly property bool begins: event.start.slice(0, 10) === column.iso
                        readonly property bool ends: event.end.slice(0, 10) === column.iso
                        property int days: 0 // while it is dragged
                        property int minutes: 0
                        property int stretch: 0
                        readonly property bool moving: days || minutes || stretch
                        x: 2 + modelData.column * share + days * page.cell
                        y: (modelData.from + minutes) / 60 * page.hour + 1
                        z: moving ? 5 : activeFocus ? 2 : 1
                        width: share * modelData.span - 2
                        height: Math.max(18, (modelData.to - modelData.from + stretch) / 60 * page.hour - 2)
                        radius: Math.min(8, height / 2)
                        clip: true
                        color: task ? Theme.dark ? Qt.lighter(Theme.palette.window, over.containsMouse || moving ? 1.5 : 1.25) : over.containsMouse || moving ? "#f4f4f6" : "#ffffff" : Theme.dark ? Qt.tint(Theme.palette.window, Qt.alpha(tint, over.containsMouse || moving ? 0.5 : 0.36)) : Qt.tint("#ffffff", Qt.alpha(tint, over.containsMouse || moving ? 0.4 : 0.26))
                        opacity: event.done ? 0.6 : event.cancelled || event.tentative ? 0.65 : 1
                        border.width: activeFocus ? 2 : task ? 1 : 0
                        border.color: activeFocus ? Theme.accent : Qt.alpha(tint, 0.7)
                        activeFocusOnTab: true
                        Accessible.role: Accessible.Button
                        Accessible.name: Say.title(event) + ", " + Say.when(event)
                        Accessible.onPressAction: page.app.look(event)
                        Keys.onReturnPressed: page.app.look(box.event)
                        Keys.onSpacePressed: box.task ? page.app.done(box.event) : page.app.look(box.event)
                        Keys.onDeletePressed: page.app.remove(box.event)
                        onActiveFocusChanged: if (activeFocus && !over.pressed) list.contentY = Math.max(0, Math.min(list.contentHeight - list.height, Math.max(y + height + 10 - list.height, Math.min(list.contentY, y - 10))))
                        Rectangle { visible: !box.task; x: 3; y: 3; width: 3; height: parent.height - 6; radius: 1.5; color: box.tint }
                        Column {
                            x: box.task ? 21 : 10
                            y: box.height < 34 ? (box.height - height) / 2 : 5
                            width: parent.width - x - 3
                            Text { width: parent.width; elide: Text.ElideRight; wrapMode: box.height > 62 && box.width > 80 ? Text.Wrap : Text.NoWrap; maximumLineCount: 2; text: Say.title(box.event) + (box.height < 34 && box.width > 120 ? ", " + page.mirror.time(box.event.start) : ""); textFormat: Text.PlainText; color: Theme.text; font.pixelSize: box.height < 22 ? 10 : 11; font.weight: Font.DemiBold; font.strikeout: box.event.cancelled === true || box.event.done === true }
                            Text { visible: box.height >= 34; width: parent.width; elide: Text.ElideRight; text: box.moving ? page.mirror.clock(box.modelData.from + box.minutes) + " – " + page.mirror.clock(box.modelData.to + box.minutes + box.stretch) : Say.hours(box.event); color: Theme.dim; font.pixelSize: 10; font.features: ({ "tnum": 1 }) }
                            Text { visible: box.height >= 62 && !!box.event.place; width: parent.width; elide: Text.ElideRight; text: box.event.place ?? ""; textFormat: Text.PlainText; color: Theme.dim; font.pixelSize: 10 }
                        }
                        MouseArea {
                            id: over
                            property point from
                            property bool moved: false
                            property bool edge: false
                            anchors.fill: parent
                            hoverEnabled: true
                            preventStealing: true
                            acceptedButtons: Qt.LeftButton | Qt.RightButton
                            cursorShape: !box.event.readOnly && !box.task && box.ends && (pressed ? edge : mouseY > height - 7 && height > 24) ? Qt.SizeVerCursor : box.moving ? Qt.ClosedHandCursor : Qt.ArrowCursor
                            onPressed: mouse => { from = mapToItem(page, mouse.x, mouse.y); moved = false; edge = box.ends && !box.task && mouse.y > height - 7 && height > 24; }
                            onPositionChanged: mouse => {
                                if (!(pressedButtons & Qt.LeftButton) || box.event.readOnly || (!edge && !box.begins))
                                    return;
                                const at = mapToItem(page, mouse.x, mouse.y), y = Math.round((at.y - from.y) / page.hour * 4) * 15;
                                if (!moved && Math.hypot(at.x - from.x, at.y - from.y) < 6)
                                    return;
                                moved = true;
                                if (edge) {
                                    box.stretch = Math.max(15 - (box.modelData.to - box.modelData.from), Math.min(1440 - box.modelData.to, y));
                                } else {
                                    box.minutes = Math.max(-box.modelData.from, Math.min(1425 - box.modelData.from, y));
                                    box.days = Math.max(-column.index, Math.min(page.days - 1 - column.index, Math.round((at.x - from.x) / page.cell)));
                                }
                            }
                            onReleased: if (box.moving) {
                                page.app.move(box.event, box.days, box.minutes, box.stretch);
                                back.start();
                            }
                            onCanceled: box.days = box.minutes = box.stretch = 0
                            onClicked: mouse => { if (moved) return; mouse.button === Qt.RightButton ? page.app.eventMenu(box.event, mapToItem(null, mouse.x, mouse.y)) : page.app.look(box.event); }
                        }
                        Check { visible: box.task; x: 5; y: box.height < 34 ? (box.height - height) / 2 : 5; width: 12; height: 12; tint: box.tint; done: box.event.done === true; label: qsTr("Done: %1").arg(Say.title(box.event)); onToggled: page.app.done(box.event) }
                        Timer { id: back; interval: 400; onTriggered: box.days = box.minutes = box.stretch = 0 } // the answer brings it to its new place before this
                    }
                }
                Item { // now
                    visible: column.iso === page.mirror.today
                    y: page.app.minute / 60 * page.hour
                    z: 6
                    width: parent.width
                    Rectangle { x: -4; y: -4; width: 8; height: 8; radius: 4; antialiasing: true; color: Theme.danger }
                    Rectangle { y: -0.75; width: parent.width; height: 1.5; color: Theme.danger }
                }
            }
        }
    }
    Thumb { list: list }
}
