pragma ComponentBehavior: Bound
import QtQuick
import QtQuick.Controls
import QtQuick.Controls.Material
import QtQuick.Layouts
import LangPlayer

Popup {
    id: popup

    property Session session
    property var player
    readonly property WordLookup lookup: session ? session.lookup : null
    readonly property ContextAi contextAi: session ? session.contextAi : null

    property point anchorPos

    function openAt(word, scenePos, cueIndex) {
        anchorPos = scenePos
        const flick = scroller.contentItem
        if (flick)
            flick.contentY = 0
        session.lookupWord(word, cueIndex === undefined ? -1 : cueIndex)
        place()
        open()
        Qt.callLater(place)
    }

    // Keep the card on screen. Clicked words sit on the bottom subtitle, so open upward when
    // there is no room below. Height follows the text until it hits the window, then the body scrolls.
    function place() {
        const p = Overlay.overlay
        if (!p)
            return
        const margin = 8
        width = Math.min(480, p.width - margin * 2)
        // Everything except the scrolling body: the word, pronunciation, Save word and close stay put.
        // Use the scroller natural height, not its laid-out height: the laid-out height follows the
        // popup height, so a popup that was once tall would otherwise stay tall.
        const fixed = column.implicitHeight - scroller.implicitHeight
        const natural = fixed + body.implicitHeight + 8 + topPadding + bottomPadding
        height = Math.max(160, Math.min(natural, p.height - margin * 2))
        x = Math.max(margin, Math.min(p.width - width - margin, anchorPos.x - width / 2))
        // Outside Cinema the subtitle sits in its own panel under the
        // video. Keep the card above that panel so the subtitle stays
        // readable; shrink the card (its body scrolls) if it needs to.
        let limitBottom = p.height - margin
        const win = p.Window ? p.Window.window : null
        const panels = []
        if (win && win.contentItem)
            findNamed(win.contentItem, "subtitlePanel", panels)
        for (const panel of panels) {
            if (!panel.visible || panel.height <= 0)
                continue
            const top = panel.mapToItem(null, 0, 0).y
            if (top > margin + 120)
                limitBottom = Math.min(limitBottom, top - margin)
        }
        height = Math.max(120, Math.min(height, limitBottom - margin))
        const below = anchorPos.y + 14
        const above = anchorPos.y - 14 - height
        if (below + height <= limitBottom)
            y = below
        else if (above >= margin)
            y = above
        else
            y = Math.max(margin, limitBottom - height)
        if (y + height > limitBottom)
            y = Math.max(margin, limitBottom - height)
    }

    function findNamed(it, name, out) {
        if (it.objectName === name)
            out.push(it)
        for (const c of it.children)
            findNamed(c, name, out)
    }

    function playAudio() {
        if (popup.lookup)
            popup.lookup.speak()
    }

    parent: Overlay.overlay
    width: 480
    padding: 16
    modal: false
    focus: true
    clip: true
    closePolicy: Popup.CloseOnEscape | Popup.CloseOnPressOutside
    // Playback keys (Space/K/A/S/D) live only in Main as ApplicationShortcuts so they are not
    // ambiguous while this popup has focus.

    background: Rectangle {
        radius: Theme.radius
        color: Theme.panel2
        border.color: Theme.border
    }

    onOpened: HoverHub.popupOpen = true
    onClosed: {
        HoverHub.popupOpen = false
        if (popup.session)
            popup.session.closeDictionary()
    }

    Connections {
        target: popup.lookup
        function onChanged() { if (popup.opened) Qt.callLater(popup.place) }
        function onPronunciationReady() {
            if (popup.opened && Settings.autoPlayWordAudio)
                popup.playAudio()
        }
    }

    Connections {
        target: popup.contextAi
        function onChanged() { if (popup.opened) Qt.callLater(popup.place) }
    }

    // Dictionary entries arrive after the card opens; without a translation
    // or Context section changing size too, the card must still grow (#133).
    Connections {
        target: body
        function onImplicitHeightChanged() { if (popup.opened) Qt.callLater(popup.place) }
    }

    readonly property bool canSave: popup.lookup && popup.lookup.word.length > 0
                                    && !(popup.session && popup.session.wordSaved)

    function typingInField() {
        const f = popup.Window.activeFocusItem
        return f !== null && (f instanceof TextInput || f instanceof TextEdit)
    }

    // G saves the word, same as the Save word button. Not while typing in a text field.
    Shortcut {
        sequence: "G"
        enabled: popup.opened && popup.canSave && !popup.typingInField()
        onActivated: popup.session.saveCurrentWord()
    }

    contentItem: ColumnLayout {
        id: column
        // Fill the popup, inset by its padding. Anchoring to the popup itself ignores the padding,
        // so the inset has to be set explicitly or the text sits on the edges.
        anchors.fill: parent
        anchors.leftMargin: popup.leftPadding
        anchors.rightMargin: popup.rightPadding
        anchors.topMargin: popup.topPadding
        anchors.bottomMargin: popup.bottomPadding
        spacing: 8

        Label {
            Layout.fillWidth: true
            text: popup.lookup ? popup.lookup.word : ""
            font.pixelSize: 22
            font.bold: true
            color: Theme.cyan
            wrapMode: Text.Wrap
        }
        RowLayout {
            Layout.fillWidth: true
            spacing: 4
            Label {
                Layout.fillWidth: true
                visible: text.length > 0
                text: popup.lookup ? popup.lookup.phonetic : ""
                color: Theme.muted
                font.family: Theme.mono
                elide: Text.ElideRight
            }
            Item {
                Layout.fillWidth: true
                visible: !(popup.lookup && popup.lookup.phonetic.length > 0)
            }
            Button {
                id: saveButton
                flat: true
                focusPolicy: Qt.NoFocus
                text: popup.session && popup.session.wordSaved ? qsTr("Saved") : qsTr("Save word")
                enabled: canSave
                onClicked: popup.session.saveCurrentWord()
                hoverEnabled: true
                ToolTip.visible: hovered
                ToolTip.delay: 600
                ToolTip.text: qsTr("Save word (G)")
            }
            IconButton {
                iconName: "volume"
                iconSize: 18
                enabled: popup.lookup && popup.lookup.word.length > 0
                tip: qsTr("Play pronunciation")
                onClicked: popup.playAudio()
            }
            IconButton {
                iconName: "close"
                iconSize: 18
                tip: qsTr("Close (Esc)")
                onClicked: popup.close()
            }
        }

        Label {
            Layout.fillWidth: true
            visible: popup.lookup && popup.lookup.speechError.length > 0
            text: popup.lookup ? popup.lookup.speechError : ""
            color: Theme.red
            font.pixelSize: 12
            wrapMode: Text.Wrap
        }

        Rectangle {
            objectName: "dictionaryTranslation"
            // Word translation is an add-on feature; an already-cached
            // translation may stay after the add-on is removed (#133).
            visible: Plugins.translationAvailable
                     || (popup.lookup && popup.lookup.translationCached)
            Layout.fillWidth: true
            implicitHeight: translationRow.implicitHeight + 14
            radius: 6
            color: Qt.rgba(1, 0.76, 0.03, 0.1)
            RowLayout {
                id: translationRow
                anchors.fill: parent
                anchors.margins: 7
                spacing: 8
                Icon { name: "translate"; size: 16; color: Theme.translation }
                Label {
                    Layout.fillWidth: true
                    text: !popup.lookup ? ""
                          : popup.lookup.translating ? qsTr("Translating…")
                          : popup.lookup.translation.length > 0 ? popup.lookup.translation
                          : popup.lookup.translationError.length > 0 ? popup.lookup.translationError
                          : qsTr("No translation")
                    color: Theme.translation
                    font.pixelSize: 16
                    wrapMode: Text.Wrap
                }
            }
        }

        ScrollView {
            id: scroller
            Layout.fillWidth: true
            Layout.fillHeight: true
            Layout.preferredHeight: body.implicitHeight + 8
            Layout.minimumHeight: 40
            contentWidth: availableWidth
            clip: true
            ScrollBar.horizontal.policy: ScrollBar.AlwaysOff
            ScrollBar.vertical: ScrollBar {
                id: bodyScrollBar
                policy: bodyScrollBar.size < 1 ? ScrollBar.AlwaysOn : ScrollBar.AsNeeded
            }

            ColumnLayout {
                id: body
                width: scroller.availableWidth > 0 ? scroller.availableWidth
                       : popup.width - popup.leftPadding - popup.rightPadding
                // Keep the natural height: a stretched body pushes the
                // entries below the visible card for short entries.
                height: implicitHeight
                spacing: 8

                Label {
                    visible: popup.lookup && popup.lookup.lookingUp
                    text: qsTr("Looking up…")
                    color: Theme.muted
                }
                Label {
                    Layout.fillWidth: true
                    visible: popup.lookup && !popup.lookup.lookingUp && popup.lookup.entries.length === 0
                    text: Settings.offlineDictionary ? qsTr("No meaning found in the downloaded dictionaries.")
                          : Plugins.dictionaryAvailable ? qsTr("No dictionary entry found.")
                          : qsTr("No dictionary entry found. Install an online dictionary add-on in Settings → Add-ons for online meanings.")
                    color: Theme.muted
                    wrapMode: Text.Wrap
                }
                Label {
                    Layout.fillWidth: true
                    visible: popup.lookup && popup.lookup.source.length > 0
                    text: qsTr("Source: %1").arg(popup.lookup ? popup.lookup.source : "")
                    color: Theme.muted
                    font.pixelSize: 12
                    wrapMode: Text.Wrap
                }
                Repeater {
                    model: popup.lookup ? popup.lookup.entries : []
                    delegate: ColumnLayout {
                        id: entry
                        required property var modelData
                        Layout.fillWidth: true
                        spacing: 2
                        Label {
                            visible: text.length > 0
                            text: entry.modelData.pos
                            color: Theme.green
                            font.italic: true
                            font.pixelSize: 13
                        }
                        Repeater {
                            model: entry.modelData.defs
                            delegate: ColumnLayout {
                                id: defItem
                                required property string modelData
                                required property int index
                                readonly property var examples: entry.modelData.examples || []
                                Layout.fillWidth: true
                                spacing: 1
                                Label {
                                    Layout.fillWidth: true
                                    text: (defItem.index + 1) + ". " + defItem.modelData
                                    color: Theme.text
                                    wrapMode: Text.Wrap
                                    font.pixelSize: 14
                                }
                                Label {
                                    Layout.fillWidth: true
                                    Layout.leftMargin: 16
                                    visible: text.length > 0
                                    text: defItem.index < defItem.examples.length && defItem.examples[defItem.index]
                                          ? "“" + defItem.examples[defItem.index] + "”" : ""
                                    color: Theme.muted
                                    font.italic: true
                                    wrapMode: Text.Wrap
                                    font.pixelSize: 13
                                }
                            }
                        }
                        Repeater {
                            model: {
                                const ex = entry.modelData.examples || []
                                const defs = entry.modelData.defs || []
                                return ex.slice(defs.length).filter(e => e && e.length > 0)
                            }
                            delegate: Label {
                                required property string modelData
                                Layout.fillWidth: true
                                Layout.leftMargin: 16
                                text: "“" + modelData + "”"
                                color: Theme.muted
                                font.italic: true
                                wrapMode: Text.Wrap
                                font.pixelSize: 13
                            }
                        }
                    }
                }

                Rectangle {
                    objectName: "dictionaryContext"
                    visible: Plugins.contextAvailable
                    Layout.fillWidth: true
                    Layout.topMargin: 4
                    implicitHeight: 1
                    color: Theme.border
                }
                Label {
                    visible: Plugins.contextAvailable
                    text: qsTr("Word help")
                    color: Theme.cyan
                    font.bold: true
                    font.pixelSize: 13
                }
                Label {
                    Layout.fillWidth: true
                    visible: Plugins.contextAvailable && popup.contextAi && popup.contextAi.busy
                    text: qsTr("Explaining…")
                    color: Theme.muted
                    wrapMode: Text.Wrap
                }
                Label {
                    Layout.fillWidth: true
                    visible: Plugins.contextAvailable && popup.contextAi && popup.contextAi.error.length > 0 && !popup.contextAi.busy
                    text: popup.contextAi ? popup.contextAi.error : ""
                    color: Theme.red
                    wrapMode: Text.Wrap
                }
                Label {
                    Layout.fillWidth: true
                    visible: Plugins.contextAvailable && popup.contextAi && popup.contextAi.text.length > 0
                    text: popup.contextAi ? popup.contextAi.text : ""
                    color: Theme.text
                    wrapMode: Text.Wrap
                    font.pixelSize: 14
                }
            }
        }
    }
}
