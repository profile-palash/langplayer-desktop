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
        session.lookupWord(word, cueIndex === undefined ? -1 : cueIndex)
        place()
        open()
        Qt.callLater(place)
    }

    // Keep the card on screen. Clicked words sit on the bottom subtitle, so open upward when
    // there is no room below. Height follows the text until it hits the screen, then the body scrolls.
    function place() {
        const p = Overlay.overlay
        if (!p)
            return
        const margin = 8
        width = Math.min(420, p.width - margin * 2)
        const natural = column.implicitHeight + topPadding + bottomPadding
        height = Math.max(160, Math.min(natural, p.height - margin * 2))
        x = Math.max(margin, Math.min(p.width - width - margin, anchorPos.x - width / 2))
        const below = anchorPos.y + 14
        const above = anchorPos.y - 14 - height
        if (below + height <= p.height - margin)
            y = below
        else if (above >= margin)
            y = above
        else
            y = margin
    }

    function playAudio() {
        if (popup.lookup)
            popup.lookup.speak()
    }

    parent: Overlay.overlay
    width: 420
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

    onClosed: {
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

    contentItem: ColumnLayout {
        id: column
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
                enabled: popup.lookup && popup.lookup.word.length > 0 && !(popup.session && popup.session.wordSaved)
                onClicked: popup.session.saveCurrentWord()
            }
            IconButton {
                iconName: "volume"
                iconSize: 18
                enabled: popup.lookup && popup.lookup.word.length > 0
                tip: qsTr("Play pronunciation")
                onClicked: popup.playAudio()
            }
            IconButton {
                iconName: "copy"
                iconSize: 18
                tip: qsTr("Copy word")
                onClicked: {
                    clipboard.text = popup.lookup.word
                    clipboard.selectAll()
                    clipboard.copy()
                }
            }
            IconButton {
                iconName: "openExternal"
                iconSize: 18
                tip: qsTr("Open in Wiktionary")
                onClicked: Qt.openUrlExternally(popup.lookup.wiktionaryUrl())
            }
            IconButton {
                iconName: "close"
                iconSize: 18
                tip: qsTr("Close (Esc)")
                onClicked: popup.close()
            }
        }

        TextEdit {
            id: clipboard
            visible: false
            readOnly: true
            activeFocusOnPress: false
            // Must not take focus or Main's playerKeys (and Space/A/S/D) go disabled.
        }

        Rectangle {
            Layout.fillWidth: true
            implicitHeight: translationRow.implicitHeight + 14
            radius: 6
            color: Qt.rgba(1, 0.76, 0.03, 0.1)
            RowLayout {
                id: translationRow
                anchors.fill: parent
                anchors.margins: 7
                spacing: 8
                Icon { name: "translate"; size: 16; color: Theme.amber }
                Label {
                    Layout.fillWidth: true
                    text: !popup.lookup ? ""
                          : popup.lookup.translating ? qsTr("Translating…")
                          : popup.lookup.translation.length > 0 ? popup.lookup.translation
                          : qsTr("No translation")
                    color: Theme.amber
                    font.pixelSize: 16
                    wrapMode: Text.Wrap
                }
            }
        }

        ScrollView {
            id: scroller
            Layout.fillWidth: true
            implicitHeight: Math.min(body.implicitHeight + 8, 280)
            Layout.preferredHeight: implicitHeight
            Layout.maximumHeight: 280
            contentWidth: availableWidth
            clip: true
            ScrollBar.horizontal.policy: ScrollBar.AlwaysOff

            ColumnLayout {
                id: body
                width: scroller.availableWidth > 0 ? scroller.availableWidth
                       : popup.width - popup.leftPadding - popup.rightPadding
                spacing: 8

                Label {
                    visible: popup.lookup && popup.lookup.lookingUp
                    text: qsTr("Looking up…")
                    color: Theme.muted
                }
                Label {
                    Layout.fillWidth: true
                    visible: popup.lookup && !popup.lookup.lookingUp && popup.lookup.entries.length === 0
                    text: qsTr("No dictionary entry found.")
                    color: Theme.muted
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
                            text: entry.modelData.pos
                            color: Theme.green
                            font.italic: true
                            font.pixelSize: 13
                        }
                        Repeater {
                            model: entry.modelData.defs
                            delegate: Label {
                                required property string modelData
                                required property int index
                                Layout.fillWidth: true
                                text: (index + 1) + ". " + modelData
                                color: Theme.text
                                wrapMode: Text.Wrap
                                font.pixelSize: 14
                            }
                        }
                    }
                }

                Rectangle {
                    Layout.fillWidth: true
                    Layout.topMargin: 4
                    implicitHeight: 1
                    color: Theme.border
                }
                Label {
                    text: qsTr("Context AI")
                    color: Theme.cyan
                    font.bold: true
                    font.pixelSize: 13
                }
                Label {
                    Layout.fillWidth: true
                    visible: popup.contextAi && popup.contextAi.busy
                    text: qsTr("Explaining…")
                    color: Theme.muted
                    wrapMode: Text.Wrap
                }
                Label {
                    Layout.fillWidth: true
                    visible: popup.contextAi && popup.contextAi.error.length > 0 && !popup.contextAi.busy
                    text: popup.contextAi ? popup.contextAi.error : ""
                    color: Theme.red
                    wrapMode: Text.Wrap
                }
                Label {
                    Layout.fillWidth: true
                    visible: popup.contextAi && popup.contextAi.text.length > 0
                    text: popup.contextAi ? popup.contextAi.text : ""
                    color: Theme.text
                    wrapMode: Text.Wrap
                    font.pixelSize: 14
                }
            }
        }
    }
}
