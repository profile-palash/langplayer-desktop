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

    function askImport(pluginId, file) {
        confirmImport.pluginId = pluginId
        confirmImport.file = file
        confirmImport.open()
    }

    function askRestore(pluginId, id, name) {
        confirmRestore.pluginId = pluginId
        confirmRestore.fileId = id
        confirmRestore.fileName = name
        confirmRestore.open()
    }

    // Pro page account actions (dialogs at the end of this file).
    function openProCancel() { proCancelDialog.open() }
    function openProExport() { proExportDialog.open() }
    function openProDelete() {
        proDeleteEmailField.text = ""
        proDeleteDialog.open()
    }

    // Ended Pro or too many computers: add-ons are paused, words are safe.
    readonly property bool proPaused: !Pro.active && (Pro.expired || Pro.deviceLimitReached
                                                      || Pro.subscriptionStatus === "refunded")
    property string addonsGroup: ""
    function openAddonsGroup(group) {
        addonsGroup = group
        currentTab = 1
    }

    property string pendingSection: ""
    property int currentTab: 0
    property string currentSection: "languages"
    function sectionForPage(pageId) {
        const map = {
            languages: "languages", translation: "languages",
            watching: "watching", playback: "watching",
            subtitles: "subtitles", asr: "subtitles",
            words: "words", dictionary: "words", context: "words", installed: "words",
            practice: "practice",
            backup: "backup",
            look: "look", appearance: "look",
            help: "help", about: "help",
            other: "other",
            plugins: "addons", pro: "account"
        }
        return map[pageId] || pageId
    }
    function openPage(pageId) {
        if (pageId === "pro") {
            pendingSection = ""
            currentTab = 2
            open()
            return
        }
        if (pageId === "plugins") {
            pendingSection = ""
            currentTab = 1
            open()
            return
        }
        const section = sectionForPage(pageId)
        const shown = sections.some(s => s.id === section)
        pendingSection = shown ? section : ""
        currentTab = shown ? 0 : 1
        open()
        if (shown)
            currentSection = section
    }
    function scrollToSection(pageId) {
        openPage(pageId)
    }
    // The Google sign-in dialog shows its own error while it is open.
    property bool signInOpen: false
    // Everything that can have a live message, for the status line.
    readonly property var statusEntries: {
        const sources = {
            addons: Plugins.liveStatus,
            registry: Plugins.registryStatus,
            dictionaries: DictionaryPacks.liveStatus,
            backup: BackupService.liveStatus,
            update: UpdateChecker.liveStatus,
            account: Pro.liveStatus
        }
        if (!signInOpen)
            sources.google = GoogleAuth.liveStatus
        if (session)
            sources.speech = session.asr.downloadStatus
        for (const id in Plugins.voiceStates)
            sources["voice:" + id] = Plugins.voiceStates[id]
        for (const id in Plugins.subtitleTestStates)
            sources["test:" + id] = Plugins.subtitleTestStates[id]
        return Object.keys(sources).map(key => Object.assign({ key: key }, sources[key]))
    }
    property string searchText: ""
    // Presence is installed + switched on + allowed on this account
    // (Pro, or a free-flagged add-on in Free), never "has settings
    // fields": an add-on with no settings is still here, and its
    // section must not invite the user to add it again. Hidden
    // add-ons (#255) never appear in these lists.
    readonly property var installedEnabledPlugins:
        Plugins.plugins.filter(pl => pl.enabled && pl.allowed && !pl.hidden)
    // Add-ons with something to set or download in their section:
    // declared settings, downloaded language voices (#161), the
    // subtitle downloads-left counter/Test connection (#165), or a
    // download catalogue. OpenSubtitles asks for no key, so it has
    // no settings field to show.
    readonly property var installedSettingPlugins: installedEnabledPlugins.filter(pl =>
        (pl.settings || []).length > 0
        || (pl.capabilities || []).includes("downloadableVoices")
        || (pl.capabilities || []).includes("quota")
        || (pl.capabilities || []).includes("testConnection")
        || catalogueRows(pl).length > 0)
    // Speech models are the Quality choice under Make subtitles; a
    // second catalogue list there could disagree about downloads.
    function catalogueRows(pl) {
        return pl.type === "speech" ? [] : (pl.modelCatalogue || [])
    }

    // Search lists matching settings with their section. Old words
    // still find the new place.
    readonly property var searchIndex: [
        { section: "languages", title: qsTr("I am learning"), words: "study language learning" },
        { section: "languages", title: qsTr("My language"), words: "native language" },
        { section: "languages", title: qsTr("Show my language under subtitles"), words: "translation translate" },
        { section: "languages", title: qsTr("Translate this video again"), words: "retranslate translation" },
        { section: "watching", title: qsTr("Picture size"), words: "video size fit fill" },
        { section: "watching", title: qsTr("Starting quality for online videos"), words: "default video quality" },
        { section: "watching", title: qsTr("Touchpad gestures on the video"), words: "touchpad gestures" },
        { section: "watching", title: qsTr("Video not playing well?"), words: "hardware decoding hwdec cache read-ahead mkv stream engine prefetch" },
        { section: "subtitles", title: qsTr("Text size"), words: "subtitle size scale" },
        { section: "subtitles", title: qsTr("Repeat each line"), words: "auto repeat subtitle" },
        { section: "subtitles", title: qsTr("Subtitles too early or too late?"), words: "delay sync timing" },
        { section: "subtitles", title: qsTr("Make subtitles"), words: "asr speech model whisper generate subtitles quality" },
        { section: "subtitles", title: qsTr("Find subtitles"), words: "subtitle search opensubtitles downloads left check connection test connection" },
        { section: "words", title: qsTr("Meanings"), words: "plugin plugins dictionary packs offline dictionary only downloaded dictionaries" },
        { section: "words", title: qsTr("Say the word aloud"), words: "pronunciation voice piper speech" },
        { section: "words", title: qsTr("Word help"), words: "context ai prompt" },
        { section: "practice", title: qsTr("Games"), words: "word game practice" },
        { section: "practice", title: qsTr("AI tutor"), words: "tutor" },
        { section: "backup", title: qsTr("Keep my words safe"), words: "backup restore google drive schedule export import" },
        { section: "look", title: qsTr("Light or dark"), words: "appearance theme mode system" },
        { section: "look", title: qsTr("Theme"), words: "theme variant style" },
        { section: "help", title: qsTr("Keyboard shortcuts"), words: "shortcuts keys" },
        { section: "help", title: qsTr("Check for updates"), words: "version update about" },
        { section: "account", title: qsTr("Account"), words: "pro code billing subscription sign out download my data delete account computers" }
    ]
    readonly property var searchResults: {
        const q = searchText.trim().toLowerCase()
        if (q.length === 0)
            return []
        const out = []
        for (const item of searchIndex) {
            if ((item.title + " " + item.words).toLowerCase().includes(q))
                out.push(item)
        }
        for (const pl of installedSettingPlugins) {
            if (pl.name.toLowerCase().includes(q)
                    || (pl.settings || []).some(f => (f.label || "").toLowerCase().includes(q))) {
                const sec = Plugins.settingsSectionFor(pl.type, pl.category)
                out.push({ section: sec, title: pl.name, words: "" })
            }
        }
        return out
    }
    function sectionTitle(id) {
        if (id === "account")
            return qsTr("Account")
        const s = sections.find(s => s.id === id)
        return s ? s.title : id
    }
    function openSearchResult(item) {
        if (item.section === "account") {
            currentTab = 2
        } else if (sections.some(s => s.id === item.section)) {
            currentTab = 0
            currentSection = item.section
        }
        searchText = ""
        searchField.text = ""
    }
    function sectionMatches(section) {
        const q = searchText.trim().toLowerCase()
        if (q.length === 0)
            return true
        if (section.title.toLowerCase().includes(q) || section.info.toLowerCase().includes(q))
            return true
        // Old words find their section (hardware -> Watching), and an
        // add-on matches only its own section, never every section.
        if (searchIndex.some(item => item.section === section.id
                             && (item.title + " " + item.words).toLowerCase().includes(q)))
            return true
        return installedSettingPlugins.some(pl =>
            Plugins.settingsSectionFor(pl.type, pl.category) === section.id
            && (pl.name.toLowerCase().includes(q)
                || (pl.settings || []).some(f => (f.label || "").toLowerCase().includes(q))))
    }
    onOpened: {
        Pro.refreshIfNeeded()
        if (pendingSection.length > 0)
            currentSection = pendingSection
        pageFlickable.contentY = 0
    }
    onCurrentSectionChanged: pageFlickable.contentY = 0

    parent: Overlay.overlay
    anchors.centerIn: parent
    width: Math.min(980, parent ? parent.width - 40 : 980)
    height: Math.min(680, parent ? parent.height - 40 : 680)
    modal: true
    focus: true
    // No "Settings" title: the pill switcher at the top is the heading.
    header: Item { implicitHeight: 0 }
    padding: 0
    topPadding: 0
    clip: true
    Overlay.modal: ModalDim {}
    background: Rectangle { color: Theme.glassVariant ? Qt.rgba(Theme.bg.r, Theme.bg.g, Theme.bg.b, 0.90) : Theme.bg; radius: 12; border.color: Theme.border }

    // Core pages always show. Add-on feature pages show only while
    // that add-on is installed and enabled (#133); search and the left
    // navigation use this same filtered list, so nothing dead remains.
    // Eight job-based sections (#plain-settings). Old page ids map via sectionForPage().
    readonly property var allSections: [
        { id: "languages", icon: "translate", title: qsTr("Languages"), info: qsTr("The language you study, your own language, and translation.") },
        { id: "watching", icon: "play", title: qsTr("Watching"), info: qsTr("Picture size, quality, touchpad, and video sources.") },
        { id: "subtitles", icon: "subtitles", title: qsTr("Subtitles"), info: qsTr("How subtitles look, repeat and line up with the video.") },
        { id: "words", icon: "article", title: qsTr("Words"), info: qsTr("Meanings, pronunciation, and word help.") },
        { id: "practice", icon: "puzzle", title: qsTr("Practice"), info: qsTr("Word games and the AI tutor.") },
        { id: "backup", icon: "download", title: qsTr("Backup"), info: qsTr("Keep your saved words safe.") },
        { id: "look", icon: "layout", title: qsTr("Look"), info: qsTr("Light, dark, follow your desktop, or a theme add-on.") },
        { id: "help", icon: "check", title: qsTr("Help & about"), info: qsTr("Guide, version, updates and links.") }
    ]
    readonly property bool showOtherSection: installedEnabledPlugins.some(pl =>
        Plugins.settingsSectionFor(pl.type, pl.category) === "other")
    readonly property var sections: allSections
        .concat(showOtherSection ? [{ id: "other", icon: "puzzle", title: qsTr("Other add-ons"),
                                     info: qsTr("Add-ons that do not fit the sections above.") }] : [])
    // Tests and legacy callers still read pages; mirror section ids.
    readonly property var pages: sections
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
                        model: [{ name: qsTr("Settings"), tab: 0 },
                                { name: qsTr("Add-ons"), tab: 1 },
                                { name: qsTr("Account"), tab: 2 }]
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
            // Scrolls on its own: its full height must never push the page
            // under the bar with Close in a small window.
            Flickable {
                Layout.preferredWidth: Theme.navWidth
                Layout.fillHeight: true
                Layout.leftMargin: Theme.spaceM
                clip: true
                boundsBehavior: Flickable.StopAtBounds
                contentHeight: navColumn.implicitHeight
                ColumnLayout {
                    id: navColumn
                    width: parent.width
                    spacing: 2
                    // Room to scroll the last section fully above the bar.
                    TextField {
                        id: searchField
                        objectName: "settingsSearchField"
                        Layout.fillWidth: true
                        Layout.bottomMargin: Theme.spaceS
                        implicitHeight: Theme.controlHeight
                        placeholderText: qsTr("Search settings…")
                        placeholderTextColor: Theme.muted
                        color: Theme.text
                        font.pixelSize: Theme.fontBody
                        leftPadding: Theme.spaceM
                        rightPadding: Theme.spaceM
                        topPadding: 0
                        bottomPadding: 0
                        verticalAlignment: TextInput.AlignVCenter
                        onTextChanged: dialog.searchText = text
                        background: Rectangle { color: Theme.glass; radius: Theme.controlRadius }
                    }
                    Repeater {
                        model: dialog.sections
                        delegate: AbstractButton {
                            id: navItem
                            objectName: "settingsNav-" + modelData.id
                            required property var modelData
                            Layout.fillWidth: true
                            implicitHeight: Theme.controlHeight
                            visible: dialog.sectionMatches(modelData)
                            focusPolicy: Qt.NoFocus
                            onClicked: dialog.currentSection = modelData.id
                            background: Rectangle {
                                radius: Theme.controlRadius
                                color: dialog.currentSection === navItem.modelData.id ? Theme.glassStrong
                                       : navItem.hovered ? Theme.glass : "transparent"
                            }
                            contentItem: RowLayout {
                                anchors.fill: parent
                                anchors.leftMargin: Theme.spaceM
                                anchors.rightMargin: Theme.spaceM
                                spacing: Theme.spaceM
                                Icon { name: navItem.modelData.icon; size: 18; color: Theme.text }
                                Label {
                                    Layout.fillWidth: true
                                    text: navItem.modelData.title
                                    color: Theme.text
                                    font.pixelSize: Theme.fontBody
                                    font.bold: dialog.currentSection === navItem.modelData.id
                                    elide: Text.ElideRight
                                }
                            }
                            HoverHandler { cursorShape: Qt.PointingHandCursor }
                        }
                    }
                    Item { Layout.preferredHeight: Theme.spaceM }
                }
            }
            Flickable {
                id: pageFlickable
                Layout.fillWidth: true
                Layout.fillHeight: true
                clip: true
                boundsBehavior: Flickable.StopAtBounds
                contentWidth: width
                contentHeight: pageBody.implicitHeight + Theme.spaceXl
                ColumnLayout {
                    id: pageBody
                    x: Theme.spaceXl
                    width: pageFlickable.width - 2 * Theme.spaceXl
                    spacing: Theme.spaceXl
                    readonly property var section: dialog.sections.find(s => s.id === dialog.currentSection) || dialog.sections[0]
                    readonly property bool searching: dialog.searchText.trim().length > 0
                    ColumnLayout {
                        visible: pageBody.searching
                        Layout.fillWidth: true
                        spacing: Theme.spaceS
                        Label {
                            text: dialog.searchResults.length > 0 ? qsTr("Search results") : qsTr("Nothing found")
                            color: Theme.text
                            font.pixelSize: Theme.fontTitle
                            font.bold: true
                        }
                        Repeater {
                            model: dialog.searchResults
                            delegate: AbstractButton {
                                id: resultItem
                                required property var modelData
                                objectName: "settingsSearchResult-" + modelData.section
                                Layout.fillWidth: true
                                implicitHeight: Theme.rowHeight
                                focusPolicy: Qt.NoFocus
                                onClicked: dialog.openSearchResult(modelData)
                                background: Rectangle {
                                    radius: Theme.controlRadius
                                    color: resultItem.hovered ? Theme.glass : "transparent"
                                }
                                contentItem: ColumnLayout {
                                    anchors.fill: parent
                                    anchors.leftMargin: Theme.spaceM
                                    anchors.rightMargin: Theme.spaceM
                                    spacing: 2
                                    Label {
                                        Layout.fillWidth: true
                                        text: resultItem.modelData.title
                                        color: Theme.text
                                        font.pixelSize: Theme.fontBody
                                        elide: Text.ElideRight
                                    }
                                    Label {
                                        Layout.fillWidth: true
                                        text: dialog.sectionTitle(resultItem.modelData.section)
                                        color: Theme.muted
                                        font.pixelSize: Theme.fontHint
                                        elide: Text.ElideRight
                                    }
                                }
                                HoverHandler { cursorShape: Qt.PointingHandCursor }
                            }
                        }
                    }
                    ColumnLayout {
                        visible: !pageBody.searching
                        spacing: Theme.spaceXs
                        Layout.fillWidth: true
                        Label {
                            objectName: "settingsSection-" + pageBody.section.id
                            text: pageBody.section.title
                            color: Theme.text
                            font.pixelSize: Theme.fontTitle
                            font.bold: true
                        }
                        Label {
                            Layout.fillWidth: true
                            wrapMode: Text.Wrap
                            text: pageBody.section.info
                            color: Theme.muted
                            font.pixelSize: Theme.fontHint
                        }
                    }
                    Loader {
                        id: sectionLoader
                        visible: !pageBody.searching
                        Layout.fillWidth: true
                        property var host: dialog
                        sourceComponent: {
                            switch (dialog.currentSection) {
                            case "languages": return languagesSectionComp
                            case "watching": return watchingSectionComp
                            case "subtitles": return subtitlesSectionComp
                            case "words": return wordsSectionComp
                            case "practice": return practiceSectionComp
                            case "backup": return backupComp
                            case "look": return appearanceComp
                            case "help": return aboutComp
                            case "other": return otherSectionComp
                            default: return languagesSectionComp
                            }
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
                    SettingsInfo { help: qsTr("Extra features, one tap to install.") }
                    Item { Layout.fillWidth: true }
                }
                SettingsAddonsPage { host: dialog; Layout.fillWidth: true; Layout.leftMargin: Theme.spaceXl; Layout.rightMargin: Theme.spaceXl; Layout.topMargin: Theme.spaceL; Layout.bottomMargin: Theme.spaceXl }
            }
        }
        ScrollView {
            id: proScroll
            clip: true
            contentWidth: availableWidth
            ScrollBar.horizontal.policy: ScrollBar.AlwaysOff
            ColumnLayout {
                width: proScroll.availableWidth
                spacing: 14
                SettingsAccountPage { host: dialog; Layout.fillWidth: true; Layout.leftMargin: Theme.spaceXl; Layout.rightMargin: Theme.spaceXl; Layout.topMargin: Theme.spaceL; Layout.bottomMargin: Theme.spaceXl }
            }
        }
        }
        // Every live message in Settings is shown here, beside Close, so
        // it stays on screen whatever page or scroll position is open.
        // The bar keeps its height with or without one.
        Item {
            objectName: "settingsBottomBar"
            Layout.fillWidth: true
            Layout.preferredHeight: 60
            Layout.minimumHeight: 60
            Rectangle { width: parent.width; height: 1; color: Theme.glass }
            StatusLine {
                id: statusLine
                objectName: "settingsStatusLine"
                anchors.left: parent.left
                anchors.right: closeButton.left
                anchors.leftMargin: 24
                anchors.rightMargin: 16
                anchors.verticalCenter: parent.verticalCenter
                entries: dialog.statusEntries
            }
            AppButton {
                id: closeButton
                objectName: "settingsCloseButton"
                anchors.right: parent.right
                anchors.rightMargin: 24
                anchors.verticalCenter: parent.verticalCenter
                text: qsTr("Close")
                onClicked: dialog.close()
            }
        }
    }
    Component { id: languagesSectionComp; SettingsLanguagesPage { host: dialog } }
    Component { id: watchingSectionComp; SettingsWatchingPage { host: dialog } }
    Component { id: subtitlesSectionComp; SettingsSubtitlesPage { host: dialog } }
    Component { id: wordsSectionComp; SettingsWordsPage { host: dialog } }
    Component { id: practiceSectionComp; SettingsPracticePage { host: dialog } }
    Component { id: appearanceComp; SettingsLookPage { host: dialog } }
    Component { id: backupComp; SettingsBackupPage { host: dialog } }
    Component { id: aboutComp; SettingsHelpPage { host: dialog } }
    Component { id: otherSectionComp; SettingsOtherPage { host: dialog } }


    // Generic add-on settings (issue #132) render in the section for
    // the add-on's job (AddonSettings/AddonCatalogue/VoiceLanguages).
    // The Account page, beside Add-ons. Nothing about Pro lives in
    // general Settings. It is drawn as a membership card the user
    // owns: their name, what is theirs, until when, and their
    // computers — not a settings form. States: signed out, signed
    // in without Pro (Free), Pro active, Pro expired, and the
    // 3-computer limit. Clean liquid glass, monochrome, plain words.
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
        title: qsTr("Load words from a backup file")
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

    Dialog {
        id: proCancelDialog
        objectName: "proCancelDialog"
        parent: Overlay.overlay
        anchors.centerIn: parent
        modal: true
        title: qsTr("Cancel Pro?")
        width: 440
        standardButtons: Dialog.NoButton
        Overlay.modal: ModalDim {}
        background: Rectangle { color: Theme.bg; radius: 18; border.color: Theme.border }
        ColumnLayout {
            spacing: 16
            Label {
                Layout.preferredWidth: 380
                wrapMode: Text.Wrap
                color: Theme.text
                text: Pro.subscriptionPeriodEndText.length > 0
                      ? qsTr("Pro stays on until %1, then stops. You will not be charged again. Your saved words and history stay safe, and you can keep Pro any time before then.").arg(Pro.subscriptionPeriodEndText)
                      : qsTr("Pro stays on until the end of the paid period, then stops. You will not be charged again. Your saved words and history stay safe, and you can keep Pro any time before then.")
            }
            RowLayout {
                Layout.fillWidth: true
                spacing: 10
                Item { Layout.fillWidth: true }
                AppButton {
                    objectName: "proCancelKeepButton"
                    strong: true
                    text: qsTr("Keep Pro")
                    onClicked: proCancelDialog.close()
                }
                AppButton {
                    objectName: "proCancelConfirmButton"
                    text: qsTr("Cancel Pro")
                    enabled: !Pro.busy
                    onClicked: { proCancelDialog.close(); Pro.cancelSubscription() }
                }
            }
        }
    }

    FileDialog {
        id: proExportDialog
        objectName: "proExportDialog"
        title: qsTr("Save your account data")
        fileMode: FileDialog.SaveFile
        defaultSuffix: "json"
        nameFilters: [qsTr("Account data (*.json)")]
        onAccepted: Pro.exportAccountData(selectedFile)
    }

    Dialog {
        id: proDeleteDialog
        objectName: "proDeleteDialog"
        parent: Overlay.overlay
        anchors.centerIn: parent
        modal: true
        title: qsTr("Delete your account?")
        width: 440
        standardButtons: Dialog.NoButton
        Overlay.modal: ModalDim {}
        background: Rectangle { color: Theme.bg; radius: 18; border.color: Theme.border }
        ColumnLayout {
            spacing: 12
            Label {
                Layout.preferredWidth: 380
                wrapMode: Text.Wrap
                color: Theme.text
                text: qsTr("This deletes your LangPlayer account and Pro from our server. It cannot be undone. Words, history and settings in the app stay on this computer.")
            }
            Label {
                Layout.preferredWidth: 380
                wrapMode: Text.Wrap
                color: Theme.text
                visible: Pro.subscriptionBlocksDelete
                text: qsTr("First cancel your subscription above, so you are not charged again. You can delete right after cancelling; Pro stays on until the end of the paid period.")
            }
            Label {
                Layout.preferredWidth: 380
                wrapMode: Text.Wrap
                color: Theme.text
                text: qsTr("Type your email (%1) to confirm.").arg(Pro.email)
            }
            TextField {
                id: proDeleteEmailField
                objectName: "proDeleteEmailField"
                Layout.fillWidth: true
                implicitHeight: 44
                leftPadding: 16
                color: Theme.text
                enabled: !Pro.busy
                background: Rectangle {
                    radius: 22
                    color: proDeleteEmailField.activeFocus ? Theme.glassStrong : Theme.glass
                }
            }
            RowLayout {
                Layout.fillWidth: true
                spacing: 10
                Item { Layout.fillWidth: true }
                AppButton {
                    objectName: "proDeleteKeepButton"
                    strong: true
                    text: qsTr("Keep my account")
                    onClicked: proDeleteDialog.close()
                }
                AppButton {
                    objectName: "proDeleteConfirmButton"
                    text: qsTr("Delete account")
                    enabled: !Pro.busy && !Pro.subscriptionBlocksDelete
                             && proDeleteEmailField.text.trim().toLowerCase() === Pro.email.toLowerCase()
                             && Pro.email.length > 0
                    onClicked: {
                        const email = proDeleteEmailField.text
                        proDeleteDialog.close()
                        proDeleteEmailField.text = ""
                        Pro.deleteAccount(email)
                    }
                }
            }
        }
    }
}
