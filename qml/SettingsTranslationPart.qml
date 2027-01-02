import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
import QtQuick.Dialogs
import LangPlayer

SettingsPageColumn {
    required property var host
    Label { text: qsTr("Translation add-on"); color: Theme.muted }
    SettingsHint {
        text: host.addonStatus(host.translationAddons, "")
        color: Theme.muted
    }
    Button {
        text: qsTr("Open Add-ons")
        flat: true
        focusPolicy: Qt.NoFocus
        onClicked: host.currentTab = 1
    }
    SettingsHint {
        text: qsTr("Translation comes from the add-on, so it can be fixed or updated without a LangPlayer update. Updating the add-on takes effect for new lines without restarting LangPlayer; lines already translated may stay as shown.")
    }
    SettingsHint {
        text: qsTr("An online translation add-on sends the word or line online to translate it. An offline translation add-on works on this computer after its download.")
    }
    Button {
        text: qsTr("Translate this video again")
        flat: true
        focusPolicy: Qt.NoFocus
        enabled: host.session && host.session.hasMedia
        onClicked: host.session.retranslate()
    }
}
