import QtQuick
import QtQuick.Controls
import QtQuick.Controls.Material
import QtQuick.Layouts
import LangPlayer

Dialog {
    id: dialog

    property Session session

    signal shortcutsRequested()

    parent: Overlay.overlay
    anchors.centerIn: parent
    width: Math.min(560, parent.width - 40)
    height: Math.min(implicitHeight, parent.height - 40)
    modal: true
    focus: true
    title: qsTr("Settings")
    standardButtons: Dialog.Close

    readonly property var providers: [
        { key: "gtx", label: qsTr("Google Translate (free, no key)"), needsKey: false },
        { key: "mymemory", label: qsTr("MyMemory (free, no key)"), needsKey: false },
        { key: "deepl", label: qsTr("DeepL (API key)"), needsKey: true },
        { key: "gemini", label: qsTr("Google Gemini (API key)"), needsKey: true },
        { key: "openai", label: qsTr("OpenAI-compatible (API key)"), needsKey: true }
    ]
    readonly property var current: providers.find(p => p.key === Settings.translationProvider) || providers[0]

    ScrollView {
        anchors.fill: parent
        contentWidth: availableWidth
        clip: true

        GridLayout {
            width: parent.width
            columns: 2
            columnSpacing: 16
            rowSpacing: 10

            Label { Layout.columnSpan: 2; text: qsTr("Translation"); font.bold: true; color: Theme.cyan }

            Label { text: qsTr("Provider") }
            ComboBox {
                Layout.fillWidth: true
                focusPolicy: Qt.NoFocus
                model: dialog.providers
                textRole: "label"
                currentIndex: Math.max(0, dialog.providers.findIndex(p => p.key === Settings.translationProvider))
                onActivated: index => Settings.translationProvider = dialog.providers[index].key
            }

            Label { text: qsTr("API key"); visible: dialog.current.needsKey }
            TextField {
                Layout.fillWidth: true
                visible: dialog.current.needsKey
                echoMode: TextInput.Password
                text: Settings.apiKey
                placeholderText: qsTr("Stored on this computer only")
                onEditingFinished: Settings.apiKey = text
            }

            Label { text: qsTr("Base URL"); visible: Settings.translationProvider === "openai" }
            TextField {
                Layout.fillWidth: true
                visible: Settings.translationProvider === "openai"
                text: Settings.openaiBaseUrl
                onEditingFinished: Settings.openaiBaseUrl = text
            }
            Label { text: qsTr("Model"); visible: Settings.translationProvider === "openai" }
            TextField {
                Layout.fillWidth: true
                visible: Settings.translationProvider === "openai"
                text: Settings.openaiModel
                onEditingFinished: Settings.openaiModel = text
            }

            Item { implicitHeight: 1 }
            Button {
                text: qsTr("Translate this video again")
                flat: true
                enabled: dialog.session.hasMedia
                onClicked: dialog.session.retranslate()
            }

            Label { Layout.columnSpan: 2; Layout.topMargin: 8; text: qsTr("Dictionary"); font.bold: true; color: Theme.cyan }

            Label { text: qsTr("Pronunciation") }
            CheckBox {
                text: qsTr("Play a word’s sound when it is clicked")
                checked: Settings.autoPlayWordAudio
                onToggled: Settings.autoPlayWordAudio = checked
            }

            Label { Layout.columnSpan: 2; Layout.topMargin: 8; text: qsTr("Local ASR"); font.bold: true; color: Theme.cyan }

            Label { text: qsTr("Whisper model") }
            ComboBox {
                Layout.fillWidth: true
                focusPolicy: Qt.NoFocus
                readonly property var asrModels: [
                    { id: "tiny", label: qsTr("Tiny") },
                    { id: "base", label: qsTr("Base (default)") },
                    { id: "small", label: qsTr("Small") },
                    { id: "medium", label: qsTr("Medium") }
                ]
                model: asrModels
                textRole: "label"
                currentIndex: Math.max(0, asrModels.findIndex(m => m.id === Settings.asrModel))
                onActivated: index => Settings.asrModel = asrModels[index].id
            }
            Label {
                Layout.columnSpan: 2
                Layout.fillWidth: true
                wrapMode: Text.Wrap
                color: Theme.muted
                font.pixelSize: 12
                text: qsTr("Models download on demand from the subtitle menu → Generate subtitles (local). Audio is decoded with libmpv.")
            }

            Label { Layout.columnSpan: 2; Layout.topMargin: 8; text: qsTr("Subtitles"); font.bold: true; color: Theme.cyan }

            Label { text: qsTr("Text size") }
            RowLayout {
                Slider {
                    Layout.fillWidth: true
                    from: 0.6
                    to: 2.0
                    stepSize: 0.1
                    value: Settings.subtitleScale
                    onMoved: Settings.subtitleScale = value
                }
                Label { text: Math.round(Settings.subtitleScale * 100) + "%"; font.family: Theme.mono }
            }

            Label { text: qsTr("Delay") }
            RowLayout {
                Label {
                    Layout.fillWidth: true
                    text: qsTr("%1 ms (Z and X change it)").arg(dialog.session.syncOffsetMs)
                    color: Theme.muted
                }
                Button { text: qsTr("Reset"); flat: true; onClicked: dialog.session.syncOffsetMs = 0 }
            }

            Label { Layout.columnSpan: 2; Layout.topMargin: 8; text: qsTr("Playback"); font.bold: true; color: Theme.cyan }

            Label { text: qsTr("Hardware decoding") }
            ComboBox {
                id: hwdecBox
                Layout.fillWidth: true
                focusPolicy: Qt.NoFocus
                readonly property var values: ["auto-safe", "auto", "no"]
                model: [qsTr("Automatic (safe)"), qsTr("Automatic (any)"), qsTr("Off")]
                currentIndex: Math.max(0, values.indexOf(Settings.hwdec))
                onActivated: index => Settings.hwdec = values[index]
            }

            Label { text: qsTr("Read-ahead cache") }
            RowLayout {
                SpinBox {
                    from: 16
                    to: 1024
                    stepSize: 16
                    editable: true
                    value: Settings.cacheForwardMiB
                    onValueModified: Settings.cacheForwardMiB = value
                }
                Label { text: qsTr("MiB"); color: Theme.muted }
            }

            Label { text: qsTr("Stream engine") }
            CheckBox {
                text: qsTr("Read MKV subtitles from the bytes being played")
                checked: Settings.streamEngine
                onToggled: Settings.streamEngine = checked
            }

            Label { text: qsTr("Full transcript") }
            CheckBox {
                text: qsTr("Fetch every subtitle when the video opens")
                checked: Settings.prefetchTranscript
                onToggled: Settings.prefetchTranscript = checked
            }

            Label {
                Layout.columnSpan: 2
                Layout.fillWidth: true
                text: qsTr("Stream engine and transcript changes apply to the next video you open.")
                color: Theme.muted
                font.pixelSize: 12
                wrapMode: Text.Wrap
            }

            Button {
                Layout.columnSpan: 2
                text: qsTr("Keyboard shortcuts…")
                flat: true
                onClicked: {
                    dialog.close()
                    dialog.shortcutsRequested()
                }
            }
        }
    }
}
