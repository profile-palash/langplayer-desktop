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
    property bool audioOnly: false
    readonly property bool menuOpen: subMenu.opened || translationMenu.opened || audioMenu.opened || speedMenu.opened || qualityMenu.opened
    readonly property bool hovered: hover.hovered
    readonly property var speeds: [0.5, 0.75, 0.9, 1, 1.1, 1.25, 1.5, 2]

    signal toggleFullscreenRequested()
    signal loadSubtitleRequested()
    signal loadTranslationRequested()
    signal subtitleSearchRequested()
    signal generateSubtitlesRequested()
    signal osd(string message)
    signal interacted()

    readonly property bool narrowControls: width > 0
        && playbackButtons.implicitWidth + optionButtons.implicitWidth + 32 > width
    implicitHeight: narrowControls ? 124 : 84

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

            Item {
                id: buttonArea
                Layout.fillWidth: true
                Layout.preferredHeight: bar.narrowControls ? 80 : 40

                RowLayout {
                    id: playbackButtons
                    x: 0
                    y: bar.narrowControls ? 0 : Math.round((parent.height - height) / 2)
                    width: implicitWidth
                    height: 40
                    spacing: 2


                IconButton {
                    baseColor: Theme.overlayText
                    iconName: bar.player.paused ? "play" : "pause"
                    iconSize: 26
                    tip: qsTr("Play / pause (Space)")
                    onClicked: {
                        const wasPlaying = !bar.player.paused
                        bar.player.togglePause()
                        if (wasPlaying)
                            bar.osd(qsTr("Paused · press Space to resume"))
                    }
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
                    tip: qsTr("Play line again (S)")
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

                }

                RowLayout {
                    id: optionButtons
                    x: Math.max(0, parent.width - width)
                    y: bar.narrowControls ? 40 : Math.round((parent.height - height) / 2)
                    width: Math.min(parent.width, implicitWidth)
                    height: 40
                    spacing: 2

                IconButton {
                    id: subtitleButton
                    objectName: "subtitleButton"
                    baseColor: Theme.overlayMuted
                    activeColor: Theme.overlayText
                    iconName: "subtitles"
                    active: bar.session.subtitleKey !== "off"
                    tip: qsTr("Subtitles (J cycles, V hides)")
                    onClicked: subMenu.openAbove(subtitleButton)
                }
                IconButton {
                    id: translationButton
                    objectName: "translationButton"
                    baseColor: Theme.overlayMuted
                    activeColor: Theme.overlayText
                    iconName: "translate"
                    // Manual translation tracks are core; automatic needs the add-on.
                    active: bar.session.translationKey !== "auto"
                            || (Plugins.translationAvailable && bar.session.translateEnabled)
                    tip: qsTr("Translation")
                    onClicked: translationMenu.openAbove(translationButton)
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
                    objectName: "volumeSlider"
                    Layout.preferredWidth: bar.width < 780 ? 64 : 110
                    Layout.minimumWidth: 36
                    focusPolicy: Qt.NoFocus
                    // Player controls sit on a dark gradient in both themes, so
                    // the sound bar stays light like the icons beside it instead
                    // of inheriting the light theme's dark accent (#126).
                    Material.accent: Theme.overlayText
                    Material.foreground: Theme.overlayMuted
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
                    objectName: "videoFitButton"
                    visible: !bar.audioOnly
                    baseColor: Theme.overlayText
                    iconName: Settings.videoFit === "fill" ? "videoFill"
                              : Settings.videoFit === "unscaled" ? "videoOriginal" : "videoFit"
                    tip: qsTr("Video size")
                    // One click cycles Fit -> Fill -> Original -> Fit; icon
                    // only, no label and no menu (#126).
                    onClicked: {
                        Settings.videoFit = Settings.videoFit === "fit" ? "fill"
                                            : Settings.videoFit === "fill" ? "unscaled" : "fit"
                        bar.interacted()
                    }
                }
                IconButton {
                    baseColor: Theme.overlayText
                    iconName: bar.fullscreen ? "fullscreenExit" : "fullscreen"
                    tip: qsTr("Fullscreen (F)")
                    onClicked: bar.toggleFullscreenRequested()
                }
                }
            }
    }

    // Separate searchable menus for the study subtitle and for the
    // translation, so a long language list never buries the other choice.
    component TrackMenu: Popup {
        id: trackMenu

        property string heading
        property var options: []
        property bool translation: false
        signal chosen(string key)
        signal footerAction(int index)
        property var footerLabels: []

        readonly property var filtered: {
            const q = search.text.trim().toLowerCase()
            return q.length === 0 ? options
                                  : options.filter(option => option.label.toLowerCase().includes(q))
        }

        // Heading, search box, list and footer rows, with the column
        // spacing between them; the list shrinks first so the footer
        // rows are never cut off.
        readonly property int listHeight: Math.max(36, Math.min(360, filtered.length * 36,
                                                                 600 - 104 - footerLabels.length * 46))

        function openAbove(button) {
            search.text = ""
            const pos = button.mapToItem(bar, 0, 0)
            x = Math.max(8, Math.min(bar.width - width - 8, pos.x + button.width - width))
            y = pos.y - height - 4
            open()
            search.forceActiveFocus()
        }

        width: 460
        height: 104 + listHeight + footerLabels.length * 46
        padding: 8
        modal: false
        closePolicy: Popup.CloseOnEscape | Popup.CloseOnPressOutsideParent

        background: Rectangle {
            color: Theme.panel
            radius: Theme.radius
        }

        contentItem: ColumnLayout {
            spacing: 10

            Label {
                Layout.preferredHeight: 24
                verticalAlignment: Text.AlignVCenter
                text: trackMenu.heading
                color: Theme.text
                font.pixelSize: 15
                font.bold: true
                Layout.leftMargin: 8
                Layout.topMargin: 4
            }
            TextField {
                id: search
                Layout.fillWidth: true
                Layout.preferredHeight: 40
                leftPadding: 12
                rightPadding: 12
                topPadding: 0
                bottomPadding: 0
                verticalAlignment: TextInput.AlignVCenter
                placeholderText: qsTr("Search…")
                placeholderTextColor: Theme.muted
                color: Theme.text
                Material.accent: Theme.accent
                background: Rectangle {
                    color: Theme.glass
                    radius: 8
                }
            }
            ListView {
                Layout.fillWidth: true
                Layout.preferredHeight: trackMenu.listHeight
                clip: true
                model: trackMenu.filtered
                delegate: ItemDelegate {
                    id: trackDelegate
                    required property var modelData
                    width: ListView.view.width
                    height: 36
                    readonly property bool isChecked: trackMenu.translation ? modelData.translationActive : modelData.active
                    contentItem: Label {
                        text: (trackDelegate.isChecked ? "✓  " : "     ") + trackDelegate.modelData.label
                        color: Theme.text
                        verticalAlignment: Text.AlignVCenter
                        elide: Text.ElideRight
                    }
                    background: Rectangle {
                        color: trackDelegate.hovered ? Theme.glass : "transparent"
                        radius: 8
                    }
                    onClicked: {
                        trackMenu.chosen(modelData.key)
                        trackMenu.close()
                    }
                }
                Label {
                    anchors.centerIn: parent
                    visible: trackMenu.filtered.length === 0
                    text: qsTr("No matches")
                    color: Theme.muted
                }
            }
            Repeater {
                model: trackMenu.footerLabels
                delegate: ItemDelegate {
                    required property string modelData
                    required property int index
                    Layout.fillWidth: true
                    height: 36
                    contentItem: Label {
                        text: parent.modelData
                        color: Theme.text
                        verticalAlignment: Text.AlignVCenter
                    }
                    background: Rectangle {
                        color: parent.hovered ? Theme.glass : "transparent"
                        radius: 8
                    }
                    onClicked: {
                        trackMenu.close()
                        trackMenu.footerAction(index)
                    }
                }
            }
        }
    }

    TrackMenu {
        id: subMenu
        objectName: "subtitleMenu"
        heading: qsTr("Subtitles")
        options: bar.session.subtitleOptions.slice()
        // Load subtitle file is core and always stays. Find subtitles
        // is the subtitle-search add-on's feature and Generate is the
        // speech add-on's: each only appears while its add-on is
        // installed and enabled (#133, #141).
        readonly property var footerActions: {
            const actions = ["load"]
            if (Plugins.subtitleSearchAvailable)
                actions.push("search")
            if (Plugins.speechAvailable)
                actions.push("generate")
            return actions
        }
        footerLabels: footerActions.map(action => action === "load" ? qsTr("Load subtitle file…")
                                        : action === "search" ? qsTr("Find subtitles…")
                                        : qsTr("Make subtitles…"))
        onChosen: key => bar.session.selectSubtitle(key)
        onFooterAction: index => {
            const action = footerActions[index]
            if (action === "load")
                bar.loadSubtitleRequested()
            else if (action === "search")
                bar.subtitleSearchRequested()
            else if (action === "generate")
                bar.generateSubtitlesRequested()
        }
    }

    TrackMenu {
        id: translationMenu
        objectName: "translationMenu"
        heading: qsTr("Translation")
        translation: true
        // Automatic translation only with its add-on; manual tracks and
        // Load translation file are core and always stay (#133).
        options: (Plugins.translationAvailable
                  ? [{ "key": "auto", "label": qsTr("Automatic (default)"),
                       "translationActive": bar.session.translationKey === "auto" }]
                  : [])
                 .concat(bar.session.subtitleOptions.filter(option => option.canTranslate))
        footerLabels: [qsTr("Load translation file…")]
        onChosen: key => bar.session.selectTranslation(key)
        onFooterAction: bar.loadTranslationRequested()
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
