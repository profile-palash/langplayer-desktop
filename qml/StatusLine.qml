pragma ComponentBehavior: Bound
import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
import LangPlayer

// One place for live messages, whatever page started the job. Each source
// gives its latest message as {key, text, busy, problem, percent, serial}
// (src/livestatus.h); the newest message is shown, and older ones that
// still matter come back when it ends. A finished message clears itself. A
// problem stays until its source says something new or the user dismisses it.
RowLayout {
    id: line
    property var entries: []
    property int clearAfter: 6000

    // Messages that still count, newest first.
    property var messages: []
    readonly property var current: messages.length > 0 ? messages[0] : null
    readonly property string text: current ? wording(current) : ""
    readonly property bool busy: current !== null && current.busy === true
    readonly property bool problem: current !== null && current.problem === true

    // Last message handled for each source, so one that was cleared or
    // dismissed does not return when another source changes.
    property var handled: ({})
    property int order: 0
    property bool started: false

    spacing: 8

    function wording(message) {
        return message.busy && message.percent >= 0
               ? qsTr("%1 %2%").arg(message.text).arg(message.percent) : message.text
    }
    function sync() {
        const next = []
        for (const entry of entries) {
            const old = messages.find(m => m.key === entry.key)
            const known = handled[entry.key] === entry.serial
            handled[entry.key] = entry.serial
            if (!entry.text)
                continue
            if (entry.busy) {
                // A new percentage is not a new message.
                const same = old && old.busy && old.text === entry.text
                next.push(Object.assign({}, entry, { order: same ? old.order : ++order }))
            } else if (known) {
                if (old && !old.busy)
                    next.push(old)
            } else if (started || entry.problem) {
                // Finished before this line existed: old news, unless
                // it is a problem nobody has seen.
                next.push(Object.assign({}, entry, {
                    order: ++order,
                    until: entry.problem ? 0 : Date.now() + Math.max(clearAfter, entry.text.length * 70)
                }))
            }
        }
        show(next)
    }
    function show(next) {
        const before = current ? current.text : ""
        next.sort((a, b) => b.order - a.order)
        messages = next
        // Qt 6.8 and newer; screen readers still get the text without it.
        if (current && current.text !== before && Accessible.announce)
            Accessible.announce(current.text, current.problem ? Accessible.Assertive : Accessible.Polite)
        if (!current)
            fullText.pinned = false
        scheduleClear()
    }
    function scheduleClear() {
        const ends = messages.filter(m => m.until > 0).map(m => m.until)
        if (ends.length === 0) {
            clearTimer.stop()
            return
        }
        clearTimer.interval = Math.max(1, Math.min(...ends) - Date.now())
        clearTimer.restart()
    }
    function dismiss() {
        if (current && !current.busy)
            show(messages.slice(1))
    }

    onEntriesChanged: if (started) Qt.callLater(sync)
    Component.onCompleted: {
        sync()
        started = true
    }

    Timer {
        id: clearTimer
        onTriggered: {
            // Never take away a message someone is still reading.
            if (hover.hovered || fullText.pinned) {
                interval = 1000
                restart()
                return
            }
            line.show(line.messages.filter(m => !(m.until > 0) || m.until > Date.now()))
        }
    }

    Item {
        Layout.preferredWidth: 20
        Layout.preferredHeight: 20
        visible: line.current !== null
        BusyIndicator {
            anchors.fill: parent
            padding: 0
            visible: line.busy
            running: visible
        }
        Icon {
            anchors.centerIn: parent
            visible: !line.busy && !line.problem
            name: "check"
            size: 20
            color: Theme.muted
        }
        // Not colour alone: the built-in themes have no red.
        Rectangle {
            anchors.centerIn: parent
            visible: line.problem
            width: 18
            height: 18
            radius: 9
            color: Theme.text
            Label {
                anchors.centerIn: parent
                text: "!"
                color: Theme.bg
                font.pixelSize: 13
                font.bold: true
                Accessible.ignored: true
            }
        }
    }
    Label {
        id: label
        objectName: "statusLineText"
        Layout.fillWidth: true
        text: line.text
        color: line.problem ? Theme.text : Theme.muted
        font.pixelSize: 13
        wrapMode: Text.Wrap
        maximumLineCount: 2
        elide: Text.ElideRight
        Accessible.role: line.problem ? Accessible.AlertMessage : Accessible.StaticText
        Accessible.name: line.problem ? qsTr("Problem: %1").arg(line.text) : line.text
        HoverHandler { id: hover }
        TapHandler { onTapped: fullText.pinned = !fullText.pinned && fullText.useful }
        ToolTip {
            id: fullText
            objectName: "statusLineFullText"
            property bool pinned: false
            readonly property bool useful: label.truncated || line.messages.length > 1
            visible: useful && (pinned || hover.hovered)
            delay: pinned ? 0 : 300
            width: Math.min(implicitWidth, line.width)
            text: line.messages.map(m => line.wording(m)).join("\n\n")
        }
    }
    Label {
        objectName: "statusLineMore"
        visible: line.messages.length > 1
        text: qsTr("+%1 more").arg(line.messages.length - 1)
        color: Theme.muted
        font.pixelSize: 13
    }
    IconButton {
        objectName: "statusLineDismiss"
        visible: line.problem
        iconName: "close"
        iconSize: 16
        padding: 0
        topInset: 0
        bottomInset: 0
        Layout.preferredWidth: 28
        Layout.preferredHeight: 28
        tip: qsTr("Hide this message")
        Accessible.name: tip
        onClicked: line.dismiss()
    }
}
