// SPDX-License-Identifier: GPL-3.0-or-later
import QtQuick

// What a new one is.
Row {
    id: kind
    property bool task: false
    signal other
    spacing: 6
    Chip { enter: false; glyph: "event"; text: qsTr("Event"); set: !kind.task; tint: Theme.accent; onClicked: if (kind.task) kind.other() }
    Chip { enter: false; glyph: "task-alt"; text: qsTr("Task"); set: kind.task; tint: Theme.accent; onClicked: if (!kind.task) kind.other() }
}
