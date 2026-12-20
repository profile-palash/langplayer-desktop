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
    readonly property color controlsColor: watching ? Theme.muted : Theme.text
    readonly property color chevronColor: Theme.muted
    readonly property real controlsOpacity: watching ? 0.72 : 1

    signal homeRequested()
    signal openRequested()
    signal cycleLayoutRequested()
    signal settingsRequested()
    signal learningRequested()
    signal translateRequested()
    signal shortcutsRequested()

    Material.background: Theme.bg
    Material.elevation: 0
    implicitHeight: 48

    Rectangle {
        anchors.bottom: parent.bottom
        width: parent.width
        height: 1
        color: Theme.border
    }

    component FlatLangBox: ComboBox {
        id: box
        required property color labelColor
        required property color arrowColor
        required property real fade

        focusPolicy: Qt.NoFocus
        implicitWidth: 118
        implicitHeight: 28
        topInset: 0
        bottomInset: 0
        leftPadding: 4
        rightPadding: 22
        font.pixelSize: 12
        opacity: fade

        background: Item {}
        contentItem: Text {
            text: box.displayText
            font: box.font
            color: box.labelColor
            verticalAlignment: Text.AlignVCenter
            elide: Text.ElideRight
        }
        indicator: Canvas {
            id: chevron
            x: box.width - width - 4
            y: (box.height - height) / 2
            width: 10
            height: 6
            opacity: box.fade
            onPaint: {
                const ctx = getContext("2d")
                ctx.reset()
                ctx.fillStyle = box.arrowColor
                ctx.moveTo(0, 0)
                ctx.lineTo(width, 0)
                ctx.lineTo(width / 2, height)
                ctx.closePath()
                ctx.fill()
            }
        }
    }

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
            Layout.fillWidth: true
            Layout.leftMargin: 12
            text: bar.session.mediaName
            color: Theme.muted
            elide: Text.ElideMiddle
            font.pixelSize: 12
        }

        RowLayout {
            spacing: 2
            opacity: bar.controlsOpacity

            Label {
                text: qsTr("Study")
                color: Theme.muted
                font.pixelSize: 11
                opacity: bar.watching ? 0.85 : 1
            }
            FlatLangBox {
                id: studyCombo
                labelColor: bar.controlsColor
                arrowColor: bar.chevronColor
                fade: bar.controlsOpacity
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

            Label {
                text: qsTr("Native")
                color: Theme.muted
                font.pixelSize: 11
                Layout.leftMargin: 6
                opacity: bar.watching ? 0.85 : 1
            }
            FlatLangBox {
                id: nativeCombo
                labelColor: bar.controlsColor
                arrowColor: bar.chevronColor
                fade: bar.controlsOpacity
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
                active: bar.session.translateEnabled
                tip: qsTr("Show a translation under each subtitle (T)")
                onClicked: bar.translateRequested()
            }
            IconButton {
                iconName: "signal"
                tip: {
                    const provider = Settings.translationProvider === "gtx" ? qsTr("Channel 1")
                                     : Settings.translationProvider === "mymemory" ? qsTr("Channel 2")
                                     : Settings.translationProvider
                    return GoogleAuth.signedIn
                           ? qsTr("%1 · %2").arg(provider).arg(GoogleAuth.email)
                           : qsTr("%1 · not signed in").arg(provider)
                }
                onClicked: bar.settingsRequested()
            }
            IconButton {
                iconName: "layout"
                text: Settings.layout === "clean" ? qsTr("Clean") : Settings.layout === "study" ? qsTr("Study") : qsTr("Cinema")
                tip: qsTr("Switch layout: Clean, Study, Cinema (L)")
                onClicked: bar.cycleLayoutRequested()
            }
            IconButton {
                iconName: "school"
                tip: qsTr("Learning")
                onClicked: bar.learningRequested()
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
