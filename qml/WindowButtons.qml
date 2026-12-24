// SPDX-License-Identifier: GPL-3.0-or-later
import QtQuick
import QtQuick.Shapes
import QtQuick.Window

// Close, minimize and maximize, the same as in the rest of Vitro.
Row {
    id: buttons
    required property Window window
    spacing: 8
    readonly property bool maximized: window.visibility === Window.Maximized
    readonly property real ratio: Screen.devicePixelRatio
    HoverHandler { id: hover }

    // to whole pixels of the screen, so that the three look the same
    function snap(size: real): real {
        return Math.round(size * ratio) / ratio;
    }

    // Without a GPU a Rectangle is cut to whole pixels, and this small it isn't round at 125%.
    component Drawing: Shape {
        antialiasing: true
        preferredRendererType: Shape.CurveRenderer
    }

    Repeater {
        model: [{ color: "#ff5f57", name: qsTr("Close") }, { color: "#febc2e", name: qsTr("Minimize") }, { color: "#28c840", name: qsTr("Maximize") }]
        Item {
            id: button
            required property int index
            required property var modelData
            width: 13
            height: 13
            readonly property color base: buttons.window.active || hover.hovered ? modelData.color : Theme.dark ? "#5f5f63" : "#cdcdd1"
            Accessible.role: Accessible.Button
            Accessible.name: modelData.name
            Accessible.onPressAction: act()
            function act() {
                if (index === 0)
                    buttons.window.close();
                else if (index === 1)
                    buttons.window.showMinimized();
                else if (buttons.maximized)
                    buttons.window.showNormal();
                else
                    buttons.window.showMaximized();
            }
            Item {
                id: dot
                readonly property real middle: width / 2
                x: buttons.snap(buttons.x + button.x) - buttons.x - button.x
                y: buttons.snap(buttons.y + button.y) - buttons.y - button.y
                width: buttons.snap(13)
                height: width
                Drawing {
                    anchors.fill: parent
                    ShapePath {
                        strokeWidth: -1
                        fillColor: area.pressed ? Qt.darker(button.base, 1.2) : button.base
                        PathAngleArc { centerX: dot.middle; centerY: dot.middle; radiusX: dot.middle; radiusY: dot.middle; sweepAngle: 360 }
                    }
                }
                Drawing {
                    anchors.fill: parent
                    visible: hover.hovered
                    ShapePath {
                        strokeWidth: 1.3
                        strokeColor: Qt.rgba(0, 0, 0, 0.6)
                        fillColor: "transparent"
                        capStyle: ShapePath.RoundCap
                        PathSvg {
                            readonly property real m: dot.middle
                            path: button.index === 0 ? `M${m - 2.6} ${m - 2.6}L${m + 2.6} ${m + 2.6}M${m + 2.6} ${m - 2.6}L${m - 2.6} ${m + 2.6}`
                                : `M${m - 3.2} ${m}H${m + 3.2}` + (button.index === 2 && !buttons.maximized ? `M${m} ${m - 3.2}V${m + 3.2}` : "")
                        }
                    }
                }
            }
            MouseArea {
                id: area
                anchors.fill: parent
                anchors.margins: -3
                onClicked: button.act()
            }
        }
    }
}
