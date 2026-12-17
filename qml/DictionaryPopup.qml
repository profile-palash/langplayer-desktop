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

    signal studyKey(int key)

    function openAt(word, scenePos) {
        session.lookupWord(word)
        const p = Overlay.overlay
        x = Math.max(8, Math.min(p.width - width - 8, scenePos.x - width / 2))
        const below = scenePos.y + 18
        y = below + 300 < p.height ? below : Math.max(8, scenePos.y - 18 - Math.min(implicitHeight, 360))
        open()
    }

    function playAudio() {
        if (popup.lookup && popup.lookup.audioUrl.length > 0)
            popup.lookup.playAudio()
    }

    parent: Overlay.overlay
    width: 360
    height: Math.min(implicitHeight, 420)
    padding: 16
    modal: false
    focus: true
    closePolicy: Popup.CloseOnEscape | Popup.CloseOnPressOutside

    // While this popup holds focus, the window shortcuts don't fire. Close and hand the key back
    // so playback can continue without reaching for the mouse.
    Shortcut { sequence: "Space"; enabled: popup.opened; onActivated: { popup.close(); popup.studyKey(Qt.Key_Space) } }
    Shortcut { sequence: "K"; enabled: popup.opened; onActivated: { popup.close(); popup.studyKey(Qt.Key_K) } }
    Shortcut { sequence: "A"; enabled: popup.opened; onActivated: { popup.close(); popup.studyKey(Qt.Key_A) } }
    Shortcut { sequence: "S"; enabled: popup.opened; onActivated: { popup.close(); popup.studyKey(Qt.Key_S) } }
    Shortcut { sequence: "D"; enabled: popup.opened; onActivated: { popup.close(); popup.studyKey(Qt.Key_D) } }

    background: Rectangle {
        radius: Theme.radius
        color: Theme.panel2
        border.color: Theme.border
    }

    Connections {
        target: popup.lookup
        function onPronunciationReady() {
            if (popup.opened && Settings.autoPlayWordAudio)
                popup.playAudio()
        }
    }

    contentItem: ColumnLayout {
        spacing: 8

        RowLayout {
            Layout.fillWidth: true
            spacing: 4
            ColumnLayout {
                Layout.fillWidth: true
                spacing: 0
                Label {
                    Layout.fillWidth: true
                    text: popup.lookup ? popup.lookup.word : ""
                    font.pixelSize: 22
                    font.bold: true
                    color: Theme.cyan
                    elide: Text.ElideRight
                }
                Label {
                    visible: text.length > 0
                    text: popup.lookup ? popup.lookup.phonetic : ""
                    color: Theme.muted
                    font.family: Theme.mono
                }
            }
            IconButton {
                iconName: "volume"
                iconSize: 18
                enabled: popup.lookup && popup.lookup.audioUrl.length > 0
                tip: enabled ? qsTr("Play pronunciation") : qsTr("No pronunciation available")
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
            Layout.fillWidth: true
            Layout.fillHeight: true
            Layout.preferredHeight: Math.min(defs.implicitHeight, 260)
            contentWidth: availableWidth
            clip: true

            ColumnLayout {
                id: defs
                width: parent.width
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
            }
        }
    }
}
