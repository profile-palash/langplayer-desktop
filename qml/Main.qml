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
    color: Theme.bg

    Material.theme: Material.Dark
    Material.accent: Theme.cyan
    Material.primary: Theme.panel
    Material.background: Theme.panel
    Material.foreground: Theme.text

    readonly property bool fullscreen: visibility === Window.FullScreen
    readonly property bool typing: activeFocusItem instanceof TextInput || activeFocusItem instanceof TextEdit
    readonly property bool playerKeys: appSession.hasMedia && !typing && !settingsDialog.opened
                                       && !openSubtitlesDialog.opened
    property bool subtitlesVisible: true
    property bool hadMedia: false
    readonly property var layouts: ["clean", "study", "cinema"]
    readonly property var speeds: [0.5, 0.75, 0.9, 1, 1.1, 1.25, 1.5, 2]
    readonly property MpvItem player: playerView.player

    Session {
        id: appSession
        player: playerView.player
        onOsd: message => playerView.showOsd(message)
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

    function openWord(word, scenePos) {
        if (word.length > 0)
            dictionary.openAt(word, scenePos)
    }

    // Popups opened while studying close when playback continues, so Space / A / S / D stay on the
    // keyboard — no need to reach for the mouse.
    function dismissStudyPopups() {
        dictionary.close()
        shortcuts.close()
        openSubtitlesDialog.close()
    }

    Connections {
        target: window.player
        function onPausedChanged() {
            if (!window.player.paused)
                window.dismissStudyPopups()
        }
    }

    header: TopBar {
        visible: !window.fullscreen
        session: appSession
        onHomeRequested: appSession.close()
        onOpenRequested: videoDialog.open()
        onCycleLayoutRequested: window.cycleLayout()
        onSettingsRequested: settingsDialog.open()
        onShortcutsRequested: shortcuts.open()
    }

    HomeView {
        id: homeView
        anchors.fill: parent
        visible: !appSession.hasMedia
        session: appSession
        player: window.player
        onOpenFileRequested: videoDialog.open()
    }

    PlayerView {
        id: playerView
        anchors.fill: parent
        visible: appSession.hasMedia
        session: appSession
        fullscreen: window.fullscreen
        subtitlesVisible: window.subtitlesVisible
        onWordClicked: (word, pos) => window.openWord(word, pos)
        onToggleFullscreenRequested: window.toggleFullscreen()
        onLoadSubtitleRequested: subtitleDialog.open()
        onOpenSubtitlesRequested: openSubtitlesDialog.open()
    }

    DropArea {
        anchors.fill: parent
        onDropped: drop => {
            if (!drop.hasUrls)
                return
            const url = drop.urls[0]
            if (/\.(srt|vtt|ass|ssa)$/i.test(url.toString()) && appSession.hasMedia)
                appSession.loadSubtitleFile(url)
            else
                appSession.openUrl(url)
            drop.accept()
        }
    }

    DictionaryPopup {
        id: dictionary
        session: appSession
        player: window.player
        onStudyKey: key => {
            if (key === Qt.Key_Space || key === Qt.Key_K)
                window.player.togglePause()
            else if (key === Qt.Key_A)
                appSession.stepSubtitle(-1)
            else if (key === Qt.Key_S)
                appSession.repeatSubtitle()
            else if (key === Qt.Key_D)
                appSession.stepSubtitle(1)
        }
    }

    SettingsDialog {
        id: settingsDialog
        session: appSession
        onShortcutsRequested: shortcuts.open()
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

    OpenSubtitlesDialog {
        id: openSubtitlesDialog
        session: appSession
    }

    // ── Keyboard (mpv-like) ──
    // ApplicationShortcut: these still work while the dictionary popup has keyboard focus.
    Shortcut {
        sequences: ["Space", "K"]
        context: Qt.ApplicationShortcut
        enabled: window.playerKeys
        onActivated: {
            window.dismissStudyPopups()
            window.player.togglePause()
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
            appSession.stepSubtitle(-1)
        }
    }
    Shortcut {
        sequence: "S"
        context: Qt.ApplicationShortcut
        enabled: window.playerKeys
        onActivated: {
            window.dismissStudyPopups()
            appSession.repeatSubtitle()
        }
    }
    Shortcut {
        sequence: "D"
        context: Qt.ApplicationShortcut
        enabled: window.playerKeys
        onActivated: {
            window.dismissStudyPopups()
            appSession.stepSubtitle(1)
        }
    }
    Shortcut {
        sequence: "Q"
        enabled: window.playerKeys
        onActivated: {
            appSession.autoPause = !appSession.autoPause
            playerView.showOsd(appSession.autoPause ? qsTr("Auto-pause on") : qsTr("Auto-pause off"))
        }
    }
    Shortcut { sequence: "J"; enabled: window.playerKeys; onActivated: appSession.cycleSubtitle() }
    Shortcut { sequences: ["#", "Shift+J"]; enabled: window.playerKeys; onActivated: appSession.cycleAudio() }
    Shortcut { sequence: "V"; enabled: window.playerKeys; onActivated: window.toggleSubtitlesVisible() }
    Shortcut {
        sequence: "T"
        enabled: window.playerKeys
        onActivated: {
            appSession.translateEnabled = !appSession.translateEnabled
            playerView.showOsd(appSession.translateEnabled ? qsTr("Translation on") : qsTr("Translation off"))
        }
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
        enabled: window.fullscreen && !dictionary.opened && !settingsDialog.opened && !shortcuts.opened
                 && !openSubtitlesDialog.opened
        onActivated: window.showNormal()
    }
    Shortcut { sequence: "Ctrl+O"; context: Qt.ApplicationShortcut; onActivated: videoDialog.open() }
    Shortcut {
        sequence: "Ctrl+W"
        context: Qt.ApplicationShortcut
        enabled: appSession.hasMedia
        onActivated: {
            window.dismissStudyPopups()
            appSession.close()
        }
    }
    Shortcut { sequence: "Ctrl+,"; context: Qt.ApplicationShortcut; onActivated: settingsDialog.open() }
    Shortcut { sequences: ["?", "F1"]; enabled: !window.typing; onActivated: shortcuts.open() }
    Shortcut { sequence: "Ctrl+Q"; context: Qt.ApplicationShortcut; onActivated: Qt.quit() }
}

