import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
import QtQuick.Dialogs
import LangPlayer

RowLayout {
    property string text: ""
    Layout.fillWidth: true
    spacing: 8
    Icon { name: "check"; size: 17; color: Theme.text }
    Label {
        Layout.fillWidth: true
        wrapMode: Text.Wrap
        text: parent.text
        color: Theme.text
        font.pixelSize: 13
    }
}
