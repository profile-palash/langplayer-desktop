pragma ComponentBehavior: Bound
import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
import LangPlayer

Popup {
    id: overlay

    readonly property var groups: [
        { title: qsTr("Playback"), keys: [
            ["Space / K", qsTr("Play / pause")],
            ["← / →", qsTr("Back / forward 5 s")],
            ["↓ / ↑", qsTr("Back / forward 1 min")],
            [", / .", qsTr("Frame back / forward")],
            ["[ / ]", qsTr("Slower / faster")],
            ["Backspace", qsTr("Normal speed")],
            ["9 / 0", qsTr("Volume down / up")],
            ["M", qsTr("Mute")],
            ["F", qsTr("Fullscreen")],
            ["#", qsTr("Next audio track")]
        ] },
        { title: qsTr("Study"), keys: [
            ["A", qsTr("Previous subtitle")],
            ["S", qsTr("Repeat subtitle")],
            ["D", qsTr("Next subtitle")],
            ["Q", qsTr("Auto repeat subtitle")],
            ...(Plugins.translationAvailable ? [["T", qsTr("Show translation")]] : []),
            ["J", qsTr("Next subtitle track")],
            ["V", qsTr("Show / hide subtitles")],
            ["Z / X", qsTr("Subtitles earlier / later")],
            ["L", qsTr("Next layout")],
            [qsTr("Click a word"), qsTr("Dictionary, docked above the subtitle")],
            ["G", qsTr("Save word (dictionary open)")]
        ] },
        { title: qsTr("Touchpad"), keys: [
            [qsTr("Tap"), qsTr("Play / pause")],
            [qsTr("Double tap"), qsTr("Fullscreen / exit")],
            [qsTr("Two-finger tap"), qsTr("Repeat subtitle")],
            [qsTr("Swipe / mouse drag ← / →"), qsTr("Next / previous subtitle")],
            [qsTr("Scroll ↑ / ↓"), qsTr("Volume up / down")],
            [qsTr("Scroll ← / →"), qsTr("Back / forward 5 s")],
            [qsTr("Pinch out / in"), qsTr("Fullscreen / exit")]
        ] },
        { title: qsTr("App"), keys: [
            ["Ctrl+O", qsTr("Open file")],
            ["Ctrl+W", qsTr("Close video")],
            ["Ctrl+,", qsTr("Settings")],
            ["H", qsTr("Watch history")],
            ["? / F1", qsTr("This list")],
            ["Ctrl+Q", qsTr("Quit")]
        ] }
    ]

    parent: Overlay.overlay
    anchors.centerIn: parent
    width: Math.min(820, parent.width - 40)
    height: Math.min(implicitHeight, parent.height - 40)
    modal: true
    focus: true
    Overlay.modal: ModalDim {}
    padding: 24
    closePolicy: Popup.CloseOnEscape | Popup.CloseOnPressOutside

    background: Rectangle {
        radius: Theme.radius
        color: Theme.panel
        border.color: Theme.border
    }

    contentItem: ColumnLayout {
        spacing: 16
        Label {
            text: qsTr("Keyboard shortcuts")
            font.pixelSize: 20
            font.bold: true
        }
        GridLayout {
            Layout.fillWidth: true
            columns: overlay.width > 640 ? 3 : 1
            columnSpacing: 28
            rowSpacing: 16
            Repeater {
                model: overlay.groups
                delegate: ColumnLayout {
                    id: group
                    required property var modelData
                    Layout.alignment: Qt.AlignTop
                    Layout.fillWidth: true
                    spacing: 6
                    Label {
                        text: group.modelData.title
                        color: Theme.cyan
                        font.bold: true
                    }
                    Repeater {
                        model: group.modelData.keys
                        delegate: RowLayout {
                            id: row
                            required property var modelData
                            spacing: 10
                            Rectangle {
                                implicitWidth: Math.max(88, keyLabel.implicitWidth + 12)
                                implicitHeight: keyLabel.implicitHeight + 6
                                radius: 4
                                color: Theme.raised
                                border.color: Theme.border
                                Label {
                                    id: keyLabel
                                    anchors.centerIn: parent
                                    text: row.modelData[0]
                                    font.family: Theme.mono
                                    font.pixelSize: 12
                                }
                            }
                            Label {
                                Layout.fillWidth: true
                                text: row.modelData[1]
                                color: Theme.text
                                font.pixelSize: 13
                                elide: Text.ElideRight
                            }
                        }
                    }
                }
            }
        }
    }
}
