pragma ComponentBehavior: Bound
import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
import LangPlayer

Item {
    id: view

    objectName: "learningRoot"

    signal backRequested()

    property Session session
    property string tab: "match" // match, recall, list, weak
    property string page: "main" // main, detail
    property var detailRow: null
    property string listQuery: ""
    property string listStatus: "all"
    property string listSort: "saved"
    property var shownRows: []
    property bool dragging: false
    property var dragId: -1
    property string dragText: ""
    property real dragX: 0
    property real dragY: 0
    property var pendingMeaningId: -1
    property string replayHint: ""

    readonly property int colWord: 148
    readonly property int colStatus: 108
    readonly property int colMatches: 88
    readonly property int colStreak: 64
    readonly property int colSaved: 128
    readonly property int colGo: 24
    readonly property bool matchPage: page === "main" && tab === "match"
    readonly property bool recallPage: page === "main" && tab === "recall"
    readonly property bool listPage: page === "main" && (tab === "list" || tab === "weak")
    readonly property bool detailPage: page === "detail"

    LearningGame {
        id: game
    }

    function escapeHtml(text) {
        return String(text || "").replace(/&/g, "&amp;").replace(/</g, "&lt;").replace(/>/g, "&gt;")
    }

    function highlighted(cue, word) {
        const raw = String(cue || "")
        const target = String(word || "").trim()
        if (target.length === 0 || raw.length === 0)
            return view.escapeHtml(raw)
        const pattern = target.replace(/[.*+?^${}()|[\]\\]/g, "\\$&")
        const re = new RegExp(pattern, "gi")
        let out = ""
        let last = 0
        let match
        while ((match = re.exec(raw)) !== null) {
            out += view.escapeHtml(raw.slice(last, match.index))
            out += "<font color=\"" + Theme.cyan + "\">" + view.escapeHtml(match[0]) + "</font>"
            last = match.index + match[0].length
            if (match[0].length === 0)
                break
        }
        out += view.escapeHtml(raw.slice(last))
        return out
    }

    function statusLabel(status) {
        if (status === "mastered")
            return qsTr("Mastered")
        if (status === "learning")
            return qsTr("Learning")
        return qsTr("New")
    }

    function statusColor(status) {
        if (status === "mastered")
            return Theme.cyan
        if (status === "learning")
            return Theme.green
        return Theme.muted
    }

    function ensureGames() {
        if (view.tab === "match" && game.matchReady && !game.roundActive)
            game.startRound()
        if (view.tab === "recall" && game.recallReady && !game.recallActive && !game.recallComplete)
            game.startRecall()
        view.refreshRows()
        view.syncDetail()
    }

    function refreshRows() {
        const library = game.library || []
        const source = []
        for (let i = 0; i < library.length; ++i)
            source.push(library[i])
        if (view.tab === "weak") {
            source.sort((a, b) => {
                const byWrong = (b.wrongCount || 0) - (a.wrongCount || 0)
                if (byWrong !== 0)
                    return byWrong
                const byAccuracy = (a.accuracy || 0) - (b.accuracy || 0)
                if (byAccuracy !== 0)
                    return byAccuracy
                return String(a.word || "").localeCompare(String(b.word || ""))
            })
        } else if (view.listSort === "word") {
            source.sort((a, b) => String(a.word || "").localeCompare(String(b.word || "")))
        }
        const query = view.listQuery.trim().toLowerCase()
        const filtered = []
        for (let i = 0; i < source.length; ++i) {
            const row = source[i]
            if (view.listStatus !== "all" && row.status !== view.listStatus)
                continue
            if (query.length > 0) {
                const cues = row.cues || []
                let blob = (row.word || "") + "\n" + (row.wordNorm || "") + "\n"
                        + (row.dictDefinition || "") + "\n" + (row.aiContextDefinition || "") + "\n"
                        + (row.snippet || "")
                for (let c = 0; c < cues.length; ++c)
                    blob += "\n" + (cues[c] || "")
                if (!blob.toLowerCase().includes(query))
                    continue
            }
            filtered.push(row)
        }
        view.shownRows = filtered
    }

    function syncDetail() {
        if (view.page !== "detail" || !view.detailRow)
            return
        const id = view.detailRow.id
        const rows = game.library || []
        for (let i = 0; i < rows.length; ++i) {
            if (rows[i].id === id) {
                view.detailRow = rows[i]
                return
            }
        }
    }

    function openDetail(row) {
        if (!row)
            return
        view.detailRow = row
        view.page = "detail"
    }

    function detailCues() {
        const row = view.detailRow
        const cues = row && row.cues ? row.cues : []
        const out = []
        for (let i = 0; i < 5; ++i)
            out.push(cues[i] || "")
        return out
    }

    function recallCue(index) {
        const card = game.recallCard
        if (!card || !card.cues)
            return ""
        return card.cues[index] || ""
    }

    function replayCue() {
        const card = game.recallCard
        const word = card && card.word ? card.word : ""
        if (!word || !view.session || !view.session.lookup) {
            view.replayHint = qsTr("No audio for this line")
            replayTimer.restart()
            return
        }
        view.session.lookup.lookup(word, Settings.studyLang, Settings.nativeLang)
        view.session.lookup.speak()
        view.replayHint = ""
    }

    function leaveOrBack() {
        if (view.page === "detail")
            view.page = "main"
        else
            view.backRequested()
    }

    Component.onCompleted: view.ensureGames()
    onTabChanged: view.ensureGames()
    onListQueryChanged: view.refreshRows()
    onListStatusChanged: view.refreshRows()
    onListSortChanged: view.refreshRows()

    Connections {
        target: game
        function onChanged() { view.ensureGames() }
    }

    Timer {
        id: replayTimer
        interval: 1800
        onTriggered: view.replayHint = ""
    }

    component PillButton: AbstractButton {
        id: pill
        property color fill: "transparent"
        property color lineColor: "transparent"
        property color labelColor: Theme.text
        property color iconColor: labelColor
        property string iconName: ""
        property int iconSize: 16
        property string badge: ""
        focusPolicy: Qt.NoFocus
        hoverEnabled: true
        implicitHeight: 34
        leftPadding: 10
        rightPadding: 10
        opacity: enabled ? 1 : 0.4
        HoverHandler { cursorShape: pill.enabled ? Qt.PointingHandCursor : Qt.ArrowCursor }
        contentItem: Row {
            spacing: 6
            Icon {
                visible: pill.iconName.length > 0
                name: pill.iconName
                size: pill.iconSize
                color: pill.iconColor
                anchors.verticalCenter: parent.verticalCenter
            }
            Label {
                text: pill.text
                color: pill.labelColor
                font.pixelSize: 13
                anchors.verticalCenter: parent.verticalCenter
            }
            Label {
                visible: pill.badge.length > 0
                text: pill.badge
                color: Theme.muted
                font.pixelSize: 12
                anchors.verticalCenter: parent.verticalCenter
            }
        }
        background: Rectangle {
            radius: 8
            color: pill.fill.a === 0 && pill.hovered ? Qt.rgba(1, 1, 1, 0.05) : pill.fill
            border.width: pill.lineColor.a > 0 ? 1 : 0
            border.color: pill.lineColor
        }
    }

    component LearningTabs: Row {
        id: tabs
        property string current: "match"
        property int savedCount: 0
        signal picked(string name)
        spacing: 6

        function styleFill(name) { return tabs.current === name ? Theme.raised : Theme.panel }
        function styleLine(name) { return tabs.current === name ? Theme.cyan : Theme.border }
        function styleText(name) { return tabs.current === name ? Theme.text : Theme.muted }

        PillButton {
            text: qsTr("Match Game")
            iconName: "puzzle"
            fill: tabs.styleFill("match")
            lineColor: tabs.styleLine("match")
            labelColor: tabs.styleText("match")
            onClicked: tabs.picked("match")
        }
        PillButton {
            text: qsTr("Context Recall")
            iconName: "article"
            fill: tabs.styleFill("recall")
            lineColor: tabs.styleLine("recall")
            labelColor: tabs.styleText("recall")
            onClicked: tabs.picked("recall")
        }
        PillButton {
            text: qsTr("Word List")
            iconName: "schedule"
            badge: String(tabs.savedCount)
            fill: tabs.styleFill("list")
            lineColor: tabs.styleLine("list")
            labelColor: tabs.styleText("list")
            onClicked: tabs.picked("list")
        }
        PillButton {
            text: qsTr("Weakest Words")
            iconName: "chart"
            fill: tabs.styleFill("weak")
            lineColor: tabs.styleLine("weak")
            labelColor: tabs.styleText("weak")
            onClicked: tabs.picked("weak")
        }
    }

    component StatusPill: Rectangle {
        id: statusPill
        property string status: "new"
        readonly property bool learning: status === "learning"
        readonly property bool mastered: status === "mastered"
        radius: height / 2
        color: statusPill.mastered ? Qt.rgba(0, 0.75, 1, 0.16)
               : statusPill.learning ? Qt.rgba(0, 0.9, 0.46, 0.16)
               : Theme.raised
        implicitWidth: statusText.implicitWidth + 16
        implicitHeight: 22
        Label {
            id: statusText
            anchors.centerIn: parent
            text: statusPill.mastered ? qsTr("Mastered") : statusPill.learning ? qsTr("Learning") : qsTr("New")
            color: statusPill.mastered ? Theme.cyan : statusPill.learning ? Theme.green : Theme.muted
            font.pixelSize: 11
            font.bold: true
        }
    }

    component DashFrame: Canvas {
        id: frame
        property color stroke: Theme.muted
        property int corner: 8
        antialiasing: true
        onPaint: {
            const ctx = frame.getContext("2d")
            ctx.reset()
            ctx.strokeStyle = frame.stroke
            ctx.lineWidth = 1
            ctx.setLineDash([4, 3])
            ctx.beginPath()
            ctx.roundedRect(0.5, 0.5, Math.max(1, frame.width - 1), Math.max(1, frame.height - 1), frame.corner, frame.corner)
            ctx.stroke()
        }
        onWidthChanged: requestPaint()
        onHeightChanged: requestPaint()
        onStrokeChanged: requestPaint()
    }

    component StatBox: Rectangle {
        id: box
        property string caption: ""
        property string value: ""
        property color valueColor: Theme.text
        property color fill: Theme.panel
        radius: 8
        color: box.fill
        border.color: Theme.border
        border.width: 1
        implicitHeight: 72
        implicitWidth: 88
        Column {
            anchors.centerIn: parent
            spacing: 2
            Label {
                anchors.horizontalCenter: parent.horizontalCenter
                text: box.caption
                color: Theme.muted
                font.pixelSize: 12
            }
            Label {
                anchors.horizontalCenter: parent.horizontalCenter
                text: box.value
                color: box.valueColor
                font.pixelSize: 22
                font.bold: true
            }
        }
    }

    Rectangle {
        anchors.fill: parent
        color: Theme.bg
    }

    Rectangle {
        id: floater
        visible: view.dragging
        x: view.dragX - width / 2
        y: view.dragY - height / 2
        z: 40
        width: 200
        height: 52
        radius: 8
        color: Theme.panel2
        border.color: Theme.cyan
        border.width: 1
        Drag.active: view.dragging
        Drag.keys: ["learning-word"]
        Drag.hotSpot.x: width / 2
        Drag.hotSpot.y: height / 2
        Label {
            anchors.centerIn: parent
            text: view.dragText
            color: Theme.cyan
            font.pixelSize: 16
            font.bold: true
        }
    }

    ColumnLayout {
        anchors.fill: parent
        anchors.margins: 22
        spacing: 14

        Item {
            Layout.fillWidth: true
            implicitHeight: 36

            Row {
                anchors.left: parent.left
                anchors.verticalCenter: parent.verticalCenter
                spacing: 12
                PillButton {
                    text: qsTr("Back")
                    iconName: "back"
                    iconSize: 16
                    fill: Theme.panel
                    lineColor: Theme.border
                    labelColor: Theme.text
                    onClicked: view.leaveOrBack()
                }
                Label {
                    text: qsTr("Learning")
                    font.pixelSize: 26
                    font.bold: true
                    color: Theme.text
                    anchors.verticalCenter: parent.verticalCenter
                }
            }

            LearningTabs {
                anchors.horizontalCenter: parent.horizontalCenter
                anchors.verticalCenter: parent.verticalCenter
                visible: view.page === "main" && view.tab !== "match"
                current: view.tab
                savedCount: game.totalSaved
                onPicked: name => view.tab = name
            }

            Row {
                anchors.right: parent.right
                anchors.verticalCenter: parent.verticalCenter
                spacing: 14
                Row {
                    visible: view.matchPage
                    spacing: 10
                    Label {
                        text: qsTr("Saved")
                        color: Theme.muted
                        font.pixelSize: 13
                        anchors.verticalCenter: parent.verticalCenter
                    }
                    ComboBox {
                        id: rangeBox
                        focusPolicy: Qt.NoFocus
                        implicitWidth: 128
                        implicitHeight: 32
                        model: [
                            { key: "day", label: qsTr("Today") },
                            { key: "week", label: qsTr("Week") },
                            { key: "month", label: qsTr("Month") },
                            { key: "quarter", label: qsTr("Quarter") },
                            { key: "all", label: qsTr("All Time") }
                        ]
                        textRole: "label"
                        currentIndex: 4
                        onActivated: index => game.range = rangeBox.model[index].key
                        contentItem: Text {
                            leftPadding: 12
                            rightPadding: 24
                            text: rangeBox.displayText
                            color: Theme.text
                            font.pixelSize: 13
                            verticalAlignment: Text.AlignVCenter
                            elide: Text.ElideRight
                        }
                        indicator: Canvas {
                            x: rangeBox.width - width - 10
                            y: (rangeBox.height - height) / 2
                            width: 10
                            height: 6
                            onPaint: {
                                const ctx = getContext("2d")
                                ctx.reset()
                                ctx.fillStyle = Theme.muted
                                ctx.beginPath()
                                ctx.moveTo(0, 0)
                                ctx.lineTo(width, 0)
                                ctx.lineTo(width / 2, height)
                                ctx.closePath()
                                ctx.fill()
                            }
                        }
                        background: Rectangle {
                            radius: 8
                            color: Theme.panel
                            border.color: Theme.border
                        }
                    }
                }
                Label {
                    visible: !view.matchPage
                    text: qsTr("Streak %1").arg(game.streak)
                    color: Theme.cyan
                    font.pixelSize: 14
                    font.bold: true
                    anchors.verticalCenter: parent.verticalCenter
                }
                Label {
                    visible: !view.matchPage
                    text: qsTr("Score %1").arg(game.score)
                    color: Theme.amber
                    font.pixelSize: 14
                    font.bold: true
                    anchors.verticalCenter: parent.verticalCenter
                }
            }
        }

        Rectangle {
            visible: view.matchPage
            Layout.fillWidth: true
            implicitHeight: visible ? 42 : 0
            radius: 8
            color: "transparent"
            border.color: Theme.border
            RowLayout {
                anchors.fill: parent
                anchors.leftMargin: 14
                anchors.rightMargin: 14
                spacing: 16
                Label { text: qsTr("Saved %1").arg(game.totalSaved); color: Theme.text; font.pixelSize: 13 }
                Label { text: qsTr("Streak %1").arg(game.streak); color: Theme.cyan; font.pixelSize: 13; font.bold: true }
                Label { text: qsTr("Score %1").arg(game.score); color: Theme.amber; font.pixelSize: 13; font.bold: true }
                Label {
                    text: game.attempts > 0
                          ? qsTr("Accuracy %1%").arg(Math.round(game.accuracy * 100))
                          : qsTr("Accuracy —")
                    color: Theme.text
                    font.pixelSize: 13
                }
                Item { Layout.fillWidth: true }
                Label { text: qsTr("New %1").arg(game.countNew); color: Theme.muted; font.pixelSize: 13 }
                Label { text: qsTr("Learning %1").arg(game.countLearning); color: Theme.green; font.pixelSize: 13 }
                Label { text: qsTr("Mastered %1").arg(game.countMastered); color: Theme.cyan; font.pixelSize: 13 }
            }
        }

        RowLayout {
            visible: view.matchPage
            Layout.fillWidth: true
            spacing: 10
            LearningTabs {
                current: view.tab
                savedCount: game.totalSaved
                onPicked: name => view.tab = name
            }
            Item { Layout.fillWidth: true }
            PillButton {
                text: qsTr("Mixed")
                fill: game.meaningSource === "mixed" ? Theme.raised : "transparent"
                lineColor: game.meaningSource === "mixed" ? Theme.border : "transparent"
                labelColor: game.meaningSource === "mixed" ? Theme.text : Theme.muted
                onClicked: game.meaningSource = "mixed"
            }
            PillButton {
                text: qsTr("AI Context")
                fill: game.meaningSource === "ai" ? Theme.raised : "transparent"
                lineColor: game.meaningSource === "ai" ? Theme.border : "transparent"
                labelColor: game.meaningSource === "ai" ? Theme.text : Theme.muted
                onClicked: game.meaningSource = "ai"
            }
            PillButton {
                text: qsTr("Dictionary")
                fill: game.meaningSource === "dictionary" ? Theme.raised : "transparent"
                lineColor: game.meaningSource === "dictionary" ? Theme.border : "transparent"
                labelColor: game.meaningSource === "dictionary" ? Theme.text : Theme.muted
                onClicked: game.meaningSource = "dictionary"
            }
            PillButton {
                text: qsTr("New 4 Words")
                iconName: "shuffle"
                iconSize: 15
                fill: Theme.panel
                lineColor: Theme.border
                labelColor: Theme.text
                enabled: game.matchReady
                onClicked: game.nextRound()
            }
        }

        RowLayout {
            visible: view.matchPage
            Layout.fillWidth: true
            spacing: 8
            Icon {
                visible: game.matchReady
                name: "spark"
                size: 14
                color: Theme.cyan
            }
            Label {
                Layout.fillWidth: true
                wrapMode: Text.Wrap
                color: Theme.muted
                font.pixelSize: 13
                text: !game.matchReady
                      ? (game.poolCount < 4
                         ? qsTr("Fewer than 4 saved words in this range. Widen the filter, or click words in a subtitle and choose Save word.")
                         : qsTr("Fewer than 4 words in this range have a meaning for this source. Try Mixed, or save more words."))
                      : qsTr("Drag a word tile into its matching definition slot below (or click a word, then click a slot).")
            }
            Label {
                visible: game.roundActive
                text: qsTr("Round %1  ·  %2/%3").arg(game.roundNumber).arg(game.pairedCount).arg(Math.max(game.words.length, 4))
                color: Theme.muted
                font.pixelSize: 13
            }
            Label {
                visible: game.roundActive
                text: qsTr("Paired")
                color: game.roundComplete ? Theme.green : Theme.red
                font.pixelSize: 13
            }
        }

        Item {
            Layout.fillWidth: true
            Layout.fillHeight: true

            Flickable {
                id: matchFlick
                anchors.fill: parent
                visible: view.matchPage && game.roundActive
                clip: true
                contentWidth: width
                contentHeight: matchCol.implicitHeight
                boundsBehavior: Flickable.StopAtBounds
                flickableDirection: Flickable.VerticalFlick
                interactive: !view.dragging && contentHeight > height + 1

                ColumnLayout {
                    id: matchCol
                    width: matchFlick.width
                    spacing: 12

                    Rectangle {
                        Layout.fillWidth: true
                        radius: Theme.radius
                        color: Theme.panel
                        border.color: Theme.border
                        implicitHeight: tileBox.implicitHeight + 24
                        ColumnLayout {
                            id: tileBox
                            x: 12
                            y: 12
                            width: parent.width - 24
                            spacing: 10
                            RowLayout {
                                Layout.fillWidth: true
                                Label {
                                    text: qsTr("Word Tiles (Drag to match)")
                                    color: Theme.muted
                                    font.pixelSize: 12
                                }
                                Item { Layout.fillWidth: true }
                                Label {
                                    text: qsTr("%1 remaining").arg(Math.max(0, game.words.length - game.pairedCount))
                                    color: Theme.muted
                                    font.pixelSize: 12
                                }
                            }
                            RowLayout {
                                id: tileRow
                                Layout.fillWidth: true
                                spacing: 10
                                Repeater {
                                    model: game.words
                                    delegate: Item {
                                        id: tile
                                        required property var modelData
                                        required property int index
                                        Layout.fillWidth: true
                                        implicitHeight: 72
                                        readonly property bool selected: game.selectedWordId === tile.modelData.id
                                                                        || (view.dragging && view.dragId === tile.modelData.id)
                                        readonly property bool flashed: game.wrongFlash && game.wrongWordId === tile.modelData.id

                                        Rectangle {
                                            anchors.fill: parent
                                            radius: 8
                                            color: tile.modelData.locked ? Qt.rgba(0, 0.9, 0.46, 0.16)
                                                   : tile.flashed ? Qt.rgba(0.96, 0.26, 0.21, 0.16)
                                                   : Theme.panel2
                                            border.width: 1
                                            border.color: tile.modelData.locked ? Theme.green
                                                          : tile.flashed ? Theme.red
                                                          : tile.selected ? Theme.cyan
                                                          : "transparent"
                                            RowLayout {
                                                anchors.fill: parent
                                                anchors.leftMargin: 12
                                                anchors.rightMargin: 12
                                                spacing: 8
                                                Icon {
                                                    name: tile.modelData.locked ? "check" : "drag"
                                                    size: 16
                                                    color: tile.modelData.locked ? Theme.green : Theme.muted
                                                }
                                                Label {
                                                    Layout.fillWidth: true
                                                    text: tile.modelData.text
                                                    color: tile.modelData.locked ? Theme.green
                                                           : tile.selected ? Theme.cyan
                                                           : Theme.text
                                                    font.pixelSize: 16
                                                    font.bold: true
                                                    elide: Text.ElideRight
                                                }
                                                Label {
                                                    text: tile.modelData.locked ? qsTr("Paired")
                                                          : tile.selected ? qsTr("Selected")
                                                          : view.statusLabel(tile.modelData.status)
                                                    color: tile.modelData.locked ? Theme.green
                                                           : tile.selected ? Theme.cyan
                                                           : view.statusColor(tile.modelData.status)
                                                    font.pixelSize: 12
                                                    font.bold: true
                                                }
                                            }
                                        }

                                        MouseArea {
                                            id: tileMouse
                                            anchors.fill: parent
                                            enabled: !tile.modelData.locked
                                            preventStealing: true
                                            hoverEnabled: true
                                            cursorShape: Qt.PointingHandCursor
                                            property bool moved: false
                                            property point pressAt
                                            onPressed: mouse => {
                                                moved = false
                                                pressAt = mapToItem(view, mouse.x, mouse.y)
                                                view.pendingMeaningId = -1
                                            }
                                            onPositionChanged: mouse => {
                                                if (!pressed)
                                                    return
                                                const p = mapToItem(view, mouse.x, mouse.y)
                                                if (!moved && Math.hypot(p.x - pressAt.x, p.y - pressAt.y) < 8)
                                                    return
                                                moved = true
                                                view.dragging = true
                                                view.dragId = tile.modelData.id
                                                view.dragText = tile.modelData.text
                                                view.dragX = p.x
                                                view.dragY = p.y
                                            }
                                            onReleased: {
                                                const wordId = tile.modelData.id
                                                const didDrag = moved
                                                if (didDrag)
                                                    floater.Drag.drop()
                                                const meaningId = view.pendingMeaningId
                                                view.pendingMeaningId = -1
                                                view.dragging = false
                                                view.dragId = -1
                                                if (didDrag && meaningId >= 0)
                                                    Qt.callLater(() => game.dropWord(wordId, meaningId))
                                                else
                                                    Qt.callLater(() => game.selectWord(wordId))
                                            }
                                        }
                                    }
                                }
                            }
                        }
                    }

                    GridLayout {
                        Layout.fillWidth: true
                        Layout.preferredHeight: Math.max(280, matchFlick.height - 130)
                        columns: 2
                        columnSpacing: 12
                        rowSpacing: 12
                        Repeater {
                            model: game.meanings
                            delegate: Rectangle {
                                id: slot
                                required property var modelData
                                required property int index
                                Layout.fillWidth: true
                                Layout.fillHeight: true
                                radius: Theme.radius
                                color: slot.modelData.locked ? Qt.rgba(0, 0.9, 0.46, 0.08)
                                       : slot.flashed ? Qt.rgba(0.96, 0.26, 0.21, 0.1)
                                       : Theme.panel
                                border.width: 1
                                border.color: slot.modelData.locked ? Theme.green
                                              : slot.flashed ? Theme.red
                                              : dropZone.containsDrag ? Theme.cyan
                                              : Theme.border
                                readonly property bool flashed: game.wrongFlash && game.wrongMeaningId === slot.modelData.id

                                ColumnLayout {
                                    anchors.fill: parent
                                    anchors.margins: 12
                                    spacing: 10

                                    RowLayout {
                                        Layout.fillWidth: true
                                        visible: !slot.modelData.locked
                                        spacing: 8
                                        Item {
                                            Layout.fillWidth: true
                                            implicitHeight: 32
                                            DashFrame {
                                                anchors.fill: parent
                                                stroke: dropZone.containsDrag ? Theme.cyan : Theme.muted
                                            }
                                            Row {
                                                anchors.centerIn: parent
                                                spacing: 6
                                                Icon {
                                                    name: "download"
                                                    size: 14
                                                    color: dropZone.containsDrag ? Theme.cyan : Theme.muted
                                                    anchors.verticalCenter: parent.verticalCenter
                                                }
                                                Label {
                                                    text: qsTr("Drop word here")
                                                    color: dropZone.containsDrag ? Theme.cyan : Theme.muted
                                                    font.pixelSize: 12
                                                    anchors.verticalCenter: parent.verticalCenter
                                                }
                                            }
                                        }
                                        Label {
                                            text: slot.modelData.source === "ai" ? qsTr("AI Context") : qsTr("Dictionary")
                                            color: Theme.muted
                                            font.pixelSize: 11
                                        }
                                    }

                                    Rectangle {
                                        visible: slot.modelData.locked
                                        Layout.fillWidth: true
                                        implicitHeight: 36
                                        radius: 8
                                        color: Qt.rgba(0, 0.9, 0.46, 0.22)
                                        RowLayout {
                                            anchors.fill: parent
                                            anchors.leftMargin: 10
                                            anchors.rightMargin: 10
                                            spacing: 8
                                            Icon { name: "check"; size: 16; color: Theme.green }
                                            Label {
                                                text: slot.modelData.word
                                                color: Theme.text
                                                font.bold: true
                                                font.pixelSize: 14
                                                elide: Text.ElideRight
                                                Layout.fillWidth: true
                                            }
                                            Label {
                                                text: qsTr("Matched +%1").arg(slot.modelData.points)
                                                color: Theme.green
                                                font.pixelSize: 12
                                                font.bold: true
                                            }
                                        }
                                    }

                                    Label {
                                        Layout.fillWidth: true
                                        Layout.fillHeight: true
                                        text: slot.modelData.text
                                        color: Theme.text
                                        font.pixelSize: 13
                                        wrapMode: Text.Wrap
                                        verticalAlignment: Text.AlignTop
                                    }
                                }

                                DropArea {
                                    id: dropZone
                                    anchors.fill: parent
                                    keys: ["learning-word"]
                                    enabled: !slot.modelData.locked
                                    onDropped: drop => {
                                        view.pendingMeaningId = slot.modelData.id
                                        drop.accept(Qt.CopyAction)
                                    }
                                }
                                TapHandler {
                                    enabled: !slot.modelData.locked && game.selectedWordId >= 0 && !view.dragging
                                    onTapped: game.selectMeaning(slot.modelData.id)
                                }
                            }
                        }
                    }
                }
            }

            Label {
                anchors.fill: parent
                visible: view.recallPage && !game.recallReady
                wrapMode: Text.Wrap
                color: Theme.muted
                font.pixelSize: 16
                verticalAlignment: Text.AlignTop
                text: game.poolCount < 4
                      ? qsTr("Fewer than 4 saved words in this range. Widen the filter, or click words in a subtitle and choose Save word.")
                      : qsTr("Not enough different meanings in this range to build choices. Save a few more words.")
            }

            RowLayout {
                anchors.fill: parent
                visible: view.recallPage && (game.recallActive || game.recallComplete)
                spacing: 16

                Rectangle {
                    Layout.fillWidth: true
                    Layout.fillHeight: true
                    Layout.preferredWidth: 3
                    radius: Theme.radius
                    color: Theme.panel
                    border.color: Theme.border

                    ColumnLayout {
                        anchors.fill: parent
                        anchors.margins: 18
                        spacing: 12

                        RowLayout {
                            Layout.fillWidth: true
                            StatusPill { status: game.recallCard.status || "new" }
                            Label {
                                text: qsTr("Card %1 of %2").arg(game.recallIndex + 1).arg(Math.max(game.recallCount, 1))
                                color: Theme.muted
                                font.pixelSize: 13
                            }
                            Item { Layout.fillWidth: true }
                            PillButton {
                                text: qsTr("Replay Cue")
                                iconName: "play"
                                iconSize: 14
                                fill: Theme.raised
                                lineColor: Theme.border
                                labelColor: Theme.text
                                onClicked: view.replayCue()
                            }
                        }
                        Label {
                            visible: view.replayHint.length > 0
                            text: view.replayHint
                            color: Theme.amber
                            font.pixelSize: 12
                        }
                        Label {
                            Layout.fillWidth: true
                            text: game.recallCard.word || ""
                            color: Theme.text
                            font.pixelSize: 40
                            font.bold: true
                            elide: Text.ElideRight
                        }
                        Label {
                            Layout.fillWidth: true
                            textFormat: Text.StyledText
                            wrapMode: Text.Wrap
                            color: Theme.text
                            font.pixelSize: 16
                            text: "\"" + view.highlighted(game.recallCard.activeCue || "", game.recallCard.word || "") + "\""
                        }

                        ColumnLayout {
                            Layout.fillWidth: true
                            Layout.fillHeight: true
                            spacing: 8
                            Repeater {
                                model: game.recallChoices
                                delegate: AbstractButton {
                                    id: choice
                                    required property var modelData
                                    required property int index
                                    Layout.fillWidth: true
                                    Layout.fillHeight: true
                                    Layout.minimumHeight: 52
                                    focusPolicy: Qt.NoFocus
                                    hoverEnabled: true
                                    readonly property bool picked: index === game.recallPick
                                    readonly property bool showCorrect: game.recallRevealed && choice.modelData.correct
                                    readonly property bool showWrong: game.recallRevealed && choice.picked && !choice.modelData.correct
                                    onClicked: game.pickRecall(index)
                                    background: Rectangle {
                                        radius: 8
                                        border.width: 1
                                        color: choice.showCorrect ? Qt.rgba(0, 0.9, 0.46, 0.14)
                                               : choice.showWrong ? Qt.rgba(0.96, 0.26, 0.21, 0.14)
                                               : choice.picked ? Theme.activeRow
                                               : Theme.bg
                                        border.color: choice.showCorrect ? Theme.green
                                                      : choice.showWrong ? Theme.red
                                                      : choice.picked ? Theme.cyan
                                                      : Theme.border
                                    }
                                    contentItem: Label {
                                        text: choice.modelData.text
                                        color: Theme.text
                                        font.pixelSize: 14
                                        wrapMode: Text.Wrap
                                        verticalAlignment: Text.AlignVCenter
                                        leftPadding: 14
                                        rightPadding: 14
                                    }
                                    HoverHandler { cursorShape: Qt.PointingHandCursor }
                                }
                            }
                        }

                        RowLayout {
                            Layout.fillWidth: true
                            PillButton {
                                text: qsTr("Open Word Details")
                                fill: Theme.bg
                                lineColor: Theme.border
                                labelColor: Theme.text
                                enabled: (game.recallCard.word || "").length > 0
                                onClicked: view.openDetail(game.recallCard)
                            }
                            Item { Layout.fillWidth: true }
                            PillButton {
                                text: game.recallComplete ? qsTr("Continue") : qsTr("Confirm & Next")
                                fill: Theme.cyan
                                labelColor: Theme.bg
                                iconColor: Theme.bg
                                enabled: game.recallComplete || (!game.recallRevealed && game.recallPick >= 0)
                                onClicked: game.recallComplete ? game.nextRecallRound() : game.confirmRecall()
                            }
                        }
                    }
                }

                ColumnLayout {
                    Layout.fillWidth: true
                    Layout.fillHeight: true
                    Layout.preferredWidth: 2
                    spacing: 12

                    Rectangle {
                        Layout.fillWidth: true
                        Layout.fillHeight: true
                        radius: Theme.radius
                        color: Theme.panel
                        border.color: Theme.border
                        ColumnLayout {
                            anchors.fill: parent
                            anchors.margins: 14
                            spacing: 8
                            Label {
                                text: qsTr("Scene Cues (5 Lines)")
                                color: Theme.text
                                font.pixelSize: 16
                                font.bold: true
                            }
                            Repeater {
                                model: 5
                                delegate: Rectangle {
                                    id: cueRow
                                    required property int index
                                    Layout.fillWidth: true
                                    implicitHeight: Math.max(36, cueLine.implicitHeight + 16)
                                    radius: 8
                                    color: index === 2 ? Qt.rgba(0, 0.75, 1, 0.08) : Theme.bg
                                    border.width: 1
                                    border.color: index === 2 ? Theme.cyan : "transparent"
                                    Label {
                                        id: cueLine
                                        anchors.fill: parent
                                        anchors.margins: 8
                                        textFormat: Text.StyledText
                                        wrapMode: Text.Wrap
                                        color: view.recallCue(cueRow.index).length > 0 ? Theme.text : Theme.muted
                                        font.pixelSize: 13
                                        text: view.recallCue(cueRow.index).length > 0
                                              ? view.highlighted(view.recallCue(cueRow.index), game.recallCard.word || "")
                                              : "—"
                                    }
                                }
                            }
                        }
                    }

                    Rectangle {
                        Layout.fillWidth: true
                        radius: Theme.radius
                        color: Theme.panel
                        border.color: Theme.border
                        implicitHeight: progressCol.implicitHeight + 28
                        ColumnLayout {
                            id: progressCol
                            width: parent.width - 28
                            x: 14
                            y: 14
                            spacing: 10
                            RowLayout {
                                Layout.fillWidth: true
                                Label {
                                    text: qsTr("Word Progress")
                                    color: Theme.text
                                    font.pixelSize: 16
                                    font.bold: true
                                }
                                Item { Layout.fillWidth: true }
                                Label {
                                    text: qsTr("%1 in a row").arg(game.recallCard.consecutiveCorrect || 0)
                                    color: Theme.green
                                    font.pixelSize: 13
                                }
                            }
                            RowLayout {
                                Layout.fillWidth: true
                                spacing: 8
                                StatBox {
                                    Layout.fillWidth: true
                                    caption: qsTr("Right")
                                    value: String(game.recallCard.correctCount || 0)
                                    valueColor: Theme.green
                                    fill: Theme.bg
                                }
                                StatBox {
                                    Layout.fillWidth: true
                                    caption: qsTr("Wrong")
                                    value: String(game.recallCard.wrongCount || 0)
                                    valueColor: Theme.red
                                    fill: Theme.bg
                                }
                                StatBox {
                                    Layout.fillWidth: true
                                    caption: qsTr("Streak")
                                    value: Math.min(game.recallCard.consecutiveCorrect || 0, 3) + "/3"
                                    valueColor: Theme.cyan
                                    fill: Theme.bg
                                }
                            }
                        }
                    }
                }
            }

            ColumnLayout {
                anchors.fill: parent
                visible: view.listPage
                spacing: 10

                RowLayout {
                    Layout.fillWidth: true
                    spacing: 8
                    Rectangle {
                        Layout.fillWidth: true
                        Layout.minimumWidth: 140
                        implicitHeight: 36
                        radius: 8
                        color: Theme.panel
                        border.color: Theme.border
                        RowLayout {
                            anchors.fill: parent
                            anchors.leftMargin: 10
                            anchors.rightMargin: 8
                            spacing: 6
                            Icon { name: "search"; size: 16; color: Theme.muted }
                            TextField {
                                id: searchField
                                Layout.fillWidth: true
                                placeholderText: qsTr("Search word, cues, or definition…")
                                color: Theme.text
                                font.pixelSize: 13
                                selectByMouse: true
                                leftPadding: 0
                                rightPadding: 0
                                topPadding: 0
                                bottomPadding: 0
                                background: Item {}
                                onTextChanged: view.listQuery = text
                            }
                        }
                    }
                    PillButton {
                        text: qsTr("All (%1)").arg(game.totalSaved)
                        fill: view.listStatus === "all" ? Theme.raised : "transparent"
                        lineColor: view.listStatus === "all" ? Theme.border : "transparent"
                        labelColor: Theme.text
                        onClicked: view.listStatus = "all"
                    }
                    PillButton {
                        text: qsTr("New (%1)").arg(game.countNew)
                        fill: view.listStatus === "new" ? Theme.raised : "transparent"
                        lineColor: view.listStatus === "new" ? Theme.border : "transparent"
                        labelColor: Theme.muted
                        onClicked: view.listStatus = "new"
                    }
                    PillButton {
                        text: qsTr("Learning (%1)").arg(game.countLearning)
                        fill: view.listStatus === "learning" ? Theme.raised : "transparent"
                        lineColor: view.listStatus === "learning" ? Theme.border : "transparent"
                        labelColor: Theme.green
                        onClicked: view.listStatus = "learning"
                    }
                    PillButton {
                        text: qsTr("Mastered (%1)").arg(game.countMastered)
                        fill: view.listStatus === "mastered" ? Theme.raised : "transparent"
                        lineColor: view.listStatus === "mastered" ? Theme.border : "transparent"
                        labelColor: Theme.cyan
                        onClicked: view.listStatus = "mastered"
                    }
                    ComboBox {
                        id: sortBox
                        visible: view.tab !== "weak"
                        focusPolicy: Qt.NoFocus
                        implicitWidth: 196
                        implicitHeight: 36
                        model: [qsTr("Recently Saved"), qsTr("Word")]
                        currentIndex: view.listSort === "word" ? 1 : 0
                        onActivated: index => view.listSort = index === 1 ? "word" : "saved"
                        contentItem: Text {
                            leftPadding: 12
                            rightPadding: 24
                            text: qsTr("Sort: %1").arg(sortBox.displayText)
                            color: Theme.text
                            font.pixelSize: 13
                            verticalAlignment: Text.AlignVCenter
                            elide: Text.ElideRight
                        }
                        indicator: Canvas {
                            x: sortBox.width - width - 10
                            y: (sortBox.height - height) / 2
                            width: 10
                            height: 6
                            onPaint: {
                                const ctx = getContext("2d")
                                ctx.reset()
                                ctx.fillStyle = Theme.muted
                                ctx.beginPath()
                                ctx.moveTo(0, 0)
                                ctx.lineTo(width, 0)
                                ctx.lineTo(width / 2, height)
                                ctx.closePath()
                                ctx.fill()
                            }
                        }
                        background: Rectangle {
                            radius: 8
                            color: Theme.panel
                            border.color: Theme.border
                        }
                    }
                    Rectangle {
                        visible: view.tab === "weak"
                        implicitWidth: sortLabel.implicitWidth + 24
                        implicitHeight: 36
                        radius: 8
                        color: Theme.panel
                        border.color: Theme.border
                        Label {
                            id: sortLabel
                            anchors.centerIn: parent
                            text: qsTr("Sort: Weakest")
                            color: Theme.text
                            font.pixelSize: 13
                        }
                    }
                }

                RowLayout {
                    Layout.fillWidth: true
                    visible: view.shownRows.length > 0
                    Label { text: qsTr("Word"); color: Theme.muted; font.pixelSize: 12; Layout.preferredWidth: view.colWord }
                    Label { text: qsTr("Subtitle Cue & AI Context"); color: Theme.muted; font.pixelSize: 12; Layout.fillWidth: true }
                    Label { text: qsTr("Status"); color: Theme.muted; font.pixelSize: 12; Layout.preferredWidth: view.colStatus }
                    Label { text: qsTr("Matches (R / W)"); color: Theme.muted; font.pixelSize: 12; Layout.preferredWidth: view.colMatches }
                    Label { text: qsTr("Streak"); color: Theme.muted; font.pixelSize: 12; Layout.preferredWidth: view.colStreak }
                    Label { text: qsTr("Saved At"); color: Theme.muted; font.pixelSize: 12; Layout.preferredWidth: view.colSaved }
                    Item { Layout.preferredWidth: view.colGo }
                }

                Label {
                    visible: view.shownRows.length === 0
                    Layout.fillWidth: true
                    wrapMode: Text.Wrap
                    color: Theme.muted
                    font.pixelSize: 16
                    text: game.totalSaved === 0
                          ? qsTr("No saved words yet. Click a word in a subtitle and choose Save word.")
                          : qsTr("No words match this search.")
                }

                ListView {
                    Layout.fillWidth: true
                    Layout.fillHeight: true
                    visible: view.shownRows.length > 0
                    clip: true
                    model: view.shownRows
                    boundsBehavior: Flickable.StopAtBounds
                    delegate: Rectangle {
                        id: row
                        required property var modelData
                        required property int index
                        width: ListView.view ? ListView.view.width : 0
                        height: 76
                        color: rowHover.hovered ? Theme.activeRow : "transparent"
                        border.width: 0

                        Rectangle {
                            anchors.left: parent.left
                            anchors.right: parent.right
                            anchors.bottom: parent.bottom
                            height: 1
                            color: Theme.border
                        }

                        RowLayout {
                            anchors.fill: parent
                            anchors.leftMargin: 4
                            anchors.rightMargin: 4
                            spacing: 8

                            Column {
                                Layout.preferredWidth: view.colWord
                                Layout.maximumWidth: view.colWord
                                spacing: 2
                                Label {
                                    width: parent.width
                                    text: row.modelData.word || ""
                                    color: Theme.text
                                    font.pixelSize: 15
                                    font.bold: true
                                    elide: Text.ElideRight
                                }
                                Label {
                                    width: parent.width
                                    text: row.modelData.wordNorm || ""
                                    color: Theme.muted
                                    font.pixelSize: 11
                                    elide: Text.ElideRight
                                }
                            }
                            Column {
                                Layout.fillWidth: true
                                spacing: 2
                                Label {
                                    width: parent.width
                                    height: 18
                                    clip: true
                                    textFormat: Text.StyledText
                                    wrapMode: Text.NoWrap
                                    text: view.highlighted(row.modelData.activeCue || "", row.modelData.word || "")
                                    color: Theme.text
                                    font.pixelSize: 13
                                }
                                Label {
                                    width: parent.width
                                    text: row.modelData.snippet || ""
                                    color: Theme.muted
                                    font.pixelSize: 12
                                    elide: Text.ElideRight
                                }
                            }
                            Item {
                                Layout.preferredWidth: view.colStatus
                                StatusPill {
                                    anchors.verticalCenter: parent.verticalCenter
                                    status: row.modelData.status || "new"
                                }
                            }
                            Label {
                                Layout.preferredWidth: view.colMatches
                                textFormat: Text.StyledText
                                text: "<font color=\"" + Theme.green + "\">" + (row.modelData.correctCount || 0)
                                      + "</font> / <font color=\"" + Theme.red + "\">" + (row.modelData.wrongCount || 0) + "</font>"
                                font.pixelSize: 13
                            }
                            Label {
                                Layout.preferredWidth: view.colStreak
                                text: String(row.modelData.consecutiveCorrect || 0)
                                color: (row.modelData.consecutiveCorrect || 0) > 0 ? Theme.cyan : Theme.muted
                                font.pixelSize: 13
                                font.bold: true
                            }
                            Label {
                                Layout.preferredWidth: view.colSaved
                                text: row.modelData.savedLabel || ""
                                color: Theme.muted
                                font.pixelSize: 12
                                elide: Text.ElideRight
                            }
                            Icon {
                                Layout.preferredWidth: view.colGo
                                name: "chevron"
                                size: 18
                                color: Theme.muted
                            }
                        }

                        HoverHandler { id: rowHover; cursorShape: Qt.PointingHandCursor }
                        TapHandler { onTapped: view.openDetail(row.modelData) }
                    }
                }
            }

            Flickable {
                id: detailFlick
                anchors.fill: parent
                visible: view.detailPage
                clip: true
                contentWidth: width
                contentHeight: detailCol.implicitHeight
                boundsBehavior: Flickable.StopAtBounds

                ColumnLayout {
                    id: detailCol
                    width: Math.min(detailFlick.width, 880)
                    spacing: 14

                    RowLayout {
                        Layout.fillWidth: true
                        Label {
                            text: view.detailRow ? (view.detailRow.word || "") : ""
                            color: Theme.text
                            font.pixelSize: 36
                            font.bold: true
                            elide: Text.ElideRight
                            Layout.fillWidth: true
                        }
                        StatusPill {
                            visible: view.detailRow
                            status: view.detailRow ? (view.detailRow.status || "new") : "new"
                        }
                        Label {
                            text: view.detailRow ? (view.detailRow.savedLabel || "") : ""
                            color: Theme.muted
                            font.pixelSize: 13
                        }
                    }
                    Label {
                        text: view.detailRow ? (view.detailRow.wordNorm || "") : ""
                        color: Theme.muted
                        font.pixelSize: 13
                    }
                    Label {
                        text: qsTr("Scene cues")
                        color: Theme.muted
                        font.pixelSize: 12
                    }
                    Repeater {
                        model: view.detailCues()
                        delegate: Rectangle {
                            id: detailCue
                            required property var modelData
                            required property int index
                            Layout.fillWidth: true
                            implicitHeight: detailCueText.implicitHeight + 18
                            radius: 8
                            color: index === 2 ? Qt.rgba(0, 0.75, 1, 0.08) : Theme.panel
                            border.width: 1
                            border.color: index === 2 ? Theme.cyan : Theme.border
                            RowLayout {
                                anchors.fill: parent
                                anchors.margins: 10
                                Label {
                                    text: index === 2 ? qsTr("Line 3") : String(index + 1)
                                    color: index === 2 ? Theme.cyan : Theme.muted
                                    font.pixelSize: 11
                                    font.bold: index === 2
                                    Layout.preferredWidth: 52
                                }
                                Label {
                                    id: detailCueText
                                    Layout.fillWidth: true
                                    textFormat: Text.StyledText
                                    wrapMode: Text.Wrap
                                    color: String(detailCue.modelData || "").length > 0 ? Theme.text : Theme.muted
                                    font.pixelSize: 14
                                    text: String(detailCue.modelData || "").length > 0
                                          ? view.highlighted(detailCue.modelData, view.detailRow ? view.detailRow.word : "")
                                          : "—"
                                }
                            }
                        }
                    }

                    Rectangle {
                        Layout.fillWidth: true
                        radius: Theme.radius
                        color: Theme.panel
                        border.color: Theme.border
                        implicitHeight: dictBlock.implicitHeight + 28
                        ColumnLayout {
                            id: dictBlock
                            width: parent.width - 28
                            x: 14
                            y: 14
                            spacing: 6
                            Label { text: qsTr("Dictionary"); color: Theme.muted; font.pixelSize: 12 }
                            Label {
                                Layout.fillWidth: true
                                wrapMode: Text.Wrap
                                font.pixelSize: 14
                                color: view.detailRow && (view.detailRow.dictDefinition || "").length > 0 ? Theme.text : Theme.muted
                                text: view.detailRow && (view.detailRow.dictDefinition || "").length > 0
                                      ? view.detailRow.dictDefinition
                                      : qsTr("No dictionary definition saved.")
                            }
                        }
                    }
                    Rectangle {
                        Layout.fillWidth: true
                        radius: Theme.radius
                        color: Theme.panel
                        border.color: Theme.border
                        implicitHeight: aiBlock.implicitHeight + 28
                        ColumnLayout {
                            id: aiBlock
                            width: parent.width - 28
                            x: 14
                            y: 14
                            spacing: 6
                            Label { text: qsTr("Context AI"); color: Theme.muted; font.pixelSize: 12 }
                            Label {
                                Layout.fillWidth: true
                                wrapMode: Text.Wrap
                                font.pixelSize: 14
                                color: view.detailRow && (view.detailRow.aiContextDefinition || "").length > 0 ? Theme.text : Theme.muted
                                text: view.detailRow && (view.detailRow.aiContextDefinition || "").length > 0
                                      ? view.detailRow.aiContextDefinition
                                      : qsTr("No Context AI meaning saved.")
                            }
                        }
                    }
                    RowLayout {
                        Layout.fillWidth: true
                        spacing: 10
                        StatBox {
                            Layout.fillWidth: true
                            caption: qsTr("Right")
                            value: String(view.detailRow ? (view.detailRow.correctCount || 0) : 0)
                            valueColor: Theme.green
                        }
                        StatBox {
                            Layout.fillWidth: true
                            caption: qsTr("Wrong")
                            value: String(view.detailRow ? (view.detailRow.wrongCount || 0) : 0)
                            valueColor: Theme.red
                        }
                        StatBox {
                            Layout.fillWidth: true
                            caption: qsTr("Streak")
                            value: view.detailRow
                                   ? (Math.min(view.detailRow.consecutiveCorrect || 0, 3) + "/3")
                                   : "0/3"
                            valueColor: Theme.cyan
                        }
                        StatBox {
                            Layout.fillWidth: true
                            caption: qsTr("In a row")
                            value: String(view.detailRow ? (view.detailRow.consecutiveCorrect || 0) : 0)
                            valueColor: Theme.text
                        }
                    }
                }
            }
        }
    }
}
