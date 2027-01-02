import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
import QtQuick.Dialogs
import LangPlayer

RowLayout {
    id: option
    property string label
    property bool checked
    signal toggled(bool on)
    Layout.fillWidth: true
    spacing: 12
    Switch {
        Layout.alignment: Qt.AlignTop
        checked: option.checked
        focusPolicy: Qt.NoFocus
        onToggled: option.toggled(checked)
    }
    Label {
        Layout.fillWidth: true
        Layout.alignment: Qt.AlignVCenter
        wrapMode: Text.Wrap
        text: option.label
        color: Theme.text
    }
}
