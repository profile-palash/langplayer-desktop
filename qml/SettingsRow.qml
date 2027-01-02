import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
import LangPlayer

Item {
    id: row
    property string label: ""
    property string hint: ""
    property bool last: false
    default property alias control: slot.data
    readonly property int rowWidthHint: width
    Layout.fillWidth: true
    implicitHeight: Math.max(Theme.rowHeight, line.implicitHeight + 2 * Theme.spaceS)

    RowLayout {
        id: line
        anchors {
            left: parent.left
            right: parent.right
            verticalCenter: parent.verticalCenter
            leftMargin: Theme.spaceL
            rightMargin: Theme.spaceL
        }
        spacing: Theme.spaceL
        ColumnLayout {
            Layout.fillWidth: true
            spacing: 2
            Label {
                Layout.fillWidth: true
                text: row.label
                color: Theme.text
                font.pixelSize: Theme.fontBody
                wrapMode: Text.Wrap
            }
            Label {
                Layout.fillWidth: true
                visible: row.hint.length > 0
                text: row.hint
                color: Theme.muted
                font.pixelSize: Theme.fontHint
                wrapMode: Text.Wrap
            }
        }
        RowLayout {
            id: slot
            spacing: Theme.spaceS
        }
    }
    Rectangle {
        visible: !row.last
        anchors {
            left: parent.left
            right: parent.right
            bottom: parent.bottom
            leftMargin: Theme.spaceL
            rightMargin: Theme.spaceL
        }
        height: 1
        color: Theme.glass
    }
}