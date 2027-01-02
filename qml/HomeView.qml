pragma ComponentBehavior: Bound
import QtQuick
import QtQuick.Controls
import QtQuick.Controls.Material
import QtQuick.Layouts
import LangPlayer

Item {
    id: home

    property Session session
    property MpvItem player

    signal openFileRequested()
    signal podcastsRequested()

    function focusLinkField() {
        urlField.forceActiveFocus()
    }

    function play() {
        const text = urlField.text.trim()
        if (text.length === 0)
            return
        urlField.clear()
        home.session.open(text)
    }

    Flickable {
        anchors.fill: parent
        contentHeight: Math.max(height, card.height + 72)
        clip: true

        Rectangle {
            id: card
            anchors.horizontalCenter: parent.horizontalCenter
            y: Math.max(28, (parent.height - height) / 2 - 14)
            width: Math.min(680, parent.width - 48)
            height: column.implicitHeight + 64
            radius: 24
            color: "transparent"

            ColumnLayout {
                id: column
                anchors.fill: parent
                anchors.margins: 32
                spacing: 16

                Item { implicitHeight: 4 }

                // Link + Play
                RowLayout {
                    Layout.fillWidth: true
                    spacing: 10
                    TextField {
                        id: urlField
                        Layout.fillWidth: true
                        implicitHeight: 52
                        // Custom placeholder below: Material floats its own on focus.
                        placeholderText: ""
                        selectByMouse: true
                        leftPadding: 18
                        font.pixelSize: 15
                        background: Rectangle {
                            radius: 26
                            color: urlField.activeFocus ? Theme.glassStrong : Theme.glass
                        }
                        onAccepted: home.play()
                        Component.onCompleted: forceActiveFocus()
                        Label {
                            anchors.left: parent.left
                            anchors.leftMargin: 18
                            anchors.verticalCenter: parent.verticalCenter
                            visible: urlField.text.length === 0
                            text: qsTr("Paste a video link…")
                            color: Theme.muted
                            font.pixelSize: 15
                        }
                    }
                    Button {
                        implicitHeight: 52
                        implicitWidth: 118
                        focusPolicy: Qt.NoFocus
                        onClicked: home.play()
                        background: Rectangle {
                            radius: 26
                            color: Theme.text
                            opacity: parent.down ? 0.85 : 1.0
                        }
                        contentItem: RowLayout {
                            spacing: 6
                            Icon { name: "play"; size: 18; color: Theme.readableOn(Theme.text, Theme.bg) }
                            Label { text: qsTr("Play"); color: Theme.readableOn(Theme.text, Theme.bg); font.bold: true; font.pixelSize: 15 }
                        }
                    }
                }

                Button {
                    Layout.fillWidth: true
                    implicitHeight: 52
                    focusPolicy: Qt.NoFocus
                    onClicked: home.openFileRequested()
                    background: Rectangle {
                        radius: 26
                        color: parent.hovered ? Theme.glassStrong : Theme.glass
                    }
                    contentItem: RowLayout {
                        spacing: 8
                        Item { Layout.fillWidth: true }
                        Icon { name: "folder"; size: 20; color: Theme.accent }
                        Label {
                            text: qsTr("Open a file from this computer")
                            color: Theme.text; font.pixelSize: 15
                        }
                        Label { text: qsTr("Ctrl+O"); color: Theme.muted; font.pixelSize: 12 }
                        Item { Layout.fillWidth: true }
                    }
                }
                Button {
                    Layout.fillWidth: true
                    implicitHeight: 52
                    visible: Plugins.podcastAvailable
                    objectName: "podcastsButton"
                    focusPolicy: Qt.NoFocus
                    onClicked: home.podcastsRequested()
                    background: Rectangle { radius: 26; color: parent.hovered ? Theme.glassStrong : Theme.glass }
                    contentItem: RowLayout {
                        spacing: 8
                        Item { Layout.fillWidth: true }
                        Icon { name: "audio"; size: 20; color: Theme.accent }
                        Label { text: qsTr("Podcasts"); color: Theme.text; font.pixelSize: 15 }
                        Item { Layout.fillWidth: true }
                    }
                }
                Label {
                    Layout.alignment: Qt.AlignHCenter
                    text: qsTr("…or drop a video anywhere on this window")
                    color: Theme.muted
                    font.pixelSize: 12
                }

                Label {
                    Layout.fillWidth: true
                    visible: home.session.errorText.length > 0
                    text: home.session.errorText
                    color: Theme.red
                    wrapMode: Text.Wrap
                }

            }
        }
    }

    Label {
        anchors.horizontalCenter: parent.horizontalCenter
        anchors.bottom: parent.bottom
        anchors.bottomMargin: 14
        text: qsTr("© %1 LangPlayer. Md Palash Hossain.").arg(new Date().getFullYear())
        color: Theme.muted
        font.pixelSize: 12
    }
}
