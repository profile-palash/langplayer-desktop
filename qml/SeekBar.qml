pragma ComponentBehavior: Bound
import QtQuick
import QtQuick.Controls
import LangPlayer

// Timeline with what mpv holds in its cache (lighter) and the played part (cyan).
Item {
    id: seek

    property MpvItem player
    property Session session
    property bool dragging: false
    property real dragFraction: 0
    readonly property real duration: player ? player.duration : 0
    readonly property real fraction: dragging ? dragFraction : (duration > 0 ? player.position / duration : 0)

    signal seeked()

    implicitHeight: 20

    Rectangle {
        id: rail
        anchors.verticalCenter: parent.verticalCenter
        width: parent.width
        height: mouse.containsMouse || seek.dragging ? 6 : 4
        radius: height / 2
        color: Qt.rgba(1, 1, 1, 0.22)

        Repeater {
            model: seek.duration > 0 ? seek.player.bufferedRanges : []
            delegate: Rectangle {
                required property var modelData
                x: Math.max(0, modelData.start / seek.duration * rail.width)
                width: Math.max(0, Math.min(rail.width - x, (modelData.end - modelData.start) / seek.duration * rail.width))
                height: rail.height
                radius: rail.radius
                color: Qt.rgba(1, 1, 1, 0.35)
            }
        }

        Rectangle {
            width: seek.fraction * rail.width
            height: rail.height
            radius: rail.radius
            color: Theme.overlayText
        }
    }

    Rectangle {
        x: seek.fraction * seek.width - width / 2
        anchors.verticalCenter: parent.verticalCenter
        width: 14
        height: 14
        radius: 7
        color: "white"
        visible: mouse.containsMouse || seek.dragging
    }

    Rectangle {
        id: hoverTip
        visible: mouse.containsMouse && seek.duration > 0
        x: Math.max(0, Math.min(seek.width - width, mouse.mouseX - width / 2))
        y: -height - 6
        width: hoverLabel.implicitWidth + 12
        height: hoverLabel.implicitHeight + 6
        radius: 4
        color: Qt.rgba(0, 0, 0, 0.8)
        Label {
            id: hoverLabel
            anchors.centerIn: parent
            text: seek.session ? seek.session.formatTime(Math.max(0, mouse.mouseX / seek.width) * seek.duration) : ""
            font.family: Theme.mono
            font.pixelSize: 12
            color: "white"
        }
    }

    MouseArea {
        id: mouse
        anchors.fill: parent
        anchors.topMargin: -6
        anchors.bottomMargin: -6
        hoverEnabled: true
        preventStealing: true
        cursorShape: Qt.PointingHandCursor
        function fractionAt(x) { return Math.max(0, Math.min(1, x / seek.width)) }
        onPressed: event => {
            seek.dragging = true
            seek.dragFraction = fractionAt(event.x)
        }
        onPositionChanged: event => {
            if (pressed)
                seek.dragFraction = fractionAt(event.x)
        }
        onReleased: event => {
            seek.dragFraction = fractionAt(event.x)
            if (seek.duration > 0)
                seek.player.seekTo(seek.dragFraction * seek.duration, true)
            seek.dragging = false
            seek.seeked()
        }
    }
}
