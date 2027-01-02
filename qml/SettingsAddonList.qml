import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
import QtQuick.Dialogs
import LangPlayer

// Settings of the installed, switched-on add-ons that belong to one
// Settings section (or that match pluginFilter). One card per add-on.
SettingsPageColumn {
    id: list
    required property var host
    property string section: ""
    property var pluginFilter: null
    property var excludeTypes: []
    readonly property var shownPlugins: host.installedSettingPlugins.filter(pl =>
        (!section || Plugins.settingsSectionFor(pl.type, pl.category) === section)
        && (!pluginFilter || pluginFilter(pl))
        && !excludeTypes.includes(pl.type))
    visible: shownPlugins.length > 0

    Repeater {
        model: list.shownPlugins
        delegate: SettingsGroup {
            id: installedRow
            required property var modelData
            title: modelData.name
            AddonSettings {
                Layout.fillWidth: true
                plugin: installedRow.modelData
            }
            VoiceLanguages {
                Layout.fillWidth: true
                plugin: installedRow.modelData
                active: list.host.opened
            }
            Repeater {
                model: list.host.catalogueRows(installedRow.modelData)
                delegate: SettingsRow {
                    id: catRow
                    required property var modelData
                    label: modelData.label
                    hint: modelData.sizeBytes > 0 ? qsTr("%1 MB").arg((modelData.sizeBytes / 1048576).toFixed(1)) : ""
                    AppButton {
                        text: qsTr("Download")
                        visible: !Plugins.catalogueItemInstalled(installedRow.modelData.id, catRow.modelData.id)
                        onClicked: Plugins.downloadCatalogueItem(installedRow.modelData.id, catRow.modelData.id)
                    }
                    AppButton {
                        text: qsTr("Remove")
                        visible: Plugins.catalogueItemInstalled(installedRow.modelData.id, catRow.modelData.id)
                        onClicked: Plugins.removeCatalogueItem(installedRow.modelData.id, catRow.modelData.id)
                    }
                }
            }
        }
    }
}
