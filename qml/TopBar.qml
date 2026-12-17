import QtQuick
import QtQuick.Controls
import QtQuick.Controls.Material
import QtQuick.Layouts
import LangPlayer

ToolBar {
    id: bar

    property Session session

    signal homeRequested()
    signal openRequested()
    signal cycleLayoutRequested()
    signal settingsRequested()
    signal shortcutsRequested()

    Material.background: Theme.bg
    Material.elevation: 0
    implicitHeight: 52

    Rectangle {
        anchors.bottom: parent.bottom
        width: parent.width
        height: 1
        color: Theme.border
    }

    RowLayout {
        anchors.fill: parent
        anchors.leftMargin: 12
        anchors.rightMargin: 8
        spacing: 6

        AbstractButton {
            id: brand
            focusPolicy: Qt.NoFocus
            onClicked: bar.homeRequested()
            contentItem: Row {
                spacing: 0
                Label { text: "Lang"; color: Theme.cyan; font.pixelSize: 19; font.bold: true }
                Label { text: "Player"; color: Theme.green; font.pixelSize: 19; font.bold: true }
            }
            HoverHandler { cursorShape: Qt.PointingHandCursor }
            ToolTip.visible: hovered && bar.session.hasMedia
            ToolTip.text: qsTr("Home — open another video (Ctrl+W)")
            ToolTip.delay: 600
        }

        Label {
            Layout.fillWidth: true
            Layout.leftMargin: 12
            text: bar.session.mediaName
            color: Theme.muted
            elide: Text.ElideMiddle
        }

        Label { text: qsTr("Study"); color: Theme.muted; font.pixelSize: 12 }
        ComboBox {
            id: studyCombo
            focusPolicy: Qt.NoFocus
            implicitWidth: 140
            implicitHeight: 36
            topInset: 0
            bottomInset: 0
            font.pixelSize: 14
            model: Settings.languages
            textRole: "name"
            valueRole: "code"
            Component.onCompleted: currentIndex = indexOfValue(Settings.studyLang)
            onActivated: Settings.studyLang = currentValue
            Connections {
                target: Settings
                function onStudyLangChanged() { studyCombo.currentIndex = studyCombo.indexOfValue(Settings.studyLang) }
            }
        }

        Label { text: qsTr("Native"); color: Theme.muted; font.pixelSize: 12 }
        ComboBox {
            id: nativeCombo
            focusPolicy: Qt.NoFocus
            implicitWidth: 140
            implicitHeight: 36
            topInset: 0
            bottomInset: 0
            font.pixelSize: 14
            model: Settings.languages
            textRole: "name"
            valueRole: "code"
            Component.onCompleted: currentIndex = indexOfValue(Settings.nativeLang)
            onActivated: Settings.nativeLang = currentValue
            Connections {
                target: Settings
                function onNativeLangChanged() { nativeCombo.currentIndex = nativeCombo.indexOfValue(Settings.nativeLang) }
            }
        }

        IconButton {
            iconName: "translate"
            text: qsTr("Translate")
            active: bar.session.translateEnabled
            tip: qsTr("Show a translation under each subtitle (T)")
            onClicked: bar.session.translateEnabled = !bar.session.translateEnabled
        }
        IconButton {
            iconName: "layout"
            text: Settings.layout === "clean" ? qsTr("Clean") : Settings.layout === "study" ? qsTr("Study") : qsTr("Cinema")
            tip: qsTr("Switch layout: Clean, Study, Cinema (L)")
            onClicked: bar.cycleLayoutRequested()
        }
        IconButton {
            iconName: "folder"
            tip: qsTr("Open a video (Ctrl+O)")
            onClicked: bar.openRequested()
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
