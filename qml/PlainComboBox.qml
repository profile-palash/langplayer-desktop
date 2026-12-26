import QtQuick
import QtQuick.Controls
import LangPlayer

// Plain clean dropdown everywhere: grey glass, no border, no colour.
ComboBox {
    id: control
    focusPolicy: Qt.NoFocus
    implicitHeight: 32
    font.pixelSize: 13

    background: Rectangle {
        radius: 8
        color: control.hovered || control.down ? Theme.glassStrong : Theme.glass
    }
    contentItem: Label {
        leftPadding: 10
        rightPadding: control.indicator.width + 6
        text: control.displayText
        color: Theme.text
        font: control.font
        verticalAlignment: Text.AlignVCenter
        elide: Text.ElideRight
    }
    indicator: Label {
        x: control.width - width - 8
        anchors.verticalCenter: parent.verticalCenter
        text: "▾"
        color: Theme.text
        font.pixelSize: 12
    }
    popup: Popup {
        y: control.height + 4
        width: control.width
        implicitHeight: Math.min(contentItem.implicitHeight, 320)
        padding: 4
        background: Rectangle { radius: 12; color: Theme.panel; border.color: Theme.border; border.width: 1 }
        contentItem: ListView {
            clip: true
            implicitHeight: contentHeight
            model: control.popup.visible ? control.delegateModel : null
            currentIndex: control.highlightedIndex
            ScrollIndicator.vertical: ScrollIndicator {}
        }
    }
    delegate: ItemDelegate {
        required property var model
        required property var modelData
        required property int index
        width: control.width - 8
        height: 32
        highlighted: control.highlightedIndex === index
        background: Rectangle {
            radius: 6
            color: parent.highlighted ? Theme.glassStrong : "transparent"
        }
        contentItem: Label {
            text: control.textRole ? model[control.textRole] : modelData
            color: Theme.text
            font.pixelSize: 13
            font.bold: parent.highlighted
            verticalAlignment: Text.AlignVCenter
            elide: Text.ElideRight
        }
    }
}
