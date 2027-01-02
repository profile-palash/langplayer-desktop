import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
import QtQuick.Dialogs
import LangPlayer

SettingsPageColumn {
    id: page
    required property var host
    readonly property var asr: host.session ? host.session.asr : null
    readonly property var currentSpeech: asr ? asr.engines.find(e => e.id === asr.currentEngine) : null
    readonly property var speechGroup: Plugins.providerGroups.find(g => g.capability === "speech") || null
    readonly property var searchPlugins: host.installedEnabledPlugins.filter(pl =>
        pl.type === "subtitle-search" || (pl.capabilities || []).includes("quota")
        || (pl.capabilities || []).includes("testConnection"))

    SettingsGroup {
        SettingsRow {
            id: sizeRow
            label: qsTr("Text size")
            Slider {
                Layout.preferredWidth: Math.min(Theme.fieldWidth, Math.round(sizeRow.width * 0.42)) - 48
                from: 0.6
                to: 2.0
                stepSize: 0.1
                value: Settings.subtitleScale
                onMoved: Settings.subtitleScale = value
            }
            Label {
                Layout.preferredWidth: 40
                horizontalAlignment: Text.AlignRight
                text: Math.round(Settings.subtitleScale * 100) + "%"
                font.family: Theme.mono
                color: Theme.text
            }
        }
        SettingsSwitch {
            label: qsTr("Repeat each line")
            hint: qsTr("You can also use the Auto button or the Q key.")
            checked: page.host.session ? page.host.session.autoRepeat : false
            onToggled: on => { if (page.host.session) page.host.session.autoRepeat = on }
        }
        SettingsRow {
            label: qsTr("How many times")
            SettingsCombo {
                id: autoRepeatBox
                readonly property var values: [3, 5, 10, 20, 0]
                model: [qsTr("3 times"), qsTr("5 times"), qsTr("10 times"), qsTr("20 times"), qsTr("Keep repeating")]
                function sync() { currentIndex = Math.max(0, values.indexOf(Settings.autoRepeatCount)) }
                Component.onCompleted: sync()
                onActivated: index => Settings.autoRepeatCount = values[index]
                Connections {
                    target: Settings
                    function onAutoRepeatCountChanged() { autoRepeatBox.sync() }
                }
            }
        }
        SettingsRow {
            last: true
            label: qsTr("Subtitles too early or too late?")
            hint: page.host.session && page.host.session.syncOffsetMs !== 0
                  ? qsTr("Now: %1 s").arg((page.host.session.syncOffsetMs / 1000).toFixed(1))
                  : qsTr("Now: on time")
            AppButton {
                text: qsTr("Earlier")
                enabled: !!page.host.session
                onClicked: page.host.session.adjustSync(-100)
            }
            AppButton {
                text: qsTr("Later")
                enabled: !!page.host.session
                onClicked: page.host.session.adjustSync(100)
            }
            AppButton {
                text: qsTr("Reset")
                enabled: !!page.host.session
                onClicked: page.host.session.syncOffsetMs = 0
            }
        }
    }

    SettingsGroup {
        title: qsTr("Make subtitles")
        ProviderPicker {
            label: qsTr("Make subtitles with")
            group: page.speechGroup
        }
        SettingsRow {
            visible: page.asr && page.asr.engines.length > 1 && !(page.speechGroup && page.speechGroup.providers.length > 1)
            label: qsTr("Make subtitles with")
            SettingsCombo {
                model: page.asr ? page.asr.engines : []
                textRole: "name"
                currentIndex: page.asr ? Math.max(0, page.asr.engines.findIndex(e => e.id === page.asr.currentEngine)) : 0
                onActivated: index => { if (page.asr) page.asr.setCurrentEngine(page.asr.engines[index].id) }
            }
        }
        SettingsRow {
            visible: Plugins.speechAvailable && !!page.currentSpeech && page.currentSpeech.sessionMode !== "session"
            last: true
            label: qsTr("Quality")
            hint: qsTr("Better quality is a bigger download and takes longer.")
            SettingsCombo {
                id: asrBox
                model: page.asr ? page.asr.models : []
                textRole: "label"
                currentIndex: page.asr ? Math.max(0, page.asr.models.findIndex(m => m.id === Settings.asrModel)) : 0
                onActivated: index => { if (page.asr) page.asr.setCurrentModel(page.asr.models[index].id) }
            }
        }
        ColumnLayout {
            Layout.fillWidth: true
            Layout.leftMargin: Theme.spaceL
            Layout.rightMargin: Theme.spaceL
            Layout.topMargin: Theme.spaceS
            Layout.bottomMargin: Theme.spaceS
            visible: Plugins.speechAvailable && !!page.currentSpeech && page.currentSpeech.sessionMode === "session"
            SpeechLanguageList {
                Layout.fillWidth: true
                speech: page.asr
                onVisibleChanged: if (visible && page.asr) page.asr.refreshLanguages()
            }
        }
        JobInvite {
            visible: !Plugins.speechAvailable
            last: true
            label: page.host.proPaused ? qsTr("Making subtitles is paused. Your saved words and history are safe.")
                   : Pro.active ? qsTr("Add a subtitle maker to make subtitles from the sound.")
                   : qsTr("Making subtitles from the sound is part of Pro.")
            paused: page.host.proPaused
            actionText: Pro.active ? qsTr("Add") : qsTr("See Pro")
            onAction: Pro.active ? page.host.openAddonsGroup("Subtitles") : page.host.currentTab = 2
        }
    }

    // Speech add-on settings. Its model catalogue is the Quality
    // choice above, so no catalogue rows are repeated here.
    SettingsAddonList {
        host: page.host
        section: "subtitles"
        pluginFilter: pl => pl.type === "speech"
    }

    SettingsGroup {
        title: qsTr("Find subtitles")
        visible: page.searchPlugins.length > 0 || !Pro.active || page.host.proPaused
        Repeater {
            model: page.searchPlugins
            delegate: ColumnLayout {
                id: searchRow
                required property var modelData
                Layout.fillWidth: true
                spacing: 0
                SettingsRow {
                    label: searchRow.modelData.name
                    hint: {
                        const quota = Plugins.subtitleQuotas[searchRow.modelData.id] || ({})
                        if (!(searchRow.modelData.capabilities || []).includes("quota"))
                            return ""
                        return quota.known
                               ? qsTr("Downloads left today: %1").arg(quota.remaining)
                               : qsTr("Downloads left today: shown after your first subtitle download.")
                    }
                    AppButton {
                        readonly property var testState: Plugins.subtitleTestStates[searchRow.modelData.id] || ({})
                        visible: (searchRow.modelData.capabilities || []).includes("testConnection")
                        text: qsTr("Check connection")
                        enabled: !testState.busy
                        onClicked: Plugins.testSubtitleSearch(searchRow.modelData.id)
                    }
                }
                AddonSettings {
                    Layout.fillWidth: true
                    plugin: searchRow.modelData
                }
                AddonCatalogue {
                    Layout.fillWidth: true
                    host: page.host
                    plugin: searchRow.modelData
                }
            }
        }
        JobInvite {
            visible: page.searchPlugins.length === 0
            last: true
            label: page.host.proPaused ? qsTr("Finding subtitles online is paused. Your saved words and history are safe.")
                   : Pro.active ? qsTr("Add a subtitle finder to find subtitles online.")
                   : qsTr("Finding subtitles online is part of Pro.")
            paused: page.host.proPaused
            actionText: Pro.active ? qsTr("Add") : qsTr("See Pro")
            onAction: Pro.active ? page.host.openAddonsGroup("Subtitles") : page.host.currentTab = 2
        }
    }
}
