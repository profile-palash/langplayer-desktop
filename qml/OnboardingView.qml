pragma ComponentBehavior: Bound
import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
import LangPlayer

// First-run onboarding (#241). One clear step at a time, big tap
// targets, plain words: learning language, native language, Google
// sign-in, then — only for a new/Free account — a Pro-focused
// choice and a short A/S/D/Space guide. Already Pro and existing
// signed-in users go straight to the main screen. Main.qml hides
// every other screen while this is visible.
Rectangle {
    id: root
    objectName: "onboardingView"
    color: Theme.bg

    // Local step for the signed-out part; after sign-in the step
    // follows the account state, so quitting and reopening resumes
    // in the right place.
    property string step: "learn" // learn | native | signin | choose | pro | guide
    readonly property bool signedIn: Pro.signedIn || Pro.active
    readonly property bool shortWindow: height < 640
    // Popular first, Bangla among them; search reaches every language.
    readonly property var popularCodes: ["en", "bn", "es", "fr", "de", "ja",
                                         "ko", "zh-CN", "ar", "hi", "pt", "ru"]

    function syncStep() {
        if (Pro.guideRequired)
            step = "guide"
        else if (signedIn && !Pro.planChosen && !Pro.proOwned)
            step = "choose"
        else if (signedIn && Pro.planChosen && Pro.accountChoice === "pro" && !Pro.proOwned)
            step = "pro"
        else if (!signedIn && Pro.languagesChosen)
            step = "signin"
        else if (!signedIn && step !== "learn" && step !== "native")
            step = "learn"
        // Signed in and already Pro (or guide done): onboarding is
        // not required and Main.qml hides this view — direct main.
    }
    Component.onCompleted: syncStep()
    Connections {
        target: Pro
        function onChanged() { root.syncStep() }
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
            color: bigButton.enabled ? (bigButton.flat ? Theme.text : Theme.accentText) : Theme.muted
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
    // saves it and moves on. Hover note: changeable later.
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
                        ToolTip.visible: containsMouse && langStep.visible
                        ToolTip.text: qsTr("You can change this later in Settings.")
                        ToolTip.delay: 300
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
    // and Back are never cut off in a small window.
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
                spacing: 10
                visible: root.step === "native"
                LanguageStep {
                    heading: qsTr("My language")
                    subheading: qsTr("Which language do you speak?")
                    currentCode: Settings.nativeLang
                    onPicked: code => {
                        Settings.nativeLang = code
                        Pro.finishLanguages()
                        root.step = "signin"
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

            // Step 3: Google only. Internet is needed this first time.
            ColumnLayout {
                Layout.fillWidth: true
                spacing: 14
                visible: root.step === "signin"
                Title { text: qsTr("Sign in with Google") }
                PlainText {
                    text: qsTr("Use your Google account. We save your name and email address only.")
                }
                PlainText {
                    text: qsTr("You need internet for this first sign-in.")
                }
                BigButton {
                    text: qsTr("Continue with Google")
                    enabled: !Pro.busy
                    onClicked: Pro.signInWithGoogle()
                }
                BigButton {
                    visible: Pro.busy
                    text: qsTr("Cancel")
                    flat: true
                    onClicked: Pro.cancelSignIn()
                }
                Button {
                    Layout.alignment: Qt.AlignHCenter
                    // Back to languages only during first setup; a later
                    // sign-out goes straight to sign-in.
                    visible: !Pro.guideRequired && Pro.accountChoice.length === 0 && !Pro.busy
                    text: qsTr("Back")
                    flat: true
                    focusPolicy: Qt.NoFocus
                    onClicked: root.step = "native"
                }
            }

            // Step 4 (new/Free account only): Pro big, Start free small.
            ColumnLayout {
                Layout.fillWidth: true
                spacing: 14
                visible: root.step === "choose"
                Title { text: qsTr("Choose Pro or Free") }
                PlainText {
                    text: Pro.name.length > 0 ? qsTr("Signed in as %1 (%2)").arg(Pro.name).arg(Pro.email) : qsTr("Signed in as %1").arg(Pro.email)
                }
                Rectangle {
                    Layout.fillWidth: true
                    implicitHeight: proCardColumn.implicitHeight + 40
                    radius: 20
                    color: Theme.panel
                    border.width: 2
                    border.color: Theme.accent
                    ColumnLayout {
                        id: proCardColumn
                        anchors.fill: parent
                        anchors.margins: 20
                        spacing: 8
                        Label {
                            Layout.fillWidth: true
                            horizontalAlignment: Text.AlignHCenter
                            text: qsTr("Pro")
                            color: Theme.text
                            font.pixelSize: 30
                            font.bold: true
                        }
                        PlainText { text: qsTr("Every add-on unlocked: translation, dictionary, voices, games, backup and more.") }
                        PlainText { text: qsTr("Core stays free. Pro supports development.") }
                        PlainText {
                            text: qsTr("%1 a month or %2 a year. Cancel any time.").arg(Pro.monthlyPriceText).arg(Pro.yearlyPriceText)
                        }
                        BigButton {
                            text: qsTr("Get Pro")
                            onClicked: { Pro.chooseAccount("pro"); root.step = "pro" }
                        }
                    }
                }
                Button {
                    objectName: "startFreeButton"
                    Layout.alignment: Qt.AlignHCenter
                    text: qsTr("Start with free")
                    flat: true
                    font.pixelSize: 16
                    focusPolicy: Qt.NoFocus
                    onClicked: Pro.chooseAccount("free")
                }
                PlainText {
                    font.pixelSize: 13
                    text: qsTr("Free: watch videos and learn words. Add-ons are not included.")
                }
            }

            // Step 5 (Pro choice only): pay or use a code.
            ColumnLayout {
                Layout.fillWidth: true
                spacing: 14
                visible: root.step === "pro"
                Title { text: qsTr("Get Pro") }
                PlainText {
                    text: Pro.name.length > 0 ? qsTr("Signed in as %1 (%2)").arg(Pro.name).arg(Pro.email) : qsTr("Signed in as %1").arg(Pro.email)
                }
                PlainText {
                    visible: Pro.deviceLimitReached
                    text: qsTr("Pro is already used on %1 computers. Remove one old computer to start Pro here, or use Free for now.").arg(Pro.devicesMax)
                }
                // Monthly / yearly side by side, yearly focused.
                RowLayout {
                    Layout.fillWidth: true
                    spacing: 14
                    Rectangle {
                        Layout.fillWidth: true
                        Layout.fillHeight: true
                        implicitHeight: monthlyColumn.implicitHeight + 36
                        radius: 20
                        color: Theme.panel
                        ColumnLayout {
                            id: monthlyColumn
                            anchors.fill: parent
                            anchors.margins: 18
                            spacing: 8
                            Label {
                                Layout.fillWidth: true
                                horizontalAlignment: Text.AlignHCenter
                                text: qsTr("Monthly")
                                color: Theme.muted
                                font.pixelSize: 16
                                font.bold: true
                            }
                            Label {
                                Layout.fillWidth: true
                                horizontalAlignment: Text.AlignHCenter
                                text: Pro.monthlyPriceText
                                color: Theme.text
                                font.pixelSize: 32
                                font.bold: true
                            }
                            PlainText { text: qsTr("per month") }
                            BigButton {
                                text: qsTr("Choose monthly")
                                enabled: !Pro.busy && !Pro.deviceLimitReached
                                onClicked: Pro.checkout("monthly")
                            }
                        }
                    }
                    Rectangle {
                        Layout.fillWidth: true
                        Layout.fillHeight: true
                        implicitHeight: yearlyColumn.implicitHeight + 36
                        radius: 20
                        color: Theme.panel
                        border.width: 2
                        border.color: Theme.accent
                        ColumnLayout {
                            id: yearlyColumn
                            anchors.fill: parent
                            anchors.margins: 18
                            spacing: 8
                            Rectangle {
                                Layout.alignment: Qt.AlignHCenter
                                implicitWidth: badgeLabel.implicitWidth + 24
                                implicitHeight: 30
                                radius: 15
                                color: Theme.accent
                                Label {
                                    id: badgeLabel
                                    anchors.centerIn: parent
                                    text: qsTr("4 months free")
                                    color: Theme.accentText
                                    font.pixelSize: 14
                                    font.bold: true
                                }
                            }
                            Label {
                                Layout.fillWidth: true
                                horizontalAlignment: Text.AlignHCenter
                                text: qsTr("Yearly")
                                color: Theme.text
                                font.pixelSize: 16
                                font.bold: true
                            }
                            Label {
                                Layout.fillWidth: true
                                horizontalAlignment: Text.AlignHCenter
                                text: Pro.yearlyPriceText
                                color: Theme.text
                                font.pixelSize: 32
                                font.bold: true
                            }
                            PlainText { text: qsTr("per year") }
                            BigButton {
                                text: qsTr("Choose yearly")
                                enabled: !Pro.busy && !Pro.deviceLimitReached
                                onClicked: Pro.checkout("yearly")
                            }
                        }
                    }
                }
                PlainText {
                    text: qsTr("Payment opens in your browser. After paying, come back and tap the button below.")
                }
                BigButton {
                    text: qsTr("I paid — check again")
                    enabled: !Pro.busy
                    onClicked: Pro.refresh()
                }
                Button {
                    objectName: "haveCodeButton"
                    Layout.alignment: Qt.AlignHCenter
                    text: qsTr("I have a code")
                    flat: true
                    font.pixelSize: 16
                    focusPolicy: Qt.NoFocus
                    enabled: !Pro.busy
                    onClicked: codeRow.visible = !codeRow.visible
                }
                RowLayout {
                    id: codeRow
                    Layout.fillWidth: true
                    spacing: 10
                    visible: false
                    TextField {
                        id: codeField
                        Layout.fillWidth: true
                        implicitHeight: root.shortWindow ? 44 : 52
                        font.pixelSize: 16
                        placeholderText: qsTr("Type your code here")
                        enabled: !Pro.busy
                    }
                    Button {
                        text: qsTr("Use code")
                        implicitHeight: root.shortWindow ? 44 : 52
                        font.pixelSize: 16
                        focusPolicy: Qt.NoFocus
                        enabled: !Pro.busy && codeField.text.trim().length > 0
                        onClicked: { Pro.redeemCode(codeField.text); codeField.text = "" }
                    }
                }
                Button {
                    Layout.alignment: Qt.AlignHCenter
                    text: qsTr("Start with free")
                    flat: true
                    font.pixelSize: 16
                    focusPolicy: Qt.NoFocus
                    enabled: !Pro.busy
                    onClicked: Pro.chooseAccount("free")
                }
            }

            // Step 6: four keys, one screen, Skip + Start.
            ColumnLayout {
                Layout.fillWidth: true
                spacing: root.shortWindow ? 8 : 16
                visible: root.step === "guide"
                Title { text: qsTr("Four keys to know") }
                Repeater {
                    model: [
                        { key: "A", meaning: qsTr("Previous subtitle") },
                        { key: "S", meaning: qsTr("Repeat subtitle") },
                        { key: "D", meaning: qsTr("Next subtitle") },
                        { key: "Space", meaning: qsTr("Play / pause") }
                    ]
                    delegate: RowLayout {
                        id: keyRow
                        required property var modelData
                        Layout.fillWidth: true
                        spacing: 16
                        Rectangle {
                            implicitWidth: 92
                            implicitHeight: root.shortWindow ? 40 : 52
                            radius: 12
                            color: Theme.panel
                            border.width: 1
                            border.color: Theme.glassStrong
                            Label {
                                anchors.centerIn: parent
                                text: keyRow.modelData.key
                                color: Theme.text
                                font.pixelSize: 18
                                font.bold: true
                            }
                        }
                        Label {
                            Layout.fillWidth: true
                            text: keyRow.modelData.meaning
                            color: Theme.text
                            font.pixelSize: 18
                        }
                    }
                }
                BigButton {
                    text: qsTr("Start watching")
                    onClicked: Pro.finishGuide()
                }
                Button {
                    objectName: "guideSkip"
                    Layout.alignment: Qt.AlignHCenter
                    text: qsTr("Skip")
                    flat: true
                    font.pixelSize: 16
                    focusPolicy: Qt.NoFocus
                    onClicked: Pro.finishGuide()
                }
            }

            // Plain status/error line for every step.
            RowLayout {
                Layout.fillWidth: true
                spacing: 10
                visible: Pro.busy || Pro.status.length > 0
                BusyIndicator {
                    visible: Pro.busy
                    running: visible
                    implicitWidth: 22
                    implicitHeight: 22
                }
                Label {
                    Layout.fillWidth: true
                    wrapMode: Text.Wrap
                    horizontalAlignment: Text.AlignHCenter
                    color: Theme.muted
                    font.pixelSize: 14
                    text: Pro.status
                }
            }
        }
    }
}
