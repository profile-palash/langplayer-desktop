import QtQuick
import QtQuick.Controls
import LangPlayer

SettingsRow {
    id: picker
    required property var group
    visible: group && group.providers && group.providers.length > 1

    readonly property var choices: [{ id: "", name: qsTr("Automatic") }].concat(group ? group.providers : [])
    readonly property int fieldWidth: Math.min(Theme.fieldWidth, Math.round((picker.width || 400) * 0.42))

    PlainComboBox {
        id: box
        objectName: group ? "preferredProvider_" + group.capability : ""
        Layout.preferredWidth: picker.fieldWidth
        implicitHeight: Theme.controlHeight
        focusPolicy: Qt.NoFocus
        model: picker.choices
        textRole: "name"
        function sync() {
            if (!group)
                return
            currentIndex = Math.max(0, choices.findIndex(c => c.id === group.preferredId))
        }
        Component.onCompleted: sync()
        onChoicesChanged: sync()
        onActivated: index => Plugins.setPreferredProvider(group.capability, choices[index].id)
        Connections {
            target: Plugins
            function onChanged() { box.sync() }
        }
    }
}