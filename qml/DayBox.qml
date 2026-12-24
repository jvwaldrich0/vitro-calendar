// SPDX-License-Identifier: GPL-3.0-or-later
import QtQuick

// A date to type or to choose.
TextBox {
    id: box
    required property var mirror
    required property var popup // DatePopup
    required property Item place // where the popup is in
    property string day // empty: none yet
    signal chosen(string day)
    onDayChanged: text = write()
    room: 24
    function write() { return day ? mirror.write(day, "short") : ""; }
    function read() {
        const found = text.trim() ? mirror.readDay(text, day || mirror.today) : "";
        if (found && found !== day)
            chosen(found);
        text = write();
    }
    input.onEditingFinished: read()
    GlyphButton { anchors { right: parent.right; rightMargin: 5; verticalCenter: parent.verticalCenter } activeFocusOnTab: false; glyph: "calendar-month"; label: qsTr("Choose the day"); onClicked: box.popup.show(box.day || box.mirror.today, mapToItem(box.place, -200, 30), day => box.chosen(day)) }
}
