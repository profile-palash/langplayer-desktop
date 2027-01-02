pragma ComponentBehavior: Bound
import QtQuick
import QtQuick.Controls
import QtQuick.Controls.Material
import QtQuick.Layouts
import LangPlayer

Dialog {
    id: dialog

    property Session session
    readonly property SubtitleSearchClient client: session ? session.subtitleSearch : null

    parent: Overlay.overlay
    anchors.centerIn: parent
    width: Math.min(720, parent.width - 40)
    height: Math.min(560, parent.height - 40)
    modal: true
    Overlay.modal: ModalDim {}
    focus: true
    title: dialog.client && dialog.client.providerName.length > 0 ? dialog.client.providerName : qsTr("Find subtitles")
    background: Rectangle { color: Theme.bg; radius: 12; border.color: Theme.border }
    standardButtons: Dialog.Cancel
    closePolicy: Popup.CloseOnEscape | Popup.CloseOnPressOutside

    onOpened: {
        languageBox.currentIndex = Math.max(0, Settings.languages.findIndex(l => l.code === Settings.studyLang))
        queryField.text = suggestQuery()
        if (dialog.client)
            dialog.client.clear()
        if (queryField.text.trim().length > 0)
            Qt.callLater(dialog.runSearch)
        queryField.forceActiveFocus()
        queryField.selectAll()
    }

    onClosed: {
        if (dialog.client)
            dialog.client.cancel()
    }

    function suggestQuery() {
        if (!session || !session.hasMedia)
            return ""
        // Clean release filename: "Movie.Name.2020.1080p.WEBRip.x264-FUM.mkv" → "Movie Name 2020"
        let name = session.mediaName
        name = name.replace(/\.[^.]+$/, "")
        name = name.replace(/[._]+/g, " ")
        name = name.replace(/\b(2160p|1080p|720p|480p|bluray|blu ray|webrip|web dl|web-dl|hdtv|hdrip|bdrip|dvdrip|x264|x265|h 264|h 265|hevc|avc|aac|dts|truehd|atmos|proper|repack|extended|unrated|remux|multi|subs|dubbed)\b/gi, " ")
        name = name.replace(/\s+/g, " ").trim()
        return name
    }

    function runSearch() {
        if (!dialog.client)
            return
        const lang = Settings.languages[languageBox.currentIndex]?.code || "en"
        dialog.client.search(queryField.text, lang)
    }

    function pick(row) {
        if (!dialog.client || dialog.client.downloading)
            return
        dialog.client.download(row.id, row.name, row.providerId || "")
    }

    contentItem: ColumnLayout {
        spacing: 12

        RowLayout {
            Layout.fillWidth: true
            spacing: 8

            TextField {
                id: queryField
                Layout.fillWidth: true
                placeholderText: qsTr("Movie or TV Show title…")
                enabled: dialog.client && !dialog.client.searching && !dialog.client.downloading
                onAccepted: dialog.runSearch()
            }

            PlainComboBox {
                id: languageBox
                Layout.preferredWidth: 160
                focusPolicy: Qt.NoFocus
                model: Settings.languages
                textRole: "name"
                enabled: dialog.client && !dialog.client.searching && !dialog.client.downloading
            }

            Button {
                id: searchButton
                text: qsTr("Search")
                Material.background: enabled ? Theme.accent : Theme.panel
                Material.foreground: enabled ? Theme.accentText : Theme.disabledText
                contentItem: Label {
                    text: searchButton.text
                    font: searchButton.font
                    horizontalAlignment: Text.AlignHCenter
                    verticalAlignment: Text.AlignVCenter
                    color: searchButton.enabled ? Theme.accentText : Theme.disabledText
                }
                enabled: dialog.client && queryField.text.trim().length > 0
                         && !dialog.client.searching && !dialog.client.downloading
                onClicked: dialog.runSearch()
            }
        }

        Item {
            Layout.fillWidth: true
            Layout.fillHeight: true

            ListView {
                id: results
                anchors.fill: parent
                clip: true
                model: dialog.client ? dialog.client.results : []
                spacing: 2

                delegate: ItemDelegate {
                    id: row
                    required property var modelData
                    width: results.width
                    height: 52
                    enabled: dialog.client && !dialog.client.downloading
                    onClicked: dialog.pick(modelData)

                    background: Rectangle {
                        color: row.highlighted || row.hovered ? Theme.activeRow : "transparent"
                        radius: 6
                    }

                    contentItem: RowLayout {
                        anchors.fill: parent
                        anchors.leftMargin: 10
                        anchors.rightMargin: 10
                        spacing: 10

                        Label {
                            Layout.fillWidth: true
                            text: row.modelData.name
                            elide: Text.ElideMiddle
                            color: Theme.text
                        }

                        Label {
                            text: "↓ " + row.modelData.downloadsLabel
                            color: Theme.muted
                            font.family: Theme.mono
                            font.pixelSize: 12
                        }

                        Label {
                            visible: row.modelData.trusted
                            text: qsTr("Trusted")
                            color: Theme.green
                            font.pixelSize: 11
                            font.bold: true
                            padding: 4
                            leftPadding: 8
                            rightPadding: 8
                            background: Rectangle {
                                radius: 4
                                color: Qt.rgba(0, 0.9, 0.46, 0.15)
                                border.color: Qt.rgba(0, 0.9, 0.46, 0.35)
                            }
                        }
                        Label {
                            visible: row.modelData.hearingImpaired
                            text: qsTr("For hard of hearing")
                            color: Theme.cyan
                            font.pixelSize: 11
                            font.bold: true
                            padding: 4
                            leftPadding: 8
                            rightPadding: 8
                            background: Rectangle {
                                radius: 4
                                color: Qt.rgba(0, 0.75, 1, 0.12)
                                border.color: Qt.rgba(0, 0.75, 1, 0.35)
                            }
                        }
                        Label {
                            visible: row.modelData.hd
                            text: qsTr("HD")
                            color: Theme.amber
                            font.pixelSize: 11
                            font.bold: true
                            padding: 4
                            leftPadding: 8
                            rightPadding: 8
                            background: Rectangle {
                                radius: 4
                                color: Qt.rgba(1, 0.76, 0.03, 0.12)
                                border.color: Qt.rgba(1, 0.76, 0.03, 0.35)
                            }
                        }
                    }
                }
            }

            Label {
                anchors.centerIn: parent
                visible: dialog.client && !dialog.client.searching && dialog.client.results.length === 0
                         && dialog.client.errorText.length === 0
                text: qsTr("Search for a title to find subtitles")
                color: Theme.muted
            }

            BusyIndicator {
                anchors.centerIn: parent
                running: dialog.client && (dialog.client.searching || dialog.client.downloading)
                visible: running
            }
        }

        Label {
            Layout.fillWidth: true
            visible: dialog.client && dialog.client.errorText.length > 0
            wrapMode: Text.Wrap
            color: Theme.red
            text: dialog.client ? dialog.client.errorText : ""
        }
    }

    Connections {
        target: dialog.client
        function onSubtitleReady() {
            dialog.accept()
        }
    }
}
