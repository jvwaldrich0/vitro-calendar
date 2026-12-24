// SPDX-License-Identifier: GPL-3.0-or-later
import QtQuick

// The weeks of a month. Where it is narrow, only marks, and the events of the day below.
Item {
    id: page
    required property var app
    readonly property var mirror: app.mirror
    readonly property bool thin: app.compact
    readonly property string month: mirror.monthOf(app.day)
    readonly property string first: mirror.weekOf(month)
    readonly property int weeks: Math.floor(mirror.apart(first, mirror.shift(month, -1, 1)) / 7) + 1
    readonly property int gap: mirror.weekNumbers && !thin ? 24 : 0
    readonly property real cell: (width - gap) / 7
    readonly property real line: thin ? Math.min(52, (height - 24) * 0.6 / weeks) : (height - 24) / weeks
    property int over: -1 // the day under what is dragged
    function spot(x, y) { // for what comes from the side
        const column = Math.floor((x - gap) / cell), row = Math.floor((y - 24) / line);
        return column >= 0 && column < 7 && row >= 0 && row < weeks ? { day: mirror.shift(first, row * 7 + column), minutes: -1 } : null;
    }

    function place(week) { // which bars have room, and how many more each day has
        mirror.stamp;
        const all = mirror.bars(mirror.shift(first, week * 7), 7, true), room = thin ? Math.max(1, Math.floor((line - 28) / 6)) : Math.max(1, Math.floor((line - 27) / 21));
        const count = [0, 0, 0, 0, 0, 0, 0], tall = [0, 0, 0, 0, 0, 0, 0], days = bar => [...Array(bar.days).keys()].map(i => bar.day + i);
        for (const bar of all)
            for (const day of days(bar))
                tall[day] = Math.max(tall[day], bar.lane + 1);
        const fits = tall.map(t => t > room ? (thin ? room : room - 1) : room);
        const shown = all.filter(bar => days(bar).every(day => bar.lane < fits[day]));
        for (const bar of all)
            if (!shown.includes(bar))
                for (const day of days(bar))
                    ++count[day];
        return { bars: shown, more: count, room: room };
    }

    Repeater {
        model: 7
        Text { required property int index; x: page.gap + index * page.cell + (page.thin ? 0 : 8); width: page.cell - 8; height: 22; horizontalAlignment: page.thin ? Text.AlignHCenter : Text.AlignLeft; elide: Text.ElideRight; text: page.mirror.write(page.mirror.shift(page.first, index), page.thin ? "narrow" : page.cell > 100 ? "weekdayLong" : "weekday"); color: Theme.dim; font.pixelSize: 11 }
    }
    Repeater {
        model: page.weeks
        Item {
            id: week
            required property int index
            readonly property string start: page.mirror.shift(page.first, index * 7)
            readonly property var placed: page.place(index)
            y: 24 + index * page.line
            width: page.width
            height: page.line
            Rectangle { x: page.gap; width: parent.width - page.gap; height: 1; color: Theme.edge }
            Text { visible: page.gap > 0; y: 8; width: page.gap - 6; horizontalAlignment: Text.AlignHCenter; text: page.mirror.isoWeek(week.start); color: Theme.faint; font.pixelSize: 10; Accessible.name: qsTr("Week %1").arg(text) }
            Repeater {
                model: 7
                Item {
                    id: day
                    required property int index
                    readonly property string iso: page.mirror.shift(week.start, index)
                    readonly property bool now: iso === page.mirror.today
                    readonly property bool on: iso === page.app.day
                    readonly property string holiday: { page.mirror.stamp; return page.mirror.holiday(iso); }
                    readonly property int number: week.index * 7 + index
                    x: page.gap + index * page.cell
                    width: page.cell
                    height: page.line
                    Accessible.role: Accessible.Button
                    Accessible.name: page.mirror.write(iso, "long") + (holiday ? ", " + holiday : "")
                    Accessible.onPressAction: page.app.day = iso
                    Rectangle { visible: day.index > 0 && !page.thin; width: 1; height: parent.height; color: Theme.edge }
                    Rectangle { anchors { fill: parent; margins: 1 } radius: 8; color: page.over === day.number || page.app.spot?.day === day.iso ? Qt.alpha(Theme.accent, 0.2) : day.on ? Qt.alpha(Theme.accent, 0.09) : "transparent" }
                    Rectangle { visible: day.now; x: page.thin ? (parent.width - width) / 2 : 5; y: 4; width: 22; height: 22; radius: 11; antialiasing: true; color: Theme.accent }
                    Text {
                        x: page.thin ? 0 : 5
                        y: 4
                        width: page.thin ? parent.width : 22
                        height: 22
                        horizontalAlignment: Text.AlignHCenter
                        verticalAlignment: Text.AlignVCenter
                        text: page.mirror.number(day.iso)
                        color: day.now ? "#ffffff" : day.iso.slice(0, 7) !== page.month.slice(0, 7) ? Theme.faint : day.holiday ? Theme.danger : Theme.text
                        font.pixelSize: 12
                        font.weight: day.now || day.on ? Font.DemiBold : Font.Normal
                        font.features: ({ "tnum": 1 })
                    }
                    Text { visible: !page.thin && day.holiday !== ""; x: 30; y: 8; width: parent.width - 36; elide: Text.ElideRight; text: day.holiday; textFormat: Text.PlainText; color: Theme.dim; font.pixelSize: 10 }
                    MouseArea {
                        anchors.fill: parent
                        onClicked: { page.app.day = day.iso; page.app.rest(); }
                        onDoubleClicked: page.app.create(day.iso)
                    }
                    Text {
                        visible: !page.thin && week.placed.more[day.index] > 0
                        x: 8
                        y: 27 + (week.placed.room - 1) * 21
                        height: 19
                        verticalAlignment: Text.AlignVCenter
                        text: qsTr("%n more", "", week.placed.more[day.index])
                        color: rest.containsMouse ? Theme.text : Theme.dim
                        font.pixelSize: 11
                        Accessible.role: Accessible.Button
                        Accessible.name: text
                        MouseArea { id: rest; anchors { fill: parent; margins: -3 } hoverEnabled: true; onClicked: page.app.open("day", day.iso) }
                    }
                }
            }
            Repeater {
                model: week.placed.bars
                Pill {
                    required property var modelData
                    app: page.app
                    bar: modelData
                    small: page.thin
                    x: page.gap + bar.day * page.cell + (bar.begins ? 3 : 0)
                    y: page.thin ? 28 + bar.lane * 6 : 27 + bar.lane * 21
                    width: bar.days * page.cell - (bar.begins ? 3 : 0) - (bar.ends ? 3 : 0)
                    height: page.thin ? 4 : 19
                    onDragged: at => { const p = mapToItem(page, at.x, at.y); page.over = Math.max(0, Math.min(6, Math.floor((p.x - page.gap) / page.cell))) + 7 * Math.max(0, Math.min(page.weeks - 1, Math.floor((p.y - 24) / page.line))); }
                    onDropped: at => {
                        const to = page.over;
                        page.over = -1;
                        if (at && to >= 0)
                            page.app.move(event, to - (week.index * 7 + bar.day + Math.floor(at.from / page.cell)), 0, 0);
                    }
                }
            }
        }
    }
    Loader {
        active: page.thin
        anchors { fill: parent; topMargin: 24 + page.weeks * page.line + 8 }
        sourceComponent: Agenda { app: page.app; days: 1; from: page.app.day }
    }
    WheelHandler { acceptedDevices: PointerDevice.Mouse | PointerDevice.TouchPad; property real sum: 0; onWheel: event => { sum += event.angleDelta.y; if (Math.abs(sum) >= 120) { page.app.turn(sum > 0 ? -1 : 1); sum = 0; } } }
}
