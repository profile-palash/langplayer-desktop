import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
import QtQuick.Dialogs
import LangPlayer

SettingsPageColumn {
    id: pluginsPage
    objectName: "addonsPage"
    property var host
    property string query: ""
    property string typeFilter: ""
    // Install click while the licence has not landed here yet
    // (just paid, subscription active, entitlement not refreshed):
    // refresh first, in place, then decide. Never jump to the Pro
    // tab before that re-check.
    property var pendingInstallEntry: null
    property bool installRefreshPending: false
    function doInstall(entry) {
        if (entry.kind === "dictionary")
            DictionaryPacks.installPack(entry.id)
        else
            Plugins.installFromRegistry(entry.key)
    }
    function requestInstall(entry) {
        if (Pro.active) {
            doInstall(entry)
            return
        }
        if (Pro.signedIn) {
            pendingInstallEntry = entry
            installRefreshPending = true
            Pro.refresh()
            return
        }
        // Signed out / truly Free: plain locked status, then Pro.
        doInstall(entry)
        if (host)
            host.currentTab = 2
    }
    Connections {
        target: Pro
        function onRefreshFinished() {
            if (!pluginsPage.installRefreshPending)
                return
            pluginsPage.installRefreshPending = false
            const entry = pluginsPage.pendingInstallEntry
            pluginsPage.pendingInstallEntry = null
            if (!entry)
                return
            if (Pro.active) {
                pluginsPage.doInstall(entry)
            } else if (Pro.deviceLimitReached) {
                // Pro page lists the computers to remove.
                if (pluginsPage.host)
                    pluginsPage.host.currentTab = 2
            } else {
                // Still no Pro: plain locked status, then Pro page.
                pluginsPage.doInstall(entry)
                if (pluginsPage.host)
                    pluginsPage.host.currentTab = 2
            }
        }
    }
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
        const kind = (e.type || e.kind || "").toLowerCase()
        return Plugins.addonCatalogGroup(kind, e.category || "")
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
    readonly property var groupOrder: [qsTr("Videos & podcasts"), qsTr("Subtitles"), qsTr("Translation"),
                                      qsTr("Words & voices"), qsTr("Practice"), qsTr("Look"),
                                      qsTr("Backup"), qsTr("Other")]
    readonly property var groups: {
        const out = []
        const present = []
        for (const e of Plugins.registry) {
            const g = groupOf(e)
            if (!present.includes(g)) present.push(g)
        }
        const order = groupOrder.filter(g => present.includes(g))
            .concat(present.filter(g => !groupOrder.includes(g)))
        for (const g of order) {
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
    spacing: Theme.spaceM
    SettingsHint { text: Pro.active ? qsTr("Extra features you can add with Pro. Install, update, remove, and on/off live here; add-on settings are in the matching Settings section.")
                             : qsTr("The player, subtitles you add yourself, saved words and history are free. Every add-on below is part of LangPlayer Pro.") }
    RowLayout {
        Layout.fillWidth: true
        visible: !Pro.active
        spacing: 10
        Label {
            Layout.fillWidth: true
            wrapMode: Text.Wrap
            color: Theme.text
            font.bold: true
            text: Pro.expired ? qsTr("Pro has ended, so add-ons are paused. Your saved words and history are safe.")
                              : qsTr("Add-ons are locked with Pro — %1/month or %2/year.").arg(Pro.monthlyPriceText).arg(Pro.yearlyPriceText)
        }
        AppButton {
            text: Pro.expired ? qsTr("Renew Pro") : qsTr("See Pro")
            focusPolicy: Qt.NoFocus
            onClicked: if (pluginsPage.host) pluginsPage.host.currentTab = 2
        }
    }
    RowLayout {
        Layout.fillWidth: true
        spacing: 10
        AppTextField {
            objectName: "addonSearchField"
            Layout.fillWidth: true
            hint: qsTr("Search add-ons…")
            onTextChanged: pluginsPage.query = text
        }
        AppButton {
            text: qsTr("Refresh")
            onClicked: Plugins.refreshRegistry()
        }
    }
    // Filter chips: one line, 32 high, scrolls sideways when small.
    Flickable {
        Layout.fillWidth: true
        Layout.preferredHeight: 32
        contentWidth: chipRow.implicitWidth
        contentHeight: 32
        clip: true
        boundsBehavior: Flickable.StopAtBounds
        flickableDirection: Flickable.HorizontalFlick
        Row {
            id: chipRow
            spacing: Theme.spaceS
            Repeater {
                model: [qsTr("All")].concat(pluginsPage.typeFilters)
                delegate: AppButton {
                    required property var modelData
                    objectName: "addonTypeFilter_" + modelData
                    implicitHeight: 32
                    leftPadding: Theme.spaceM
                    rightPadding: Theme.spaceM
                    text: modelData
                    checked: (modelData === qsTr("All") && pluginsPage.typeFilter.length === 0)
                             || pluginsPage.typeFilter === modelData
                    font.bold: checked
                    onClicked: pluginsPage.typeFilter = modelData === qsTr("All") ? "" : modelData
                }
            }
        }
    }
    Connections {
        target: pluginsPage.host
        function onAddonsGroupChanged() {
            if (pluginsPage.host && pluginsPage.host.addonsGroup.length > 0)
                pluginsPage.typeFilter = pluginsPage.host.addonsGroup
        }
    }
    Component.onCompleted: {
        Plugins.refreshRegistry()
        if (pluginsPage.host && pluginsPage.host.addonsGroup.length > 0)
            pluginsPage.typeFilter = pluginsPage.host.addonsGroup
    }
    SettingsHint { visible: Plugins.registryLoaded && pluginsPage.groups.length === 0; text: qsTr("No add-ons match your search and type filter.") }
    Repeater { model: pluginsPage.groups; delegate: SettingsGroup { required property var modelData; title: modelData.title
        Repeater { model: modelData.items; delegate: ColumnLayout {
            id: addonRow
            required property var modelData
            property bool detailsOpen: false
            Layout.fillWidth: true
            spacing: 0
            readonly property var plugin: pluginsPage.installedPlugin(modelData)
            readonly property var pack: modelData.kind === "dictionary" ? pluginsPage.installedPack(modelData) : null
            readonly property bool isInstalled: plugin !== null || pack !== null
            readonly property string version: plugin ? plugin.version : (pack ? pack.version : (modelData.version || ""))
            SettingsRow {
                label: addonRow.modelData.name
                hint: addonRow.modelData.help || ""
                Label {
                    visible: addonRow.isInstalled && !Pro.active
                    text: qsTr("Paused")
                    color: Theme.muted
                    font.pixelSize: Theme.fontHint
                }
                AppSwitch {
                    visible: addonRow.isInstalled && Pro.active
                    checked: addonRow.plugin ? addonRow.plugin.enabled
                             : (addonRow.pack ? addonRow.pack.enabled : false)
                    onToggled: {
                        if (addonRow.plugin) Plugins.setEnabled(addonRow.plugin.id, checked)
                        else if (addonRow.pack) DictionaryPacks.setEnabled(addonRow.pack.id, checked)
                    }
                }
                // One Add button for everyone. With Pro it installs in
                // place. Signed in without a verified licence yet it
                // refreshes entitlement first and only then decides.
                AppButton {
                    objectName: "addonInstallButton"
                    visible: !addonRow.isInstalled
                    strong: true
                    text: qsTr("Add")
                    enabled: !Plugins.busy && !DictionaryPacks.busy && !Pro.busy
                             && !pluginsPage.installRefreshPending
                             && (!Pro.active || addonRow.modelData.compatible !== false)
                    onClicked: pluginsPage.requestInstall(addonRow.modelData)
                }
                AppButton {
                    visible: addonRow.isInstalled && Pro.active && (addonRow.plugin ? addonRow.plugin.canUpdate !== false : addonRow.pack.canUpdate)
                    text: qsTr("Update")
                    enabled: !Plugins.busy && !DictionaryPacks.busy
                    onClicked: addonRow.pack ? DictionaryPacks.checkUpdate(addonRow.pack.id)
                                              : Plugins.checkUpdate(addonRow.plugin.id)
                }
                AppButton {
                    objectName: "addonDetailsButton"
                    text: qsTr("Details")
                    checked: addonRow.detailsOpen
                    onClicked: addonRow.detailsOpen = !addonRow.detailsOpen
                }
            }
            ColumnLayout {
                visible: addonRow.detailsOpen
                Layout.fillWidth: true
                Layout.leftMargin: Theme.spaceL
                Layout.rightMargin: Theme.spaceL
                Layout.bottomMargin: Theme.spaceS
                spacing: 2
                SettingsHint {
                    text: qsTr("Version %1").arg(addonRow.version || qsTr("unknown"))
                          + qsTr(" · by %1").arg(addonRow.modelData.author || (addonRow.plugin ? addonRow.plugin.author : "") || qsTr("unknown"))
                }
                SettingsHint {
                    visible: addonRow.plugin !== null
                    text: addonRow.plugin ? qsTr("What it can do: %1").arg(addonRow.plugin.permissions || qsTr("nothing special")) : ""
                }
                SettingsHint { visible: addonRow.modelData.compatible === false; text: qsTr("Needs a newer LangPlayer (%1).").arg(addonRow.modelData.minAppVersion) }
                AppButton {
                    visible: addonRow.isInstalled
                    text: qsTr("Remove")
                    enabled: !Plugins.busy && !DictionaryPacks.busy
                    onClicked: addonRow.pack ? DictionaryPacks.removePack(addonRow.pack.id)
                                              : Plugins.removePlugin(addonRow.plugin.id)
                }
            }
        } }
    } }
    // Plugins installed from a file that are not in the registry list.
    SettingsSectionTitle { visible: pluginsPage.otherPlugins.length > 0; text: qsTr("Installed") }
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
                Label {
                    visible: !Pro.active
                    text: qsTr("Paused")
                    color: Theme.muted
                    font.pixelSize: 12
                }
                Switch {
                    visible: Pro.active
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
                    visible: false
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
            SettingsHint {
                text: qsTr("By %1 · for %2 · permissions: %3")
                    .arg(pluginRow.modelData.author || qsTr("unknown"))
                    .arg(pluginRow.pluginFor)
                    .arg(pluginRow.modelData.permissions || qsTr("none"))
            }
            SettingsHint {
                visible: pluginRow.modelData.policyBlocked === true
                text: qsTr("This add-on was not installed through LangPlayer, so it cannot run. Remove it, then install it from the list above.")
            }
        }
    }
}
