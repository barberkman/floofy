pragma ComponentBehavior: Bound
import QtQuick
import QtQuick.Layouts
import Bites.DesignSystem
import Floofy

// Adds a slave or edits one. Test tries the values as typed, before anything is saved.
BDialog {
    id: dialog

    property int slaveId: 0 // 0 while adding
    property string testMessage
    property bool testOk: false
    readonly property bool valid: nameField.text.trim().length > 0 && addressField.text.trim().length > 0
                                  && portField.acceptableInput && keyField.text.length > 0

    function openFor(id: int) {
        slaveId = id
        const details = App.slaveDetails(id)
        nameField.text = details.name ?? ""
        addressField.text = details.address ?? ""
        portField.text = details.port ?? "47600"
        keyField.text = details.key ?? ""
        sharesSwitch.checked = details.sharesMonitor ?? false
        inputBox.currentIndex = inputBox.indexOfValue(details.monitorInput ?? 17)
        testMessage = ""
        open()
    }

    title: slaveId > 0 ? qsTr("Edit slave") : qsTr("Add slave")
    size: "md"
    acceptText: qsTr("Save")
    rejectText: qsTr("Cancel")
    acceptEnabled: valid
    onOpened: nameField.forceActiveFocus()
    onAccepted: App.saveSlave(slaveId, nameField.text, addressField.text, parseInt(portField.text), keyField.text,
                              sharesSwitch.checked, inputBox.currentValue)

    Connections {
        target: App
        enabled: dialog.visible

        function onTestFinished(ok: bool, message: string) {
            dialog.testOk = ok
            dialog.testMessage = message
        }
    }

    ColumnLayout {
        spacing: Theme.space.lg

        BFormField {
            Layout.fillWidth: true
            label: qsTr("Name")

            BTextField {
                id: nameField
                placeholderText: qsTr("Laptop")
            }
        }

        RowLayout {
            Layout.fillWidth: true
            spacing: Theme.space.md

            BFormField {
                Layout.fillWidth: true
                Layout.alignment: Qt.AlignTop
                label: qsTr("Address")
                helperText: qsTr("Shown on the slave's Settings page.")

                BTextField {
                    id: addressField
                    placeholderText: "192.168.1.20"
                }
            }
            BFormField {
                Layout.preferredWidth: 120
                Layout.alignment: Qt.AlignTop
                label: qsTr("Port")

                BTextField {
                    id: portField
                    validator: IntValidator { bottom: 1; top: 65535 }
                }
            }
        }

        BFormField {
            Layout.fillWidth: true
            label: qsTr("Key")
            helperText: qsTr("The same key as typed on the slave.")

            BTextField {
                id: keyField
            }
        }

        RowLayout {
            Layout.fillWidth: true
            spacing: Theme.space.md

            ColumnLayout {
                Layout.fillWidth: true
                spacing: Theme.space.xxs

                BText {
                    text: qsTr("Shares this PC's monitor")
                    variant: "subheadline"
                }
                BText {
                    Layout.fillWidth: true
                    text: qsTr("Both are plugged into this PC's main display. A shortcut switches it, the keyboard and the mouse.")
                    variant: "footnote"
                    color: Theme.color.labelSecondary
                    wrapMode: Text.WordWrap
                }
            }
            BSwitch {
                id: sharesSwitch
                Accessible.name: qsTr("Shares this PC's monitor")
            }
        }

        BFormField {
            Layout.fillWidth: true
            visible: sharesSwitch.checked
            label: qsTr("The slave's input on the monitor")

            BComboBox {
                id: inputBox
                // The values are the input codes of the MCCS standard.
                model: [
                    { name: qsTr("DisplayPort 1"), code: 15 },
                    { name: qsTr("DisplayPort 2"), code: 16 },
                    { name: qsTr("HDMI 1"), code: 17 },
                    { name: qsTr("HDMI 2"), code: 18 }
                ]
                textRole: "name"
                valueRole: "code"
            }
        }

        RowLayout {
            Layout.fillWidth: true
            spacing: Theme.space.md

            BButton {
                Layout.alignment: Qt.AlignTop
                variant: "secondary"
                text: App.testing ? qsTr("Testing\u2026") : qsTr("Test connection")
                enabled: dialog.valid && !App.testing
                onClicked: {
                    dialog.testMessage = ""
                    App.test(addressField.text, parseInt(portField.text), keyField.text)
                }
            }
            BText {
                Layout.fillWidth: true
                Layout.alignment: Qt.AlignVCenter
                text: dialog.testMessage
                variant: "callout"
                color: dialog.testOk ? Theme.color.successText : Theme.color.dangerText
                wrapMode: Text.WordWrap
            }
        }
    }
}
