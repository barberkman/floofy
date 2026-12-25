pragma ComponentBehavior: Bound
import QtQuick
import QtQuick.Layouts
import QtQuick.Templates as T
import Bites.DesignSystem
import Floofy

Item {
    id: page

    // Something worth a toast happened; tone is a BToastHost tone.
    signal notify(string text, string tone)

    component SettingsSection: Column {
        id: section

        property string title
        property string description
        default property alias rows: rowsColumn.data

        width: parent ? parent.width : implicitWidth
        spacing: Theme.space.xs

        BText {
            text: section.title
            variant: "title3"
        }
        BText {
            width: parent.width
            visible: text.length > 0
            text: section.description
            variant: "callout"
            color: Theme.color.labelSecondary
            wrapMode: Text.WordWrap
        }
        Item {
            width: 1
            height: Theme.space.xs
        }
        BCard {
            width: parent.width
            padding: Theme.space.xs

            Column {
                id: rowsColumn
                width: parent.width
            }
        }
    }

    Connections {
        target: App

        // A test started from a slave's row menu; the dialog shows its own results.
        function onTestFinished(ok: bool, message: string) {
            if (!slaveDialog.visible)
                page.notify(message, ok ? "success" : "danger")
        }
    }

    Flickable {
        id: flickable

        anchors.fill: parent
        contentWidth: width
        contentHeight: content.implicitHeight + Theme.space.xl + Theme.space.xxxl
        boundsBehavior: Flickable.StopAtBounds
        clip: true
        T.ScrollBar.vertical: BScrollBar {}

        Column {
            id: content

            x: Theme.space.xxl
            y: Theme.space.xl
            width: Math.min(flickable.width - Theme.space.xxl * 2, 720)
            spacing: Theme.space.xxl

            Column {
                width: parent.width
                spacing: Theme.space.xs

                BText {
                    text: qsTr("Settings")
                    variant: "largeTitle"
                }
                BText {
                    width: parent.width
                    text: qsTr("Changes apply immediately.")
                    color: Theme.color.labelSecondary
                }
            }

            SettingsSection {
                title: qsTr("This PC")

                BListItem {
                    text: qsTr("Role")
                    subtitle: qsTr("The master's keyboard and mouse control the slaves.")
                    interactive: false
                    separator: true

                    BSegmentedControl {
                        size: "sm"
                        model: [qsTr("Master"), qsTr("Slave")]
                        currentIndex: App.role === App.Slave ? 1 : 0
                        onActivated: (index) => App.role = index === 0 ? App.Master : App.Slave
                    }
                }
                BListItem {
                    visible: App.role === App.Master
                    text: qsTr("Share keyboard and mouse")
                    subtitle: qsTr("Turn off to disconnect from every slave.")
                    interactive: false
                    separator: true

                    BSwitch {
                        checked: App.sharing
                        onToggled: App.sharing = checked
                    }
                }
                BListItem {
                    visible: App.role === App.Master && App.sharedSlaveName.length > 0
                    text: qsTr("Switch monitor")
                    subtitle: qsTr("Moves the monitor, keyboard and mouse between this PC and %1. To change the shortcut, click it and press the new keys.").arg(App.sharedSlaveName)
                    interactive: false
                    separator: true

                    BTextField {
                        width: 160
                        size: "sm"
                        readOnly: true
                        text: App.monitorShortcut
                        Accessible.name: qsTr("Shortcut that switches the monitor")
                        Keys.onPressed: (event) => event.accepted = App.recordMonitorShortcut(event.key, event.modifiers)
                    }
                }
                BListItem {
                    text: qsTr("Received files")
                    subtitle: App.receiveFolder
                    interactive: false

                    BButton {
                        size: "sm"
                        variant: "neutral"
                        text: qsTr("Change")
                        onClicked: App.chooseReceiveFolder()
                    }
                }
            }

            Column {
                width: parent.width
                visible: App.role === App.Master
                spacing: Theme.space.md

                SettingsSection {
                    title: qsTr("Slaves")
                    description: qsTr("The PCs this keyboard and mouse can control.")

                    BListItem {
                        visible: App.slaves.count === 0
                        text: qsTr("No slaves yet")
                        subtitle: qsTr("Start Floofy as Slave on the other PC, then add it here.")
                        interactive: false
                    }

                    Repeater {
                        model: App.slaves

                        delegate: BListItem {
                            id: row

                            required property int index
                            required property int slaveId
                            required property string name
                            required property string address
                            required property string statusText
                            required property string statusTone
                            required property string detail
                            required property bool connected
                            required property bool remoteDesktop

                            text: row.name
                            subtitle: row.detail.length > 0 ? row.address + "\n" + row.detail : row.address
                            interactive: false
                            separator: row.index < App.slaves.count - 1

                            Row {
                                spacing: Theme.space.sm

                                BBadge {
                                    text: row.statusText
                                    tone: row.statusTone
                                    anchors.verticalCenter: parent.verticalCenter
                                }
                                BButton {
                                    visible: row.remoteDesktop
                                    size: "sm"
                                    variant: "secondary"
                                    text: qsTr("Show screen")
                                    enabled: row.connected
                                    onClicked: App.openRemoteDesktop(row.slaveId)
                                }
                                BButton {
                                    id: moreButton

                                    iconName: "more"
                                    variant: "ghost"
                                    size: "sm"
                                    Accessible.name: qsTr("Actions for %1").arg(row.name)
                                    onClicked: rowMenu.open()

                                    BMenu {
                                        id: rowMenu

                                        x: moreButton.width - width
                                        y: moreButton.height + Theme.space.xs

                                        BMenuItem {
                                            text: qsTr("Edit")
                                            iconName: "pencil"
                                            onTriggered: slaveDialog.openFor(row.slaveId)
                                        }
                                        BMenuItem {
                                            text: qsTr("Test connection")
                                            iconName: "check"
                                            enabled: !App.testing
                                            onTriggered: App.testSlave(row.slaveId)
                                        }
                                        BMenuSeparator {}
                                        BMenuItem {
                                            text: qsTr("Remove")
                                            iconName: "trash"
                                            destructive: true
                                            onTriggered: {
                                                removeDialog.slaveId = row.slaveId
                                                removeDialog.slaveName = row.name
                                                removeDialog.open()
                                            }
                                        }
                                    }
                                }
                            }
                        }
                    }
                }

                BButton {
                    anchors.right: parent.right
                    variant: "secondary"
                    iconName: "plus"
                    text: qsTr("Add slave")
                    onClicked: slaveDialog.openFor(0)
                }
            }

            Column {
                width: parent.width
                visible: App.role === App.Master && App.slaves.count > 0
                spacing: Theme.space.xs

                BText {
                    text: qsTr("Layout")
                    variant: "title3"
                }
                BText {
                    width: parent.width
                    text: qsTr("Drag a slave's screen to where it stands next to this PC. The cursor crosses wherever two screens touch.")
                    variant: "callout"
                    color: Theme.color.labelSecondary
                    wrapMode: Text.WordWrap
                }
                Item {
                    width: 1
                    height: Theme.space.xs
                }
                BCard {
                    width: parent.width

                    MonitorLayout {
                        width: parent.width
                    }
                }
            }

            SettingsSection {
                visible: App.role === App.Slave
                title: qsTr("Connection")
                description: qsTr("On the master, add this PC with one of the addresses, the port and the key below.")

                BListItem {
                    text: qsTr("Status")
                    subtitle: App.slaveStatus
                    interactive: false
                    separator: true

                    BBadge {
                        readonly property var labels: ({
                            "success": qsTr("Connected"),
                            "warning": qsTr("Not ready"),
                            "danger": qsTr("Error"),
                            "neutral": qsTr("Waiting")
                        })

                        text: labels[App.slaveStatusTone]
                        tone: App.slaveStatusTone
                    }
                }
                BListItem {
                    text: qsTr("This PC's addresses")
                    subtitle: App.localAddresses.length > 0 ? App.localAddresses.join(", ") : qsTr("No network connection")
                    interactive: false
                    separator: true
                }
                BListItem {
                    visible: !App.serviceOn
                    text: qsTr("Port")
                    interactive: false
                    separator: true

                    BTextField {
                        width: 120
                        size: "sm"
                        text: App.listenPort
                        enabled: !App.serviceBusy
                        validator: IntValidator { bottom: 1; top: 65534 }
                        onEditingFinished: App.listenPort = parseInt(text)
                    }
                }
                BListItem {
                    visible: !App.serviceOn
                    text: qsTr("Key")
                    subtitle: qsTr("Type the same key on the master.")
                    interactive: false

                    BTextField {
                        width: 240
                        size: "sm"
                        text: App.slaveKey
                        enabled: !App.serviceBusy
                        onEditingFinished: App.slaveKey = text
                    }
                }
                BListItem {
                    visible: App.serviceOn
                    text: qsTr("Port and key")
                    subtitle: qsTr("Port %1. The key is stored where only administrators can read it.").arg(App.listenPort)
                    interactive: false

                    BButton {
                        size: "sm"
                        variant: "neutral"
                        text: qsTr("Change")
                        enabled: !App.serviceBusy
                        onClicked: serviceKeyDialog.open()
                    }
                }
            }

            SettingsSection {
                visible: App.role === App.Slave
                title: qsTr("Programs that run as administrator")
                description: qsTr("Windows keeps the master's input away from Task Manager, an administrator's PowerShell, UAC prompts and the lock screen. A Windows service gets it through.")

                BListItem {
                    text: qsTr("Control them from the master")
                    subtitle: App.serviceBusy ? qsTr("Waiting for an administrator's approval\u2026")
                            : App.serviceOutdated ? qsTr("Floofy was updated. The service needs the update too.")
                            : App.serviceOn ? qsTr("The service is on. It starts with Windows.")
                            : App.slaveKey.length === 0 ? qsTr("Set a key first.")
                            : qsTr("Off. Turning it on needs an administrator's approval.")
                    interactive: false

                    Row {
                        spacing: Theme.space.sm

                        BButton {
                            visible: App.serviceOutdated
                            size: "sm"
                            text: qsTr("Update")
                            enabled: !App.serviceBusy
                            onClicked: App.updateService()
                        }
                        BButton {
                            visible: !App.serviceOn
                            size: "sm"
                            variant: "secondary"
                            text: qsTr("Turn on")
                            enabled: !App.serviceBusy && App.slaveKey.length > 0
                            onClicked: App.turnOnService(App.listenPort, App.slaveKey)
                        }
                        BButton {
                            visible: App.serviceOn
                            size: "sm"
                            variant: "neutral"
                            text: qsTr("Turn off")
                            enabled: !App.serviceBusy
                            onClicked: serviceOffDialog.open()
                        }
                    }
                }
            }
        }
    }

    SlaveDialog {
        id: slaveDialog
    }

    BDialog {
        id: serviceKeyDialog

        title: qsTr("Change port and key")
        text: qsTr("Set the same values on the master. Windows asks for an administrator's approval.")
        acceptText: qsTr("Save")
        rejectText: qsTr("Cancel")
        acceptEnabled: newPortField.acceptableInput && newKeyField.text.length > 0
        onAboutToShow: {
            newPortField.text = App.listenPort
            newKeyField.text = ""
        }
        onOpened: newKeyField.forceActiveFocus()
        onAccepted: App.turnOnService(parseInt(newPortField.text), newKeyField.text)

        ColumnLayout {
            spacing: Theme.space.lg

            BFormField {
                Layout.fillWidth: true
                label: qsTr("Port")

                BTextField {
                    id: newPortField
                    validator: IntValidator { bottom: 1; top: 65534 }
                }
            }
            BFormField {
                Layout.fillWidth: true
                label: qsTr("Key")

                BTextField {
                    id: newKeyField
                }
            }
        }
    }

    BDialog {
        id: serviceOffDialog

        title: qsTr("Turn off the service?")
        text: qsTr("The master can then no longer control programs that run as administrator. Floofy forgets the key, so type it again afterwards.")
        acceptText: qsTr("Turn off")
        rejectText: qsTr("Cancel")
        onAccepted: App.turnOffService()
    }

    BDialog {
        id: removeDialog

        property int slaveId: 0
        property string slaveName

        title: qsTr("Remove %1?").arg(slaveName)
        text: qsTr("Floofy disconnects from it and forgets its address, key and place in the layout.")
        iconName: "trash"
        tone: "danger"
        acceptText: qsTr("Remove")
        rejectText: qsTr("Cancel")
        acceptVariant: "destructive"
        onAccepted: App.removeSlave(slaveId)
    }
}
