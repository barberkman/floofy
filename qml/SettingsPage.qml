pragma ComponentBehavior: Bound
import QtQuick
import QtQuick.Layouts
import QmlDesignSystem
import Floofy

DsPage {
    id: page

    // Something worth a toast happened; tone is a DsToastHost tone.
    signal notify(string text, string tone)

    readonly property bool mac: Qt.platform.os === "osx"

    title: qsTr("Settings")
    description: qsTr("Changes apply immediately.")

    Connections {
        target: App

        // A test started from a slave's row menu; the dialog shows its own results.
        function onTestFinished(ok: bool, message: string) {
            if (!slaveDialog.visible)
                page.notify(message, ok ? "success" : "danger")
        }
    }

    DsSection {
        title: qsTr("This PC")

        DsListItem {
            text: qsTr("Role")
            subtitle: qsTr("The master's keyboard and mouse control the slaves.")
            separator: true

            DsSegmentedControl {
                size: "sm"
                model: [qsTr("Master"), qsTr("Slave")]
                currentIndex: App.role === App.Slave ? 1 : 0
                onActivated: (index) => App.role = index === 0 ? App.Master : App.Slave
            }
        }
        DsListItem {
            visible: App.role === App.Master
            text: qsTr("Share keyboard and mouse")
            subtitle: qsTr("Turn off to disconnect from every slave.")
            separator: true

            DsSwitch {
                checked: App.sharing
                onToggled: App.sharing = checked
            }
        }
        DsListItem {
            visible: App.role === App.Master && App.sharedSlaveName.length > 0
            text: qsTr("Switch monitor")
            subtitle: qsTr("Moves the monitor, keyboard and mouse between this PC and %1. To change the shortcut, click it and press the new keys.").arg(App.sharedSlaveName)
            separator: true

            DsTextField {
                width: 160
                size: "sm"
                readOnly: true
                text: App.monitorShortcut
                Accessible.name: qsTr("Shortcut that switches the monitor")
                Keys.onPressed: (event) => event.accepted = App.recordMonitorShortcut(event.key, event.modifiers)
            }
        }
        DsListItem {
            text: page.mac ? qsTr("Start at login") : qsTr("Start with Windows")
            subtitle: page.mac ? qsTr("Floofy then waits in the menu bar.") : qsTr("Floofy then waits in the tray.")
            separator: true

            DsSwitch {
                checked: App.startsWithWindows
                onToggled: App.startsWithWindows = checked
            }
        }
        DsListItem {
            text: qsTr("Received files")
            subtitle: App.receiveFolder

            DsButton {
                size: "sm"
                variant: "neutral"
                text: qsTr("Change")
                onClicked: App.chooseReceiveFolder()
            }
        }
    }

    // On a Mac only: elsewhere everything is allowed.
    DsSection {
        visible: !App.inputAllowed || (App.role === App.Slave && !App.screenAllowed)
        title: qsTr("Permissions")
        description: qsTr("macOS lets Floofy do this only after you have allowed it in the System Settings, under Privacy & Security.")

        DsListItem {
            visible: !App.inputAllowed
            text: qsTr("Accessibility")
            subtitle: App.role === App.Slave ? qsTr("Lets the master use this Mac's keyboard and mouse.")
                                             : qsTr("Lets this Mac's keyboard and mouse control the slaves.")
            separator: App.role === App.Slave && !App.screenAllowed

            DsButton {
                size: "sm"
                text: qsTr("Allow")
                onClicked: App.allowInput()
            }
        }
        DsListItem {
            visible: App.role === App.Slave && !App.screenAllowed
            text: qsTr("Screen Recording")
            subtitle: qsTr("Lets the master see this Mac's screen. Quit Floofy and open it again afterwards.")

            DsButton {
                size: "sm"
                text: qsTr("Allow")
                onClicked: App.allowScreen()
            }
        }
    }

    DsSection {
        visible: App.role === App.Master
        title: qsTr("Slaves")
        description: qsTr("The PCs this keyboard and mouse can control.")
        actions: DsButton {
            variant: "secondary"
            iconName: "plus"
            text: qsTr("Add slave")
            onClicked: slaveDialog.openFor(0)
        }

        DsListItem {
            visible: App.slaves.count === 0
            text: qsTr("No slaves yet")
            subtitle: qsTr("Start Floofy as Slave on the other PC, then add it here.")
        }

        Repeater {
            model: App.slaves

            delegate: DsListItem {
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
                separator: row.index < App.slaves.count - 1

                DsBadge {
                    text: row.statusText
                    tone: row.statusTone
                    anchors.verticalCenter: parent.verticalCenter
                }
                DsButton {
                    visible: row.remoteDesktop
                    size: "sm"
                    variant: "secondary"
                    text: qsTr("Show screen")
                    enabled: row.connected
                    onClicked: App.openRemoteDesktop(row.slaveId)
                }
                DsButton {
                    id: moreButton

                    iconName: "ellipsis"
                    variant: "ghost"
                    size: "sm"
                    Accessible.name: qsTr("Actions for %1").arg(row.name)
                    onClicked: rowMenu.open()

                    DsMenu {
                        id: rowMenu

                        x: moreButton.width - width
                        y: moreButton.height + Theme.space.xs

                        DsMenuItem {
                            text: qsTr("Edit")
                            iconName: "pencil"
                            onTriggered: slaveDialog.openFor(row.slaveId)
                        }
                        DsMenuItem {
                            text: qsTr("Test connection")
                            iconName: "check"
                            enabled: !App.testing
                            onTriggered: App.testSlave(row.slaveId)
                        }
                        DsMenuSeparator {}
                        DsMenuItem {
                            text: qsTr("Remove")
                            iconName: "trash-2"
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

    DsSection {
        visible: App.role === App.Master && App.slaves.count > 0
        title: qsTr("Layout")
        description: qsTr("Drag a slave's screen to where it stands next to this PC. The cursor crosses wherever two screens touch.")
        padding: Theme.space.lg

        MonitorLayout {
            width: parent.width
        }
    }

    DsSection {
        visible: App.role === App.Slave
        title: qsTr("Connection")
        description: qsTr("On the master, add this PC with one of the addresses, the port and the key below.")

        DsListItem {
            text: qsTr("Status")
            subtitle: App.slaveStatus
            separator: true

            DsBadge {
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
        DsListItem {
            text: qsTr("This PC's addresses")
            subtitle: App.localAddresses.length > 0 ? App.localAddresses.join(", ") : qsTr("No network connection")
            separator: true
        }
        DsListItem {
            visible: !App.serviceOn
            text: qsTr("Port")
            separator: true

            DsTextField {
                width: 120
                size: "sm"
                text: App.listenPort
                enabled: !App.serviceBusy
                validator: IntValidator { bottom: 1; top: 65534 }
                onEditingFinished: App.listenPort = parseInt(text)
            }
        }
        DsListItem {
            visible: !App.serviceOn
            text: qsTr("Key")
            subtitle: qsTr("Type the same key on the master.")

            DsTextField {
                width: 240
                size: "sm"
                text: App.slaveKey
                enabled: !App.serviceBusy
                onEditingFinished: App.slaveKey = text
            }
        }
        DsListItem {
            visible: App.serviceOn
            text: qsTr("Port and key")
            subtitle: qsTr("Port %1. The key is stored where only administrators can read it.").arg(App.listenPort)

            DsButton {
                size: "sm"
                variant: "neutral"
                text: qsTr("Change")
                enabled: !App.serviceBusy
                onClicked: serviceKeyDialog.open()
            }
        }
    }

    DsSection {
        visible: App.role === App.Slave && !page.mac
        title: qsTr("Programs that run as administrator")
        description: qsTr("Windows keeps the master's input away from Task Manager, an administrator's PowerShell, UAC prompts and the lock screen. A Windows service gets it through.")

        DsListItem {
            text: qsTr("Control them from the master")
            subtitle: App.serviceBusy ? qsTr("Waiting for an administrator's approval\u2026")
                    : App.serviceOutdated ? qsTr("Floofy was updated. The service needs the update too.")
                    : App.serviceOn ? qsTr("The service is on. It starts with Windows.")
                    : App.slaveKey.length === 0 ? qsTr("Set a key first.")
                    : qsTr("Off. Turning it on needs an administrator's approval.")

            DsButton {
                visible: App.serviceOutdated
                size: "sm"
                text: qsTr("Update")
                enabled: !App.serviceBusy
                onClicked: App.updateService()
            }
            DsButton {
                visible: !App.serviceOn
                size: "sm"
                variant: "secondary"
                text: qsTr("Turn on")
                enabled: !App.serviceBusy && App.slaveKey.length > 0
                onClicked: App.turnOnService(App.listenPort, App.slaveKey)
            }
            DsButton {
                visible: App.serviceOn
                size: "sm"
                variant: "neutral"
                text: qsTr("Turn off")
                enabled: !App.serviceBusy
                onClicked: serviceOffDialog.open()
            }
        }
    }

    DsSection {
        visible: App.role === App.Slave && !page.mac // macOS needs no driver for it
        title: qsTr("Virtual display")
        description: qsTr("Lets this PC's desktop take the size of the master's window while the master looks at it. Its own monitors come back afterwards.")

        DsListItem {
            text: qsTr("Fit the master's window")
            subtitle: App.serviceBusy ? qsTr("Waiting for an administrator's approval\u2026")
                    : App.displayInstalled ? qsTr("The display driver is installed.")
                    : qsTr("Off. Turning it on installs Floofy's display driver, which needs an administrator's approval.")

            DsButton {
                size: "sm"
                variant: App.displayInstalled ? "neutral" : "secondary"
                text: App.displayInstalled ? qsTr("Turn off") : qsTr("Turn on")
                enabled: !App.serviceBusy
                onClicked: App.displayInstalled ? App.turnOffDisplay() : App.turnOnDisplay()
            }
        }
    }

    DsSection {
        title: qsTr("Updates")

        DsListItem {
            text: qsTr("Check for updates automatically")
            subtitle: qsTr("Once a day, Floofy asks GitHub for a new version and tells you. While this is off, it only asks when you click.")
            separator: true

            DsSwitch {
                checked: App.automaticUpdateChecks
                enabled: App.version.length > 0
                onToggled: App.automaticUpdateChecks = checked
            }
        }
        DsListItem {
            text: App.version.length > 0 ? qsTr("Version %1").arg(App.version) : qsTr("Development build")
            subtitle: App.updateStatus

            DsButton {
                size: "sm"
                variant: "neutral"
                visible: !App.updateAvailable
                text: qsTr("Check for updates")
                enabled: !App.updateBusy && App.version.length > 0
                onClicked: App.checkForUpdates()
            }
            DsButton {
                size: "sm"
                visible: App.updateAvailable
                text: App.updateByHand ? qsTr("Open download page") : qsTr("Download and install")
                onClicked: App.installUpdate()
            }
        }
    }

    SlaveDialog {
        id: slaveDialog
    }

    DsDialog {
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

            DsFormField {
                Layout.fillWidth: true
                label: qsTr("Port")

                DsTextField {
                    id: newPortField
                    validator: IntValidator { bottom: 1; top: 65534 }
                }
            }
            DsFormField {
                Layout.fillWidth: true
                label: qsTr("Key")

                DsTextField {
                    id: newKeyField
                }
            }
        }
    }

    DsDialog {
        id: serviceOffDialog

        title: qsTr("Turn off the service?")
        text: qsTr("The master can then no longer control programs that run as administrator. Floofy forgets the key, so type it again afterwards.")
        acceptText: qsTr("Turn off")
        rejectText: qsTr("Cancel")
        onAccepted: App.turnOffService()
    }

    DsDialog {
        id: removeDialog

        property int slaveId: 0
        property string slaveName

        title: qsTr("Remove %1?").arg(slaveName)
        text: qsTr("Floofy disconnects from it and forgets its address, key and place in the layout.")
        iconName: "trash-2"
        tone: "danger"
        acceptText: qsTr("Remove")
        rejectText: qsTr("Cancel")
        acceptVariant: "danger"
        onAccepted: App.removeSlave(slaveId)
    }
}
