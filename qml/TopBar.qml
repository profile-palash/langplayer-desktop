pragma ComponentBehavior: Bound
import QtQuick
import QtQuick.Controls
import QtQuick.Controls.Material
import QtQuick.Layouts
import LangPlayer

ToolBar {
    id: bar

    property Session session
    // While a video is open the controls sit quieter so they don't compete with the picture.
    readonly property bool watching: session && session.hasMedia
    // Cinema only: the top bar floats over the video, so its three groups
    // each get a rounded translucent pill for readability. Practice keeps
    // the normal header even when a video is open behind it.
    readonly property bool cinema: watching && !learningOpen && Settings.layout === "cinema"
    readonly property bool compactCinema: cinema && width < 980
    readonly property bool compactPlayerHeader: watching && !learningOpen && width < 980
    readonly property real controlsOpacity: cinema ? 1 : watching ? 0.72 : 1

    signal homeRequested()
    signal openRequested()
    signal cycleLayoutRequested()
    signal settingsRequested()
    signal historyRequested()
    signal learningRequested()
    property bool learningOpen: false
    signal practiceRequested(bool practice)
    signal translateRequested()
    signal shortcutsRequested()

    // Cinema: transparent top bar over the full-height video area.
    Material.background: cinema || Theme.glassVariant ? "transparent" : Theme.bg
    Material.elevation: 0
    implicitHeight: 48

    RowLayout {
        anchors.fill: parent
        anchors.leftMargin: bar.cinema ? 8 : 12
        anchors.rightMargin: 8
        spacing: 4

        Rectangle {
            id: leftPill
            objectName: "cinemaLeftPill"
            Layout.alignment: Qt.AlignVCenter
            Layout.preferredHeight: 36
            Layout.preferredWidth: brand.implicitWidth
                                   + (mediaTitle.visible ? Math.min(bar.cinema ? 220 : 320, mediaTitle.implicitWidth) + 12 : 0)
                                   + (bar.cinema ? 24 : 0)
            Layout.maximumWidth: bar.cinema ? Math.max(132, bar.width / 2 - 140)
                                    : bar.compactPlayerHeader ? Math.max(92, rightPill.x - centerPill.width - 48)
                                    : 10000
            radius: 18
            color: bar.cinema ? Theme.cinemaPill : "transparent"

            RowLayout {
                id: leftControls
                anchors.fill: parent
                anchors.leftMargin: bar.cinema ? 12 : 0
                anchors.rightMargin: bar.cinema ? 12 : 0
                spacing: 0

                AbstractButton {
                    id: brand
                    focusPolicy: Qt.NoFocus
                    onClicked: bar.homeRequested()
                    contentItem: Row {
                        spacing: 0
                        Label { text: "Lang"; color: Theme.cyan; font.pixelSize: 18; font.bold: true }
                        Label { text: "Player"; color: Theme.green; font.pixelSize: 18; font.bold: true }
                    }
                    HoverHandler { cursorShape: Qt.PointingHandCursor }
                    ToolTip.visible: hovered && bar.watching
                    ToolTip.text: qsTr("Home — open another video (Ctrl+W)")
                    ToolTip.delay: 600
                }

                Label {
                    id: mediaTitle
                    Layout.fillWidth: true
                    Layout.minimumWidth: 0
                    Layout.maximumWidth: bar.cinema ? 220 : 320
                    Layout.leftMargin: 12
                    visible: !bar.compactCinema && text.length > 0
                    text: bar.session ? bar.session.mediaName : ""
                    color: Theme.muted
                    elide: Text.ElideMiddle
                    font.pixelSize: 12
                }
            }
        }

        Item { Layout.fillWidth: true }
        Item { Layout.fillWidth: true }

        Rectangle {
            id: rightPill
            objectName: "cinemaRightPill"
            Layout.alignment: Qt.AlignVCenter
            Layout.preferredHeight: 36
            Layout.preferredWidth: rightControls.implicitWidth + (bar.cinema ? 16 : 0)
            radius: 18
            color: bar.cinema ? Theme.cinemaPill : "transparent"

            RowLayout {
                id: rightControls
                anchors.fill: parent
                anchors.leftMargin: bar.cinema ? 10 : 0
                anchors.rightMargin: bar.cinema ? 6 : 0
                spacing: 2
                opacity: bar.controlsOpacity
                // Translate on/off, right beside the layout switcher.
                // Automatic translation is an add-on feature: no enabled
                // translation add-on, no switch (#133).
                RowLayout {
                    objectName: "translateSwitchRow"
                    visible: Plugins.translationAvailable
                    spacing: 2
                    Label {
                        visible: !bar.compactCinema
                        text: qsTr("Translate")
                        color: Theme.text
                        font.pixelSize: 14
                    }
                    Switch {
                        id: translateSwitch
                        focusPolicy: Qt.NoFocus
                        checked: bar.session ? bar.session.translateEnabled : false
                        onClicked: bar.translateRequested()
                        implicitWidth: 44
                        implicitHeight: 32
                        indicator: Rectangle {
                            anchors.centerIn: parent
                            width: 38
                            height: 22
                            radius: 11
                            color: translateSwitch.checked ? Theme.text : Theme.glassStrong
                            Rectangle {
                                width: 16
                                height: 16
                                radius: 8
                                anchors.verticalCenter: parent.verticalCenter
                                x: translateSwitch.checked ? parent.width - width - 3 : 3
                                color: translateSwitch.checked ? Theme.bg : Theme.muted
                                Behavior on x { NumberAnimation { duration: 120 } }
                            }
                        }
                        contentItem: Item {}
                        HoverHandler { cursorShape: Qt.PointingHandCursor }
                        ToolTip.visible: hovered
                        ToolTip.text: qsTr("Translation on/off (T)")
                        ToolTip.delay: 600
                    }
                }
                IconButton {
                    iconName: "layout"
                    text: bar.compactCinema ? "" : Settings.layout === "clean" ? qsTr("Clean") : Settings.layout === "study" ? qsTr("Study") : qsTr("Cinema")
                    tip: qsTr("Switch layout: Clean, Study, Cinema (L)")
                    onClicked: bar.cycleLayoutRequested()
                }
                IconButton {
                    objectName: "historyButton"
                    iconName: "schedule"
                    tip: qsTr("Watch history (H)")
                    onClicked: bar.historyRequested()
                }
                IconButton {
                    iconName: "keyboard"
                    tip: qsTr("Keyboard shortcuts (?)")
                    onClicked: bar.shortcutsRequested()
                }
                IconButton {
                    iconName: "settings"
                    tip: qsTr("Settings (Ctrl+,)")
                    onClicked: bar.settingsRequested()
                }
            }
        }
    }

    // Play / Practice switcher, centred in the header bar on every page.
    // In Cinema its existing pill becomes the stronger translucent group
    // background; the switcher itself is unchanged.
    Rectangle {
        id: centerPill
        objectName: "cinemaCentrePill"
        anchors.verticalCenter: parent.verticalCenter
        // Centred, unless a narrow window would push the right-hand
        // controls (Translate, layout, …) over the Practice tab: then it
        // slides left into the free space beside the logo.
        x: {
            // Read the laid-out positions so this moves again after the
            // right-hand controls get their final width.
            const ideal = Math.round((bar.width - width) / 2)
            const leftEdge = leftPill.x + leftPill.width + 8
            const rightEdge = rightPill.x - 8
            const maxX = rightEdge - width
            if (maxX < leftEdge)
                return ideal
            return Math.max(leftEdge, Math.min(ideal, maxX))
        }
        width: tabRow.implicitWidth + 8
        height: 36
        radius: 18
        color: bar.cinema ? Theme.cinemaPill : Theme.glass
        Row {
            id: tabRow
            anchors.centerIn: parent
            spacing: 4
            Repeater {
                model: [{ name: qsTr("Play"), practice: false },
                        { name: qsTr("Practice"), practice: true }]
                delegate: AbstractButton {
                    id: mainTab
                    required property var modelData
                    required property int index
                    readonly property bool selected: bar.learningOpen === modelData.practice
                    focusPolicy: Qt.NoFocus
                    implicitWidth: bar.compactPlayerHeader ? (mainTab.index === 0 ? 64 : 80) : 118
                    implicitHeight: 32
                    onClicked: bar.practiceRequested(modelData.practice)
                    background: Rectangle {
                        radius: 14
                        color: mainTab.selected ? Theme.glassStrong
                               : mainTab.hovered ? Theme.hoverWash : "transparent"
                    }
                    contentItem: Label {
                        text: mainTab.modelData.name
                        horizontalAlignment: Text.AlignHCenter
                        verticalAlignment: Text.AlignVCenter
                        color: mainTab.selected ? Theme.text : Theme.muted
                        font.pixelSize: 14
                        font.bold: mainTab.selected
                    }
                    HoverHandler { cursorShape: Qt.PointingHandCursor }
                }
            }
        }
    }
}
