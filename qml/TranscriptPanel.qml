pragma ComponentBehavior: Bound
import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
import LangPlayer

Rectangle {
    id: panel

    property Session session
    property real lastUserScroll: 0

    signal wordClicked(string word, point scenePos, int cueIndex)

    color: Theme.glassVariant ? Theme.panel : Theme.bg

    function follow() {
        const index = session.transcriptActiveIndex
        // Leave the list alone for a few seconds after the user scrolls it.
        if (index < 0 || list.moving || Date.now() - lastUserScroll < 4000)
            return
        const from = list.contentY
        list.positionViewAtIndex(index, ListView.Center)
        const to = list.contentY
        list.contentY = from
        scroll.to = to
        scroll.restart()
    }

    Connections {
        target: panel.session
        function onActiveCueChanged() { panel.follow() }
    }

    ColumnLayout {
        anchors.fill: parent
        anchors.leftMargin: 0
        spacing: 0

        RowLayout {
            Layout.fillWidth: true
            Layout.margins: 12
            Label {
                text: qsTr("All subtitles")
                color: Theme.muted
                font.pixelSize: 12
                font.letterSpacing: 1.2
                font.bold: true
            }
            Item { Layout.fillWidth: true }
            Label {
                text: qsTr("Lines: %n", "", panel.session.cues.count)
                color: Theme.cyan
                font.pixelSize: 12
            }
        }

        ListView {
            id: list
            Layout.fillWidth: true
            Layout.fillHeight: true
            clip: true
            spacing: 2
            model: panel.session.cues
            boundsBehavior: Flickable.StopAtBounds
            reuseItems: true
            onMovementStarted: panel.lastUserScroll = Date.now()
            ScrollBar.vertical: ScrollBar {
                onPressedChanged: panel.lastUserScroll = Date.now()
            }

            NumberAnimation {
                id: scroll
                target: list
                property: "contentY"
                duration: 250
                easing.type: Easing.OutCubic
            }

            delegate: Rectangle {
                id: row
                required property int index
                required property string cueText
                required property string translation
                required property string timeLabel
                readonly property bool active: index === panel.session.transcriptActiveIndex

                width: ListView.view.width - 12
                x: 6
                height: column.implicitHeight + 14
                radius: 6
                color: active ? Theme.activeRow : rowHover.hovered ? Theme.panel2 : "transparent"
                border.color: active ? Qt.darker(Theme.cyan, 1.6) : "transparent"

                HoverHandler { id: rowHover }
                TapHandler { onTapped: panel.session.seekToCue(row.index) }

                Column {
                    id: column
                    x: 10
                    y: 7
                    width: parent.width - 20
                    spacing: 3
                    Label {
                        text: row.timeLabel
                        color: row.active ? Theme.cyan : Theme.muted
                        font.family: Theme.mono
                        font.pixelSize: 11
                    }
                    WordText {
                        width: parent.width
                        session: panel.session
                        source: row.cueText
                        color: Theme.text
                        font.pixelSize: 15
                        clickEnabled: false
                        onWordClicked: (word, pos) => panel.wordClicked(word, pos, row.index)
                    }
                    Label {
                        width: parent.width
                        visible: row.translation.length > 0
                        text: row.translation
                        color: Theme.translation
                        font.pixelSize: 13
                        wrapMode: Text.Wrap
                    }
                }
            }

            Label {
                anchors.centerIn: parent
                width: parent.width - 40
                visible: list.count === 0
                text: qsTr("No subtitles yet. Pick a track with J, or drop an .srt / .vtt / .ass file here.")
                color: Theme.muted
                wrapMode: Text.Wrap
                horizontalAlignment: Text.AlignHCenter
            }
        }
    }
}
