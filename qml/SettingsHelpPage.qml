import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
import QtQuick.Dialogs
import LangPlayer

SettingsPageColumn {
    id: page
    property var host: null

    SettingsGroup {
        SettingsLinkRow {
            label: qsTr("Guide")
            hint: qsTr("How to use LangPlayer.")
            onActivated: Qt.openUrlExternally("https://langplayer.palashh.com.bd/guide.html")
        }
        SettingsLinkRow {
            label: qsTr("Keyboard shortcuts")
            onActivated: {
                if (page.host) {
                    page.host.close()
                    page.host.shortcutsRequested()
                }
            }
        }
        SettingsLinkRow {
            label: qsTr("Something not working?")
            onActivated: Qt.openUrlExternally("https://langplayer.palashh.com.bd/troubleshooting.html")
        }
        SettingsLinkRow {
            last: true
            label: qsTr("Contact")
            onActivated: Qt.openUrlExternally("https://langplayer.palashh.com.bd/contact.html")
        }
        SettingsRow {
            last: true
            label: qsTr("Copy details for support")
            hint: qsTr("Copies the app version, your system, add-ons and recent problems. Private details such as keys, email, links and file names are removed.")
            AppButton {
                objectName: "copySupportDetails"
                text: qsTr("Copy")
                onClicked: SupportLog.copyDetails()
            }
        }
    }

    SettingsGroup {
        SettingsRow {
            label: qsTr("LangPlayer") + (Qt.application.version.length > 0 ? " " + Qt.application.version : "")
            hint: qsTr("A video player for learning languages.")
            AppButton {
                text: qsTr("Check for updates")
                enabled: !UpdateChecker.checking
                onClicked: UpdateChecker.check()
            }
            AppButton {
                strong: true
                text: qsTr("Download LangPlayer %1").arg(UpdateChecker.latestVersion)
                visible: UpdateChecker.updateAvailable
                onClicked: Qt.openUrlExternally(UpdateChecker.downloadUrl)
            }
        }
        SettingsLinkRow {
            last: true
            label: qsTr("Homepage")
            onActivated: Qt.openUrlExternally("https://langplayer.palashh.com.bd/")
        }
    }

    SettingsHint {
        leftPadding: Theme.spaceL
        text: qsTr("Made by Md Palash Hossain.") + " "
              + qsTr("© %1 LangPlayer. Md Palash Hossain.").arg(new Date().getFullYear())
    }
}
