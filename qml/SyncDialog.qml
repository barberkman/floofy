pragma ComponentBehavior: Bound
import QtQuick
import QtQuick.Layouts
import Bites.DesignSystem
import Floofy

// Adds a synced folder or edits one, on the master. The slave's folder is chosen on the slave.
BDialog {
    id: dialog

    property string pairId // empty while adding
    property string folder // this PC's folder, as Windows writes it
    readonly property string conflict: folder.length > 0 ? App.syncFolderConflict(pairId, folder) : ""
    readonly property bool valid: nameField.text.trim().length > 0 && slaveBox.currentIndex >= 0
                                  && folder.length > 0 && conflict.length === 0

    function openFor(id: string) {
        pairId = id
        const details = App.syncPairDetails(id)
        nameField.text = details.name ?? ""
        folder = details.folder ?? ""
        directionControl.currentIndex = (details.toSlave ?? true) ? 0 : 1
        automaticSwitch.checked = details.automatic ?? false
        deleteSwitch.checked = details.deleteExtras ?? false
        slaveBox.currentIndex = id.length > 0 ? slaveBox.indexOfValue(details.slaveId) : 0
        open()
    }

    title: pairId.length > 0 ? qsTr("Edit synced folder") : qsTr("Add synced folder")
    size: "md"
    acceptText: qsTr("Save")
    rejectText: qsTr("Cancel")
    acceptEnabled: valid
    onOpened: nameField.forceActiveFocus()
    onAccepted: App.saveSyncPair(pairId, nameField.text, slaveBox.currentValue, directionControl.currentIndex === 0,
                                 automaticSwitch.checked, deleteSwitch.checked, folder)

    component SwitchRow: RowLayout {
        id: row

        property string title
        property string description
        property alias checked: rowSwitch.checked

        Layout.fillWidth: true
        spacing: Theme.space.md

        ColumnLayout {
            Layout.fillWidth: true
            spacing: Theme.space.xxs

            BText {
                text: row.title
                variant: "subheadline"
            }
            BText {
                Layout.fillWidth: true
                text: row.description
                variant: "footnote"
                color: Theme.color.labelSecondary
                wrapMode: Text.WordWrap
            }
        }
        BSwitch {
            id: rowSwitch
            Accessible.name: row.title
        }
    }

    ColumnLayout {
        spacing: Theme.space.lg

        RowLayout {
            Layout.fillWidth: true
            spacing: Theme.space.md

            BFormField {
                Layout.fillWidth: true
                Layout.preferredWidth: 1 // both fields take half
                label: qsTr("Name")

                BTextField {
                    id: nameField
                    placeholderText: qsTr("Work")
                }
            }
            BFormField {
                Layout.fillWidth: true
                Layout.preferredWidth: 1
                label: qsTr("Slave")

                BComboBox {
                    id: slaveBox
                    model: App.slaves
                    textRole: "name"
                    valueRole: "slaveId"
                }
            }
        }

        BFormField {
            Layout.fillWidth: true
            label: qsTr("Direction")
            helperText: directionControl.currentIndex === 0
                ? qsTr("Files are copied from this PC to the slave. Nothing comes back.")
                : qsTr("Files are copied from the slave to this PC. Nothing goes back.")

            BSegmentedControl {
                id: directionControl
                model: [qsTr("To the slave"), qsTr("From the slave")]
            }
        }

        BFormField {
            Layout.fillWidth: true
            label: qsTr("Folder on this PC")
            helperText: qsTr("The slave's folder is chosen on the slave, on its Sync page.")
            errorText: dialog.conflict

            RowLayout {
                spacing: Theme.space.sm

                BTextField {
                    Layout.fillWidth: true
                    readOnly: true
                    text: dialog.folder
                    placeholderText: qsTr("No folder chosen")
                    error: dialog.conflict.length > 0
                }
                BButton {
                    variant: "secondary"
                    text: qsTr("Choose")
                    Accessible.name: qsTr("Choose the folder on this PC")
                    onClicked: {
                        const picked = App.pickFolder(dialog.folder)
                        if (picked.length > 0)
                            dialog.folder = picked
                    }
                }
            }
        }

        SwitchRow {
            id: automaticSwitch
            title: qsTr("Sync automatically")
            description: qsTr("When the two PCs connect and whenever the source folder changes. Otherwise only when you press Sync.")
        }

        SwitchRow {
            id: deleteSwitch
            title: qsTr("Delete files the source no longer has")
            description: qsTr("They go to the Recycle Bin on the destination. The first sync asks before it deletes.")
        }
    }
}
