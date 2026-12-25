import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
import LangPlayer

// Clean: video, cue strip and subtitle panel. Study: plus the transcript.
// Cinema (and fullscreen): edge-to-edge video with subtitles drawn on the picture.
Item {
    id: view

    property Session session
    property bool fullscreen: false
    property bool subtitlesVisible: true
    readonly property MpvItem player: stage.player
    readonly property string layoutName: fullscreen ? "cinema" : Settings.layout
    readonly property bool cinema: layoutName === "cinema"

    signal wordClicked(string word, point scenePos, int cueIndex)
    signal toggleFullscreenRequested()
    signal loadSubtitleRequested()
    signal openSubtitlesRequested()
    signal generateSubtitlesRequested()

    function showOsd(message) {
        stage.showOsd(message)
    }

    RowLayout {
        anchors.fill: parent
        spacing: 0

        ColumnLayout {
            Layout.fillWidth: true
            Layout.fillHeight: true
            Layout.margins: view.cinema ? 0 : 12
            spacing: view.cinema ? 0 : 8

            // Outside Cinema the video is a rounded card sized to the picture, with the cue strip under it.
            Item {
                id: videoArea
                Layout.fillWidth: true
                Layout.fillHeight: true

                readonly property real aspect: stage.player.videoAspect > 0 ? stage.player.videoAspect : 16 / 9
                readonly property real stripSpace: view.cinema ? 0 : cueStrip.height + 12
                readonly property real fitWidth: Math.min(width, Math.max(0, height - stripSpace) * aspect)

                VideoStage {
                    id: stage
                    x: view.cinema ? 0 : Math.round((videoArea.width - width) / 2)
                    y: view.cinema ? 0 : Math.round((videoArea.height - height - videoArea.stripSpace) / 2)
                    width: view.cinema ? videoArea.width : Math.round(videoArea.fitWidth)
                    height: view.cinema ? videoArea.height : Math.round(videoArea.fitWidth / videoArea.aspect)
                    session: view.session
                    fullscreen: view.fullscreen
                    rounded: !view.cinema
                    overlaySubtitles: view.cinema
                    subtitlesVisible: view.subtitlesVisible
                    onWordClicked: (word, pos, cue) => view.wordClicked(word, pos, cue)
                    onToggleFullscreenRequested: view.toggleFullscreenRequested()
                    onLoadSubtitleRequested: view.loadSubtitleRequested()
                    onOpenSubtitlesRequested: view.openSubtitlesRequested()
                    onGenerateSubtitlesRequested: view.generateSubtitlesRequested()
                }

                CueStrip {
                    id: cueStrip
                    x: stage.x
                    y: stage.y + stage.height + 12
                    width: stage.width
                    height: 14
                    visible: !view.cinema
                    session: view.session
                    player: stage.player
                }
            }

            SubtitlePanel {
                Layout.fillWidth: true
                Layout.preferredHeight: implicitHeight
                visible: !view.cinema
                session: view.session
                subtitlesVisible: view.subtitlesVisible
                onWordClicked: (word, pos, cue) => view.wordClicked(word, pos, cue)
            }

            RowLayout {
                Layout.fillWidth: true
                visible: !view.cinema
                spacing: 12
                Label {
                    Layout.preferredWidth: Math.max(180, view.width * 0.32)
                    text: view.session.subtitleStatus
                    color: Theme.muted
                    font.pixelSize: 12
                    elide: Text.ElideRight
                }
                Item { Layout.fillWidth: true }
                Label {
                    text: qsTr("© %1 LangPlayer. Md Palash Hossain.").arg(new Date().getFullYear())
                    color: Theme.muted
                    font.pixelSize: 12
                }
                Item { Layout.fillWidth: true }
                Label {
                    text: stage.player.hwdecCurrent.length > 0 && stage.player.hwdecCurrent !== "no"
                          ? qsTr("hw: %1").arg(stage.player.hwdecCurrent) : qsTr("hw: off")
                    color: Theme.muted
                    font.pixelSize: 12
                    font.family: Theme.mono
                }
                Label {
                    text: qsTr("cache: %1 s").arg(Math.round(stage.player.cacheDuration))
                    color: Theme.muted
                    font.pixelSize: 12
                    font.family: Theme.mono
                    ToolTip.visible: cacheHover.hovered
                    ToolTip.text: qsTr("How far ahead the video is buffered in memory")
                    HoverHandler { id: cacheHover }
                }
            }
        }

        TranscriptPanel {
            Layout.preferredWidth: Math.min(400, view.width * 0.34)
            Layout.fillHeight: true
            visible: view.layoutName === "study"
            session: view.session
            onWordClicked: (word, pos, cue) => view.wordClicked(word, pos, cue)
        }
    }
}
