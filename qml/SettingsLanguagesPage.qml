import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
import QtQuick.Dialogs
import LangPlayer

SettingsPageColumn {
    id: page
    required property var host
    readonly property var translationGroup: Plugins.providerGroups.find(g => g.capability === "translate") || null
    readonly property var translatePlugins: host.installedEnabledPlugins.filter(pl => pl.type === "translate")

    SettingsGroup {
        SettingsRow {
            id: studyRow
            label: qsTr("I am learning")
            SettingsCombo {
                id: studyCombo
                objectName: "studyLanguagePicker"
                model: Settings.languages
                textRole: "name"
                valueRole: "code"
                Component.onCompleted: currentIndex = indexOfValue(Settings.studyLang)
                onActivated: Settings.studyLang = currentValue
                Connections {
                    target: Settings
                    function onStudyLangChanged() { studyCombo.currentIndex = studyCombo.indexOfValue(Settings.studyLang) }
                }
            }
        }
        SettingsRow {
            label: qsTr("My language")
            SettingsCombo {
                id: nativeCombo
                objectName: "nativeLanguagePicker"
                model: Settings.languages
                textRole: "name"
                valueRole: "code"
                Component.onCompleted: currentIndex = indexOfValue(Settings.nativeLang)
                onActivated: Settings.nativeLang = currentValue
                Connections {
                    target: Settings
                    function onNativeLangChanged() { nativeCombo.currentIndex = nativeCombo.indexOfValue(Settings.nativeLang) }
                }
            }
        }
        // Only while a translation add-on is enabled (#133).
        SettingsSwitch {
            objectName: "settingsTranslateToggle"
            visible: Plugins.translationAvailable
            last: true
            label: qsTr("Show my language under subtitles")
            hint: qsTr("Subtitles are in the language you are learning.")
            checked: page.host.session ? page.host.session.translateEnabled : false
            onToggled: on => { if (page.host.session) page.host.session.translateEnabled = on }
        }
        JobInvite {
            visible: !Plugins.translationAvailable
            last: true
            label: page.host.proPaused ? qsTr("Showing your language under subtitles is paused. Your saved words and history are safe.")
                   : Pro.active ? qsTr("Add a translation add-on to see your language under subtitles.")
                   : qsTr("Seeing your language under subtitles is part of Pro.")
            paused: page.host.proPaused
            actionText: Pro.active ? qsTr("Add") : qsTr("See Pro")
            onAction: Pro.active ? page.host.openAddonsGroup("Translation") : page.host.currentTab = 2
        }
    }

    SettingsGroup {
        visible: Plugins.translationAvailable || page.translatePlugins.length > 0
        ProviderPicker {
            label: qsTr("Translation add-on")
            group: page.translationGroup
        }
        Repeater {
            model: page.translatePlugins
            delegate: ColumnLayout {
                required property var modelData
                Layout.fillWidth: true
                spacing: 0
                AddonSettings { Layout.fillWidth: true; plugin: modelData }
                AddonCatalogue { Layout.fillWidth: true; host: page.host; plugin: modelData }
            }
        }
        SettingsRow {
            last: true
            label: qsTr("Translate this video again")
            hint: qsTr("Use this after you change the translation add-on or its settings.")
            AppButton {
                text: qsTr("Translate again")
                enabled: page.host.session && page.host.session.hasMedia
                onClicked: page.host.session.retranslate()
            }
        }
    }
}
