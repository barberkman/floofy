pragma ComponentBehavior: Bound
import QtQuick
import QtQuick.Layouts
import QtQuick.Templates as T
import Bites.DesignSystem
import Floofy

Item {
    id: page

    readonly property bool master: App.role === App.Master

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
                    text: qsTr("Sync")
                    variant: "largeTitle"
                }
                BText {
                    width: parent.width
                    text: page.master
                        ? qsTr("Each folder is copied one way between this PC and a slave. Files that only the destination has are kept.")
                        : qsTr("The master decides which folders sync and which way. Choose this PC's folder for each.")
                    color: Theme.color.labelSecondary
                    wrapMode: Text.WordWrap
                }
            }

            Column {
                width: parent.width
                spacing: Theme.space.sm

                RowLayout {
                    width: parent.width
                    spacing: Theme.space.sm

                    BText {
                        Layout.fillWidth: true
                        text: qsTr("Synced folders")
                        variant: "title3"
                    }
                    BButton {
                        visible: page.master
                        variant: "secondary"
                        iconName: "plus"
                        text: qsTr("Add folder")
                        enabled: App.slaves.count > 0
                        onClicked: syncDialog.openFor("")
                    }
                }

                BCard {
                    width: parent.width
                    padding: Theme.space.xs

                    Column {
                        width: parent.width

                        BListItem {
                            visible: App.syncPairs.count === 0
                            text: qsTr("No synced folders")
                            subtitle: !page.master ? qsTr("They appear here while the master that set them up is connected.")
                                : App.slaves.count === 0 ? qsTr("Add a slave on the Settings page first.")
                                : qsTr("Add a folder here, then choose the other folder on the slave.")
                            interactive: false
                        }

                        Repeater {
                            model: App.syncPairs

                            delegate: BListItem {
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
                                required property string destinationName

                                readonly property var toneLabels: ({
                                    "success": qsTr("Synced"),
                                    "warning": qsTr("Attention"),
                                    "danger": qsTr("Failed")
                                })

                                text: row.automatic ? qsTr("%1 \u00b7 automatic").arg(row.name) : row.name
                                subtitle: row.pathText + "\n" + row.statusText
                                interactive: false
                                separator: row.index < App.syncPairs.count - 1

                                Row {
                                    spacing: Theme.space.sm

                                    BBadge {
                                        anchors.verticalCenter: parent.verticalCenter
                                        visible: row.statusTone !== "neutral"
                                        text: row.toneLabels[row.statusTone] ?? ""
                                        tone: row.statusTone
                                    }
                                    BButton {
                                        anchors.verticalCenter: parent.verticalCenter
                                        size: "sm"
                                        variant: "secondary"
                                        text: row.hasFolder ? qsTr("Sync") : qsTr("Choose folder")
                                        enabled: !row.hasFolder || row.canSync
                                        onClicked: {
                                            if (!row.hasFolder)
                                                App.chooseSyncFolder(row.pairId)
                                            else if (row.held)
                                                replaceDialog.openFor(row.pairId, row.name, row.destinationName, row.replaces)
                                            else
                                                App.syncNow(row.pairId, false, false)
                                        }
                                    }
                                    BButton {
                                        id: moreButton

                                        anchors.verticalCenter: parent.verticalCenter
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
                                                text: qsTr("Sync with delete")
                                                iconName: "copy"
                                                enabled: row.canSync
                                                onTriggered: deleteDialog.openFor(row.pairId, row.name, row.destinationName)
                                            }
                                            BMenuItem {
                                                text: page.master ? qsTr("Edit") : qsTr("Change folder")
                                                iconName: "pencil"
                                                onTriggered: page.master ? syncDialog.openFor(row.pairId)
                                                                         : App.chooseSyncFolder(row.pairId)
                                            }
                                            BMenuSeparator {
                                                visible: page.master
                                                height: visible ? implicitHeight : 0
                                            }
                                            BMenuItem {
                                                visible: page.master
                                                height: visible ? implicitHeight : 0
                                                text: qsTr("Remove")
                                                iconName: "trash"
                                                destructive: true
                                                onTriggered: removeDialog.openFor(row.pairId, row.name)
                                            }
                                        }
                                    }
                                }
                            }
                        }
                    }
                }
            }
        }
    }

    SyncDialog {
        id: syncDialog
    }

    // A pair's first pass stopped because it would overwrite files: the direction may be wrong.
    BDialog {
        id: replaceDialog

        property string pairId
        property string pairName
        property string destinationName
        property int replaces: 0

        function openFor(id: string, name: string, destination: string, count: int) {
            pairId = id
            pairName = name
            destinationName = destination
            replaces = count
            open()
        }

        title: qsTr("Replace files on %1?").arg(destinationName)
        text: qsTr("This is the first sync of %1. Files in the folder on %2 that differ from the source are replaced by the source's version. Files to replace: %3.")
            .arg(pairName).arg(destinationName).arg(replaces)
        iconName: "alert"
        tone: "warning"
        acceptText: qsTr("Replace and sync")
        rejectText: qsTr("Cancel")
        onAccepted: App.syncNow(pairId, false, true)
    }

    BDialog {
        id: deleteDialog

        property string pairId
        property string pairName
        property string destinationName

        function openFor(id: string, name: string, destination: string) {
            pairId = id
            pairName = name
            destinationName = destination
            open()
        }

        title: qsTr("Sync %1 with delete?").arg(pairName)
        text: qsTr("Files in the folder on %1 that the source folder does not have are moved to the Recycle Bin there. Files that differ are replaced.")
            .arg(destinationName)
        iconName: "trash"
        tone: "danger"
        acceptText: qsTr("Sync and delete")
        rejectText: qsTr("Cancel")
        acceptVariant: "destructive"
        onAccepted: App.syncNow(pairId, true, true)
    }

    BDialog {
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
        iconName: "trash"
        tone: "danger"
        acceptText: qsTr("Remove")
        rejectText: qsTr("Cancel")
        acceptVariant: "destructive"
        onAccepted: App.removeSyncPair(pairId)
    }
}
