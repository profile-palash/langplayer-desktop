import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
import QtQuick.Dialogs
import LangPlayer

SettingsPageColumn {
    id: page
    required property var host

    // The chosen backup add-on, or the first one.
    readonly property var sections: BackupService.sections
    readonly property var chosen: sections.find(s => s.id === Settings.backupPluginId) || (sections.length > 0 ? sections[0] : null)
    function placeName(s) {
        if (!s)
            return ""
        if (s.auth === "google")
            return qsTr("Google Drive")
        if (s.fileExport)
            return qsTr("This computer")
        return s.name
    }
    readonly property var chosenPlugin: chosen ? (Plugins.plugins.find(pl => pl.id === chosen.id) || null) : null
    readonly property var fileSection: sections.find(s => s.fileExport) || null

    SettingsGroup {
        title: qsTr("Keep my words safe")

        SettingsRow {
            visible: page.sections.length > 1
            label: qsTr("Save to")
            SettingsCombo {
                id: backupPluginBox
                model: page.sections.map(s => ({ id: s.id, place: page.placeName(s) }))
                textRole: "place"
                valueRole: "id"
                function sync() {
                    const at = page.sections.findIndex(s => s.id === (page.chosen ? page.chosen.id : ""))
                    currentIndex = Math.max(0, at)
                }
                Component.onCompleted: sync()
                onActivated: index => Settings.backupPluginId = page.sections[index].id
                Connections {
                    target: Settings
                    function onBackupPluginIdChanged() { backupPluginBox.sync() }
                }
                Connections {
                    target: BackupService
                    function onChanged() { backupPluginBox.sync() }
                }
            }
        }
        SettingsRow {
            visible: page.sections.length === 1
            label: qsTr("Save to")
            Label { text: page.placeName(page.chosen); color: Theme.text; font.pixelSize: Theme.fontBody }
        }
        SettingsRow {
            visible: page.sections.length > 0
            label: qsTr("How often")
            SettingsCombo {
                id: scheduleBox
                readonly property var schedules: [
                    { key: "off", label: qsTr("Off") },
                    { key: "hour", label: qsTr("Every hour") },
                    { key: "twice", label: qsTr("Twice a day") },
                    { key: "daily", label: qsTr("Daily") },
                    { key: "weekly", label: qsTr("Weekly") }
                ]
                model: schedules
                textRole: "label"
                function sync() { currentIndex = Math.max(0, schedules.findIndex(s => s.key === Settings.backupSchedule)) }
                Component.onCompleted: sync()
                onActivated: index => Settings.backupSchedule = schedules[index].key
                Connections {
                    target: Settings
                    function onBackupScheduleChanged() { scheduleBox.sync() }
                }
            }
        }
        SettingsRow {
            visible: page.sections.length > 0
            label: qsTr("Last saved")
            Label {
                text: page.chosen ? page.chosen.lastLabel + (page.chosen.sizeLabel ? " · " + page.chosen.sizeLabel : "") : ""
                color: Theme.text
                font.pixelSize: Theme.fontBody
            }
        }
        SettingsRow {
            visible: page.sections.length > 0 && !!page.chosen && Settings.backupSchedule !== "off"
            label: qsTr("Next save")
            Label { text: page.chosen ? page.chosen.nextLabel : ""; color: Theme.text; font.pixelSize: Theme.fontBody }
        }
        // Google Drive is connected separately from the LangPlayer account.
        SettingsRow {
            visible: !!page.chosen && page.chosen.auth === "google"
            label: qsTr("Google Drive")
            hint: !GoogleAuth.configured ? qsTr("Google Drive backup is not available in this build.")
                  : GoogleAuth.signedIn ? qsTr("Connected as %1").arg(GoogleAuth.email)
                  : qsTr("Not connected")
            AppButton {
                visible: GoogleAuth.configured && !GoogleAuth.signedIn
                text: qsTr("Connect")
                onClicked: page.host.signInRequested("account", "")
            }
            AppButton {
                visible: GoogleAuth.signedIn
                text: qsTr("Disconnect")
                onClicked: GoogleAuth.signOut()
            }
        }
        SettingsRow {
            visible: page.sections.length > 0
            label: qsTr("Save or get back your words")
            AppButton {
                strong: true
                text: qsTr("Save now")
                enabled: !BackupService.busy && !!page.chosen
                         && (page.chosen.auth !== "google" || GoogleAuth.configured)
                onClicked: {
                    if (page.chosen.auth === "google" && !GoogleAuth.signedIn)
                        page.host.signInRequested("backup", page.chosen.id)
                    else
                        BackupService.backupNow(page.chosen.id)
                }
            }
            AppButton {
                text: qsTr("Get my words back")
                enabled: !BackupService.busy && !!page.chosen && (page.chosen.archives || []).length > 0
                onClicked: {
                    const list = page.chosen.archives || []
                    if (list.length > 0)
                        page.host.askRestore(page.chosen.id, list[0].id, list[0].name)
                }
            }
        }

        // Folder and "keep latest" are settings of the backup add-on.
        AddonSettings {
            Layout.fillWidth: true
            plugin: page.chosenPlugin
            hideStorageNote: true
        }

        SettingsDisclosure {
            visible: page.sections.length > 0
            label: qsTr("More backup options")
            SettingsRow {
                visible: !!page.fileSection
                label: qsTr("Save to a file")
                AppButton {
                    text: qsTr("Save to a file…")
                    enabled: !BackupService.busy
                    onClicked: { exportDialog.pluginId = page.fileSection.id; exportDialog.open() }
                }
            }
            SettingsRow {
                visible: !!page.fileSection
                label: qsTr("Load from a file")
                AppButton {
                    text: qsTr("Load from a file…")
                    enabled: !BackupService.busy
                    onClicked: { importDialog.pluginId = page.fileSection.id; importDialog.open() }
                }
            }
            Repeater {
                model: page.sections
                delegate: ColumnLayout {
                    id: backupSection
                    required property var modelData
                    Layout.fillWidth: true
                    spacing: 0
                    SettingsRow {
                        label: qsTr("Older backups in %1").arg(page.placeName(backupSection.modelData))
                        AppButton {
                            text: qsTr("Refresh list")
                            enabled: !BackupService.busy
                            onClicked: BackupService.refreshArchives(backupSection.modelData.id)
                        }
                    }
                    Repeater {
                        model: backupSection.modelData.archives
                        delegate: SettingsRow {
                            id: archiveRow
                            required property var modelData
                            label: modelData.name
                            hint: modelData.size
                            AppButton {
                                text: qsTr("Get my words back")
                                enabled: !BackupService.busy
                                onClicked: page.host.askRestore(backupSection.modelData.id, archiveRow.modelData.id, archiveRow.modelData.name)
                            }
                            AppButton {
                                text: qsTr("Delete")
                                enabled: !BackupService.busy
                                onClicked: {
                                    confirmDelete.pluginId = backupSection.modelData.id
                                    confirmDelete.fileId = archiveRow.modelData.id
                                    confirmDelete.fileName = archiveRow.modelData.name
                                    confirmDelete.open()
                                }
                            }
                        }
                    }
                }
            }
        }

        JobInvite {
            visible: page.sections.length === 0
            last: true
            label: page.host.proPaused ? qsTr("Backup is paused. Your saved words and history are safe.")
                   : Pro.active ? qsTr("Add a backup add-on to keep your words safe.")
                   : qsTr("Backup is part of Pro.")
            paused: page.host.proPaused
            actionText: Pro.active ? qsTr("Add") : qsTr("See Pro")
            onAction: Pro.active ? page.host.openAddonsGroup("Backup") : page.host.currentTab = 2
        }
    }

    FileDialog {
        id: exportDialog
        property string pluginId: ""
        title: qsTr("Save words to a backup file")
        fileMode: FileDialog.SaveFile
        defaultSuffix: "tar"
        nameFilters: [qsTr("LangPlayer backup (*.tar)")]
        onAccepted: BackupService.exportToFile(pluginId, selectedFile)
    }
    FileDialog {
        id: importDialog
        property string pluginId: ""
        title: qsTr("Load words from a backup file")
        fileMode: FileDialog.OpenFile
        nameFilters: [qsTr("LangPlayer backup (*.tar)"), qsTr("All files (*)")]
        onAccepted: page.host.askImport(pluginId, selectedFile)
    }

    Dialog {
        id: confirmDelete
        objectName: "confirmDeleteBackup"
        property string pluginId: ""
        property string fileId: ""
        property string fileName: ""
        parent: Overlay.overlay
        anchors.centerIn: parent
        modal: true
        width: 440
        padding: Theme.spaceXl
        title: qsTr("Delete this backup?")
        standardButtons: Dialog.NoButton
        Overlay.modal: ModalDim {}
        background: Rectangle { color: Theme.bg; radius: Theme.radius }
        ColumnLayout {
            spacing: Theme.spaceL
            Label {
                Layout.preferredWidth: 392
                wrapMode: Text.Wrap
                color: Theme.text
                text: qsTr("Delete the backup %1? Your saved words on this computer stay.").arg(confirmDelete.fileName)
            }
            RowLayout {
                Layout.fillWidth: true
                spacing: Theme.spaceS
                Item { Layout.fillWidth: true }
                AppButton {
                    text: qsTr("Keep it")
                    onClicked: confirmDelete.close()
                }
                AppButton {
                    objectName: "confirmDeleteBackupButton"
                    strong: true
                    text: qsTr("Delete")
                    onClicked: {
                        confirmDelete.close()
                        BackupService.deleteArchive(confirmDelete.pluginId, confirmDelete.fileId)
                    }
                }
            }
        }
    }
}
