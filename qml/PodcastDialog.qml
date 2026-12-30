import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
import LangPlayer

Dialog {
    id: dialog
    objectName: "podcastDialog"
    property Session session
    parent: Overlay.overlay
    anchors.centerIn: parent
    width: Math.min(760, parent ? parent.width - 40 : 760)
    height: Math.min(620, parent ? parent.height - 40 : 620)
    modal: true
    title: qsTr("Podcasts")
    Overlay.modal: ModalDim {}
    background: Rectangle { color: Theme.bg; radius: 12; border.color: Theme.border }
    onOpened: AddonHosts.searchPodcasts(searchField.text)

    contentItem: ColumnLayout {
        spacing: 12
        Label {
            Layout.fillWidth: true
            wrapMode: Text.Wrap
            color: Theme.muted
            text: qsTr("Episodes from the %1 add-on. Each podcast source is its own add-on.").arg(AddonHosts.podcastName)
        }
        RowLayout {
            Layout.fillWidth: true
            spacing: 8
            TextField {
                id: searchField
                Layout.fillWidth: true
                placeholderText: qsTr("Search episodes…")
                onAccepted: AddonHosts.searchPodcasts(text)
            }
            Button {
                text: AddonHosts.podcastBusy ? qsTr("Loading…") : qsTr("Search")
                enabled: !AddonHosts.podcastBusy
                focusPolicy: Qt.NoFocus
                onClicked: AddonHosts.searchPodcasts(searchField.text)
            }
        }
        Label {
            Layout.fillWidth: true
            visible: AddonHosts.podcastError.length > 0
            wrapMode: Text.Wrap
            color: Theme.red
            text: AddonHosts.podcastError
        }
        ListView {
            Layout.fillWidth: true
            Layout.fillHeight: true
            clip: true
            spacing: 8
            model: AddonHosts.episodes
            delegate: Rectangle {
                required property var modelData
                width: ListView.view.width
                implicitHeight: episodeCol.implicitHeight + 24
                radius: 12
                color: Theme.glass
                ColumnLayout {
                    id: episodeCol
                    anchors.fill: parent
                    anchors.margins: 12
                    spacing: 4
                    Label {
                        Layout.fillWidth: true
                        wrapMode: Text.Wrap
                        color: Theme.text
                        font.bold: true
                        text: modelData.title
                    }
                    Label {
                        Layout.fillWidth: true
                        visible: (modelData.description || "").length > 0
                        wrapMode: Text.Wrap
                        maximumLineCount: 3
                        elide: Text.ElideRight
                        color: Theme.muted
                        font.pixelSize: 12
                        text: modelData.description
                    }
                    Button {
                        text: qsTr("Play episode")
                        focusPolicy: Qt.NoFocus
                        onClicked: {
                            dialog.session.openStream(modelData.audioUrl, modelData.title,
                                                      modelData.subtitleUrl || "", AddonHosts.podcastName)
                            dialog.close()
                        }
                    }
                }
            }
        }
        Button {
            Layout.alignment: Qt.AlignRight
            text: qsTr("Close")
            focusPolicy: Qt.NoFocus
            onClicked: dialog.close()
        }
    }
}
