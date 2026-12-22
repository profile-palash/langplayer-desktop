pragma Singleton
import QtQuick
import LangPlayer

QtObject {
    id: theme

    // "light", "dark", or "system" (follows the desktop's colour scheme).
    readonly property bool dark: Settings.themeMode === "dark"
                                 || (Settings.themeMode !== "light"
                                     && Application.styleHints.colorScheme !== Qt.ColorScheme.Light)

    readonly property color bg: dark ? "#12141b" : "#f4f6fa"
    readonly property color panel: dark ? "#1a1d26" : "#ffffff"
    readonly property color panel2: dark ? "#222632" : "#eef1f6"
    readonly property color raised: dark ? "#2a2f3c" : "#e1e6ee"
    readonly property color border: dark ? "#2c3240" : "#cfd6e0"
    readonly property color cyan: dark ? "#00bfff" : "#0077b6"
    readonly property color green: dark ? "#00e676" : "#008a45"
    readonly property color accent: dark ? "#b24bf3" : "#8a2fc9"
    readonly property color amber: dark ? "#ffc107" : "#9a6b00"
    readonly property color red: dark ? "#f44336" : "#c62828"
    readonly property color text: dark ? "#e6edf3" : "#1b1f27"
    readonly property color muted: dark ? "#8b949e" : "#5c6672"
    readonly property color activeRow: dark ? "#17283a" : "#d6ebf7"
    // Faint hover wash for flat pills.
    // Controls drawn over the video sit on a dark gradient in both themes.
    readonly property color overlayText: "#e6edf3"
    readonly property color overlayMuted: "#8b949e"
    readonly property color hoverWash: dark ? Qt.rgba(1, 1, 1, 0.05) : Qt.rgba(0, 0, 0, 0.05)
    readonly property int radius: 10
    readonly property string mono: Qt.platform.os === "windows" ? "Consolas"
                                  : Qt.platform.os === "osx" ? "Menlo" : "monospace"
}
