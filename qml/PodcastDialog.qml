import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
import LangPlayer

Dialog {
    id: dialog
    objectName: "podcastDialog"
    property Session session
    // Episode list style (#243): "cards" (bigger cards) or "roomy"
    // (roomier list). Screenshot comparison for Palash; default cards.
    property string episodeStyle: "cards"
    function episodeDate(raw) {
        if (!raw)
            return ""
        const d = new Date(raw + "T00:00:00")
        return isNaN(d) ? "" : Qt.formatDate(d, "d MMM yyyy")
    }
    function episodeMeta(ep) {
        const parts = []
        const date = episodeDate(ep.published || "")
        if (date.length > 0)
            parts.push(date)
        if (ep.duration > 0)
            parts.push(qsTr("%1 min").arg(Math.max(1, Math.round(ep.duration / 60))))
        if ((ep.subtitleUrl || "").length > 0)
            parts.push(qsTr("Subtitles"))
        return parts.join(" · ")
    }
    parent: Overlay.overlay
    anchors.centerIn: parent
    width: Math.min(880, parent ? parent.width - 40 : 880)
    height: Math.min(680, parent ? parent.height - 40 : 680)
    modal: true
    title: qsTr("Podcasts")
    Overlay.modal: ModalDim {}
    background: Rectangle { color: Theme.bg; radius: 12; border.color: Theme.border }
    onOpened: AddonHosts.loadPodcastFeeds()

    contentItem: ColumnLayout {
        spacing: 12
        Label {
            Layout.fillWidth: true
            wrapMode: Text.Wrap
            color: Theme.muted
            text: qsTr("Pick a podcast, then play an episode. Or use your own feed from the add-on settings.")
        }
        Flow {
            Layout.fillWidth: true
            spacing: 8
            Repeater {
                model: AddonHosts.podcastFeeds
                delegate: Button {
                    required property var modelData
                    text: modelData.pluginName ? modelData.name + " · " + modelData.pluginName : modelData.name
                    focusPolicy: Qt.NoFocus
                    highlighted: AddonHosts.podcastFeedId === modelData.id
                    enabled: !AddonHosts.podcastBusy
                    background: Rectangle {
                        radius: 16
                        color: AddonHosts.podcastFeedId === modelData.id ? Theme.accent : Theme.glass
                        border.color: Theme.border
                    }
                    contentItem: Label {
                        text: modelData.pluginName ? modelData.name + " · " + modelData.pluginName : modelData.name
                        color: AddonHosts.podcastFeedId === modelData.id ? Theme.bg : Theme.text
                        horizontalAlignment: Text.AlignHCenter
                        verticalAlignment: Text.AlignVCenter
                        leftPadding: 12
                        rightPadding: 12
                        topPadding: 4
                        bottomPadding: 4
                        font.pixelSize: 13
                    }
                    ToolTip.visible: hovered && (modelData.description || "").length > 0
                    ToolTip.text: modelData.description || ""
                    onClicked: AddonHosts.selectPodcastFeed(modelData.id, searchField.text)
                }
            }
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
            spacing: dialog.episodeStyle === "cards" ? 14 : 10
            model: AddonHosts.episodes
            delegate: Rectangle {
                required property var modelData
                readonly property bool cards: dialog.episodeStyle === "cards"
                width: ListView.view.width
                height: episodeCol.implicitHeight + (cards ? 32 : 28)
                radius: 14
                color: Theme.glass
                ColumnLayout {
                    id: episodeCol
                    anchors.top: parent.top
                    anchors.left: parent.left
                    anchors.right: parent.right
                    anchors.margins: cards ? 16 : 14
                    spacing: cards ? 6 : 5
                    Label {
                        Layout.fillWidth: true
                        wrapMode: Text.Wrap
                        maximumLineCount: 2
                        elide: Text.ElideRight
                        color: Theme.text
                        font.bold: true
                        font.pixelSize: cards ? 18 : 17
                        lineHeight: 1.25
                        text: modelData.title
                    }
                    Label {
                        Layout.fillWidth: true
                        visible: text.length > 0
                        color: Theme.muted
                        font.pixelSize: cards ? 13 : 12
                        text: dialog.episodeMeta(modelData)
                    }
                    Label {
                        Layout.fillWidth: true
                        visible: cards && (modelData.description || "").length > 0
                        wrapMode: Text.Wrap
                        maximumLineCount: 3
                        elide: Text.ElideRight
                        color: Theme.muted
                        font.pixelSize: 14
                        lineHeight: 1.35
                        text: modelData.description
                    }
                    Button {
                        text: qsTr("Play episode")
                        focusPolicy: Qt.NoFocus
                        topPadding: cards ? 8 : 6
                        bottomPadding: cards ? 8 : 6
                        leftPadding: 18
                        rightPadding: 18
                        font.pixelSize: cards ? 15 : 14
                        onClicked: {
                            dialog.session.openStream(modelData.audioUrl, modelData.title,
                                                      modelData.subtitleUrl || "", AddonHosts.podcastFeedName)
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
