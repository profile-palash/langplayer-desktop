import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
import LangPlayer

SettingsRow {
    id: invite
    property string actionText: ""
    property bool paused: false
    signal action()

    visible: invite.label.length > 0
    AppButton {
        visible: !invite.paused && invite.actionText.length > 0
        text: invite.actionText
        onClicked: invite.action()
    }
}