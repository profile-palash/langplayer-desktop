import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
import QtQuick.Dialogs
import LangPlayer

Button {
    id: pill
    property bool strong: false
    implicitHeight: 40
    leftPadding: 20
    rightPadding: 20
    font.pixelSize: 14
    font.bold: true
    focusPolicy: Qt.NoFocus
    background: Rectangle {
        radius: 20
        color: pill.strong && pill.enabled ? Theme.accent
               : pill.hovered && pill.enabled ? Theme.glassStrong : Theme.glass
        opacity: pill.down ? 0.8 : 1
    }
    contentItem: Label {
        text: pill.text
        font: pill.font
        horizontalAlignment: Text.AlignHCenter
        verticalAlignment: Text.AlignVCenter
        color: !pill.enabled ? Theme.disabledText
               : pill.strong ? Theme.accentText : Theme.text
    }
    HoverHandler { cursorShape: Qt.PointingHandCursor }
}
