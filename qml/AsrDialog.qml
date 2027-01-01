pragma ComponentBehavior: Bound
import QtQuick
import QtQuick.Controls
import QtQuick.Controls.Material
import QtQuick.Layouts
import LangPlayer

Dialog {
    id: dialog

    property Session session
    readonly property AsrEngine asr: session ? session.asr : null
    property int selectedAudioId: 0

    parent: Overlay.overlay
    anchors.centerIn: parent
    width: Math.min(480, parent.width - 40)
    modal: true
    Overlay.modal: ModalDim {}
    focus: true
    title: qsTr("Generate subtitles (local)")
    background: Rectangle { color: Theme.bg; radius: 12; border.color: Theme.border }
    standardButtons: Dialog.Close

    readonly property bool tinySelected: dialog.asr && dialog.asr.engines.some(e => e.id === dialog.asr.currentEngine && e.sessionMode === "session")
    onOpened: {
        if (dialog.asr) { dialog.asr.refreshPlugin(); if (dialog.tinySelected) dialog.asr.refreshLanguages() }
        const tracks = dialog.session ? dialog.session.audioOptions : []
        const active = tracks.find(t => t.active)
        dialog.selectedAudioId = active ? active.id : (tracks.length ? tracks[0].id : 0)
        audioBox.currentIndex = Math.max(0, tracks.findIndex(t => t.id === dialog.selectedAudioId))
    }

    ColumnLayout {
        anchors.fill: parent
        spacing: 12

        Label {
            Layout.fillWidth: true
            wrapMode: Text.Wrap
            color: Theme.muted
            text: qsTr("Uses a speech add-on on this computer. Nothing is uploaded. Subtitles are made chunk by chunk while the video keeps playing.")
        }

        Label {
            Layout.fillWidth: true
            wrapMode: Text.Wrap
            visible: dialog.asr && !dialog.asr.pluginInstalled
            color: Theme.amber
            text: qsTr("No speech add-on installed. Install a speech add-on in Settings → Add-ons first.")
        }

        Label { text: qsTr("Make subtitles with"); font.bold: true; color: Theme.cyan; visible: dialog.asr && dialog.asr.engines.length > 0 }
        PlainComboBox {
            Layout.fillWidth: true
            focusPolicy: Qt.NoFocus
            visible: dialog.asr && dialog.asr.engines.length > 0
            enabled: !dialog.asr || !dialog.asr.busy
            model: dialog.asr ? dialog.asr.engines : []
            textRole: "name"
            currentIndex: dialog.asr ? Math.max(0, dialog.asr.engines.findIndex(e => e.id === dialog.asr.currentEngine)) : 0
            onActivated: index => { if (dialog.asr) dialog.asr.setCurrentEngine(dialog.asr.engines[index].id) }
        }

        Label { text: qsTr("Model"); font.bold: true; color: Theme.cyan; visible: !dialog.tinySelected }
        PlainComboBox {
            id: modelBox
            visible: !dialog.tinySelected
            Layout.fillWidth: true
            focusPolicy: Qt.NoFocus
            model: dialog.asr ? dialog.asr.models : []
            textRole: "label"
            currentIndex: {
                if (!dialog.asr)
                    return 0
                const id = dialog.asr.currentModel
                const i = dialog.asr.models.findIndex(m => m.id === id)
                return Math.max(0, i)
            }
            onActivated: index => {
                if (dialog.asr)
                    dialog.asr.setCurrentModel(dialog.asr.models[index].id)
            }
        }

        RowLayout {
            Layout.fillWidth: true
            visible: !dialog.tinySelected
            Button {
                text: qsTr("Download")
                enabled: dialog.asr && !dialog.asr.busy
                onClicked: dialog.asr.downloadModel(dialog.asr.currentModel)
            }
            Button {
                text: qsTr("Delete")
                flat: true
                enabled: dialog.asr && !dialog.asr.busy
                         && dialog.asr.models.some(m => m.id === dialog.asr.currentModel && m.installed)
                onClicked: dialog.asr.deleteModel(dialog.asr.currentModel)
            }
            Item { Layout.fillWidth: true }
            Label {
                visible: dialog.asr && dialog.asr.models.some(m => m.id === dialog.asr.currentModel && m.installed)
                text: qsTr("Installed")
                color: Theme.green
            }
        }


        Label { text: qsTr("Language"); font.bold: true; color: Theme.cyan; visible: dialog.tinySelected }
        Label {
            Layout.fillWidth: true; wrapMode: Text.Wrap; color: Theme.muted; visible: dialog.tinySelected
            text: qsTr("Download a language once (about 35 MB). It stays on this computer and works without internet.")
        }
        TextField {
            id: langSearch
            Layout.fillWidth: true
            visible: dialog.tinySelected
            placeholderText: qsTr("Search languages")
        }
        ListView {
            id: langList
            Layout.fillWidth: true
            Layout.preferredHeight: 140
            visible: dialog.tinySelected
            clip: true
            model: dialog.asr ? dialog.asr.languages.filter(l => langSearch.text.length === 0 || l.name.toLowerCase().includes(langSearch.text.toLowerCase())) : []
            delegate: RowLayout {
                required property var modelData
                width: langList.width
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
                Button {
                    text: qsTr("Download"); focusPolicy: Qt.NoFocus
                    visible: !modelData.downloaded
                    enabled: dialog.asr && !dialog.asr.languageBusy && !dialog.asr.busy
                    onClicked: dialog.asr.downloadLanguage(modelData.code)
                }
                Button {
                    text: qsTr("Remove"); flat: true; focusPolicy: Qt.NoFocus
                    visible: modelData.downloaded
                    enabled: dialog.asr && !dialog.asr.languageBusy && !dialog.asr.busy
                    onClicked: dialog.asr.removeLanguage(modelData.code)
                }
            }
        }

        Label { text: qsTr("Audio track"); font.bold: true; color: Theme.cyan }
        PlainComboBox {
            id: audioBox
            Layout.fillWidth: true
            focusPolicy: Qt.NoFocus
            model: dialog.session ? dialog.session.audioOptions : []
            textRole: "label"
            enabled: !dialog.asr || !dialog.asr.busy
            onActivated: index => {
                const tracks = dialog.session ? dialog.session.audioOptions : []
                if (index >= 0 && index < tracks.length)
                    dialog.selectedAudioId = tracks[index].id
            }
        }
        Label {
            Layout.fillWidth: true
            visible: !(dialog.session && dialog.session.audioOptions.length > 0)
            wrapMode: Text.Wrap
            color: Theme.muted
            text: qsTr("No audio tracks detected yet — open a video first.")
        }

        ProgressBar {
            Layout.fillWidth: true
            visible: dialog.asr && dialog.asr.busy
            value: dialog.asr ? dialog.asr.progress : 0
        }
        Label {
            Layout.fillWidth: true
            wrapMode: Text.Wrap
            color: Theme.muted
            text: dialog.asr ? dialog.asr.statusText : ""
        }
        Label {
            Layout.fillWidth: true
            wrapMode: Text.Wrap
            visible: dialog.asr && dialog.asr.errorText.length > 0
            color: Theme.amber
            text: dialog.asr ? dialog.asr.errorText : ""
        }

        RowLayout {
            Layout.fillWidth: true
            Button {
                text: qsTr("Start from playhead")
                highlighted: true
                enabled: dialog.session && dialog.session.hasMedia && dialog.asr && dialog.asr.pluginInstalled && !dialog.asr.busy
                         && dialog.selectedAudioId !== 0
                onClicked: dialog.session.generateSubtitlesLocal(dialog.selectedAudioId)
            }
            Button {
                text: qsTr("Cancel")
                enabled: dialog.asr && dialog.asr.busy
                onClicked: dialog.asr.cancel()
            }
            Item { Layout.fillWidth: true }
        }
    }
}
