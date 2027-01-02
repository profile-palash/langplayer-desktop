import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
import LangPlayer

Dialog {
    id: dialog
    objectName: "podcastDialog"
    property Session session
    readonly property bool wide: width >= 760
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
    width: Math.min(1080, parent ? parent.width - 40 : 1080)
    height: Math.min(700, parent ? parent.height - 24 : 700)
    clip: true
    modal: true
    title: qsTr("Podcasts")
    Overlay.modal: ModalDim {}
    background: Rectangle { color: Theme.bg; radius: 12; border.color: Theme.border }
    property var channelFeeds: []
    onOpened: AddonHosts.loadPodcastFeeds()
    function searchChannels(query) { AddonHosts.searchPodcastChannels(query) }
    Connections {
        target: AddonHosts
        function onChanged() { dialog.channelFeeds = AddonHosts.podcastFeeds }
    }

    contentItem: ColumnLayout {
        spacing: 12
        GridLayout {
            Layout.fillWidth: true
            Layout.fillHeight: true
            columns: dialog.wide ? 2 : 1
            columnSpacing: 18
            rowSpacing: 12

            // Left: channels
            ColumnLayout {
                Layout.preferredWidth: dialog.wide ? 300 : -1
                Layout.fillWidth: !dialog.wide
                Layout.fillHeight: dialog.wide
                spacing: 10
                Label {
                    text: qsTr("Top podcasts")
                    color: Theme.text
                    font.bold: true
                    font.pixelSize: 17
                }
                Label {
                    Layout.fillWidth: true
                    wrapMode: Text.Wrap
                    color: Theme.muted
                    font.pixelSize: 13
                    text: qsTr("Top podcasts from Apple. Search for any podcast, or use your own feed.")
                }
                RowLayout {
                    Layout.fillWidth: true
                    spacing: 8
                    TextField {
                        id: channelSearchField
                        Layout.fillWidth: true
                        placeholderText: qsTr("Search podcasts…")
                        onAccepted: AddonHosts.searchPodcastChannels(text)
                    }
                    Button {
                        text: qsTr("Search")
                        enabled: !AddonHosts.podcastBusy
                        focusPolicy: Qt.NoFocus
                        onClicked: AddonHosts.searchPodcastChannels(channelSearchField.text)
                    }
                }
                Flickable {
                    Layout.fillWidth: true
                    Layout.fillHeight: dialog.wide
                    Layout.preferredHeight: dialog.wide ? -1 : 120
                    Layout.minimumHeight: 60
                    clip: true
                    contentHeight: channelCol.implicitHeight
                    Column {
                    id: channelCol
                    objectName: "podcastChannelList"
                    width: parent.width
                    spacing: 8
                    Repeater {
                    model: dialog.channelFeeds
                    delegate: Button {
                        required property var modelData
                        width: channelCol.width
                        focusPolicy: Qt.NoFocus
                        enabled: !AddonHosts.podcastBusy
                        background: Rectangle {
                            radius: 14
                            color: AddonHosts.podcastFeedId === modelData.id ? Theme.accent : Theme.glass
                            border.color: Theme.border
                        }
                        contentItem: ColumnLayout {
                            spacing: 2
                            Label {
                                Layout.fillWidth: true
                                wrapMode: Text.Wrap
                                maximumLineCount: 2
                                elide: Text.ElideRight
                                text: modelData.name
                                color: AddonHosts.podcastFeedId === modelData.id ? Theme.accentText : Theme.text
                                font.bold: true
                                font.pixelSize: 15
                                leftPadding: 14
                                rightPadding: 14
                                topPadding: 10
                            }
                            Label {
                                Layout.fillWidth: true
                                visible: text.length > 0
                                wrapMode: Text.Wrap
                                maximumLineCount: 2
                                elide: Text.ElideRight
                                text: modelData.description || modelData.pluginName || ""
                                color: AddonHosts.podcastFeedId === modelData.id ? Theme.accentText : Theme.muted
                                font.pixelSize: 12
                                leftPadding: 14
                                rightPadding: 14
                                bottomPadding: 10
                            }
                        }
                        ToolTip.visible: hovered && (modelData.description || "").length > 0
                        ToolTip.text: modelData.description || ""
                        onClicked: AddonHosts.selectPodcastFeed(modelData.id, searchField.text)
                    }
                    }
                    }
                }
            }

            // Right: episodes
            ColumnLayout {
                Layout.fillWidth: true
                Layout.fillHeight: true
                spacing: 10
                Label {
                    Layout.fillWidth: true
                    wrapMode: Text.Wrap
                    maximumLineCount: 1
                    elide: Text.ElideRight
                    text: AddonHosts.podcastFeedName.length > 0
                          ? AddonHosts.podcastFeedName : qsTr("Episodes")
                    color: Theme.text
                    font.bold: true
                    font.pixelSize: 17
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
                Label {
                    Layout.fillWidth: true
                    visible: !AddonHosts.podcastBusy && AddonHosts.episodes.length === 0
                             && AddonHosts.podcastError.length === 0
                    wrapMode: Text.Wrap
                    color: Theme.muted
                    text: qsTr("No episodes yet. Pick a channel.")
                }
                ListView {
                    Layout.fillWidth: true
                    Layout.fillHeight: true
                    clip: true
                    spacing: 14
                    model: AddonHosts.episodes
                    delegate: Rectangle {
                        required property var modelData
                        width: ListView.view.width
                        height: episodeCol.implicitHeight + 32
                        radius: 14
                        color: Theme.glass
                        ColumnLayout {
                            id: episodeCol
                            anchors.top: parent.top
                            anchors.left: parent.left
                            anchors.right: parent.right
                            anchors.margins: 16
                            spacing: 6
                            Label {
                                Layout.fillWidth: true
                                wrapMode: Text.Wrap
                                maximumLineCount: 2
                                elide: Text.ElideRight
                                color: Theme.text
                                font.bold: true
                                font.pixelSize: 18
                                lineHeight: 1.25
                                text: modelData.title
                            }
                            Label {
                                Layout.fillWidth: true
                                visible: text.length > 0
                                color: Theme.muted
                                font.pixelSize: 13
                                text: dialog.episodeMeta(modelData)
                            }
                            Label {
                                Layout.fillWidth: true
                                visible: (modelData.description || "").length > 0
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
                                topPadding: 8
                                bottomPadding: 8
                                leftPadding: 18
                                rightPadding: 18
                                font.pixelSize: 15
                                onClicked: {
                                    dialog.session.openStream(modelData.audioUrl, modelData.title,
                                                              modelData.subtitleUrl || "", AddonHosts.podcastFeedName)
                                    dialog.close()
                                }
                            }
                        }
                    }
                }
            }
        }
    }

    // Footer: Close stays visible even in the smallest window.
    footer: DialogButtonBox {
        background: Item {}
        Button {
            text: qsTr("Close")
            focusPolicy: Qt.NoFocus
            DialogButtonBox.buttonRole: DialogButtonBox.RejectRole
            onClicked: dialog.close()
        }
    }
}
