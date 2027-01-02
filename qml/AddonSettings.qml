import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
import QtQuick.Dialogs
import LangPlayer

// Generic add-on settings (issue #132): the add-on declares fields in
// its manifest; core renders/stores them and passes values back to
// that add-on only. Password fields are masked and kept in the
// OS keychain when available (#188), on this computer only.
// Choice, number and switch fields are rows; text, password, folder
// and long-text fields put the label above the control.
ColumnLayout {
    id: addonSettings
    required property var plugin
    property bool hideStorageNote: false
    // Fields shown by a dedicated row elsewhere (a theme's Style)
    // are not rendered again here.
    property var excludeKeys: []
    readonly property var fields: plugin
        ? (plugin.settings || []).filter(f => !excludeKeys.includes(f.key)) : []
    spacing: 0
    property string pendingKey: ""
    visible: plugin !== null && plugin !== undefined && plugin.enabled
             && fields.length > 0
    FileDialog {
        id: filePicker
        onAccepted: Plugins.setPluginSetting(addonSettings.plugin.id, addonSettings.pendingKey,
                                             selectedFile.toString().replace(/^file:\/\//, ""))
    }
    FolderDialog {
        id: folderPicker
        onAccepted: Plugins.setPluginSetting(addonSettings.plugin.id, addonSettings.pendingKey,
                                             selectedFolder.toString().replace(/^file:\/\//, ""))
    }
    Repeater {
        model: addonSettings.fields
        delegate: ColumnLayout {
            id: fieldRow
            objectName: "addonSetting_" + (addonSettings.plugin ? addonSettings.plugin.id : "")
                        + "_" + modelData.key
            required property var modelData
            Layout.fillWidth: true
            spacing: 0
            readonly property var value: addonSettings.plugin
                ? addonSettings.plugin.settingValues[modelData.key] : ""
            readonly property string kind: modelData.type || "text"
            readonly property bool inline: kind === "switch" || kind === "choice" || kind === "number" || kind === "slider"
            readonly property bool shown: !modelData.visibleWhen
                || String(addonSettings.plugin.settingValues[modelData.visibleWhen.key])
                   === String(modelData.visibleWhen.equals)
            visible: shown
            Component.onCompleted: {
                if (modelData.optionsAction)
                    Plugins.refreshSettingOptions(addonSettings.plugin.id, modelData.key)
            }
            SettingsRow {
                id: inlineRow
                visible: fieldRow.inline
                label: fieldRow.modelData.label
                hint: fieldRow.modelData.help || ""
                AppSwitch {
                    visible: fieldRow.kind === "switch"
                    checked: fieldRow.value === true
                    onToggled: Plugins.setPluginSetting(addonSettings.plugin.id,
                                                        fieldRow.modelData.key, checked)
                }
                SettingsCombo {
                    visible: fieldRow.kind === "choice"
                    Component.onCompleted: currentIndex = indexOfValue(fieldRow.value)
                    model: fieldRow.modelData.options || []
                    textRole: "label"
                    valueRole: "value"
                    onActivated: index => Plugins.setPluginSetting(addonSettings.plugin.id,
                                                                   fieldRow.modelData.key,
                                                                   currentValue)
                }
                Slider {
                    visible: fieldRow.kind === "slider"
                    Layout.preferredWidth: Math.min(Theme.fieldWidth, Math.round(inlineRow.width * 0.42)) - 80
                    from: fieldRow.modelData.min !== undefined ? fieldRow.modelData.min : 0
                    to: fieldRow.modelData.max !== undefined ? fieldRow.modelData.max : 100
                    stepSize: fieldRow.modelData.step || 1
                    value: Number(fieldRow.value) || 0
                    onMoved: Plugins.setPluginSetting(addonSettings.plugin.id,
                                                      fieldRow.modelData.key, value)
                }
                SpinBox {
                    visible: fieldRow.kind === "number" || fieldRow.kind === "slider"
                    implicitHeight: Theme.controlHeight
                    from: fieldRow.modelData.min !== undefined ? fieldRow.modelData.min : -1000000
                    to: fieldRow.modelData.max !== undefined ? fieldRow.modelData.max : 1000000
                    stepSize: fieldRow.modelData.step || 1
                    value: Math.round(Number(fieldRow.value) || 0)
                    editable: true
                    onValueModified: Plugins.setPluginSetting(addonSettings.plugin.id,
                                                              fieldRow.modelData.key, value)
                }
            }
            ColumnLayout {
                Layout.fillWidth: true
                Layout.leftMargin: Theme.spaceL
                Layout.rightMargin: Theme.spaceL
                Layout.topMargin: Theme.spaceS
                Layout.bottomMargin: Theme.spaceS
                spacing: Theme.spaceS
                visible: !fieldRow.inline
                Label {
                    text: fieldRow.modelData.label
                    color: Theme.text
                    font.pixelSize: Theme.fontBody
                }
                RowLayout {
                    Layout.fillWidth: true
                    spacing: Theme.spaceS
                    visible: fieldRow.kind === "file" || fieldRow.kind === "folder"
                    AppTextField {
                        Layout.fillWidth: true
                        hint: fieldRow.modelData.placeholder || ""
                        text: fieldRow.value || ""
                        onEditingFinished: Plugins.setPluginSetting(addonSettings.plugin.id,
                                                                    fieldRow.modelData.key, text)
                    }
                    AppButton {
                        text: qsTr("Choose…")
                        onClicked: {
                            addonSettings.pendingKey = fieldRow.modelData.key
                            if (fieldRow.kind === "folder")
                                folderPicker.open()
                            else
                                filePicker.open()
                        }
                    }
                }
                AppTextField {
                    visible: fieldRow.kind === "text" || fieldRow.kind === "password" || fieldRow.kind === "url"
                    Layout.fillWidth: true
                    hint: fieldRow.kind === "password"
                          && addonSettings.plugin.settingSecrets
                          && addonSettings.plugin.settingSecrets[fieldRow.modelData.key]
                          ? qsTr("Saved — type to replace")
                          : (fieldRow.modelData.placeholder || "")
                    echoMode: fieldRow.kind === "password" ? TextInput.Password : TextInput.Normal
                    text: fieldRow.value || ""
                    onEditingFinished: Plugins.setPluginSetting(addonSettings.plugin.id,
                                                                fieldRow.modelData.key, text)
                }
                TextArea {
                    visible: fieldRow.kind === "textarea"
                    Layout.fillWidth: true
                    Layout.preferredHeight: 110
                    leftPadding: Theme.spaceM
                    rightPadding: Theme.spaceM
                    topPadding: Theme.spaceS
                    bottomPadding: Theme.spaceS
                    wrapMode: Text.WrapAtWordBoundaryOrAnywhere
                    clip: true
                    color: Theme.text
                    placeholderText: fieldRow.modelData.placeholder || ""
                    placeholderTextColor: Theme.muted
                    text: fieldRow.value || ""
                    onEditingFinished: Plugins.setPluginSetting(addonSettings.plugin.id,
                                                                fieldRow.modelData.key, text)
                    background: Rectangle { color: Theme.glass; radius: Theme.controlRadius }
                }
                SettingsHint { visible: (fieldRow.modelData.help || "").length > 0; text: fieldRow.modelData.help }
            }
        }
    }
    SettingsHint {
        visible: !addonSettings.hideStorageNote
        Layout.leftMargin: Theme.spaceL
        Layout.rightMargin: Theme.spaceL
        Layout.topMargin: Theme.spaceXs
        Layout.bottomMargin: Theme.spaceS
        text: qsTr("These settings belong to the %1 add-on and are stored on this computer only.").arg(addonSettings.plugin ? addonSettings.plugin.name : "")
              + " " + Plugins.secretStorageText
    }
}
