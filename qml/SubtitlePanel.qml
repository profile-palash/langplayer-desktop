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
            Layout.leftMargin: 4
            Layout.rightMargin: 4
            clip: true

            // Reduce the font in small steps instead of shrinking the whole
            // block, so long subtitles still use the available width.
            property real fit: 1
            property bool fitting: false
            readonly property bool hasMain: panel.subtitlesVisible && panel.session && panel.session.activeText.length > 0
            readonly property bool hasTranslation: panel.subtitlesVisible && panel.session && panel.session.activeTranslation.length > 0
            readonly property string fitKey: JSON.stringify([
                panel.session ? panel.session.activeText : "",
                panel.session ? panel.session.activeTranslation : "",
                panel.subtitlesVisible, width, height, Settings.subtitleScale, Theme.fontFamily
            ])

            function fittedHeight() {
                let h = 0
                if (hasMain) h += measureMain.implicitHeight
                if (hasTranslation) h += measureTranslation.implicitHeight
                if (hasMain && hasTranslation) h += Math.max(2, Math.round(6 * fit))
                return h
            }
            function refit() {
                if (fitting || width <= 0 || height <= 0)
                    return
                fitting = true
                let f = 1
                fit = f
                while (fittedHeight() > height - 4 && f > 0.2) {
                    f = Math.max(0.2, Math.round((f - 0.05) * 100) / 100)
                    fit = f
                }
                fitting = false
            }
            onFitKeyChanged: refit()
            Component.onCompleted: refit()

            Text {
                id: measureMain
                visible: false
                width: textArea.width
                textFormat: Text.RichText
                text: panel.session ? panel.session.wordHtml(panel.session.activeText, -1, Theme.text) : ""
                font.family: mainText.font.family
                font.pixelSize: mainSize
                readonly property int mainSize: Math.max(1, Math.round(24 * Settings.subtitleScale * textArea.fit))
                wrapMode: Text.Wrap
            }
            Text {
                id: measureTranslation
                visible: false
                width: textArea.width
                textFormat: Text.AutoText
                text: panel.session ? panel.session.activeTranslation : ""
                font: translationText.font
                wrapMode: Text.Wrap
            }

            ColumnLayout {
                id: content
                anchors.centerIn: parent
                width: textArea.width
                spacing: Math.max(2, Math.round(6 * textArea.fit))
                scale: implicitHeight > textArea.height ? textArea.height / implicitHeight : 1

                WordText {
                    id: mainText
                    Layout.fillWidth: true
                    visible: panel.subtitlesVisible && panel.session.activeText.length > 0
                    session: panel.session
                    source: panel.session.activeText
                    color: Theme.text
                    font.pixelSize: Math.max(1, Math.round(24 * Settings.subtitleScale * textArea.fit))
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
                    id: translationText
                    Layout.fillWidth: true
                    visible: panel.subtitlesVisible && panel.session.activeTranslation.length > 0
                    text: panel.session.activeTranslation
                    color: Theme.translation
                    font.bold: true
                    font.pixelSize: Math.max(1, Math.round(17 * Settings.subtitleScale * textArea.fit))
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
