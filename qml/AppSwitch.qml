import QtQuick
import QtQuick.Controls

// The small switch from the top bar, with no side padding so it lines up
// with the edge of its row.
Switch {
    id: control

    implicitWidth: 38
    implicitHeight: Theme.controlHeight
    padding: 0
    focusPolicy: Qt.NoFocus
    opacity: enabled ? 1 : 0.45

    indicator: Rectangle {
        anchors.centerIn: parent
        width: 38
        height: 22
        radius: 11
        color: control.checked ? Theme.text : Theme.glassStrong
        Rectangle {
            width: 16
            height: 16
            radius: 8
            anchors.verticalCenter: parent.verticalCenter
            x: control.checked ? parent.width - width - 3 : 3
            color: control.checked ? Theme.bg : Theme.muted
            Behavior on x { NumberAnimation { duration: 120 } }
        }
    }
    contentItem: Item {}
    HoverHandler { cursorShape: Qt.PointingHandCursor }
}
