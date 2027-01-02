import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
import QtQuick.Dialogs
import LangPlayer

SettingsPageColumn {
    id: page
    required property var host
    readonly property var games: host.installedEnabledPlugins.filter(pl => pl.type === "word-game")
    readonly property var tutors: host.installedEnabledPlugins.filter(pl => pl.type === "ai-tutor")

    SettingsGroup {
        title: qsTr("Games")
        Repeater {
            model: Plugins.providerGroups.filter(g => g.capability === "word-game")
            delegate: ProviderPicker {
                required property var modelData
                label: modelData.label
                group: modelData
            }
        }
        Repeater {
            model: page.games
            delegate: ColumnLayout {
                required property var modelData
                Layout.fillWidth: true
                SettingsRow { label: modelData.name; hint: modelData.gameDescription || "" }
                AddonSettings { Layout.fillWidth: true; plugin: modelData }
                AddonCatalogue { Layout.fillWidth: true; host: page.host; plugin: modelData }
            }
        }
        JobInvite {
            visible: page.games.length === 0
            last: true
            label: page.host.proPaused ? qsTr("Games are paused. Your saved words and history are safe.")
                   : Pro.active ? qsTr("Add a game to practise your words.")
                   : qsTr("Games with your saved words are part of Pro.")
            paused: page.host.proPaused
            actionText: Pro.active ? qsTr("Add") : qsTr("See Pro")
            onAction: Pro.active ? page.host.openAddonsGroup("Practice") : page.host.currentTab = 2
        }
    }

    SettingsGroup {
        title: qsTr("AI tutor")
        Repeater {
            model: Plugins.providerGroups.filter(g => g.capability === "ai-tutor")
            delegate: ProviderPicker {
                required property var modelData
                label: modelData.label
                group: modelData
            }
        }
        Repeater {
            model: page.tutors
            delegate: ColumnLayout {
                required property var modelData
                Layout.fillWidth: true
                spacing: 0
                AddonSettings { Layout.fillWidth: true; plugin: modelData }
                AddonCatalogue { Layout.fillWidth: true; host: page.host; plugin: modelData }
            }
        }
        JobInvite {
            visible: page.tutors.length === 0
            last: true
            label: page.host.proPaused ? qsTr("The AI tutor is paused. Your saved words and history are safe.")
                   : Pro.active ? qsTr("Add an AI tutor to practise with.")
                   : qsTr("The AI tutor is part of Pro.")
            paused: page.host.proPaused
            actionText: Pro.active ? qsTr("Add") : qsTr("See Pro")
            onAction: Pro.active ? page.host.openAddonsGroup("Practice") : page.host.currentTab = 2
        }
    }
}
