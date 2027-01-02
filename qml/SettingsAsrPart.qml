import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
import QtQuick.Dialogs
import LangPlayer

SettingsPageColumn {
    required property var host
    readonly property var asr: host.session ? host.session.asr : null
    Label { text: qsTr("Make subtitles with"); color: Theme.muted; visible: asr && asr.engines.length > 0 }
    PlainComboBox {
        focusPolicy: Qt.NoFocus
        Layout.fillWidth: true
        visible: asr && asr.engines.length > 0
        model: asr ? asr.engines : []
        textRole: "name"
        currentIndex: asr ? Math.max(0, asr.engines.findIndex(e => e.id === asr.currentEngine)) : 0
        onActivated: index => { if (asr) asr.setCurrentEngine(asr.engines[index].id) }
    }
    readonly property var currentSpeech: asr ? asr.engines.find(e => e.id === asr.currentEngine) : null
    Label {
        text: currentSpeech ? qsTr("%1 quality").arg(currentSpeech.name) : qsTr("Quality")
        color: Theme.muted
        visible: !!currentSpeech && currentSpeech.sessionMode !== "session"
    }
    PlainComboBox {
        id: asrBox
        focusPolicy: Qt.NoFocus
        Layout.fillWidth: true
        visible: !!currentSpeech && currentSpeech.sessionMode !== "session"
        model: asr ? asr.models : []
        textRole: "label"
        currentIndex: asr ? Math.max(0, asr.models.findIndex(m => m.id === Settings.asrModel)) : 0
        onActivated: index => { if (asr) asr.setCurrentModel(asr.models[index].id) }
    }
    SpeechLanguageList {
        Layout.fillWidth: true
        visible: !!currentSpeech && currentSpeech.sessionMode === "session"
        speech: asr
        onVisibleChanged: if (visible && asr) asr.refreshLanguages()
    }
    SettingsHint {
        text: qsTr("Making subtitles uses a separate add-on, so the app itself stays small. Its downloads happen only when needed, and only load while subtitles are being made.")
    }
}
