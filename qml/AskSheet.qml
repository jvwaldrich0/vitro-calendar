// SPDX-License-Identifier: GPL-3.0-or-later
import QtQuick

// A question with its answers. Escape is none of them.
Sheet {
    id: sheet
    required property var app
    property string text
    property var answers: [] // [{ name, note, glyph, danger, act }]
    z: 40
    light: true
    cardWidth: 420
    onDismissed: app.rest()
    function ask(title, text, answers, glyph) {
        sheet.title = title;
        sheet.text = text;
        sheet.answers = answers;
        sheet.glyph = glyph ?? "";
        open = true;
    }
    Text { visible: text !== ""; width: parent.width; wrapMode: Text.Wrap; lineHeight: 1.12; text: sheet.text; textFormat: Text.PlainText; color: Theme.dim; font.pixelSize: 13 }
    Repeater {
        id: all
        model: sheet.answers
        Rectangle {
            id: answer
            required property var modelData
            required property int index
            function choose() { sheet.open = false; sheet.app.rest(); modelData.act(); }
            width: parent.width
            height: Math.max(42, words.height + 20)
            radius: 12
            color: area.containsMouse ? Theme.hover : Theme.action
            border.width: activeFocus ? 2 : 0
            border.color: Theme.accent
            activeFocusOnTab: true
            Component.onCompleted: if (index === 0) Qt.callLater(() => answer?.forceActiveFocus())
            Accessible.role: Accessible.Button
            Accessible.name: modelData.name
            Accessible.description: modelData.note ?? ""
            Accessible.onPressAction: choose()
            Keys.onReturnPressed: choose()
            Keys.onEnterPressed: choose()
            Keys.onSpacePressed: choose()
            Keys.onDownPressed: all.itemAt(index + 1)?.forceActiveFocus()
            Keys.onUpPressed: all.itemAt(index - 1)?.forceActiveFocus()
            Glyph { visible: name !== ""; x: 13; anchors.verticalCenter: parent.verticalCenter; size: 17; name: answer.modelData.glyph ?? ""; color: answer.modelData.danger ? Theme.danger : Theme.dim }
            Column {
                id: words
                x: answer.modelData.glyph ? 40 : 14
                width: parent.width - x - 12
                anchors.verticalCenter: parent.verticalCenter
                spacing: 2
                Text { width: parent.width; wrapMode: Text.Wrap; text: answer.modelData.name; textFormat: Text.PlainText; color: answer.modelData.danger ? Theme.danger : Theme.text; font.pixelSize: 13; font.weight: Font.Medium }
                Text { visible: text !== ""; width: parent.width; wrapMode: Text.Wrap; text: answer.modelData.note ?? ""; textFormat: Text.PlainText; color: Theme.dim; font.pixelSize: 11 }
            }
            MouseArea { id: area; anchors.fill: parent; hoverEnabled: true; onClicked: answer.choose() }
        }
    }
    buttons: PillButton { text: qsTr("Cancel"); onClicked: sheet.dismiss() }
}
