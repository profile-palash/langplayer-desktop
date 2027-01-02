import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
import LangPlayer

ColumnLayout {
    id: group
    property string title: ""
    default property alias rows: inner.data
    Layout.fillWidth: true
    spacing: Theme.spaceS

    Label {
        visible: group.title.length > 0
        text: group.title
        color: Theme.text
        font.pixelSize: Theme.fontBody
        font.bold: true
    }
    Rectangle {
        Layout.fillWidth: true
        implicitHeight: inner.implicitHeight
        radius: Theme.radius
        color: Theme.glass
        ColumnLayout {
            id: inner
            width: parent.width
            spacing: 0
        }
    }
}