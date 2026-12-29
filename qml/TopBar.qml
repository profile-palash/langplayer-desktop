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
    readonly property real controlsOpacity: watching ? 0.72 : 1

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
    Material.background: watching && Settings.layout === "cinema" ? "transparent" : Theme.bg
    Material.elevation: 0
    implicitHeight: 48

    RowLayout {
        anchors.fill: parent
        anchors.leftMargin: 12
        anchors.rightMargin: 8
        spacing: 4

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
            Layout.maximumWidth: 220
            Layout.leftMargin: 12
            text: bar.session.mediaName
            color: Theme.muted
            elide: Text.ElideMiddle
            font.pixelSize: 12
        }

        Item { Layout.fillWidth: true }
        Item { Layout.fillWidth: true }
        RowLayout {
            spacing: 2
            opacity: bar.controlsOpacity
            // Translate on/off, right beside the layout switcher.
            RowLayout {
                spacing: 2
                Label {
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
                text: Settings.layout === "clean" ? qsTr("Clean") : Settings.layout === "study" ? qsTr("Study") : qsTr("Cinema")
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

    // Play / Practice switcher, centred in the header bar on every page.
    Rectangle {
        anchors.centerIn: parent
        width: tabRow.implicitWidth + 8
        height: 36
        radius: 18
        color: Theme.glass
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
                    readonly property bool selected: bar.learningOpen === modelData.practice
                    focusPolicy: Qt.NoFocus
                    implicitWidth: 118
                    implicitHeight: 28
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
