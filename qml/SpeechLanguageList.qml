pragma ComponentBehavior: Bound
import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
import LangPlayer

// Session speech add-on languages (#250): tap a downloaded language
// to select it; the choice persists and is mirrored in Settings.
ColumnLayout {
    id: root
    property AsrEngine speech
    readonly property bool compactWindow: Window.window ? Window.window.height < 650 : false
    spacing: 8

    Label { text: qsTr("Language"); font.bold: true; color: Theme.cyan }
    Label {
        Layout.fillWidth: true; wrapMode: Text.Wrap; color: Theme.muted
        text: qsTr("Tap a downloaded language to use it. Download a language once (about 35 MB); it stays on this computer and works without internet.")
    }
    AppTextField {
        id: langSearch
        Layout.fillWidth: true
        implicitHeight: 48
        hint: qsTr("Search languages")
    }
    ListView {
        id: langList
        Layout.fillWidth: true
        // Keep the viewport on a row boundary so the bottom edge does not
        // slice the next language into letter fragments.
        readonly property real targetHeight: root.compactWindow ? 190 : 280
        property real snappedHeight: targetHeight
        Layout.preferredHeight: snappedHeight
        clip: true
        snapMode: ListView.SnapToItem

        function visibleLimitHeight() {
            const sceneTop = mapToItem(null, 0, 0).y
            let sceneBottom = mapToItem(null, 0, targetHeight).y
            let p = parent
            while (p) {
                if (p.clip) {
                    const pb = p.mapToItem(null, 0, p.height).y
                    if (pb < sceneBottom)
                        sceneBottom = pb
                }
                p = p.parent
            }
            // A list scrolled out of its parent is not a clipped sliver.
            // Keep its normal height so it is there when the page scrolls to it.
            if (sceneBottom <= sceneTop + 1)
                return targetHeight
            return sceneBottom - sceneTop
        }

        function snapToRows() {
            const top = contentY
            const room = Math.min(targetHeight, visibleLimitHeight())
            const limit = top + room
            let end = -1
            const kids = contentItem.children
            for (let i = 0; i < kids.length; ++i) {
                const row = kids[i]
                if (!row || row.height < 20 || row.width < 20)
                    continue
                const bottom = row.y + row.height
                if (row.y + 0.5 < top)
                    continue
                if (bottom <= limit + 0.5 && bottom > end)
                    end = bottom
            }
            let next = room
            if (contentHeight > 0 && contentHeight <= room + 0.5)
                next = contentHeight
            else if (end > top)
                next = end - top
            else if (room + 0.5 < targetHeight)
                next = 0
            if (Math.abs(snappedHeight - next) > 0.5)
                snappedHeight = next
        }

        onContentYChanged: Qt.callLater(snapToRows)
        onContentHeightChanged: Qt.callLater(snapToRows)
        onTargetHeightChanged: Qt.callLater(snapToRows)
        onCountChanged: Qt.callLater(snapToRows)
        onYChanged: Qt.callLater(snapToRows)
        onHeightChanged: Qt.callLater(snapToRows)

        property var watchedScrollers: []
        function watchScrollParents() {
            let p = parent
            while (p) {
                if (p.contentYChanged && watchedScrollers.indexOf(p) < 0) {
                    p.contentYChanged.connect(snapSoon)
                    watchedScrollers.push(p)
                }
                p = p.parent
            }
        }
        function snapSoon() { Qt.callLater(snapToRows) }
        Component.onCompleted: { watchScrollParents(); Qt.callLater(snapToRows) }
        spacing: 4
        model: root.speech ? root.speech.languages.filter(l => langSearch.text.length === 0 || l.name.toLowerCase().includes(langSearch.text.toLowerCase())) : []
        ScrollBar.vertical: SlimScrollBar {
            id: languageScrollBar
            interactive: true
            visible: size < 1
            width: 6
        }
        delegate: Rectangle {
            id: languageRow
            required property var modelData
            width: Math.max(0, langList.width - 12)
            height: Math.max(56, Math.ceil(rowContent.implicitHeight + 16))
            implicitHeight: Math.max(56, Math.ceil(rowContent.implicitHeight + 16))
            radius: 8
            color: languageRow.modelData.selected ? Theme.activeRow : "transparent"
            border.color: languageRow.modelData.selected ? Theme.cyan : "transparent"

            RowLayout {
                id: rowContent
                anchors.left: parent.left
                anchors.right: parent.right
                anchors.leftMargin: 10
                anchors.rightMargin: 8
                anchors.verticalCenter: parent.verticalCenter
                spacing: 12

                ColumnLayout {
                    Layout.fillWidth: true
                    Layout.minimumWidth: 0
                    Layout.alignment: Qt.AlignVCenter
                    spacing: 3
                    Label {
                        Layout.fillWidth: true
                        Layout.minimumWidth: 0
                        text: languageRow.modelData.name
                        color: Theme.text
                        wrapMode: Text.WrapAtWordBoundaryOrAnywhere
                    }
                    Label {
                        Layout.fillWidth: true
                        Layout.minimumWidth: 0
                        wrapMode: Text.WrapAtWordBoundaryOrAnywhere; color: Theme.muted; font.pixelSize: 12
                        text: (languageRow.modelData.sizeBytes / 1048576).toFixed(0) + " MB"
                              + (languageRow.modelData.downloaded ? qsTr(" · Downloaded") : "")
                              + (languageRow.modelData.alsoIncludes ? qsTr(" · also includes %1").arg(languageRow.modelData.alsoIncludes) : "")
                    }
                }

                RowLayout {
                    Layout.alignment: Qt.AlignVCenter
                    spacing: 4

                    Item {
                        id: primaryAction
                        Layout.preferredWidth: Math.max(downloadButton.implicitWidth, selectButton.implicitWidth, selectedLabel.implicitWidth)
                        Layout.minimumWidth: Layout.preferredWidth
                        Layout.preferredHeight: Math.max(Theme.controlHeight, selectedLabel.implicitHeight)
                        Layout.alignment: Qt.AlignVCenter

                        Label {
                            id: selectedLabel
                            anchors.centerIn: parent
                            text: qsTr("Selected"); color: Theme.green; font.bold: true
                            visible: !!languageRow.modelData.selected
                        }
                        Button {
                            id: selectButton
                            anchors.fill: parent
                            topInset: 0; bottomInset: 0
                            topPadding: 6; bottomPadding: 6
                            leftPadding: 12; rightPadding: 12
                            text: qsTr("Select"); focusPolicy: Qt.NoFocus
                            visible: languageRow.modelData.downloaded && !languageRow.modelData.selected
                            enabled: root.speech && !root.speech.languageBusy && !root.speech.busy
                            onClicked: root.speech.setSelectedLanguage(languageRow.modelData.code)
                        }
                        Button {
                            id: downloadButton
                            anchors.fill: parent
                            topInset: 0; bottomInset: 0
                            topPadding: 6; bottomPadding: 6
                            leftPadding: 12; rightPadding: 12
                            text: qsTr("Download"); focusPolicy: Qt.NoFocus
                            visible: !languageRow.modelData.downloaded
                            enabled: root.speech && !root.speech.languageBusy && !root.speech.busy
                            onClicked: root.speech.downloadLanguage(languageRow.modelData.code)
                        }
                    }
                    Button {
                        topInset: 0; bottomInset: 0
                        topPadding: 6; bottomPadding: 6
                        leftPadding: 8; rightPadding: 8
                        Layout.alignment: Qt.AlignVCenter
                        Layout.preferredHeight: primaryAction.height
                        text: qsTr("Remove"); flat: true; focusPolicy: Qt.NoFocus
                        visible: languageRow.modelData.downloaded
                        enabled: root.speech && !root.speech.languageBusy && !root.speech.busy
                        onClicked: root.speech.removeLanguage(languageRow.modelData.code)
                    }
                }
            }
            MouseArea {
                anchors.fill: parent
                z: -1
                enabled: languageRow.modelData.downloaded && !languageRow.modelData.selected
                onClicked: root.speech.setSelectedLanguage(languageRow.modelData.code)
            }
            Rectangle {
                anchors.left: parent.left
                anchors.right: parent.right
                anchors.bottom: parent.bottom
                anchors.leftMargin: 10
                anchors.rightMargin: 10
                height: 1
                color: Theme.glass
                visible: !languageRow.modelData.selected
            }
        }
    }
}
