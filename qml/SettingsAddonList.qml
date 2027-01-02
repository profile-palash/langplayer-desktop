import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
import QtQuick.Dialogs
import LangPlayer

// Settings of the installed, switched-on add-ons that belong to one
// Settings section (or that match pluginFilter). One card per add-on.
// A card shows when the add-on has something to set or download here;
// with showPresence (Other add-ons) an installed, switched-on add-on
// shows even with no settings, so the section is never empty.
SettingsPageColumn {
    id: list
    required property var host
    property string section: ""
    property var pluginFilter: null
    property var excludeTypes: []
    property var excludeKeys: []
    property bool showPresence: false
    function renderable(pl) {
        return (pl.settings || []).some(f => !list.excludeKeys.includes(f.key))
            || (pl.capabilities || []).includes("downloadableVoices")
            || list.host.catalogueRows(pl).length > 0
    }
    readonly property var shownPlugins: host.installedEnabledPlugins.filter(pl =>
        (!section || Plugins.settingsSectionFor(pl.type, pl.category) === section)
        && (!pluginFilter || pluginFilter(pl))
        && !excludeTypes.includes(pl.type)
        && (list.showPresence || list.renderable(pl)))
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
                excludeKeys: list.excludeKeys
            }
            VoiceLanguages {
                Layout.fillWidth: true
                Layout.leftMargin: Theme.spaceL
                Layout.rightMargin: Theme.spaceL
                plugin: installedRow.modelData
                active: list.host.opened
            }
            AddonCatalogue {
                Layout.fillWidth: true
                host: list.host
                plugin: installedRow.modelData
            }
            SettingsHint {
                visible: list.showPresence && !list.renderable(installedRow.modelData)
                Layout.leftMargin: Theme.spaceL
                Layout.rightMargin: Theme.spaceL
                Layout.bottomMargin: Theme.spaceS
                text: qsTr("Installed and switched on. It has no settings here.")
            }
        }
    }
}
