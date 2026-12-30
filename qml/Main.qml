import QtQuick
import QtQuick.Controls
import QtQuick.Controls.Material
import QtQuick.Dialogs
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
    // A glass theme makes the window itself translucent so the
    // underneath window colour shows through the main background
    // (#162); every other theme keeps the opaque background. Video
    // and fullscreen are unaffected: the player paints its own
    // opaque picture over this.
    color: Theme.glassVariant && !fullscreen ? "transparent" : Theme.bg

    Material.theme: Theme.dark ? Material.Dark : Material.Light
    Material.accent: Theme.cyan
    Material.primary: Theme.panel
    Material.background: Theme.panel
    Material.foreground: Theme.text

    readonly property bool fullscreen: visibility === Window.FullScreen
    readonly property bool cinemaOverlay: appSession.hasMedia && !learningOpen && Settings.layout === "cinema" && !fullscreen
    readonly property bool typing: activeFocusItem instanceof TextInput || activeFocusItem instanceof TextEdit
    readonly property bool playerKeys: appSession.hasMedia && !typing && !settingsDialog.opened
                                       && !historyDialog.opened
                                       && !subtitleSearchDialog.opened && !asrDialog.opened
                                       && !signInDialog.opened && !learningOpen
    property bool subtitlesVisible: true
    property bool learningOpen: false
    property bool hadMedia: false
    readonly property var layouts: ["clean", "study", "cinema"]
    readonly property var speeds: [0.5, 0.75, 0.9, 1, 1.1, 1.25, 1.5, 2]
    readonly property MpvItem player: playerView.player

    function applyWindowBlur() {
        WindowBlur.setBlurBehind(window, Theme.glassVariant && !fullscreen, Theme.bg)
    }
    Component.onCompleted: applyWindowBlur()
    onFullscreenChanged: applyWindowBlur()
    Connections {
        target: Theme
        function onGlassVariantChanged() { window.applyWindowBlur() }
        function onBgChanged() { window.applyWindowBlur() }
    }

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
        settingsDialog.openPage(page)
    }

    function openWord(word, scenePos, cueIndex) {
        if (word.length > 0)
            dictionary.openAt(word, scenePos, cueIndex === undefined ? -1 : cueIndex)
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
        dictionary.close()
        shortcuts.close()
        subtitleSearchDialog.close()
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
        if (learningOpen)
            return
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
        visible: !window.fullscreen
        learningOpen: window.learningOpen
        onPracticeRequested: practice => window.learningOpen = practice
        session: appSession
        onHomeRequested: window.goHome()
        onOpenRequested: videoDialog.open()
        onCycleLayoutRequested: window.cycleLayout()
        onSettingsRequested: settingsDialog.open()
        onHistoryRequested: historyDialog.open()
        onLearningRequested: window.learningOpen = !window.learningOpen
        onTranslateRequested: window.toggleTranslate()
        onShortcutsRequested: shortcuts.open()
    }

    // Glass main background (#162): a translucent liquid-glass
    // surface over the transparent window, so the underneath window
    // colour is sensed through it. Subtle gradient and top highlight
    // only -- no image and no wash shapes behind the panels.
    // Blur-behind is requested from the compositor where supported
    // (WindowBlur); otherwise the tint alone carries the effect.
    Item {
        anchors.fill: parent
        visible: Theme.glassVariant && !window.fullscreen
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
        visible: !appSession.hasMedia && !window.learningOpen
        session: appSession
        player: window.player
        onOpenFileRequested: videoDialog.open()
        onPodcastsRequested: podcastDialog.open()
    }

    PlayerView {
        id: playerView
        anchors.fill: parent
        // Fullscreen is exactly as before: no top bar and no reserved
        // margin. Only windowed Cinema lets the player run under the
        // transparent top bar.
        anchors.topMargin: window.cinemaOverlay || window.fullscreen ? 0 : 48
        visible: appSession.hasMedia && !window.learningOpen
        session: appSession
        fullscreen: window.fullscreen
        subtitlesVisible: window.subtitlesVisible
        onWordClicked: (word, pos, cue) => window.openWord(word, pos, cue)
        onToggleFullscreenRequested: window.toggleFullscreen()
        onLoadSubtitleRequested: subtitleDialog.open()
        onLoadTranslationRequested: translationDialog.open()
        onSubtitleSearchRequested: if (Plugins.subtitleSearchAvailable) subtitleSearchDialog.open()
        onGenerateSubtitlesRequested: if (Plugins.speechAvailable) asrDialog.open()
    }

    DropArea {
        anchors.fill: parent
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

    LearningView {
        id: learningView
        anchors.fill: parent
        anchors.topMargin: window.fullscreen ? 0 : 48
        visible: window.learningOpen
        session: appSession
        onBackRequested: window.learningOpen = false
        onSettingsRequested: settingsDialog.openPage("plugins")
    }

    DictionaryPopup {
        id: dictionary
        session: appSession
        player: window.player
    }

    SettingsDialog {
        id: settingsDialog
        session: appSession
        onShortcutsRequested: shortcuts.open()
        onSignInRequested: (purpose, key) => signInDialog.ask(purpose, key)
    }

    HistoryDialog {
        id: historyDialog
        objectName: "historyDialog"
        session: appSession
        onPlayRequested: location => window.playFromHistory(location)
    }

    SignInDialog {
        id: signInDialog
        onAcceptedSignIn: window.applySignIn(purpose, pendingKey)
    }

    ShortcutsOverlay {
        id: shortcuts
    }

    FileDialog {
        id: videoDialog
        title: qsTr("Open a video")
        nameFilters: [qsTr("Videos (*.mkv *.mp4 *.webm *.mov *.m4v *.avi *.ts *.m2ts *.mka *.mp3 *.flac *.ogg *.opus)"),
                      qsTr("All files (*)")]
        onAccepted: appSession.openUrl(selectedFile)
    }

    FileDialog {
        id: subtitleDialog
        title: qsTr("Load subtitles")
        nameFilters: [qsTr("Subtitles (*.srt *.vtt *.ass *.ssa)"), qsTr("All files (*)")]
        onAccepted: appSession.loadSubtitleFile(selectedFile)
    }

    FileDialog {
        id: translationDialog
        title: qsTr("Load translation subtitles")
        nameFilters: [qsTr("Subtitles (*.srt *.vtt *.ass *.ssa)"), qsTr("All files (*)")]
        onAccepted: appSession.loadTranslationFile(selectedFile)
    }

    SubtitleSearchDialog {
        id: subtitleSearchDialog
        session: appSession
    }

    PodcastDialog {
        id: podcastDialog
        session: appSession
    }

    AsrDialog {
        id: asrDialog
        objectName: "asrDialog"
        session: appSession
    }
    // Speech add-on removed/disabled while its dialog is open: the
    // feature surface goes away with it (#133).
    Connections {
        target: Plugins
        function onChanged() {
            if (!Plugins.speechAvailable && asrDialog.opened)
                asrDialog.close()
            if (!Plugins.subtitleSearchAvailable && subtitleSearchDialog.opened)
                subtitleSearchDialog.close()
            if (!Plugins.podcastAvailable && podcastDialog.opened)
                podcastDialog.close()
        }
    }

    // ── Keyboard (mpv-like) ──
    // ApplicationShortcut: still fire while the dictionary popup has keyboard focus.
    Shortcut {
        sequences: ["Space", "K"]
        context: Qt.ApplicationShortcut
        enabled: window.playerKeys
        onActivated: {
            const resume = dictionary.opened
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
        enabled: window.fullscreen && !dictionary.opened && !settingsDialog.opened && !historyDialog.opened && !shortcuts.opened
                 && !subtitleSearchDialog.opened && !asrDialog.opened && !signInDialog.opened
                 && !window.learningOpen
        onActivated: window.showNormal()
    }
    Shortcut { sequence: "Ctrl+O"; context: Qt.ApplicationShortcut; onActivated: videoDialog.open() }
    Shortcut {
        sequence: "Ctrl+W"
        context: Qt.ApplicationShortcut
        enabled: appSession.hasMedia || window.learningOpen
        onActivated: window.goHome()
    }
    Shortcut { sequence: "Ctrl+,"; context: Qt.ApplicationShortcut; onActivated: settingsDialog.open() }
    Shortcut {
        sequence: "H"
        context: Qt.ApplicationShortcut
        enabled: !window.typing || historyDialog.opened
        onActivated: historyDialog.opened ? historyDialog.close() : historyDialog.open()
    }
    Shortcut { sequences: ["?", "F1"]; enabled: !window.typing; onActivated: shortcuts.open() }
    Shortcut { sequence: "Ctrl+Q"; context: Qt.ApplicationShortcut; onActivated: Qt.quit() }
}

