pragma ComponentBehavior: Bound
import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
import LangPlayer

Popup {
    id: overlay

    readonly property var groups: [
        { title: qsTr("Playback"), keys: [
            ["Space / K", qsTr("Play / pause")],
            ["← / →", qsTr("Back / forward 5 s")],
            ["↓ / ↑", qsTr("Back / forward 1 min")],
            [", / .", qsTr("Frame back / forward")],
            ["[ / ]", qsTr("Slower / faster")],
            ["Backspace", qsTr("Normal speed")],
            ["9 / 0", qsTr("Volume down / up")],
            ["M", qsTr("Mute")],
            ["F", qsTr("Fullscreen")],
            ["#", qsTr("Next audio track")]
        ] },
        { title: qsTr("Study"), keys: [
            ["A", qsTr("Previous subtitle")],
            ["S", qsTr("Repeat subtitle")],
            ["D", qsTr("Next subtitle")],
            ["Q", qsTr("Auto repeat subtitle")],
            ...(Plugins.translationAvailable ? [["T", qsTr("Show translation")]] : []),
            ["J", qsTr("Next subtitle track")],
            ["V", qsTr("Show / hide subtitles")],
            ["Z / X", qsTr("Subtitles earlier / later")],
            ["L", qsTr("Next layout")],
            [qsTr("Click a word"), qsTr("Dictionary, docked above the subtitle")],
            ["G", qsTr("Save word (dictionary open)")]
        ] },
        { title: qsTr("Touchpad"), keys: [
            [qsTr("Tap"), qsTr("Play / pause")],
            [qsTr("Double tap"), qsTr("Fullscreen / exit")],
            [qsTr("Two-finger tap"), qsTr("Repeat subtitle")],
            [qsTr("Swipe / mouse drag ← / →"), qsTr("Next / previous subtitle")],
            [qsTr("Scroll ↑ / ↓"), qsTr("Volume up / down")],
            [qsTr("Scroll ← / →"), qsTr("Back / forward 5 s")],
            [qsTr("Pinch out / in"), qsTr("Fullscreen / exit")]
        ] },
        { title: qsTr("App"), keys: [
            ["Ctrl+O", qsTr("Open file")],
            ["Ctrl+W", qsTr("Close video")],
            ["Ctrl+,", qsTr("Settings")],
            ["H", qsTr("Watch history")],
            ["? / F1", qsTr("This list")],
            ["Ctrl+Q", qsTr("Quit")]
        ] }
    ].concat(windowPluginShortcuts.length ? [{
        title: qsTr("Add-ons"),
        keys: windowPluginShortcuts.map(item => [item.key, item.label])
    }] : [])
    readonly property var windowPluginShortcuts: {
        const builtIn = {
            "space": true, "k": true, "left": true, "right": true, "up": true, "down": true,
            ",": true, ".": true, "a": true, "s": true, "d": true, "q": true, "j": true,
            "#": true, "shift+j": true, "v": true, "t": true, "z": true, "x": true,
            "[": true, "]": true, "backspace": true, "m": true, "9": true, "0": true,
            "f": true, "l": true, "escape": true, "ctrl+o": true, "ctrl+w": true,
            "ctrl+,": true, "h": true, "?": true, "f1": true, "ctrl+q": true
        }
        const seen = {}
        const out = []
        for (const plugin of Plugins.plugins) {
            if (!plugin.enabled)
                continue
            for (const item of (plugin.shortcuts || [])) {
                const key = String(item.key || "").trim()
                const action = String(item.action || "").trim()
                const norm = key.toLowerCase()
                if (!key || !action || builtIn[norm] || seen[norm])
                    continue
                seen[norm] = true
                out.push({ key: key, label: String(item.label || plugin.name || "") })
            }
        }
        return out
    }

    parent: Overlay.overlay
    anchors.centerIn: parent
    width: Math.min(parent.width >= 1100 ? 1080 : parent.width - 24, parent.width - 24)
    height: Math.min(topPadding + bottomPadding + shortcutTitle.implicitHeight + (compact ? 8 : 16) + shortcutGrid.implicitHeight, parent.height - 16)
    modal: true
    focus: true
    Overlay.modal: ModalDim {}
    readonly property bool compact: parent && parent.height < 640
    padding: compact ? 12 : 24
    closePolicy: Popup.CloseOnEscape | Popup.CloseOnPressOutside

    background: Rectangle {
        radius: Theme.radius
        color: Theme.panel
        border.color: Theme.border
    }

    contentItem: ColumnLayout {
        spacing: overlay.parent && overlay.parent.height < 640 ? 8 : 16
        Label {
            id: shortcutTitle
            text: qsTr("Keyboard shortcuts")
            font.pixelSize: 20
            font.bold: true
        }
        // Scrolls when the list is taller than a small window, so the
        // bottom rows are never cut off.
        Flickable {
            id: shortcutScroll
            Layout.fillWidth: true
            Layout.fillHeight: true
            Layout.minimumHeight: 0
            Layout.preferredHeight: shortcutGrid.implicitHeight
            implicitHeight: shortcutGrid.implicitHeight
            clip: true
            contentWidth: width
            contentHeight: shortcutGrid.implicitHeight
            boundsBehavior: Flickable.StopAtBounds
            flickableDirection: Flickable.VerticalFlick
            interactive: contentHeight > height
            ScrollBar.vertical: ScrollBar { policy: shortcutScroll.contentHeight > shortcutScroll.height + 2 ? ScrollBar.AsNeeded : ScrollBar.AlwaysOff }
        GridLayout {
            id: shortcutGrid
            width: shortcutScroll.width
            columns: overlay.width >= 1000 ? 3 : overlay.width >= 480 ? 2 : 1
            columnSpacing: overlay.width >= 1000 ? 24 : 16
            rowSpacing: overlay.parent && overlay.parent.height < 640 ? 8 : 16
            Repeater {
                model: overlay.groups
                delegate: ColumnLayout {
                    id: group
                    required property var modelData
                    Layout.alignment: Qt.AlignTop
                    Layout.fillWidth: true
                    spacing: overlay.compact ? 2 : 6
                    Label {
                        text: group.modelData.title
                        color: Theme.cyan
                        font.bold: true
                    }
                    Repeater {
                        model: group.modelData.keys
                        delegate: RowLayout {
                            id: row
                            required property var modelData
                            spacing: 10
                            Rectangle {
                                implicitWidth: Math.max(88, keyLabel.implicitWidth + 12)
                                implicitHeight: keyLabel.implicitHeight + (overlay.compact ? 2 : 6)
                                radius: 4
                                color: Theme.raised
                                border.color: Theme.border
                                Label {
                                    id: keyLabel
                                    anchors.centerIn: parent
                                    text: row.modelData[0]
                                    font.family: Theme.mono
                                    font.pixelSize: 12
                                }
                            }
                            Label {
                                Layout.fillWidth: true
                                Layout.minimumWidth: 0
                                text: row.modelData[1]
                                color: Theme.text
                                font.pixelSize: 13
                                wrapMode: Text.Wrap
                            }
                        }
                    }
                }
            }
        }
        }
    }
}
