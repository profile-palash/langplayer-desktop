import QtQuick
import QtQuick.Controls
import QtQuick.Controls.Material

// A flat button with an icon and an optional label. It never takes keyboard focus, so Space and
// the arrow keys always reach the player's shortcuts.
ToolButton {
    id: control

    property string iconName
    property string tip
    property bool active: false
    property real iconSize: 20
    property color baseColor: Theme.text
    property color activeColor: Theme.cyan
    property color iconColor: active ? activeColor : baseColor

    focusPolicy: Qt.NoFocus
    Material.foreground: iconColor
    background: Rectangle {
        radius: height / 2
        color: control.active ? Theme.glassStrong : control.hovered ? Theme.hoverWash : "transparent"
    }

    contentItem: Row {
        spacing: 6
        Icon {
            anchors.verticalCenter: parent.verticalCenter
            name: control.iconName
            color: control.enabled ? control.iconColor : Theme.muted
            size: control.iconSize
            visible: control.iconName.length > 0
        }
        Label {
            anchors.verticalCenter: parent.verticalCenter
            visible: control.text.length > 0
            text: control.text
            color: control.enabled ? control.iconColor : Theme.muted
            font: control.font
        }
    }

    ToolTip.visible: hovered && tip.length > 0
    ToolTip.text: tip
    ToolTip.delay: 600
}
