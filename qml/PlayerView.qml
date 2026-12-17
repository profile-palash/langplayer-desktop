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

    signal wordClicked(string word, point scenePos)
    signal toggleFullscreenRequested()
    signal loadSubtitleRequested()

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

            VideoStage {
                id: stage
                Layout.fillWidth: true
                Layout.fillHeight: true
                session: view.session
                fullscreen: view.fullscreen
                overlaySubtitles: view.cinema
                subtitlesVisible: view.subtitlesVisible
                onWordClicked: (word, pos) => view.wordClicked(word, pos)
                onToggleFullscreenRequested: view.toggleFullscreenRequested()
                onLoadSubtitleRequested: view.loadSubtitleRequested()
            }

            CueStrip {
                Layout.fillWidth: true
                Layout.preferredHeight: 22
                visible: !view.cinema
                session: view.session
                player: stage.player
            }

            SubtitlePanel {
                Layout.fillWidth: true
                visible: !view.cinema
                session: view.session
                subtitlesVisible: view.subtitlesVisible
                onWordClicked: (word, pos) => view.wordClicked(word, pos)
            }

            RowLayout {
                Layout.fillWidth: true
                visible: !view.cinema
                spacing: 12
                Label {
                    Layout.fillWidth: true
                    text: view.session.subtitleStatus
                    color: Theme.muted
                    font.pixelSize: 12
                    elide: Text.ElideRight
                }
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
            onWordClicked: (word, pos) => view.wordClicked(word, pos)
        }
    }
}
