pragma Singleton
import QtQuick

QtObject {
    readonly property color bg: "#12141b"
    readonly property color panel: "#1a1d26"
    readonly property color panel2: "#222632"
    readonly property color raised: "#2a2f3c"
    readonly property color border: "#2c3240"
    readonly property color cyan: "#00bfff"
    readonly property color green: "#00e676"
    readonly property color accent: "#b24bf3"
    readonly property color amber: "#ffc107"
    readonly property color red: "#f44336"
    readonly property color text: "#e6edf3"
    readonly property color muted: "#8b949e"
    readonly property color activeRow: "#17283a"
    readonly property int radius: 10
    readonly property string mono: Qt.platform.os === "windows" ? "Consolas"
                                  : Qt.platform.os === "osx" ? "Menlo" : "monospace"
}
