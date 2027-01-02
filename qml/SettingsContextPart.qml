import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
import QtQuick.Dialogs
import LangPlayer

SettingsPageColumn {
    required property var host
    Label { text: qsTr("Word help add-on"); color: Theme.muted }
    SettingsHint {
        text: host.addonStatus(host.contextAddons, "")
        color: Theme.muted
    }
    Button {
        text: qsTr("Open Add-ons")
        flat: true
        focusPolicy: Qt.NoFocus
        onClicked: host.currentTab = 1
    }
    SettingsHint {
        text: qsTr("Word help comes from the add-on. Its provider, key, model, and prompt settings are under All settings → Installed plugins.")
    }
    Button {
        text: qsTr("Open Installed plugins")
        flat: true
        focusPolicy: Qt.NoFocus
        onClicked: host.scrollToSection("installed")
    }
}
