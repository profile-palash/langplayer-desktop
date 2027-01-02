import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
import QtQuick.Dialogs
import LangPlayer

SettingsPageColumn {
    id: proPage
    objectName: "proPage"
    property var host
    spacing: Theme.spaceXl

    readonly property string displayName: Pro.name.length > 0 ? Pro.name
        : Pro.email.length > 0 ? Pro.email.split("@")[0] : ""
    readonly property string initial: displayName.length > 0
        ? displayName.charAt(0).toUpperCase() : "L"
    // Owning Pro vs Pro unlocked here are different things: the
    // verified licence (Pro.active) unlocks add-ons, but an active
    // subscription alone already means Pro is theirs — the page
    // must say YOUR PRO and never offer pricing/code again, even
    // when the licence has not verified on this computer yet.
    readonly property bool owned: Pro.active || Pro.subscriptionActive || Pro.accountPlan === "pro"
    readonly property bool subscriptionOnly: proPage.owned && !Pro.active && !Pro.deviceLimitReached

    // ---- Membership card -------------------------------------
    Rectangle {
        Layout.fillWidth: true
        implicitHeight: heroCol.implicitHeight + 2 * Theme.spaceXl
        radius: Theme.radius
        clip: true
        gradient: Gradient {
            orientation: Gradient.Horizontal
            GradientStop { position: 0; color: Theme.panel2 }
            GradientStop { position: 0.55; color: Theme.raised }
            GradientStop { position: 1; color: Theme.panel }
        }
        // Soft glass light, top right. Decoration only.
        Rectangle {
            width: 340; height: 340; radius: 170
            x: parent.width - 150; y: -210
            color: Theme.glassHighlight
        }
        Rectangle {
            width: 220; height: 220; radius: 110
            x: parent.width - 60; y: -120
            color: Theme.glass
        }
        ColumnLayout {
            id: heroCol
            anchors.fill: parent
            anchors.margins: Theme.spaceXl
            spacing: 14
            RowLayout {
                Layout.fillWidth: true
                spacing: 12
                Rectangle {
                    implicitWidth: 46; implicitHeight: 46; radius: 23
                    color: Theme.accent
                    Icon {
                        anchors.centerIn: parent
                        name: "spark"; size: 24; color: Theme.bg
                    }
                }
                ColumnLayout {
                    Layout.fillWidth: true
                    spacing: 1
                    Label {
                        text: qsTr("LangPlayer Pro")
                        color: Theme.text
                        font.pixelSize: 13
                        font.bold: true
                        font.capitalization: Font.AllUppercase
                    }
                    Label {
                        objectName: "proHeroTitle"
                        Layout.fillWidth: true
                        wrapMode: Text.Wrap
                        color: Theme.text
                        font.pixelSize: 26
                        font.bold: true
                        text: Pro.deviceLimitReached ? qsTr("Remove an old computer")
                              : proPage.owned ? qsTr("Your Pro is ready")
                              : Pro.expired ? qsTr("Your Pro has ended")
                              : Pro.signedIn ? qsTr("Make LangPlayer yours")
                              : qsTr("Your LangPlayer, unlocked")
                    }
                }
                Rectangle {
                    implicitWidth: statusLabel.implicitWidth + 24
                    implicitHeight: 30
                    radius: 15
                    color: (proPage.owned || Pro.deviceLimitReached) ? Theme.accent : Theme.glassStrong
                    Label {
                        id: statusLabel
                        objectName: "proStatusBadge"
                        anchors.centerIn: parent
                        text: (proPage.owned || Pro.deviceLimitReached) ? qsTr("YOUR PRO")
                              : Pro.expired ? qsTr("ENDED")
                              : Pro.signedIn ? qsTr("FREE ACCOUNT")
                              : qsTr("PRO")
                        color: (proPage.owned || Pro.deviceLimitReached) ? Theme.accentText : Theme.text
                        font.pixelSize: 11
                        font.bold: true
                    }
                }
            }
            Label {
                objectName: "proHeroNote"
                Layout.fillWidth: true
                wrapMode: Text.Wrap
                color: Theme.muted
                font.pixelSize: 14
                text: Pro.active
                      ? qsTr("Every add-on is yours on this computer. Thank you for supporting LangPlayer.")
                      : Pro.deviceLimitReached
                      ? qsTr("Your Pro is used on %1 computers. Remove one old computer below, then Pro starts here. Until then the free player works and add-ons are paused.").arg(Pro.devicesMax)
                      : proPage.subscriptionOnly
                      ? qsTr("Your subscription is active. Tap Refresh to finish turning Pro on on this computer.")
                      : Pro.expired || Pro.subscriptionStatus === "refunded"
                      ? qsTr("Add-ons are paused. Your saved words and history are safe, and the free player still works.")
                      : qsTr("Every add-on in one place: video sources, subtitles, translation, dictionary, AI help, voices, games, themes and backup.")
            }
            // Who it belongs to.
            RowLayout {
                Layout.fillWidth: true
                spacing: 12
                visible: Pro.signedIn || proPage.owned
                Rectangle {
                    implicitWidth: 44; implicitHeight: 44; radius: 22
                    color: Theme.glassStrong
                    Label {
                        anchors.centerIn: parent
                        text: proPage.initial
                        color: Theme.text
                        font.pixelSize: 19
                        font.bold: true
                    }
                }
                ColumnLayout {
                    Layout.fillWidth: true
                    spacing: 1
                    Label {
                        Layout.fillWidth: true
                        elide: Text.ElideRight
                        text: proPage.displayName
                        color: Theme.text
                        font.pixelSize: 16
                        font.bold: true
                    }
                    Label {
                        Layout.fillWidth: true
                        elide: Text.ElideRight
                        text: Pro.email
                        color: Theme.muted
                        font.pixelSize: 13
                    }
                }
                AppButton {
                    text: qsTr("Refresh")
                    enabled: !Pro.busy && Pro.signedIn
                    onClicked: Pro.refresh()
                }
                AppButton {
                    text: qsTr("Sign out")
                    onClicked: Pro.signOut()
                }
            }
            // Signed out: Google first.
            RowLayout {
                Layout.fillWidth: true
                spacing: 12
                visible: !Pro.signedIn && !proPage.owned
                AppButton {
                    strong: true
                    text: qsTr("Continue with Google")
                    enabled: !Pro.busy
                    onClicked: Pro.signInWithGoogle()
                }
                AppButton {
                    visible: Pro.busy
                    text: qsTr("Cancel sign-in")
                    onClicked: Pro.cancelSignIn()
                }
                Label {
                    Layout.fillWidth: true
                    wrapMode: Text.Wrap
                    color: Theme.muted
                    font.pixelSize: 13
                    text: qsTr("We save your name and email address only.")
                }
            }
            Rectangle { Layout.fillWidth: true; implicitHeight: 1; color: Theme.glassStrong }
            RowLayout {
                Layout.fillWidth: true
                spacing: 18
                ProStat {
                    label: proPage.owned ? qsTr("Pro until") : qsTr("Every add-on")
                    value: Pro.active ? Pro.expiresText
                           : proPage.owned && Pro.subscriptionPeriodEndText.length > 0
                             ? Pro.subscriptionPeriodEndText
                           : qsTr("Included")
                }
                ProStat {
                    label: qsTr("Works offline")
                    value: Pro.active ? qsTr("Until %1").arg(Pro.offlineUntilText)
                                      : Pro.deviceLimitReached ? qsTr("After removal")
                                      : proPage.subscriptionOnly ? qsTr("After Refresh")
                                      : qsTr("Up to 30 days")
                }
                // Computers are Pro-only: Free accounts have no
                // limit and no list, so Free shows no count here.
                ProStat {
                    label: (proPage.owned || Pro.deviceLimitReached)
                           ? qsTr("Your computers") : qsTr("Free player")
                    value: (proPage.owned || Pro.deviceLimitReached)
                           ? qsTr("%1 of %2").arg(Math.max(Pro.devices.length, proPage.owned ? 1 : 0)).arg(Pro.devicesMax)
                           : qsTr("Always free")
                }
            }
        }
    }

    // ---- What is included ------------------------------------
    Rectangle {
        Layout.fillWidth: true
        implicitHeight: includedCol.implicitHeight + 2 * Theme.spaceL
        radius: Theme.radius
        color: Theme.glass
        visible: !Pro.deviceLimitReached
        ColumnLayout {
            id: includedCol
            anchors.fill: parent
            anchors.margins: Theme.spaceL
            spacing: 12
            Label {
                text: proPage.owned ? qsTr("Included in your Pro")
                                 : qsTr("What Pro adds")
                color: Theme.text
                font.pixelSize: 16
                font.bold: true
            }
            GridLayout {
                Layout.fillWidth: true
                columns: 4
                columnSpacing: 14
                rowSpacing: 10
                ProBenefit { text: qsTr("Video sources") }
                ProBenefit { text: qsTr("Subtitle search") }
                ProBenefit { text: qsTr("Make subtitles") }
                ProBenefit { text: qsTr("Translation") }
                ProBenefit { text: qsTr("Dictionary") }
                ProBenefit { text: qsTr("AI word help") }
                ProBenefit { text: qsTr("Voices") }
                ProBenefit { text: qsTr("Games, themes, backup") }
            }
            Label {
                Layout.fillWidth: true
                wrapMode: Text.Wrap
                color: Theme.muted
                font.pixelSize: 13
                text: qsTr("Watching videos, subtitles you add yourself, saved words, history and Practice word lists stay free.")
            }
        }
    }

    // ---- Your computers --------------------------------------
    Rectangle {
        objectName: "proDevicesCard"
        Layout.fillWidth: true
        implicitHeight: devicesCol.implicitHeight + 2 * Theme.spaceL
        radius: Theme.radius
        color: Theme.glass
        // Device management is Pro-only (owned, active or
        // licence still landing, or the 4th computer waiting
        // to remove an old one). Free and
        // expired accounts never see a computer list.
        visible: (proPage.owned || Pro.deviceLimitReached) && Pro.devices.length > 0
        ColumnLayout {
            id: devicesCol
            anchors.fill: parent
            anchors.margins: Theme.spaceL
            spacing: 12
            RowLayout {
                Layout.fillWidth: true
                spacing: 10
                Label {
                    Layout.fillWidth: true
                    text: qsTr("Your computers")
                    color: Theme.text
                    font.pixelSize: 16
                    font.bold: true
                }
                Label {
                    text: qsTr("%1 of %2 used").arg(Pro.devices.length).arg(Pro.devicesMax)
                    color: Theme.muted
                    font.pixelSize: 13
                }
            }
            Repeater {
                model: Pro.devices
                delegate: Rectangle {
                    id: deviceCard
                    required property var modelData
                    Layout.fillWidth: true
                    implicitHeight: 58
                    radius: Theme.controlRadius
                    color: deviceCard.modelData.current ? Theme.glassStrong : Theme.glass
                    RowLayout {
                        anchors.fill: parent
                        anchors.leftMargin: 14
                        anchors.rightMargin: 10
                        spacing: 12
                        Icon { name: "layout"; size: 22; color: Theme.text }
                        ColumnLayout {
                            Layout.fillWidth: true
                            spacing: 1
                            Label {
                                Layout.fillWidth: true
                                elide: Text.ElideRight
                                color: Theme.text
                                font.bold: true
                                font.pixelSize: 14
                                text: deviceCard.modelData.name || qsTr("Computer")
                            }
                            Label {
                                Layout.fillWidth: true
                                elide: Text.ElideRight
                                color: Theme.muted
                                font.pixelSize: 12
                                text: deviceCard.modelData.platform || ""
                            }
                        }
                        Rectangle {
                            visible: !!deviceCard.modelData.current
                            implicitWidth: thisLabel.implicitWidth + 20
                            implicitHeight: 26
                            radius: 13
                            color: Theme.accent
                            Label {
                                id: thisLabel
                                anchors.centerIn: parent
                                text: qsTr("THIS COMPUTER")
                                color: Theme.accentText
                                font.pixelSize: 10
                                font.bold: true
                            }
                        }
                        AppButton {
                            text: qsTr("Remove")
                            visible: !deviceCard.modelData.current
                            enabled: !Pro.busy && Pro.signedIn && !Pro.deviceRemovalLimitReached
                            onClicked: Pro.removeDevice(deviceCard.modelData.id)
                        }
                    }
                }
            }
            Label {
                Layout.fillWidth: true
                wrapMode: Text.Wrap
                color: Theme.muted
                font.pixelSize: 13
                text: Pro.deviceLimitReached
                      ? qsTr("Tap Remove on an old computer. Pro then starts on this computer.")
                      : qsTr("Remove a computer you no longer use to make room for another one.")
            }
            Label {
                Layout.fillWidth: true
                wrapMode: Text.Wrap
                color: Theme.muted
                font.pixelSize: 13
                visible: Pro.deviceRemovalNote.length > 0
                text: Pro.deviceRemovalNote
            }
        }
    }

    // ---- Your subscription -----------------------------------
    // Plain state from the server: renews, cancelled (Pro until
    // the paid period ends), payment problem, paused, or Pro
    // from a code with nothing to cancel. Hidden until the
    // server has told us, and for the pending 4th computer
    // (remove an old computer first).
    Rectangle {
        objectName: "proSubscriptionCard"
        Layout.fillWidth: true
        implicitHeight: subscriptionCol.implicitHeight + 2 * Theme.spaceL
        radius: Theme.radius
        color: Theme.glass
        visible: Pro.signedIn && Pro.subscriptionKnown
                 && (Pro.hasSubscription || proPage.owned)
        ColumnLayout {
            id: subscriptionCol
            anchors.fill: parent
            anchors.margins: Theme.spaceL
            spacing: 10
            Label {
                text: qsTr("Your subscription")
                color: Theme.text
                font.pixelSize: 16
                font.bold: true
            }
            Label {
                Layout.fillWidth: true
                wrapMode: Text.Wrap
                color: Theme.text
                font.pixelSize: 15
                font.bold: true
                text: !Pro.hasSubscription ? qsTr("No subscription")
                      : Pro.subscriptionPlan === "monthly" ? qsTr("Monthly — %1 a month").arg(Pro.monthlyPriceText)
                      : Pro.subscriptionPlan === "yearly" ? qsTr("Yearly — %1 a year").arg(Pro.yearlyPriceText)
                      : qsTr("Pro subscription")
            }
            Label {
                objectName: "proSubscriptionNote"
                Layout.fillWidth: true
                wrapMode: Text.Wrap
                color: Theme.muted
                font.pixelSize: 13
                text: Pro.subscriptionNote.length > 0 ? Pro.subscriptionNote
                      : Pro.cancelAtPeriodEnd && Pro.subscriptionPeriodEndText.length > 0
                        ? qsTr("Cancelled. Pro stays on until %1, then stops. You will not be charged again.").arg(Pro.subscriptionPeriodEndText)
                      : Pro.subscriptionStatus === "past_due"
                        ? qsTr("There is a payment problem. Use Manage billing to fix your payment method. Pro stays on for now; please do not buy Pro again.")
                      : Pro.subscriptionStatus === "paused"
                        ? qsTr("Your subscription is paused. Use Manage billing to start it again, or choose a plan below.")
                      : Pro.subscriptionStatus === "refunded"
                        ? qsTr("Your subscription was refunded, so Pro has ended. Your saved words and history are safe.")
                      : Pro.subscriptionStatus === "canceled" || Pro.subscriptionStatus === "cancelled"
                        ? qsTr("Your subscription has ended. Your saved words and history are safe.")
                      : Pro.hasSubscription && Pro.subscriptionPeriodEndText.length > 0
                        ? qsTr("Renews on %1. Cancel any time; Pro stays on until the end of the paid period.").arg(Pro.subscriptionPeriodEndText)
                      : qsTr("Nothing will renew or charge you.")
            }
            Label {
                objectName: "proDuplicateNote"
                Layout.fillWidth: true
                wrapMode: Text.Wrap
                visible: Pro.duplicateSubscriptions > 1
                color: Theme.text
                font.pixelSize: 13
                font.bold: true
                text: qsTr("We found %1 subscriptions for this account. Please contact support so we can fix the extra one. Do not buy Pro again.").arg(Pro.duplicateSubscriptions)
            }
            RowLayout {
                Layout.fillWidth: true
                spacing: 10
                visible: Pro.canResumeSubscription || Pro.canManageBilling || Pro.canCancelSubscription
                AppButton {
                    objectName: "proResumeButton"
                    strong: true
                    text: qsTr("Keep Pro")
                    visible: Pro.canResumeSubscription
                    enabled: !Pro.busy
                    onClicked: Pro.resumeSubscription()
                }
                AppButton {
                    objectName: "proManageButton"
                    text: qsTr("Manage billing")
                    visible: Pro.canManageBilling
                    enabled: !Pro.busy
                    onClicked: Pro.manageBilling()
                }
                AppButton {
                    objectName: "proCancelButton"
                    text: qsTr("Cancel Pro")
                    visible: Pro.canCancelSubscription
                    enabled: !Pro.busy
                    onClicked: proPage.host.openProCancel()
                }
                Item { Layout.fillWidth: true }
            }
            Label {
                Layout.fillWidth: true
                wrapMode: Text.Wrap
                visible: Pro.canManageBilling
                color: Theme.muted
                font.pixelSize: 12
                text: qsTr("Manage billing opens Paddle in your browser for your payment method and invoices.")
            }
        }
    }

    // ---- Prices ----------------------------------------------
    RowLayout {
        objectName: "proPricingRow"
        Layout.fillWidth: true
        spacing: Theme.spaceXl
        visible: !proPage.owned && !Pro.deviceLimitReached
        Rectangle {
            Layout.fillWidth: true
            Layout.fillHeight: true
            implicitHeight: monthlyCol.implicitHeight + 2 * Theme.spaceL
            radius: Theme.radius
            color: Theme.glass
            ColumnLayout {
                id: monthlyCol
                anchors.fill: parent
                anchors.margins: Theme.spaceL
                spacing: 8
                Label {
                    Layout.preferredHeight: 24
                    text: qsTr("MONTHLY")
                    color: Theme.muted
                    font.pixelSize: 11
                    font.bold: true
                }
                RowLayout {
                    spacing: 6
                    Label {
                        text: Pro.monthlyPriceText
                        color: Theme.text
                        font.pixelSize: 34
                        font.bold: true
                    }
                    Label {
                        text: qsTr("a month")
                        color: Theme.muted
                        font.pixelSize: 14
                        Layout.alignment: Qt.AlignBottom
                        Layout.bottomMargin: 6
                    }
                }
                Label {
                    Layout.fillWidth: true
                    wrapMode: Text.Wrap
                    color: Theme.muted
                    font.pixelSize: 13
                    text: qsTr("Every add-on, on up to %1 computers. Cancel any time.").arg(Pro.devicesMax)
                }
                AppButton {
                    Layout.fillWidth: true
                    text: Pro.expired ? qsTr("Renew monthly") : qsTr("Choose monthly")
                    enabled: !Pro.busy
                    onClicked: Pro.signedIn ? Pro.checkout("monthly") : Pro.signInWithGoogle()
                }
            }
        }
        Rectangle {
            Layout.fillWidth: true
            Layout.fillHeight: true
            implicitHeight: yearlyCol.implicitHeight + 2 * Theme.spaceL
            radius: Theme.radius
            color: Theme.glassStrong
            ColumnLayout {
                id: yearlyCol
                anchors.fill: parent
                anchors.margins: Theme.spaceL
                spacing: 8
                RowLayout {
                    Layout.fillWidth: true
                    spacing: 8
                    Label {
                        Layout.preferredHeight: 24
                        text: qsTr("YEARLY")
                        color: Theme.muted
                        font.pixelSize: 11
                        font.bold: true
                    }
                    Item { Layout.fillWidth: true }
                    Rectangle {
                        implicitWidth: bestLabel.implicitWidth + 18
                        implicitHeight: 24
                        radius: 12
                        color: Theme.accent
                        Label {
                            id: bestLabel
                            anchors.centerIn: parent
                            text: qsTr("BEST VALUE")
                            color: Theme.accentText
                            font.pixelSize: 10
                            font.bold: true
                        }
                    }
                }
                RowLayout {
                    spacing: 6
                    Label {
                        text: Pro.yearlyPriceText
                        color: Theme.text
                        font.pixelSize: 34
                        font.bold: true
                    }
                    Label {
                        text: qsTr("a year")
                        color: Theme.muted
                        font.pixelSize: 14
                        Layout.alignment: Qt.AlignBottom
                        Layout.bottomMargin: 6
                    }
                }
                Label {
                    Layout.fillWidth: true
                    wrapMode: Text.Wrap
                    color: Theme.muted
                    font.pixelSize: 13
                    text: qsTr("Every add-on, on up to %1 computers. Four months free.").arg(Pro.devicesMax)
                }
                AppButton {
                    Layout.fillWidth: true
                    strong: true
                    text: Pro.expired ? qsTr("Renew yearly") : qsTr("Choose yearly")
                    enabled: !Pro.busy
                    onClicked: Pro.signedIn ? Pro.checkout("yearly") : Pro.signInWithGoogle()
                }
            }
        }
    }
    Label {
        objectName: "proPaymentNote"
        Layout.fillWidth: true
        wrapMode: Text.Wrap
        visible: !proPage.owned && !Pro.deviceLimitReached
        color: Theme.muted
        font.pixelSize: 13
        text: qsTr("Payment is handled by Paddle in your browser. After paying, come back here and tap Refresh.")
    }

    // ---- Code -------------------------------------------------
    Rectangle {
        objectName: "proCodeCard"
        Layout.fillWidth: true
        implicitHeight: codeCol.implicitHeight + 2 * Theme.spaceL
        radius: Theme.radius
        color: Theme.glass
        visible: !proPage.owned && !Pro.deviceLimitReached
        ColumnLayout {
            id: codeCol
            anchors.fill: parent
            anchors.margins: Theme.spaceL
            spacing: 10
            Label {
                text: qsTr("Have a code?")
                color: Theme.text
                font.pixelSize: 16
                font.bold: true
            }
            Label {
                Layout.fillWidth: true
                wrapMode: Text.Wrap
                color: Theme.muted
                font.pixelSize: 13
                text: Pro.signedIn
                      ? qsTr("Enter your code. It works once, gives 6 months of Pro, and must match %1.").arg(Pro.email)
                      : qsTr("Sign in with Google first. A code works once, gives 6 months of Pro, and must match your Google email.")
            }
            RowLayout {
                Layout.fillWidth: true
                spacing: 10
                TextField {
                    id: codeField
                    Layout.fillWidth: true
                    implicitHeight: 44
                    leftPadding: 16
                    placeholderText: qsTr("Enter code")
                    placeholderTextColor: Theme.muted
                    color: Theme.text
                    enabled: Pro.signedIn && !Pro.busy
                    background: Rectangle {
                        radius: Theme.radius
                        color: codeField.activeFocus ? Theme.glassStrong : Theme.glass
                    }
                }
                AppButton {
                    strong: true
                    text: qsTr("Use code")
                    enabled: Pro.signedIn && !Pro.busy && codeField.text.trim().length > 0
                    onClicked: { Pro.redeemCode(codeField.text); codeField.text = "" }
                }
            }
        }
    }

    // ---- Your account ----------------------------------------
    Rectangle {
        objectName: "proAccountCard"
        Layout.fillWidth: true
        implicitHeight: accountCol.implicitHeight + 2 * Theme.spaceL
        radius: Theme.radius
        color: Theme.glass
        visible: Pro.signedIn
        ColumnLayout {
            id: accountCol
            anchors.fill: parent
            anchors.margins: Theme.spaceL
            spacing: 10
            Label {
                text: qsTr("Your account")
                color: Theme.text
                font.pixelSize: 16
                font.bold: true
            }
            Label {
                Layout.fillWidth: true
                wrapMode: Text.Wrap
                color: Theme.muted
                font.pixelSize: 13
                text: qsTr("Download a copy of what we save about your account: your name, email, Pro and computers. Your saved words and history live in the app, so they are not in that file.")
            }
            Label {
                Layout.fillWidth: true
                wrapMode: Text.Wrap
                color: Theme.muted
                font.pixelSize: 13
                text: qsTr("Google Drive backup is connected separately, in Backup.")
            }
            RowLayout {
                Layout.fillWidth: true
                spacing: 10
                AppButton {
                    objectName: "proExportButton"
                    text: qsTr("Download my data")
                    enabled: !Pro.busy
                    onClicked: proPage.host.openProExport()
                }
                AppButton {
                    objectName: "proDeleteButton"
                    text: qsTr("Delete account")
                    enabled: !Pro.busy && !Pro.deviceLimitReached
                    onClicked: proPage.host.openProDelete()
                }
                Item { Layout.fillWidth: true }
            }
            Label {
                Layout.fillWidth: true
                wrapMode: Text.Wrap
                color: Theme.muted
                font.pixelSize: 12
                text: qsTr("Deleting removes your account and Pro from our server. Words, history and settings in the app stay on this computer.")
            }
        }
    }

}
