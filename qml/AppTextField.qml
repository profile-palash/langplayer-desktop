import QtQuick
import QtQuick.Controls

// The one text box: filled glass, no outline. The hint is drawn here
// because Material moves its own placeholder above the box on focus.
TextField {
    id: control

    property string hint: ""

    implicitHeight: Theme.controlHeight
    topPadding: 0
    bottomPadding: 0
    leftPadding: Theme.spaceM
    rightPadding: Theme.spaceM
    verticalAlignment: TextInput.AlignVCenter
    color: Theme.text
    font.pixelSize: Theme.fontBody
    selectByMouse: true

    background: Rectangle {
        radius: Theme.controlRadius
        color: control.activeFocus ? Theme.glassStrong : Theme.glass
    }
    Label {
        anchors.fill: parent
        anchors.leftMargin: control.leftPadding
        anchors.rightMargin: control.rightPadding
        verticalAlignment: Text.AlignVCenter
        visible: control.length === 0 && control.preeditText.length === 0
        text: control.hint
        color: Theme.muted
        font: control.font
        elide: Text.ElideRight
    }
}
