import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
import QtQuick.Dialogs
import LangPlayer

ColumnLayout {
    property string label: ""
    property string value: ""
    Layout.fillWidth: true
    spacing: 2
    Label {
        Layout.fillWidth: true
        text: parent.label
        color: Theme.muted
        font.pixelSize: 11
        font.bold: true
        font.capitalization: Font.AllUppercase
    }
    Label {
        Layout.fillWidth: true
        wrapMode: Text.Wrap
        text: parent.value
        color: Theme.text
        font.pixelSize: 15
        font.bold: true
    }
}
