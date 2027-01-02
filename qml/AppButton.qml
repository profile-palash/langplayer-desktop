import QtQuick
import QtQuick.Controls

// The one button: fully round glass, no shadow. Use strong for the main
// action, at most once per card. Material's insets are off so the drawn
// height is the real height.
Button {
    id: control

    property bool strong: false

    implicitHeight: Theme.controlHeight
    topInset: 0
    bottomInset: 0
    topPadding: 0
    bottomPadding: 0
    leftPadding: Theme.spaceL
    rightPadding: Theme.spaceL
    font.pixelSize: Theme.fontBody
    focusPolicy: Qt.NoFocus
    opacity: enabled || strong ? 1 : 0.45

    background: Rectangle {
        radius: height / 2
        color: control.strong ? (control.enabled ? Theme.accent : Theme.glass)
               : control.hovered || control.checked ? Theme.glassStrong : Theme.glass
        opacity: control.down ? 0.8 : 1
    }
    contentItem: Label {
        text: control.text
        font: control.font
        color: control.strong ? (control.enabled ? Theme.accentText : Theme.disabledText) : Theme.text
        horizontalAlignment: Text.AlignHCenter
        verticalAlignment: Text.AlignVCenter
        elide: Text.ElideRight
    }
    HoverHandler { cursorShape: control.enabled ? Qt.PointingHandCursor : Qt.ArrowCursor }
}
