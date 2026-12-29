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
    signal toggleFullscreenRequested
    signal loadSubtitleRequested
    signal loadTranslationRequested
    signal openSubtitlesRequested
    signal generateSubtitlesRequested

    function showOsd(message) {
        stage.showOsd(message);
    }

    ColumnLayout {
        anchors.fill: parent
        spacing: 0

        RowLayout {
            Layout.fillWidth: true
            Layout.fillHeight: true
            Layout.margins: view.cinema ? 0 : 12
            Layout.topMargin: view.cinema || view.layoutName === "study" ? 0 : 12
            Layout.bottomMargin: view.cinema ? 0 : 4
            spacing: 0

            ColumnLayout {
                Layout.fillWidth: true
                Layout.fillHeight: true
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
                        // Fit (default): card sized to the picture. Fill and
                        // Original size: stage takes the whole area and mpv
                        // crops (fill) or centres unscaled (original).
                        readonly property bool fullArea: view.cinema || Settings.videoFit !== "fit"
                        x: fullArea ? 0 : Math.round((videoArea.width - width) / 2)
                        y: fullArea ? 0 : Math.round((videoArea.height - height - videoArea.stripSpace) / 2)
                        width: fullArea ? videoArea.width : Math.round(videoArea.fitWidth)
                        height: view.cinema ? videoArea.height
                                : fullArea ? Math.max(0, videoArea.height - videoArea.stripSpace)
                                           : Math.round(videoArea.fitWidth / videoArea.aspect)
                        session: view.session
                        fullscreen: view.fullscreen
                        rounded: !view.cinema
                        overlaySubtitles: view.cinema
                        subtitlesVisible: view.subtitlesVisible
                        onWordClicked: (word, pos, cue) => view.wordClicked(word, pos, cue)
                        onToggleFullscreenRequested: view.toggleFullscreenRequested()
                        onLoadSubtitleRequested: view.loadSubtitleRequested()
                        onLoadTranslationRequested: view.loadTranslationRequested()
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
                    onPausedByHover: view.showOsd(qsTr("Paused · move mouse away to resume"))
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

        // Full-width footer: copyright anchored to the exact centre of the
        // window, independent of the status text on either side.
        Item {
            Layout.fillWidth: true
            Layout.preferredHeight: 26
            visible: !view.cinema

            Label {
                anchors.left: parent.left
                anchors.leftMargin: 12
                anchors.verticalCenter: parent.verticalCenter
                width: Math.max(180, view.width * 0.32)
                text: view.session.subtitleStatus
                color: Theme.muted
                font.pixelSize: 12
                elide: Text.ElideRight
            }
            Label {
                anchors.horizontalCenter: parent.horizontalCenter
                anchors.verticalCenter: parent.verticalCenter
                text: qsTr("© %1 LangPlayer. Md Palash Hossain.").arg(new Date().getFullYear())
                color: Theme.muted
                font.pixelSize: 12
            }
            Row {
                anchors.right: parent.right
                anchors.rightMargin: 12
                anchors.verticalCenter: parent.verticalCenter
                spacing: 12
                Label {
                    text: stage.player.hwdecCurrent.length > 0 && stage.player.hwdecCurrent !== "no" ? qsTr("hw: %1").arg(stage.player.hwdecCurrent) : qsTr("hw: off")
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
                    HoverHandler {
                        id: cacheHover
                    }
                }
            }
        }
    }
}
