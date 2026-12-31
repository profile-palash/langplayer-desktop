import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
import QtQuick.Dialogs
import LangPlayer

Dialog {
    id: dialog
    objectName: "settingsDialog"

    property Session session

    signal shortcutsRequested()
    signal signInRequested(string purpose, string key)

    function askRestore(pluginId, id, name) {
        confirmRestore.pluginId = pluginId
        confirmRestore.fileId = id
        confirmRestore.fileName = name
        confirmRestore.open()
    }

    property string pendingSection: ""
    property int currentTab: 0
    function openPage(pageId) {
        // An add-on page that is not installed/enabled has no surface;
        // its install path is the Add-ons tab (#133).
        const shown = pages.some(page => page.id === pageId)
        pendingSection = shown ? pageId : ""
        currentTab = pageId === "plugins" || !shown ? 1 : 0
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
    // Installed plugins page: add-ons with settings, plus enabled voice
    // and subtitle-search add-ons even with no settings fields, because
    // downloaded language voices (#161) and the subtitle downloads-left
    // counter/Test connection (#165) are managed there. OpenSubtitles
    // asks for no key, so it has no settings field to show.
    readonly property var installedSettingPlugins: Plugins.plugins.filter(pl =>
        pl.enabled && ((pl.settings || []).length > 0 || pl.type === "voice"
                       || pl.type === "subtitle-search"))
    function pageMatches(page) {
        const q = searchText.trim().toLowerCase()
        if (q.length === 0)
            return true
        if (page.title.toLowerCase().includes(q) || page.info.toLowerCase().includes(q)
                || page.group.toLowerCase().includes(q))
            return true
        // Settings search finds installed-plugin fields by plugin name
        // and field label (#152).
        return page.id === "installed" && installedSettingPlugins.some(pl =>
            pl.name.toLowerCase().includes(q)
            || (pl.settings || []).some(f => (f.label || "").toLowerCase().includes(q)))
    }
    function firstInGroup(index) {
        for (let i = 0; i < index; ++i)
            if (pages[i].group === pages[index].group && pageMatches(pages[i]))
                return false
        return true
    }
    onOpened: {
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
    background: Rectangle { color: Theme.glassVariant ? Qt.rgba(Theme.bg.r, Theme.bg.g, Theme.bg.b, 0.90) : Theme.bg; radius: 12; border.color: Theme.border }

    // Core pages always show. Add-on feature pages show only while
    // that add-on is installed and enabled (#133); search and the left
    // navigation use this same filtered list, so nothing dead remains.
    readonly property var allPages: [
        { id: "languages", group: qsTr("Start"), icon: "translate", title: qsTr("Languages"), info: qsTr("The language you study and your own language.") },
        { id: "appearance", group: qsTr("Start"), icon: "layout", title: qsTr("Look"), info: qsTr("Light, dark, follow your desktop, or a theme add-on.") },
        { id: "translation", group: qsTr("Watching"), icon: "translate", title: qsTr("Translation"), info: qsTr("Translation add-on for your language.") },
        { id: "asr", group: qsTr("Watching"), icon: "audio", title: qsTr("Make subtitles"), info: qsTr("Turn speech in a video into subtitles.") },
        { id: "subtitles", group: qsTr("Watching"), icon: "subtitles", title: qsTr("Subtitles"), info: qsTr("Size and timing of subtitle text.") },
        { id: "playback", group: qsTr("Watching"), icon: "play", title: qsTr("Video"), info: qsTr("How videos play.") },
        { id: "dictionary", group: qsTr("Words"), icon: "article", title: qsTr("Dictionary"), info: qsTr("Word meanings and sounds.") },
        { id: "context", group: qsTr("Words"), icon: "school", title: qsTr("Word help"), info: qsTr("Extra help under a word meaning.") },
        { id: "backup", group: qsTr("More"), icon: "download", title: qsTr("Backup"), info: qsTr("Keep your saved words safe.") },
        { id: "installed", group: qsTr("More"), icon: "puzzle", title: qsTr("Installed plugins"), info: qsTr("Settings for add-ons you installed and switched on.") },
        { id: "about", group: qsTr("More"), icon: "check", title: qsTr("About"), info: qsTr("Version, updates and links.") }
    ]
    readonly property var pages: allPages.filter(page =>
        page.id !== "translation" || Plugins.translationAvailable)
        .filter(page => page.id !== "asr" || Plugins.speechAvailable)
        .filter(page => page.id !== "context" || Plugins.contextAvailable)
        .filter(page => page.id !== "backup" || Plugins.backupAvailable)
        .filter(page => page.id !== "installed" || installedSettingPlugins.length > 0)
    // Translation and Word help pages exist only with their add-on;
    // they show the ready add-on, never a dead provider picker.
    readonly property var translationAddons: Plugins.plugins.filter(pl => pl.type === "translate")
    readonly property var contextAddons: Plugins.plugins.filter(pl => pl.type === "context")
    function addonStatus(list, noneText) {
        const ready = list.filter(pl => pl.enabled)
        if (ready.length > 0)
            return qsTr("Ready: %1").arg(ready.map(pl => pl.name + " " + pl.version).join(", "))
        if (list.length > 0)
            return qsTr("Installed but switched off: %1").arg(list.map(pl => pl.name + " " + pl.version).join(", "))
        return noneText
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
                        objectName: "settingsNav-" + modelData.id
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
                    objectName: "settingsSection-" + modelData.id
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
                            : sectionCol.modelData.id === "dictionary" ? dictionaryComp
                            : sectionCol.modelData.id === "context" ? contextComp
                            : sectionCol.modelData.id === "asr" ? asrComp
                            : sectionCol.modelData.id === "subtitles" ? subtitlesComp
                            : sectionCol.modelData.id === "playback" ? playbackComp
                            : sectionCol.modelData.id === "backup" ? backupComp
                            : sectionCol.modelData.id === "installed" ? installedComp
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
    Component { id: dictionaryComp; DictionaryPage { host: dialog } }
    Component { id: contextComp; ContextPage { host: dialog } }
    Component { id: asrComp; AsrPage {} }
    Component { id: subtitlesComp; SubtitlesPage { host: dialog } }
    Component { id: playbackComp; PlaybackPage { host: dialog } }
    Component { id: backupComp; BackupPage { host: dialog } }
    Component { id: pluginsComp; PluginsPage {} }
    Component { id: installedComp; InstalledPluginsPage { host: dialog } }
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
            // Translation toggle right beside the language switchers,
            // only while a translation add-on is enabled (#133).
            ColumnLayout {
                objectName: "settingsTranslateToggle"
                visible: Plugins.translationAvailable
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
        Hint {
            text: Plugins.translationAvailable
                  ? qsTr("Subtitles are in the language you are learning. Turn Translation on to see your language under each subtitle.")
                  : qsTr("Subtitles are in the language you are learning.")
        }
    }

    component AppearancePage: PageColumn {
        id: appearancePage
        // Installed-only theme picker (#150): no theme add-on installed
        // and switched on means no picker, just Light/Dark/System.
        readonly property var themeAddons: Plugins.plugins.filter(pl => pl.type === "theme" && pl.enabled)
        readonly property var activeAddon: themeAddons.find(pl => pl.id === Settings.activeThemeId) || null
        Label { text: qsTr("Light or dark"); color: Theme.muted }
        PlainComboBox {
            id: themeBox
            focusPolicy: Qt.NoFocus
            Layout.fillWidth: true
            enabled: !appearancePage.activeAddon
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
        Hint {
            text: appearancePage.activeAddon
                  ? qsTr("%1 decides light or dark. Choose Default below to use Light, Dark, or System again.")
                        .arg(appearancePage.activeAddon.name)
                  : qsTr("System follows the light or dark setting of your desktop.")
        }
        Label {
            visible: Plugins.themeAvailable
            text: qsTr("Theme add-on")
            color: Theme.muted
        }
        PlainComboBox {
            id: themeAddonBox
            objectName: "themeAddonPicker"
            visible: Plugins.themeAvailable
            focusPolicy: Qt.NoFocus
            Layout.fillWidth: true
            readonly property var choices: [{ id: "", name: qsTr("Default") }].concat(appearancePage.themeAddons)
            model: choices
            textRole: "name"
            valueRole: "id"
            // Issue #159: choices is a fresh array whenever the plugin
            // list changes, and ComboBox resets currentIndex to 0 when
            // its model is replaced — after onChoicesChanged has already
            // run. That left the picker showing Default while a theme
            // (Tokyo Glass) was active. So sync now and again on the
            // next event-loop turn, once the model reset has settled;
            // the timer dies with the picker, so a recreated page can
            // never be synced by a stale callback.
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
        // Variant choice for the active theme (for example Night, Storm,
        // or Light), stored as the add-on's own generic setting.
        Label {
            visible: !!appearancePage.activeAddon
                     && (appearancePage.activeAddon.themeVariants || []).length > 1
            text: qsTr("Variant")
            color: Theme.muted
        }
        PlainComboBox {
            id: themeVariantBox
            objectName: "themeVariantPicker"
            visible: !!appearancePage.activeAddon
                     && (appearancePage.activeAddon.themeVariants || []).length > 1
            focusPolicy: Qt.NoFocus
            Layout.fillWidth: true
            readonly property var variants: appearancePage.activeAddon
                                            ? (appearancePage.activeAddon.themeVariants || []) : []
            model: variants
            textRole: "label"
            valueRole: "id"
            // Same deferred sync as the theme picker above (#159): a
            // replaced model resets currentIndex after the change
            // handler, so re-apply once it has settled.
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
        Hint {
            visible: Plugins.themeAvailable
            text: qsTr("A theme changes colours and font only. Buttons, icons, and layout stay the same, and a theme cannot run code.")
        }
    }

    component TranslationPage: PageColumn {
        required property var host
        Label { text: qsTr("Translation add-on"); color: Theme.muted }
        Hint {
            text: host.addonStatus(host.translationAddons, "")
            color: Theme.muted
        }
        Button {
            text: qsTr("Open Add-ons")
            flat: true
            focusPolicy: Qt.NoFocus
            onClicked: host.currentTab = 1
        }
        Hint {
            text: qsTr("Translation comes from the add-on, so it can be fixed or updated without a LangPlayer update. Updating the add-on takes effect for new lines without restarting LangPlayer; lines already translated may stay as shown.")
        }
        Hint {
            text: qsTr("An online translation add-on sends the word or line online to translate it. An offline translation add-on works on this computer after its download.")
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
        required property var host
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
        Hint { text: qsTr("Dictionary packs are separate downloads with word meanings for one language. They contain data only — no code — and are not part of the app download. When a pack is installed, word lookups use it first. Unless offline dictionary only is on, an online dictionary add-on is asked if the word is not in the pack.") }
        Button { text: qsTr("Install dictionary pack from file…"); focusPolicy: Qt.NoFocus; enabled: !DictionaryPacks.busy; onClicked: dictPackDialog.open() }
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
                    Switch { checked: packRow.modelData.enabled; focusPolicy: Qt.NoFocus; onToggled: DictionaryPacks.setEnabled(packRow.modelData.id, checked) }
                    Button { text: qsTr("Update"); flat: true; focusPolicy: Qt.NoFocus; visible: packRow.modelData.canUpdate; enabled: !DictionaryPacks.busy; onClicked: DictionaryPacks.checkUpdate(packRow.modelData.id) }
                    Button { text: qsTr("Remove"); flat: true; focusPolicy: Qt.NoFocus; enabled: !DictionaryPacks.busy; onClicked: DictionaryPacks.removePack(packRow.modelData.id) }
                }
            }
        }
        Label { Layout.fillWidth: true; visible: DictionaryPacks.status.length > 0; wrapMode: Text.Wrap; color: Theme.muted; text: DictionaryPacks.status }
        FileDialog { id: dictPackDialog; title: qsTr("Install a dictionary pack"); nameFilters: [qsTr("Dictionary packs (*.lpdpack *.zip)"), qsTr("All files (*)")]; onAccepted: DictionaryPacks.installFromFile(selectedFile) }

        SectionTitle { text: qsTr("Pronunciation") }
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
                .concat(Plugins.voiceAvailable ? [{ key: "voice", label: qsTr("Piper voice") }] : [])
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
        Hint {
            text: Settings.speechProvider === "voice" && Plugins.voiceAvailable
                  ? qsTr("Words are spoken by the Piper voice you downloaded for your study language. Download or remove language voices in Installed plugins.")
                  : Settings.speechProvider === "voice"
                  ? qsTr("The Piper voice add-on is not installed or is switched off, so the computer voice speaks for now. Your Piper choice is kept.")
                  : Plugins.voiceAvailable
                  ? qsTr("Words are spoken by a voice on this computer. Choose Piper voice above to use the downloaded voice instead.")
                  : qsTr("Words are spoken by a voice on this computer.")
        }
        Hint {
            visible: (!host.session || host.session.lookup.systemVoices.length === 0)
                     && (Settings.speechProvider !== "voice" || !Plugins.voiceAvailable)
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

    component ContextPage: PageColumn {
        required property var host
        Label { text: qsTr("Context AI add-on"); color: Theme.muted }
        Hint {
            text: host.addonStatus(host.contextAddons, "")
            color: Theme.muted
        }
        Button {
            text: qsTr("Open Add-ons")
            flat: true
            focusPolicy: Qt.NoFocus
            onClicked: host.currentTab = 1
        }
        Hint {
            text: qsTr("Word help comes from the add-on. Its provider, key, model, and prompt settings are under All settings → Installed plugins.")
        }
        Button {
            text: qsTr("Open Installed plugins")
            flat: true
            focusPolicy: Qt.NoFocus
            onClicked: host.scrollToSection("installed")
        }
    }

    // Generic add-on settings (issue #132): the add-on declares fields in
    // its manifest; core renders/stores them and passes values back to
    // that add-on only. Password fields are masked and kept in the
    // OS keychain when available (#188), on this computer only.
    component AddonSettings: ColumnLayout {
        id: addonSettings
        required property var plugin
        spacing: 6
        visible: plugin !== null && plugin !== undefined && plugin.enabled
                 && (plugin.settings || []).length > 0
        Repeater {
            model: addonSettings.plugin ? (addonSettings.plugin.settings || []) : []
            delegate: ColumnLayout {
                id: fieldRow
                required property var modelData
                Layout.fillWidth: true
                spacing: 4
                readonly property var value: addonSettings.plugin
                    ? addonSettings.plugin.settingValues[modelData.key] : ""
                RowLayout {
                    Layout.fillWidth: true
                    spacing: 8
                    Label { text: fieldRow.modelData.label; color: Theme.muted }
                    Item { Layout.fillWidth: true }
                    Switch {
                        visible: fieldRow.modelData.type === "switch"
                        checked: fieldRow.value === true
                        focusPolicy: Qt.NoFocus
                        onToggled: Plugins.setPluginSetting(addonSettings.plugin.id,
                                                            fieldRow.modelData.key, checked)
                    }
                }
                PlainComboBox {
                    visible: fieldRow.modelData.type === "choice"
                    Layout.fillWidth: true
                    focusPolicy: Qt.NoFocus
                    model: fieldRow.modelData.options || []
                    textRole: "label"
                    valueRole: "value"
                    Component.onCompleted: currentIndex = indexOfValue(fieldRow.value)
                    onActivated: index => Plugins.setPluginSetting(addonSettings.plugin.id,
                                                                   fieldRow.modelData.key,
                                                                   currentValue)
                }
                TextField {
                    visible: fieldRow.modelData.type === "text" || fieldRow.modelData.type === "password"
                    Layout.fillWidth: true
                    Layout.preferredHeight: 38
                    placeholderText: fieldRow.modelData.placeholder || ""
                    echoMode: fieldRow.modelData.type === "password" ? TextInput.Password : TextInput.Normal
                    text: fieldRow.value || ""
                    onEditingFinished: Plugins.setPluginSetting(addonSettings.plugin.id,
                                                                fieldRow.modelData.key, text)
                }
                TextArea {
                    visible: fieldRow.modelData.type === "textarea"
                    Layout.fillWidth: true
                    Layout.preferredHeight: 110
                    leftPadding: 12
                    rightPadding: 12
                    topPadding: 10
                    bottomPadding: 10
                    wrapMode: Text.WrapAtWordBoundaryOrAnywhere
                    clip: true
                    color: Theme.text
                    placeholderText: fieldRow.modelData.placeholder || ""
                    text: fieldRow.value || ""
                    onEditingFinished: Plugins.setPluginSetting(addonSettings.plugin.id,
                                                                fieldRow.modelData.key, text)
                    background: Rectangle { color: Theme.panel; radius: 6 }
                }
                Hint { visible: (fieldRow.modelData.help || "").length > 0; text: fieldRow.modelData.help }
            }
        }
        Hint {
            text: qsTr("These settings belong to the %1 add-on and are stored on this computer only.")
                .arg(addonSettings.plugin ? addonSettings.plugin.name : "")
        }
        Hint { text: Plugins.secretStorageText }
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
            text: qsTr("Speech runs in the separate Whisper add-on, so the app itself stays small. Choose a model size here; models download on demand from the subtitle menu → Generate subtitles (local).")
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
        Hint {
            text: qsTr("Backup comes from an add-on, so it can be fixed or updated without a LangPlayer update. LangPlayer makes the backup file; the add-on stores it. Sign-in secrets never go into a backup file.")
        }
        // Schedule: core trigger, chosen installed backup add-on.
        SectionTitle { text: qsTr("Automatic backup") }
        Label { text: qsTr("Back up with"); color: Theme.muted }
        PlainComboBox {
            id: backupPluginBox
            focusPolicy: Qt.NoFocus
            Layout.fillWidth: true
            model: BackupService.sections
            textRole: "name"
            valueRole: "id"
            function sync() { currentIndex = Math.max(0, indexOfValue(Settings.backupPluginId)) }
            Component.onCompleted: sync()
            onActivated: Settings.backupPluginId = currentValue
            Connections {
                target: Settings
                function onBackupPluginIdChanged() { backupPluginBox.sync() }
            }
        }
        PlainComboBox {
            id: scheduleBox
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
            onActivated: index => Settings.backupSchedule = schedules[index].key
            Connections {
                target: Settings
                function onBackupScheduleChanged() { scheduleBox.sync() }
            }
        }
        Hint {
            visible: BackupService.status.length > 0
            text: BackupService.status
        }
        Hint {
            visible: BackupService.error.length > 0
            text: BackupService.error
            color: Theme.red
        }
        // One section per installed+enabled backup add-on. Removing or
        // switching off the add-on removes its section (and the whole
        // Backup page when none remain).
        Repeater {
            model: BackupService.sections
            delegate: ColumnLayout {
                id: backupSection
                required property var modelData
                Layout.fillWidth: true
                spacing: 8
                SectionTitle { text: backupSection.modelData.name + " " + backupSection.modelData.version }
                // Google sign-in is core, shown only with the Google
                // backup add-on installed. The add-on never sees the
                // secret, only a short-lived access token.
                ColumnLayout {
                    visible: backupSection.modelData.auth === "google"
                    Layout.fillWidth: true
                    spacing: 6
                    Hint {
                        visible: !GoogleAuth.configured
                        text: qsTr("Google backup is not available in this build. Local backup still works.")
                    }
                    Hint {
                        visible: GoogleAuth.configured
                        text: qsTr("Google sign-in is only used for Google backup. When you sign in, words from your Google backups are merged with the words saved on this computer, so nothing is lost.")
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
                }
                Hint { text: qsTr("This backup add-on's settings are under All settings → Installed plugins.") }
                Hint { text: qsTr("Last backup: %1 · %2").arg(backupSection.modelData.lastLabel).arg(backupSection.modelData.sizeLabel) }
                Hint {
                    visible: Settings.backupPluginId === backupSection.modelData.id && Settings.backupSchedule !== "off"
                    text: qsTr("Next run: %1").arg(backupSection.modelData.nextLabel)
                }
                RowLayout {
                    Button {
                        text: qsTr("Back up now")
                        flat: true
                        focusPolicy: Qt.NoFocus
                        enabled: !BackupService.busy
                                 && (backupSection.modelData.auth !== "google" || GoogleAuth.configured)
                        onClicked: {
                            if (backupSection.modelData.auth === "google" && !GoogleAuth.signedIn)
                                host.signInRequested("backup", backupSection.modelData.id)
                            else
                                BackupService.backupNow(backupSection.modelData.id)
                        }
                    }
                    Button {
                        text: qsTr("Refresh list")
                        flat: true
                        focusPolicy: Qt.NoFocus
                        enabled: !BackupService.busy
                        onClicked: BackupService.refreshArchives(backupSection.modelData.id)
                    }
                }
                // Export/Import belong to the Local backup add-on.
                RowLayout {
                    visible: backupSection.modelData.fileExport
                    Button {
                        text: qsTr("Export to file…")
                        flat: true
                        focusPolicy: Qt.NoFocus
                        enabled: !BackupService.busy
                        onClicked: { exportDialog.pluginId = backupSection.modelData.id; exportDialog.open() }
                    }
                    Button {
                        text: qsTr("Import from file…")
                        flat: true
                        focusPolicy: Qt.NoFocus
                        enabled: !BackupService.busy
                        onClicked: { importDialog.pluginId = backupSection.modelData.id; importDialog.open() }
                    }
                }
                Repeater {
                    model: backupSection.modelData.archives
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
                            onClicked: host.askRestore(backupSection.modelData.id, modelData.id, modelData.name)
                        }
                        Button {
                            text: qsTr("Delete")
                            flat: true
                            focusPolicy: Qt.NoFocus
                            enabled: !BackupService.busy
                            onClicked: BackupService.deleteArchive(backupSection.modelData.id, modelData.id)
                        }
                    }
                }
            }
        }
        FileDialog {
            id: exportDialog
            property string pluginId: ""
            title: qsTr("Export backup")
            fileMode: FileDialog.SaveFile
            defaultSuffix: "tar"
            nameFilters: [qsTr("LangPlayer backup (*.tar)")]
            onAccepted: BackupService.exportToFile(pluginId, selectedFile)
        }
        FileDialog {
            id: importDialog
            property string pluginId: ""
            title: qsTr("Import backup")
            fileMode: FileDialog.OpenFile
            nameFilters: [qsTr("LangPlayer backup (*.tar)"), qsTr("All files (*)")]
            onAccepted: {
                confirmImport.pluginId = pluginId
                confirmImport.file = selectedFile
                confirmImport.open()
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

    // Downloaded language voices for the enabled voice add-on (#161):
    // one row per language the add-on offers, with its size, whether it
    // is downloaded, and Download/Remove. Nothing downloads until the
    // user taps Download here; speaking a word never downloads a voice.
    component VoiceLanguages: ColumnLayout {
        id: voiceLanguages
        required property var plugin
        required property bool active
        spacing: 6
        visible: plugin !== null && plugin !== undefined
                 && plugin.type === "voice" && plugin.enabled
        function refreshIfActive() {
            if (active && visible)
                Plugins.refreshVoiceLanguages()
        }
        Component.onCompleted: refreshIfActive()
        onActiveChanged: refreshIfActive()
        Hint { text: qsTr("Download a voice for each language you want Piper to speak. A voice is only downloaded when you tap Download here.") }
        RowLayout {
            Layout.fillWidth: true
            spacing: 8
            BusyIndicator {
                visible: Plugins.voiceBusy
                running: visible
                implicitWidth: 20
                implicitHeight: 20
            }
            Label {
                Layout.fillWidth: true
                visible: Plugins.voiceStatus.length > 0
                wrapMode: Text.Wrap
                color: Theme.muted
                text: Plugins.voiceStatus
            }
            Button {
                text: qsTr("Refresh")
                flat: true
                focusPolicy: Qt.NoFocus
                enabled: !Plugins.voiceBusy
                onClicked: Plugins.refreshVoiceLanguages()
            }
        }
        Label {
            Layout.fillWidth: true
            visible: !Plugins.voiceBusy && Plugins.voiceLanguages.length === 0
            wrapMode: Text.Wrap
            color: Theme.muted
            text: qsTr("No language voices were reported by this add-on yet. Tap Refresh to check again.")
        }
        Repeater {
            model: Plugins.voiceLanguages
            delegate: RowLayout {
                id: voiceRow
                required property var modelData
                Layout.fillWidth: true
                spacing: 8
                ColumnLayout {
                    Layout.fillWidth: true
                    spacing: 2
                    Label {
                        text: voiceRow.modelData.name
                        color: Theme.text
                        font.bold: true
                    }
                    Label {
                        Layout.fillWidth: true
                        wrapMode: Text.Wrap
                        color: Theme.muted
                        font.pixelSize: 12
                        text: (voiceRow.modelData.sizeBytes > 0
                                   ? qsTr("%1 MB · ").arg((voiceRow.modelData.sizeBytes / 1048576).toFixed(1))
                                   : "")
                              + (voiceRow.modelData.downloaded ? qsTr("Downloaded")
                                                               : qsTr("Not downloaded"))
                    }
                }
                Button {
                    text: qsTr("Download")
                    focusPolicy: Qt.NoFocus
                    visible: !voiceRow.modelData.downloaded
                    enabled: !Plugins.voiceBusy
                    onClicked: Plugins.downloadVoice(voiceRow.modelData.code)
                }
                Button {
                    text: qsTr("Remove")
                    flat: true
                    focusPolicy: Qt.NoFocus
                    visible: voiceRow.modelData.downloaded
                    enabled: !Plugins.voiceBusy
                    onClicked: Plugins.removeVoice(voiceRow.modelData.code)
                }
            }
        }
    }

    component InstalledPluginsPage: PageColumn {
        required property var host
        Hint { text: qsTr("Settings for add-ons you installed and switched on. Switching an add-on off or removing it hides its settings here; values are kept on this computer.") }
        Repeater {
            model: host.installedSettingPlugins
            delegate: ColumnLayout {
                required property var modelData
                Layout.fillWidth: true
                spacing: 6
                SectionTitle { text: modelData.name }
                AddonSettings { Layout.fillWidth: true; plugin: modelData }
                // Subtitle-search add-ons (#165): Test connection beside
                // the remaining-downloads counter, so a daily-limit
                // refusal is plain and never looks like broken search.
                // The counter is the last one the service reported on a
                // download; a test uses no download and cannot refresh it.
                ColumnLayout {
                    Layout.fillWidth: true
                    visible: modelData.type === "subtitle-search"
                    spacing: 4
                    RowLayout {
                        Layout.fillWidth: true
                        spacing: 10
                        Button {
                            text: Plugins.subtitleTestBusy ? qsTr("Testing…") : qsTr("Test connection")
                            enabled: !Plugins.subtitleTestBusy
                            onClicked: Plugins.testSubtitleSearch(modelData.id)
                        }
                        Label {
                            Layout.fillWidth: true
                            wrapMode: Text.Wrap
                            color: Theme.text
                            font.pixelSize: 13
                            text: Plugins.subtitleQuota.known
                                  && Plugins.subtitleQuota.pluginId === modelData.id
                                  ? qsTr("Downloads left today: %1").arg(Plugins.subtitleQuota.remaining)
                                    + (Plugins.subtitleQuota.resetTimeUtc
                                       ? qsTr(" (resets %1)").arg(Plugins.subtitleQuota.resetTimeUtc) : "")
                                  : qsTr("Downloads left today: not checked yet — shown after your first subtitle download.")
                        }
                    }
                    Label {
                        Layout.fillWidth: true
                        visible: Plugins.subtitleTestStatus.length > 0
                        wrapMode: Text.Wrap
                        color: Theme.muted
                        font.pixelSize: 12
                        text: Plugins.subtitleTestStatus
                    }
                }
                VoiceLanguages {
                    Layout.fillWidth: true
                    plugin: modelData
                    active: host.opened
                }
            }
        }
    }

    component PluginsPage: PageColumn {
        id: pluginsPage
        objectName: "addonsPage"
        property string query: ""
        property string typeFilter: ""
        // User-facing groups merge related add-on kinds under one plain
        // name; the internal types and contracts stay separate and
        // unchanged, only the filter chip, group heading, and search
        // see the merged name:
        // - Subtitle: making subtitles from speech (the Whisper speech
        //   add-on), finding subtitles online (subtitle-search, for
        //   example OpenSubtitles), and any other subtitle-* type.
        // - AI: Context AI, the AI Tutor, and the Piper voice add-on.
        // - Dictionary: the online dictionary add-on and the offline
        //   dictionary packs together.
        // - Video sources: video source add-ons and podcasts.
        function groupOf(e) {
            const kind = (e.kind || "").toLowerCase()
            const type = (e.type || "").toLowerCase()
            if (kind === "theme" || type === "theme") return qsTr("Themes")
            if (kind === "speech" || type === "speech"
                    || kind.includes("subtitle") || type.includes("subtitle"))
                return qsTr("Subtitle")
            if (kind === "word-game" || type === "word-game") return qsTr("Games")
            if (kind === "backup" || type === "backup") return qsTr("Backup")
            if (kind === "context" || type === "context"
                    || kind === "ai-tutor" || type === "ai-tutor"
                    || kind === "voice" || type === "voice")
                return qsTr("AI")
            if (kind === "translate" || type === "translate") return qsTr("Translation")
            if (kind === "dictionary" || type === "dictionary") return qsTr("Dictionary")
            if (kind === "podcast" || type === "podcast") return qsTr("Video sources")
            // An entry with no usable type that is plainly about speech
            // or subtitles (for example "Make subtitles from speech")
            // still lands in Subtitle, not Video sources.
            if (/speech|subtitle/i.test((e.name || "") + " " + (e.help || "")))
                return qsTr("Subtitle")
            return qsTr("Video sources")
        }
        function matches(e) {
            const q = query.trim().toLowerCase()
            // The group name is searchable too, so "subtitle" finds the
            // speech add-on, "dictionary" finds offline packs, "ai"
            // finds the Piper voice, and "video" finds podcasts,
            // whichever chip they sit under.
            return q.length === 0 || (e.name + " " + (e.help || "") + " " + (e.author || "")
                                      + " " + (e.kind || "") + " " + (e.type || "")
                                      + " " + (e.languages || "") + " " + groupOf(e))
                                         .toLowerCase().includes(q)
        }
        function installedPlugin(e) {
            return Plugins.plugins.find(pl => pl.id === e.id) || null
        }
        function installedPack(e) {
            return DictionaryPacks.packs.find(pack => pack.id === e.id)
                || DictionaryPacks.packs.find(pack => pack.id === pack.language && pack.language === e.id)
                || null
        }
        readonly property var otherPlugins: Plugins.plugins.filter(pl =>
            !Plugins.registry.some(e => e.id === pl.id)
            && (typeFilter.length === 0 || groupOf(pl) === typeFilter)
            && matches({name: pl.name, help: "", author: pl.author, type: pl.type, languages: pl.languages}))
        // Group order, shared by the headings below and the filter
        // chips above, so the chips always read in the same order as
        // the groups they filter: Video sources (podcasts included),
        // Subtitle, Translation, Dictionary (online and offline
        // together), AI (Context AI, AI Tutor and Piper together),
        // Games, Themes, Backup.
        readonly property var groupOrder: [qsTr("Video sources"), qsTr("Subtitle"), qsTr("Translation"), qsTr("Dictionary"), qsTr("AI"), qsTr("Games"), qsTr("Themes"), qsTr("Backup")]
        readonly property var groups: {
            const out = []
            for (const g of groupOrder) {
                if (typeFilter.length > 0 && g !== typeFilter)
                    continue
                const items = Plugins.registry.filter(e => groupOf(e) === g && matches(e))
                if (items.length > 0) out.push({ title: g, items: items })
            }
            return out
        }
        readonly property var typeFilters: {
            const present = []
            for (const e of Plugins.registry) {
                const g = groupOf(e)
                if (!present.includes(g)) present.push(g)
            }
            for (const pl of Plugins.plugins) {
                const g = groupOf(pl)
                if (!present.includes(g)) present.push(g)
            }
            // Chips in group order (one Subtitle chip covers speech and
            // subtitle-search together); anything unexpected keeps its
            // place at the end rather than vanishing.
            return groupOrder.filter(g => present.includes(g))
                .concat(present.filter(g => !groupOrder.includes(g)))
        }
        Hint { text: qsTr("Extra features you can add. Only install add-ons you trust. Install, update, remove, and on/off live here; add-on settings are under All settings → Installed plugins.") }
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
        Flow {
            Layout.fillWidth: true
            spacing: 6
            Repeater {
                model: [qsTr("All")].concat(pluginsPage.typeFilters)
                delegate: Button {
                    required property var modelData
                    objectName: "addonTypeFilter_" + modelData
                    text: modelData
                    flat: true
                    focusPolicy: Qt.NoFocus
                    font.bold: (modelData === qsTr("All") && pluginsPage.typeFilter.length === 0)
                               || pluginsPage.typeFilter === modelData
                    onClicked: pluginsPage.typeFilter = modelData === qsTr("All") ? "" : modelData
                }
            }
        }
        RowLayout { Layout.fillWidth: true
            Hint { Layout.fillWidth: true; text: Plugins.registryLoaded ? qsTr("List from the community registry. Official = made by LangPlayer.") : qsTr("Loading add-on list…") }
            Button { text: qsTr("Refresh"); flat: true; focusPolicy: Qt.NoFocus; onClicked: Plugins.refreshRegistry() } }
        Component.onCompleted: Plugins.refreshRegistry()
        Hint { visible: Plugins.registryLoaded && pluginsPage.groups.length === 0; text: qsTr("No add-ons match your search and type filter.") }
        Repeater { model: pluginsPage.groups; delegate: ColumnLayout { required property var modelData; Layout.fillWidth: true; spacing: 8
            SectionTitle { text: modelData.title }
            Repeater { model: modelData.items; delegate: ColumnLayout {
                id: addonRow
                required property var modelData
                Layout.fillWidth: true
                spacing: 4
                readonly property var plugin: pluginsPage.installedPlugin(modelData)
                readonly property var pack: modelData.kind === "dictionary" ? pluginsPage.installedPack(modelData) : null
                readonly property bool isInstalled: plugin !== null || pack !== null
                // What the installed plugin is for: its sites, or its languages.
                readonly property string pluginFor: plugin ? (plugin.hosts || plugin.languages
                    || ((plugin.type === "translate" || plugin.type === "voice") ? qsTr("all languages")
                        : plugin.type === "word-game" ? qsTr("Practice game")
                        : plugin.type === "theme" ? qsTr("colours and font only")
                        : (plugin.type === "subtitle-search" || plugin.type === "speech")
                          ? qsTr("Subtitle")
                        : (plugin.type === "context" || plugin.type === "ai-tutor")
                          ? qsTr("AI")
                        : plugin.type === "dictionary" ? qsTr("Dictionary")
                        : plugin.type === "podcast" ? qsTr("Video sources") : plugin.type) || "") : ""
                RowLayout {
                Layout.fillWidth: true
                spacing: 8
                ColumnLayout { Layout.fillWidth: true; spacing: 2
                    RowLayout { spacing: 8
                        Label { text: addonRow.modelData.name; color: Theme.text; font.bold: true }
                        Label { text: addonRow.modelData.official ? qsTr("Official") : qsTr("Community"); color: addonRow.modelData.official ? Theme.cyan : Theme.muted; font.pixelSize: 11 }
                        Label {
                            visible: addonRow.isInstalled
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
                    visible: addonRow.isInstalled
                    checked: addonRow.plugin ? addonRow.plugin.enabled
                             : (addonRow.pack ? addonRow.pack.enabled : false)
                    focusPolicy: Qt.NoFocus
                    onToggled: {
                        if (addonRow.plugin) Plugins.setEnabled(addonRow.plugin.id, checked)
                        else if (addonRow.pack) DictionaryPacks.setEnabled(addonRow.pack.id, checked)
                    }
                }
                Button {
                    visible: !addonRow.isInstalled
                    text: qsTr("Install")
                    enabled: !Plugins.busy && !DictionaryPacks.busy && addonRow.modelData.compatible !== false
                    focusPolicy: Qt.NoFocus
                    onClicked: addonRow.modelData.kind === "dictionary" ? DictionaryPacks.installFromLatestUrl(addonRow.modelData.latestUrl)
                                                                : Plugins.installFromRegistry(addonRow.modelData.key)
                }
                Button {
                    visible: addonRow.isInstalled
                    text: qsTr("Update")
                    enabled: !Plugins.busy && !DictionaryPacks.busy
                    focusPolicy: Qt.NoFocus
                    onClicked: addonRow.pack ? (addonRow.pack.canUpdate ? DictionaryPacks.checkUpdate(addonRow.pack.id)
                                                                         : DictionaryPacks.installFromLatestUrl(addonRow.modelData.latestUrl))
                                              : Plugins.checkUpdate(addonRow.plugin.id)
                }
                Button {
                    visible: addonRow.isInstalled
                    text: qsTr("Remove")
                    enabled: !Plugins.busy && !DictionaryPacks.busy
                    focusPolicy: Qt.NoFocus
                    onClicked: addonRow.pack ? DictionaryPacks.removePack(addonRow.pack.id)
                                              : Plugins.removePlugin(addonRow.plugin.id)
                }
                }
            } } } }
        // Plugins installed from a file that are not in the registry list.
        SectionTitle { visible: pluginsPage.otherPlugins.length > 0; text: qsTr("Installed from a file") }
        Repeater {
            model: pluginsPage.otherPlugins
            delegate: ColumnLayout {
                id: pluginRow
                required property var modelData
                readonly property string pluginFor: modelData.hosts || modelData.languages
                    || (modelData.type === "theme" ? qsTr("colours and font only")
                        : (modelData.type === "subtitle-search" || modelData.type === "speech")
                          ? qsTr("Subtitle")
                        : (modelData.type === "context" || modelData.type === "ai-tutor"
                           || modelData.type === "voice")
                          ? qsTr("AI")
                        : modelData.type === "dictionary" ? qsTr("Dictionary")
                        : modelData.type === "podcast" ? qsTr("Video sources") : modelData.type) || ""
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
            title: qsTr("Install add-on?")
            standardButtons: Dialog.Yes | Dialog.Cancel
            Overlay.modal: ModalDim {}
            function ask(selected) {
                file = selected
                open()
            }
            Label {
                width: 400
                wrapMode: Text.Wrap
                text: qsTr("Most add-ons are programs that run on your computer when LangPlayer uses them "
                           + "— for example to open a link, speak a word, or translate a line. A theme add-on is "
                           + "different: it only changes colours and font and cannot run code. Only install an "
                           + "add-on if you trust who made it.")
            }
            onAccepted: Plugins.installFromFile(file)
        }
    }

    Dialog {
        id: confirmRestore
        property string pluginId
        property string fileId
        property string fileName
        parent: Overlay.overlay
        anchors.centerIn: parent
        modal: true
        title: qsTr("Restore backup")
        width: 440
        standardButtons: Dialog.Yes | Dialog.Cancel
        Overlay.modal: ModalDim {}
        ColumnLayout {
            Label {
                Layout.preferredWidth: 380
                wrapMode: Text.Wrap
                text: qsTr("Merge the saved words from %1 with the words saved on this computer? Words on this computer are kept.").arg(confirmRestore.fileName)
            }
            CheckBox {
                id: restoreSettingsHistory
                text: qsTr("Also restore settings and history")
                checked: false
                focusPolicy: Qt.NoFocus
            }
        }
        onAccepted: BackupService.restoreArchive(confirmRestore.pluginId, confirmRestore.fileId,
                                                 restoreSettingsHistory.checked)
    }

    Dialog {
        id: confirmImport
        property string pluginId
        property url file
        parent: Overlay.overlay
        anchors.centerIn: parent
        modal: true
        title: qsTr("Import backup")
        width: 440
        standardButtons: Dialog.Yes | Dialog.Cancel
        Overlay.modal: ModalDim {}
        ColumnLayout {
            Label {
                Layout.preferredWidth: 380
                wrapMode: Text.Wrap
                text: qsTr("Merge the saved words from this file with the words saved on this computer? Words on this computer are kept.")
            }
            CheckBox {
                id: importSettingsHistory
                text: qsTr("Also restore settings and history")
                checked: false
                focusPolicy: Qt.NoFocus
            }
        }
        onAccepted: BackupService.importFromFile(confirmImport.pluginId, confirmImport.file,
                                                importSettingsHistory.checked)
    }
}
