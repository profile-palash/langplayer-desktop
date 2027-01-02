import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
import QtQuick.Dialogs
import LangPlayer

// A closed row with a chevron, for example "Video not playing well?".
// Its content opens inside the same card.
ColumnLayout {
    id: disclosure
    property string label: ""
    property string hint: ""
    property bool expanded: false
    property bool last: true
    default property alias content: inner.data
    Layout.fillWidth: true
    spacing: 0

    SettingsRow {
        id: head
        label: disclosure.label
        hint: disclosure.hint
        last: !disclosure.expanded && disclosure.last
        objectName: "settingsDisclosure"
        TapHandler {
            onTapped: disclosure.expanded = !disclosure.expanded
        }
        HoverHandler { cursorShape: Qt.PointingHandCursor }
        Icon {
            name: "chevron"
            size: 20
            color: Theme.muted
            rotation: disclosure.expanded ? -90 : 90
        }
    }
    ColumnLayout {
        id: inner
        Layout.fillWidth: true
        spacing: 0
        visible: disclosure.expanded
    }
}
