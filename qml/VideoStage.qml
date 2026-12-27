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

    signal wordClicked(string word, point scenePos, int cueIndex)

    HoverPause {
        id: hoverPause
        player: mpv
        onPausedByHover: stage.showOsd(qsTr("Paused · move mouse away to resume"))
    }
    signal toggleFullscreenRequested()
    signal loadSubtitleRequested()
    signal loadTranslationRequested()
    signal openSubtitlesRequested()
    signal generateSubtitlesRequested()

    function showOsd(message) {
        osdLabel.text = message
        osd.opacity = 1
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
        anchors.fill: parent
    }

    Image {
        anchors.fill: parent
        visible: mpv.screenshotBackdrop.toString().length > 0 && stage.session.hasMedia
        source: mpv.screenshotBackdrop
        fillMode: Image.PreserveAspectFit
    }

    MouseArea {
        anchors.fill: parent
        hoverEnabled: true
        acceptedButtons: Qt.LeftButton
        cursorShape: stage.controlsShown ? Qt.ArrowCursor : Qt.BlankCursor
        onPositionChanged: stage.poke()
        onPressed: stage.forceActiveFocus()
        onClicked: {
            const wasPlaying = !mpv.paused
            mpv.togglePause()
            if (wasPlaying)
                stage.showOsd(qsTr("Paused · press Space to resume"))
        }
        onDoubleClicked: stage.toggleFullscreenRequested()
    }

    Timer {
        id: hideTimer
        interval: 2500
        onTriggered: {
            if (!mpv.paused && !stage.menuOpen && !controls.hovered)
                stage.controlsShown = false
        }
    }
    Connections {
        target: mpv
        function onPausedChanged() { stage.poke() }
    }

    // Subtitles on the picture (Cinema layout and fullscreen).
    Column {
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
                font.pixelSize: Math.round(Math.max(22, stage.height * 0.042) * Settings.subtitleScale)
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
        anchors.centerIn: parent
        running: stage.session.hasMedia && (mpv.buffering || !stage.session.loaded)
        visible: running
    }

    Rectangle {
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

    ControlBar {
        id: controls
        anchors.left: parent.left
        anchors.right: parent.right
        anchors.bottom: parent.bottom
        session: stage.session
        player: mpv
        fullscreen: stage.fullscreen
        opacity: stage.controlsShown ? 1 : 0
        visible: opacity > 0
        Behavior on opacity { NumberAnimation { duration: 180 } }
        onToggleFullscreenRequested: stage.toggleFullscreenRequested()
        onLoadSubtitleRequested: stage.loadSubtitleRequested()
        onLoadTranslationRequested: stage.loadTranslationRequested()
        onOpenSubtitlesRequested: stage.openSubtitlesRequested()
        onGenerateSubtitlesRequested: stage.generateSubtitlesRequested()
        onOsd: message => stage.showOsd(message)
        onInteracted: stage.poke()
    }

    // Rounds the video's corners by painting the background colour over them. This costs nothing per
    // frame, unlike masking the video texture, and the surrounding margin hides the outer edge.
    Rectangle {
        visible: stage.rounded
        anchors.fill: parent
        anchors.margins: -Theme.radius
        radius: Theme.radius * 2
        color: "transparent"
        border.width: Theme.radius
        border.color: Theme.bg
    }
}
