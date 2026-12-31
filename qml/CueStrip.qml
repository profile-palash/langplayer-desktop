import QtQuick
import QtQuick.Controls
import LangPlayer

// Subtitles from 10 s before to 20 s after the playhead; click one to jump to it.
Item {
    id: strip

    property Session session
    property MpvItem player
    readonly property real beforeMs: 10000
    readonly property real spanMs: 30000

    Canvas {
        id: canvas
        anchors.fill: parent
        renderStrategy: Canvas.Cooperative

        onPaint: {
            const ctx = getContext("2d")
            ctx.reset()
            if (!strip.player || !strip.session)
                return
            const from = strip.player.position * 1000 - strip.beforeMs
            const cues = strip.session.cuesBetween(from, from + strip.spanMs)
            for (let i = 0; i < cues.length; ++i) {
                const c = cues[i]
                const x = (c.startMs - from) / strip.spanMs * width
                const w = Math.max(3, (c.endMs - c.startMs) / strip.spanMs * width - 2)
                ctx.fillStyle = c.index === strip.session.activeIndex ? Theme.cueActive : Theme.cueSegment
                ctx.fillRect(x, 4, w, height - 8)
            }
            ctx.fillStyle = Theme.cueActive
            ctx.fillRect(strip.beforeMs / strip.spanMs * width - 1, 0, 2, height)
        }
    }

    // The playhead crosses this 30 s strip slowly (about 3 px per
    // 100 ms at full width), but positionChanged can fire far more
    // often than that. Cap position-driven repaints at one per 50 ms
    // with a trailing paint, so the strip never lags behind (#180);
    // active-cue and theme changes below still paint at once.
    Timer {
        id: paintThrottle
        interval: 50
        onTriggered: canvas.requestPaint()
    }
    Connections {
        target: strip.player
        function onPositionChanged() {
            if (!paintThrottle.running)
                paintThrottle.start()
        }
    }
    Connections {
        target: Theme
        function onDarkChanged() { canvas.requestPaint() }
    }
    Connections {
        target: strip.session
        function onActiveCueChanged() { canvas.requestPaint() }
    }

    TapHandler {
        onTapped: point => {
            const ms = strip.player.position * 1000 - strip.beforeMs + point.position.x / strip.width * strip.spanMs
            const index = strip.session.cueIndexAt(ms)
            if (index >= 0)
                strip.session.seekToCue(index)
        }
    }
    HoverHandler { cursorShape: Qt.PointingHandCursor }

    ToolTip.visible: tipHover.hovered
    ToolTip.delay: 800
    ToolTip.text: qsTr("Subtitles around now — click one to jump to it")
    HoverHandler { id: tipHover }
}
