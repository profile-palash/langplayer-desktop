import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
import QtQuick.Dialogs
import LangPlayer

Label {
    property string help
    text: "ⓘ"; color: Theme.muted; font.pixelSize: 15
    ToolTip.visible: infoHover.hovered; ToolTip.text: help; ToolTip.delay: 300
    HoverHandler { id: infoHover }
}
