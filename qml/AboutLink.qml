import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
import QtQuick.Dialogs
import LangPlayer

RowLayout {
    id: link
    required property string label
    required property string url
    property string note: ""
    Layout.fillWidth: true
    spacing: 12
    Label {
        text: link.label
        color: Theme.muted
        Layout.preferredWidth: 120
        Layout.alignment: Qt.AlignTop
    }
    Label {
        Layout.fillWidth: true
        text: "<a href=\"" + link.url + "\">" + (link.note.length > 0 ? link.note : link.url) + "</a>"
        textFormat: Text.StyledText
        color: Theme.text
        linkColor: Theme.cyan
        wrapMode: Text.WrapAtWordBoundaryOrAnywhere
        onLinkActivated: target => Qt.openUrlExternally(target)
        HoverHandler { cursorShape: Qt.PointingHandCursor }
    }
}
