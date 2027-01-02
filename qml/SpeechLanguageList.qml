pragma ComponentBehavior: Bound
import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
import LangPlayer

// Session speech add-on languages (#250): tap a downloaded language
// to select it; the choice persists and is mirrored in Settings.
ColumnLayout {
    id: root
    property AsrEngine speech
    readonly property bool compactWindow: Window.window ? Window.window.height < 650 : false
    spacing: 8

    Label { text: qsTr("Language"); font.bold: true; color: Theme.cyan }
    Label {
        Layout.fillWidth: true; wrapMode: Text.Wrap; color: Theme.muted
        text: qsTr("Tap a downloaded language to use it. Download a language once (about 35 MB); it stays on this computer and works without internet.")
    }
    AppTextField {
        id: langSearch
        Layout.fillWidth: true
        implicitHeight: 48
        hint: qsTr("Search languages")
    }
    ListView {
        id: langList
        Layout.fillWidth: true
        Layout.preferredHeight: root.compactWindow ? 190 : 280
        clip: true
        spacing: 4
        model: root.speech ? root.speech.languages.filter(l => langSearch.text.length === 0 || l.name.toLowerCase().includes(langSearch.text.toLowerCase())) : []
        ScrollBar.vertical: SlimScrollBar {
            id: languageScrollBar
            interactive: true
            visible: size < 1
            width: 6
        }
        delegate: Rectangle {
            id: languageRow
            required property var modelData
            width: Math.max(0, langList.width - 12)
            height: Math.max(56, Math.ceil(rowContent.implicitHeight + 16))
            implicitHeight: Math.max(56, Math.ceil(rowContent.implicitHeight + 16))
            radius: 8
            color: languageRow.modelData.selected ? Theme.activeRow : "transparent"
            border.color: languageRow.modelData.selected ? Theme.cyan : "transparent"

            RowLayout {
                id: rowContent
                anchors.left: parent.left
                anchors.right: parent.right
                anchors.leftMargin: 10
                anchors.rightMargin: 8
                anchors.verticalCenter: parent.verticalCenter
                spacing: 12

                ColumnLayout {
                    Layout.fillWidth: true
                    Layout.minimumWidth: 0
                    Layout.alignment: Qt.AlignVCenter
                    spacing: 3
                    Label {
                        Layout.fillWidth: true
                        Layout.minimumWidth: 0
                        text: languageRow.modelData.name
                        color: Theme.text
                        wrapMode: Text.WrapAtWordBoundaryOrAnywhere
                    }
                    Label {
                        Layout.fillWidth: true
                        Layout.minimumWidth: 0
                        wrapMode: Text.WrapAtWordBoundaryOrAnywhere; color: Theme.muted; font.pixelSize: 12
                        text: (languageRow.modelData.sizeBytes / 1048576).toFixed(0) + " MB"
                              + (languageRow.modelData.downloaded ? qsTr(" · Downloaded") : "")
                              + (languageRow.modelData.alsoIncludes ? qsTr(" · also includes %1").arg(languageRow.modelData.alsoIncludes) : "")
                    }
                }

                RowLayout {
                    Layout.alignment: Qt.AlignVCenter
                    spacing: 4

                    Item {
                        id: primaryAction
                        Layout.preferredWidth: Math.max(downloadButton.implicitWidth, selectButton.implicitWidth, selectedLabel.implicitWidth)
                        Layout.minimumWidth: Layout.preferredWidth
                        Layout.preferredHeight: Math.max(Theme.controlHeight, selectedLabel.implicitHeight)
                        Layout.alignment: Qt.AlignVCenter

                        Label {
                            id: selectedLabel
                            anchors.centerIn: parent
                            text: qsTr("Selected"); color: Theme.green; font.bold: true
                            visible: !!languageRow.modelData.selected
                        }
                        Button {
                            id: selectButton
                            anchors.fill: parent
                            topInset: 0; bottomInset: 0
                            topPadding: 6; bottomPadding: 6
                            leftPadding: 12; rightPadding: 12
                            text: qsTr("Select"); focusPolicy: Qt.NoFocus
                            visible: languageRow.modelData.downloaded && !languageRow.modelData.selected
                            enabled: root.speech && !root.speech.languageBusy && !root.speech.busy
                            onClicked: root.speech.setSelectedLanguage(languageRow.modelData.code)
                        }
                        Button {
                            id: downloadButton
                            anchors.fill: parent
                            topInset: 0; bottomInset: 0
                            topPadding: 6; bottomPadding: 6
                            leftPadding: 12; rightPadding: 12
                            text: qsTr("Download"); focusPolicy: Qt.NoFocus
                            visible: !languageRow.modelData.downloaded
                            enabled: root.speech && !root.speech.languageBusy && !root.speech.busy
                            onClicked: root.speech.downloadLanguage(languageRow.modelData.code)
                        }
                    }
                    Button {
                        topInset: 0; bottomInset: 0
                        topPadding: 6; bottomPadding: 6
                        leftPadding: 8; rightPadding: 8
                        Layout.alignment: Qt.AlignVCenter
                        Layout.preferredHeight: primaryAction.height
                        text: qsTr("Remove"); flat: true; focusPolicy: Qt.NoFocus
                        visible: languageRow.modelData.downloaded
                        enabled: root.speech && !root.speech.languageBusy && !root.speech.busy
                        onClicked: root.speech.removeLanguage(languageRow.modelData.code)
                    }
                }
            }
            MouseArea {
                anchors.fill: parent
                z: -1
                enabled: languageRow.modelData.downloaded && !languageRow.modelData.selected
                onClicked: root.speech.setSelectedLanguage(languageRow.modelData.code)
            }
            Rectangle {
                anchors.left: parent.left
                anchors.right: parent.right
                anchors.bottom: parent.bottom
                anchors.leftMargin: 10
                anchors.rightMargin: 10
                height: 1
                color: Theme.glass
                visible: !languageRow.modelData.selected
            }
        }
    }
}
