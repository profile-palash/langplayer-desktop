import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
import QtQuick.Dialogs
import LangPlayer

// A dropdown in a settings row: not full width, but
// min(240, 42% of the row), so short choices stay short.
PlainComboBox {
    id: combo
    readonly property int rowWidth: {
        let p = parent
        while (p && p.rowWidthHint === undefined)
            p = p.parent
        return p ? p.rowWidthHint : 560
    }
    implicitHeight: Theme.controlHeight
    Layout.preferredWidth: Math.min(Theme.fieldWidth, Math.round(rowWidth * 0.42))
    Layout.minimumWidth: Layout.preferredWidth
}
