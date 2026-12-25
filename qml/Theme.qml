pragma Singleton
import QtQuick
import LangPlayer

QtObject {
    id: theme

    // "light", "dark", or "system" (follows the desktop's colour scheme).
    readonly property bool dark: Settings.themeMode === "dark"
                                 || (Settings.themeMode !== "light"
                                     && Application.styleHints.colorScheme !== Qt.ColorScheme.Light)

    readonly property color bg: dark ? "#111111" : "#f5f5f5"
    readonly property color panel: dark ? "#1c1c1c" : "#ffffff"
    readonly property color panel2: dark ? "#262626" : "#eeeeee"
    readonly property color raised: dark ? "#333333" : "#e0e0e0"
    readonly property color border: dark ? "#333333" : "#d0d0d0"
    readonly property color cyan: dark ? "#888888" : "#666666"
    readonly property color green: dark ? "#cccccc" : "#444444"
    readonly property color accent: dark ? "#555555" : "#111111"
    readonly property color amber: dark ? "#dddddd" : "#333333"
    readonly property color red: dark ? "#ffffff" : "#000000"
    readonly property color text: dark ? "#ffffff" : "#111111"
    readonly property color muted: dark ? "#aaaaaa" : "#666666"
    readonly property color activeRow: dark ? "#2a2a2a" : "#e8e8e8"
    // Faint hover wash for flat pills.
    // Controls drawn over the video sit on a dark gradient in both themes.
    readonly property color overlayText: "#ffffff"
    readonly property color overlayMuted: "#aaaaaa"
    readonly property color hoverWash: dark ? Qt.rgba(1, 1, 1, 0.05) : Qt.rgba(0, 0, 0, 0.05)
    // Liquid glass: one uniform background everywhere, translucent fills, no borders.
    readonly property color glass: dark ? Qt.rgba(1, 1, 1, 0.06) : Qt.rgba(1, 1, 1, 0.55)
    readonly property color glassStrong: dark ? Qt.rgba(1, 1, 1, 0.12) : Qt.rgba(1, 1, 1, 0.8)
    // Eye-catching translation colour, readable on light and dark backgrounds.
    readonly property color translation: dark ? "#ffb74d" : "#b34700"
    readonly property color translationOverlay: "#ffcc66"
    // Hover dictionary: inverse of the background so it always stands out.
    readonly property color tooltipBg: dark ? "#f5f5f5" : "#1c1c1c"
    readonly property color tooltipText: dark ? "#111111" : "#ffffff"
    readonly property int radius: 10
    readonly property string mono: Qt.platform.os === "windows" ? "Consolas"
                                  : Qt.platform.os === "osx" ? "Menlo" : "monospace"
}
