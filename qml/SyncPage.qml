pragma ComponentBehavior: Bound
import QtQuick
import QmlDesignSystem
import Floofy

DsPage {
    id: page

    readonly property bool master: App.role === App.Master

    title: qsTr("Sync")
    description: master
        ? qsTr("Each folder is copied one way between this PC and a slave. Files that only the destination has are kept, unless the folder is set to delete them.")
        : qsTr("The master decides which folders sync and which way. Choose this PC's folder for each.")

    DsSection {
        title: qsTr("Synced folders")
        actions: DsButton {
            visible: page.master
            variant: "secondary"
            iconName: "plus"
            text: qsTr("Add folder")
            enabled: App.slaves.count > 0
            onClicked: syncDialog.openFor("")
        }

        DsListItem {
            visible: App.syncPairs.count === 0
            text: qsTr("No synced folders")
            subtitle: !page.master ? qsTr("They appear here while the master that set them up is connected.")
                : App.slaves.count === 0 ? qsTr("Add a slave on the Settings page first.")
                : qsTr("Add a folder here, then choose the other folder on the slave.")
        }

        Repeater {
            model: App.syncPairs

            delegate: DsListItem {
                id: row

                required property int index
                required property string pairId
                required property string name
                required property string pathText
                required property bool automatic
                required property string statusText
                required property string statusTone
                required property bool hasFolder
                required property bool canSync
                required property bool held
                required property int replaces
                required property int deletes
                required property bool deleteExtras
                required property string destinationName

                readonly property var toneLabels: ({
                    "success": qsTr("Synced"),
                    "warning": qsTr("Attention"),
                    "danger": qsTr("Failed")
                })

                text: [row.name].concat(row.automatic ? qsTr("automatic") : [],
                                        row.deleteExtras ? qsTr("deletes") : []).join(" \u00b7 ")
                subtitle: row.pathText + "\n" + row.statusText
                separator: row.index < App.syncPairs.count - 1

                DsBadge {
                    anchors.verticalCenter: parent.verticalCenter
                    visible: row.statusTone !== "neutral"
                    text: row.toneLabels[row.statusTone] ?? ""
                    tone: row.statusTone
                }
                DsButton {
                    anchors.verticalCenter: parent.verticalCenter
                    size: "sm"
                    variant: "secondary"
                    text: row.hasFolder ? qsTr("Sync") : qsTr("Choose folder")
                    enabled: !row.hasFolder || row.canSync
                    onClicked: {
                        if (!row.hasFolder)
                            App.chooseSyncFolder(row.pairId)
                        else if (row.held)
                            confirmDialog.openFor(row.pairId, row.name, row.destinationName, row.replaces, row.deletes)
                        else
                            App.syncNow(row.pairId, false)
                    }
                }
                DsButton {
                    id: moreButton

                    anchors.verticalCenter: parent.verticalCenter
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
                            text: page.master ? qsTr("Edit") : qsTr("Change folder")
                            iconName: "pencil"
                            onTriggered: page.master ? syncDialog.openFor(row.pairId)
                                                     : App.chooseSyncFolder(row.pairId)
                        }
                        DsMenuSeparator {
                            visible: page.master
                        }
                        DsMenuItem {
                            visible: page.master
                            text: qsTr("Remove")
                            iconName: "trash-2"
                            destructive: true
                            onTriggered: removeDialog.openFor(row.pairId, row.name)
                        }
                    }
                }
            }
        }
    }

    SyncDialog {
        id: syncDialog
    }

    // A pass stopped because it would replace or delete files: the direction or a folder may be wrong.
    DsDialog {
        id: confirmDialog

        property string pairId
        property string pairName
        property string destinationName
        property int replaces: 0
        property int deletes: 0

        function openFor(id: string, name: string, destination: string, replaceCount: int, deleteCount: int) {
            pairId = id
            pairName = name
            destinationName = destination
            replaces = replaceCount
            deletes = deleteCount
            open()
        }

        title: qsTr("Change files on %1?").arg(destinationName)
        text: [qsTr("Syncing %1 changes files in the folder on %2.").arg(pairName).arg(destinationName)]
            .concat(replaces > 0 ? qsTr("Replaced by the source's version: %1.").arg(replaces) : [],
                    deletes > 0 ? qsTr("Moved to the Recycle Bin because the source does not have them: %1.").arg(deletes) : [])
            .join("\n")
        iconName: deletes > 0 ? "trash-2" : "triangle-alert"
        tone: deletes > 0 ? "danger" : "warning"
        acceptText: deletes > 0 ? qsTr("Sync and delete") : qsTr("Replace and sync")
        rejectText: qsTr("Cancel")
        acceptVariant: deletes > 0 ? "danger" : "primary"
        onAccepted: App.syncNow(pairId, true)
    }

    DsDialog {
        id: removeDialog

        property string pairId
        property string pairName

        function openFor(id: string, name: string) {
            pairId = id
            pairName = name
            open()
        }

        title: qsTr("Remove %1?").arg(pairName)
        text: qsTr("The two folders stop syncing. The files in both stay where they are.")
        iconName: "trash-2"
        tone: "danger"
        acceptText: qsTr("Remove")
        rejectText: qsTr("Cancel")
        acceptVariant: "danger"
        onAccepted: App.removeSyncPair(pairId)
    }
}
