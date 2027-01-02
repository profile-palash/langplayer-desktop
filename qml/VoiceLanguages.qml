import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
import QtQuick.Dialogs
import LangPlayer

ColumnLayout {
    id: voiceLanguages
    required property var plugin
    required property bool active
    spacing: 6
    visible: plugin !== null && plugin !== undefined && plugin.enabled
             && (plugin.capabilities || []).includes("downloadableVoices")
    readonly property var state: plugin ? (Plugins.voiceStates[plugin.id] || {}) : ({})
    readonly property var rows: plugin ? (Plugins.voiceCatalogues[plugin.id] || []) : []
    function refreshIfActive() {
        if (active && visible)
            Plugins.refreshVoiceLanguages(plugin.id)
    }
    Component.onCompleted: refreshIfActive()
    onActiveChanged: refreshIfActive()
    SettingsHint { text: qsTr("Download a voice for each language you want %1 to speak. A voice is only downloaded when you tap Download here.").arg(voiceLanguages.plugin ? voiceLanguages.plugin.name : "") }
    Button {
        text: qsTr("Refresh")
        flat: true
        focusPolicy: Qt.NoFocus
        objectName: "voiceRefresh_" + (voiceLanguages.plugin ? voiceLanguages.plugin.id : "")
        enabled: voiceLanguages.state.busy !== true
        onClicked: Plugins.refreshVoiceLanguages(voiceLanguages.plugin.id)
    }
    Label {
        Layout.fillWidth: true
        visible: voiceLanguages.state.busy !== true && voiceLanguages.rows.length === 0
        wrapMode: Text.Wrap
        color: Theme.muted
        text: qsTr("No language voices were reported by this add-on yet. Tap Refresh to check again.")
    }
    Repeater {
        model: voiceLanguages.rows
        delegate: RowLayout {
            id: voiceRow
            required property var modelData
            Layout.fillWidth: true
            spacing: 8
            ColumnLayout {
                Layout.fillWidth: true
                Layout.minimumWidth: 0
                spacing: 2
                Label {
                    Layout.fillWidth: true
                    Layout.minimumWidth: 0
                    text: voiceRow.modelData.name
                    color: Theme.text
                    font.bold: true
                    wrapMode: Text.WrapAtWordBoundaryOrAnywhere
                }
                Label {
                    Layout.fillWidth: true
                    wrapMode: Text.Wrap
                    color: Theme.muted
                    font.pixelSize: 12
                    text: (voiceRow.modelData.sizeBytes > 0
                               ? qsTr("%1 MB · ").arg((voiceRow.modelData.sizeBytes / 1048576).toFixed(1))
                               : "")
                          + (voiceRow.modelData.downloaded ? qsTr("Downloaded")
                                                           : qsTr("Not downloaded"))
                }
            }
            Button {
                text: qsTr("Download")
                objectName: "voiceDownload_" + voiceRow.modelData.pluginId + "_" + voiceRow.modelData.code
                focusPolicy: Qt.NoFocus
                visible: !voiceRow.modelData.downloaded
                enabled: voiceLanguages.state.busy !== true
                onClicked: Plugins.downloadVoice(voiceRow.modelData.code, voiceLanguages.plugin.id)
            }
            Button {
                text: qsTr("Remove")
                flat: true
                objectName: "voiceRemove_" + voiceRow.modelData.pluginId + "_" + voiceRow.modelData.code
                focusPolicy: Qt.NoFocus
                visible: voiceRow.modelData.downloaded
                enabled: voiceLanguages.state.busy !== true
                onClicked: Plugins.removeVoice(voiceRow.modelData.code, voiceLanguages.plugin.id)
            }
        }
    }
}
