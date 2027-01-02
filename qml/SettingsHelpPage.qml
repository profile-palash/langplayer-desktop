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
            onActivated: Qt.openUrlExternally("https://github.com/profile-palash/langplayer-desktop/blob/main/docs/USER_GUIDE.md")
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
            onActivated: Qt.openUrlExternally("https://github.com/profile-palash/langplayer-desktop/issues")
        }
        SettingsLinkRow {
            last: true
            label: qsTr("Contact")
            onActivated: Qt.openUrlExternally("https://langplayer.palashh.com.bd/")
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
