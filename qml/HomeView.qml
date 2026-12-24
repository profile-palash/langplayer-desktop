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

                // Logo mark + name
                RowLayout {
                    Layout.alignment: Qt.AlignHCenter
                    spacing: 12
                    Rectangle {
                        implicitWidth: 52; implicitHeight: 52; radius: 16
                        gradient: Gradient {
                            orientation: Gradient.Horizontal
                            GradientStop { position: 0.0; color: Theme.accent }
                            GradientStop { position: 1.0; color: Theme.cyan }
                        }
                        Icon {
                            anchors.centerIn: parent
                            name: "play"; size: 28; color: "white"
                        }
                    }
                    Label {
                        text: qsTr("LangPlayer")
                        font.pixelSize: 28
                        font.bold: true
                        color: Theme.text
                    }
                }

                Label {
                    Layout.alignment: Qt.AlignHCenter
                    Layout.fillWidth: true
                    horizontalAlignment: Text.AlignHCenter
                    text: qsTr("Learn with movies you love")
                    font.pixelSize: 21
                    font.bold: true
                    color: Theme.text
                    wrapMode: Text.WordWrap
                }
                Label {
                    Layout.alignment: Qt.AlignHCenter
                    Layout.fillWidth: true
                    horizontalAlignment: Text.AlignHCenter
                    text: qsTr("Open a video, read the subtitles, tap any word to see what it means.")
                    color: Theme.muted
                    font.pixelSize: 14
                    wrapMode: Text.WordWrap
                }

                // Feature chips
                RowLayout {
                    Layout.alignment: Qt.AlignHCenter
                    spacing: 8
                    Repeater {
                        model: [
                            { icon: "subtitles", text: qsTr("Two subtitles") },
                            { icon: "translate", text: qsTr("Tap a word") },
                            { icon: "school", text: qsTr("Save words") }
                        ]
                        delegate: Rectangle {
                            required property var modelData
                            implicitWidth: chipRow.implicitWidth + 24
                            implicitHeight: 34
                            radius: 17
                            color: Theme.glass
                            RowLayout {
                                id: chipRow
                                anchors.centerIn: parent
                                spacing: 6
                                Icon { name: parent.parent.modelData.icon; size: 16; color: Theme.accent }
                                Label { text: parent.parent.modelData.text; font.pixelSize: 12; color: Theme.text }
                            }
                        }
                    }
                }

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
                            gradient: Gradient {
                                orientation: Gradient.Horizontal
                                GradientStop { position: 0.0; color: Theme.accent }
                                GradientStop { position: 1.0; color: Theme.cyan }
                            }
                            opacity: parent.down ? 0.85 : 1.0
                        }
                        contentItem: RowLayout {
                            spacing: 6
                            Icon { name: "play"; size: 18; color: "white" }
                            Label { text: qsTr("Play"); color: "white"; font.bold: true; font.pixelSize: 15 }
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

                // Recent
                ColumnLayout {
                    Layout.fillWidth: true
                    visible: Settings.recent.length > 0
                    spacing: 6
                    RowLayout {
                        Layout.fillWidth: true
                        Label {
                            text: qsTr("Continue watching")
                            font.pixelSize: 14; font.bold: true; color: Theme.text
                        }
                        Item { Layout.fillWidth: true }
                        Label {
                            text: qsTr("Clear")
                            color: Theme.muted
                            font.pixelSize: 12
                            TapHandler { onTapped: Settings.clearRecent() }
                            HoverHandler { cursorShape: Qt.PointingHandCursor }
                        }
                    }
                    Repeater {
                        model: Settings.recent.slice(0, 5)
                        delegate: ItemDelegate {
                            id: recentItem
                            required property string modelData
                            Layout.fillWidth: true
                            focusPolicy: Qt.NoFocus
                            implicitHeight: 52
                            background: Rectangle {
                                radius: 14
                                color: recentItem.hovered ? Theme.glass : "transparent"
                            }
                            contentItem: RowLayout {
                                spacing: 12
                                Rectangle {
                                    implicitWidth: 36; implicitHeight: 36; radius: 12
                                    color: Theme.glass
                                    Icon {
                                        anchors.centerIn: parent
                                        name: "play"; size: 18; color: Theme.accent
                                    }
                                }
                                Label {
                                    Layout.fillWidth: true
                                    text: Settings.recentLabel(recentItem.modelData)
                                    elide: Text.ElideMiddle
                                    color: Theme.text
                                    font.pixelSize: 14
                                    verticalAlignment: Text.AlignVCenter
                                }
                                Rectangle {
                                    implicitWidth: sourceLabel.implicitWidth + 18
                                    implicitHeight: 24
                                    radius: 12
                                    color: Theme.glass
                                    Label {
                                        id: sourceLabel
                                        anchors.centerIn: parent
                                        text: Settings.recentSource(recentItem.modelData)
                                        color: Theme.muted
                                        font.pixelSize: 11
                                    }
                                }
                            }
                            onClicked: home.session.open(recentItem.modelData)
                        }
                    }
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
