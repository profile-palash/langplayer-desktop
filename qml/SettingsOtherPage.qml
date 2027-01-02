import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
import QtQuick.Dialogs
import LangPlayer

SettingsPageColumn {
    id: page
    required property var host
    SettingsAddonList {
        host: page.host
        section: "other"
        showPresence: true
    }
}
