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
    property bool pendingReturn: false
    property var dragFromMeaning: -1
    property string replayHint: ""
    // Word whose subtitle cues the Cues section shows (clicked, selected, or dragged).
    property var cueWordId: -1

    readonly property int colWord: 148
    readonly property int colStatus: 108
    readonly property int colMatches: 88
    readonly property int colStreak: 64
    readonly property int colSaved: 128
    readonly property int colGo: 24
    readonly property bool matchPage: page === "main" && tab === "match"
    readonly property bool recallPage: page === "main" && tab === "recall"
    readonly property bool listPage: page === "main" && (tab === "list")
    readonly property bool statsPage: page === "main" && tab === "stats"
    readonly property bool detailPage: page === "detail"

    LearningGame {
        id: game
    }

    function escapeHtml(text) {
        return String(text || "").replace(/&/g, "&amp;").replace(/</g, "&lt;").replace(/>/g, "&gt;")
    }

    function highlighted(cue, word, color) {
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
            out += "<font color=\"" + (color || Theme.cyan) + "\">" + view.escapeHtml(match[0]) + "</font>"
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
        if (view.cueWordId >= 0 && !view.cueWord())
            view.cueWordId = -1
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
        if (view.listStatus === "weak") {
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
            if (view.listStatus === "weak" && !(row.wrongCount > 0)) continue
            if (view.listStatus !== "all" && view.listStatus !== "weak" && row.status !== view.listStatus)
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

    // The Match Game is the one colourful screen: one colour per word tile.
    function tileColor(index) {
        const colors = ["#2f80ed", "#9b51e0", "#f2994a", "#00a676"]
        return colors[Math.abs(index) % colors.length]
    }

    function tileSoft(index) {
        const colors = [[47, 128, 237], [155, 81, 224], [242, 153, 74], [0, 166, 118]]
        const c = colors[Math.abs(index) % colors.length]
        return Qt.rgba(c[0] / 255, c[1] / 255, c[2] / 255, 0.18)
    }

    function wordIndex(id) {
        const words = game.words || []
        for (let i = 0; i < words.length; ++i)
            if (words[i].id === id)
                return i
        return 0
    }

    function cueWord() {
        const words = game.words || []
        for (let i = 0; i < words.length; ++i)
            if (words[i].id === view.cueWordId)
                return words[i]
        return null
    }

    // Non-empty cue lines of the selected word, the saved line marked active.
    function cueLines() {
        const word = view.cueWord()
        const cues = word && word.cues ? word.cues : []
        const out = []
        for (let i = 0; i < cues.length; ++i)
            if (String(cues[i] || "").trim().length > 0)
                out.push({ text: cues[i], active: i === 2 })
        return out
    }

    // Game text size chosen beside the language picker (Settings.gameFontScale).
    // Font size only: A-/A+ must never change the layout or card sizes.
    function scaled(base) {
        return Math.round(base * Settings.gameFontScale)
    }

    function showCues(id) {
        view.cueWordId = id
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
        property int labelSize: 13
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
                font.pixelSize: pill.labelSize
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
            color: pill.fill.a === 0 && pill.hovered ? Theme.hoverWash : pill.fill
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

        function styleFill(name) { return tabs.current === name ? Theme.glassStrong : Theme.glass }
        function styleLine(name) { return "transparent" }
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
            text: qsTr("Stats")
            iconName: "chart"
            fill: tabs.styleFill("stats")
            lineColor: tabs.styleLine("stats")
            labelColor: tabs.styleText("stats")
            onClicked: tabs.picked("stats")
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

    // Speak action shown right beside a word. Uses Qt text-to-speech.
    component SpeakButton: IconButton {
        id: speakButton
        property string word: ""
        iconName: "volume"
        iconSize: 16
        visible: word.length > 0
        tip: qsTr("Speak")
        onClicked: {
            if (view.session && view.session.lookup)
                view.session.lookup.speakWord(speakButton.word, Settings.studyLang)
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
        width: Math.min(340, Math.max(170, floaterLabel.implicitWidth + 36))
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
            id: floaterLabel
            anchors.fill: parent
            anchors.leftMargin: 12
            anchors.rightMargin: 12
            horizontalAlignment: Text.AlignHCenter
            verticalAlignment: Text.AlignVCenter
            text: view.dragText
            color: Theme.text
            font.pixelSize: view.scaled(18)
            font.bold: true
            fontSizeMode: Text.Fit
            minimumPixelSize: 11
            elide: Text.ElideRight
        }
    }

    ColumnLayout {
        anchors.fill: parent
        anchors.margins: 22
        spacing: 14

        Item {
            Layout.fillWidth: true
            implicitHeight: 36

            LearningTabs {
                anchors.left: parent.left
                anchors.verticalCenter: parent.verticalCenter
                visible: view.page === "main"
                current: view.tab
                savedCount: game.totalSaved
                onPicked: name => view.tab = name
            }

            Row {
                anchors.right: parent.right
                anchors.verticalCenter: parent.verticalCenter
                spacing: 14
                PlainComboBox {
                    id: languageBox
                    visible: view.page === "main"
                    focusPolicy: Qt.NoFocus
                    implicitWidth: 160
                    implicitHeight: 32
                    anchors.verticalCenter: parent.verticalCenter
                    model: game.languageChoices
                    textRole: "name"
                    valueRole: "code"
                    function syncIndex() {
                        const choices = game.languageChoices || []
                        let idx = choices.findIndex(m => m.code === game.languageFilter)
                        if (idx < 0)
                            idx = 0
                        currentIndex = idx
                    }
                    Component.onCompleted: syncIndex()
                    onActivated: index => {
                        const choices = game.languageChoices || []
                        if (index >= 0 && index < choices.length)
                            game.languageFilter = choices[index].code
                    }
                    Connections {
                        target: game
                        function onChanged() { languageBox.syncIndex() }
                    }
                }
                Row {
                    // Game interface only: Match Game and Context Recall.
                    visible: view.matchPage || view.recallPage
                    spacing: 6
                    anchors.verticalCenter: parent.verticalCenter
                    Label {
                        text: qsTr("Text")
                        color: Theme.muted
                        font.pixelSize: 13
                        anchors.verticalCenter: parent.verticalCenter
                    }
                    PillButton {
                        text: "A−"
                        labelSize: 13
                        implicitHeight: 32
                        fill: Theme.glass
                        labelColor: Theme.text
                        enabled: Settings.gameFontScale > 0.81
                        onClicked: Settings.gameFontScale = Math.round((Settings.gameFontScale - 0.1) * 10) / 10
                    }
                    Label {
                        text: Math.round(Settings.gameFontScale * 100) + "%"
                        color: Theme.muted
                        font.pixelSize: 12
                        width: 38
                        horizontalAlignment: Text.AlignHCenter
                        anchors.verticalCenter: parent.verticalCenter
                    }
                    PillButton {
                        text: "A+"
                        labelSize: 15
                        implicitHeight: 32
                        fill: Theme.glass
                        labelColor: Theme.text
                        enabled: Settings.gameFontScale < 1.39
                        onClicked: Settings.gameFontScale = Math.round((Settings.gameFontScale + 0.1) * 10) / 10
                    }
                }
                Row {
                    visible: view.matchPage
                    spacing: 10
                    Label {
                        text: qsTr("Saved")
                        color: Theme.muted
                        font.pixelSize: 13
                        anchors.verticalCenter: parent.verticalCenter
                    }
                    PlainComboBox {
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
                        Component.onCompleted: currentIndex = Math.max(0, model.findIndex(m => m.key === game.range))
                        onActivated: index => game.range = rangeBox.model[index].key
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

        Item {
            Layout.fillWidth: true
            Layout.fillHeight: true

            Flickable {
                id: matchFlick
                anchors.fill: parent
                visible: view.matchPage && game.roundActive
                clip: true
                contentWidth: width
                contentHeight: matchCol.height
                boundsBehavior: Flickable.StopAtBounds
                flickableDirection: Flickable.VerticalFlick
                interactive: !view.dragging && contentHeight > height + 1

                GridLayout {
                    id: matchCol
                    width: matchFlick.width
                    // Use the full game area: option cards below stretch into
                    // the leftover space instead of leaving it empty. On a
                    // short window the implicit height wins and it scrolls.
                    height: Math.max(matchFlick.height, implicitHeight)
                    columns: matchFlick.width > 1020 ? 2 : 1
                    columnSpacing: 14
                    rowSpacing: 14

                    ColumnLayout {
                        id: gameSection
                        Layout.fillWidth: true
                        Layout.fillHeight: true
                        Layout.alignment: Qt.AlignTop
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
                            GridLayout {
                                id: tileRow
                                Layout.fillWidth: true
                                columns: matchFlick.width < 560 ? 1 : 2
                                columnSpacing: 12
                                rowSpacing: 12
                                Repeater {
                                    model: game.words
                                    delegate: Item {
                                        id: tile
                                        required property var modelData
                                        required property int index
                                        Layout.fillWidth: true
                                        implicitHeight: 78
                                        readonly property bool selected: game.selectedWordId === tile.modelData.id
                                                                        || (view.dragging && view.dragId === tile.modelData.id)
                                        readonly property bool flashed: game.wrongFlash && game.wrongWordId === tile.modelData.id
                                        readonly property bool placed: tile.modelData.placed === true

                                        Rectangle {
                                            anchors.fill: parent
                                            radius: 14
                                            visible: !tile.placed
                                            color: tile.flashed ? Qt.rgba(0.96, 0.26, 0.21, 0.18)
                                                   : view.tileSoft(tile.index)
                                            border.width: tile.selected ? 3 : 2
                                            border.color: tile.flashed ? "#eb5757" : view.tileColor(tile.index)
                                            RowLayout {
                                                anchors.fill: parent
                                                anchors.leftMargin: 12
                                                anchors.rightMargin: 12
                                                spacing: 8
                                                Icon {
                                                    name: tile.modelData.locked ? "check" : "drag"
                                                    size: 16
                                                    color: view.tileColor(tile.index)
                                                }
                                                Label {
                                                    id: tileWordLabel
                                                    Layout.fillWidth: true
                                                    Layout.rightMargin: tileSpeak.visible ? tileSpeak.width + 4 : 0
                                                    horizontalAlignment: Text.AlignHCenter
                                                    verticalAlignment: Text.AlignVCenter
                                                    Layout.preferredHeight: 36
                                                    text: tile.modelData.text
                                                    color: Theme.text
                                                    font.pixelSize: view.scaled(23)
                                                    font.bold: true
                                                    fontSizeMode: Text.Fit
                                                    minimumPixelSize: 11
                                                    elide: Text.ElideRight
                                                }
                                                Label {
                                                    text: tile.modelData.locked ? qsTr("Paired")
                                                          : tile.selected ? qsTr("Selected")
                                                          : view.statusLabel(tile.modelData.status)
                                                    color: view.tileColor(tile.index)
                                                    font.pixelSize: 12
                                                    font.bold: true
                                                }
                                            }
                                        }

                                        DashFrame {
                                            anchors.fill: parent
                                            visible: tile.placed
                                            stroke: tileDrop.containsDrag ? Theme.cyan : Theme.border
                                        }
                                        DropArea {
                                            id: tileDrop
                                            anchors.fill: parent
                                            keys: ["learning-word"]
                                            onDropped: drop => {
                                                view.pendingReturn = true
                                                drop.accept(Qt.CopyAction)
                                            }
                                        }

                                        MouseArea {
                                            id: tileMouse
                                            anchors.fill: parent

                                        SpeakButton {
                                            id: tileSpeak
                                            word: tile.placed ? "" : (tile.modelData.text || "")
                                            z: 3
                                            anchors.verticalCenter: parent.verticalCenter
                                            // Right beside the word text (the word is left-aligned in its label).
                                            x: tileWordLabel.mapToItem(tile, (tileWordLabel.width + Math.min(tileWordLabel.implicitWidth, tileWordLabel.width)) / 2, 0).x + 4
                                        }
                                            enabled: !tile.placed
                                            preventStealing: true
                                            hoverEnabled: true
                                            cursorShape: Qt.PointingHandCursor
                                            property bool moved: false
                                            property point pressAt
                                            onPressed: mouse => {
                                                moved = false
                                                pressAt = mapToItem(view, mouse.x, mouse.y)
                                                view.pendingMeaningId = -1
                                                view.pendingReturn = false
                                                view.dragFromMeaning = -1
                                                view.showCues(tile.modelData.id)
                                            }
                                            onPositionChanged: mouse => {
                                                if (!pressed || tile.modelData.locked)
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
                                                view.pendingReturn = false
                                                view.dragging = false
                                                view.dragId = -1
                                                if (didDrag && meaningId >= 0)
                                                    Qt.callLater(() => game.dropWord(wordId, meaningId))
                                                else if (!didDrag && !tile.modelData.locked)
                                                    Qt.callLater(() => game.selectWord(wordId))
                                            }
                                        }
                                    }
                                }
                            }
                        }
                    }

                    GridLayout {
                        id: meaningGrid
                        Layout.fillWidth: true
                        Layout.fillHeight: true
                        Layout.minimumHeight: Math.max(264, Math.ceil(game.meanings.length / columns) * 138)
                        columns: matchFlick.width < 560 ? 1 : 2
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
                                color: slot.flashed ? Qt.rgba(0.96, 0.26, 0.21, 0.1) : Theme.panel
                                border.width: dropZone.containsDrag ? 2 : 1
                                border.color: slot.flashed ? "#eb5757"
                                              : dropZone.containsDrag ? view.tileColor(view.wordIndex(view.dragId))
                                              : Theme.border
                                readonly property bool flashed: game.wrongFlash && game.wrongMeaningId === slot.modelData.id

                                ColumnLayout {
                                    anchors.fill: parent
                                    anchors.margins: 12
                                    spacing: 10

                                    RowLayout {
                                        Layout.fillWidth: true
                                        visible: !slot.modelData.locked && !(slot.modelData.placedWordId >= 0)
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
                                            text: slot.modelData.source === "ai" ? qsTr("AI Content") : qsTr("Dictionary")
                                            color: Theme.muted
                                            font.pixelSize: 11
                                        }
                                    }

                                    Rectangle {
                                        id: placedBox
                                        visible: !slot.modelData.locked && slot.modelData.placedWordId >= 0
                                        Layout.fillWidth: true
                                        implicitHeight: 52
                                        radius: 12
                                        readonly property bool wrong: game.wrongFlash
                                                                      && game.wrongMeaningIds.indexOf(slot.modelData.id) >= 0
                                        readonly property int wordIdx: view.wordIndex(slot.modelData.placedWordId)
                                        color: placedBox.wrong ? Qt.rgba(0.96, 0.26, 0.21, 0.16)
                                               : view.tileSoft(placedBox.wordIdx)
                                        border.width: 2
                                        border.color: placedBox.wrong ? "#eb5757" : view.tileColor(placedBox.wordIdx)
                                        RowLayout {
                                            anchors.fill: parent
                                            anchors.leftMargin: 10
                                            anchors.rightMargin: 10
                                            spacing: 8
                                            Icon { name: "drag"; size: 18; color: view.tileColor(placedBox.wordIdx) }
                                            Label {
                                                id: placedWordLabel
                                                text: slot.modelData.placedWord || ""
                                                Layout.fillWidth: true
                                                Layout.preferredHeight: 32
                                                verticalAlignment: Text.AlignVCenter
                                                color: placedBox.wrong ? "#eb5757" : Theme.text
                                                font.bold: true
                                                font.pixelSize: view.scaled(20)
                                                fontSizeMode: Text.Fit
                                                minimumPixelSize: 11
                                                elide: Text.ElideRight
                                            }
                                            Item { Layout.fillWidth: true }
                                            Label {
                                                visible: placedBox.wrong
                                                text: qsTr("Not matched")
                                                color: "#eb5757"
                                                font.pixelSize: 12
                                                font.bold: true
                                            }
                                        }
                                        MouseArea {
                                            id: placedMouse
                                            anchors.fill: parent
                                        SpeakButton {
                                            id: placedSpeak
                                            word: slot.modelData.placedWord || ""
                                            z: 3
                                            anchors.verticalCenter: parent.verticalCenter
                                            x: placedWordLabel.mapToItem(placedBox, Math.min(placedWordLabel.implicitWidth, placedWordLabel.width), 0).x + 6
                                        }
                                            preventStealing: true
                                            hoverEnabled: true
                                            cursorShape: Qt.OpenHandCursor
                                            property bool moved: false
                                            property point pressAt
                                            onPressed: mouse => {
                                                moved = false
                                                pressAt = mapToItem(view, mouse.x, mouse.y)
                                                view.pendingMeaningId = -1
                                                view.pendingReturn = false
                                                view.dragFromMeaning = slot.modelData.id
                                                view.showCues(slot.modelData.placedWordId)
                                            }
                                            onPositionChanged: mouse => {
                                                if (!pressed)
                                                    return
                                                const p = mapToItem(view, mouse.x, mouse.y)
                                                if (!moved && Math.hypot(p.x - pressAt.x, p.y - pressAt.y) < 8)
                                                    return
                                                moved = true
                                                view.dragging = true
                                                view.dragId = slot.modelData.placedWordId
                                                view.dragText = slot.modelData.placedWord || ""
                                                view.dragX = p.x
                                                view.dragY = p.y
                                            }
                                            onReleased: {
                                                const wordId = slot.modelData.placedWordId
                                                if (moved)
                                                    floater.Drag.drop()
                                                const meaningId = view.pendingMeaningId
                                                const back = view.pendingReturn
                                                view.pendingMeaningId = -1
                                                view.pendingReturn = false
                                                view.dragFromMeaning = -1
                                                view.dragging = false
                                                view.dragId = -1
                                                if (moved && meaningId >= 0)
                                                    Qt.callLater(() => game.dropWord(wordId, meaningId))
                                                else if (moved && back)
                                                    Qt.callLater(() => game.unplaceWord(wordId))
                                            }
                                        }
                                    }

                                    Rectangle {
                                        id: lockedBox
                                        visible: slot.modelData.locked
                                        Layout.fillWidth: true
                                        implicitHeight: 52
                                        radius: 12
                                        readonly property int wordIdx: view.wordIndex(slot.modelData.id)
                                        color: view.tileSoft(lockedBox.wordIdx)
                                        border.width: 2
                                        border.color: view.tileColor(lockedBox.wordIdx)
                                        RowLayout {
                                            anchors.fill: parent
                                            anchors.leftMargin: 10
                                            anchors.rightMargin: 10
                                            spacing: 8
                                            Icon { name: "check"; size: 18; color: view.tileColor(lockedBox.wordIdx) }
                                            Label {
                                                text: slot.modelData.word
                                                Layout.fillWidth: true
                                                Layout.preferredHeight: 32
                                                verticalAlignment: Text.AlignVCenter
                                                color: Theme.text
                                                font.bold: true
                                                font.pixelSize: view.scaled(20)
                                                fontSizeMode: Text.Fit
                                                minimumPixelSize: 11
                                                elide: Text.ElideRight
                                            }
                                            SpeakButton { word: slot.modelData.word || "" }
                                            Item { Layout.fillWidth: true }
                                            Label {
                                                text: qsTr("Matched +%1").arg(slot.modelData.points)
                                                color: view.tileColor(lockedBox.wordIdx)
                                                font.pixelSize: 12
                                                font.bold: true
                                            }
                                        }
                                    }

                                    Flickable {
                                        id: defFlick
                                        Layout.fillWidth: true
                                        Layout.fillHeight: true
                                        clip: true
                                        contentWidth: width
                                        contentHeight: defLabel.implicitHeight
                                        boundsBehavior: Flickable.StopAtBounds
                                        ScrollBar.vertical: ScrollBar { policy: defFlick.contentHeight > defFlick.height ? ScrollBar.AlwaysOn : ScrollBar.AlwaysOff; width: 6 }
                                        Label {
                                            id: defLabel
                                            width: defFlick.width - 10
                                            text: slot.modelData.text
                                            color: Theme.text
                                            font.pixelSize: view.scaled(17)
                                            wrapMode: Text.Wrap
                                        }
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
                                    enabled: slot.modelData.locked && !view.dragging
                                    onTapped: view.showCues(slot.modelData.id)
                                }
                                TapHandler {
                                    enabled: !slot.modelData.locked && !view.dragging
                                             && (game.selectedWordId >= 0 || slot.modelData.placedWordId >= 0)
                                    onTapped: {
                                        if (game.selectedWordId >= 0)
                                            game.selectMeaning(slot.modelData.id)
                                        else {
                                            view.showCues(slot.modelData.placedWordId)
                                            game.selectWord(slot.modelData.placedWordId)
                                        }
                                    }
                                }
                            }
                        }
                    }

                    } // gameSection

                    // Cues section: the selected word's subtitle lines, shown cleanly.
                    Rectangle {
                        id: cuesSection
                        Layout.fillWidth: matchFlick.width <= 1020
                        Layout.preferredWidth: 360
                        Layout.fillHeight: true
                        Layout.alignment: Qt.AlignTop
                        Layout.minimumHeight: 220
                        radius: Theme.radius
                        color: Theme.panel
                        border.color: Theme.border

                        ColumnLayout {
                            anchors.fill: parent
                            anchors.margins: 16
                            spacing: 12

                            RowLayout {
                                Layout.fillWidth: true
                                spacing: 8
                                Label {
                                    text: qsTr("Cues")
                                    color: Theme.muted
                                    font.pixelSize: 12
                                    font.bold: true
                                }
                                Item { Layout.fillWidth: true }
                                Rectangle {
                                    visible: view.cueWord() !== null
                                    implicitWidth: 12
                                    implicitHeight: 12
                                    radius: 6
                                    color: view.tileColor(view.wordIndex(view.cueWordId))
                                }
                            }

                            Label {
                                visible: view.cueWord() === null
                                Layout.fillWidth: true
                                wrapMode: Text.Wrap
                                color: Theme.muted
                                font.pixelSize: 15
                                text: qsTr("Tap a word to see the lines it came from.")
                            }

                            Label {
                                visible: view.cueWord() !== null
                                Layout.fillWidth: true
                                text: view.cueWord() ? view.cueWord().text : ""
                                color: view.tileColor(view.wordIndex(view.cueWordId))
                                font.pixelSize: view.scaled(26)
                                font.bold: true
                                fontSizeMode: Text.Fit
                                minimumPixelSize: 12
                                Layout.preferredHeight: 38
                                verticalAlignment: Text.AlignVCenter
                                elide: Text.ElideRight
                            }

                            Repeater {
                                model: view.cueLines()
                                delegate: Rectangle {
                                    id: matchCueRow
                                    required property var modelData
                                    Layout.fillWidth: true
                                    implicitHeight: cueText.implicitHeight + 20
                                    radius: 10
                                    color: matchCueRow.modelData.active
                                           ? view.tileSoft(view.wordIndex(view.cueWordId))
                                           : "transparent"
                                    Label {
                                        id: cueText
                                        x: 12
                                        y: 10
                                        width: parent.width - 24
                                        wrapMode: Text.Wrap
                                        textFormat: Text.RichText
                                        color: matchCueRow.modelData.active ? Theme.text : Theme.muted
                                        font.pixelSize: view.scaled(matchCueRow.modelData.active ? 16 : 14)
                                        text: view.highlighted(matchCueRow.modelData.text,
                                                               view.cueWord() ? view.cueWord().text : "",
                                                               view.tileColor(view.wordIndex(view.cueWordId)))
                                    }
                                }
                            }

                            Label {
                                visible: view.cueWord() !== null && view.cueLines().length === 0
                                Layout.fillWidth: true
                                wrapMode: Text.Wrap
                                color: Theme.muted
                                font.pixelSize: 14
                                text: qsTr("No lines saved with this word.")
                            }

                            Item { Layout.fillHeight: true }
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
                        RowLayout {
                            Layout.fillWidth: true
                            spacing: 8
                            Label {
                                text: game.recallCard.word || ""
                                color: Theme.text
                                font.pixelSize: view.scaled(40)
                                font.bold: true
                                fontSizeMode: Text.Fit
                                minimumPixelSize: 14
                                verticalAlignment: Text.AlignVCenter
                                elide: Text.ElideRight
                                Layout.fillWidth: true
                                Layout.preferredHeight: 54
                            }
                            SpeakButton { iconSize: 22; word: game.recallCard.word || "" }
                            Item { Layout.fillWidth: true }
                        }
                        Label {
                            Layout.fillWidth: true
                            textFormat: Text.StyledText
                            wrapMode: Text.Wrap
                            color: Theme.text
                            font.pixelSize: view.scaled(16)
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
                                        font.pixelSize: view.scaled(14)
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
                                        font.pixelSize: view.scaled(13)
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
                    PillButton {
                        text: qsTr("Weakest")
                        fill: view.listStatus === "weak" ? Theme.raised : "transparent"
                        lineColor: view.listStatus === "weak" ? Theme.border : "transparent"
                        labelColor: Theme.muted
                        onClicked: view.listStatus = "weak"
                    }
                    PlainComboBox {
                        id: sortBox
                        visible: view.listStatus !== "weak"
                        focusPolicy: Qt.NoFocus
                        implicitWidth: 196
                        implicitHeight: 36
                        model: [qsTr("Sort: Recently Saved"), qsTr("Sort: Word")]
                        currentIndex: view.listSort === "word" ? 1 : 0
                        onActivated: index => view.listSort = index === 1 ? "word" : "saved"
                    }
                    Rectangle {
                        visible: view.listStatus === "weak"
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
                                RowLayout {
                                    width: parent.width
                                    spacing: 4
                                    Label {
                                        text: row.modelData.word || ""
                                        color: Theme.text
                                        font.pixelSize: 15
                                        font.bold: true
                                        elide: Text.ElideRight
                                        Layout.maximumWidth: Math.max(0, view.colWord - 34)
                                    }
                                    SpeakButton { word: row.modelData.word || "" }
                                    Item { Layout.fillWidth: true }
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
                id: statsFlick
                anchors.fill: parent
                visible: view.statsPage
                clip: true
                contentWidth: width
                contentHeight: statsCol.implicitHeight
                boundsBehavior: Flickable.StopAtBounds

                ColumnLayout {
                    id: statsCol
                    width: statsFlick.width
                    spacing: 14

                    RowLayout {
                        Layout.fillWidth: true
                        spacing: 10
                        StatBox { Layout.fillWidth: true; caption: qsTr("Saved"); value: String(game.totalSaved) }
                        StatBox { Layout.fillWidth: true; caption: qsTr("Streak"); value: String(game.streak); valueColor: Theme.cyan }
                        StatBox { Layout.fillWidth: true; caption: qsTr("Score"); value: String(game.score); valueColor: Theme.amber }
                        StatBox {
                            Layout.fillWidth: true
                            caption: qsTr("Accuracy")
                            value: game.attempts > 0 ? Math.round(game.accuracy * 100) + "%" : "—"
                        }
                        StatBox { Layout.fillWidth: true; caption: qsTr("New"); value: String(game.countNew); valueColor: Theme.muted }
                        StatBox { Layout.fillWidth: true; caption: qsTr("Learning"); value: String(game.countLearning); valueColor: Theme.green }
                        StatBox { Layout.fillWidth: true; caption: qsTr("Mastered"); value: String(game.countMastered); valueColor: Theme.cyan }
                    }

                    Rectangle {
                        Layout.fillWidth: true
                        implicitHeight: 360
                        radius: Theme.radius
                        color: Theme.panel
                        border.color: Theme.border

                        ColumnLayout {
                            anchors.fill: parent
                            anchors.margins: 16
                            spacing: 8
                            RowLayout {
                                Layout.fillWidth: true
                                Label {
                                    text: qsTr("Progress over time")
                                    color: Theme.text
                                    font.pixelSize: 16
                                    font.bold: true
                                }
                                Item { Layout.fillWidth: true }
                                Repeater {
                                    model: [
                                        { key: "day", label: qsTr("Today") },
                                        { key: "week", label: qsTr("Week") },
                                        { key: "month", label: qsTr("Month") },
                                        { key: "all", label: qsTr("All Time") }
                                    ]
                                    delegate: PillButton {
                                        required property var modelData
                                        text: modelData.label
                                        fill: statsChart.period === modelData.key ? Theme.raised : "transparent"
                                        lineColor: statsChart.period === modelData.key ? Theme.border : "transparent"
                                        labelColor: statsChart.period === modelData.key ? Theme.text : Theme.muted
                                        onClicked: statsChart.period = modelData.key
                                    }
                                }
                            }
                            RowLayout {
                                spacing: 16
                                Label { text: "● " + qsTr("Saved words (total)"); color: Theme.cyan; font.pixelSize: 12 }
                                Label { text: "● " + qsTr("Match answers (total)"); color: Theme.green; font.pixelSize: 12 }
                                Label { text: "● " + qsTr("Correct answers (total)"); color: Theme.amber; font.pixelSize: 12 }
                            }
                            Canvas {
                                id: statsChart
                                Layout.fillWidth: true
                                Layout.fillHeight: true
                                antialiasing: true
                                property string period: "week"
                                readonly property var library: game.library
                                readonly property var history: game.attemptHistory
                                readonly property bool darkTheme: Theme.dark
                                onLibraryChanged: requestPaint()
                                onHistoryChanged: requestPaint()
                                onPeriodChanged: requestPaint()
                                onDarkThemeChanged: requestPaint()
                                onWidthChanged: requestPaint()
                                onHeightChanged: requestPaint()

                                function parseTime(iso) {
                                    const t = Date.parse(iso)
                                    return isNaN(t) ? -1 : t
                                }

                                onPaint: {
                                    const ctx = getContext("2d")
                                    ctx.reset()
                                    const now = Date.now()
                                    let start = 0
                                    if (period === "day") {
                                        const d = new Date(now); d.setHours(0, 0, 0, 0); start = d.getTime()
                                    } else if (period === "week") {
                                        start = now - 7 * 86400000
                                    } else if (period === "month") {
                                        start = now - 30 * 86400000
                                    }
                                    const saved = []
                                    for (const row of library || []) {
                                        const t = parseTime(row.savedAt || "")
                                        if (t >= 0)
                                            saved.push(t)
                                    }
                                    saved.sort((a, b) => a - b)
                                    const attempts = []
                                    for (const a of history || []) {
                                        const t = parseTime(a.at || "")
                                        if (t >= 0)
                                            attempts.push({ t: t, ok: !!a.correct })
                                    }
                                    attempts.sort((a, b) => a.t - b.t)
                                    if (start === 0) {
                                        const firsts = []
                                        if (saved.length) firsts.push(saved[0])
                                        if (attempts.length) firsts.push(attempts[0].t)
                                        start = firsts.length ? Math.min.apply(null, firsts) : now - 86400000
                                        if (now - start < 3600000)
                                            start = now - 3600000
                                    }

                                    const left = 44, right = 12, top = 10, bottom = 28
                                    const w = width - left - right
                                    const h = height - top - bottom
                                    if (w <= 0 || h <= 0)
                                        return
                                    const xOf = t => left + (Math.max(start, Math.min(now, t)) - start) / Math.max(1, now - start) * w

                                    // Cumulative series: value before start, then each event.
                                    function series(times) {
                                        let base = 0
                                        const pts = []
                                        for (const t of times) {
                                            if (t < start) ++base
                                            else pts.push(t)
                                        }
                                        const out = [{ t: start, v: base }]
                                        let v = base
                                        for (const t of pts) {
                                            v += 1
                                            out.push({ t: t, v: v })
                                        }
                                        out.push({ t: now, v: v })
                                        return out
                                    }
                                    const sSaved = series(saved)
                                    const sAtt = series(attempts.map(a => a.t))
                                    const sOk = series(attempts.filter(a => a.ok).map(a => a.t))
                                    let maxV = 1
                                    for (const s of [sSaved, sAtt, sOk])
                                        maxV = Math.max(maxV, s[s.length - 1].v)
                                    const yOf = v => top + h - v / maxV * h

                                    ctx.font = "11px sans-serif"
                                    ctx.strokeStyle = Theme.border
                                    ctx.fillStyle = Theme.muted
                                    ctx.lineWidth = 1
                                    const steps = 4
                                    for (let i = 0; i <= steps; ++i) {
                                        const v = Math.round(maxV * i / steps)
                                        const y = Math.round(yOf(v)) + 0.5
                                        ctx.beginPath()
                                        ctx.moveTo(left, y)
                                        ctx.lineTo(left + w, y)
                                        ctx.stroke()
                                        ctx.fillText(String(v), 6, y + 4)
                                    }
                                    const ticks = 4
                                    for (let i = 0; i <= ticks; ++i) {
                                        const t = start + (now - start) * i / ticks
                                        const d = new Date(t)
                                        const label = period === "day"
                                              ? Qt.formatTime(d, "HH:mm")
                                              : Qt.formatDate(d, "MMM d")
                                        const x = xOf(t)
                                        ctx.fillText(label, Math.max(left, Math.min(left + w - ctx.measureText(label).width, x - ctx.measureText(label).width / 2)), height - 8)
                                    }

                                    function draw(s, color) {
                                        ctx.strokeStyle = color
                                        ctx.lineWidth = 2
                                        ctx.beginPath()
                                        ctx.moveTo(xOf(s[0].t), yOf(s[0].v))
                                        for (let i = 1; i < s.length; ++i) {
                                            ctx.lineTo(xOf(s[i].t), yOf(s[i - 1].v))
                                            ctx.lineTo(xOf(s[i].t), yOf(s[i].v))
                                        }
                                        ctx.stroke()
                                    }
                                    draw(sAtt, Theme.green)
                                    draw(sOk, Theme.amber)
                                    draw(sSaved, Theme.cyan)
                                }
                            }
                            Label {
                                Layout.fillWidth: true
                                wrapMode: Text.Wrap
                                color: Theme.muted
                                font.pixelSize: 12
                                text: qsTr("Saved words are counted by the time they were saved. Match answers are recorded from now on; answers given before this update are not in the chart.")
                            }
                        }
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
                    // Center the details block horizontally; text inside stays left-aligned.
                    x: Math.max(0, (detailFlick.width - width) / 2)
                    spacing: 14

                    PillButton {
                        text: qsTr("← Back")
                        fill: Theme.glass
                        Layout.alignment: Qt.AlignLeft
                        onClicked: view.page = "main"
                    }
                    RowLayout {
                        Layout.fillWidth: true
                        Label {
                            text: view.detailRow ? (view.detailRow.word || "") : ""
                            color: Theme.text
                            font.pixelSize: 36
                            font.bold: true
                            elide: Text.ElideRight
                            Layout.maximumWidth: Math.max(0, detailCol.width - 220)
                        }
                        SpeakButton {
                            iconSize: 22
                            word: view.detailRow ? (view.detailRow.word || "") : ""
                        }
                        Item { Layout.fillWidth: true }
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
                    RowLayout {
                        Layout.fillWidth: true
                        spacing: 24
                        Label {
                            visible: view.detailRow && (view.detailRow.ipa || "").length > 0
                            text: view.detailRow ? (view.detailRow.ipa || "") : ""
                            color: Theme.muted
                            font.family: Theme.mono
                            font.pixelSize: 15
                        }
                        Label {
                            Layout.fillWidth: true
                            visible: view.detailRow && (view.detailRow.translation || "").length > 0
                            text: view.detailRow ? (view.detailRow.translation || "") : ""
                            color: Theme.amber
                            font.pixelSize: 16
                            wrapMode: Text.Wrap
                        }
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
        Rectangle {
            id: matchControls
            visible: view.matchPage
            Layout.fillWidth: true
            implicitHeight: matchControlsCol.implicitHeight + 20
            radius: Theme.radius
            color: Theme.panel
            border.color: Theme.border
            ColumnLayout {
                id: matchControlsCol
                anchors.fill: parent
                anchors.margins: 10
                spacing: 6
                RowLayout {
                    Layout.fillWidth: true
                    spacing: 10
                    Item { Layout.fillWidth: true }
                    PillButton {
                        text: qsTr("Mixed")
                        labelSize: 15
                        fill: game.meaningSource === "mixed" ? Theme.raised : "transparent"
                        lineColor: game.meaningSource === "mixed" ? Theme.border : "transparent"
                        labelColor: game.meaningSource === "mixed" ? Theme.text : Theme.muted
                        onClicked: game.meaningSource = "mixed"
                    }
                    PillButton {
                        text: qsTr("AI Content")
                        labelSize: 15
                        fill: game.meaningSource === "ai" ? Theme.raised : "transparent"
                        lineColor: game.meaningSource === "ai" ? Theme.border : "transparent"
                        labelColor: game.meaningSource === "ai" ? Theme.text : Theme.muted
                        onClicked: game.meaningSource = "ai"
                    }
                    PillButton {
                        text: qsTr("Dictionary")
                        labelSize: 15
                        fill: game.meaningSource === "dictionary" ? Theme.raised : "transparent"
                        lineColor: game.meaningSource === "dictionary" ? Theme.border : "transparent"
                        labelColor: game.meaningSource === "dictionary" ? Theme.text : Theme.muted
                        onClicked: game.meaningSource = "dictionary"
                    }
                    PillButton {
                        text: qsTr("New 4 Words")
                        labelSize: 15
                        iconName: "shuffle"
                        iconSize: 15
                        fill: Theme.panel
                        lineColor: Theme.border
                        labelColor: Theme.text
                        enabled: game.matchReady
                        onClicked: game.nextRound()
                    }
                    Item { Layout.fillWidth: true }
                }

                RowLayout {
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
                              ? qsTr("Save at least 4 words to play. Click a word in a subtitle and choose Save word.")
                              : qsTr("%1 saved words are picked for you. Drag a word tile into its matching definition slot above (or click a word, then click a slot).").arg(game.words.length > 0 ? game.words.length : game.matchAvailable)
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

            }
        }
    }
}
