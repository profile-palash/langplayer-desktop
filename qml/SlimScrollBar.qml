import QtQuick
import QtQuick.Controls

ScrollBar {
    id: control
    implicitWidth: 8
    padding: 0

    contentItem: Item {
        implicitWidth: 8
        Rectangle {
            anchors.right: parent.right
            anchors.top: parent.top
            anchors.bottom: parent.bottom
            width: Math.min(6, parent.width)
            radius: 3
            color: Qt.rgba(Theme.muted.r, Theme.muted.g, Theme.muted.b,
                           control.pressed ? 0.9 : control.hovered ? 0.75 : 0.5)
        }
    }
    background: Item { implicitWidth: 8 }
}
