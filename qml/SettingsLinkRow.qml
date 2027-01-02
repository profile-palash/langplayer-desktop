import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
import QtQuick.Dialogs
import LangPlayer

// A full-width row that opens something, with a chevron on the right.
SettingsRow {
    id: link
    signal activated()
    TapHandler {
        onTapped: link.activated()
    }
    HoverHandler { cursorShape: Qt.PointingHandCursor }
    Icon { name: "chevron"; size: 20; color: Theme.muted }
}
