import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
import LangPlayer

// The current subtitle under the video. The height is fixed so the video never jumps; a cue too long
// for it (three or four lines, or a long translation) is scaled down to fit.
Item {
    id: panel
    objectName: "subtitlePanel"

    property Session session
    property bool subtitlesVisible: true

    signal wordClicked(string word, point scenePos, int cueIndex)
    signal pausedByHover()

    HoverPause {
        id: hoverPause
        player: panel.session ? panel.session.player : null
        onPausedByHover: panel.pausedByHover()
    }

    implicitHeight: Math.round(132 * Math.max(1, Settings.subtitleScale))

    RowLayout {
        anchors.fill: parent
        // Line up with the 12 px side margin of the footer below.
        anchors.leftMargin: 0
        anchors.rightMargin: 0
        spacing: 8

        IconButton { iconName: "previous"; tip: qsTr("Previous subtitle (A)"); onClicked: panel.session.stepSubtitle(-1) }
        IconButton { iconName: "replay"; tip: qsTr("Play line again (S)"); onClicked: panel.session.repeatSubtitle() }

        Item {
            id: textArea
            Layout.fillWidth: true
            Layout.fillHeight: true
            clip: true

            ColumnLayout {
                id: content
                anchors.centerIn: parent
                width: textArea.width
                spacing: 6
                scale: implicitHeight > textArea.height ? textArea.height / implicitHeight : 1

                WordText {
                    Layout.fillWidth: true
                    visible: panel.subtitlesVisible && panel.session.activeText.length > 0
                    session: panel.session
                    source: panel.session.activeText
                    color: Theme.text
                    font.pixelSize: Math.round(24 * Settings.subtitleScale)
                    horizontalAlignment: Text.AlignHCenter
                    onWordClicked: (word, pos) => panel.wordClicked(word, pos, panel.session.activeIndex)
                    onTextHoverChanged: inside => hoverPause.setInside(inside)
                }
                Label {
                    Layout.fillWidth: true
                    visible: panel.subtitlesVisible && panel.session.activeText.length === 0
                             && panel.session.activeTranslation.length === 0
                    text: panel.session.subtitleKey === "off" ? qsTr("Subtitles are off — press J to pick a track")
                                                              : ""
                    color: Theme.muted
                    horizontalAlignment: Text.AlignHCenter
                }
                Label {
                    Layout.fillWidth: true
                    visible: panel.subtitlesVisible && panel.session.activeTranslation.length > 0
                    text: panel.session.activeTranslation
                    color: Theme.translation
                    font.bold: true
                    font.pixelSize: Math.round(17 * Settings.subtitleScale)
                    wrapMode: Text.Wrap
                    horizontalAlignment: Text.AlignHCenter
                }
            }
        }

        IconButton { iconName: "next"; tip: qsTr("Next subtitle (D)"); onClicked: panel.session.stepSubtitle(1) }
        IconButton {
            iconName: "autoRepeat"
            text: panel.session.autoRepeat ? qsTr("Auto ON") : qsTr("Auto OFF")
            active: panel.session.autoRepeat
            font.bold: panel.session.autoRepeat
            tip: (panel.session.autoRepeat ? qsTr("Auto repeat is ON. ") : qsTr("Auto repeat is OFF. ")) + (Settings.autoRepeatCount === 0 ? qsTr("Auto: keep repeating each subtitle (Q)")
                                                : qsTr("Auto: repeat each subtitle %1 times, then continue (Q)").arg(Settings.autoRepeatCount))
            onClicked: panel.session.autoRepeat = !panel.session.autoRepeat
        }
    }
}
