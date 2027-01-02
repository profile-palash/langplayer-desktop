pragma ComponentBehavior: Bound
import QtQuick
import QtQuick.Controls
import QtQuick.Dialogs
import QtQuick.Layouts
import LangPlayer

Item {
    id: view

    objectName: "learningRoot"

    signal backRequested()
    signal settingsRequested()

    property Session session
    property string tab: "list" // match, recall, game:<id>, list, stats
    property string page: "main" // main, detail
    property var detailRow: null
    property string listQuery: ""
    property string listStatus: "all"
    property string listSort: "saved"
    property var shownRows: []
    // Word List paging (#177): shownRows is the pages loaded so far,
    // shownTotal every row matching the search/status filter in SQL.
    property int shownTotal: 0
    readonly property int listPageSize: 100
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
    // Delete dialog snapshot: ids and counts frozen when the dialog opens, so
    // what the confirmation says is exactly what gets deleted.
    property string deleteChoice: "filtered" // filtered, all
    property var deleteFilteredIds: []
    property var deleteAllIds: []
    property string deleteError: ""
    property string deleteMessage: ""
    property string wordFileMessage: ""
    property string wordFileError: ""
    property url pendingWordsFile

    readonly property int colWord: narrowList ? 124 : 148
    readonly property int colStatus: narrowList ? 92 : 108
    readonly property int colMatches: narrowList ? 84 : 88
    readonly property int colStreak: narrowList ? 52 : 64
    // Saved At is hidden in a small window so the other columns fit.
    readonly property int colSaved: narrowList ? 0 : 128
    readonly property int colGo: 24
    readonly property var currentGame: tab.startsWith("game:")
                                       ? (game.games.find(g => g.id === tab.slice(5)) || null) : null
    readonly property bool matchPage: page === "main" && currentGame && currentGame.kind === "match"
    // Small windows: the Saved-time and language dropdowns move to the
    // second header row so the game tabs keep the full width.
    readonly property bool narrowHeader: width < 1000
    readonly property bool narrowList: width < 1000
    readonly property bool shortWindow: height < 640
    readonly property bool recallPage: page === "main" && currentGame && currentGame.kind === "recall"
    readonly property bool listPage: page === "main" && (tab === "list")
    readonly property bool statsPage: page === "main" && tab === "stats"
    readonly property bool tutorPage: page === "main" && tab === "tutor" && Plugins.tutorAvailable
    readonly property bool genericPage: page === "main" && currentGame
                                        && currentGame.kind !== "match" && currentGame.kind !== "recall"
    readonly property string genericGameId: genericPage ? tab.slice(5) : ""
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
            out += "<font color=\"" + (color || Theme.text) + "\"><b>" + view.escapeHtml(match[0]) + "</b></font>"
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
        return status === "new" ? Theme.muted : Theme.text
    }

    function tabAvailable(name) {
        if (name === "list" || name === "stats")
            return true
        if (name === "tutor")
            return Plugins.tutorAvailable
        if (name.startsWith("game:"))
            return game.games.some(g => g.id === name.slice(5))
        return false
    }
    property bool ensuringGames: false
    function ensureGames() {
        // Starting a round emits changed, which lands back here;
        // without the guard the same round starts over and over.
        if (view.ensuringGames)
            return
        view.ensuringGames = true
        ensureGamesInner()
        view.ensuringGames = false
    }
    function ensureGamesInner() {
        if (view.cueWordId >= 0 && !view.cueWord())
            view.cueWordId = -1
        if (!view.tabAvailable(view.tab))
            view.tab = game.games.length > 0 ? view.gameTabId(game.games[0]) : "list"
        // Every game tab is game:<id> (#231): two games of one kind
        // are two tabs, each starting its own add-on.
        const current = view.currentGame
        if (current && current.kind === "match" && game.matchReady && !game.gameBusy
                && (!game.roundActive || game.activeGameId !== current.id))
            game.startRound(current.id)
        if (current && current.kind === "recall" && game.recallReady && !game.gameBusy
                && (!game.recallActive || game.activeGameId !== current.id))
            game.startRecall(current.id)
        if (view.page === "main" && current && current.kind !== "match" && current.kind !== "recall"
                && !game.genericActive && !game.gameBusy && game.gameError.length === 0)
            game.startGame(current.id)
        view.refreshRows()
        view.syncDetail()
    }
    function gameTabId(g) { return "game:" + g.id }

    function refreshRows() {
        view.shownTotal = game.libraryTotal(view.listQuery, view.listStatus)
        view.shownRows = game.libraryPage(view.listQuery, view.listStatus, view.listSort, 0, view.listPageSize)
    }
    function loadMoreRows() {
        if (view.shownRows.length >= view.shownTotal)
            return
        const more = game.libraryPage(view.listQuery, view.listStatus, view.listSort,
                                      view.shownRows.length, view.listPageSize)
        if (more.length > 0)
            view.shownRows = view.shownRows.concat(more)
    }

    function syncDetail() {
        if (view.page !== "detail" || !view.detailRow)
            return
        const row = game.libraryRow(view.detailRow.id)
        if (row && row.id !== undefined) {
            view.detailRow = row
            return
        }
        // The word was deleted or fell out of the Saved/language filter.
        view.detailRow = null
        view.page = "main"
    }

    function rangeLabel() {
        if (game.range === "day")
            return qsTr("Today")
        if (game.range === "week")
            return qsTr("Week")
        if (game.range === "month")
            return qsTr("Month")
        return qsTr("All")
    }

    function languageLabel() {
        const choices = game.languageChoices || []
        for (let i = 0; i < choices.length; ++i)
            if (choices[i].code === game.languageFilter)
                return choices[i].name
        return game.languageFilter
    }

    function savedSummary() {
        if (game.range === "all")
            return qsTr("%1 saved words").arg(game.totalSaved)
        return qsTr("%1 saved · %2 · %3 in all time").arg(game.totalSaved).arg(view.rangeLabel()).arg(game.allSavedCount)
    }

    function openDeleteDialog() {
        view.refreshRows()
        // Every filtered word, not only the pages scrolled into view.
        view.deleteFilteredIds = game.libraryIds(view.listQuery, view.listStatus, view.listSort)
        view.deleteAllIds = game.allWordIds()
        view.deleteChoice = view.deleteFilteredIds.length > 0 ? "filtered" : "all"
        view.deleteError = ""
        deleteDialog.open()
    }

    function deleteCount() {
        return view.deleteChoice === "all" ? view.deleteAllIds.length : view.deleteFilteredIds.length
    }

    function confirmDelete() {
        const ids = view.deleteChoice === "all" ? view.deleteAllIds : view.deleteFilteredIds
        const deleted = game.deleteWords(ids)
        if (deleted < 0) {
            view.deleteError = qsTr("Could not delete. Nothing was removed.")
            return
        }
        deleteDialog.close()
        view.cueWordId = -1
        view.refreshRows()
        view.syncDetail()
        view.deleteMessage = qsTr("Deleted saved words: %n.", "", deleted)
        deleteMessageTimer.restart()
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
    onCurrentGameChanged: ensureGamesTimer.restart()
    Timer { id: ensureGamesTimer; interval: 0; onTriggered: view.ensureGames() }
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

    Timer {
        id: deleteMessageTimer
        interval: 6000
        onTriggered: view.deleteMessage = ""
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
        property bool bold: false
        focusPolicy: Qt.NoFocus
        hoverEnabled: true
        implicitHeight: 36
        leftPadding: 12
        rightPadding: 12
        opacity: 1
        readonly property bool inverse: Qt.colorEqual(labelColor, Theme.bg)
        readonly property color shownText: !enabled ? (inverse || fill.a < 1 ? Theme.disabledText : labelColor)
                                            : (inverse ? Theme.readableOn(fill, labelColor) : labelColor)
        HoverHandler { cursorShape: pill.enabled ? Qt.PointingHandCursor : Qt.ArrowCursor }
        contentItem: Row {
            spacing: 8
            Icon {
                visible: pill.iconName.length > 0
                name: pill.iconName
                size: pill.iconSize
                color: pill.enabled ? (pill.inverse && Qt.colorEqual(pill.iconColor, pill.labelColor) ? pill.shownText : pill.iconColor) : pill.shownText
                anchors.verticalCenter: parent.verticalCenter
            }
            Label {
                text: pill.text
                color: pill.shownText
                font.pixelSize: pill.labelSize
                font.bold: pill.bold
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
            radius: 10
            color: !pill.enabled && pill.inverse ? Theme.glass
                   : pill.fill.a === 0 && pill.hovered ? Theme.hoverWash : pill.fill
            border.width: pill.lineColor.a > 0 ? 1 : 0
            border.color: pill.lineColor
        }
    }

    component LearningTabs: Row {
        id: tabs
        property string current: "list"
        property int savedCount: 0
        property var games: []
        signal picked(string name)
        spacing: 8

        function styleFill(name) { return tabs.current === name ? Theme.glassStrong : Theme.glass }
        function styleLine(name) { return "transparent" }
        function styleText(name) { return Theme.text }
        function tabId(g) { return "game:" + g.id }

        Repeater {
            model: tabs.games
            delegate: PillButton {
                required property var modelData
                objectName: "gameTab_" + modelData.id
                text: modelData.tab || modelData.name
                iconName: modelData.kind === "match" ? "puzzle" : modelData.kind === "recall" ? "article" : "spark"
                fill: tabs.styleFill(tabs.tabId(modelData))
                lineColor: tabs.styleLine(tabs.tabId(modelData))
                labelColor: tabs.styleText(tabs.tabId(modelData))
                bold: tabs.current === tabs.tabId(modelData)
                onClicked: tabs.picked(tabs.tabId(modelData))
            }
        }
        PillButton {
            text: qsTr("Word List")
            iconName: "schedule"
            badge: String(tabs.savedCount)
            fill: tabs.styleFill("list")
            lineColor: tabs.styleLine("list")
            labelColor: tabs.styleText("list")
            bold: tabs.current === "list"
            onClicked: tabs.picked("list")
        }
        PillButton {
            visible: Plugins.tutorAvailable
            objectName: "tutorTab"
            text: qsTr("AI Tutor")
            iconName: "school"
            fill: tabs.styleFill("tutor")
            lineColor: tabs.styleLine("tutor")
            labelColor: tabs.styleText("tutor")
            bold: tabs.current === "tutor"
            onClicked: tabs.picked("tutor")
        }
        PillButton {
            text: qsTr("Stats")
            iconName: "chart"
            fill: tabs.styleFill("stats")
            lineColor: tabs.styleLine("stats")
            labelColor: tabs.styleText("stats")
            bold: tabs.current === "stats"
            onClicked: tabs.picked("stats")
        }
    }

    component StatusPill: Rectangle {
        id: statusPill
        property string status: "new"
        readonly property bool learning: status === "learning"
        readonly property bool mastered: status === "mastered"
        radius: height / 2
        color: statusPill.mastered ? Theme.text
               : statusPill.learning ? Theme.glassStrong
               : Theme.glass
        implicitWidth: statusText.implicitWidth + 18
        implicitHeight: 24
        Label {
            id: statusText
            anchors.centerIn: parent
            text: statusPill.mastered ? qsTr("Mastered") : statusPill.learning ? qsTr("Learning") : qsTr("New")
            color: statusPill.mastered ? Theme.bg : Theme.text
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
        property color fill: Theme.glass
        radius: Theme.radius
        color: box.fill
        implicitHeight: 78
        implicitWidth: 88
        Column {
            anchors.centerIn: parent
            spacing: 4
            Label {
                anchors.horizontalCenter: parent.horizontalCenter
                text: box.caption
                color: Theme.muted
                font.pixelSize: 12
                font.bold: true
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

    // One selectable scope in the delete dialog: radio dot, title with its
    // exact count, and a plain line saying what the choice covers.
    component DeleteChoice: AbstractButton {
        id: choice
        property string title: ""
        property string detail: ""
        property int count: 0
        property bool selected: false
        focusPolicy: Qt.NoFocus
        hoverEnabled: true
        implicitHeight: 72
        opacity: enabled ? 1 : 0.45
        HoverHandler { cursorShape: choice.enabled ? Qt.PointingHandCursor : Qt.ArrowCursor }
        background: Rectangle {
            radius: Theme.radius
            color: choice.selected ? Theme.glassStrong : Theme.glass
            border.width: choice.selected ? 2 : 0
            border.color: Theme.text
        }
        contentItem: RowLayout {
            spacing: 12
            Rectangle {
                Layout.leftMargin: 16
                implicitWidth: 20
                implicitHeight: 20
                radius: 10
                color: "transparent"
                border.width: 2
                border.color: Theme.text
                Rectangle {
                    anchors.centerIn: parent
                    visible: choice.selected
                    implicitWidth: 10
                    implicitHeight: 10
                    radius: 5
                    color: Theme.text
                }
            }
            ColumnLayout {
                Layout.fillWidth: true
                spacing: 4
                Label {
                    text: choice.title
                    color: Theme.text
                    font.pixelSize: 15
                    font.bold: true
                }
                Label {
                    Layout.fillWidth: true
                    text: choice.detail
                    color: Theme.muted
                    font.pixelSize: 13
                    wrapMode: Text.Wrap
                }
            }
            Label {
                Layout.rightMargin: 16
                text: String(choice.count)
                color: Theme.text
                font.pixelSize: 20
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
        border.color: Theme.text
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
        anchors.margins: 24
        // Reserve the footer line so Practice content never sits under
        // the copyright label below (#127).
        anchors.bottomMargin: 40
        spacing: 16

        // Practice header: tabs on the first row with the language and the
        // Saved-time filter, which stays visible on every Practice tab and
        // filters both games, the Word List and Stats. The second row carries
        // the saved count, game text size and the score.
        ColumnLayout {
            Layout.fillWidth: true
            spacing: 8

            RowLayout {
                Layout.fillWidth: true
                spacing: 12

                Flickable {
                    id: tabsFlick
                    visible: view.page === "main"
                    Layout.fillWidth: true
                    Layout.preferredHeight: 36
                    Layout.minimumWidth: 0
                    contentWidth: headerTabs.implicitWidth
                    contentHeight: 36
                    clip: true
                    flickableDirection: Flickable.HorizontalFlick
                    boundsBehavior: Flickable.StopAtBounds
                    interactive: contentWidth > width
                    LearningTabs {
                        id: headerTabs
                        current: view.tab
                        games: game.games
                        savedCount: game.totalSaved
                        onPicked: name => view.tab = name
                    }
                }
                Label {
                    visible: view.page !== "main"
                    text: qsTr("Word details")
                    color: Theme.text
                    font.pixelSize: 16
                    font.bold: true
                }
                Label {
                    visible: view.width >= 900 && !view.narrowHeader
                    text: qsTr("Saved")
                    color: Theme.muted
                    font.pixelSize: 13
                    font.bold: true
                }
                PlainComboBox {
                    id: rangeBox
                    objectName: "savedRangeBox"
                    visible: !view.narrowHeader
                    focusPolicy: Qt.NoFocus
                    implicitWidth: view.width < 900 ? 112 : 128
                    implicitHeight: 36
                    model: [
                        { key: "day", label: qsTr("Today") },
                        { key: "week", label: qsTr("Week") },
                        { key: "month", label: qsTr("Month") },
                        { key: "all", label: qsTr("All") }
                    ]
                    textRole: "label"
                    function syncIndex() {
                        currentIndex = Math.max(0, model.findIndex(m => m.key === game.range))
                    }
                    Component.onCompleted: syncIndex()
                    onActivated: index => game.range = rangeBox.model[index].key
                    Connections {
                        target: game
                        function onChanged() { rangeBox.syncIndex() }
                    }
                }
                PlainComboBox {
                    id: languageBox
                    visible: !view.narrowHeader
                    focusPolicy: Qt.NoFocus
                    implicitWidth: view.width < 900 ? 128 : 156
                    implicitHeight: 36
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
            }

            RowLayout {
                Layout.fillWidth: true
                spacing: 12

                Label {
                    text: view.savedSummary()
                    color: Theme.muted
                    font.pixelSize: 13
                }
                Item { Layout.fillWidth: true }
                PlainComboBox {
                    objectName: "savedRangeBoxNarrow"
                    visible: view.narrowHeader
                    focusPolicy: Qt.NoFocus
                    implicitWidth: 104
                    implicitHeight: 36
                    model: rangeBox.model
                    textRole: "label"
                    currentIndex: rangeBox.currentIndex
                    onActivated: index => game.range = rangeBox.model[index].key
                }
                PlainComboBox {
                    visible: view.narrowHeader
                    focusPolicy: Qt.NoFocus
                    implicitWidth: 116
                    implicitHeight: 36
                    model: game.languageChoices
                    textRole: "name"
                    currentIndex: languageBox.currentIndex
                    onActivated: index => {
                        const choices = game.languageChoices || []
                        if (index >= 0 && index < choices.length)
                            game.languageFilter = choices[index].code
                    }
                }
                Row {
                    // Game interface only: Match Game and Context Recall.
                    visible: view.matchPage || view.recallPage || view.genericPage
                    spacing: 8
                    Label {
                        text: qsTr("Text")
                        color: Theme.muted
                        font.pixelSize: 13
                        anchors.verticalCenter: parent.verticalCenter
                    }
                    PillButton {
                        text: "A−"
                        labelSize: 13
                        implicitHeight: 34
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
                        implicitHeight: 34
                        fill: Theme.glass
                        labelColor: Theme.text
                        enabled: Settings.gameFontScale < 1.39
                        onClicked: Settings.gameFontScale = Math.round((Settings.gameFontScale + 0.1) * 10) / 10
                    }
                }
                Label {
                    text: qsTr("Streak %1").arg(game.streak)
                    color: Theme.text
                    font.pixelSize: 14
                    font.bold: true
                }
                Label {
                    text: qsTr("Score %1").arg(game.score)
                    color: Theme.text
                    font.pixelSize: 14
                    font.bold: true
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
                    columnSpacing: 16
                    rowSpacing: 16

                    ColumnLayout {
                        id: gameSection
                        Layout.fillWidth: true
                        Layout.fillHeight: true
                        Layout.alignment: Qt.AlignTop
                        spacing: 16

                    Rectangle {
                        Layout.fillWidth: true
                        radius: Theme.radius
                        color: Theme.glass
                        implicitHeight: tileBox.implicitHeight + 28
                        ColumnLayout {
                            id: tileBox
                            x: 14
                            y: 14
                            width: parent.width - 28
                            spacing: 12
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
                                        implicitHeight: 70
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
                                            stroke: tileDrop.containsDrag ? Theme.text : Theme.muted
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
                        Layout.minimumHeight: Math.max(248, Math.ceil(game.meanings.length / columns) * 124)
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
                                color: slot.flashed ? Qt.rgba(0.96, 0.26, 0.21, 0.1) : Theme.glass
                                border.width: dropZone.containsDrag || slot.flashed ? 2 : 0
                                border.color: slot.flashed ? "#eb5757"
                                              : view.tileColor(view.wordIndex(view.dragId))
                                readonly property bool flashed: game.wrongFlash && game.wrongMeaningId === slot.modelData.id

                                ColumnLayout {
                                    anchors.fill: parent
                                    anchors.margins: 16
                                    spacing: 12

                                    RowLayout {
                                        Layout.fillWidth: true
                                        visible: !slot.modelData.locked && !(slot.modelData.placedWordId >= 0)
                                        spacing: 8
                                        Item {
                                            Layout.fillWidth: true
                                            implicitHeight: 32
                                            DashFrame {
                                                anchors.fill: parent
                                                stroke: dropZone.containsDrag ? Theme.text : Theme.muted
                                            }
                                            Row {
                                                anchors.centerIn: parent
                                                spacing: 8
                                                Icon {
                                                    name: "download"
                                                    size: 14
                                                    color: dropZone.containsDrag ? Theme.text : Theme.muted
                                                    anchors.verticalCenter: parent.verticalCenter
                                                }
                                                Label {
                                                    text: qsTr("Drop word here")
                                                    color: dropZone.containsDrag ? Theme.text : Theme.muted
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
                        color: Theme.glass

                        ColumnLayout {
                            anchors.fill: parent
                            anchors.margins: 16
                            spacing: 16

                            RowLayout {
                                Layout.fillWidth: true
                                spacing: 8
                                Label {
                                    text: qsTr("Lines")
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
                visible: view.matchPage && !game.roundActive
                wrapMode: Text.Wrap
                color: Theme.muted
                font.pixelSize: 16
                verticalAlignment: Text.AlignTop
                text: game.gameBusy ? qsTr("Making a round…")
                      : game.gameError.length > 0 ? game.gameError
                      : game.allSavedCount === 0
                      ? qsTr("No saved words yet. Click a word in a subtitle and choose Save word.")
                      : game.poolCount < 4
                        ? qsTr("Saved words in %2: only %1. Choose a wider Saved filter above. All shows %3.")
                              .arg(game.poolCount).arg(view.rangeLabel()).arg(game.allSavedCount)
                        : qsTr("Not enough different meanings in %1 for this meaning source. Choose a wider Saved filter, or save a few more words.").arg(view.rangeLabel())
            }

            Label {
                anchors.fill: parent
                visible: view.recallPage && !game.recallReady
                wrapMode: Text.Wrap
                color: Theme.muted
                font.pixelSize: 16
                verticalAlignment: Text.AlignTop
                text: game.gameBusy ? qsTr("Making a round…")
                      : game.gameError.length > 0 ? game.gameError
                      : game.allSavedCount === 0
                      ? qsTr("No saved words yet. Click a word in a subtitle and choose Save word.")
                      : game.poolCount < 4
                        ? qsTr("Saved words in %2: only %1. Choose a wider Saved filter above. All shows %3.")
                              .arg(game.poolCount).arg(view.rangeLabel()).arg(game.allSavedCount)
                        : qsTr("Not enough different meanings in %1 to build choices. Choose a wider Saved filter, or save a few more words.").arg(view.rangeLabel())
            }

            RowLayout {
                anchors.fill: parent
                visible: view.recallPage && (game.recallActive || game.recallComplete)
                spacing: view.width < 1000 ? 12 : 16

                Rectangle {
                    Layout.fillWidth: true
                    Layout.fillHeight: true
                    Layout.preferredWidth: 3
                    Layout.minimumWidth: 0
                    radius: Theme.radius
                    color: Theme.glass

                    ColumnLayout {
                        anchors.fill: parent
                        anchors.margins: view.shortWindow ? 12 : 16
                        spacing: view.shortWindow ? 8 : 12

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
                                text: qsTr("Play line again")
                                iconName: "play"
                                iconSize: 14
                                fill: Theme.glass
                                labelColor: Theme.text
                                onClicked: view.replayCue()
                            }
                        }
                        Label {
                            visible: view.replayHint.length > 0
                            text: view.replayHint
                            color: Theme.text
                            font.pixelSize: 12
                            font.bold: true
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
                                // Only as wide as the word, so Speak sits right beside it.
                                Layout.maximumWidth: Math.max(40, parent.width - 44)
                                Layout.preferredHeight: view.shortWindow ? 44 : 54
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
                                    Layout.minimumHeight: view.shortWindow ? 40 : 52
                                    focusPolicy: Qt.NoFocus
                                    hoverEnabled: true
                                    readonly property bool picked: index === game.recallPick
                                    readonly property bool showCorrect: game.recallRevealed && choice.modelData.correct
                                    readonly property bool showWrong: game.recallRevealed && choice.picked && !choice.modelData.correct
                                    onClicked: game.pickRecall(index)
                                    background: Rectangle {
                                        radius: 10
                                        border.width: choice.showCorrect || choice.showWrong || choice.picked ? 2 : 0
                                        color: choice.showCorrect ? Theme.text
                                               : choice.picked ? Theme.glassStrong
                                               : Theme.glass
                                        border.color: Theme.text
                                    }
                                    contentItem: Label {
                                        text: (choice.showCorrect ? "✓  " : choice.showWrong ? "✕  " : "") + choice.modelData.text
                                        color: choice.showCorrect ? Theme.readableOn(Theme.text, Theme.bg) : Theme.text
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
                                fill: Theme.glass
                                labelColor: Theme.text
                                enabled: (game.recallCard.word || "").length > 0
                                onClicked: view.openDetail(game.recallCard)
                            }
                            Item { Layout.fillWidth: true }
                            PillButton {
                                text: game.recallComplete ? qsTr("Continue") : qsTr("Confirm & Next")
                                fill: Theme.text
                                bold: true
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
                    Layout.minimumWidth: 0
                    spacing: 12

                    Rectangle {
                        Layout.fillWidth: true
                        Layout.fillHeight: true
                        Layout.minimumWidth: 0
                        clip: true
                        radius: Theme.radius
                        color: Theme.glass
                        ColumnLayout {
                            anchors.fill: parent
                            anchors.margins: view.shortWindow ? 12 : 16
                            spacing: 8
                            Label {
                                text: qsTr("Lines from the scene")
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
                                    implicitHeight: Math.max(view.shortWindow ? 28 : 36, cueLine.implicitHeight + 16)
                                    radius: 8
                                    color: index === 2 ? Theme.glassStrong : Theme.glass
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
                            Item { Layout.fillHeight: true }
                        }
                    }

                    Rectangle {
                        Layout.fillWidth: true
                        radius: Theme.radius
                        color: Theme.glass
                        Layout.minimumWidth: 0
                        implicitHeight: progressCol.implicitHeight + 28
                        ColumnLayout {
                            id: progressCol
                            width: parent.width - 28
                            x: 14
                            y: 14
                            spacing: 8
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
                                    color: Theme.text
                                    font.pixelSize: 13
                                    font.bold: true
                                }
                            }
                            RowLayout {
                                Layout.fillWidth: true
                                spacing: 8
                                StatBox {
                                    Layout.fillWidth: true
                                    caption: qsTr("Right")
                                    value: String(game.recallCard.correctCount || 0)
                                            fill: Theme.glass
                                }
                                StatBox {
                                    Layout.fillWidth: true
                                    caption: qsTr("Wrong")
                                    value: String(game.recallCard.wrongCount || 0)
                                            fill: Theme.glass
                                }
                                StatBox {
                                    Layout.fillWidth: true
                                    caption: qsTr("Streak")
                                    value: Math.min(game.recallCard.consecutiveCorrect || 0, 3) + "/3"
                                            fill: Theme.glass
                                }
                            }
                        }
                    }
                }
            }

            ColumnLayout {
                anchors.fill: parent
                visible: view.listPage
                spacing: 12

                RowLayout {
                    visible: game.games.length === 0
                    Layout.fillWidth: true
                    spacing: 8
                    Label {
                        Layout.fillWidth: true
                        wrapMode: Text.Wrap
                        text: qsTr("Games are add-ons. Add a game in Settings → Add-ons → Practice.")
                        color: Theme.muted
                        font.pixelSize: 14
                    }
                    PillButton {
                        objectName: "installGamesButton"
                        text: qsTr("Add-ons")
                        fill: Theme.glass
                        labelColor: Theme.text
                        onClicked: view.settingsRequested()
                    }
                }

                RowLayout {
                    Layout.fillWidth: true
                    spacing: 12
                    Rectangle {
                        Layout.fillWidth: true
                        Layout.minimumWidth: 140
                        implicitHeight: 40
                        radius: 10
                        color: searchField.activeFocus ? Theme.glassStrong : Theme.glass
                        RowLayout {
                            anchors.fill: parent
                            anchors.leftMargin: 12
                            anchors.rightMargin: 10
                            spacing: 8
                            Icon { name: "search"; size: 16; color: Theme.muted }
                            TextField {
                                id: searchField
                                Layout.fillWidth: true
                                placeholderText: qsTr("Search word, subtitle line, or meaning…")
                                placeholderTextColor: Theme.muted
                                color: Theme.text
                                font.pixelSize: 14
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
                        objectName: "deleteWordsButton"
                        text: qsTr("Delete…")
                        iconName: "trash"
                        iconSize: 16
                        implicitHeight: 40
                        fill: Theme.glass
                        labelColor: Theme.text
                        enabled: game.allSavedCount > 0
                        onClicked: view.openDeleteDialog()
                    }
                }

                // Free core path (#200): words stay usable after Pro ends,
                // even though Local backup pauses with the other add-ons.
                RowLayout {
                    Layout.fillWidth: true
                    spacing: 8
                    PillButton {
                        objectName: "saveWordsFileButton"
                        text: qsTr("Save my words to a file")
                        implicitHeight: 36
                        fill: Theme.glass
                        labelColor: Theme.text
                        onClicked: saveWordsDialog.open()
                    }
                    PillButton {
                        objectName: "loadWordsFileButton"
                        text: qsTr("Load words from a file")
                        implicitHeight: 36
                        fill: Theme.glass
                        labelColor: Theme.text
                        onClicked: loadWordsDialog.open()
                    }
                    Item { Layout.fillWidth: true }
                    Label {
                        visible: view.wordFileMessage.length > 0
                        text: view.wordFileMessage
                        color: Theme.text
                        font.pixelSize: 13
                        font.bold: true
                    }
                    Label {
                        visible: view.wordFileError.length > 0
                        text: view.wordFileError
                        color: Theme.red
                        font.pixelSize: 13
                        wrapMode: Text.Wrap
                        Layout.fillWidth: true
                    }
                }

                RowLayout {
                    Layout.fillWidth: true
                    spacing: 8
                    PillButton {
                        text: qsTr("All (%1)").arg(game.totalSaved)
                        fill: view.listStatus === "all" ? Theme.glassStrong : Theme.glass
                        bold: view.listStatus === "all"
                        labelColor: Theme.text
                        onClicked: view.listStatus = "all"
                    }
                    PillButton {
                        text: qsTr("New (%1)").arg(game.countNew)
                        fill: view.listStatus === "new" ? Theme.glassStrong : Theme.glass
                        bold: view.listStatus === "new"
                        labelColor: Theme.text
                        onClicked: view.listStatus = "new"
                    }
                    PillButton {
                        text: qsTr("Learning (%1)").arg(game.countLearning)
                        fill: view.listStatus === "learning" ? Theme.glassStrong : Theme.glass
                        bold: view.listStatus === "learning"
                        labelColor: Theme.text
                        onClicked: view.listStatus = "learning"
                    }
                    PillButton {
                        text: qsTr("Mastered (%1)").arg(game.countMastered)
                        fill: view.listStatus === "mastered" ? Theme.glassStrong : Theme.glass
                        bold: view.listStatus === "mastered"
                        labelColor: Theme.text
                        onClicked: view.listStatus = "mastered"
                    }
                    PillButton {
                        text: qsTr("Weakest")
                        fill: view.listStatus === "weak" ? Theme.glassStrong : Theme.glass
                        bold: view.listStatus === "weak"
                        labelColor: Theme.text
                        onClicked: view.listStatus = "weak"
                    }
                    Item { Layout.fillWidth: true }
                    Label {
                        visible: view.deleteMessage.length > 0
                        text: view.deleteMessage
                        color: Theme.text
                        font.pixelSize: 13
                        font.bold: true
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
                        radius: 10
                        color: Theme.glass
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
                    Layout.leftMargin: 12
                    Layout.rightMargin: 12
                    spacing: 12
                    visible: view.shownRows.length > 0
                    Label { text: qsTr("Word"); color: Theme.muted; font.pixelSize: 12; font.bold: true; Layout.preferredWidth: view.colWord }
                    Label { text: qsTr("Subtitle line and context"); color: Theme.muted; font.pixelSize: 12; font.bold: true; Layout.fillWidth: true; Layout.minimumWidth: 0; elide: Text.ElideRight }
                    Label { text: qsTr("Status"); color: Theme.muted; font.pixelSize: 12; font.bold: true; Layout.preferredWidth: view.colStatus }
                    Label { text: qsTr("Right / Wrong"); color: Theme.muted; font.pixelSize: 12; font.bold: true; Layout.preferredWidth: view.colMatches }
                    Label { text: qsTr("Streak"); color: Theme.muted; font.pixelSize: 12; font.bold: true; Layout.preferredWidth: view.colStreak }
                    Label { text: qsTr("Saved At"); visible: !view.narrowList; color: Theme.muted; font.pixelSize: 12; font.bold: true; Layout.preferredWidth: view.colSaved }
                    Item { Layout.preferredWidth: view.colGo }
                }

                Label {
                    visible: view.shownRows.length === 0
                    Layout.fillWidth: true
                    wrapMode: Text.Wrap
                    color: Theme.muted
                    font.pixelSize: 16
                    text: game.allSavedCount === 0
                          ? qsTr("No saved words yet. Click a word in a subtitle and choose Save word.")
                          : game.totalSaved === 0
                            ? qsTr("No words saved in %1. Choose a wider Saved filter above — All shows %2.")
                                  .arg(view.rangeLabel()).arg(game.allSavedCount)
                            : qsTr("No words match this search and status filter.")
                }

                ListView {
                    id: wordList
                    objectName: "wordList"
                    Layout.fillWidth: true
                    Layout.fillHeight: true
                    visible: view.shownRows.length > 0
                    clip: true
                    spacing: 8
                    model: view.shownRows
                    boundsBehavior: Flickable.StopAtBounds
                    // Next page loads as the end approaches (#177).
                    onAtYEndChanged: if (atYEnd) view.loadMoreRows()
                    onContentYChanged: if (contentHeight > 0 && contentY + height > contentHeight - height)
                                           view.loadMoreRows()
                    delegate: Rectangle {
                        id: row
                        required property var modelData
                        required property int index
                        width: ListView.view ? ListView.view.width : 0
                        height: 78
                        radius: Theme.radius
                        color: rowHover.hovered ? Theme.glassStrong : Theme.glass

                        RowLayout {
                            anchors.fill: parent
                            anchors.leftMargin: 12
                            anchors.rightMargin: 12
                            spacing: 12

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
                                Layout.minimumWidth: 0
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
                                text: (row.modelData.correctCount || 0) + " / " + (row.modelData.wrongCount || 0)
                                color: Theme.text
                                font.pixelSize: 13
                            }
                            Label {
                                Layout.preferredWidth: view.colStreak
                                text: String(row.modelData.consecutiveCorrect || 0)
                                color: Theme.text
                                font.pixelSize: 13
                                font.bold: true
                            }
                            Label {
                                visible: !view.narrowList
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

            ColumnLayout {
                objectName: "genericGamePage"
                anchors.fill: parent
                visible: view.genericPage
                spacing: 16

                Label {
                    visible: game.gameBusy
                    text: qsTr("Making a round…")
                    color: Theme.muted
                    font.pixelSize: 16
                }
                Label {
                    visible: !game.gameBusy && game.gameError.length > 0
                    Layout.fillWidth: true
                    wrapMode: Text.Wrap
                    text: game.gameError
                    color: Theme.text
                    font.pixelSize: 16
                }
                Rectangle {
                    objectName: "genericGameCard"
                    visible: game.genericActive
                    Layout.fillWidth: true
                    Layout.fillHeight: true
                    radius: Theme.radius
                    color: Theme.glass
                    ColumnLayout {
                        anchors.fill: parent
                        anchors.margins: 24
                        spacing: 16
                        Label {
                            text: game.genericTitle
                            color: Theme.muted
                            font.pixelSize: 13
                            font.bold: true
                        }
                        Label {
                            visible: game.genericQuestion.length > 0
                            Layout.fillWidth: true
                            wrapMode: Text.Wrap
                            text: game.genericQuestion
                            color: Theme.text
                            font.pixelSize: view.scaled(24)
                            font.bold: true
                        }
                        Label {
                            visible: game.genericCue.length > 0
                            Layout.fillWidth: true
                            wrapMode: Text.Wrap
                            text: "\"" + game.genericCue + "\""
                            color: Theme.muted
                            font.pixelSize: view.scaled(15)
                        }
                        ColumnLayout {
                            visible: game.genericKind === "choices"
                            Layout.fillWidth: true
                            spacing: 8
                            Repeater {
                                model: game.genericChoices
                                delegate: AbstractButton {
                                    id: genericChoice
                                    required property var modelData
                                    required property int index
                                    Layout.fillWidth: true
                                    implicitHeight: Math.max(56, genericChoiceLabel.implicitHeight + 16)
                                    focusPolicy: Qt.NoFocus
                                    hoverEnabled: true
                                    readonly property bool picked: index === game.genericPick
                                    onClicked: game.pickGeneric(index)
                                    background: Rectangle {
                                        radius: 10
                                        color: genericChoice.picked ? Theme.glassStrong : Theme.glass
                                        border.width: genericChoice.picked ? 2 : 0
                                        border.color: Theme.text
                                    }
                                    contentItem: Label {
                                        id: genericChoiceLabel
                                        text: genericChoice.modelData.text
                                        color: Theme.text
                                        font.pixelSize: view.scaled(15)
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
                            visible: game.genericKind === "input"
                            Layout.fillWidth: true
                            spacing: 8
                            TextField {
                                id: genericInput
                                Layout.fillWidth: true
                                implicitHeight: 46
                                placeholderText: qsTr("Type your answer")
                                color: Theme.text
                                font.pixelSize: view.scaled(16)
                                enabled: !game.genericRevealed
                                onAccepted: game.answerGeneric(text)
                                background: Rectangle { radius: 10; color: Theme.glass }
                            }
                            PillButton {
                                text: qsTr("Check")
                                fill: Theme.text
                                bold: true
                                labelColor: Theme.bg
                                enabled: !game.genericRevealed && genericInput.text.trim().length > 0
                                onClicked: game.answerGeneric(genericInput.text)
                            }
                        }
                        ColumnLayout {
                            visible: game.genericKind === "statistics"
                            Layout.fillWidth: true
                            spacing: 8
                            Repeater {
                                model: game.genericStats
                                delegate: RowLayout {
                                    required property var modelData
                                    Layout.fillWidth: true
                                    spacing: 12
                                    ColumnLayout {
                                        Layout.fillWidth: true
                                        spacing: 2
                                        Label { text: modelData.label; color: Theme.text; font.pixelSize: view.scaled(15); font.bold: true }
                                        Label {
                                            visible: (modelData.detail || "").length > 0
                                            text: modelData.detail
                                            color: Theme.muted
                                            font.pixelSize: 13
                                            wrapMode: Text.Wrap
                                            Layout.fillWidth: true
                                        }
                                    }
                                    Label { text: modelData.value; color: Theme.text; font.pixelSize: view.scaled(18); font.bold: true }
                                }
                            }
                        }
                        Label {
                            visible: game.genericRevealed
                            Layout.fillWidth: true
                            wrapMode: Text.Wrap
                            text: game.genericCorrect ? qsTr("Correct ✓") : qsTr("Not quite ✕")
                            color: Theme.text
                            font.pixelSize: view.scaled(17)
                            font.bold: true
                        }
                        Label {
                            visible: game.genericRevealed && game.genericMessage.length > 0
                            Layout.fillWidth: true
                            wrapMode: Text.Wrap
                            text: game.genericMessage
                            color: Theme.muted
                            font.pixelSize: view.scaled(14)
                        }
                        Item { Layout.fillHeight: true }
                        RowLayout {
                            Layout.fillWidth: true
                            Item { Layout.fillWidth: true }
                            PillButton {
                                visible: game.genericKind === "choices" && !game.genericRevealed
                                text: qsTr("Confirm")
                                fill: Theme.text
                                bold: true
                                labelColor: Theme.bg
                                enabled: game.genericPick >= 0
                                onClicked: game.confirmGeneric()
                            }
                            PillButton {
                                visible: game.genericKind === "statistics" || game.genericRevealed
                                text: game.genericKind === "statistics" ? qsTr("Refresh") : qsTr("Next round")
                                fill: Theme.text
                                bold: true
                                labelColor: Theme.bg
                                enabled: !game.gameBusy
                                onClicked: { genericInput.text = ""; game.startGame(view.genericGameId) }
                            }
                        }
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
                    spacing: 16

                    RowLayout {
                        Layout.fillWidth: true
                        spacing: 12
                        StatBox { Layout.fillWidth: true; caption: qsTr("Saved"); value: String(game.totalSaved) }
                        StatBox { Layout.fillWidth: true; caption: qsTr("Streak"); value: String(game.streak) }
                        StatBox { Layout.fillWidth: true; caption: qsTr("Score"); value: String(game.score) }
                        StatBox {
                            Layout.fillWidth: true
                            caption: qsTr("Accuracy")
                            value: game.attempts > 0 ? Math.round(game.accuracy * 100) + "%" : "—"
                        }
                        StatBox { Layout.fillWidth: true; caption: qsTr("New"); value: String(game.countNew) }
                        StatBox { Layout.fillWidth: true; caption: qsTr("Learning"); value: String(game.countLearning) }
                        StatBox { Layout.fillWidth: true; caption: qsTr("Mastered"); value: String(game.countMastered) }
                    }

                    Rectangle {
                        Layout.fillWidth: true
                        implicitHeight: 360
                        radius: Theme.radius
                        color: Theme.glass

                        ColumnLayout {
                            anchors.fill: parent
                            anchors.margins: 16
                            spacing: 12
                            RowLayout {
                                Layout.fillWidth: true
                                Label {
                                    text: qsTr("Progress over time")
                                    color: Theme.text
                                    font.pixelSize: 16
                                    font.bold: true
                                }
                                Item { Layout.fillWidth: true }
                                Label {
                                    text: qsTr("Saved: %1").arg(view.rangeLabel())
                                    color: Theme.muted
                                    font.pixelSize: 13
                                    font.bold: true
                                }
                            }
                            RowLayout {
                                spacing: 16
                                Label { text: "—  " + qsTr("Saved words"); color: Theme.text; font.pixelSize: 12; font.bold: true }
                                Label { text: "- -  " + qsTr("Match answers"); color: Theme.muted; font.pixelSize: 12 }
                                Label { text: "···  " + qsTr("Correct answers"); color: Theme.text; font.pixelSize: 12 }
                            }
                            Canvas {
                                id: statsChart
                                Layout.fillWidth: true
                                Layout.fillHeight: true
                                antialiasing: true
                                readonly property string period: game.range
                                readonly property var library: game.savedTimes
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
                                    for (const iso of library || []) {
                                        const t = parseTime(iso || "")
                                        if (t >= 0)
                                            saved.push(t)
                                    }
                                    saved.sort((a, b) => a - b)
                                    const attempts = []
                                    for (const a of history || []) {
                                        const t = parseTime(a.at || "")
                                        if (t >= 0 && (start === 0 || t >= start))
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

                                    function draw(s, color, dash, width) {
                                        ctx.strokeStyle = color
                                        ctx.setLineDash(dash)
                                        ctx.lineWidth = width
                                        ctx.beginPath()
                                        ctx.moveTo(xOf(s[0].t), yOf(s[0].v))
                                        for (let i = 1; i < s.length; ++i) {
                                            ctx.lineTo(xOf(s[i].t), yOf(s[i - 1].v))
                                            ctx.lineTo(xOf(s[i].t), yOf(s[i].v))
                                        }
                                        ctx.stroke()
                                    }
                                    draw(sAtt, Theme.muted, [7, 5], 2)
                                    draw(sOk, Theme.text, [2, 4], 2)
                                    draw(sSaved, Theme.text, [], 3)
                                    ctx.setLineDash([])
                                }
                            }
                            Label {
                                Layout.fillWidth: true
                                wrapMode: Text.Wrap
                                color: Theme.muted
                                font.pixelSize: 12
                                text: qsTr("The chart follows the Saved filter above. Saved words are counted by the time they were saved; match answers by when they were answered.")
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
                    spacing: 16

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
                            color: Theme.text
                            font.pixelSize: 16
                            font.bold: true
                            wrapMode: Text.Wrap
                        }
                    }
                    Label {
                        text: qsTr("Lines from the scene")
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
                            radius: 10
                            color: index === 2 ? Theme.glassStrong : Theme.glass
                            RowLayout {
                                anchors.fill: parent
                                anchors.margins: 8
                                Label {
                                    text: index === 2 ? qsTr("Line 3") : String(index + 1)
                                    color: index === 2 ? Theme.text : Theme.muted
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
                        color: Theme.glass
                        implicitHeight: dictBlock.implicitHeight + 28
                        ColumnLayout {
                            id: dictBlock
                            width: parent.width - 28
                            x: 14
                            y: 14
                            spacing: 8
                            Label {
                                text: view.detailRow && (view.detailRow.source || "").length > 0
                                      ? qsTr("Dictionary · %1").arg(view.detailRow.source)
                                      : qsTr("Dictionary")
                                color: Theme.muted; font.pixelSize: 12; wrapMode: Text.Wrap; Layout.fillWidth: true
                            }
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
                        // Saved Context text is the user's data and stays;
                        // with none saved and no add-on, no empty AI block.
                        visible: Plugins.contextAvailable
                                 || (view.detailRow && (view.detailRow.aiContextDefinition || "").length > 0)
                        Layout.fillWidth: true
                        radius: Theme.radius
                        color: Theme.glass
                        implicitHeight: aiBlock.implicitHeight + 28
                        ColumnLayout {
                            id: aiBlock
                            width: parent.width - 28
                            x: 14
                            y: 14
                            spacing: 8
                            Label { text: qsTr("Word help"); color: Theme.muted; font.pixelSize: 12 }
                            Label {
                                Layout.fillWidth: true
                                wrapMode: Text.Wrap
                                font.pixelSize: 14
                                color: view.detailRow && (view.detailRow.aiContextDefinition || "").length > 0 ? Theme.text : Theme.muted
                                text: view.detailRow && (view.detailRow.aiContextDefinition || "").length > 0
                                      ? view.detailRow.aiContextDefinition
                                      : qsTr("No word-help meaning saved.")
                            }
                        }
                    }
                    RowLayout {
                        Layout.fillWidth: true
                        spacing: 8
                        StatBox {
                            Layout.fillWidth: true
                            caption: qsTr("Right")
                            value: String(view.detailRow ? (view.detailRow.correctCount || 0) : 0)
                        }
                        StatBox {
                            Layout.fillWidth: true
                            caption: qsTr("Wrong")
                            value: String(view.detailRow ? (view.detailRow.wrongCount || 0) : 0)
                        }
                        StatBox {
                            Layout.fillWidth: true
                            caption: qsTr("Streak")
                            value: view.detailRow
                                   ? (Math.min(view.detailRow.consecutiveCorrect || 0, 3) + "/3")
                                   : "0/3"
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
        ColumnLayout {
            visible: view.tutorPage
            objectName: "tutorPage"
            Layout.fillWidth: true
            Layout.fillHeight: true
            spacing: 12
            Label {
                Layout.fillWidth: true
                wrapMode: Text.Wrap
                color: Theme.muted
                text: qsTr("Chat, grammar help, or sentence correction from the %1 add-on. Its settings are in Practice.").arg(AddonHosts.tutorName)
            }
            RowLayout {
                spacing: 8
                Repeater {
                    model: [{key: "chat", label: qsTr("Chat")}, {key: "grammar", label: qsTr("Grammar")},
                            {key: "correction", label: qsTr("Correct my sentence")}]
                    delegate: PillButton {
                        required property var modelData
                        text: modelData.label
                        fill: tutorMode.current === modelData.id ? Theme.glassStrong : Theme.glass
                        labelColor: Theme.text
                        bold: tutorMode.current === modelData.id
                        onClicked: tutorMode.current = modelData.id
                    }
                }
                Item {
                    id: tutorMode
                    property string current: AddonHosts.tutorModes.length > 0 ? AddonHosts.tutorModes[0].id : "chat"
                    Connections {
                        target: AddonHosts
                        function onChanged() {
                            if (!AddonHosts.tutorModes.some(m => m.id === tutorMode.current)
                                    && AddonHosts.tutorModes.length > 0)
                                tutorMode.current = AddonHosts.tutorModes[0].id
                        }
                    }
                }
            }
            TextArea {
                id: tutorInput
                Layout.fillWidth: true
                Layout.preferredHeight: 110
                placeholderText: ""
                leftPadding: 14
                rightPadding: 14
                topPadding: 12
                bottomPadding: 12
                wrapMode: Text.Wrap
                color: Theme.text
                background: Rectangle { color: Theme.glass; radius: 12 }
                Label {
                    anchors.left: parent.left
                    anchors.leftMargin: 14
                    anchors.top: parent.top
                    anchors.topMargin: 12
                    visible: tutorInput.text.length === 0
                    text: qsTr("Write in the language you are learning…")
                    color: Theme.muted
                }
            }
            Button {
                text: AddonHosts.tutorBusy ? qsTr("Asking…") : qsTr("Ask tutor")
                enabled: !AddonHosts.tutorBusy && tutorInput.text.trim().length > 0
                focusPolicy: Qt.NoFocus
                onClicked: AddonHosts.askTutor(tutorMode.current, tutorInput.text, Settings.studyLang, Settings.nativeLang)
            }
            Label {
                Layout.fillWidth: true
                visible: AddonHosts.tutorError.length > 0
                wrapMode: Text.Wrap
                color: Theme.red
                text: AddonHosts.tutorError
            }
            ScrollView {
                Layout.fillWidth: true
                Layout.fillHeight: true
                clip: true
                Label {
                    width: parent.width
                    wrapMode: Text.Wrap
                    color: Theme.text
                    font.pixelSize: 15
                    text: AddonHosts.tutorText
                }
            }
        }
        Rectangle {
            id: matchControls
            visible: view.matchPage
            Layout.fillWidth: true
            implicitHeight: matchControlsCol.implicitHeight + 28
            radius: Theme.radius
            color: Theme.glass
            ColumnLayout {
                id: matchControlsCol
                anchors.fill: parent
                anchors.margins: 16
                spacing: 8
                RowLayout {
                    Layout.fillWidth: true
                    spacing: 8
                    Item { Layout.fillWidth: true }
                    PillButton {
                        text: qsTr("Mixed")
                        labelSize: 15
                        fill: game.meaningSource === "mixed" ? Theme.glassStrong : Theme.glass
                        bold: game.meaningSource === "mixed"
                        labelColor: Theme.text
                        onClicked: game.meaningSource = "mixed"
                    }
                    PillButton {
                        text: qsTr("AI Content")
                        labelSize: 15
                        fill: game.meaningSource === "ai" ? Theme.glassStrong : Theme.glass
                        bold: game.meaningSource === "ai"
                        labelColor: Theme.text
                        onClicked: game.meaningSource = "ai"
                    }
                    PillButton {
                        text: qsTr("Dictionary")
                        labelSize: 15
                        fill: game.meaningSource === "dictionary" ? Theme.glassStrong : Theme.glass
                        bold: game.meaningSource === "dictionary"
                        labelColor: Theme.text
                        onClicked: game.meaningSource = "dictionary"
                    }
                    PillButton {
                        text: qsTr("New 4 Words")
                        labelSize: 15
                        iconName: "shuffle"
                        iconSize: 15
                        fill: Theme.text
                        bold: true
                        labelColor: Theme.bg
                        iconColor: Theme.bg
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
                        color: Theme.text
                    }
                    Label {
                        Layout.fillWidth: true
                        wrapMode: Text.Wrap
                        color: Theme.muted
                        font.pixelSize: 13
                        text: !game.matchReady
                              ? qsTr("Fewer than 4 playable words in %1. Choose a wider Saved filter above, or save more words.").arg(view.rangeLabel())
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
                        color: Theme.text
                        font.bold: game.roundComplete
                        font.pixelSize: 13
                    }
                }

            }
        }
    }

    // Same small centred copyright footer as home and the player (#127).
    Label {
        objectName: "practiceCopyright"
        anchors.horizontalCenter: parent.horizontalCenter
        anchors.bottom: parent.bottom
        anchors.bottomMargin: 14
        text: qsTr("© %1 LangPlayer. Md Palash Hossain.").arg(new Date().getFullYear())
        color: Theme.muted
        font.pixelSize: 12
    }

    // Delete saved words: choose filtered or all, see the exact count, type
    // "delete" to confirm. Cancel, Esc and clicking outside all close safely
    // and remove nothing.
    Popup {
        id: deleteDialog
        objectName: "deleteDialog"
        parent: Overlay.overlay
        anchors.centerIn: parent
        width: Math.min(540, view.width - 48)
        modal: true
        focus: true
        padding: 24
        closePolicy: Popup.CloseOnEscape | Popup.CloseOnPressOutside
        Overlay.modal: ModalDim {}
        background: Rectangle {
            radius: 16
            color: Theme.panel
            border.color: Theme.border
            border.width: 1
        }
        onOpened: deleteConfirmField.forceActiveFocus()
        onClosed: {
            deleteConfirmField.text = ""
            view.deleteError = ""
        }

        contentItem: ColumnLayout {
            spacing: 16

            Label {
                text: qsTr("Delete saved words?")
                color: Theme.text
                font.pixelSize: 20
                font.bold: true
            }
            Label {
                Layout.fillWidth: true
                text: qsTr("Choose what to delete. This cannot be undone.")
                color: Theme.muted
                font.pixelSize: 14
                wrapMode: Text.Wrap
            }
            DeleteChoice {
                objectName: "deleteFilteredChoice"
                Layout.fillWidth: true
                title: qsTr("Filtered words shown now")
                detail: qsTr("Matches the Saved time, search and status filters.")
                count: view.deleteFilteredIds.length
                selected: view.deleteChoice === "filtered"
                enabled: count > 0
                onClicked: view.deleteChoice = "filtered"
            }
            DeleteChoice {
                objectName: "deleteAllChoice"
                Layout.fillWidth: true
                title: qsTr("All words")
                detail: game.languageFilter === "all"
                        ? qsTr("Every saved word in all languages, ignoring Saved time, search and status.")
                        : qsTr("Every saved word for %1, ignoring Saved time, search and status.").arg(view.languageLabel())
                count: view.deleteAllIds.length
                selected: view.deleteChoice === "all"
                enabled: count > 0
                onClicked: view.deleteChoice = "all"
            }
            Label {
                text: qsTr("Type delete to confirm")
                color: Theme.text
                font.pixelSize: 13
                font.bold: true
            }
            TextField {
                id: deleteConfirmField
                objectName: "deleteConfirmField"
                Layout.fillWidth: true
                implicitHeight: 42
                placeholderText: ""
                color: Theme.text
                font.pixelSize: 15
                selectByMouse: true
                leftPadding: 14
                rightPadding: 14
                background: Rectangle {
                    radius: 10
                    color: deleteConfirmField.activeFocus ? Theme.glassStrong : Theme.glass
                }
                onAccepted: {
                    if (deleteConfirmButton.enabled)
                        view.confirmDelete()
                }
                Label {
                    anchors.left: parent.left
                    anchors.leftMargin: 14
                    anchors.verticalCenter: parent.verticalCenter
                    visible: deleteConfirmField.text.length === 0
                    text: "delete"
                    color: Theme.muted
                    font.pixelSize: 15
                }
            }
            Label {
                visible: view.deleteError.length > 0
                Layout.fillWidth: true
                text: view.deleteError
                color: Theme.text
                font.pixelSize: 13
                font.bold: true
                wrapMode: Text.Wrap
            }
            RowLayout {
                Layout.fillWidth: true
                spacing: 12
                PillButton {
                    objectName: "deleteCancelButton"
                    text: qsTr("Cancel")
                    implicitHeight: 42
                    fill: Theme.glass
                    labelColor: Theme.text
                    onClicked: deleteDialog.close()
                }
                Item { Layout.fillWidth: true }
                PillButton {
                    id: deleteConfirmButton
                    objectName: "deleteConfirmButton"
                    text: qsTr("Delete saved words: %1").arg(view.deleteCount())
                    implicitHeight: 42
                    fill: Theme.text
                    bold: true
                    labelColor: Theme.bg
                    enabled: view.deleteCount() > 0
                             && deleteConfirmField.text.trim().toLowerCase() === "delete"
                    onClicked: view.confirmDelete()
                }
            }
        }
    }

    FileDialog {
        id: saveWordsDialog
        objectName: "saveWordsDialog"
        title: qsTr("Save my words to a file")
        fileMode: FileDialog.SaveFile
        defaultSuffix: "sqlite"
        nameFilters: [qsTr("LangPlayer words (*.sqlite)")]
        onAccepted: {
            view.wordFileError = ""
            if (WordStore.saveWordsToFile(selectedFile)) {
                view.wordFileMessage = qsTr("Saved your words to a file.")
                wordFileMessageTimer.restart()
            } else {
                view.wordFileMessage = ""
                view.wordFileError = WordStore.errorString.length > 0
                    ? WordStore.errorString
                    : qsTr("Couldn't save your words to that file.")
            }
        }
    }
    FileDialog {
        id: loadWordsDialog
        objectName: "loadWordsDialog"
        title: qsTr("Load words from a file")
        fileMode: FileDialog.OpenFile
        nameFilters: [qsTr("LangPlayer words (*.sqlite *.tar)"), qsTr("All files (*)")]
        onAccepted: {
            view.pendingWordsFile = selectedFile
            confirmLoadWords.open()
        }
    }
    Popup {
        id: confirmLoadWords
        objectName: "confirmLoadWords"
        parent: Overlay.overlay
        anchors.centerIn: parent
        width: Math.min(480, view.width - 48)
        modal: true
        focus: true
        padding: 24
        closePolicy: Popup.CloseOnEscape | Popup.CloseOnPressOutside
        Overlay.modal: ModalDim {}
        background: Rectangle {
            radius: 16
            color: Theme.panel
            border.color: Theme.border
            border.width: 1
        }
        contentItem: ColumnLayout {
            spacing: 16
            Label {
                text: qsTr("Load words from a file?")
                color: Theme.text
                font.pixelSize: 20
                font.bold: true
            }
            Label {
                Layout.fillWidth: true
                wrapMode: Text.Wrap
                color: Theme.muted
                text: qsTr("Merge the saved words from this file with the words saved on this computer? Words on this computer are kept.")
            }
            RowLayout {
                Layout.fillWidth: true
                spacing: 8
                Item { Layout.fillWidth: true }
                PillButton {
                    objectName: "loadWordsCancelButton"
                    text: qsTr("Cancel")
                    fill: Theme.glass
                    labelColor: Theme.text
                    onClicked: confirmLoadWords.close()
                }
                PillButton {
                    objectName: "loadWordsConfirmButton"
                    text: qsTr("Load")
                    fill: Theme.text
                    labelColor: Theme.bg
                    bold: true
                    onClicked: {
                        confirmLoadWords.close()
                        view.wordFileError = ""
                        const added = WordStore.loadWordsFromFile(view.pendingWordsFile)
                        if (added < 0) {
                            view.wordFileMessage = ""
                            view.wordFileError = WordStore.errorString.length > 0
                                ? WordStore.errorString
                                : qsTr("Couldn't load words from that file.")
                            return
                        }
                        view.refreshRows()
                        view.wordFileMessage = qsTr("Loaded saved words from the file: %n.", "", added)
                        wordFileMessageTimer.restart()
                    }
                }
            }
        }
    }
    Timer {
        id: wordFileMessageTimer
        interval: 4000
        onTriggered: view.wordFileMessage = ""
    }
}
