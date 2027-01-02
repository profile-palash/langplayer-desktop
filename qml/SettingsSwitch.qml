import QtQuick
import QtQuick.Controls
import LangPlayer

SettingsRow {
    id: row
    property bool checked: false
    signal toggled(bool on)

    MouseArea {
        parent: row
        anchors.fill: parent
        onClicked: row.toggled(!row.checked)
    }

    Switch {
        id: sw
        focusPolicy: Qt.NoFocus
        implicitWidth: 38
        implicitHeight: 22
        padding: 0
        checked: row.checked
        onToggled: row.toggled(checked)
        indicator: Rectangle {
            anchors.centerIn: parent
            width: 38
            height: 22
            radius: 11
            color: sw.checked ? Theme.text : Theme.glassStrong
            Rectangle {
                width: 16
                height: 16
                radius: 8
                anchors.verticalCenter: parent.verticalCenter
                x: sw.checked ? parent.width - width - 3 : 3
                color: sw.checked ? Theme.bg : Theme.muted
                Behavior on x { NumberAnimation { duration: 120 } }
            }
        }
        contentItem: Item {}
    }
}