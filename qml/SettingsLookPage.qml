import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
import QtQuick.Dialogs
import LangPlayer

SettingsPageColumn {
    id: appearancePage
    required property var host
    // Installed-only theme picker (#150): no theme add-on installed
    // and switched on means no picker, just Light/Dark/System.
    readonly property var themeAddons: !Pro.active ? [] : Plugins.plugins.filter(pl => pl.type === "theme" && pl.enabled)
    readonly property var activeAddon: themeAddons.find(pl => pl.id === Settings.activeThemeId) || null

    SettingsGroup {
        SettingsRow {
            id: modeRow
            label: qsTr("Light or dark")
            hint: appearancePage.activeAddon
                  ? qsTr("%1 decides light or dark. Choose Default below to use Light, Dark, or Same as my computer again.")
                        .arg(appearancePage.activeAddon.name)
                  : qsTr("Same as my computer follows the light or dark setting of your desktop.")
            SettingsCombo {
                id: themeBox
                objectName: "themeModePicker"
                enabled: !appearancePage.activeAddon
                readonly property var modes: [
                    { key: "light", label: qsTr("Light") },
                    { key: "dark", label: qsTr("Dark") },
                    { key: "system", label: qsTr("Same as my computer") }
                ]
                model: modes
                textRole: "label"
                function sync() { currentIndex = Math.max(0, modes.findIndex(m => m.key === Settings.themeMode)) }
                Component.onCompleted: sync()
                onActivated: index => Settings.themeMode = modes[index].key
                Connections {
                    target: Settings
                    function onThemeModeChanged() { themeBox.sync() }
                }
            }
        }
        SettingsRow {
            visible: Plugins.themeAvailable
            label: qsTr("Theme")
            hint: qsTr("A theme changes colours and font only.")
            SettingsCombo {
                id: themeAddonBox
                objectName: "themeAddonPicker"
                readonly property var choices: [{ id: "", name: qsTr("Default") }].concat(appearancePage.themeAddons)
                model: choices
                textRole: "name"
                valueRole: "id"
                // Issue #159: choices is a fresh array whenever the plugin
                // list changes, and ComboBox resets currentIndex to 0 when
                // its model is replaced — after onChoicesChanged has already
                // run. So sync now and again on the next event-loop turn.
                function applySync() {
                    const at = choices.findIndex(c => c.id === Settings.activeThemeId)
                    currentIndex = at >= 0 ? at : 0
                }
                function sync() { applySync(); syncTimer.restart() }
                Timer { id: syncTimer; interval: 0; onTriggered: themeAddonBox.applySync() }
                Component.onCompleted: sync()
                onChoicesChanged: sync()
                onModelChanged: sync()
                onCountChanged: sync()
                onVisibleChanged: if (visible) sync()
                onActivated: index => Settings.activeThemeId = choices[index].id
                Connections {
                    target: Settings
                    function onActiveThemeIdChanged() { themeAddonBox.sync() }
                }
                Connections {
                    target: Plugins
                    function onChanged() { themeAddonBox.sync() }
                }
            }
        }
        // Style (variant) of the active theme, stored as the add-on's own setting.
        SettingsRow {
            last: true
            visible: !!appearancePage.activeAddon
                     && (appearancePage.activeAddon.themeVariants || []).length > 1
            label: qsTr("Style")
            SettingsCombo {
                id: themeVariantBox
                objectName: "themeVariantPicker"
                readonly property var variants: appearancePage.activeAddon
                                                ? (appearancePage.activeAddon.themeVariants || []) : []
                model: variants
                textRole: "label"
                valueRole: "id"
                function applySync() {
                    if (!appearancePage.activeAddon)
                        return
                    const chosen = appearancePage.activeAddon.settingValues.variant
                    const at = variants.findIndex(v => v.id === chosen)
                    currentIndex = at >= 0 ? at : 0
                }
                function sync() { applySync(); variantSyncTimer.restart() }
                Timer { id: variantSyncTimer; interval: 0; onTriggered: themeVariantBox.applySync() }
                Component.onCompleted: sync()
                onVariantsChanged: sync()
                onModelChanged: sync()
                onCountChanged: sync()
                onVisibleChanged: if (visible) sync()
                onActivated: index => Plugins.setPluginSetting(appearancePage.activeAddon.id,
                                                               "variant", variants[index].id)
                Connections {
                    target: Plugins
                    function onChanged() { themeVariantBox.sync() }
                }
            }
        }
    }
    // Theme add-on settings and downloads, apart from Style above:
    // the variant field itself is the Style row, never shown twice.
    SettingsAddonList {
        host: appearancePage.host
        section: "look"
        excludeKeys: ["variant"]
    }
}
