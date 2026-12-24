// SPDX-License-Identifier: GPL-3.0-or-later
pragma Singleton
import QtQuick

// Follows the color scheme of the system. The glass is the window color, tinted enough
// for a bright wallpaper not to wash it out.
QtObject {
    readonly property SystemPalette palette: SystemPalette {}
    readonly property bool dark: palette.window.hslLightness < 0.5
    readonly property color text: palette.windowText
    readonly property color dim: Qt.alpha(text, 0.58)
    readonly property color faint: Qt.alpha(text, 0.34)
    readonly property color accent: palette.highlight
    readonly property color warning: dark ? "#ff9f0a" : "#c25e00"
    readonly property color danger: dark ? "#ff5d55" : "#d92d20"
    readonly property color good: dark ? "#32d15a" : "#1c9a3f"
    readonly property color sheet: dark ? Qt.lighter(palette.window, 1.12) : palette.window
    readonly property color field: dark ? Qt.rgba(1, 1, 1, 0.06) : Qt.rgba(1, 1, 1, 0.75)
    readonly property color line: dark ? Qt.rgba(1, 1, 1, 0.1) : Qt.rgba(0, 0, 0, 0.1)
    readonly property color popup: dark ? Qt.lighter(palette.window, 1.35) : "#ffffff"
    readonly property color action: dark ? Qt.rgba(1, 1, 1, 0.055) : Qt.rgba(0, 0, 0, 0.055)
    readonly property color row: dark ? Qt.rgba(1, 1, 1, 0.03) : Qt.rgba(1, 1, 1, 0.42)
    readonly property color hover: dark ? Qt.rgba(1, 1, 1, 0.08) : Qt.rgba(0, 0, 0, 0.06)

    readonly property color card: dark ? Qt.rgba(1, 1, 1, 0.055) : Qt.rgba(1, 1, 1, 0.62)
    readonly property color edge: dark ? Qt.rgba(1, 1, 1, 0.07) : Qt.rgba(0, 0, 0, 0.06)
    readonly property color track: dark ? Qt.rgba(1, 1, 1, 0.1) : Qt.rgba(0, 0, 0, 0.08)

    property int weekStart: 1 // Monday
    property real pace: 1 // of the animations, 0 is none
    readonly property int quick: 120 * pace
    readonly property int calm: 200 * pace
    readonly property int slow: 260 * pace

    function side() { return dark ? Qt.rgba(1, 1, 1, 0.035) : Qt.rgba(1, 1, 1, 0.35); }
    function glass(blur) {
        if (!blur)
            return palette.window;
        return dark ? Qt.alpha(Qt.darker(palette.window, 1.6), 0.88) : Qt.alpha(palette.window, 0.8);
    }
}
