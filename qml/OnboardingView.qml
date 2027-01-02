pragma ComponentBehavior: Bound
import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
import LangPlayer

// First-run onboarding. One clear step at a time, big tap targets,
// plain words:
//   1. "I am learning"  — language to learn
//   2. "My language"    — language you speak
//   3. Start watching   — open a file, paste a link, or skip to Home
// Google sign-in and the Pro/Free choice are not part of first run.
// The four keys are taught by a small hint on the first video
// (PlayerView). Already Pro and existing signed-in users who
// finished onboarding go straight to the main screen. Main.qml
// hides every other screen while this is visible.
Rectangle {
    id: root
    objectName: "onboardingView"
    color: Theme.bg

    property string step: "learn" // learn | native | start
    readonly property bool shortWindow: height < 640
    readonly property int stepNumber: step === "learn" ? 1 : step === "native" ? 2 : 3
    // Popular first, Bangla among them; search reaches every language.
    readonly property var popularCodes: ["en", "bn", "es", "fr", "de", "ja",
                                         "ko", "zh-CN", "ar", "hi", "pt", "ru"]

    signal openFileRequested()
    signal openLinkRequested(string link)

    function syncStep() {
        if (Pro.languagesChosen && step !== "start" && step !== "native")
            step = "start"
        else if (!Pro.languagesChosen && step === "start")
            step = "learn"
    }
    Component.onCompleted: syncStep()
    Connections {
        target: Pro
        function onChanged() { root.syncStep() }
    }

    function finish() {
        Pro.finishLanguages()
        Pro.finishGuide()
    }

    function languageRows(query) {
        const all = Settings.languages
        const q = query.trim().toLowerCase()
        let rows = []
        if (q.length === 0) {
            for (const code of popularCodes) {
                for (const row of all) {
                    if (row.code === code) {
                        rows.push(row)
                        break
                    }
                }
            }
            return rows
        }
        for (const row of all) {
            if (row.name.toLowerCase().includes(q) || row.code.toLowerCase() === q)
                rows.push(row)
            if (rows.length >= 18)
                break
        }
        return rows
    }

    component BigButton: Button {
        id: bigButton
        Layout.fillWidth: true
        implicitHeight: root.shortWindow ? 48 : 56
        font.pixelSize: 17
        font.bold: true
        focusPolicy: Qt.NoFocus
        background: Rectangle {
            radius: height / 2
            color: bigButton.enabled ? (bigButton.flat ? Theme.glass : Theme.accent) : Theme.glassStrong
            opacity: bigButton.down ? 0.8 : 1
        }
        contentItem: Label {
            text: bigButton.text
            font: bigButton.font
            color: bigButton.enabled ? (bigButton.flat ? Theme.text : Theme.bg) : Theme.muted
            horizontalAlignment: Text.AlignHCenter
            verticalAlignment: Text.AlignVCenter
        }
    }
    component PlainText: Label {
        Layout.fillWidth: true
        wrapMode: Text.Wrap
        horizontalAlignment: Text.AlignHCenter
        color: Theme.muted
        font.pixelSize: 15
    }
    component Title: Label {
        Layout.fillWidth: true
        wrapMode: Text.Wrap
        horizontalAlignment: Text.AlignHCenter
        color: Theme.text
        font.pixelSize: root.shortWindow ? 26 : 28
        font.bold: true
    }

    // One language screen: popular grid + search. Tapping a language
    // saves it and moves on.
    component LanguageStep: ColumnLayout {
        id: langStep
        property string heading: ""
        property string subheading: ""
        property string currentCode: ""
        signal picked(string code)
        Layout.fillWidth: true
        spacing: root.shortWindow ? 8 : 12

        Title { text: langStep.heading }
        PlainText { text: langStep.subheading }
        TextField {
            id: searchField
            objectName: "onboardingLanguageSearch"
            Layout.fillWidth: true
            implicitHeight: root.shortWindow ? 44 : 52
            font.pixelSize: 16
            placeholderText: qsTr("Search languages")
        }
        GridLayout {
            Layout.fillWidth: true
            columns: 3
            columnSpacing: 10
            rowSpacing: root.shortWindow ? 8 : 10
            Repeater {
                model: root.languageRows(searchField.text)
                delegate: Rectangle {
                    id: langCard
                    required property var modelData
                    Layout.fillWidth: true
                    implicitHeight: root.shortWindow ? 52 : 64
                    radius: 16
                    color: Theme.panel
                    border.width: langCard.modelData.code === langStep.currentCode ? 2 : 0
                    border.color: Theme.accent
                    Label {
                        anchors.centerIn: parent
                        width: parent.width - 16
                        horizontalAlignment: Text.AlignHCenter
                        elide: Text.ElideRight
                        text: langCard.modelData.name
                        color: Theme.text
                        font.pixelSize: 17
                        font.bold: langCard.modelData.code === langStep.currentCode
                    }
                    MouseArea {
                        anchors.fill: parent
                        hoverEnabled: true
                        cursorShape: Qt.PointingHandCursor
                        onClicked: langStep.picked(langCard.modelData.code)
                    }
                }
            }
        }
        PlainText {
            visible: root.languageRows(searchField.text).length === 0
            text: qsTr("No language found. Try another name.")
        }
        PlainText {
            font.pixelSize: 13
            text: qsTr("You can change this later in Settings.")
        }
    }

    // Scrolls if a step is ever taller than the window, so the title
    // and Back are never cut off.
    Flickable {
        id: flick
        anchors.fill: parent
        contentWidth: width
        contentHeight: Math.max(height, column.implicitHeight + 32)
        clip: true
        boundsBehavior: Flickable.StopAtBounds
        interactive: contentHeight > height

        ColumnLayout {
            id: column
            anchors.horizontalCenter: parent.horizontalCenter
            y: Math.max(16, Math.round((flick.height - implicitHeight) / 2))
            width: Math.min(640, flick.width - 48)
            spacing: root.shortWindow ? 8 : 16

            Label {
                Layout.fillWidth: true
                horizontalAlignment: Text.AlignHCenter
                text: "LangPlayer"
                color: Theme.text
                font.pixelSize: 20
                font.bold: true
            }
            Label {
                objectName: "onboardingProgress"
                Layout.fillWidth: true
                horizontalAlignment: Text.AlignHCenter
                text: qsTr("Step %1 of 3").arg(root.stepNumber)
                color: Theme.muted
                font.pixelSize: 13
            }

            // Step 1: language to learn.
            LanguageStep {
                visible: root.step === "learn"
                heading: qsTr("I am learning")
                subheading: qsTr("Which language do you want to learn?")
                currentCode: Settings.studyLang
                onPicked: code => {
                    Settings.studyLang = code
                    root.step = "native"
                }
            }

            // Step 2: native language.
            ColumnLayout {
                Layout.fillWidth: true
                spacing: 8
                visible: root.step === "native"
                LanguageStep {
                    heading: qsTr("My language")
                    subheading: qsTr("Which language do you speak?")
                    currentCode: Settings.nativeLang
                    onPicked: code => {
                        Settings.nativeLang = code
                        Pro.finishLanguages()
                        root.step = "start"
                    }
                }
                Button {
                    objectName: "nativeBack"
                    Layout.alignment: Qt.AlignHCenter
                    text: qsTr("Back")
                    flat: true
                    focusPolicy: Qt.NoFocus
                    onClicked: root.step = "learn"
                }
            }

            // Step 3: open a video, or skip to Home.
            ColumnLayout {
                Layout.fillWidth: true
                spacing: 12
                visible: root.step === "start"
                Title { text: qsTr("Start watching") }
                PlainText { text: qsTr("Open a video to begin. You can sign in later if you want to save and sync.") }

                BigButton {
                    objectName: "onboardingOpenFile"
                    text: qsTr("Open a file from this computer")
                    flat: true
                    onClicked: {
                        root.finish()
                        root.openFileRequested()
                    }
                }

                RowLayout {
                    Layout.fillWidth: true
                    spacing: 8
                    TextField {
                        id: linkField
                        objectName: "onboardingLinkField"
                        Layout.fillWidth: true
                        implicitHeight: root.shortWindow ? 48 : 52
                        font.pixelSize: 15
                        placeholderText: qsTr("Paste a video link…")
                        selectByMouse: true
                        onAccepted: playLink()
                    }
                    Button {
                        objectName: "onboardingPlayLink"
                        implicitHeight: root.shortWindow ? 48 : 52
                        implicitWidth: 118
                        focusPolicy: Qt.NoFocus
                        enabled: linkField.text.trim().length > 0
                        text: qsTr("Play")
                        font.pixelSize: 15
                        font.bold: true
                        onClicked: playLink()
                    }
                }
                function playLink() {
                    const text = linkField.text.trim()
                    if (text.length === 0)
                        return
                    linkField.clear()
                    root.finish()
                    root.openLinkRequested(text)
                }

                Button {
                    objectName: "onboardingSkip"
                    Layout.alignment: Qt.AlignHCenter
                    text: qsTr("Skip for now")
                    flat: true
                    font.pixelSize: 16
                    focusPolicy: Qt.NoFocus
                    onClicked: root.finish()
                }
                Button {
                    Layout.alignment: Qt.AlignHCenter
                    text: qsTr("Back")
                    flat: true
                    focusPolicy: Qt.NoFocus
                    onClicked: root.step = "native"
                }
            }
        }
    }
}
