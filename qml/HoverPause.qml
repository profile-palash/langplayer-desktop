pragma ComponentBehavior: Bound
import QtQuick
import LangPlayer

// Pauses when the pointer has rested on subtitle text, and resumes only if that hover
// was what paused. A manual pause or play clears the flag so the two don't fight.
QtObject {
    id: hover

    property MpvItem player
    // Pointer is on a subtitle word.
    property bool textInside: false
    // Pointer is on a subtitle word, or the dictionary popup is open. The popup counts
    // wherever the pointer is, so travelling to it never counts as hover-out.
    readonly property bool inside: textInside || HoverHub.popupOpen
    property bool hoverPaused: false
    signal pausedByHover()
    property bool hold: false
    // mpv reports pause on a later event, after setPaused returns. One matching report is ours.
    property bool ownChange: false
    property bool ownTarget: false

    function setInside(on) {
        textInside = on
        sync()
    }

    function sync() {
        const on = inside
        if (on) {
            leaveTimer.stop()
            if (!committed)
                enterTimer.restart()
        } else {
            enterTimer.stop()
            if (committed || enterTimer.running)
                leaveTimer.restart()
        }
    }

    // Last hover state that was committed.
    property bool committed: false

    function commit(on) {
        committed = on
        if (!player)
            return
        if (on) {
            if (hold || player.paused)
                return
            ownChange = true
            ownTarget = true
            player.paused = true
            hoverPaused = true
            pausedByHover()
        } else {
            hold = false
            if (!hoverPaused)
                return
            ownChange = true
            ownTarget = false
            hoverPaused = false
            player.paused = false
        }
    }

    property Timer enterTimer: Timer {
        interval: 200
        onTriggered: hover.commit(true)
    }
    property Timer leaveTimer: Timer {
        interval: 200
        onTriggered: hover.commit(false)
    }

    // QtObject has no default property, so the watcher has to be a named property.
    property Connections popupWatch: Connections {
        target: HoverHub
        function onPopupOpenChanged() { hover.sync() }
    }

    property Connections pauseWatch: Connections {
        target: hover.player
        function onPausedChanged() {
            if (!hover.player)
                return
            if (hover.ownChange && hover.player.paused === hover.ownTarget) {
                hover.ownChange = false
                return
            }
            hover.ownChange = false
            hover.hoverPaused = false
            if (hover.inside)
                hover.hold = true
        }
    }
}
