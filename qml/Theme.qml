pragma Singleton
import QtQuick
import LangPlayer

QtObject {
    id: theme

    // "light", "dark", or "system" (follows the desktop's colour scheme).
    readonly property bool dark: Settings.themeMode === "dark"
                                 || (Settings.themeMode !== "light"
                                     && Application.styleHints.colorScheme !== Qt.ColorScheme.Light)

    // Clean monochrome glass: one grey scale, strong text contrast in both
    // themes, translucent fills instead of borders and separator lines.
    // Muted text stays readable at small sizes (about 7:1 on the background);
    // the named greys below are emphasis steps, not colours.
    readonly property color bg: dark ? "#101010" : "#e9e9e9"
    readonly property color panel: dark ? "#1e1e1e" : "#ffffff"
    readonly property color panel2: dark ? "#2a2a2a" : "#f4f4f4"
    readonly property color raised: dark ? "#383838" : "#dcdcdc"
    readonly property color border: dark ? "#4d4d4d" : "#b5b5b5"
    readonly property color cyan: dark ? "#d6d6d6" : "#383838"
    readonly property color green: dark ? "#f0f0f0" : "#1f1f1f"
    readonly property color accent: dark ? "#e8e8e8" : "#111111"
    readonly property color amber: dark ? "#ffffff" : "#111111"
    readonly property color red: dark ? "#ffffff" : "#000000"
    readonly property color text: dark ? "#ffffff" : "#111111"
    readonly property color muted: dark ? "#c4c4c4" : "#4a4a4a"
    readonly property color activeRow: dark ? "#2e2e2e" : "#dedede"
    // Controls drawn over the video sit on a dark gradient in both themes.
    readonly property color overlayText: "#ffffff"
    readonly property color overlayMuted: "#d0d0d0"
    // Part-by-part subtitle flow segments under the video: darker parts on
    // the light background, lighter parts on the dark background.
    readonly property color cueSegment: dark ? Qt.rgba(1, 1, 1, 0.45) : Qt.rgba(0, 0, 0, 0.38)
    readonly property color cueActive: dark ? "#ffffff" : "#111111"
    // Faint hover wash for flat pills.
    readonly property color hoverWash: dark ? Qt.rgba(1, 1, 1, 0.09) : Qt.rgba(0, 0, 0, 0.07)
    // Liquid glass: translucent fills that read on the background and on
    // panels alike, stronger when selected or hovered. No borders needed.
    readonly property color glass: dark ? Qt.rgba(1, 1, 1, 0.09) : Qt.rgba(0, 0, 0, 0.06)
    readonly property color glassStrong: dark ? Qt.rgba(1, 1, 1, 0.18) : Qt.rgba(0, 0, 0, 0.13)
    // Cinema top-bar groups float over the picture: a stronger translucent
    // pill behind the normal theme text, light in light mode and dark in
    // dark mode, so the groups stay readable over bright/busy video.
    readonly property color cinemaPill: dark ? Qt.rgba(0, 0, 0, 0.55) : Qt.rgba(1, 1, 1, 0.72)
    // Eye-catching translation colour, readable on light and dark backgrounds.
    readonly property color translation: dark ? "#ffb74d" : "#b34700"
    readonly property color translationOverlay: "#ffcc66"
    // Hover dictionary: inverse of the background so it always stands out.
    readonly property color tooltipBg: dark ? "#f5f5f5" : "#1c1c1c"
    readonly property color tooltipText: dark ? "#111111" : "#ffffff"
    readonly property int radius: 12
    readonly property string mono: Qt.platform.os === "windows" ? "Consolas"
                                  : Qt.platform.os === "osx" ? "Menlo" : "monospace"
}
