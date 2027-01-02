import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
import QtQuick.Dialogs
import LangPlayer

SettingsPageColumn {
    required property var host
    SettingsOptionSwitch {
        label: qsTr("Use offline dictionary only")
        checked: Settings.offlineDictionary
        onToggled: on => Settings.offlineDictionary = on
    }
    SettingsHint { text: qsTr("When this is on, clicking a word uses only the dictionary packs downloaded on this computer. LangPlayer does not ask online services for that word, and a translation already shown before is kept when you save the word.") }
    SettingsOptionSwitch {
        label: qsTr("Play a word’s sound when it is clicked")
        checked: Settings.autoPlayWordAudio
        onToggled: on => Settings.autoPlayWordAudio = on
    }

    SettingsSectionTitle { text: qsTr("Offline dictionary packs") }
    SettingsHint { text: qsTr("Dictionary packs are separate downloads with word meanings for one language. They contain data only — no code — and are not part of the app download. When a pack is installed, word lookups use it first. Unless offline dictionary only is on, an online dictionary add-on is asked if the word is not in the pack.") }
    SettingsHint { visible: !Pro.active; text: qsTr("Dictionary packs are part of Pro. Installed packs are paused until Pro is active; your saved words keep their meanings.") }
    Label { Layout.fillWidth: true; visible: DictionaryPacks.packs.length === 0; wrapMode: Text.Wrap; color: Theme.muted; text: Settings.offlineDictionary ? qsTr("No dictionary packs installed yet, so offline lookups will find nothing. Install a pack below or in Add-ons.") : Plugins.dictionaryAvailable ? qsTr("No dictionary packs installed yet. Online meanings come from the dictionary add-on.") : qsTr("No dictionary packs installed yet. Install an online dictionary add-on in Add-ons for online meanings.") }
    Repeater {
        model: DictionaryPacks.packs
        delegate: ColumnLayout {
            id: packRow; required property var modelData; Layout.fillWidth: true; spacing: 4
            RowLayout { Layout.fillWidth: true; spacing: 8
                ColumnLayout { Layout.fillWidth: true; spacing: 2
                    Label { text: packRow.modelData.name + " " + packRow.modelData.version; color: Theme.text; font.bold: true }
                    Label { Layout.fillWidth: true; wrapMode: Text.Wrap; color: Theme.muted; font.pixelSize: 12; text: packRow.modelData.language + (packRow.modelData.definitionLanguage ? " → " + packRow.modelData.definitionLanguage : "") + " · " + packRow.modelData.entryCount + qsTr(" words · ") + packRow.modelData.license }
                    Label { Layout.fillWidth: true; wrapMode: Text.Wrap; color: Theme.muted; font.pixelSize: 12; text: packRow.modelData.attribution }
                }
                Switch { checked: packRow.modelData.enabled; enabled: Pro.active; focusPolicy: Qt.NoFocus; onToggled: DictionaryPacks.setEnabled(packRow.modelData.id, checked) }
                Button { text: qsTr("Update"); flat: true; focusPolicy: Qt.NoFocus; visible: packRow.modelData.canUpdate && Pro.active; enabled: !DictionaryPacks.busy; onClicked: DictionaryPacks.checkUpdate(packRow.modelData.id) }
                Button { text: qsTr("Remove"); flat: true; focusPolicy: Qt.NoFocus; enabled: !DictionaryPacks.busy; onClicked: DictionaryPacks.removePack(packRow.modelData.id) }
            }
        }
    }

    SettingsSectionTitle { text: qsTr("Pronunciation") }
    // Who speaks a word (#161): the computer voice is always a
    // choice; Piper appears only while its add-on is installed and
    // switched on. If Piper was chosen and then removed or switched
    // off, the computer voice speaks and the choice is kept.
    Label { text: qsTr("Voice"); color: Theme.muted }
    PlainComboBox {
        id: speechProviderBox
        objectName: "speechProviderPicker"
        focusPolicy: Qt.NoFocus
        Layout.fillWidth: true
        readonly property var choices: [{ key: "system", label: qsTr("Computer voice") }]
            .concat(Plugins.plugins.filter(pl => pl.type === "voice" && pl.enabled)
                    .map(pl => ({ key: pl.id, label: pl.name })))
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
    SettingsHint {
        readonly property var chosen: Plugins.plugins.find(pl => pl.id === Settings.speechProvider)
        text: Settings.speechProvider !== "system" && chosen && chosen.enabled
              ? qsTr("Words are spoken by %1. Download or remove language voices in Installed plugins.").arg(chosen.name)
              : Settings.speechProvider !== "system"
              ? qsTr("That voice add-on is not installed or is switched off, so the computer voice speaks for now. Your choice is kept.")
              : Plugins.voiceAvailable
              ? qsTr("Words are spoken by a voice on this computer. Choose a voice add-on above to use its downloaded voice instead.")
              : qsTr("Words are spoken by a voice on this computer.")
    }
    SettingsHint {
        visible: (!host.session || host.session.lookup.systemVoices.length === 0)
                 && (Settings.speechProvider === "system" || !Plugins.voiceAvailable)
        text: qsTr("No built-in voices were found on this computer.")
    }
    Repeater {
        model: host.session ? host.session.lookup.systemVoices : []
        delegate: Label {
            required property var modelData
            Layout.fillWidth: true
            wrapMode: Text.Wrap
            color: Theme.text
            text: qsTr("%1 · %2").arg(modelData.name).arg(modelData.locale)
        }
    }
}
