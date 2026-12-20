import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
import LangPlayer

Dialog {
    id: dialog

    property Session session

    signal shortcutsRequested()
    signal signInRequested(string purpose, string key)

    function askRestore(id, name) {
        confirmRestore.fileId = id
        confirmRestore.fileName = name
        confirmRestore.open()
    }

    function openPage(pageId) {
        const i = pages.findIndex(p => p.id === pageId)
        if (i >= 0)
            categoryList.currentIndex = i
        open()
    }

    parent: Overlay.overlay
    anchors.centerIn: parent
    width: Math.min(980, parent ? parent.width - 40 : 980)
    height: Math.min(680, parent ? parent.height - 40 : 680)
    modal: true
    focus: true
    title: qsTr("Settings")
    standardButtons: Dialog.Close
    padding: 0
    clip: true
    Overlay.modal: ModalDim {}

    readonly property var pages: [
        { id: "translation", title: qsTr("Translation") },
        { id: "dictionary", title: qsTr("Dictionary") },
        { id: "context", title: qsTr("Context AI") },
        { id: "asr", title: qsTr("Local ASR") },
        { id: "subtitles", title: qsTr("Subtitles") },
        { id: "playback", title: qsTr("Playback") },
        { id: "account", title: qsTr("Google account") },
        { id: "backup", title: qsTr("Backups") }
    ]
    readonly property var providers: [
        { key: "gtx", label: qsTr("Channel 1"), needsKey: false },
        { key: "mymemory", label: qsTr("Channel 2"), needsKey: false },
        { key: "deepl", label: qsTr("DeepL (API key)"), needsKey: true },
        { key: "gemini", label: qsTr("Google Gemini (API key)"), needsKey: true },
        { key: "openai", label: qsTr("OpenAI-compatible (API key)"), needsKey: true }
    ]
    readonly property var current: providers.find(p => p.key === Settings.translationProvider) || providers[0]

    component FlatCombo: ComboBox {
        id: box
        focusPolicy: Qt.NoFocus
        background: Rectangle {
            radius: 6
            color: box.hovered || box.pressed ? Theme.raised : "transparent"
        }
    }

    contentItem: RowLayout {
        spacing: 0

        Rectangle {
            Layout.preferredWidth: 210
            Layout.fillHeight: true
            color: Theme.panel

            ListView {
                id: categoryList
                anchors.fill: parent
                anchors.topMargin: 12
                anchors.bottomMargin: 12
                clip: true
                currentIndex: 0
                model: dialog.pages
                delegate: Rectangle {
                    required property var modelData
                    required property int index
                    width: categoryList.width
                    height: 40
                    color: categoryList.currentIndex === index ? Theme.activeRow
                           : catHover.hovered ? Theme.panel2 : "transparent"
                    Label {
                        anchors.verticalCenter: parent.verticalCenter
                        anchors.left: parent.left
                        anchors.right: parent.right
                        anchors.leftMargin: 16
                        anchors.rightMargin: 12
                        text: modelData.title
                        elide: Text.ElideRight
                        color: categoryList.currentIndex === index ? Theme.cyan : Theme.text
                    }
                    HoverHandler { id: catHover }
                    TapHandler { onTapped: categoryList.currentIndex = index }
                }
            }
        }

        Rectangle { width: 1; Layout.fillHeight: true; color: Theme.border }

        StackLayout {
            Layout.fillWidth: true
            Layout.fillHeight: true
            currentIndex: categoryList.currentIndex

            PageScroll { TranslationPage { host: dialog } }
            PageScroll { DictionaryPage {} }
            PageScroll { ContextPage { host: dialog } }
            PageScroll { AsrPage {} }
            PageScroll { SubtitlesPage { host: dialog } }
            PageScroll { PlaybackPage { host: dialog } }
            PageScroll { AccountPage { host: dialog } }
            PageScroll { BackupPage { host: dialog } }
        }
    }

    // The page is as wide as the pane, with padding inside the scroll view. Long lines wrap
    // instead of painting past the dialog.
    component PageScroll: ScrollView {
        id: scroller
        clip: true
        contentWidth: availableWidth
        ScrollBar.horizontal.policy: ScrollBar.AlwaysOff
        default property alias pageContent: holder.data

        Item {
            width: scroller.availableWidth
            implicitHeight: holder.implicitHeight + 40
            height: implicitHeight

            ColumnLayout {
                id: holder
                anchors.left: parent.left
                anchors.right: parent.right
                anchors.top: parent.top
                anchors.leftMargin: 24
                anchors.rightMargin: 24
                anchors.topMargin: 20
                spacing: 14
            }
        }
    }

    component PageColumn: ColumnLayout {
        spacing: 14
        Layout.fillWidth: true
    }

    component SectionTitle: Label {
        Layout.fillWidth: true
        wrapMode: Text.Wrap
        font.bold: true
        color: Theme.cyan
        font.pixelSize: 16
    }

    component OptionSwitch: RowLayout {
        id: option
        property string label
        property bool checked
        signal toggled(bool on)
        Layout.fillWidth: true
        spacing: 12
        Switch {
            Layout.alignment: Qt.AlignTop
            checked: option.checked
            focusPolicy: Qt.NoFocus
            onToggled: option.toggled(checked)
        }
        Label {
            Layout.fillWidth: true
            Layout.alignment: Qt.AlignVCenter
            wrapMode: Text.Wrap
            text: option.label
            color: Theme.text
        }
    }

    component Hint: Label {
        Layout.fillWidth: true
        wrapMode: Text.Wrap
        color: Theme.muted
        font.pixelSize: 12
    }

    component TranslationPage: PageColumn {
        required property var host
        SectionTitle { text: qsTr("Translation") }
        Label { text: qsTr("Provider"); color: Theme.muted }
        FlatCombo {
            id: providerBox
            Layout.fillWidth: true
            model: host.providers
            textRole: "label"
            Component.onCompleted: sync()
            function sync() {
                currentIndex = Math.max(0, host.providers.findIndex(p => p.key === Settings.translationProvider))
            }
            onActivated: index => {
                const key = host.providers[index].key
                if ((key === "gtx" || key === "mymemory") && !GoogleAuth.signedIn) {
                    sync()
                    host.signInRequested("provider", key)
                    return
                }
                Settings.translationProvider = key
            }
            Connections {
                target: Settings
                function onTranslationProviderChanged() { providerBox.sync() }
            }
        }
        Hint {
            text: qsTr("Channel 1 and Channel 2 are the free translators. They stay off until you sign in with Google.")
        }
        TextField {
            Layout.fillWidth: true
            visible: host.current.needsKey
            echoMode: TextInput.Password
            text: Settings.apiKey
            placeholderText: qsTr("API key, stored on this computer only")
            onEditingFinished: Settings.apiKey = text
        }
        TextField {
            Layout.fillWidth: true
            visible: Settings.translationProvider === "openai"
            text: Settings.openaiBaseUrl
            placeholderText: qsTr("Base URL")
            onEditingFinished: Settings.openaiBaseUrl = text
        }
        TextField {
            Layout.fillWidth: true
            visible: Settings.translationProvider === "openai"
            text: Settings.openaiModel
            placeholderText: qsTr("Model")
            onEditingFinished: Settings.openaiModel = text
        }
        Button {
            text: qsTr("Translate this video again")
            flat: true
            focusPolicy: Qt.NoFocus
            enabled: host.session && host.session.hasMedia
            onClicked: host.session.retranslate()
        }
    }

    component DictionaryPage: PageColumn {
        SectionTitle { text: qsTr("Dictionary") }
        OptionSwitch {
            label: qsTr("Play a word’s sound when it is clicked")
            checked: Settings.autoPlayWordAudio
            onToggled: on => Settings.autoPlayWordAudio = on
        }
    }

    component ContextPage: PageColumn {
        required property var host
        SectionTitle { text: qsTr("Context AI") }
        Hint {
            text: qsTr("Shown under the dictionary definition. Placeholders: {word}, {cues}, {line1} through {line5}. Line 3 is the subtitle you clicked.")
        }
        Label { text: qsTr("Model"); color: Theme.muted }
        FlatCombo {
            id: contextBox
            Layout.fillWidth: true
            model: [
                { key: "gemini", label: qsTr("Google Gemini") },
                { key: "openai", label: qsTr("OpenAI-compatible") }
            ]
            textRole: "label"
            function sync() { currentIndex = Math.max(0, model.findIndex(m => m.key === Settings.contextProvider)) }
            Component.onCompleted: sync()
            onActivated: index => Settings.contextProvider = model[index].key
            Connections {
                target: Settings
                function onContextProviderChanged() { contextBox.sync() }
            }
        }
        Hint { text: qsTr("LangPlayer only sends the prompt. Gemini and OpenAI-compatible use the API key, base URL and model from Translation.") }
        Label { text: qsTr("Prompt template"); color: Theme.muted }
        TextArea {
            id: promptEdit
            Layout.fillWidth: true
            Layout.preferredHeight: 110
            wrapMode: Text.Wrap
            text: Settings.contextPrompt
            onEditingFinished: Settings.contextPrompt = text
            background: Rectangle { color: Theme.panel; radius: 6 }
        }
        RowLayout {
            Button {
                text: qsTr("Reset prompt")
                flat: true
                focusPolicy: Qt.NoFocus
                onClicked: {
                    Settings.resetContextPrompt()
                    promptEdit.text = Settings.contextPrompt
                }
            }
        }
    }

    component AsrPage: PageColumn {
        SectionTitle { text: qsTr("Local ASR") }
        Label { text: qsTr("Whisper model"); color: Theme.muted }
        FlatCombo {
            id: asrBox
            Layout.fillWidth: true
            readonly property var asrModels: [
                { id: "tiny", label: qsTr("Tiny") },
                { id: "base", label: qsTr("Base (default)") },
                { id: "small", label: qsTr("Small") },
                { id: "medium", label: qsTr("Medium") }
            ]
            model: asrModels
            textRole: "label"
            function sync() { currentIndex = Math.max(0, asrModels.findIndex(m => m.id === Settings.asrModel)) }
            Component.onCompleted: sync()
            onActivated: index => Settings.asrModel = asrModels[index].id
        }
        Hint {
            text: qsTr("Models download on demand from the subtitle menu → Generate subtitles (local). Audio is decoded with libmpv.")
        }
    }

    component SubtitlesPage: PageColumn {
        required property var host
        SectionTitle { text: qsTr("Subtitles") }
        Label { text: qsTr("Text size"); color: Theme.muted }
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
        Label { text: qsTr("Delay"); color: Theme.muted }
        RowLayout {
            Label {
                Layout.fillWidth: true
                text: qsTr("%1 ms (Z and X change it)").arg(host.session ? host.session.syncOffsetMs : 0)
                color: Theme.muted
            }
            Button {
                text: qsTr("Reset")
                flat: true
                focusPolicy: Qt.NoFocus
                onClicked: if (host.session) host.session.syncOffsetMs = 0
            }
        }
    }

    component PlaybackPage: PageColumn {
        required property var host
        SectionTitle { text: qsTr("Playback") }
        Label { text: qsTr("Hardware decoding"); color: Theme.muted }
        FlatCombo {
            id: hwdecBox
            Layout.fillWidth: true
            readonly property var values: ["auto-safe", "auto", "no"]
            model: [qsTr("Automatic (safe)"), qsTr("Automatic (any)"), qsTr("Off")]
            function sync() { currentIndex = Math.max(0, values.indexOf(Settings.hwdec)) }
            Component.onCompleted: sync()
            onActivated: index => Settings.hwdec = values[index]
        }
        Label { text: qsTr("Read-ahead cache"); color: Theme.muted }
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
        OptionSwitch {
            label: qsTr("Read MKV subtitles from the bytes being played")
            checked: Settings.streamEngine
            onToggled: on => Settings.streamEngine = on
        }
        OptionSwitch {
            label: qsTr("Fetch every subtitle when the video opens")
            checked: Settings.prefetchTranscript
            onToggled: on => Settings.prefetchTranscript = on
        }
        Hint { text: qsTr("Stream engine and transcript changes apply to the next video you open.") }
        Button {
            text: qsTr("Keyboard shortcuts…")
            flat: true
            focusPolicy: Qt.NoFocus
            onClicked: {
                host.close()
                host.shortcutsRequested()
            }
        }
    }

    component AccountPage: PageColumn {
        required property var host
        SectionTitle { text: qsTr("Google account") }
        Hint {
            text: qsTr("Create an OAuth client of type Desktop in Google Cloud and paste its client ID here, or set LANGPLAYER_GOOGLE_CLIENT_ID. The secret is optional when the desktop flow uses PKCE. Nothing is built into the app.")
        }
        TextField {
            Layout.fillWidth: true
            text: Settings.googleClientId
            placeholderText: qsTr("OAuth client ID")
            onEditingFinished: Settings.googleClientId = text
        }
        TextField {
            Layout.fillWidth: true
            echoMode: TextInput.Password
            text: Settings.googleClientSecret
            placeholderText: qsTr("OAuth client secret (optional)")
            onEditingFinished: Settings.googleClientSecret = text
        }
        Label {
            text: GoogleAuth.signedIn ? qsTr("Signed in as %1").arg(GoogleAuth.email) : qsTr("Not signed in")
            color: GoogleAuth.signedIn ? Theme.green : Theme.muted
        }
        RowLayout {
            Button {
                text: qsTr("Sign in")
                flat: true
                focusPolicy: Qt.NoFocus
                visible: !GoogleAuth.signedIn
                onClicked: host.signInRequested("account", "")
            }
            Button {
                text: qsTr("Sign out")
                flat: true
                focusPolicy: Qt.NoFocus
                visible: GoogleAuth.signedIn
                onClicked: GoogleAuth.signOut()
            }
        }
    }

    component BackupPage: PageColumn {
        required property var host
        SectionTitle { text: qsTr("Backups") }
        Hint {
            text: qsTr("Off, every hour, twice a day, daily or weekly. Archives go to the hidden Drive app folder and include saved words, settings and the prompt template.")
        }
        FlatCombo {
            id: scheduleBox
            Layout.fillWidth: true
            readonly property var schedules: [
                { key: "off", label: qsTr("Off") },
                { key: "hour", label: qsTr("Every hour") },
                { key: "twice", label: qsTr("Twice a day") },
                { key: "daily", label: qsTr("Daily") },
                { key: "weekly", label: qsTr("Weekly") }
            ]
            model: schedules
            textRole: "label"
            function sync() { currentIndex = Math.max(0, schedules.findIndex(s => s.key === Settings.backupSchedule)) }
            Component.onCompleted: sync()
            onActivated: index => {
                const key = schedules[index].key
                if (key !== "off" && !GoogleAuth.signedIn) {
                    sync()
                    host.signInRequested("backup-schedule", key)
                    return
                }
                Settings.backupSchedule = key
            }
            Connections {
                target: Settings
                function onBackupScheduleChanged() { scheduleBox.sync() }
            }
        }
        Hint { text: qsTr("Last backup: %1 · %2").arg(BackupService.lastBackupLabel).arg(BackupService.sizeLabel) }
        Hint { text: qsTr("Next run: %1").arg(BackupService.nextRunLabel) }
        Hint {
            visible: BackupService.status.length > 0
            text: BackupService.status
        }
        Hint {
            visible: BackupService.error.length > 0
            text: BackupService.error
            color: Theme.red
        }
        RowLayout {
            Button {
                text: qsTr("Back up now")
                flat: true
                focusPolicy: Qt.NoFocus
                enabled: !BackupService.busy
                onClicked: {
                    if (!GoogleAuth.signedIn)
                        host.signInRequested("backup", "")
                    else
                        BackupService.backupNow()
                }
            }
            Button {
                text: qsTr("Refresh list")
                flat: true
                focusPolicy: Qt.NoFocus
                onClicked: BackupService.refreshArchives()
            }
        }
        Repeater {
            model: BackupService.archives
            delegate: RowLayout {
                required property var modelData
                Layout.fillWidth: true
                Label {
                    Layout.fillWidth: true
                    text: modelData.name + "  ·  " + modelData.size
                    elide: Text.ElideMiddle
                    color: Theme.text
                }
                Button {
                    text: qsTr("Restore")
                    flat: true
                    focusPolicy: Qt.NoFocus
                    onClicked: host.askRestore(modelData.id, modelData.name)
                }
            }
        }
    }

    Dialog {
        id: confirmRestore
        property string fileId
        property string fileName
        parent: Overlay.overlay
        anchors.centerIn: parent
        modal: true
        title: qsTr("Restore backup")
        standardButtons: Dialog.Yes | Dialog.Cancel
        Overlay.modal: ModalDim {}
        Label {
            width: 380
            wrapMode: Text.Wrap
            text: qsTr("Replace saved words, settings and the prompt template with %1? This cannot be undone.").arg(confirmRestore.fileName)
        }
        onAccepted: BackupService.restoreArchive(confirmRestore.fileId)
    }
}
