pragma ComponentBehavior: Bound
import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
import LangPlayer

// Audio files and podcasts have no picture. Draw a listening view under
// the same gestures, subtitles and playback controls as the video player.
Rectangle {
    id: audio
    required property var session
    required property var player
    property real subtitleAreaHeight: 0
    property int cornerRadius: 12
    property int controlsHeight: 84
    property bool cinema: false

    readonly property string title: {
        if (!session) return ""
        const name = session.mediaName || ""
        const local = !session.location.match(/^https?:/i)
        const cleaned = local ? name.replace(/\.(mp3|mka|flac|ogg|opus|wav|m4a|aac|wma|aiff|aif)$/i, "") : name
        return cleaned.length > 0 ? cleaned : qsTr("Audio")
    }
    property string metadataSummary: ""
    function refreshMetadata() {
        metadataSummary = ""
        if (!session || !session.loaded || !player || session.podcast)
            return
        const meta = player.mpvProperty("metadata") || ({})
        let artist = "", album = ""
        for (const key in meta) {
            const k = key.toLowerCase()
            if (k === "artist") artist = String(meta[key]).trim()
            if (k === "album") album = String(meta[key]).trim()
        }
        const parts = []
        if (artist.length) parts.push(artist)
        if (album.length && album !== artist && album !== title) parts.push(album)
        metadataSummary = parts.join(" · ")
    }
    onVisibleChanged: refreshMetadata()
    Connections {
        target: audio.session
        function onMediaChanged() { audio.refreshMetadata() }
    }

    readonly property string sourceName: {
        if (metadataSummary.length > 0)
            return metadataSummary
        if (!session) return ""
        if (session.podcast)
            return session.podcastSource.length > 0 ? session.podcastSource : qsTr("Podcast")
        return session.location.match(/^https?:/i) ? Settings.recentSource(session.location) : qsTr("Audio file")
    }
    readonly property bool compact: width < 500 || height < 300
    readonly property int shade: {
        let n = 0
        const t = title
        for (let i = 0; i < t.length; ++i)
            n = (n * 31 + t.charCodeAt(i)) % 3
        return n
    }
    readonly property color topColor: [ "#263b68", "#3c2d68", "#174f59" ][shade]
    readonly property color bottomColor: [ "#111a32", "#19152e", "#0e252e" ][shade]
    readonly property color accentColor: [ "#9bbcff", "#c5adff", "#8de0d2" ][shade]
    readonly property bool subtitlesOver: subtitlesActive
    property bool subtitlesActive: false

    clip: true
    radius: audio.cornerRadius

    gradient: Gradient {
        orientation: Gradient.Vertical
        GradientStop { position: 0.0; color: audio.topColor }
        GradientStop { position: 1.0; color: audio.bottomColor }
    }

    Item {
        id: decorations
        anchors.fill: parent
        clip: true

        Rectangle {
            width: Math.max(audio.width, audio.height) * 0.75
            height: width
            radius: width / 2
            x: audio.width - width * 0.62
            y: -height * 0.38
            color: Qt.rgba(audio.accentColor.r, audio.accentColor.g, audio.accentColor.b, 0.06)
            border.color: Qt.rgba(1, 1, 1, 0.06)
        }
        Rectangle {
            width: Math.max(audio.width, audio.height) * 0.55
            height: width
            radius: width / 2
            x: audio.width - width * 0.48
            y: -height * 0.25
            color: "transparent"
            border.color: Qt.rgba(1, 1, 1, 0.07)
        }
    }

    Item {
        id: body
        anchors.left: parent.left
        anchors.right: parent.right
        anchors.top: parent.top
        anchors.bottom: parent.bottom
        anchors.topMargin: audio.cinema ? 56 : 12
        anchors.bottomMargin: audio.controlsHeight + (audio.subtitlesOver ? audio.subtitleAreaHeight : 0)

        readonly property real gap: audio.compact ? 16 : Math.min(76, audio.width * 0.075)
        readonly property real artSize: Math.max(40, Math.min(audio.compact ? 112 : 240,
                                                height - (audio.compact ? 12 : 36), audio.width * 0.30))
        readonly property real textWidth: Math.max(80, Math.min(audio.compact ? 340 : 480,
                                                 audio.width - artSize - gap - (audio.compact ? 36 : 80)))

        Item {
            id: content
            anchors.centerIn: parent
            width: body.artSize + body.gap + body.textWidth
            height: Math.max(body.artSize, details.implicitHeight)

            // A record peeking out behind the cover.
            Rectangle {
                width: body.artSize * 0.96
                height: width
                radius: width / 2
                x: Math.max(0, Math.min(body.artSize * 0.22, body.gap - 16 + body.artSize * 0.04))
                y: (parent.height - height) / 2
                color: "#181c2b"
                border.color: Qt.rgba(1, 1, 1, 0.16)
                visible: !audio.compact

                Repeater {
                    model: 3
                    delegate: Rectangle {
                        required property int index
                        anchors.centerIn: parent
                        width: parent.width * (0.86 - index * 0.16)
                        height: width
                        radius: width / 2
                        color: "transparent"
                        border.color: Qt.rgba(1, 1, 1, 0.09)
                    }
                }
            }

            Rectangle {
                id: cover
                objectName: "audioArtwork"
                width: body.artSize
                height: width
                x: 0
                y: (parent.height - height) / 2
                radius: audio.compact ? 12 : 20
                clip: true
                gradient: Gradient {
                    orientation: Gradient.Vertical
                    GradientStop { position: 0.0; color: [ "#6c8fd6", "#9275cc", "#438f91" ][audio.shade] }
                    GradientStop { position: 1.0; color: [ "#304b91", "#513d89", "#225c6b" ][audio.shade] }
                }
                border.color: Qt.rgba(1, 1, 1, 0.22)

                Rectangle {
                    anchors.centerIn: parent
                    width: parent.width * 0.76
                    height: width
                    radius: width / 2
                    color: Qt.rgba(1, 1, 1, 0.06)
                    border.color: Qt.rgba(1, 1, 1, 0.15)
                }
                Rectangle {
                    anchors.centerIn: parent
                    width: parent.width * 0.53
                    height: width
                    radius: width / 2
                    color: Qt.rgba(1, 1, 1, 0.10)
                    border.color: Qt.rgba(1, 1, 1, 0.18)
                }
                Icon {
                    anchors.centerIn: parent
                    name: "audio"
                    size: Math.max(20, Math.round(cover.width * 0.30))
                    color: "white"
                }
            }

            ColumnLayout {
                id: details
                x: body.artSize + body.gap
                y: Math.round((parent.height - height) / 2)
                width: body.textWidth
                spacing: audio.compact ? 5 : 12

                RowLayout {
                    Layout.fillWidth: true
                    spacing: 7
                    Rectangle {
                        implicitWidth: 7; implicitHeight: 7; radius: 3.5
                        color: audio.accentColor
                    }
                    Label {
                        Layout.fillWidth: true
                        Layout.minimumWidth: 0
                        text: (audio.session && audio.session.podcast ? qsTr("Podcast") : qsTr("Now listening"))
                              + (audio.player && audio.player.paused ? qsTr(" · Paused") : "")
                        color: audio.accentColor
                        font.pixelSize: audio.compact ? 11 : 13
                        font.bold: true
                        elide: Text.ElideRight
                    }
                }

                Label {
                    objectName: "audioTitle"
                    Layout.fillWidth: true
                    Layout.minimumWidth: 0
                    text: audio.title
                    textFormat: Text.PlainText
                    color: "white"
                    font.pixelSize: audio.compact ? 18 : audio.width > 900 ? 34 : 28
                    font.bold: true
                    wrapMode: Text.WrapAtWordBoundaryOrAnywhere
                    maximumLineCount: audio.compact ? 2 : 3
                    elide: Text.ElideRight
                    ToolTip.visible: titleHover.hovered && truncated
                    ToolTip.text: audio.title
                    HoverHandler { id: titleHover }
                }

                Label {
                    Layout.fillWidth: true
                    Layout.minimumWidth: 0
                    text: audio.sourceName
                    textFormat: Text.PlainText
                    color: "#e0e4ef"
                    font.pixelSize: audio.compact ? 12 : 15
                    elide: Text.ElideRight
                }

                Row {
                    Layout.topMargin: audio.compact ? 2 : 6
                    spacing: audio.compact ? 3 : 4
                    Layout.preferredHeight: audio.compact ? 18 : 32
                    visible: body.height >= 110
                    Repeater {
                        model: audio.compact ? 15 : 25
                        delegate: Item {
                            id: bar
                            required property int index
                            width: audio.compact ? 3 : 4
                            height: audio.compact ? 18 : 32
                            readonly property real level: 0.25 + 0.75 * Math.abs(Math.sin((index + 1) * 1.71) * Math.cos(index * 0.37))
                            Rectangle {
                                anchors.centerIn: parent
                                width: parent.width
                                height: Math.max(3, parent.height * bar.level * (wave.enabled ? wave.phaseFor(bar.index) : 0.55))
                                radius: width / 2
                                color: audio.accentColor
                                opacity: 0.55 + 0.45 * bar.level
                            }
                        }
                    }
                }
            }
        }
    }

    // Decorative motion only; it stops when playback is paused.
    Item {
        id: wave
        visible: false
        property real time
        readonly property bool enabled: audio.visible && audio.player && !audio.player.paused
        function phaseFor(index) { return 0.60 + 0.40 * Math.abs(Math.sin(time + index * 0.8)) }
        NumberAnimation on time {
            from: 0; to: 6.283185; duration: 2400; loops: Animation.Infinite
            running: wave.enabled
        }
    }

    readonly property rect coverRect: Qt.rect(
        body.x + content.x + cover.x,
        body.y + content.y + cover.y,
        cover.width, cover.height)
}
