pragma ComponentBehavior: Bound
import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
import LangPlayer

Dialog {
    id: dialog

    property Session session
    property string query: ""
    property string pendingLocation: ""

    signal playRequested(string location)

    readonly property var entries: {
        const q = query.trim().toLowerCase()
        if (q.length === 0)
            return Settings.recent
        return Settings.recent.filter(loc => Settings.recentLabel(loc).toLowerCase().indexOf(q) >= 0
                                       || Settings.recentSource(loc).toLowerCase().indexOf(q) >= 0)
    }

    parent: Overlay.overlay
    anchors.centerIn: parent
    width: Math.min(720, parent ? parent.width - 40 : 720)
    height: Math.min(620, parent ? parent.height - 40 : 620)
    modal: true
    focus: true
    title: qsTr("Watch history")
    standardButtons: Dialog.Close
    padding: 0
    clip: true
    Overlay.modal: ModalDim {}
    background: Rectangle { color: Theme.glassVariant ? Qt.rgba(Theme.bg.r, Theme.bg.g, Theme.bg.b, 0.90) : Theme.bg; radius: 12 }

    // No autofocus on search: H must stay free to close the popup again.
    onOpened: query = ""
    // Play only after the dialog has fully closed. Closing a modal dialog
    // restores focus to the field behind it (the home link box); opening
    // first let that restore steal the player shortcuts back (#125).
    onClosed: {
        if (pendingLocation.length === 0)
            return
        const location = pendingLocation
        pendingLocation = ""
        playRequested(location)
    }

    contentItem: ColumnLayout {
        spacing: 10

        RowLayout {
            Layout.fillWidth: true
            Layout.leftMargin: 20
            Layout.rightMargin: 20
            Layout.topMargin: 16
            spacing: 10
            TextField {
                id: searchField
                objectName: "historySearchField"
                Layout.fillWidth: true
                implicitHeight: 44
                placeholderText: ""
                selectByMouse: true
                leftPadding: 16
                font.pixelSize: 14
                text: dialog.query
                onTextChanged: dialog.query = text
                background: Rectangle {
                    radius: 22
                    color: searchField.activeFocus ? Theme.glassStrong : Theme.glass
                }
                Label {
                    anchors.left: parent.left
                    anchors.leftMargin: 16
                    anchors.verticalCenter: parent.verticalCenter
                    visible: searchField.text.length === 0
                    text: qsTr("Search history…")
                    color: Theme.muted
                    font.pixelSize: 14
                }
            }
            Label {
                visible: Settings.recent.length > 0
                text: qsTr("Clear all")
                color: Theme.muted
                font.pixelSize: 13
                TapHandler { onTapped: Settings.clearRecent() }
                HoverHandler { cursorShape: Qt.PointingHandCursor }
            }
        }

        Label {
            Layout.alignment: Qt.AlignHCenter
            Layout.topMargin: 24
            visible: dialog.entries.length === 0
            text: Settings.recent.length === 0 ? qsTr("Nothing watched yet.")
                                               : qsTr("No matches in your history.")
            color: Theme.muted
            font.pixelSize: 14
        }

        ListView {
            id: list
            Layout.fillWidth: true
            Layout.fillHeight: true
            Layout.leftMargin: 12
            Layout.rightMargin: 12
            clip: true
            spacing: 4
            model: dialog.entries
            ScrollBar.vertical: ScrollBar { policy: ScrollBar.AsNeeded }

            delegate: ItemDelegate {
                id: entry
                objectName: "historyEntry"
                required property string modelData
                width: list.width
                focusPolicy: Qt.NoFocus
                implicitHeight: 56
                background: Rectangle {
                    radius: 14
                    color: entry.hovered ? Theme.glass : "transparent"
                }
                contentItem: RowLayout {
                    spacing: 12
                    Rectangle {
                        implicitWidth: 36; implicitHeight: 36; radius: 12
                        color: Theme.glass
                        Icon {
                            anchors.centerIn: parent
                            name: "play"; size: 18; color: Theme.text
                        }
                    }
                    Label {
                        Layout.fillWidth: true
                        text: Settings.recentLabel(entry.modelData)
                        elide: Text.ElideMiddle
                        color: Theme.text
                        font.pixelSize: 14
                        verticalAlignment: Text.AlignVCenter
                    }
                    Rectangle {
                        implicitWidth: sourceLabel.implicitWidth + 18
                        implicitHeight: 24
                        radius: 12
                        color: Theme.glass
                        Label {
                            id: sourceLabel
                            anchors.centerIn: parent
                            text: Settings.recentSource(entry.modelData)
                            color: Theme.muted
                            font.pixelSize: 11
                        }
                    }
                    IconButton {
                        iconName: "close"
                        tip: qsTr("Remove from history")
                        onClicked: Settings.removeRecent(entry.modelData)
                    }
                }
                onClicked: {
                    dialog.pendingLocation = entry.modelData
                    dialog.close()
                }
            }
        }

        Label {
            Layout.alignment: Qt.AlignHCenter
            Layout.bottomMargin: 4
            text: qsTr("Press H to open or close history")
            color: Theme.muted
            font.pixelSize: 12
        }
    }
}
