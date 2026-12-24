// SPDX-License-Identifier: GPL-3.0-or-later
import QtQuick

// A small month, and the calendars.
Item {
    id: side
    required property var app
    readonly property var mirror: app.mirror
    readonly property var accounts: app.state.accounts ?? []
    // the ones of this computer first, then account by account
    readonly property var rows: {
        const all = app.state.calendars ?? [], out = [{ head: qsTr("On this computer") }, ...all.filter(c => c.kind === "local")];
        for (const account of accounts) {
            const its = all.filter(c => c.account === account.id && c.kind !== "local");
            out.push({ head: account.name, account: account }, ...its);
        }
        if (mirror.holidayPlace || mirror.birthdays.there || mirror.tasks.state)
            out.push({ head: qsTr("Also show") });
        if (mirror.holidayPlace)
            out.push({ extra: "holidays", name: qsTr("Holidays"), note: mirror.holidayPlace, color: "" + Theme.danger, hidden: !mirror.holidays });
        if (mirror.birthdays.there)
            out.push({ extra: "birthdays", name: qsTr("Birthdays"), note: "Vitro Contacts", color: "#ec4899", hidden: !mirror.birthdays.shown });
        if (mirror.tasks.state)
            out.push({ extra: "tasks", name: qsTr("Tasks"), note: "Vitro Tasks", color: "" + Theme.good, hidden: !mirror.tasks.shown });
        const some = mirror.tasks.undated;
        if (some.length)
            out.push({ head: qsTr("Tasks for some day") }, ...some);
        return out;
    }
    function toggle(row) {
        if (row.extra)
            row.extra !== "holidays" ? mirror[row.extra].shown = row.hidden : mirror.holidays = row.hidden;
        else
            mirror.tell("SaveCalendar", { id: row.id, hidden: !row.hidden });
    }
    MiniMonth { id: small; width: parent.width; mirror: side.mirror; day: side.app.day; onPicked: day => side.app.go(day) }
    ListView {
        id: list
        anchors { fill: parent; topMargin: small.height + 8; bottomMargin: 38 }
        clip: true
        acceptedButtons: Qt.NoButton
        boundsBehavior: Flickable.StopAtBounds
        model: side.rows
        delegate: Item {
            id: row
            required property var modelData
            readonly property bool head: modelData.head !== undefined
            readonly property bool task: !!modelData.task
            readonly property string trouble: head && modelData.account && ["error", "password", "offline"].includes(modelData.account.state) ? modelData.account.state : ""
            width: list.width
            height: head ? 30 : 28
            activeFocusOnTab: !head
            Accessible.role: head ? Accessible.StaticText : Accessible.CheckBox
            Accessible.name: head ? modelData.head : task ? modelData.title : modelData.name
            Accessible.checked: !head && !task && !modelData.hidden
            Accessible.onPressAction: if (task) side.app.look(modelData); else if (!head) side.toggle(modelData)
            Keys.onSpacePressed: task ? side.app.done(modelData) : side.toggle(modelData)
            Keys.onReturnPressed: task ? side.app.look(modelData) : menu()
            Keys.onDeletePressed: if (task) side.app.remove(modelData)
            Keys.onMenuPressed: menu()
            Keys.onDownPressed: nextItemInFocusChain(true).forceActiveFocus()
            Keys.onUpPressed: nextItemInFocusChain(false).forceActiveFocus()
            function menu(at) {
                const point = row.mapToItem(null, at?.x ?? 30, at?.y ?? row.height);
                head ? modelData.account && side.app.accountMenu(modelData.account, point) : modelData.extra ? 0 : task ? side.app.eventMenu(modelData, point) : side.app.calendarMenu(modelData, point);
            }
            Rectangle { visible: !row.head; anchors.fill: parent; radius: 9; color: over.containsMouse ? Theme.hover : "transparent"; border.width: row.activeFocus ? 2 : 0; border.color: Theme.accent }
            Text {
                visible: row.head
                anchors { left: parent.left; leftMargin: 8; right: state.left; bottom: parent.bottom; bottomMargin: 5 }
                elide: Text.ElideRight
                text: (row.modelData.head ?? "") + (row.modelData.account?.looks ? " · " + qsTr("only to read") : "")
                textFormat: Text.PlainText
                color: Theme.dim
                font.pixelSize: 11
                font.weight: Font.DemiBold
            }
            Rectangle {
                visible: !row.head && !row.task
                x: 8
                anchors.verticalCenter: parent.verticalCenter
                width: 16
                height: 16
                radius: 5
                readonly property color its: row.modelData.color ?? "transparent"
                color: row.modelData.hidden ? "transparent" : its
                border.width: 1.5
                border.color: its
                Glyph { visible: !row.modelData.hidden; anchors.centerIn: parent; size: 13; name: "check"; color: "#ffffff" }
            }
            Text {
                visible: !row.head
                anchors { left: parent.left; leftMargin: 32; right: state.left; verticalCenter: parent.verticalCenter }
                elide: Text.ElideRight
                text: (row.task ? row.modelData.title : row.modelData.name) ?? ""
                textFormat: Text.PlainText
                color: row.modelData.hidden ? Theme.dim : Theme.text
                font.pixelSize: 13
            }
            MouseArea {
                id: over
                property point from
                property bool moving: false
                anchors.fill: parent
                hoverEnabled: true
                preventStealing: row.task
                acceptedButtons: Qt.LeftButton | Qt.RightButton
                cursorShape: moving ? Qt.ClosedHandCursor : Qt.ArrowCursor
                onPressed: mouse => { from = Qt.point(mouse.x, mouse.y); moving = false; }
                onPositionChanged: mouse => { // a task goes to the day where it is let go; over a narrow window there is no day to see
                    if (row.task && !side.app.compact && (pressedButtons & Qt.LeftButton) && (moving || Math.hypot(mouse.x - from.x, mouse.y - from.y) > 6)) {
                        moving = true;
                        side.app.carry(row.modelData, mapToItem(null, mouse.x, mouse.y));
                    }
                }
                onReleased: if (moving) side.app.land()
                onCanceled: { moving = false; side.app.carried = side.app.spot = null; }
                onClicked: mouse => { if (moving) return; mouse.button === Qt.RightButton ? row.menu(mouse) : row.head ? 0 : row.task ? side.app.look(row.modelData) : side.toggle(row.modelData); }
            }
            Check { visible: row.task; x: 8; anchors.verticalCenter: parent.verticalCenter; tint: row.modelData.color ?? Theme.dim; label: qsTr("Done: %1").arg(row.modelData.title ?? ""); onToggled: side.app.done(row.modelData) }
            Row {
                id: state
                anchors { right: parent.right; rightMargin: 2; verticalCenter: parent.verticalCenter; verticalCenterOffset: row.head ? 3 : 0 }
                Glyph { visible: !row.head && row.modelData.readOnly === true; anchors.verticalCenter: parent.verticalCenter; size: 13; name: row.modelData.gone ? "cloud-off" : row.modelData.kind === "ics" ? "rss-feed" : "lock"; color: Theme.faint }
                GlyphButton {
                    visible: row.head && !!row.modelData.account
                    size: 15
                    glyph: row.trouble === "offline" ? "cloud-off" : row.trouble ? "sync-problem" : "sync"
                    spinning: row.modelData.account?.state === "syncing"
                    tint: row.trouble && row.trouble !== "offline" ? Theme.warning : Theme.dim
                    label: row.modelData.account?.problem || (row.modelData.account?.last ? qsTr("Synchronized: %1").arg(side.mirror.moment(row.modelData.account.last)) : qsTr("Synchronize"))
                    onClicked: row.trouble === "password" ? side.app.password(row.modelData.account) : side.mirror.act("SyncNow")
                }
                GlyphButton { visible: (over.containsMouse || hovered || row.activeFocus) && !row.modelData.extra && (!row.head || !!row.modelData.account); property bool hovered: false; activeFocusOnTab: false; HoverHandler { onHoveredChanged: parent.hovered = hovered } size: 16; glyph: "more-horiz"; label: qsTr("More"); onClicked: row.menu({ x: row.width - 20, y: row.height }) }
            }
        }
    }
    Thumb { list: list }
    PillButton { anchors { left: parent.left; bottom: parent.bottom } implicitHeight: 30; glyph: "add"; text: qsTr("Calendar"); onClicked: side.app.addMenu(mapToItem(null, 0, -210)) }
}
