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

    Rectangle {
        id: card
        anchors.centerIn: parent
        width: Math.min(660, parent.width - 48)
        height: column.implicitHeight + 56
        radius: Theme.radius
        color: Theme.panel
        border.color: Theme.border

        ColumnLayout {
            id: column
            anchors.fill: parent
            anchors.margins: 28
            spacing: 14

            Label {
                text: qsTr("Open a video")
                font.pixelSize: 26
                font.bold: true
            }
            Label {
                Layout.fillWidth: true
                text: qsTr("Paste a link or open a file. Embedded subtitles and audio tracks appear in the player, "
                           + "and every word in a subtitle can be clicked.")
                color: Theme.muted
                wrapMode: Text.WordWrap
            }

            RowLayout {
                Layout.fillWidth: true
                spacing: 8
                TextField {
                    id: urlField
                    Layout.fillWidth: true
                    placeholderText: qsTr("http://server/movie.mkv or a file path")
                    selectByMouse: true
                    onAccepted: home.play()
                    Component.onCompleted: forceActiveFocus()
                }
                Button {
                    text: qsTr("Play")
                    highlighted: true
                    focusPolicy: Qt.NoFocus
                    onClicked: home.play()
                }
            }

            RowLayout {
                Layout.fillWidth: true
                spacing: 12
                Rectangle { Layout.fillWidth: true; implicitHeight: 1; color: Theme.border }
                Label { text: qsTr("or"); color: Theme.muted }
                Rectangle { Layout.fillWidth: true; implicitHeight: 1; color: Theme.border }
            }

            Button {
                Layout.fillWidth: true
                text: qsTr("Open a file from this computer… (Ctrl+O)")
                focusPolicy: Qt.NoFocus
                Material.background: Theme.raised
                onClicked: home.openFileRequested()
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

            ColumnLayout {
                Layout.fillWidth: true
                visible: Settings.recent.length > 0
                spacing: 2
                RowLayout {
                    Layout.fillWidth: true
                    Label { text: qsTr("RECENT"); color: Theme.muted; font.pixelSize: 11; font.letterSpacing: 1 }
                    Item { Layout.fillWidth: true }
                    Label {
                        text: qsTr("Clear")
                        color: Theme.muted
                        font.pixelSize: 11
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
                        implicitHeight: 34
                        contentItem: RowLayout {
                            spacing: 8
                            Label {
                                Layout.fillWidth: true
                                text: Settings.recentLabel(recentItem.modelData)
                                elide: Text.ElideMiddle
                                color: Theme.text
                                verticalAlignment: Text.AlignVCenter
                            }
                            Label {
                                text: Settings.recentSource(recentItem.modelData)
                                color: Theme.muted
                                font.pixelSize: 11
                                verticalAlignment: Text.AlignVCenter
                            }
                        }
                        onClicked: home.session.open(recentItem.modelData)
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
