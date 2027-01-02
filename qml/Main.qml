import QtQuick
import QtQuick.Controls
import QtQuick.Controls.Material
import QtQuick.Dialogs
import QtQuick.Layouts
import QtQuick.Window
import LangPlayer

ApplicationWindow {
    id: window

    width: 1280
    height: 800
    minimumWidth: 760
    minimumHeight: 520
    visible: true
    title: appSession.hasMedia ? qsTr("%1 — LangPlayer").arg(appSession.mediaName) : "LangPlayer"
    color: Theme.bg

    Material.theme: Theme.dark ? Material.Dark : Material.Light
    Material.accent: Theme.cyan
    Material.primary: Theme.panel
    Material.background: Theme.panel
    Material.foreground: Theme.text

    readonly property bool fullscreen: visibility === Window.FullScreen
    readonly property bool cinemaOverlay: appSession.hasMedia && !learningOpen && Settings.layout === "cinema" && !fullscreen
    readonly property bool typing: activeFocusItem instanceof TextInput || activeFocusItem instanceof TextEdit
    readonly property bool onboarding: Pro.onboardingRequired
    // Signing out (or deleting the account) brings the account gate
    // back over a playing video. Pause it there: the welcome/guide
    // screen after signing in again must never have the video still
    // playing behind it. It stays paused until the user resumes.
    onOnboardingChanged: if (onboarding)
        window.player.paused = true
    // Back from browser checkout: re-check entitlement by itself
    // (throttled in Pro.refreshIfNeeded, no refresh loops).
    onActiveChanged: if (active) Pro.refreshIfNeeded()
    readonly property bool playerKeys: !onboarding && appSession.hasMedia && !typing && !settingsOpened
                                       && !historyOpened
                                       && !subtitleSearchOpened && !asrOpened
                                       && !signInOpened && !learningOpen
    // Practice, Settings and every dialog load on first use (#178), not
    // at startup. Once loaded they stay loaded, so reopening is instant
    // and state (scroll, tab, round) is kept exactly as before.
    property bool learningLoaded: false
    readonly property bool settingsOpened: (settingsLoader.item as Popup) ? (settingsLoader.item as Popup).opened : false
    readonly property bool historyOpened: (historyLoader.item as Popup) ? (historyLoader.item as Popup).opened : false
    readonly property bool dictionaryOpened: (dictionaryLoader.item as Popup) ? (dictionaryLoader.item as Popup).opened : false
    readonly property bool shortcutsOpened: (shortcutsLoader.item as Popup) ? (shortcutsLoader.item as Popup).opened : false
    readonly property bool signInOpened: (signInLoader.item as Popup) ? (signInLoader.item as Popup).opened : false
    readonly property bool subtitleSearchOpened: (subtitleSearchLoader.item as Popup) ? (subtitleSearchLoader.item as Popup).opened : false
    readonly property bool podcastOpened: (podcastLoader.item as Popup) ? (podcastLoader.item as Popup).opened : false
    readonly property bool asrOpened: (asrLoader.item as Popup) ? (asrLoader.item as Popup).opened : false
    function ensure(loader) {
        loader.active = true
        return loader.item
    }
    function openSettings() { ensure(settingsLoader).open() }
    function openHistory() { ensure(historyLoader).open() }
    function openPodcasts() { ensure(podcastLoader).open() }
    function openShortcuts() { ensure(shortcutsLoader).open() }
    property bool subtitlesVisible: true
    property bool learningOpen: false
    property bool hadMedia: false
    readonly property var layouts: ["clean", "study", "cinema"]
    readonly property var speeds: [0.5, 0.75, 0.9, 1, 1.1, 1.25, 1.5, 2]
    readonly property MpvItem player: playerView.player

    Session {
        id: appSession
        player: playerView.player
        onOsd: (message, durationMs) => playerView.showOsd(message, durationMs)
        // The home screen's link field would otherwise keep keyboard focus while hidden and swallow
        // every player shortcut.
        onMediaChanged: {
            if (hasMedia === window.hadMedia)
                return
            window.hadMedia = hasMedia
            if (hasMedia)
                playerView.forceActiveFocus()
            else
                homeView.focusLinkField()
        }
    }

    // History playback starts after the history dialog closes (see
    // HistoryDialog.onClosed), so its focus restore cannot hand the
    // keyboard back to the home link box. Focus the player again on the
    // next turn for the already-playing case; when media appears later
    // (plugin resolve), onMediaChanged above does the same (#125).
    function playFromHistory(location) {
        learningOpen = false
        appSession.open(location)
        Qt.callLater(() => {
            if (appSession.hasMedia && !learningOpen)
                playerView.forceActiveFocus()
        })
    }

    function toggleFullscreen() {
        if (fullscreen)
            showNormal()
        else
            showFullScreen()
    }

    function cycleLayout() {
        const next = layouts[(layouts.indexOf(Settings.layout) + 1) % layouts.length]
        Settings.layout = next
        playerView.showOsd(qsTr("Layout: %1").arg(layoutName(next)))
    }

    function layoutName(name) {
        return name === "clean" ? qsTr("Clean") : name === "study" ? qsTr("Study") : qsTr("Cinema")
    }

    function stepSpeed(direction) {
        let i = speeds.indexOf(player.speed)
        if (i < 0)
            i = speeds.indexOf(1)
        const next = speeds[Math.max(0, Math.min(speeds.length - 1, i + direction))]
        player.speed = next
        playerView.showOsd(qsTr("Speed %1×").arg(next))
    }

    function seekBy(seconds) {
        player.seekBy(seconds)
        playerView.showOsd((seconds > 0 ? "+" : "") + qsTr("%1 s").arg(seconds))
    }

    function changeVolume(delta) {
        player.volume = Math.max(0, Math.min(130, player.volume + delta))
        player.muted = false
        playerView.showOsd(qsTr("Volume %1%").arg(Math.round(player.volume)))
    }

    function toggleSubtitlesVisible() {
        subtitlesVisible = !subtitlesVisible
        if (appSession.subtitleSource === "bitmap")
            player.setMpvProperty("sub-visibility", subtitlesVisible)
        playerView.showOsd(subtitlesVisible ? qsTr("Subtitles visible") : qsTr("Subtitles hidden"))
    }

    // Screenshot helper (LANGPLAYER_SCREENSHOT_PAGE): open one Settings page.
    function openSettingsPage(page) {
        ensure(settingsLoader).openPage(page)
    }

    function openAsrDialog() {
        if (Plugins.speechAvailable)
            ensure(asrLoader).open()
    }

    function openWord(word, scenePos, cueIndex) {
        if (word.length > 0)
            ensure(dictionaryLoader).openAt(word, scenePos, cueIndex === undefined ? -1 : cueIndex)
    }

    function toggleTranslate() {
        if (!Plugins.translationAvailable)
            return
        appSession.translateEnabled = !appSession.translateEnabled
        playerView.showOsd(appSession.translateEnabled ? qsTr("Translation on") : qsTr("Translation off"))
    }

    function applySignIn(purpose, key) {
        if (purpose === "backup-schedule" && key.length > 0)
            Settings.backupSchedule = key
        else if (purpose === "backup" && key.length > 0)
            BackupService.backupNow(key)
    }

    // Popups opened while studying close when playback continues, so Space / A / S / D stay on the
    // keyboard — no need to reach for the mouse.
    function dismissStudyPopups() {
        if (dictionaryLoader.item)
            dictionaryLoader.item.close()
        if (shortcutsLoader.item)
            shortcutsLoader.item.close()
        if (subtitleSearchLoader.item)
            subtitleSearchLoader.item.close()
    }

    // Logo and Ctrl+W always land on the file-input home view.
    function goHome() {
        dismissStudyPopups()
        learningOpen = false
        if (appSession.hasMedia)
            appSession.close()
        else
            homeView.focusLinkField()
    }

    onLearningOpenChanged: {
        if (learningOpen) {
            learningLoaded = true
            return
        }
        // A hidden search field would keep keyboard focus and swallow player shortcuts.
        if (appSession.hasMedia)
            playerView.forceActiveFocus()
        else
            homeView.focusLinkField()
    }

    Connections {
        target: window.player
        function onPausedChanged() {
            if (!window.player.paused)
                window.dismissStudyPopups()
        }
    }

    // The top bar overlays the window. In Cinema it is transparent and sits
    // on top of the full-height player; other pages reserve its height.
    TopBar {
        objectName: "topBar"
        anchors.top: parent.top
        anchors.left: parent.left
        anchors.right: parent.right
        height: 48
        z: 100
        visible: !window.fullscreen && !window.onboarding
        learningOpen: window.learningOpen
        onPracticeRequested: practice => window.learningOpen = practice
        session: appSession
        onHomeRequested: window.goHome()
        onOpenRequested: ensure(videoDialogLoader).open()
        onCycleLayoutRequested: window.cycleLayout()
        onSettingsRequested: window.openSettings()
        onHistoryRequested: window.openHistory()
        onLearningRequested: window.learningOpen = !window.learningOpen
        onTranslateRequested: window.toggleTranslate()
        onShortcutsRequested: window.openShortcuts()
    }

    // Glass main background: the background itself is a bit opaque
    // liquid-glass surface inside the app. Subtle gradient and top
    // highlight only -- no image and no wash shapes behind the panels.
    Item {
        anchors.fill: parent
        visible: Theme.glassVariant
        Rectangle {
            anchors.fill: parent
            color: Theme.bg
        }
        Rectangle {
            anchors.fill: parent
            gradient: Gradient {
                GradientStop { position: 0.0; color: Theme.glassBgTop }
                GradientStop { position: 0.55; color: Theme.glassBgMid }
                GradientStop { position: 1.0; color: Theme.glassBgBottom }
            }
        }
        Rectangle {
            anchors.fill: parent
            gradient: Gradient {
                GradientStop { position: 0.0; color: Theme.glassHighlight }
                GradientStop { position: 0.35; color: "transparent" }
                GradientStop { position: 1.0; color: Qt.rgba(0, 0, 0, Theme.dark ? 0.10 : 0.04) }
            }
        }
    }

    HomeView {
        id: homeView
        anchors.fill: parent
        anchors.topMargin: window.fullscreen ? 0 : 48
        visible: !window.onboarding && !appSession.hasMedia && !window.learningOpen
        session: appSession
        player: window.player
        onOpenFileRequested: ensure(videoDialogLoader).open()
        onPodcastsRequested: ensure(podcastLoader).open()
    }

    PlayerView {
        id: playerView
        anchors.fill: parent
        // Fullscreen is exactly as before: no top bar and no reserved
        // margin. Only windowed Cinema lets the player run under the
        // transparent top bar.
        anchors.topMargin: window.cinemaOverlay || window.fullscreen ? 0 : 48
        visible: !window.onboarding && appSession.hasMedia && !window.learningOpen
        session: appSession
        fullscreen: window.fullscreen
        subtitlesVisible: window.subtitlesVisible
        onWordClicked: (word, pos, cue) => window.openWord(word, pos, cue)
        onToggleFullscreenRequested: window.toggleFullscreen()
        onLoadSubtitleRequested: ensure(subtitleDialogLoader).open()
        onLoadTranslationRequested: ensure(translationDialogLoader).open()
        onSubtitleSearchRequested: if (Plugins.subtitleSearchAvailable) ensure(subtitleSearchLoader).open()
        onGenerateSubtitlesRequested: if (Plugins.speechAvailable) ensure(asrLoader).open()
    }

    DropArea {
        anchors.fill: parent
        enabled: !window.onboarding
        onDropped: drop => {
            // A link dragged from a browser arrives as text, not as a file URL.
            if (!drop.hasUrls) {
                const text = drop.hasText ? drop.text.trim() : ""
                if (/^https?:\/\//i.test(text)) {
                    appSession.open(text)
                    drop.accept()
                }
                return
            }
            // Dropping a video together with subtitle files: open the video (so it lands
            // in history), then load every subtitle that came with it. Taking only the
            // first URL used to lose the video when a subtitle happened to be first.
            const subtitles = drop.urls.filter(u => /\.(srt|vtt|ass|ssa)(\?.*)?$/i.test(u.toString()))
            const videos = drop.urls.filter(u => subtitles.indexOf(u) < 0)
            if (videos.length > 0) {
                appSession.openUrl(videos[0])
                for (const sub of subtitles)
                    appSession.loadSubtitleFile(sub)
            } else if (appSession.hasMedia) {
                for (const sub of subtitles)
                    appSession.loadSubtitleFile(sub)
            } else if (subtitles.length > 0) {
                appSession.openUrl(subtitles[0])
            }
            drop.accept()
        }
    }

    Loader {
        id: learningLoader
        anchors.fill: parent
        anchors.topMargin: window.fullscreen ? 0 : 48
        active: window.learningLoaded && !window.onboarding
        sourceComponent: Component {
            LearningView {
                anchors.fill: parent
                visible: window.learningOpen
                session: appSession
                onBackRequested: window.learningOpen = false
                onSettingsRequested: window.openSettingsPage("plugins")
            }
        }
    }

    Loader {
        id: dictionaryLoader
        active: false
        sourceComponent: Component {
            DictionaryPopup {
                session: appSession
                player: window.player
            }
        }
    }

    Loader {
        id: settingsLoader
        active: false
        sourceComponent: Component {
            SettingsDialog {
                session: appSession
                signInOpen: signInLoader.item !== null && (signInLoader.item as SignInDialog).opened
                onShortcutsRequested: window.openShortcuts()
                onSignInRequested: (purpose, key) => window.ensure(signInLoader).ask(purpose, key)
            }
        }
    }

    Loader {
        id: historyLoader
        active: false
        sourceComponent: Component {
            HistoryDialog {
                objectName: "historyDialog"
                session: appSession
                onPlayRequested: location => window.playFromHistory(location)
            }
        }
    }

    Loader {
        id: signInLoader
        active: false
        sourceComponent: Component {
            SignInDialog {
                onAcceptedSignIn: window.applySignIn(purpose, pendingKey)
            }
        }
    }

    Loader {
        id: shortcutsLoader
        active: false
        sourceComponent: Component {
            ShortcutsOverlay {}
        }
    }

    Loader {
        id: videoDialogLoader
        active: false
        sourceComponent: Component {
            FileDialog {
                title: qsTr("Open a video")
                nameFilters: [qsTr("Videos (*.mkv *.mp4 *.webm *.mov *.m4v *.avi *.ts *.m2ts *.mka *.mp3 *.flac *.ogg *.opus)"),
                              qsTr("All files (*)")]
                onAccepted: appSession.openUrl(selectedFile)
            }
        }
    }

    Loader {
        id: subtitleDialogLoader
        active: false
        sourceComponent: Component {
            FileDialog {
                title: qsTr("Load subtitles")
                nameFilters: [qsTr("Subtitles (*.srt *.vtt *.ass *.ssa)"), qsTr("All files (*)")]
                onAccepted: appSession.loadSubtitleFile(selectedFile)
            }
        }
    }

    Loader {
        id: translationDialogLoader
        active: false
        sourceComponent: Component {
            FileDialog {
                title: qsTr("Load translation subtitles")
                nameFilters: [qsTr("Subtitles (*.srt *.vtt *.ass *.ssa)"), qsTr("All files (*)")]
                onAccepted: appSession.loadTranslationFile(selectedFile)
            }
        }
    }

    Loader {
        id: subtitleSearchLoader
        active: false
        sourceComponent: Component {
            SubtitleSearchDialog {
                session: appSession
            }
        }
    }

    Loader {
        id: podcastLoader
        active: false
        sourceComponent: Component {
            PodcastDialog {
                session: appSession
            }
        }
    }

    Loader {
        id: asrLoader
        active: false
        sourceComponent: Component {
            AsrDialog {
                objectName: "asrDialog"
                session: appSession
            }
        }
    }
    // Speech add-on removed/disabled while its dialog is open: the
    // feature surface goes away with it (#133).
    Connections {
        target: Plugins
        function onChanged() {
            if (!Plugins.speechAvailable && window.asrOpened)
                asrLoader.item.close()
            if (!Plugins.subtitleSearchAvailable && window.subtitleSearchOpened)
                subtitleSearchLoader.item.close()
            if (!Plugins.podcastAvailable && window.podcastOpened)
                podcastLoader.item.close()
        }
    }

    // First-run account gate (#207): the only screen until Google
    // sign-in succeeds and the short guide is done/skipped.
    OnboardingView {
        anchors.fill: parent
        z: 200
        visible: window.onboarding
        onOpenFileRequested: ensure(videoDialogLoader).open()
        onOpenLinkRequested: link => appSession.open(link)
    }

    // Four keys, taught once on the first video. Small and dismissible.
    Rectangle {
        id: keyHint
        objectName: "keyHint"
        readonly property bool wanted: !window.onboarding && appSession.hasMedia && !window.learningOpen
                                       && Pro.keyHintPending
        visible: wanted && !window.settingsOpened && !window.historyOpened && !window.dictionaryOpened
                 && !window.shortcutsOpened && !window.signInOpened && !window.subtitleSearchOpened
                 && !window.podcastOpened && !window.asrOpened
        z: 0
        // Over the video side only, so the Study transcript stays readable.
        readonly property bool besideTranscript: appSession.hasMedia && !window.fullscreen && Settings.layout === "study"
        readonly property real videoSideWidth: besideTranscript ? parent.width - Math.min(400, parent.width * 0.34) - 36 : parent.width - 32
        anchors.left: parent.left
        anchors.leftMargin: 16
        anchors.top: parent.top
        anchors.topMargin: window.fullscreen ? 16 : 60
        width: Math.min(560, videoSideWidth)
        height: keyHintColumn.implicitHeight + 24
        radius: 16
        color: Theme.panel
        border.color: Theme.border
        border.width: 1
        ColumnLayout {
            id: keyHintColumn
            anchors.left: parent.left
            anchors.right: parent.right
            anchors.top: parent.top
            anchors.margins: 12
            spacing: 8
            RowLayout {
                Layout.fillWidth: true
                Label {
                    Layout.fillWidth: true
                    text: qsTr("Four keys to know")
                    color: Theme.text
                    font.pixelSize: 15
                    font.bold: true
                }
                Button {
                    objectName: "keyHintDismiss"
                    text: qsTr("Got it")
                    flat: true
                    focusPolicy: Qt.NoFocus
                    onClicked: Pro.dismissKeyHint()
                }
            }
            Flow {
                Layout.fillWidth: true
                spacing: 12
                Repeater {
                    model: [
                        { key: "A", meaning: qsTr("Previous subtitle") },
                        { key: "S", meaning: qsTr("Play line again") },
                        { key: "D", meaning: qsTr("Next subtitle") },
                        { key: "Space", meaning: qsTr("Play / pause") }
                    ]
                    delegate: Row {
                        id: hintKey
                        required property var modelData
                        spacing: 6
                        Rectangle {
                            width: Math.max(28, hintKeyLabel.implicitWidth + 12)
                            height: 26
                            radius: 6
                            color: Theme.glassStrong
                            Label {
                                id: hintKeyLabel
                                anchors.centerIn: parent
                                text: hintKey.modelData.key
                                color: Theme.text
                                font.pixelSize: 13
                                font.bold: true
                            }
                        }
                        Label {
                            anchors.verticalCenter: parent.verticalCenter
                            text: hintKey.modelData.meaning
                            color: Theme.text
                            font.pixelSize: 13
                        }
                    }
                }
            }
        }
    }


    // ── Keyboard (mpv-like) ──
    // ApplicationShortcut: still fire while the dictionary popup has keyboard focus.
    Shortcut {
        sequences: ["Space", "K"]
        context: Qt.ApplicationShortcut
        enabled: window.playerKeys
        onActivated: {
            const resume = window.dictionaryOpened
            window.dismissStudyPopups()
            if (resume)
                window.player.paused = false
            else {
                const wasPlaying = !window.player.paused
                window.player.togglePause()
                if (wasPlaying)
                    playerView.showOsd(qsTr("Paused · press Space to resume"))
            }
        }
    }
    Shortcut { sequence: "Left"; enabled: window.playerKeys; onActivated: window.seekBy(-5) }
    Shortcut { sequence: "Right"; enabled: window.playerKeys; onActivated: window.seekBy(5) }
    Shortcut { sequence: "Up"; enabled: window.playerKeys; onActivated: window.seekBy(60) }
    Shortcut { sequence: "Down"; enabled: window.playerKeys; onActivated: window.seekBy(-60) }
    Shortcut { sequence: ","; enabled: window.playerKeys; onActivated: window.player.frameStep(true) }
    Shortcut { sequence: "."; enabled: window.playerKeys; onActivated: window.player.frameStep(false) }
    Shortcut {
        sequence: "A"
        context: Qt.ApplicationShortcut
        enabled: window.playerKeys
        onActivated: {
            window.dismissStudyPopups()
            window.player.paused = false
            appSession.stepSubtitle(-1)
        }
    }
    Shortcut {
        sequence: "S"
        context: Qt.ApplicationShortcut
        enabled: window.playerKeys
        onActivated: {
            window.dismissStudyPopups()
            window.player.paused = false
            appSession.repeatSubtitle()
        }
    }
    Shortcut {
        sequence: "D"
        context: Qt.ApplicationShortcut
        enabled: window.playerKeys
        onActivated: {
            window.dismissStudyPopups()
            window.player.paused = false
            appSession.stepSubtitle(1)
        }
    }
    Shortcut {
        sequence: "Q"
        enabled: window.playerKeys
        onActivated: {
            appSession.autoRepeat = !appSession.autoRepeat
            playerView.showOsd(appSession.autoRepeat ? qsTr("Auto repeat on") : qsTr("Auto repeat off"))
        }
    }
    Shortcut { sequence: "J"; enabled: window.playerKeys; onActivated: appSession.cycleSubtitle() }
    Shortcut { sequences: ["#", "Shift+J"]; enabled: window.playerKeys; onActivated: appSession.cycleAudio() }
    Shortcut { sequence: "V"; enabled: window.playerKeys; onActivated: window.toggleSubtitlesVisible() }
    Shortcut {
        sequence: "T"
        enabled: window.playerKeys && Plugins.translationAvailable
        onActivated: window.toggleTranslate()
    }
    Shortcut { sequence: "Z"; enabled: window.playerKeys; onActivated: appSession.adjustSync(-100) }
    Shortcut { sequence: "X"; enabled: window.playerKeys; onActivated: appSession.adjustSync(100) }
    Shortcut { sequence: "["; enabled: window.playerKeys; onActivated: window.stepSpeed(-1) }
    Shortcut { sequence: "]"; enabled: window.playerKeys; onActivated: window.stepSpeed(1) }
    Shortcut {
        sequence: "Backspace"
        enabled: window.playerKeys
        onActivated: {
            window.player.speed = 1
            playerView.showOsd(qsTr("Speed 1×"))
        }
    }
    Shortcut {
        sequence: "M"
        enabled: window.playerKeys
        onActivated: {
            window.player.muted = !window.player.muted
            playerView.showOsd(window.player.muted ? qsTr("Muted") : qsTr("Unmuted"))
        }
    }
    Shortcut { sequence: "9"; enabled: window.playerKeys; onActivated: window.changeVolume(-5) }
    Shortcut { sequence: "0"; enabled: window.playerKeys; onActivated: window.changeVolume(5) }
    Shortcut { sequence: "F"; enabled: window.playerKeys; onActivated: window.toggleFullscreen() }
    Shortcut { sequence: "L"; enabled: window.playerKeys; onActivated: window.cycleLayout() }
    Shortcut {
        sequence: "Escape"
        enabled: window.fullscreen && !window.dictionaryOpened && !window.settingsOpened && !window.historyOpened
                 && !window.shortcutsOpened && !window.subtitleSearchOpened && !window.asrOpened
                 && !window.signInOpened && !window.learningOpen
        onActivated: window.showNormal()
    }
    Shortcut { sequence: "Ctrl+O"; context: Qt.ApplicationShortcut; enabled: !window.onboarding; onActivated: ensure(videoDialogLoader).open() }
    Shortcut {
        sequence: "Ctrl+W"
        context: Qt.ApplicationShortcut
        enabled: appSession.hasMedia || window.learningOpen
        onActivated: window.goHome()
    }
    Shortcut { sequence: "Ctrl+,"; context: Qt.ApplicationShortcut; enabled: !window.onboarding; onActivated: window.openSettings() }
    Shortcut {
        sequence: "H"
        context: Qt.ApplicationShortcut
        enabled: !window.onboarding && (!window.typing || window.historyOpened)
        onActivated: window.historyOpened ? historyLoader.item.close() : window.openHistory()
    }
    Shortcut { sequences: ["?", "F1"]; enabled: !window.onboarding && !window.typing; onActivated: window.openShortcuts() }
    Shortcut { sequence: "Ctrl+Q"; context: Qt.ApplicationShortcut; onActivated: Qt.quit() }
}

