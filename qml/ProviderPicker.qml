import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
import LangPlayer

// "Let LangPlayer choose" picker: shown only when two or more add-ons
// can do the job. The saved choice is kept.
SettingsRow {
    id: picker
    property var group: null
    visible: !!group && !!group.providers && group.providers.length > 1

    readonly property var choices: [{ id: "", name: qsTr("Let LangPlayer choose") }].concat(group ? group.providers : [])
    readonly property int fieldWidth: Math.min(Theme.fieldWidth, Math.round((picker.width || 400) * 0.42))

    SettingsCombo {
        id: box
        objectName: group ? "preferredProvider_" + group.capability : ""
        model: picker.choices
        textRole: "name"
        function sync() {
            if (!group)
                return
            currentIndex = Math.max(0, picker.choices.findIndex(c => c.id === group.preferredId))
        }
        Component.onCompleted: sync()
        onActivated: index => Plugins.setPreferredProvider(group.capability, picker.choices[index].id)
        Connections {
            target: picker
            function onChoicesChanged() { box.sync() }
        }
        Connections {
            target: Plugins
            function onChanged() { box.sync() }
        }
    }
}
