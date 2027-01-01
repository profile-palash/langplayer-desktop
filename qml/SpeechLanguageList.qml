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
    spacing: 8

    Label { text: qsTr("Language"); font.bold: true; color: Theme.cyan }
    Label {
        Layout.fillWidth: true; wrapMode: Text.Wrap; color: Theme.muted
        text: qsTr("Tap a downloaded language to use it. Download a language once (about 35 MB); it stays on this computer and works without internet.")
    }
    TextField {
        id: langSearch
        Layout.fillWidth: true
        placeholderText: qsTr("Search languages")
    }
    ListView {
        id: langList
        Layout.fillWidth: true
        Layout.preferredHeight: 140
        clip: true
        model: root.speech ? root.speech.languages.filter(l => langSearch.text.length === 0 || l.name.toLowerCase().includes(langSearch.text.toLowerCase())) : []
        delegate: Rectangle {
            required property var modelData
            width: langList.width
            height: 44
            radius: 8
            color: modelData.selected ? Theme.activeRow : "transparent"
            border.color: modelData.selected ? Theme.cyan : "transparent"
            RowLayout {
                anchors.fill: parent
                anchors.leftMargin: 8
                anchors.rightMargin: 8
                spacing: 8
                ColumnLayout {
                    Layout.fillWidth: true
                    spacing: 1
                    Label { text: modelData.name; color: Theme.text }
                    Label {
                        Layout.fillWidth: true; wrapMode: Text.Wrap; color: Theme.muted; font.pixelSize: 12
                        text: (modelData.sizeBytes / 1048576).toFixed(0) + " MB"
                              + (modelData.downloaded ? qsTr(" · Downloaded") : "")
                              + (modelData.alsoIncludes ? qsTr(" · also includes %1").arg(modelData.alsoIncludes) : "")
                    }
                }
                Label {
                    text: qsTr("Selected"); color: Theme.green; font.bold: true
                    visible: !!modelData.selected
                }
                Button {
                    text: qsTr("Select"); focusPolicy: Qt.NoFocus
                    visible: modelData.downloaded && !modelData.selected
                    enabled: root.speech && !root.speech.languageBusy && !root.speech.busy
                    onClicked: root.speech.setSelectedLanguage(modelData.code)
                }
                Button {
                    text: qsTr("Download"); focusPolicy: Qt.NoFocus
                    visible: !modelData.downloaded
                    enabled: root.speech && !root.speech.languageBusy && !root.speech.busy
                    onClicked: root.speech.downloadLanguage(modelData.code)
                }
                Button {
                    text: qsTr("Remove"); flat: true; focusPolicy: Qt.NoFocus
                    visible: modelData.downloaded
                    enabled: root.speech && !root.speech.languageBusy && !root.speech.busy
                    onClicked: root.speech.removeLanguage(modelData.code)
                }
            }
            MouseArea {
                anchors.fill: parent
                z: -1
                enabled: modelData.downloaded && !modelData.selected
                onClicked: root.speech.setSelectedLanguage(modelData.code)
            }
        }
    }
}
