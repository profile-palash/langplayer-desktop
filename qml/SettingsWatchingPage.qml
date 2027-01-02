import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
import QtQuick.Dialogs
import LangPlayer

SettingsPageColumn {
    id: page
    required property var host

    SettingsGroup {
        SettingsRow {
            id: fitRow
            label: qsTr("Picture size")
            SettingsCombo {
                id: videoFitBox
                readonly property var values: ["fit", "fill", "unscaled"]
                model: [qsTr("Fit — whole picture (default)"), qsTr("Fill — crop the edges"),
                        qsTr("Original size — centred, unscaled")]
                function sync() { currentIndex = Math.max(0, values.indexOf(Settings.videoFit)) }
                Component.onCompleted: sync()
                onActivated: index => Settings.videoFit = values[index]
            }
        }
        SettingsRow {
            label: qsTr("Starting quality for online videos")
            hint: qsTr("Used when the video has this quality, otherwise the nearest lower one.")
            SettingsCombo {
                id: qualityBox
                readonly property var values: [0, 2160, 1440, 1080, 720, 480, 360, 240, 144]
                model: [qsTr("Auto"), "2160p", "1440p", "1080p", "720p", "480p", "360p", "240p", "144p"]
                function sync() { currentIndex = Math.max(0, values.indexOf(Settings.defaultQualityHeight)) }
                Component.onCompleted: sync()
                onActivated: index => Settings.defaultQualityHeight = values[index]
            }
        }
        SettingsSwitch {
            last: true
            label: qsTr("Touchpad gestures on the video")
            hint: qsTr("Tap to pause, swipe to move between subtitles, pinch for fullscreen.")
            checked: Settings.touchpadGestures
            onToggled: on => Settings.touchpadGestures = on
        }
    }

    SettingsGroup {
        SettingsDisclosure {
            label: qsTr("Video not playing well?")
            hint: qsTr("Options for a black picture, slow internet, or late subtitles.")
            SettingsRow {
                label: qsTr("Hardware decoding")
                hint: qsTr("Turn off if the picture is black or broken.")
                SettingsCombo {
                    id: hwdecBox
                    readonly property var values: ["auto-safe", "auto", "no"]
                    model: [qsTr("Automatic (safe)"), qsTr("Automatic (any)"), qsTr("Off")]
                    function sync() { currentIndex = Math.max(0, values.indexOf(Settings.hwdec)) }
                    Component.onCompleted: sync()
                    onActivated: index => Settings.hwdec = values[index]
                }
            }
            SettingsRow {
                label: qsTr("Read-ahead cache")
                hint: qsTr("How much of the video to load ahead. More helps on slow internet.")
                SpinBox {
                    implicitHeight: Theme.controlHeight
                    from: 16
                    to: 1024
                    stepSize: 16
                    editable: true
                    value: Settings.cacheForwardMiB
                    onValueModified: Settings.cacheForwardMiB = value
                }
                Label { text: qsTr("MiB"); color: Theme.muted; font.pixelSize: Theme.fontBody }
            }
            SettingsSwitch {
                label: qsTr("Read MKV subtitles from the bytes being played")
                hint: qsTr("Applies to the next video you open.")
                checked: Settings.streamEngine
                onToggled: on => Settings.streamEngine = on
            }
            SettingsSwitch {
                last: true
                label: qsTr("Fetch every subtitle when the video opens")
                hint: qsTr("Applies to the next video you open.")
                checked: Settings.prefetchTranscript
                onToggled: on => Settings.prefetchTranscript = on
            }
        }
    }

    SettingsAddonList {
        host: page.host
        section: "watching"
    }
}
