// SPDX-License-Identifier: GPL-3.0-or-later
import QtQuick

// An event that was changed on both sides, one beside the other.
Sheet {
    id: sheet
    required property var app
    property var conflict: ({ mine: {}, theirs: {} })
    glyph: "merge"
    light: true
    cardWidth: 560
    title: qsTr("Changed here and on the server")
    onDismissed: app.rest()
    function show(conflict) { sheet.conflict = conflict; open = true; }
    function choose(how) { open = false; app.rest(); app.mirror.act("Resolve", [conflict.id, how], () => app.toast(how === "both" ? qsTr("Both were kept") : qsTr("Saved"))); }
    component Version: Rectangle {
        id: version
        property string name
        property var event: ({})
        property var other: ({})
        readonly property bool gone: !!event.gone || !event.start
        width: (parent.width - 10) / (parent.columns ?? 2)
        height: inside.height + 24
        radius: 14
        color: Theme.row
        border.color: Theme.edge
        function text(event, what) { return what === "when" ? Say.when(event) : what === "repeat" ? (event.repeats ? Say.repeat(event.repeat, event.start) : "") : event[what] ?? ""; }
        Column {
            id: inside
            x: 14
            y: 12
            width: parent.width - 28
            spacing: 5
            Text { text: version.name; color: Theme.dim; font.pixelSize: 11; font.weight: Font.DemiBold }
            Text { visible: version.gone; width: parent.width; wrapMode: Text.Wrap; text: qsTr("Deleted"); color: Theme.danger; font.pixelSize: 13 }
            Repeater {
                model: version.gone ? [] : ["title", "when", "place", "repeat", "notes"]
                Text { // what differs stands out
                    required property string modelData
                    readonly property string mine: version.text(version.event, modelData)
                    readonly property bool same: !version.other.start || mine === version.text(version.other, modelData)
                    visible: mine !== ""
                    width: parent.width
                    wrapMode: Text.Wrap
                    maximumLineCount: modelData === "notes" ? 6 : 3
                    elide: Text.ElideRight
                    text: modelData === "title" ? Say.title(version.event) : mine
                    textFormat: Text.PlainText
                    color: same ? Theme.dim : Theme.text
                    font.pixelSize: 13
                    font.weight: same ? Font.Normal : Font.DemiBold
                }
            }
        }
    }
    Grid {
        width: parent.width
        columns: width < 420 ? 1 : 2
        spacing: 10
        Version { name: qsTr("Here"); event: sheet.conflict.mine ?? {}; other: sheet.conflict.theirs ?? {} }
        Version { name: qsTr("On the server"); event: sheet.conflict.theirs ?? {}; other: sheet.conflict.mine ?? {} }
    }
    buttons: [
        PillButton { primary: true; text: qsTr("Keep both"); onClicked: sheet.choose("both") },
        PillButton { text: qsTr("The one of the server"); onClicked: sheet.choose("theirs") },
        PillButton { text: qsTr("The one of here"); onClicked: sheet.choose("mine") }
    ]
}
