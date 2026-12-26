pragma ComponentBehavior: Bound
import QtQuick
import QtQuick.Controls
import QtQuick.Controls.Material
import QtQuick.Layouts
import LangPlayer

Item {
    id: bar

    property Session session
    property MpvItem player
    property bool fullscreen: false
    readonly property bool menuOpen: subMenu.opened || audioMenu.opened || speedMenu.opened || qualityMenu.opened
    readonly property bool hovered: hover.hovered
    readonly property var speeds: [0.5, 0.75, 0.9, 1, 1.1, 1.25, 1.5, 2]

    signal toggleFullscreenRequested()
    signal loadSubtitleRequested()
    signal loadTranslationRequested()
    signal openSubtitlesRequested()
    signal generateSubtitlesRequested()
    signal osd(string message)
    signal interacted()

    implicitHeight: 84

    HoverHandler {
        id: hover
        onHoveredChanged: bar.interacted()
    }

    Rectangle {
        anchors.fill: parent
        gradient: Gradient {
            GradientStop { position: 0.0; color: "transparent" }
            GradientStop { position: 0.55; color: Qt.rgba(0, 0, 0, 0.55) }
            GradientStop { position: 1.0; color: Qt.rgba(0, 0, 0, 0.8) }
        }
    }

    ColumnLayout {
        anchors.fill: parent
        anchors.leftMargin: 12
        anchors.rightMargin: 12
        anchors.topMargin: 18
        anchors.bottomMargin: 4
        spacing: 0

        SeekBar {
            Layout.fillWidth: true
            player: bar.player
            session: bar.session
            onSeeked: bar.interacted()
        }

        RowLayout {
            Layout.fillWidth: true
            spacing: 2

            IconButton {
                baseColor: Theme.overlayText
                iconName: bar.player.paused ? "play" : "pause"
                iconSize: 26
                tip: qsTr("Play / pause (Space)")
                onClicked: bar.player.togglePause()
            }
            IconButton {
                baseColor: Theme.overlayText
                iconName: "previous"
                tip: qsTr("Previous subtitle (A)")
                onClicked: bar.session.stepSubtitle(-1)
            }
            IconButton {
                baseColor: Theme.overlayText
                iconName: "replay"
                tip: qsTr("Repeat subtitle (S)")
                onClicked: bar.session.repeatSubtitle()
            }
            IconButton {
                baseColor: Theme.overlayText
                iconName: "next"
                tip: qsTr("Next subtitle (D)")
                onClicked: bar.session.stepSubtitle(1)
            }
            Label {
                Layout.leftMargin: 6
                text: bar.session.formatTime(bar.player.position) + " / " + bar.session.formatTime(bar.player.duration)
                color: "#dddddd"
                font.family: Theme.mono
                font.pixelSize: 13
            }

            Item { Layout.fillWidth: true }

            IconButton {
                baseColor: Theme.overlayText
                iconName: "subtitles"
                text: bar.session.subtitleKey === "off" ? qsTr("Off") : ""
                active: bar.session.subtitleKey !== "off"
                tip: qsTr("Subtitles (J cycles, V hides)")
                onClicked: subMenu.popup(this, -subMenu.width + width, -subMenu.height - 4)
            }
            IconButton {
                baseColor: Theme.overlayText
                iconName: "audio"
                text: bar.session.audioOptions.length > 1 ? String(bar.session.audioOptions.length) : ""
                tip: qsTr("Audio track (#)")
                onClicked: audioMenu.popup(this, 0, -audioMenu.implicitHeight - 4)
            }
            IconButton {
                baseColor: Theme.overlayText
                visible: bar.session.qualityOptions.length > 0
                text: bar.session.qualityHeight > 0 ? bar.session.qualityHeight + "p" : qsTr("Auto")
                tip: qsTr("Video quality")
                onClicked: qualityMenu.popup(this, 0, -qualityMenu.implicitHeight - 4)
            }
            IconButton {
                baseColor: Theme.overlayText
                text: bar.player.speed + "×"
                tip: qsTr("Speed ([ and ], Backspace resets)")
                onClicked: speedMenu.popup(this, 0, -speedMenu.implicitHeight - 4)
            }
            IconButton {
                baseColor: Theme.overlayText
                iconName: bar.player.muted || bar.player.volume === 0 ? "mute" : "volume"
                tip: qsTr("Mute (M)")
                onClicked: bar.player.muted = !bar.player.muted
            }
            Slider {
                Layout.preferredWidth: 110
                focusPolicy: Qt.NoFocus
                from: 0
                to: 130
                stepSize: 1
                value: bar.player.volume
                onMoved: {
                    bar.player.volume = value
                    bar.player.muted = false
                    bar.interacted()
                }
                ToolTip.visible: pressed || hovered
                ToolTip.text: qsTr("Volume %1% (9 and 0)").arg(Math.round(value))
            }
            IconButton {
                baseColor: Theme.overlayText
                iconName: bar.fullscreen ? "fullscreenExit" : "fullscreen"
                tip: qsTr("Fullscreen (F)")
                onClicked: bar.toggleFullscreenRequested()
            }
        }
    }

    Menu {
        id: subMenu
        width: 460
        // implicitHeight does not count the Instantiator rows, so size the
        // menu from the row count: study entries, translation entries and
        // the six fixed rows, plus the two separators.
        height: Math.min(600, (bar.session.subtitleOptions.length
                                + bar.session.subtitleOptions.filter(option => option.canTranslate).length + 6) * 36 + 52)
        Instantiator {
            model: bar.session.subtitleOptions
            delegate: MenuItem {
                required property var modelData
                height: 36
                text: modelData.label
                checkable: true
                checked: modelData.active
                onTriggered: bar.session.selectSubtitle(modelData.key)
            }
            onObjectAdded: (index, object) => subMenu.insertItem(index, object)
            onObjectRemoved: (index, object) => subMenu.removeItem(object)
        }
        MenuSeparator {}
        MenuItem {
            height: 36
            enabled: false
            text: qsTr("Use as translation")
        }
        MenuItem {
            height: 36
            text: qsTr("Automatic (default)")
            checkable: true
            checked: bar.session.translationKey === "auto"
            onTriggered: bar.session.selectTranslation("auto")
        }
        Instantiator {
            model: bar.session.subtitleOptions.filter(option => option.canTranslate)
            delegate: MenuItem {
                required property var modelData
                height: 36
                text: modelData.label
                checkable: true
                checked: modelData.translationActive
                onTriggered: bar.session.selectTranslation(modelData.key)
            }
            onObjectAdded: (index, object) => subMenu.insertItem(index + bar.session.subtitleOptions.length + 3, object)
            onObjectRemoved: (index, object) => subMenu.removeItem(object)
        }
        MenuSeparator {}
        MenuItem {
            height: 36
            text: qsTr("Load subtitle file…")
            onTriggered: bar.loadSubtitleRequested()
        }
        MenuItem {
            height: 36
            text: qsTr("Load translation file…")
            onTriggered: bar.loadTranslationRequested()
        }
        MenuItem {
            height: 36
            text: qsTr("Find on OpenSubtitles…")
            onTriggered: bar.openSubtitlesRequested()
        }
        MenuItem {
            height: 36
            text: qsTr("Generate subtitles (local)…")
            onTriggered: bar.generateSubtitlesRequested()
        }
    }

    Menu {
        id: audioMenu
        width: 460
        height: Math.min(implicitHeight, 520)
        Instantiator {
            model: bar.session.audioOptions
            delegate: MenuItem {
                required property var modelData
                text: modelData.label
                checkable: true
                checked: modelData.active
                onTriggered: bar.session.selectAudio(modelData.id)
            }
            onObjectAdded: (index, object) => audioMenu.insertItem(index, object)
            onObjectRemoved: (index, object) => audioMenu.removeItem(object)
        }
        MenuItem {
            enabled: false
            visible: bar.session.audioOptions.length === 0
            height: visible ? implicitHeight : 0
            text: qsTr("No audio tracks yet")
        }
    }

    Menu {
        id: qualityMenu
        width: 200
        MenuItem {
            text: qsTr("Auto")
            checkable: true
            checked: bar.session.qualityHeight === 0
            onTriggered: bar.session.setQuality(0)
        }
        Instantiator {
            model: bar.session.qualityOptions
            delegate: MenuItem {
                required property var modelData
                text: modelData.label
                checkable: true
                checked: modelData.active
                onTriggered: bar.session.setQuality(modelData.height)
            }
            onObjectAdded: (index, object) => qualityMenu.insertItem(index + 1, object)
            onObjectRemoved: (index, object) => qualityMenu.removeItem(object)
        }
    }

    Menu {
        id: speedMenu
        width: 200
        Instantiator {
            model: bar.speeds
            delegate: MenuItem {
                required property var modelData
                text: modelData + "×"
                checkable: true
                checked: Math.abs(bar.player.speed - modelData) < 0.001
                onTriggered: {
                    bar.player.speed = modelData
                    bar.osd(qsTr("Speed %1×").arg(modelData))
                }
            }
            onObjectAdded: (index, object) => speedMenu.insertItem(index, object)
            onObjectRemoved: (index, object) => speedMenu.removeItem(object)
        }
    }
}
