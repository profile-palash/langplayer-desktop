import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
import LangPlayer

// First-run account gate (#207). One clear step at a time, big
// buttons, plain words: choose Free or Pro, sign in with Google,
// finish Pro if chosen, then a short guide with Skip. Main.qml hides
// every other screen while this is visible.
Rectangle {
    id: root
    objectName: "onboardingView"
    color: Theme.bg

    // Local step only for the signed-out part; after sign-in the step
    // follows the account state, so quitting and reopening resumes
    // in the right place.
    property string step: "choose" // choose | signin | pro | guide
    property int guidePage: 0
    readonly property bool signedIn: Pro.signedIn || Pro.active

    function syncStep() {
        if (Pro.deviceLimitReached && Pro.accountChoice !== "free")
            step = "devices"
        else if (Pro.guideRequired)
            step = "guide"
        else if (signedIn && Pro.accountChoice === "pro" && !Pro.active)
            step = "pro"
        else if (!signedIn && step !== "signin")
            step = "choose"
    }
    Component.onCompleted: syncStep()
    Connections {
        target: Pro
        function onChanged() { root.syncStep() }
    }

    component BigButton: Button {
        id: bigButton
        Layout.fillWidth: true
        implicitHeight: 56
        font.pixelSize: 17
        font.bold: true
        focusPolicy: Qt.NoFocus
        background: Rectangle {
            radius: 28
            color: bigButton.enabled ? Theme.accent : Theme.glassStrong
            opacity: bigButton.down ? 0.8 : 1
        }
        contentItem: Label {
            text: bigButton.text
            font: bigButton.font
            color: bigButton.enabled ? Theme.bg : Theme.muted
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
        font.pixelSize: 28
        font.bold: true
    }
    component ChoiceCard: Rectangle {
        id: card
        property string title: ""
        property string line1: ""
        property string line2: ""
        property string buttonText: ""
        signal chosen()
        Layout.fillWidth: true
        implicitHeight: cardColumn.implicitHeight + 36
        radius: 16
        color: Theme.panel
        ColumnLayout {
            id: cardColumn
            anchors.fill: parent
            anchors.margins: 18
            spacing: 8
            Label {
                Layout.fillWidth: true
                horizontalAlignment: Text.AlignHCenter
                text: card.title
                color: Theme.text
                font.pixelSize: 22
                font.bold: true
            }
            PlainText { text: card.line1 }
            PlainText { text: card.line2 }
            BigButton {
                text: card.buttonText
                onClicked: card.chosen()
            }
        }
    }

    ColumnLayout {
        anchors.centerIn: parent
        width: Math.min(560, parent.width - 48)
        spacing: 16

        Label {
            Layout.fillWidth: true
            horizontalAlignment: Text.AlignHCenter
            text: "LangPlayer"
            color: Theme.text
            font.pixelSize: 20
            font.bold: true
        }

        // Step 1: choose Free or Pro.
        ColumnLayout {
            Layout.fillWidth: true
            spacing: 14
            visible: root.step === "choose"
            Title { text: qsTr("Choose your account") }
            PlainText { text: qsTr("You need an account to use LangPlayer. It takes one minute.") }
            ChoiceCard {
                title: qsTr("Free")
                line1: qsTr("Watch videos and learn words.")
                line2: qsTr("No payment. Add-ons are not included.")
                buttonText: qsTr("Choose Free")
                onChosen: { Pro.chooseAccount("free"); root.step = "signin" }
            }
            ChoiceCard {
                title: qsTr("Pro")
                line1: qsTr("Everything in Free, plus every add-on.")
                line2: qsTr("$3 a month or $24 a year. Cancel any time.")
                buttonText: qsTr("Choose Pro")
                onChosen: { Pro.chooseAccount("pro"); root.step = "signin" }
            }
        }

        // Step 2: Google only. Internet is needed this first time.
        ColumnLayout {
            Layout.fillWidth: true
            spacing: 14
            visible: root.step === "signin"
            Title {
                text: Pro.accountChoice === "pro" ? qsTr("Sign in for Pro")
                                                  : qsTr("Sign in for Free")
            }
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
                text: qsTr("Back")
                flat: true
                focusPolicy: Qt.NoFocus
                enabled: !Pro.busy
                onClicked: root.step = "choose"
            }
        }

        // Step 3 (Pro choice only): pay or use a code.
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
            BigButton {
                text: qsTr("Pro — $3 a month")
                enabled: !Pro.busy && !Pro.deviceLimitReached
                onClicked: Pro.checkout("monthly")
            }
            BigButton {
                text: qsTr("Pro — $24 a year")
                enabled: !Pro.busy && !Pro.deviceLimitReached
                onClicked: Pro.checkout("yearly")
            }
            PlainText {
                text: qsTr("Payment opens in your browser. After paying, come back and tap the button below.")
            }
            BigButton {
                text: qsTr("I paid — check again")
                enabled: !Pro.busy
                onClicked: Pro.refresh()
            }
            RowLayout {
                Layout.fillWidth: true
                spacing: 10
                TextField {
                    id: codeField
                    Layout.fillWidth: true
                    implicitHeight: 52
                    font.pixelSize: 16
                    placeholderText: qsTr("Have a code? Type it here")
                    enabled: !Pro.busy
                }
                Button {
                    text: qsTr("Use code")
                    implicitHeight: 52
                    font.pixelSize: 16
                    focusPolicy: Qt.NoFocus
                    enabled: !Pro.busy && codeField.text.trim().length > 0
                    onClicked: { Pro.redeemCode(codeField.text); codeField.text = "" }
                }
            }
            Button {
                Layout.alignment: Qt.AlignHCenter
                text: qsTr("Use Free for now")
                flat: true
                font.pixelSize: 16
                focusPolicy: Qt.NoFocus
                enabled: !Pro.busy
                onClicked: Pro.chooseAccount("free")
            }
        }

        // Pending 4th Pro computer: remove an old one here; this
        // computer then registers and Pro starts. Free has no limit.
        ColumnLayout {
            Layout.fillWidth: true
            spacing: 12
            visible: root.step === "devices"
            Title { text: qsTr("Choose your computers") }
            PlainText {
                text: qsTr("Pro is already used on %1 computers. Remove one old computer and Pro will start on this computer.").arg(Pro.devicesMax)
            }
            Repeater {
                model: Pro.devices
                delegate: Rectangle {
                    id: deviceRow
                    required property var modelData
                    Layout.fillWidth: true
                    implicitHeight: 62
                    radius: 14
                    color: Theme.panel
                    RowLayout {
                        anchors.fill: parent
                        anchors.leftMargin: 16
                        anchors.rightMargin: 10
                        spacing: 10
                        ColumnLayout {
                            Layout.fillWidth: true
                            spacing: 1
                            Label {
                                Layout.fillWidth: true
                                elide: Text.ElideRight
                                color: Theme.text
                                font.bold: true
                                font.pixelSize: 15
                                text: deviceRow.modelData.name || qsTr("Computer")
                            }
                            Label {
                                Layout.fillWidth: true
                                elide: Text.ElideRight
                                color: Theme.muted
                                font.pixelSize: 13
                                text: deviceRow.modelData.platform || ""
                            }
                        }
                        Button {
                            text: qsTr("Remove")
                            focusPolicy: Qt.NoFocus
                            enabled: !Pro.busy && !deviceRow.modelData.current && !Pro.deviceRemovalLimitReached
                            visible: !deviceRow.modelData.current
                            onClicked: Pro.removeDevice(deviceRow.modelData.id)
                        }
                    }
                }
            }
            PlainText {
                visible: Pro.deviceRemovalNote.length > 0
                text: Pro.deviceRemovalNote
            }
            BigButton {
                text: qsTr("Check again")
                enabled: !Pro.busy
                onClicked: Pro.refresh()
            }
            Button {
                Layout.alignment: Qt.AlignHCenter
                text: qsTr("Use Free for now")
                flat: true
                font.pixelSize: 16
                focusPolicy: Qt.NoFocus
                enabled: !Pro.busy
                onClicked: Pro.chooseAccount("free")
            }
        }

        // Step 4: short guide, one idea per page, Skip always visible.
        ColumnLayout {
            Layout.fillWidth: true
            spacing: 16
            visible: root.step === "guide"
            Title {
                text: root.guidePage === 0 ? qsTr("Open a video")
                      : root.guidePage === 1 ? qsTr("Tap a word")
                      : qsTr("Practice your words")
            }
            PlainText {
                font.pixelSize: 17
                text: root.guidePage === 0
                      ? qsTr("Open a video file or paste a video link on the home screen.")
                      : root.guidePage === 1
                      ? qsTr("Tap any word in the subtitles to see what it means and save it.")
                      : qsTr("Open Practice to learn your saved words with simple games.")
            }
            PlainText {
                text: qsTr("%1 of 3").arg(root.guidePage + 1)
            }
            BigButton {
                text: root.guidePage < 2 ? qsTr("Next") : qsTr("Start watching")
                onClicked: {
                    if (root.guidePage < 2)
                        root.guidePage += 1
                    else
                        Pro.finishGuide()
                }
            }
            RowLayout {
                Layout.fillWidth: true
                Button {
                    text: qsTr("Back")
                    flat: true
                    font.pixelSize: 16
                    focusPolicy: Qt.NoFocus
                    visible: root.guidePage > 0
                    onClicked: root.guidePage -= 1
                }
                Item { Layout.fillWidth: true }
                Button {
                    objectName: "guideSkip"
                    text: qsTr("Skip")
                    flat: true
                    font.pixelSize: 16
                    focusPolicy: Qt.NoFocus
                    onClicked: Pro.finishGuide()
                }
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
