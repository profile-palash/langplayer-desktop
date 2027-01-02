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
                label: qsTr("Use the graphics card to play video")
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
                label: qsTr("Load more of the video ahead")
                hint: qsTr("For slow internet.")
                SettingsCombo {
                    id: cacheBox
                    // Normal 64 MB, More 256 MB, Most 1024 MB. Any other
                    // saved value stays until the user picks one of these.
                    readonly property var values: [64, 256, 1024]
                    readonly property bool custom: values.indexOf(Settings.cacheForwardMiB) < 0
                    model: custom ? [qsTr("Custom (%1 MB)").arg(Settings.cacheForwardMiB), qsTr("Normal"), qsTr("More"), qsTr("Most")]
                                  : [qsTr("Normal"), qsTr("More"), qsTr("Most")]
                    function sync() {
                        const i = values.indexOf(Settings.cacheForwardMiB)
                        currentIndex = i < 0 ? 0 : i
                    }
                    Component.onCompleted: sync()
                    onActivated: index => {
                        const i = custom ? index - 1 : index
                        if (i >= 0)
                            Settings.cacheForwardMiB = values[i]
                    }
                    Connections {
                        target: Settings
                        function onCacheForwardMiBChanged() { cacheBox.sync() }
                    }
                }
            }
            SettingsSwitch {
                label: qsTr("Show subtitles sooner in online videos")
                hint: qsTr("Applies to the next video you open.")
                checked: Settings.streamEngine
                onToggled: on => Settings.streamEngine = on
            }
            SettingsSwitch {
                last: true
                label: qsTr("Load all subtitles at the start")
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
