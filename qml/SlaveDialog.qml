pragma ComponentBehavior: Bound
import QtQuick
import QtQuick.Layouts
import QmlDesignSystem
import Floofy

// Adds a slave or edits one. Test tries the values as typed, before anything is saved.
DsDialog {
    id: dialog

    property int slaveId: 0 // 0 while adding
    property string testMessage
    property bool testOk: false
    // What there is to choose from, as numbers of Connection in SlaveListModel.h. A Mac cannot switch
    // the input of a monitor.
    readonly property var connections: Qt.platform.os === "osx" ? [0, 2] : [0, 1, 2]
    readonly property int connection: connections[connectionBox.currentIndex] ?? 0
    readonly property bool valid: nameField.text.trim().length > 0 && addressField.text.trim().length > 0
                                  && portField.acceptableInput && keyField.text.length > 0

    function openFor(id: int) {
        slaveId = id
        const details = App.slaveDetails(id)
        nameField.text = details.name ?? ""
        addressField.text = details.address ?? ""
        portField.text = details.port ?? "47600"
        keyField.text = details.key ?? ""
        connectionBox.currentIndex = Math.max(0, connections.indexOf(details.connection ?? 0))
        inputBox.currentIndex = inputBox.indexOfValue(details.monitorInput ?? 17)
        viewBox.currentIndex = details.viewMode ?? 0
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
                              connection, inputBox.currentValue, viewBox.currentIndex)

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

        DsFormField {
            Layout.fillWidth: true
            label: qsTr("Name")

            DsTextField {
                id: nameField
                placeholderText: qsTr("Laptop")
            }
        }

        RowLayout {
            Layout.fillWidth: true
            spacing: Theme.space.md

            DsFormField {
                Layout.fillWidth: true
                Layout.alignment: Qt.AlignTop
                label: qsTr("Address")
                helperText: qsTr("Shown on the slave's Settings page.")

                DsTextField {
                    id: addressField
                    placeholderText: "192.168.1.20"
                }
            }
            DsFormField {
                Layout.preferredWidth: 120
                Layout.alignment: Qt.AlignTop
                label: qsTr("Port")

                DsTextField {
                    id: portField
                    validator: IntValidator { bottom: 1; top: 65535 }
                }
            }
        }

        DsFormField {
            Layout.fillWidth: true
            label: qsTr("Key")
            helperText: qsTr("The same key as typed on the slave.")

            DsTextField {
                id: keyField
            }
        }

        DsFormField {
            Layout.fillWidth: true
            label: qsTr("Its screen")
            helperText: [
                qsTr("Stands next to this PC. The cursor crosses over at the edge."),
                qsTr("Is this PC's main display, plugged into another input. A shortcut switches."),
                qsTr("Is shown here in Floofy, with an entry in the sidebar.")
            ][dialog.connection]

            DsSegmentedControl {
                id: connectionBox

                // In the order of Connection in SlaveListModel.h.
                readonly property var names: [qsTr("Beside this PC"), qsTr("Monitor switch"), qsTr("Remote desktop")]

                model: dialog.connections.map(connection => names[connection])
                Accessible.name: qsTr("Its screen")
            }
        }

        DsFormField {
            Layout.fillWidth: true
            visible: dialog.connection === 1
            label: qsTr("The slave's input on the monitor")

            DsComboBox {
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

        DsFormField {
            Layout.fillWidth: true
            visible: dialog.connection === 2
            label: qsTr("When it is shown")
            helperText: viewBox.currentIndex === 2 ? qsTr("The picture is scaled to fit the window.")
                      : qsTr("On a Windows PC, needs \u201cVirtual display\u201d turned on in Floofy's settings there.")

            DsComboBox {
                id: viewBox

                // In the order of Mode in RemoteScreen.h.
                model: [qsTr("Fit the window, its monitor off"), qsTr("Fit the window, its monitor on"), qsTr("Its own screen size")]
                Accessible.name: qsTr("When it is shown")
            }
        }

        RowLayout {
            Layout.fillWidth: true
            spacing: Theme.space.md

            DsButton {
                Layout.alignment: Qt.AlignTop
                variant: "secondary"
                text: App.testing ? qsTr("Testing\u2026") : qsTr("Test connection")
                enabled: dialog.valid && !App.testing
                onClicked: {
                    dialog.testMessage = ""
                    App.test(addressField.text, parseInt(portField.text), keyField.text)
                }
            }
            DsText {
                Layout.fillWidth: true
                Layout.alignment: Qt.AlignVCenter
                text: dialog.testMessage
                variant: "small"
                color: dialog.testOk ? Theme.color.successText : Theme.color.dangerText
                wrapMode: Text.WordWrap
            }
        }
    }
}
