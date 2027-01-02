import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
import QtQuick.Dialogs
import LangPlayer

SettingsPageColumn {
    id: page
    required property var host
    readonly property var voicePlugins: host.installedEnabledPlugins.filter(pl => pl.type === "voice")
    readonly property var contextPlugins: host.installedEnabledPlugins.filter(pl => pl.type === "context")
    readonly property var dictionaryPlugins: host.installedEnabledPlugins.filter(pl => pl.type === "dictionary")
    // Hidden included add-ons (#255): on/off only, here in Words.
    readonly property var hiddenPlugins: Plugins.plugins.filter(pl =>
        pl.hidden && Plugins.settingsSectionFor(pl.type, pl.category) === "words")
    readonly property var dictionaryGroup: Plugins.providerGroups.find(g => g.capability === "dictionary") || null
    readonly property var voiceGroup: Plugins.providerGroups.find(g => g.capability === "voice") || null
    readonly property var contextGroup: Plugins.providerGroups.find(g => g.capability === "context") || null

    SettingsGroup {
        title: qsTr("Meanings")
        ProviderPicker {
            label: qsTr("Dictionary")
            group: page.dictionaryGroup
        }
        Repeater {
            model: page.hiddenPlugins
            delegate: SettingsRow {
                required property var modelData
                objectName: "hiddenAddonRow"
                label: modelData.name
                hint: qsTr("Included free. It updates by itself.")
                AppSwitch {
                    objectName: "hiddenAddonSwitch"
                    checked: modelData.enabled
                    onToggled: Plugins.setEnabled(modelData.id, checked)
                }
            }
        }
        SettingsSwitch {
            label: qsTr("Only use downloaded dictionaries")
            hint: qsTr("When this is on, clicking a word uses only the dictionaries downloaded on this computer.")
            checked: Settings.offlineDictionary
            onToggled: on => Settings.offlineDictionary = on
        }
        Repeater {
            model: page.dictionaryPlugins
            delegate: ColumnLayout {
                required property var modelData
                Layout.fillWidth: true
                spacing: 0
                AddonSettings { Layout.fillWidth: true; plugin: modelData }
                AddonCatalogue { Layout.fillWidth: true; host: page.host; plugin: modelData }
            }
        }
        Repeater {
            model: DictionaryPacks.packs
            delegate: SettingsRow {
                id: packRow
                required property var modelData
                label: packRow.modelData.name + " " + packRow.modelData.version
                hint: packRow.modelData.language
                      + (packRow.modelData.definitionLanguage ? " → " + packRow.modelData.definitionLanguage : "")
                      + qsTr(" · ") + packRow.modelData.entryCount + qsTr(" words")
                AppSwitch {
                    checked: packRow.modelData.enabled
                    enabled: Pro.active
                    onToggled: DictionaryPacks.setEnabled(packRow.modelData.id, checked)
                }
                AppButton {
                    text: qsTr("Update")
                    visible: packRow.modelData.canUpdate && Pro.active
                    enabled: !DictionaryPacks.busy
                    onClicked: DictionaryPacks.checkUpdate(packRow.modelData.id)
                }
                AppButton {
                    objectName: "dictionaryPackRemove"
                    text: qsTr("Remove")
                    enabled: Pro.active && !DictionaryPacks.busy
                    onClicked: DictionaryPacks.removePack(packRow.modelData.id)
                }
            }
        }
        SettingsRow {
            visible: DictionaryPacks.packs.length === 0
            label: !Pro.active ? qsTr("Downloaded dictionaries are part of Pro.")
                   : qsTr("No dictionaries downloaded yet.")
            hint: !Pro.active ? qsTr("Your saved words keep their meanings.") : ""
            AppButton {
                visible: Pro.active
                text: qsTr("Add")
                onClicked: page.host.openAddonsGroup("Words & voices")
            }
            AppButton {
                visible: !Pro.active && !page.host.proPaused
                text: qsTr("See Pro")
                onClicked: page.host.currentTab = 2
            }
        }
        // Dictionary licence and credit text must stay visible.
        ColumnLayout {
            Layout.fillWidth: true
            Layout.leftMargin: Theme.spaceL
            Layout.rightMargin: Theme.spaceL
            Layout.topMargin: Theme.spaceS
            Layout.bottomMargin: Theme.spaceM
            spacing: 2
            visible: DictionaryPacks.packs.length > 0
            SettingsHint { text: qsTr("About this dictionary") }
            Repeater {
                model: DictionaryPacks.packs
                delegate: SettingsHint {
                    required property var modelData
                    text: modelData.name + " · " + modelData.license
                          + (modelData.attribution ? " · " + modelData.attribution : "")
                }
            }
        }
    }

    SettingsGroup {
        title: qsTr("Say the word aloud")
        SettingsSwitch {
            label: qsTr("Say the word aloud when it is clicked")
            checked: Settings.autoPlayWordAudio
            onToggled: on => Settings.autoPlayWordAudio = on
        }
        SettingsRow {
            id: voiceRow
            label: qsTr("Voice")
            hint: {
                const chosen = Plugins.plugins.find(pl => pl.id === Settings.speechProvider)
                if (Settings.speechProvider !== "system" && !Pro.active)
                    return qsTr("Downloaded voices are paused, so the computer voice speaks for now. Your choice is kept.")
                if (Settings.speechProvider !== "system" && !(chosen && chosen.enabled))
                    return qsTr("That voice add-on is not installed or is switched off, so the computer voice speaks for now. Your choice is kept.")
                if ((!page.host.session || page.host.session.lookup.systemVoices.length === 0)
                        && (Settings.speechProvider === "system" || !Plugins.voiceAvailable))
                    return qsTr("No built-in voices were found on this computer.")
                return ""
            }
            SettingsCombo {
                id: speechProviderBox
                objectName: "speechProviderPicker"
                readonly property var choices: [{ key: "system", label: qsTr("Computer voice") }]
                    .concat(Pro.active
                            ? Plugins.plugins.filter(pl => pl.type === "voice" && pl.enabled)
                                  .map(pl => ({ key: pl.id, label: pl.name }))
                            : [])
                model: choices
                textRole: "label"
                valueRole: "key"
                function applySync() {
                    const at = choices.findIndex(c => c.key === Settings.speechProvider)
                    currentIndex = at >= 0 ? at : 0
                }
                function sync() { applySync(); speechSyncTimer.restart() }
                Timer { id: speechSyncTimer; interval: 0; onTriggered: speechProviderBox.applySync() }
                Component.onCompleted: sync()
                onChoicesChanged: sync()
                onModelChanged: sync()
                onCountChanged: sync()
                onVisibleChanged: if (visible) sync()
                onActivated: index => Settings.speechProvider = choices[index].key
                Connections {
                    target: Settings
                    function onSpeechProviderChanged() { speechProviderBox.sync() }
                }
                Connections {
                    target: Plugins
                    function onChanged() { speechProviderBox.sync() }
                }
            }
        }
        Repeater {
            model: page.voicePlugins
            delegate: ColumnLayout {
                required property var modelData
                Layout.fillWidth: true
                Layout.leftMargin: Theme.spaceL
                Layout.rightMargin: Theme.spaceL
                VoiceLanguages {
                    Layout.fillWidth: true
                    plugin: modelData
                    active: page.host.opened
                }
                AddonSettings { Layout.fillWidth: true; plugin: modelData }
                AddonCatalogue { Layout.fillWidth: true; host: page.host; plugin: modelData }
            }
        }
        JobInvite {
            visible: page.voicePlugins.length === 0
            last: true
            label: page.host.proPaused ? qsTr("Voice add-ons are paused. Your saved words and history are safe.")
                   : Pro.active ? qsTr("Add a voice add-on to download voices for more languages.")
                   : qsTr("Downloaded voices are part of Pro.")
            paused: page.host.proPaused
            actionText: Pro.active ? qsTr("Add") : qsTr("See Pro")
            onAction: Pro.active ? page.host.openAddonsGroup("Words & voices") : page.host.currentTab = 2
        }
    }

    SettingsGroup {
        title: qsTr("Word help")
        ProviderPicker {
            label: qsTr("Word help add-on")
            group: page.contextGroup
        }
        Repeater {
            model: page.contextPlugins
            delegate: ColumnLayout {
                required property var modelData
                Layout.fillWidth: true
                spacing: 0
                AddonSettings { Layout.fillWidth: true; plugin: modelData }
                AddonCatalogue { Layout.fillWidth: true; host: page.host; plugin: modelData }
            }
        }
        JobInvite {
            visible: page.contextPlugins.length === 0
            last: true
            label: page.host.proPaused ? qsTr("Word help is paused. Your saved words and history are safe.")
                   : Pro.active ? qsTr("Add a word help add-on for extra help under a word meaning.")
                   : qsTr("Extra help under a word meaning is part of Pro.")
            paused: page.host.proPaused
            actionText: Pro.active ? qsTr("Add") : qsTr("See Pro")
            onAction: Pro.active ? page.host.openAddonsGroup("Words & voices") : page.host.currentTab = 2
        }
    }

    SettingsAddonList {
        host: page.host
        section: "words"
        excludeTypes: ["voice", "context", "dictionary"]
    }
}
