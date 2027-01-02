import QtQuick
import QtQuick.Controls
import LangPlayer

// Plain clean dropdown everywhere: grey glass, no border, no colour.
ComboBox {
    id: control
    focusPolicy: Qt.NoFocus
    implicitHeight: Theme.controlHeight
    font.pixelSize: Theme.fontBody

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
        // Near-opaque even in a Glass theme (#162): the panel colour may
        // be translucent there, and a dropdown list must stay readable
        // over whatever is behind it, so its alpha is floored at 0.96.
        background: Rectangle {
            radius: 12
            color: Qt.rgba(Theme.panel.r, Theme.panel.g, Theme.panel.b, Math.max(Theme.panel.a, 0.96))
            border.color: Qt.rgba(Theme.border.r, Theme.border.g, Theme.border.b, Math.max(Theme.border.a, 0.9))
            border.width: 1
        }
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
        height: Theme.controlHeight
        highlighted: control.highlightedIndex === index
        readonly property bool selected: control.currentIndex === index
        background: Rectangle {
            radius: 6
            // Clear steps over the near-opaque popup (#162): selected is
            // strongest, then keyboard highlight, then mouse hover. A
            // wash of the text colour reads on light and dark panels
            // alike, where a translucent glass fill could vanish.
            color: parent.selected ? Qt.rgba(Theme.text.r, Theme.text.g, Theme.text.b, 0.22)
                   : parent.highlighted ? Qt.rgba(Theme.text.r, Theme.text.g, Theme.text.b, 0.16)
                   : parent.hovered ? Qt.rgba(Theme.text.r, Theme.text.g, Theme.text.b, 0.10)
                   : "transparent"
        }
        contentItem: Label {
            text: control.textRole ? model[control.textRole] : modelData
            color: Theme.text
            font.pixelSize: Theme.fontBody
            font.bold: parent.selected || parent.highlighted
            verticalAlignment: Text.AlignVCenter
            elide: Text.ElideRight
        }
    }
}
