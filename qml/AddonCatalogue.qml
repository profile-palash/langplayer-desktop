import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
import LangPlayer

// Download/Remove rows for one add-on's declared catalogue, in the
// Settings section for its job. Speech add-ons get no rows here:
// their models are the Quality choice under Make subtitles, and a
// second list could disagree about what is downloaded.
ColumnLayout {
    id: catalogue
    required property var host
    required property var plugin
    spacing: 0
    visible: rows.length > 0
    readonly property var rows: plugin ? host.catalogueRows(plugin) : []
    Repeater {
        model: catalogue.rows
        delegate: SettingsRow {
            id: catRow
            objectName: "addonCatalogue_" + catalogue.plugin.id + "_" + modelData.id
            required property var modelData
            label: modelData.label
            hint: modelData.sizeBytes > 0 ? qsTr("%1 MB").arg((modelData.sizeBytes / 1048576).toFixed(1)) : ""
            AppButton {
                text: qsTr("Download")
                visible: !Plugins.catalogueItemInstalled(catalogue.plugin.id, catRow.modelData.id)
                onClicked: Plugins.downloadCatalogueItem(catalogue.plugin.id, catRow.modelData.id)
            }
            AppButton {
                text: qsTr("Remove")
                visible: Plugins.catalogueItemInstalled(catalogue.plugin.id, catRow.modelData.id)
                onClicked: Plugins.removeCatalogueItem(catalogue.plugin.id, catRow.modelData.id)
            }
        }
    }
}
