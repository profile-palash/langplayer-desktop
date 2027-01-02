import QtQuick
import QtQuick.Controls
import QtQuick.Controls.Material
import QtQuick.Layouts
import LangPlayer

Item {
    id: stage

    property Session session
    property bool fullscreen: false
    property bool overlaySubtitles: false
    property bool rounded: false
    property bool subtitlesVisible: true
    readonly property MpvItem player: mpv
    readonly property bool menuOpen: controls.menuOpen
    property bool controlsShown: true

    readonly property var mediaKind: {
        const result = { audio: false, cover: false }
        if (!stage.session || !stage.session.hasMedia)
            return result
        let audio = false
        let video = false
        let cover = false
        const tracks = mpv.tracks || []
        for (let i = 0; i < tracks.length; ++i) {
            const t = tracks[i]
            const art = t.albumart === true || t["albumart"] === true
            if (t.type === "audio")
                audio = true
            else if (t.type === "video") {
                if (art) {
                    if (t.selected !== false)
                        cover = true
                } else
                    video = true
            }
        }
        if (stage.session.podcast) {
            result.audio = !video || !stage.session.loaded
            result.cover = result.audio && cover && stage.session.loaded
            return result
        }
        if (stage.session.loaded && (audio || video)) {
            result.audio = audio && !video
            result.cover = result.audio && cover
            return result
        }
        let path = stage.session.location || ""
        if (/^https?:/i.test(path))
            path = path.split(/[?#]/)[0]
        const match = path.match(/\.([a-z0-9]+)$/i)
        const ext = match ? match[1].toLowerCase() : ""
        result.audio = ["mp3", "mka", "flac", "ogg", "oga", "opus", "wav", "m4a", "m4b", "aac", "wma", "aiff", "aif"].indexOf(ext) >= 0
        return result
    }
    readonly property bool audioOnly: mediaKind.audio
    readonly property bool showAudioCover: audioOnly && mediaKind.cover

    signal wordClicked(string word, point scenePos, int cueIndex)

    HoverPause {
        id: hoverPause
        player: mpv
        onPausedByHover: stage.showOsd(qsTr("Paused · move mouse away to resume"))
    }
    signal toggleFullscreenRequested()
    signal loadSubtitleRequested()
    signal loadTranslationRequested()
    signal subtitleSearchRequested()
    signal generateSubtitlesRequested()

    function showOsd(message, durationMs) {
        osdLabel.text = message
        osd.opacity = 1
        osdTimer.interval = durationMs || 1600
        osdTimer.restart()
    }

    function poke() {
        controlsShown = true
        hideTimer.restart()
    }

    Rectangle {
        anchors.fill: parent
        color: "black"
        radius: stage.rounded ? Theme.radius : 0
    }

    MpvItem {
        id: mpv
        x: stage.showAudioCover ? audioView.coverRect.x : 0
        y: stage.showAudioCover ? audioView.coverRect.y : 0
        width: stage.showAudioCover ? audioView.coverRect.width : stage.width
        height: stage.showAudioCover ? audioView.coverRect.height : stage.height
        z: stage.showAudioCover ? 2 : 0
    }

    Image {
        anchors.fill: parent
        z: 0
        visible: mpv.screenshotBackdrop.toString().length > 0 && stage.session.hasMedia
        source: mpv.screenshotBackdrop
        fillMode: Image.PreserveAspectFit
    }

    AudioStage {
        id: audioView
        objectName: "audioStage"
        anchors.fill: parent
        visible: stage.audioOnly
        z: 1
        session: stage.session
        player: mpv
        controlsHeight: controls.height
        cinema: stage.overlaySubtitles && !stage.fullscreen
        subtitlesActive: overlay.visible
        subtitleAreaHeight: overlay.visible ? overlay.height + 12 : 0
        cornerRadius: stage.rounded ? Theme.radius : 0
    }

    // Touchpad gestures on the video (Settings → Watching, on by default):
    // tap pauses/resumes, two-finger tap (right button from the touchpad)
    // repeats the subtitle, double tap toggles fullscreen, and swipe
    // left/right goes to the next/previous subtitle. Two-finger scroll
    // changes volume (up/down) and seeks (left/right); pinch enters/exits
    // fullscreen. Mouse drag left/right also goes to the next/previous
    // subtitle; otherwise the mouse just clicks to pause/resume and double
    // clicks for fullscreen, and mouse right click and wheel do nothing
    // here. With gestures off, a touchpad tap also just
    // pauses/resumes. This area sits under the subtitle words and the
    // control bar, so word clicks and buttons win.
    Item {
        z: 3
        id: gestureArea
        objectName: "gestureArea"
        anchors.fill: parent

        property real wheelX: 0
        property real wheelY: 0
        property bool swipeDone: false
        property bool pinchDone: false

        function togglePauseOsd() {
            const wasPlaying = !mpv.paused
            mpv.togglePause()
            stage.showOsd(wasPlaying ? qsTr("Paused · press Space to resume") : qsTr("Playing"))
        }
        function repeatOsd() {
            mpv.paused = false
            stage.session.repeatSubtitle()
            stage.showOsd(qsTr("Repeat subtitle"))
        }
        function stepOsd(direction) {
            mpv.paused = false
            stage.session.stepSubtitle(direction)
            stage.showOsd(direction < 0 ? qsTr("Previous subtitle") : qsTr("Next subtitle"))
        }

        HoverHandler {
            cursorShape: stage.controlsShown ? Qt.ArrowCursor : Qt.BlankCursor
            onPointChanged: stage.poke()
        }
        // Mouse: classic click pause/resume, double click fullscreen.
        TapHandler {
            acceptedDevices: PointerDevice.Mouse
            acceptedButtons: Qt.LeftButton
            onPressedChanged: if (pressed) stage.forceActiveFocus()
            onTapped: {
                stage.poke()
                gestureArea.togglePauseOsd()
            }
            onDoubleTapped: stage.toggleFullscreenRequested()
        }
        // Touchpad (and touchscreen): tap pause/resume, two-finger tap
        // repeat, double tap fullscreen.
        TapHandler {
            acceptedDevices: PointerDevice.TouchPad | PointerDevice.TouchScreen
            acceptedButtons: Qt.LeftButton | Qt.RightButton
            onPressedChanged: if (pressed) stage.forceActiveFocus()
            onTapped: stage.poke()
            onSingleTapped: (eventPoint, button) => {
                if (Settings.touchpadGestures && button === Qt.RightButton)
                    gestureArea.repeatOsd()
                else if (button === Qt.LeftButton)
                    gestureArea.togglePauseOsd()
            }
            onDoubleTapped: (eventPoint, button) => {
                if (button === Qt.LeftButton)
                    stage.toggleFullscreenRequested()
            }
        }
        DragHandler {
            objectName: "subtitleDragHandler"
            target: null
            acceptedDevices: PointerDevice.Mouse | PointerDevice.TouchPad | PointerDevice.TouchScreen
            enabled: Settings.touchpadGestures
            xAxis.enabled: true
            yAxis.enabled: false
            onActiveChanged: if (active) gestureArea.swipeDone = false
            onTranslationChanged: {
                if (gestureArea.swipeDone || Math.abs(translation.x) < 60)
                    return
                gestureArea.swipeDone = true
                gestureArea.stepOsd(translation.x < 0 ? 1 : -1)
            }
        }
        WheelHandler {
            acceptedDevices: PointerDevice.TouchPad
            enabled: Settings.touchpadGestures
            orientation: Qt.Horizontal | Qt.Vertical
            onWheel: event => {
                stage.poke()
                const dx = event.pixelDelta.x !== 0 ? event.pixelDelta.x / 50 : event.angleDelta.x / 120
                const dy = event.pixelDelta.y !== 0 ? event.pixelDelta.y / 50 : event.angleDelta.y / 120
                gestureArea.wheelX += dx
                gestureArea.wheelY += dy
                while (gestureArea.wheelY >= 1 || gestureArea.wheelY <= -1) {
                    const step = gestureArea.wheelY > 0 ? 1 : -1
                    gestureArea.wheelY -= step
                    mpv.volume = Math.max(0, Math.min(130, mpv.volume + step * 5))
                    mpv.muted = false
                    stage.showOsd(qsTr("Volume %1%").arg(Math.round(mpv.volume)))
                }
                while (gestureArea.wheelX >= 1 || gestureArea.wheelX <= -1) {
                    const step = gestureArea.wheelX > 0 ? 1 : -1
                    gestureArea.wheelX -= step
                    mpv.seekBy(step * 5)
                    stage.showOsd((step > 0 ? "+" : "") + qsTr("%1 s").arg(step * 5))
                }
                event.accepted = true
            }
        }
        PinchHandler {
            target: null
            enabled: Settings.touchpadGestures
            onActiveChanged: if (active) gestureArea.pinchDone = false
            onActiveScaleChanged: {
                if (gestureArea.pinchDone)
                    return
                if (activeScale > 1.15 && !stage.fullscreen) {
                    gestureArea.pinchDone = true
                    stage.showOsd(qsTr("Fullscreen"))
                    stage.toggleFullscreenRequested()
                } else if (activeScale < 0.85 && stage.fullscreen) {
                    gestureArea.pinchDone = true
                    stage.toggleFullscreenRequested()
                }
            }
        }
    }

    Timer {
        id: hideTimer
        interval: 2500
        onTriggered: {
            if (!mpv.paused && !stage.menuOpen && !controls.hovered && !stage.audioOnly)
                stage.controlsShown = false
        }
    }
    Connections {
        target: mpv
        function onPausedChanged() { stage.poke() }
    }
    Connections {
        target: stage
        function onAudioOnlyChanged() { stage.poke() }
    }

    // Subtitles on the picture (Cinema layout and fullscreen).
    Column {
        z: 3
        id: overlay
        anchors.horizontalCenter: parent.horizontalCenter
        anchors.bottom: parent.bottom
        anchors.bottomMargin: stage.controlsShown ? controls.height + 12 : 40
        width: parent.width * 0.86
        spacing: 4
        visible: stage.overlaySubtitles && stage.subtitlesVisible
                 && (stage.session.activeText.length > 0 || stage.session.activeTranslation.length > 0)

        Behavior on anchors.bottomMargin { NumberAnimation { duration: 150 } }

        Rectangle {
            anchors.horizontalCenter: parent.horizontalCenter
            visible: stage.session.activeText.length > 0
            width: Math.min(parent.width, overlayText.implicitWidth + 28)
            height: overlayText.implicitHeight + 12
            radius: 6
            color: Qt.rgba(0, 0, 0, 0.62)
            WordText {
                id: overlayText
                anchors.centerIn: parent
                width: Math.min(implicitWidth, overlay.width - 28)
                session: stage.session
                source: stage.session.activeText
                color: "white"
                font.pixelSize: Math.round((stage.audioOnly && stage.height < 360 ? 18 : Math.max(22, stage.height * 0.042)) * Settings.subtitleScale)
                horizontalAlignment: Text.AlignHCenter
                onWordClicked: (word, pos) => stage.wordClicked(word, pos, stage.session.activeIndex)
                onTextHoverChanged: inside => hoverPause.setInside(stage.overlaySubtitles && inside)
            }
        }
        Rectangle {
            anchors.horizontalCenter: parent.horizontalCenter
            visible: stage.session.activeTranslation.length > 0
            width: Math.min(parent.width, transLabel.implicitWidth + 24)
            height: transLabel.implicitHeight + 8
            radius: 6
            color: Qt.rgba(0, 0, 0, 0.55)
            Label {
                id: transLabel
                anchors.centerIn: parent
                width: Math.min(implicitWidth, overlay.width - 24)
                text: stage.session.activeTranslation
                color: Theme.translationOverlay
                font.bold: true
                font.pixelSize: Math.round(Math.max(16, stage.height * 0.03) * Settings.subtitleScale)
                wrapMode: Text.Wrap
                horizontalAlignment: Text.AlignHCenter
            }
        }
    }

    BusyIndicator {
        z: 3
        anchors.centerIn: parent
        running: stage.session.hasMedia && (mpv.buffering || !stage.session.loaded)
        visible: running
    }

    Rectangle {
        z: 3
        id: osd
        x: 16
        y: 16
        opacity: 0
        visible: opacity > 0
        radius: 6
        color: Qt.rgba(0, 0, 0, 0.7)
        width: osdLabel.implicitWidth + 24
        height: osdLabel.implicitHeight + 12
        Behavior on opacity { NumberAnimation { duration: 200 } }
        Label {
            id: osdLabel
            anchors.centerIn: parent
            color: "white"
            font.pixelSize: 15
        }
        Timer {
            id: osdTimer
            interval: 1600
            onTriggered: osd.opacity = 0
        }
    }

    // A chosen subtitle/translation track can take tens of seconds to
    // download. This stays on screen until it loads or fails, so a
    // click never looks like nothing happened (issue #123).
    Rectangle {
        z: 3
        id: subtitleLoading
        objectName: "subtitleLoading"
        x: 16
        y: 60
        visible: stage.session.subtitleLoadingText.length > 0
        radius: 6
        color: Qt.rgba(0, 0, 0, 0.7)
        width: loadingLabel.implicitWidth + 52
        height: loadingLabel.implicitHeight + 12
        BusyIndicator {
            anchors.left: parent.left
            anchors.leftMargin: 8
            anchors.verticalCenter: parent.verticalCenter
            width: 22
            height: 22
            running: subtitleLoading.visible
        }
        Label {
            id: loadingLabel
            anchors.left: parent.left
            anchors.leftMargin: 38
            anchors.verticalCenter: parent.verticalCenter
            color: "white"
            font.pixelSize: 15
            text: stage.session.subtitleLoadingText
        }
    }

    ControlBar {
        z: 3
        id: controls
        anchors.left: parent.left
        anchors.right: parent.right
        anchors.bottom: parent.bottom
        height: implicitHeight
        session: stage.session
        player: mpv
        fullscreen: stage.fullscreen
        audioOnly: stage.audioOnly
        opacity: stage.controlsShown || stage.audioOnly ? 1 : 0
        visible: opacity > 0
        Behavior on opacity { NumberAnimation { duration: 180 } }
        onToggleFullscreenRequested: stage.toggleFullscreenRequested()
        onLoadSubtitleRequested: stage.loadSubtitleRequested()
        onLoadTranslationRequested: stage.loadTranslationRequested()
        onSubtitleSearchRequested: stage.subtitleSearchRequested()
        onGenerateSubtitlesRequested: stage.generateSubtitlesRequested()
        onOsd: (message, durationMs) => stage.showOsd(message, durationMs)
        onInteracted: stage.poke()
    }

    // Rounds the video's corners by painting the background colour over them. This costs nothing per
    // frame, unlike masking the video texture, and the surrounding margin hides the outer edge.
    Rectangle {
        z: 4
        visible: stage.rounded
        anchors.fill: parent
        anchors.margins: -Theme.radius
        radius: Theme.radius * 2
        color: "transparent"
        border.width: Theme.radius
        border.color: Theme.bg
    }
}
