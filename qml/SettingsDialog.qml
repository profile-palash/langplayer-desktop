import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
import QtQuick.Dialogs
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

    property string pendingSection: ""
    property int currentTab: 0
    function openPage(pageId) {
        pendingSection = pageId
        currentTab = pageId === "plugins" ? 1 : 0
        open()
        if (currentTab === 0)
            scrollToSection(pageId)
    }
    function scrollToSection(pageId) {
        const item = sectionItems[pageId]
        if (item)
            Qt.callLater(() => settingsScroll.contentItem.contentY = Math.max(0, item.y - 12))
    }
    property var sectionItems: ({})
    property string searchText: ""
    function pageMatches(page) {
        const q = searchText.trim().toLowerCase()
        return q.length === 0 || page.title.toLowerCase().includes(q)
               || page.info.toLowerCase().includes(q) || page.group.toLowerCase().includes(q)
    }
    function firstInGroup(index) {
        for (let i = 0; i < index; ++i)
            if (pages[i].group === pages[index].group && pageMatches(pages[i]))
                return false
        return true
    }
    onOpened: {
        Settings.refreshContextModels()
        if (pendingSection.length > 0)
            scrollToSection(pendingSection)
    }

    parent: Overlay.overlay
    anchors.centerIn: parent
    width: Math.min(980, parent ? parent.width - 40 : 980)
    height: Math.min(680, parent ? parent.height - 40 : 680)
    modal: true
    focus: true
    // No "Settings" title: the pill switcher at the top is the heading.
    header: Item { implicitHeight: 0 }
    padding: 0
    clip: true
    Overlay.modal: ModalDim {}
    background: Rectangle { color: Theme.bg; radius: 12; border.color: Theme.border }

    readonly property var pages: [
        { id: "languages", group: qsTr("Start"), icon: "translate", title: qsTr("Languages"), info: qsTr("The language you study and your own language.") },
        { id: "appearance", group: qsTr("Start"), icon: "layout", title: qsTr("Look"), info: qsTr("Light, dark, or follow your desktop.") },
        { id: "translation", group: qsTr("Watching"), icon: "translate", title: qsTr("Translation"), info: qsTr("Free translators work without sign-in.") },
        { id: "asr", group: qsTr("Watching"), icon: "audio", title: qsTr("Make subtitles"), info: qsTr("Turn speech in a video into subtitles.") },
        { id: "subtitles", group: qsTr("Watching"), icon: "subtitles", title: qsTr("Subtitles"), info: qsTr("Size and timing of subtitle text.") },
        { id: "playback", group: qsTr("Watching"), icon: "play", title: qsTr("Video"), info: qsTr("How videos play.") },
        { id: "ai", group: qsTr("Words"), icon: "spark", title: qsTr("Extra AI (optional)"), info: qsTr("Optional. Only if you have your own AI service.") },
        { id: "dictionary", group: qsTr("Words"), icon: "article", title: qsTr("Dictionary"), info: qsTr("Word meanings and sounds.") },
        { id: "context", group: qsTr("Words"), icon: "school", title: qsTr("Word help"), info: qsTr("Extra help under a word meaning.") },
        { id: "backup", group: qsTr("More"), icon: "download", title: qsTr("Backup"), info: qsTr("Keep your saved words safe.") },
        { id: "about", group: qsTr("More"), icon: "check", title: qsTr("About"), info: qsTr("Version, updates and links.") }
    ]
    // Channel 1 and 2, then every AI API by its custom name.
    readonly property var providers: {
        const list = [
            { key: "gtx", label: qsTr("Channel 1"), ai: false },
            { key: "mymemory", label: qsTr("Channel 2"), ai: false }
        ]
        const apis = Settings.aiApisRevision >= 0 ? Settings.aiApis : []
        for (const a of apis)
            list.push({ key: "api:" + a.id, label: dialog.aiLabel(a), ai: true })
        return list
    }
    readonly property var current: providers.find(p => p.key === Settings.translationProvider) || providers[0]

    readonly property var contextChoices: {
        const list = []
        const apis = Settings.aiApisRevision >= 0 ? Settings.aiApis : []
        for (const a of apis)
            if (a.type !== "deepl")
                list.push({ key: "api:" + a.id, label: dialog.aiLabel(a) })
        return list
    }

    // Label for an AI API in the pickers: marks the ones that still need a key.
    function aiLabel(a) {
        const ready = a.apiKey.length > 0 || a.type === "openai"
        return ready ? a.name : qsTr("%1 (not set up)").arg(a.name)
    }

    contentItem: ColumnLayout {
        spacing: 0
        // Same pill switcher as Play / Practice in the header.
        Item {
            Layout.fillWidth: true
            Layout.preferredHeight: 52
            Rectangle {
                anchors.centerIn: parent
                width: settingsTabRow.implicitWidth + 8
                height: 36
                radius: 18
                color: Theme.glass
                Row {
                    id: settingsTabRow
                    anchors.centerIn: parent
                    spacing: 4
                    Repeater {
                        model: [{ name: qsTr("All settings"), tab: 0 },
                                { name: qsTr("Add-ons"), tab: 1 }]
                        delegate: AbstractButton {
                            id: settingsTab
                            required property var modelData
                            readonly property bool selected: dialog.currentTab === modelData.tab
                            focusPolicy: Qt.NoFocus
                            implicitWidth: 150
                            implicitHeight: 28
                            onClicked: dialog.currentTab = modelData.tab
                            background: Rectangle {
                                radius: 14
                                color: settingsTab.selected ? Theme.glassStrong
                                       : settingsTab.hovered ? Theme.hoverWash : "transparent"
                            }
                            contentItem: Label {
                                text: settingsTab.modelData.name
                                horizontalAlignment: Text.AlignHCenter
                                verticalAlignment: Text.AlignVCenter
                                color: settingsTab.selected ? Theme.text : Theme.muted
                                font.pixelSize: 14
                                font.bold: settingsTab.selected
                            }
                            HoverHandler { cursorShape: Qt.PointingHandCursor }
                        }
                    }
                }
            }
        }
        StackLayout {
            Layout.fillWidth: true
            Layout.fillHeight: true
            Layout.minimumHeight: 0
            currentIndex: dialog.currentTab
        RowLayout {
            spacing: 0
            // Left: quick navigation headings. Right: details and controls.
            ColumnLayout {
                Layout.preferredWidth: 190
                Layout.fillHeight: true
                Layout.leftMargin: 14
                Layout.topMargin: 18
                spacing: 2
                TextField {
                    Layout.fillWidth: true
                    Layout.bottomMargin: 10
                    placeholderText: qsTr("Search settings…")
                    placeholderTextColor: Theme.muted
                    color: Theme.text
                    leftPadding: 12
                    rightPadding: 12
                    topPadding: 0
                    bottomPadding: 0
                    verticalAlignment: TextInput.AlignVCenter
                    onTextChanged: dialog.searchText = text
                    background: Rectangle { color: Theme.glass; radius: 10 }
                }
                Repeater {
                    model: dialog.pages
                    delegate: ColumnLayout {
                        id: navGroup
                        required property var modelData
                        required property int index
                        Layout.fillWidth: true
                        spacing: 2
                        visible: dialog.pageMatches(modelData)
                        Label {
                            visible: dialog.firstInGroup(navGroup.index)
                            text: navGroup.modelData.group
                            color: Theme.muted
                            font.pixelSize: 11
                            font.bold: true
                            Layout.topMargin: navGroup.index === 0 ? 0 : 10
                            Layout.leftMargin: 10
                        }
                    AbstractButton {
                        id: navItem
                        Layout.fillWidth: true
                        implicitHeight: 38
                        focusPolicy: Qt.NoFocus
                        onClicked: dialog.scrollToSection(navGroup.modelData.id)
                        background: Rectangle {
                            radius: 10
                            color: navItem.hovered ? Theme.glass : "transparent"
                        }
                        contentItem: RowLayout {
                            spacing: 10
                            Icon { name: navGroup.modelData.icon; size: 18; color: Theme.text }
                            Label {
                                Layout.fillWidth: true
                                text: navGroup.modelData.title
                                color: Theme.text
                                font.pixelSize: 14
                                elide: Text.ElideRight
                            }
                        }
                        HoverHandler { cursorShape: Qt.PointingHandCursor }
                    }
                    }
                }
                Item { Layout.fillHeight: true }
            }
        ScrollView {
        id: settingsScroll
        Layout.fillWidth: true
        Layout.fillHeight: true
        clip: true
        contentWidth: availableWidth
        ScrollBar.horizontal.policy: ScrollBar.AlwaysOff
        ColumnLayout {
            width: settingsScroll.availableWidth
            spacing: 0
            Repeater {
                model: dialog.pages
                delegate: ColumnLayout {
                    id: sectionCol
                    required property var modelData
                    required property int index
                    visible: dialog.pageMatches(modelData)
                    Layout.fillWidth: true
                    Layout.leftMargin: 28
                    Layout.rightMargin: 28
                    Layout.topMargin: index === 0 ? 20 : 8
                    Layout.bottomMargin: 20
                    spacing: 14
                    Component.onCompleted: dialog.sectionItems[modelData.id] = sectionCol
                    RowLayout {
                        Layout.fillWidth: true
                        spacing: 10
                        Icon { name: sectionCol.modelData.icon; size: 20; color: Theme.cyan }
                        Label { text: sectionCol.modelData.title; font.bold: true; font.pixelSize: 17; color: Theme.cyan }
                        Info { help: sectionCol.modelData.info }
                        Item { Layout.fillWidth: true }
                    }
                    Loader {
                        Layout.fillWidth: true
                        sourceComponent: sectionCol.modelData.id === "languages" ? languagesComp
                            : sectionCol.modelData.id === "appearance" ? appearanceComp
                            : sectionCol.modelData.id === "translation" ? translationComp
                            : sectionCol.modelData.id === "ai" ? aiComp
                            : sectionCol.modelData.id === "dictionary" ? dictionaryComp
                            : sectionCol.modelData.id === "context" ? contextComp
                            : sectionCol.modelData.id === "asr" ? asrComp
                            : sectionCol.modelData.id === "subtitles" ? subtitlesComp
                            : sectionCol.modelData.id === "playback" ? playbackComp
                            : sectionCol.modelData.id === "backup" ? backupComp
                            : sectionCol.modelData.id === "plugins" ? pluginsComp
                            : aboutComp
                    }
                    Rectangle { Layout.fillWidth: true; height: 1; color: Theme.border; visible: sectionCol.index < dialog.pages.length - 1 }
                }
            }
        }
        }
        }
        ScrollView {
            id: addonsScroll
            clip: true
            contentWidth: availableWidth
            ScrollBar.horizontal.policy: ScrollBar.AlwaysOff
            ColumnLayout {
                width: addonsScroll.availableWidth
                spacing: 14
                RowLayout {
                    Layout.fillWidth: true; Layout.leftMargin: 28; Layout.rightMargin: 28; Layout.topMargin: 20; spacing: 10
                    Icon { name: "puzzle"; size: 20; color: Theme.cyan }
                    Label { text: qsTr("Add-ons"); font.bold: true; font.pixelSize: 17; color: Theme.cyan }
                    Info { help: qsTr("Extra features, one tap to install.") }
                    Item { Layout.fillWidth: true }
                }
                PluginsPage { Layout.fillWidth: true; Layout.leftMargin: 28; Layout.rightMargin: 28; Layout.bottomMargin: 20 }
            }
        }
        }
        // Bottom panel with Close: add-on install/setup status lives here
        // beside Close, so "Setting up…" is always on screen instead of at
        // the end of the long add-on list where nobody sees it.
        RowLayout {
            Layout.fillWidth: true
            Layout.preferredHeight: 56
            Layout.leftMargin: 20
            Layout.rightMargin: 20
            spacing: 10
            BusyIndicator {
                visible: Plugins.busy || DictionaryPacks.busy
                running: visible
                implicitWidth: 22
                implicitHeight: 22
            }
            Label {
                Layout.fillWidth: true
                visible: Plugins.status.length > 0 || DictionaryPacks.status.length > 0
                text: Plugins.status.length > 0 ? Plugins.status : DictionaryPacks.status
                color: Theme.muted
                font.pixelSize: 13
                elide: Text.ElideRight
            }
            Item {
                Layout.fillWidth: true
                visible: Plugins.status.length === 0 && DictionaryPacks.status.length === 0
            }
            Button {
                text: qsTr("Close")
                focusPolicy: Qt.NoFocus
                onClicked: dialog.close()
            }
        }
    }
    Component { id: languagesComp; LanguagesPage { host: dialog } }
    Component { id: appearanceComp; AppearancePage {} }
    Component { id: translationComp; TranslationPage { host: dialog } }
    Component { id: aiComp; AiApisPage {} }
    Component { id: dictionaryComp; DictionaryPage {} }
    Component { id: contextComp; ContextPage { host: dialog } }
    Component { id: asrComp; AsrPage {} }
    Component { id: subtitlesComp; SubtitlesPage { host: dialog } }
    Component { id: playbackComp; PlaybackPage { host: dialog } }
    Component { id: backupComp; BackupPage { host: dialog } }
    Component { id: pluginsComp; PluginsPage {} }
    Component { id: aboutComp; AboutPage {} }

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


    component Info: Label {
        property string help
        text: "ⓘ"; color: Theme.muted; font.pixelSize: 15
        ToolTip.visible: infoHover.hovered; ToolTip.text: help; ToolTip.delay: 300
        HoverHandler { id: infoHover }
    }
    component LanguagesPage: PageColumn {
        required property var host
        RowLayout {
            Layout.fillWidth: true
            spacing: 12
            ColumnLayout {
                Layout.fillWidth: true
                spacing: 6
                Label { text: qsTr("I am learning"); color: Theme.muted }
                PlainComboBox {
                    id: studyCombo
                    focusPolicy: Qt.NoFocus
                    Layout.fillWidth: true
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
            ColumnLayout {
                Layout.fillWidth: true
                spacing: 6
                Label { text: qsTr("My language"); color: Theme.muted }
                PlainComboBox {
                    id: nativeCombo
                    focusPolicy: Qt.NoFocus
                    Layout.fillWidth: true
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
            // Translation toggle right beside the language switchers.
            ColumnLayout {
                spacing: 6
                Label { text: qsTr("Translation"); color: Theme.muted }
                RowLayout {
                    spacing: 6
                    Icon { name: "translate"; size: 20; color: Theme.translation }
                    Switch {
                        focusPolicy: Qt.NoFocus
                        checked: host.session ? host.session.translateEnabled : false
                        onToggled: if (host.session) host.session.translateEnabled = checked
                    }
                }
            }
        }
        Hint { text: qsTr("Subtitles are in the language you are learning. Turn Translation on to see your language under each subtitle.") }
    }

    component AppearancePage: PageColumn {
        Label { text: qsTr("Theme"); color: Theme.muted }
        PlainComboBox {
            id: themeBox
            focusPolicy: Qt.NoFocus
            Layout.fillWidth: true
            readonly property var modes: [
                { key: "light", label: qsTr("Light") },
                { key: "dark", label: qsTr("Dark") },
                { key: "system", label: qsTr("System") }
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
        Hint { text: qsTr("System follows the light or dark setting of your desktop.") }
    }

    component TranslationPage: PageColumn {
        required property var host
        Label { text: qsTr("Provider"); color: Theme.muted }
        PlainComboBox {
            id: providerBox
            focusPolicy: Qt.NoFocus
            Layout.fillWidth: true
            model: host.providers
            textRole: "label"
            Component.onCompleted: sync()
            function sync() {
                currentIndex = Math.max(0, host.providers.findIndex(p => p.key === Settings.translationProvider))
            }
            onActivated: index => {
                Settings.translationProvider = host.providers[index].key
            }
            Connections {
                target: Settings
                function onTranslationProviderChanged() { providerBox.sync() }
                function onAiApisChanged() { Qt.callLater(providerBox.sync) }
            }
        }
        Hint {
            text: qsTr("Channel 1 and Channel 2 are the free translators. They need no sign-in.")
        }
        Hint {
            text: qsTr("If a translation add-on is installed in Add-ons, LangPlayer uses it first, so it can be fixed or updated without a LangPlayer update. Updating the add-on takes effect for new lines without restarting LangPlayer; lines already translated may stay as shown. If the add-on cannot translate, the translator above is used instead. An online add-on sends the word or line online to translate it.")
        }
        Hint {
            text: qsTr("The other choices are the AI APIs you added under AI APIs, listed by name.")
        }
        Hint {
            visible: host.current && host.current.ai && host.current.label.indexOf(qsTr("(not set up)")) >= 0
            text: qsTr("%1 is not set up yet. Add its API key under AI APIs.").arg(host.current.label)
            color: Theme.red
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
        OptionSwitch {
            label: qsTr("Use offline dictionary only")
            checked: Settings.offlineDictionary
            onToggled: on => Settings.offlineDictionary = on
        }
        Hint { text: qsTr("When this is on, clicking a word uses only the dictionary packs downloaded on this computer. LangPlayer does not ask online services for that word, and a translation already shown before is kept when you save the word.") }
        OptionSwitch {
            label: qsTr("Play a word’s sound when it is clicked")
            checked: Settings.autoPlayWordAudio
            onToggled: on => Settings.autoPlayWordAudio = on
        }

        SectionTitle { text: qsTr("Offline dictionary packs") }
        Hint { text: qsTr("Dictionary packs are separate downloads with word meanings for one language. They contain data only — no code — and are not part of the app download. When a pack is installed, word lookups use it first. Unless offline dictionary only is on, they go online if the word is not in the pack.") }
        Button { text: qsTr("Install dictionary pack from file…"); focusPolicy: Qt.NoFocus; enabled: !DictionaryPacks.busy; onClicked: dictPackDialog.open() }
        Label { Layout.fillWidth: true; visible: DictionaryPacks.packs.length === 0; wrapMode: Text.Wrap; color: Theme.muted; text: Settings.offlineDictionary ? qsTr("No dictionary packs installed yet, so offline lookups will find nothing. Install a pack below or in Add-ons.") : qsTr("No dictionary packs installed yet. Dictionary lookups use the internet.") }
        Repeater {
            model: DictionaryPacks.packs
            delegate: ColumnLayout {
                id: packRow; required property var modelData; Layout.fillWidth: true; spacing: 4
                RowLayout { Layout.fillWidth: true; spacing: 8
                    ColumnLayout { Layout.fillWidth: true; spacing: 2
                        Label { text: packRow.modelData.name + " " + packRow.modelData.version; color: Theme.text; font.bold: true }
                        Label { Layout.fillWidth: true; wrapMode: Text.Wrap; color: Theme.muted; font.pixelSize: 12; text: packRow.modelData.language + " · " + packRow.modelData.entryCount + qsTr(" words · ") + packRow.modelData.license }
                        Label { Layout.fillWidth: true; wrapMode: Text.Wrap; color: Theme.muted; font.pixelSize: 12; text: packRow.modelData.attribution }
                    }
                    Switch { checked: packRow.modelData.enabled; focusPolicy: Qt.NoFocus; onToggled: DictionaryPacks.setEnabled(packRow.modelData.id, checked) }
                    Button { text: qsTr("Update"); flat: true; focusPolicy: Qt.NoFocus; visible: packRow.modelData.canUpdate; enabled: !DictionaryPacks.busy; onClicked: DictionaryPacks.checkUpdate(packRow.modelData.id) }
                    Button { text: qsTr("Remove"); flat: true; focusPolicy: Qt.NoFocus; enabled: !DictionaryPacks.busy; onClicked: DictionaryPacks.removePack(packRow.modelData.id) }
                }
            }
        }
        Label { Layout.fillWidth: true; visible: DictionaryPacks.status.length > 0; wrapMode: Text.Wrap; color: Theme.muted; text: DictionaryPacks.status }
        FileDialog { id: dictPackDialog; title: qsTr("Install a dictionary pack"); nameFilters: [qsTr("Dictionary packs (*.lpdpack *.zip)"), qsTr("All files (*)")]; onAccepted: DictionaryPacks.installFromFile(selectedFile) }

        SectionTitle { text: qsTr("Pronunciation") }
        Hint {
            text: qsTr("Words are spoken by a voice on this computer, or by a downloaded voice from Add-ons when one is installed for your study language. The voices on this computer are listed under Word help below.")
        }
    }

    component ContextPage: PageColumn {
        required property var host
        Hint {
            text: qsTr("Shown under the dictionary definition. Placeholders: {word}, {cues}, {line1} through {line5}. Line 3 is the subtitle you clicked.")
        }
        Label { text: qsTr("AI API"); color: Theme.muted }
        PlainComboBox {
            id: contextBox
            focusPolicy: Qt.NoFocus
            Layout.fillWidth: true
            model: host.contextChoices
            textRole: "label"
            function sync() { currentIndex = host.contextChoices.findIndex(m => m.key === Settings.contextProvider) }
            Component.onCompleted: sync()
            onActivated: index => Settings.contextProvider = host.contextChoices[index].key
            Connections {
                target: Settings
                function onContextProviderChanged() { contextBox.sync() }
                function onAiApisChanged() { Qt.callLater(contextBox.sync) }
            }
        }
        Hint { text: qsTr("LangPlayer only sends the prompt. The list shows the AI APIs you added under AI APIs, by name.") }

        Label { text: qsTr("Model"); color: Theme.muted }
        RowLayout {
            Layout.fillWidth: true
            spacing: 8
            PlainComboBox {
                id: contextModelBox
                Layout.fillWidth: true
                editable: true
                focusPolicy: Qt.StrongFocus
                selectTextByMouse: true
                readonly property string apiId: Settings.contextProvider.indexOf("api:") === 0 ? Settings.contextProvider.substring(4) : ""
                readonly property var api: apiId.length > 0 ? Settings.aiApi(apiId) : ({})
                enabled: apiId.length > 0
                model: Settings.contextModelChoices
                readonly property string savedModel: api.model || ""
                function sync() {
                    const current = Settings.contextModel
                    editText = current
                    currentIndex = Settings.contextModelChoices.indexOf(current)
                }
                Component.onCompleted: sync()
                onActivated: index => {
                    Settings.contextModel = Settings.contextModelChoices[index]
                    Qt.callLater(sync)
                }
                onAccepted: {
                    Settings.contextModel = editText
                    Qt.callLater(sync)
                }
                onActiveFocusChanged: {
                    if (!activeFocus && editText !== Settings.contextModel) {
                        Settings.contextModel = editText
                        Qt.callLater(sync)
                    }
                }
                Connections {
                    target: Settings
                    function onContextModelChanged() { if (!contextModelBox.activeFocus) contextModelBox.sync() }
                    function onContextProviderChanged() { Qt.callLater(contextModelBox.sync); Settings.refreshContextModels() }
                    function onContextModelsChanged() { if (!contextModelBox.activeFocus) Qt.callLater(contextModelBox.sync) }
                    function onAiApisChanged() { Qt.callLater(contextModelBox.sync) }
                }
            }
            Button {
                text: Settings.contextModelsBusy ? qsTr("Loading…") : qsTr("Load models")
                flat: true
                focusPolicy: Qt.NoFocus
                enabled: !Settings.contextModelsBusy && Settings.contextProvider.indexOf("api:") === 0
                onClicked: Settings.refreshContextModels()
            }
        }
        Hint {
            text: {
                const id = Settings.contextProvider.indexOf("api:") === 0 ? Settings.contextProvider.substring(4) : ""
                if (id.length === 0)
                    return qsTr("Choose an AI API first. Then pick one of its models or type a model name.")
                const saved = Settings.aiApi(id).model || ""
                return qsTr("Pick a model from the list or type a model name. Empty uses the model saved on this AI API%1.").arg(saved.length > 0 ? " (" + saved + ")" : "")
            }
        }
        Hint {
            visible: Settings.contextModelsError.length > 0
            text: Settings.contextModelsError
            color: Theme.red
        }
        Hint {
            visible: !Settings.contextModelsBusy && Settings.contextModelsError.length === 0 && Settings.contextModelChoices.length > 0
            text: qsTr("%1 models loaded from this AI API.").arg(Settings.contextModelChoices.length)
        }
        Hint {
            visible: {
                const c = host.contextChoices.find(m => m.key === Settings.contextProvider)
                return !c || c.label.indexOf(qsTr("(not set up)")) >= 0
            }
            text: qsTr("Choose an AI API that has its key saved under AI APIs.")
            color: Theme.red
        }
        Label { text: qsTr("Prompt template"); color: Theme.muted }
        TextArea {
            id: promptEdit
            Layout.fillWidth: true
            Layout.preferredHeight: 110
            // Padding keeps text off the box edge; WrapAnywhere also breaks
            // long placeholders/words so nothing overflows sideways.
            leftPadding: 12
            rightPadding: 12
            topPadding: 10
            bottomPadding: 10
            wrapMode: Text.WrapAtWordBoundaryOrAnywhere
            clip: true
            color: Theme.text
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
        SectionTitle { text: qsTr("Voices") }
        Hint {
            text: qsTr("These built-in voices on this computer speak a word when you tap its speaker button. More voices can be downloaded in Add-ons: when one is installed for your study language, LangPlayer uses it first and falls back to a built-in voice if it cannot speak.")
        }
        Hint {
            visible: !host.session || host.session.lookup.systemVoices.length === 0
            text: qsTr("No built-in voices were found on this computer. A downloaded voice from Add-ons can still speak words.")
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

    component AiApisPage: PageColumn {
        id: aiPage
        // Id of the API whose details are open; empty when all are folded.
        property string expandedId: ""
        Hint {
            text: qsTr("Add each AI service once, with a name of your choice. Translation and Context AI then pick one by that name. Keys are stored in the settings file on this computer only. Click an API to open its details.")
        }
        Repeater {
            id: aiList
            model: Settings.aiApisRevision >= 0 ? Settings.aiApis : []
            delegate: Rectangle {
                id: card
                required property var modelData
                Layout.fillWidth: true
                implicitHeight: cardColumn.implicitHeight + 16
                radius: 8
                color: Theme.panel
                border.color: card.expanded ? Theme.cyan : Theme.border
                readonly property string apiType: modelData.type
                readonly property string apiId: modelData.id
                readonly property bool expanded: aiPage.expandedId === card.apiId
                readonly property string typeLabel: {
                    const t = card.types.find(t => t.key === card.apiType)
                    return t ? t.label : card.apiType
                }
                readonly property var types: [
                    { key: "openai", label: qsTr("OpenAI-compatible") },
                    { key: "gemini", label: qsTr("Google Gemini") },
                    { key: "anthropic", label: qsTr("Anthropic") },
                    { key: "deepl", label: qsTr("DeepL") }
                ]
                ColumnLayout {
                    id: cardColumn
                    anchors.left: parent.left
                    anchors.right: parent.right
                    anchors.top: parent.top
                    anchors.margins: 8
                    spacing: 6

                    // One folded row per API: click it to open or close its details.
                    Rectangle {
                        id: headerRow
                        Layout.fillWidth: true
                        implicitHeight: 40
                        radius: 6
                        color: headerMouse.containsMouse ? Theme.raised : "transparent"
                        RowLayout {
                            anchors.fill: parent
                            anchors.leftMargin: 8
                            anchors.rightMargin: 10
                            spacing: 10
                            Label {
                                text: card.expanded ? "▾" : "▸"
                                color: Theme.muted
                                font.pixelSize: 14
                            }
                            Label {
                                Layout.fillWidth: true
                                text: card.modelData.name
                                color: Theme.text
                                font.bold: true
                                elide: Text.ElideRight
                            }
                            Label {
                                text: card.typeLabel
                                color: Theme.muted
                            }
                            Label {
                                visible: card.modelData.apiKey.length === 0 && card.apiType !== "openai"
                                text: qsTr("not set up")
                                color: Theme.red
                                font.pixelSize: 12
                            }
                        }
                        MouseArea {
                            id: headerMouse
                            anchors.fill: parent
                            hoverEnabled: true
                            cursorShape: Qt.PointingHandCursor
                            onClicked: aiPage.expandedId = card.expanded ? "" : card.apiId
                        }
                    }

                    ColumnLayout {
                        id: details
                        visible: card.expanded
                        Layout.fillWidth: true
                        Layout.leftMargin: 8
                        Layout.rightMargin: 8
                        Layout.bottomMargin: 6
                        spacing: 6
                        RowLayout {
                            Layout.fillWidth: true
                            Label { text: qsTr("Name"); color: Theme.muted; Layout.preferredWidth: 80 }
                            TextField {
                                Layout.fillWidth: true
                                text: card.modelData.name
                                placeholderText: qsTr("Name")
                                onEditingFinished: Settings.updateAiApi(card.apiId, "name", text)
                            }
                        }
                        RowLayout {
                            Layout.fillWidth: true
                            Label { text: qsTr("Type"); color: Theme.muted; Layout.preferredWidth: 80 }
                            PlainComboBox {
                                id: typeBox
                                focusPolicy: Qt.NoFocus
                                Layout.fillWidth: true
                                model: card.types
                                textRole: "label"
                                currentIndex: Math.max(0, card.types.findIndex(t => t.key === card.apiType))
                                onActivated: index => Settings.updateAiApi(card.apiId, "type", card.types[index].key)
                            }
                        }
                        Label { text: qsTr("API key"); color: Theme.muted }
                        TextField {
                            Layout.fillWidth: true
                            echoMode: TextInput.Password
                            text: card.modelData.apiKey
                            placeholderText: card.apiType === "openai" ? qsTr("API key (can be empty for a local server)") : qsTr("API key")
                            onEditingFinished: Settings.updateAiApi(card.apiId, "apiKey", text)
                        }
                        Label { visible: card.apiType === "openai"; text: qsTr("Base URL"); color: Theme.muted }
                        TextField {
                            visible: card.apiType === "openai"
                            Layout.fillWidth: true
                            text: card.modelData.baseUrl
                            placeholderText: "https://api.openai.com/v1"
                            onEditingFinished: Settings.updateAiApi(card.apiId, "baseUrl", text)
                        }
                        Label {
                            visible: card.apiType === "openai" || card.apiType === "gemini" || card.apiType === "anthropic"
                            text: qsTr("Model")
                            color: Theme.muted
                        }
                        TextField {
                            visible: card.apiType === "openai" || card.apiType === "gemini" || card.apiType === "anthropic"
                            Layout.fillWidth: true
                            text: card.modelData.model
                            onEditingFinished: Settings.updateAiApi(card.apiId, "model", text)
                        }
                        Hint {
                            visible: card.apiType === "deepl"
                            text: qsTr("DeepL can be used for Translation only.")
                        }
                        RowLayout {
                            Layout.fillWidth: true
                            Item { Layout.fillWidth: true }
                            Button {
                                text: qsTr("Remove")
                                flat: true
                                focusPolicy: Qt.NoFocus
                                onClicked: {
                                    if (card.expanded)
                                        aiPage.expandedId = ""
                                    Settings.removeAiApi(card.apiId)
                                }
                            }
                        }
                    }
                }
            }
        }
        Hint {
            visible: (Settings.aiApisRevision >= 0 ? Settings.aiApis.length : 0) === 0
            text: qsTr("No AI APIs yet.")
        }
        RowLayout {
            TextField {
                id: newName
                Layout.preferredWidth: 220
                placeholderText: qsTr("Name")
            }
            PlainComboBox {
                id: newType
                focusPolicy: Qt.NoFocus
                Layout.preferredWidth: 200
                readonly property var types: [
                    { key: "openai", label: qsTr("OpenAI-compatible") },
                    { key: "gemini", label: qsTr("Google Gemini") },
                    { key: "anthropic", label: qsTr("Anthropic") },
                    { key: "deepl", label: qsTr("DeepL") }
                ]
                model: types
                textRole: "label"
            }
            Button {
                text: qsTr("Add AI API")
                flat: true
                focusPolicy: Qt.NoFocus
                onClicked: {
                    Settings.addAiApi(newName.text.length > 0 ? newName.text : newType.types[newType.currentIndex].label, newType.types[newType.currentIndex].key)
                    newName.text = ""
                }
            }
        }
    }

    component AsrPage: PageColumn {
        Label { text: qsTr("Whisper model"); color: Theme.muted }
        PlainComboBox {
            id: asrBox
            focusPolicy: Qt.NoFocus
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
            text: qsTr("Speech runs in the separate Whisper add-on (Settings → Add-ons to install it), so the app itself stays small. Choose a model size here; models download on demand from the subtitle menu → Generate subtitles (local).")
        }
    }

    component SubtitlesPage: PageColumn {
        required property var host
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
        OptionSwitch {
            label: qsTr("Auto repeat subtitle (Q)")
            checked: host.session ? host.session.autoRepeat : false
            onToggled: on => { if (host.session) host.session.autoRepeat = on }
        }
        Label { text: qsTr("Repeat each subtitle"); color: Theme.muted }
        PlainComboBox {
            id: autoRepeatBox
            focusPolicy: Qt.NoFocus
            Layout.fillWidth: true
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
        Hint { text: qsTr("With Auto on, the same subtitle plays this many times, then the video continues. Turn Auto on or off here, with the Auto button in the player, or with Q.") }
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
        Label { text: qsTr("Video size"); color: Theme.muted }
        PlainComboBox {
            id: videoFitBox
            focusPolicy: Qt.NoFocus
            Layout.fillWidth: true
            readonly property var values: ["fit", "fill", "unscaled"]
            model: [qsTr("Fit — whole picture (default)"), qsTr("Fill — crop the edges"),
                    qsTr("Original size — centred, unscaled")]
            function sync() { currentIndex = Math.max(0, values.indexOf(Settings.videoFit)) }
            Component.onCompleted: sync()
            onActivated: index => Settings.videoFit = values[index]
        }
        Label { text: qsTr("Hardware decoding"); color: Theme.muted }
        PlainComboBox {
            id: hwdecBox
            focusPolicy: Qt.NoFocus
            Layout.fillWidth: true
            readonly property var values: ["auto-safe", "auto", "no"]
            model: [qsTr("Automatic (safe)"), qsTr("Automatic (any)"), qsTr("Off")]
            function sync() { currentIndex = Math.max(0, values.indexOf(Settings.hwdec)) }
            Component.onCompleted: sync()
            onActivated: index => Settings.hwdec = values[index]
        }
        Label { text: qsTr("Default video quality"); color: Theme.muted }
        PlainComboBox {
            id: qualityBox
            focusPolicy: Qt.NoFocus
            Layout.fillWidth: true
            readonly property var values: [0, 2160, 1440, 1080, 720, 480, 360, 240, 144]
            model: [qsTr("Auto"), "2160p", "1440p", "1080p", "720p", "480p", "360p", "240p", "144p"]
            function sync() { currentIndex = Math.max(0, values.indexOf(Settings.defaultQualityHeight)) }
            Component.onCompleted: sync()
            onActivated: index => Settings.defaultQualityHeight = values[index]
        }
        Hint { text: qsTr("Online videos from plugins start at this quality when available, otherwise the nearest lower quality (or nearest higher if none is lower). You can still change quality while watching.") }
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
            label: qsTr("Touchpad gestures on the video")
            checked: Settings.touchpadGestures
            onToggled: on => Settings.touchpadGestures = on
        }
        Hint { text: qsTr("Touchpad only: tap pauses or resumes, two-finger tap repeats the subtitle, swipe left goes to the next subtitle and swipe right to the previous, double tap toggles fullscreen. Two-finger scroll up or down changes volume, left or right moves 5 seconds. Pinch out for fullscreen, pinch in to leave it. With the mouse, drag left for the next subtitle or right for the previous; click pauses or resumes and double click toggles fullscreen.") }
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

    component BackupPage: PageColumn {
        required property var host
        SectionTitle { text: qsTr("Google account") }
        Hint {
            visible: !GoogleAuth.configured
            text: qsTr("Google Drive backup is not available in this build. Use Export to file / Import from file below.")
        }
        Hint {
            visible: GoogleAuth.configured
            text: qsTr("Google sign-in is only used for backups to Google Drive. Translation and the other features work without it. When you sign in, words from your Drive backups are merged with the words saved on this computer, so nothing is lost.")
        }
        Label {
            text: GoogleAuth.signedIn ? qsTr("Signed in as %1").arg(GoogleAuth.email) : qsTr("Not signed in")
            color: GoogleAuth.signedIn ? Theme.green : Theme.muted
        }
        Hint {
            visible: GoogleAuth.error.length > 0
            text: GoogleAuth.error
            color: Theme.red
        }
        RowLayout {
            Button {
                text: qsTr("Sign in")
                flat: true
                focusPolicy: Qt.NoFocus
                visible: GoogleAuth.configured && !GoogleAuth.signedIn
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

        SectionTitle { text: qsTr("Google Drive backup") }
        Hint {
            text: qsTr("Off, every hour, twice a day, daily or weekly. Archives go to the hidden Drive app folder and include saved words, settings and the prompt template. Only the latest backup is kept; older LangPlayer backups are deleted after each successful backup.")
        }
        PlainComboBox {
            id: scheduleBox
            enabled: GoogleAuth.configured
            focusPolicy: Qt.NoFocus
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
                enabled: GoogleAuth.configured && !BackupService.busy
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
                enabled: GoogleAuth.configured && !BackupService.busy
                onClicked: BackupService.refreshArchives()
            }
        }
        SectionTitle { text: qsTr("Local backup file") }
        Hint {
            text: qsTr("Export saves your saved words, settings and prompt template to a file on this computer. Import adds the words from such a file to the words saved here, keeping both.")
        }
        RowLayout {
            Button {
                text: qsTr("Export to file…")
                flat: true
                focusPolicy: Qt.NoFocus
                enabled: !BackupService.busy
                onClicked: exportDialog.open()
            }
            Button {
                text: qsTr("Import from file…")
                flat: true
                focusPolicy: Qt.NoFocus
                enabled: !BackupService.busy
                onClicked: importDialog.open()
            }
        }
        FileDialog {
            id: exportDialog
            title: qsTr("Export backup")
            fileMode: FileDialog.SaveFile
            defaultSuffix: "tar"
            nameFilters: [qsTr("LangPlayer backup (*.tar)")]
            onAccepted: BackupService.exportToFile(selectedFile)
        }
        FileDialog {
            id: importDialog
            title: qsTr("Import backup")
            fileMode: FileDialog.OpenFile
            nameFilters: [qsTr("LangPlayer backup (*.tar)"), qsTr("All files (*)")]
            onAccepted: BackupService.importFromFile(selectedFile)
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
                    enabled: !BackupService.busy
                    onClicked: host.askRestore(modelData.id, modelData.name)
                }
            }
        }
    }

    component AboutLink: RowLayout {
        id: link
        required property string label
        required property string url
        property string note: ""
        Layout.fillWidth: true
        spacing: 12
        Label {
            text: link.label
            color: Theme.muted
            Layout.preferredWidth: 120
            Layout.alignment: Qt.AlignTop
        }
        Label {
            Layout.fillWidth: true
            text: "<a href=\"" + link.url + "\">" + (link.note.length > 0 ? link.note : link.url) + "</a>"
            textFormat: Text.StyledText
            color: Theme.text
            linkColor: Theme.cyan
            wrapMode: Text.WrapAtWordBoundaryOrAnywhere
            onLinkActivated: target => Qt.openUrlExternally(target)
            HoverHandler { cursorShape: Qt.PointingHandCursor }
        }
    }

    component AboutPage: PageColumn {
        Label {
            text: qsTr("LangPlayer") + (Qt.application.version.length > 0 ? " " + Qt.application.version : "")
            color: Theme.text
            font.pixelSize: 20
            font.bold: true
        }
        Hint { text: qsTr("A video player for learning languages: click any subtitle word to look it up, save it, and practise it later.") }

        RowLayout {
            spacing: 12
            Button {
                text: UpdateChecker.checking ? qsTr("Checking…") : qsTr("Check for updates")
                enabled: !UpdateChecker.checking
                onClicked: UpdateChecker.check()
            }
            Button {
                text: qsTr("Download")
                visible: UpdateChecker.updateAvailable
                onClicked: Qt.openUrlExternally(UpdateChecker.downloadUrl)
            }
        }
        Label {
            Layout.fillWidth: true
            wrapMode: Text.Wrap
            visible: UpdateChecker.status.length > 0
            text: UpdateChecker.status
            color: UpdateChecker.updateAvailable ? Theme.cyan : Theme.muted
        }

        AboutLink { label: qsTr("Homepage"); url: "https://langplayer.palashh.com.bd/" }
        AboutLink { label: qsTr("User guide"); url: "https://github.com/profile-palash/langplayer-desktop/blob/main/docs/USER_GUIDE.md" }
        AboutLink { label: qsTr("Report a problem"); url: "https://github.com/profile-palash/langplayer-desktop/issues" }

        SectionTitle { text: qsTr("Credits") }
        Label {
            Layout.fillWidth: true
            wrapMode: Text.Wrap
            textFormat: Text.StyledText
            color: Theme.text
            linkColor: Theme.cyan
            text: qsTr("LangPlayer is free to use. Made by Md Palash Hossain.")
            onLinkActivated: target => Qt.openUrlExternally(target)
        }

        SectionTitle { text: qsTr("Support this project") }
        Hint { text: qsTr("LangPlayer is free. If it helps you learn and you want to support this project, you can buy me a coffee.") }
        AboutLink {
            label: qsTr("Buy Me a Coffee")
            url: "https://buymeacoffee.com/palash.hossain"
            note: qsTr("buymeacoffee.com/palash.hossain")
        }

        Label {
            Layout.fillWidth: true
            horizontalAlignment: Text.AlignHCenter
            text: qsTr("© %1 LangPlayer. Md Palash Hossain.").arg(new Date().getFullYear())
            color: Theme.muted
            font.pixelSize: 12
        }
    }

    component PluginsPage: PageColumn {
        id: pluginsPage
        property string query: ""
        function groupOf(e) {
            if (e.kind === "context" || e.type === "context") return qsTr("Context AI")
            if (e.kind === "translate" || e.type === "translate") return qsTr("Translation")
            if (e.kind === "voice" || e.type === "voice") return qsTr("Voices")
            if (e.kind === "dictionary") return qsTr("Dictionaries (offline)")
            if (e.kind === "speech" || /speech|subtitle/i.test(e.name + " " + e.help)) return qsTr("Speech")
            return qsTr("Video sources")
        }
        function matches(e) {
            const q = query.trim().toLowerCase()
            return q.length === 0 || (e.name + " " + e.help + " " + (e.author || "") + " " + (e.type || "")
                                      + " " + (e.languages || "")).toLowerCase().includes(q)
        }
        function installedPlugin(e) {
            return Plugins.plugins.find(pl => pl.id === e.id) || null
        }
        function installedPack(e) {
            return DictionaryPacks.packs.find(pack => pack.id === e.id || pack.language === e.id) || null
        }
        readonly property var otherPlugins: Plugins.plugins.filter(pl =>
            !Plugins.registry.some(e => e.id === pl.id))
        readonly property var groups: {
            const order = [qsTr("Video sources"), qsTr("Translation"), qsTr("Context AI"), qsTr("Voices"), qsTr("Speech"), qsTr("Dictionaries (offline)")]
            const out = []
            for (const g of order) {
                const items = Plugins.registry.filter(e => groupOf(e) === g && matches(e))
                if (items.length > 0) out.push({ title: g, items: items })
            }
            return out
        }
        Hint { text: qsTr("Extra features you can add. Only install add-ons you trust.") }
        RowLayout {
            Layout.fillWidth: true
            spacing: 10
            TextField {
                Layout.fillWidth: true
                placeholderText: qsTr("Search add-ons…")
                onTextChanged: pluginsPage.query = text
            }
            Button {
                text: qsTr("Install from a file…")
                focusPolicy: Qt.NoFocus
                enabled: !Plugins.busy
                onClicked: pluginFileDialog.open()
            }
        }
        RowLayout { Layout.fillWidth: true
            Hint { Layout.fillWidth: true; text: Plugins.registryLoaded ? qsTr("List from the community registry. Official = made by LangPlayer.") : qsTr("Loading add-on list…") }
            Button { text: qsTr("Refresh"); flat: true; focusPolicy: Qt.NoFocus; onClicked: Plugins.refreshRegistry() } }
        Component.onCompleted: Plugins.refreshRegistry()
        Hint { visible: Plugins.registryLoaded && pluginsPage.groups.length === 0; text: qsTr("No add-ons match your search.") }
        Repeater { model: pluginsPage.groups; delegate: ColumnLayout { required property var modelData; Layout.fillWidth: true; spacing: 8
            SectionTitle { text: modelData.title }
            Repeater { model: modelData.items; delegate: RowLayout {
                id: addonRow
                required property var modelData
                Layout.fillWidth: true
                spacing: 8
                readonly property var plugin: pluginsPage.installedPlugin(modelData)
                readonly property var pack: modelData.kind === "dictionary" ? pluginsPage.installedPack(modelData) : null
                readonly property bool done: plugin !== null || pack !== null
                // What the installed plugin is for: its sites, or its languages.
                readonly property string pluginFor: plugin ? (plugin.hosts || plugin.languages
                    || ((plugin.type === "translate" || plugin.type === "voice") ? qsTr("all languages") : plugin.type) || "") : ""
                ColumnLayout { Layout.fillWidth: true; spacing: 2
                    RowLayout { spacing: 8
                        Label { text: addonRow.modelData.name; color: Theme.text; font.bold: true }
                        Label { text: addonRow.modelData.official ? qsTr("Official") : qsTr("Community"); color: addonRow.modelData.official ? Theme.cyan : Theme.muted; font.pixelSize: 11 }
                        Label {
                            visible: addonRow.done
                            text: addonRow.plugin ? addonRow.plugin.version : (addonRow.pack ? addonRow.pack.version : "")
                            color: Theme.muted; font.pixelSize: 11
                        }
                    }
                    Hint { visible: addonRow.modelData.compatible === false; text: qsTr("Needs a newer LangPlayer (%1).").arg(addonRow.modelData.minAppVersion) }
                    Hint { text: addonRow.modelData.help + (addonRow.modelData.author ? qsTr("  ·  by %1").arg(addonRow.modelData.author) : "") }
                    Hint {
                        visible: addonRow.plugin !== null
                        text: addonRow.plugin ? qsTr("By %1 · for %2 · permissions: %3")
                            .arg(addonRow.plugin.author || qsTr("unknown"))
                            .arg(addonRow.pluginFor)
                            .arg(addonRow.plugin.permissions || qsTr("none")) : ""
                    }
                }
                // Controls in line with the add-on they belong to.
                Switch {
                    visible: addonRow.done
                    checked: addonRow.plugin ? addonRow.plugin.enabled
                             : (addonRow.pack ? addonRow.pack.enabled : false)
                    focusPolicy: Qt.NoFocus
                    onToggled: {
                        if (addonRow.plugin) Plugins.setEnabled(addonRow.plugin.id, checked)
                        else if (addonRow.pack) DictionaryPacks.setEnabled(addonRow.pack.id, checked)
                    }
                }
                Button {
                    visible: !addonRow.done
                    text: qsTr("Install")
                    enabled: !Plugins.busy && !DictionaryPacks.busy && addonRow.modelData.compatible !== false
                    focusPolicy: Qt.NoFocus
                    onClicked: addonRow.modelData.kind === "dictionary" ? DictionaryPacks.installFromLatestUrl(addonRow.modelData.latestUrl)
                                                                : Plugins.installFromRegistry(addonRow.modelData.key)
                }
                Button {
                    visible: addonRow.done
                    text: qsTr("Update")
                    enabled: !Plugins.busy && !DictionaryPacks.busy
                    focusPolicy: Qt.NoFocus
                    onClicked: addonRow.pack ? (addonRow.pack.canUpdate ? DictionaryPacks.checkUpdate(addonRow.pack.id)
                                                                         : DictionaryPacks.installFromLatestUrl(addonRow.modelData.latestUrl))
                                              : Plugins.checkUpdate(addonRow.plugin.id)
                }
                Button {
                    visible: addonRow.done
                    text: qsTr("Remove")
                    enabled: !Plugins.busy && !DictionaryPacks.busy
                    focusPolicy: Qt.NoFocus
                    onClicked: addonRow.pack ? DictionaryPacks.removePack(addonRow.pack.id)
                                              : Plugins.removePlugin(addonRow.plugin.id)
                }
            } } } }
        // Plugins installed from a file that are not in the registry list.
        SectionTitle { visible: pluginsPage.otherPlugins.length > 0; text: qsTr("Installed from a file") }
        Repeater {
            model: pluginsPage.otherPlugins
            delegate: ColumnLayout {
                id: pluginRow
                required property var modelData
                readonly property string pluginFor: modelData.hosts || modelData.languages || modelData.type || ""
                Layout.fillWidth: true
                spacing: 4
                RowLayout {
                    Layout.fillWidth: true
                    spacing: 8
                    Switch {
                        checked: pluginRow.modelData.enabled
                        focusPolicy: Qt.NoFocus
                        onToggled: Plugins.setEnabled(pluginRow.modelData.id, checked)
                    }
                    Label {
                        Layout.fillWidth: true
                        elide: Text.ElideRight
                        color: Theme.text
                        text: qsTr("%1 %2").arg(pluginRow.modelData.name).arg(pluginRow.modelData.version)
                    }
                    Button {
                        text: qsTr("Update")
                        visible: pluginRow.modelData.canUpdate
                        enabled: !Plugins.busy
                        focusPolicy: Qt.NoFocus
                        onClicked: Plugins.checkUpdate(pluginRow.modelData.id)
                    }
                    Button {
                        text: qsTr("Remove")
                        focusPolicy: Qt.NoFocus
                        enabled: !Plugins.busy
                        onClicked: Plugins.removePlugin(pluginRow.modelData.id)
                    }
                }
                Hint {
                    text: qsTr("By %1 · for %2 · permissions: %3")
                        .arg(pluginRow.modelData.author || qsTr("unknown"))
                        .arg(pluginRow.pluginFor)
                        .arg(pluginRow.modelData.permissions || qsTr("none"))
                }
            }
        }
        FileDialog {
            id: pluginFileDialog
            title: qsTr("Install a source plugin")
            nameFilters: [qsTr("Plugin packages (*.zip *.lpplugin)"), qsTr("All files (*)")]
            onAccepted: confirmPluginInstall.ask(selectedFile)
        }
        Dialog {
            id: confirmPluginInstall
            property url file
            parent: Overlay.overlay
            anchors.centerIn: parent
            modal: true
            title: qsTr("Install plugin?")
            standardButtons: Dialog.Yes | Dialog.Cancel
            Overlay.modal: ModalDim {}
            function ask(selected) {
                file = selected
                open()
            }
            Label {
                width: 400
                wrapMode: Text.Wrap
                text: qsTr("A plugin is a program that runs on your computer when LangPlayer uses it "
                           + "— for example to open a link, speak a word, or translate a line. Only install it if you "
                           + "trust who made it.")
            }
            onAccepted: Plugins.installFromFile(file)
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
            text: qsTr("Merge the saved words from %1 with the words saved on this computer? Words on this computer are kept.").arg(confirmRestore.fileName)
        }
        onAccepted: BackupService.restoreArchive(confirmRestore.fileId)
    }
}
