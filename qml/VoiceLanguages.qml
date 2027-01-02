import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
import QtQuick.Dialogs
import LangPlayer

ColumnLayout {
    id: voiceLanguages
    property var plugin: null
    required property bool active
    // Settings > Words shows the list for the voice chosen in the Voice box.
    // The add-on list keeps showing that add-on's own voices.
    property bool followSelection: false
    property bool systemVoice: false
    property var systemVoices: []
    spacing: 8
    readonly property bool selectedIsSystem: {
        const chosen = Settings.speechProvider
        if (!chosen || chosen === "system" || !Pro.active)
            return true
        const chosenPlugin = Plugins.plugins.find(pl => pl.id === chosen && pl.type === "voice" && pl.enabled)
        return !chosenPlugin
    }
    readonly property bool pluginVoices: plugin !== null && plugin !== undefined && plugin.enabled
             && (plugin.capabilities || []).includes("downloadableVoices")
    visible: systemVoice
             ? (!followSelection || selectedIsSystem)
             : (pluginVoices && (!followSelection || (!selectedIsSystem && Settings.speechProvider === plugin.id)))
    readonly property var state: plugin ? (Plugins.voiceStates[plugin.id] || {}) : ({})
    readonly property var rows: systemVoice
             ? (systemVoices || [])
             : (plugin ? (Plugins.voiceCatalogues[plugin.id] || []) : [])
    readonly property bool compactWindow: Window.window ? Window.window.height < 650 : false
    readonly property var filteredRows: {
        const q = voiceSearch.text.trim().toLowerCase()
        if (q.length === 0)
            return voiceLanguages.rows
        return voiceLanguages.rows.filter(row => (String(row.name || "") + " " + String(row.locale || "")).toLowerCase().includes(q))
    }
    function refreshIfActive() {
        if (!systemVoice && plugin && active && visible)
            Plugins.refreshVoiceLanguages(plugin.id)
    }
    Component.onCompleted: refreshIfActive()
    onActiveChanged: refreshIfActive()
    onVisibleChanged: refreshIfActive()
    SettingsHint {
        visible: !voiceLanguages.systemVoice
        text: qsTr("Download a voice for each language you want %1 to speak. A voice is only downloaded when you tap Download here.").arg(voiceLanguages.plugin ? voiceLanguages.plugin.name : "")
    }
    SettingsHint {
        visible: voiceLanguages.systemVoice && voiceLanguages.rows.length > 0
        text: qsTr("Voices installed on this computer.")
    }
    Button {
        visible: !voiceLanguages.systemVoice
        Layout.alignment: Qt.AlignRight
        text: qsTr("Refresh")
        flat: true
        focusPolicy: Qt.NoFocus
        objectName: "voiceRefresh_" + (voiceLanguages.plugin ? voiceLanguages.plugin.id : "")
        enabled: voiceLanguages.state.busy !== true
        onClicked: Plugins.refreshVoiceLanguages(voiceLanguages.plugin.id)
    }
    AppTextField {
        id: voiceSearch
        Layout.fillWidth: true
        implicitHeight: 48
        hint: qsTr("Search languages")
    }
    Label {
        Layout.fillWidth: true
        visible: voiceLanguages.state.busy !== true && voiceLanguages.rows.length === 0
        wrapMode: Text.Wrap
        color: Theme.muted
        text: voiceLanguages.systemVoice
              ? qsTr("No built-in voices were found on this computer.")
              : qsTr("No language voices were reported by this add-on yet. Tap Refresh to check again.")
    }
    Label {
        Layout.fillWidth: true
        visible: voiceLanguages.rows.length > 0 && voiceLanguages.filteredRows.length === 0
        wrapMode: Text.Wrap
        color: Theme.muted
        text: qsTr("No languages match this search.")
    }
    ListView {
        id: voiceList
        Layout.fillWidth: true
        visible: voiceLanguages.filteredRows.length > 0
        readonly property real targetHeight: voiceLanguages.compactWindow ? 190 : 280
        property real snappedHeight: targetHeight
        Layout.preferredHeight: snappedHeight
        clip: true
        snapMode: ListView.SnapToItem
        spacing: 4
        model: voiceLanguages.filteredRows
        boundsBehavior: Flickable.StopAtBounds

        function visibleLimitHeight() {
            const sceneTop = mapToItem(null, 0, 0).y
            let sceneBottom = mapToItem(null, 0, targetHeight).y
            let p = parent
            while (p) {
                if (p.clip) {
                    const pb = p.mapToItem(null, 0, p.height).y
                    if (pb < sceneBottom)
                        sceneBottom = pb
                }
                p = p.parent
            }
            if (sceneBottom <= sceneTop + 1)
                return targetHeight
            return sceneBottom - sceneTop
        }

        function snapToRows() {
            const top = contentY
            const room = Math.min(targetHeight, visibleLimitHeight())
            const limit = top + room
            let end = -1
            const kids = contentItem.children
            for (let i = 0; i < kids.length; ++i) {
                const row = kids[i]
                if (!row || row.height < 20 || row.width < 20)
                    continue
                const bottom = row.y + row.height
                if (row.y + 0.5 < top)
                    continue
                if (bottom <= limit + 0.5 && bottom > end)
                    end = bottom
            }
            let next = room
            if (contentHeight > 0 && contentHeight <= room + 0.5)
                next = contentHeight
            else if (end > top)
                next = end - top
            else if (room + 0.5 < targetHeight)
                next = 0
            if (Math.abs(snappedHeight - next) > 0.5)
                snappedHeight = next
        }

        onContentYChanged: Qt.callLater(snapToRows)
        onContentHeightChanged: Qt.callLater(snapToRows)
        onTargetHeightChanged: Qt.callLater(snapToRows)
        onCountChanged: Qt.callLater(snapToRows)
        onYChanged: Qt.callLater(snapToRows)
        onHeightChanged: Qt.callLater(snapToRows)

        property var watchedScrollers: []
        function watchScrollParents() {
            let p = parent
            while (p) {
                if (p.contentYChanged && watchedScrollers.indexOf(p) < 0) {
                    p.contentYChanged.connect(snapSoon)
                    watchedScrollers.push(p)
                }
                p = p.parent
            }
        }
        function snapSoon() { Qt.callLater(snapToRows) }
        Component.onCompleted: { watchScrollParents(); Qt.callLater(snapToRows) }

        ScrollBar.vertical: SlimScrollBar {
            interactive: true
            visible: size < 1
            width: 6
        }
        delegate: Rectangle {
            id: voiceRow
            required property var modelData
            width: Math.max(0, voiceList.width - 12)
            height: Math.max(56, Math.ceil(rowContent.implicitHeight + 16))
            implicitHeight: Math.max(56, Math.ceil(rowContent.implicitHeight + 16))
            radius: 8
            color: "transparent"

            RowLayout {
                id: rowContent
                anchors.left: parent.left
                anchors.right: parent.right
                anchors.leftMargin: 10
                anchors.rightMargin: 8
                anchors.verticalCenter: parent.verticalCenter
                spacing: 12

                ColumnLayout {
                    Layout.fillWidth: true
                    Layout.minimumWidth: 0
                    Layout.alignment: Qt.AlignVCenter
                    spacing: 3
                    Label {
                        Layout.fillWidth: true
                        Layout.minimumWidth: 0
                        text: voiceRow.modelData.name
                        color: Theme.text
                        wrapMode: Text.WrapAtWordBoundaryOrAnywhere
                    }
                    Label {
                        Layout.fillWidth: true
                        Layout.minimumWidth: 0
                        wrapMode: Text.WrapAtWordBoundaryOrAnywhere
                        color: Theme.muted
                        font.pixelSize: 12
                        text: voiceLanguages.systemVoice
                              ? String(voiceRow.modelData.locale || "")
                              : ((voiceRow.modelData.sizeBytes > 0
                                   ? qsTr("%1 MB · ").arg((voiceRow.modelData.sizeBytes / 1048576).toFixed(1))
                                   : "")
                              + (voiceRow.modelData.downloaded ? qsTr("Downloaded")
                                                               : qsTr("Not downloaded")))
                    }
                }
                Button {
                    topInset: 0; bottomInset: 0
                    topPadding: 6; bottomPadding: 6
                    leftPadding: 12; rightPadding: 12
                    Layout.alignment: Qt.AlignVCenter
                    Layout.preferredHeight: Theme.controlHeight
                    text: qsTr("Download")
                    objectName: "voiceDownload_" + voiceRow.modelData.pluginId + "_" + voiceRow.modelData.code
                    focusPolicy: Qt.NoFocus
                    visible: !voiceLanguages.systemVoice && !voiceRow.modelData.downloaded
                    enabled: voiceLanguages.state.busy !== true
                    onClicked: Plugins.downloadVoice(voiceRow.modelData.code, voiceLanguages.plugin.id)
                }
                Button {
                    topInset: 0; bottomInset: 0
                    topPadding: 6; bottomPadding: 6
                    leftPadding: 8; rightPadding: 8
                    Layout.alignment: Qt.AlignVCenter
                    Layout.preferredHeight: Theme.controlHeight
                    text: qsTr("Remove")
                    flat: true
                    objectName: "voiceRemove_" + voiceRow.modelData.pluginId + "_" + voiceRow.modelData.code
                    focusPolicy: Qt.NoFocus
                    visible: !voiceLanguages.systemVoice && voiceRow.modelData.downloaded
                    enabled: voiceLanguages.state.busy !== true
                    onClicked: Plugins.removeVoice(voiceRow.modelData.code, voiceLanguages.plugin.id)
                }
            }
            Rectangle {
                anchors.left: parent.left
                anchors.right: parent.right
                anchors.bottom: parent.bottom
                anchors.leftMargin: 10
                anchors.rightMargin: 10
                height: 1
                color: Theme.glass
            }
        }
    }
}
