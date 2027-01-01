pragma Singleton
import QtQuick
import LangPlayer

QtObject {
    id: theme

    // A theme add-on (#150) changes colours and font only. When one is
    // chosen, its variant decides dark or light and its colours replace
    // the tokens below; any token the theme leaves out (or that core
    // dropped as unreadable) keeps the built-in colour for that mode.
    // Layout, icon shapes, and radius never come from a theme: existing
    // icons simply take these colours where they already use them.
    readonly property var activeTheme: Plugins.activeTheme
    readonly property bool themed: !!(activeTheme && activeTheme.id)
    readonly property var themeColors: themed ? activeTheme.colors : ({})
    readonly property string fontFamily: themed ? (activeTheme.fontFamily || "") : ""
    // A glass variant (#150) makes its surfaces translucent over a
    // liquid-glass main background: a bit opaque, tinted, with a subtle
    // gradient and highlight only. No image, wash shapes, layout, shape,
    // or icon change.
    readonly property bool glassVariant: themed && activeTheme.glass === true

    // "light", "dark", or "system" (follows the desktop's colour scheme).
    // A chosen theme's variant wins over this until Default is chosen again.
    readonly property bool dark: themed ? activeTheme.mode === "dark"
                                 : Settings.themeMode === "dark"
                                   || (Settings.themeMode !== "light"
                                       && Application.styleHints.colorScheme !== Qt.ColorScheme.Light)

    function token(name, fallback) {
        return themeColors[name] !== undefined ? themeColors[name] : fallback
    }

    function mix(a, b, amount, alpha) {
        return Qt.rgba(a.r + (b.r - a.r) * amount,
                       a.g + (b.g - a.g) * amount,
                       a.b + (b.b - a.b) * amount, alpha)
    }

    // Clean monochrome glass: one grey scale, strong text contrast in both
    // themes, translucent fills instead of borders and separator lines.
    // Muted text stays readable at small sizes (about 7:1 on the background);
    // the named greys below are emphasis steps, not colours.
    readonly property color bg: token("bg", dark ? "#101010" : "#e9e9e9")
    readonly property color panel: token("panel", dark ? "#1e1e1e" : "#ffffff")
    readonly property color panel2: token("panel2", dark ? "#2a2a2a" : "#f4f4f4")
    readonly property color raised: token("raised", dark ? "#383838" : "#dcdcdc")
    readonly property color border: token("border", dark ? "#4d4d4d" : "#b5b5b5")
    readonly property color cyan: token("cyan", dark ? "#d6d6d6" : "#383838")
    readonly property color green: token("green", dark ? "#f0f0f0" : "#1f1f1f")
    readonly property color accent: token("accent", dark ? "#e8e8e8" : "#111111")
    readonly property color amber: token("amber", dark ? "#ffffff" : "#111111")
    readonly property color red: token("red", dark ? "#ffffff" : "#000000")
    readonly property color text: token("text", dark ? "#ffffff" : "#111111")
    readonly property color muted: token("muted", dark ? "#c4c4c4" : "#4a4a4a")
    readonly property color activeRow: token("activeRow", dark ? "#2e2e2e" : "#dedede")
    // Controls drawn over the video sit on a dark gradient in both themes.
    readonly property color overlayText: token("overlayText", "#ffffff")
    readonly property color overlayMuted: token("overlayMuted", "#d0d0d0")
    // Part-by-part subtitle flow segments under the video: darker parts on
    // the light background, lighter parts on the dark background.
    readonly property color cueSegment: token("cueSegment",
                                              dark ? Qt.rgba(1, 1, 1, 0.45) : Qt.rgba(0, 0, 0, 0.38))
    readonly property color cueActive: token("cueActive", dark ? "#ffffff" : "#111111")
    // Faint hover wash for flat pills.
    readonly property color hoverWash: token("hoverWash",
                                             dark ? Qt.rgba(1, 1, 1, 0.09) : Qt.rgba(0, 0, 0, 0.07))
    // Liquid glass: translucent fills that read on the background and on
    // panels alike, stronger when selected or hovered. No borders needed.
    readonly property color glass: token("glass", dark ? Qt.rgba(1, 1, 1, 0.09) : Qt.rgba(0, 0, 0, 0.06))
    readonly property color glassStrong: token("glassStrong",
                                               dark ? Qt.rgba(1, 1, 1, 0.18) : Qt.rgba(0, 0, 0, 0.13))
    // Cinema top-bar groups float over the picture: a stronger translucent
    // pill behind the normal theme text, light in light mode and dark in
    // dark mode, so the groups stay readable over bright/busy video.
    readonly property color cinemaPill: token("cinemaPill",
                                              dark ? Qt.rgba(0, 0, 0, 0.55) : Qt.rgba(1, 1, 1, 0.72))
    // Eye-catching translation colour, readable on light and dark backgrounds.
    readonly property color translation: token("translation", dark ? "#ffb74d" : "#b34700")
    readonly property color translationOverlay: token("translationOverlay", "#ffcc66")
    // Hover dictionary: inverse of the background so it always stands out.
    readonly property color tooltipBg: token("tooltipBg", dark ? "#f5f5f5" : "#1c1c1c")
    readonly property color tooltipText: token("tooltipText", dark ? "#111111" : "#ffffff")
    // Main glass background: mostly opaque so text stays clear, with
    // just enough tint/gradient/highlight to feel like liquid glass.
    readonly property color glassBgTop: mix(bg, accent, 0.10, 0.94)
    readonly property color glassBgMid: mix(bg, panel2, 0.35, 0.96)
    readonly property color glassBgBottom: mix(bg, cyan, 0.06, 0.98)
    readonly property color glassHighlight: Qt.rgba(1, 1, 1, dark ? 0.07 : 0.16)
    readonly property int radius: 12
    // Spacing and sizes. Never come from a theme.
    readonly property int spaceXs: 4
    readonly property int spaceS: 8
    readonly property int spaceM: 12
    readonly property int spaceL: 16
    readonly property int spaceXl: 24
    readonly property int controlHeight: 36
    readonly property int rowHeight: 52
    readonly property int controlRadius: 8
    readonly property int navWidth: 200
    readonly property int fieldWidth: 240
    readonly property int fontTitle: 18
    readonly property int fontBody: 14
    readonly property int fontHint: 13
    // Numbers and timecodes keep the system mono font in every theme, so
    // they stay aligned; the theme font carries the rest of the text.
    readonly property string mono: Qt.platform.os === "windows" ? "Consolas"
                                  : Qt.platform.os === "osx" ? "Menlo" : "monospace"
}
