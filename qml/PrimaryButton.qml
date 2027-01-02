import QtQuick
import QtQuick.Controls
import QtQuick.Controls.Material

// Keep the usual Material button size, with a label that can be read
// on the light or dark main action in every theme.
Button {
    id: control
    highlighted: true

    readonly property color labelColor: Theme.readableOn(Theme.cyan, Theme.bg)
    // Hover and press move the background away from the label colour,
    // so the label stays readable.
    readonly property color interactionColor: Qt.color(Theme.luminance(labelColor) > Theme.luminance(Theme.cyan)
                                                       ? "#000000" : "#ffffff")

    contentItem: Label {
        text: control.text
        font: control.font
        horizontalAlignment: Text.AlignHCenter
        verticalAlignment: Text.AlignVCenter
        elide: Text.ElideRight
        color: control.enabled ? control.labelColor : Theme.disabledText
    }
    background: Rectangle {
        implicitWidth: 64
        implicitHeight: control.Material.buttonHeight
        radius: height / 2
        color: control.enabled ? Theme.cyan : Theme.glass
        Rectangle {
            anchors.fill: parent
            radius: parent.radius
            color: !control.enabled ? "transparent"
                   : control.down ? Qt.rgba(control.interactionColor.r, control.interactionColor.g,
                                            control.interactionColor.b, 0.10)
                   : control.hovered ? Qt.rgba(control.interactionColor.r, control.interactionColor.g,
                                               control.interactionColor.b, 0.06)
                   : "transparent"
        }
    }
}
