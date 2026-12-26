pragma ComponentBehavior: Bound
import QtQuick
import QtQuick.Layouts
import QmlDesignSystem
import Floofy

DsPage {
    id: page

    // The PCs a file can go to right now; the user's pick is remembered by id.
    readonly property var targets: App.fileTargets
    property int targetId: -1
    readonly property int targetIndex: {
        for (let i = 0; i < targets.length; ++i) {
            if (targets[i].id === targetId)
                return i
        }
        return targets.length > 0 ? 0 : -1
    }

    title: qsTr("Files")
    description: qsTr("Received files are saved in %1.").arg(App.receiveFolder)

    // Sending takes two steps: select the files, then confirm with Upload.
    DsSection {
        title: qsTr("Send")
        actions: [
            DsButton {
                variant: "neutral"
                text: qsTr("Open received files")
                onClicked: App.openReceiveFolder()
            },
            DsButton {
                variant: "secondary"
                iconName: "plus"
                text: App.pendingFiles.length > 0 ? qsTr("Add files") : qsTr("Select files")
                onClicked: App.selectFiles()
            }
        ]

        DsListItem {
            visible: App.pendingFiles.length === 0
            text: qsTr("No files selected")
            subtitle: qsTr("Select files, check the list, then press Upload to send them.")
        }

        Repeater {
            model: App.pendingFiles

            delegate: DsListItem {
                required property var modelData

                text: modelData.name
                trailingText: modelData.size
                separator: true
            }
        }

        RowLayout {
            width: parent.width
            visible: App.pendingFiles.length > 0
            spacing: Theme.space.sm

            DsText {
                Layout.fillWidth: true
                Layout.leftMargin: Theme.space.md
                text: page.targets.length === 0
                    ? (App.role === App.Slave ? qsTr("Waiting for the master to connect.")
                                              : qsTr("Waiting for a slave to connect."))
                    : App.pendingFiles.length === 1 ? qsTr("1 file ready")
                                                    : qsTr("%1 files ready").arg(App.pendingFiles.length)
                variant: "small"
                color: Theme.color.textMuted
                elide: Text.ElideRight
            }
            DsButton {
                Layout.topMargin: Theme.space.sm
                Layout.bottomMargin: Theme.space.sm
                variant: "neutral"
                text: qsTr("Clear")
                onClicked: App.clearPendingFiles()
            }
            DsComboBox {
                Layout.preferredWidth: 180
                visible: page.targets.length > 1
                model: page.targets
                textRole: "name"
                currentIndex: page.targetIndex
                Accessible.name: qsTr("Send to")
                onActivated: (index) => page.targetId = page.targets[index].id
            }
            DsButton {
                Layout.rightMargin: Theme.space.sm
                iconName: "upload"
                text: page.targets.length === 1 ? qsTr("Upload to %1").arg(page.targets[0].name)
                                                : qsTr("Upload")
                enabled: page.targetIndex >= 0
                onClicked: App.uploadPendingFiles(page.targets[page.targetIndex].id)
            }
        }
    }

    DsSection {
        title: qsTr("Transfers")
        actions: DsButton {
            visible: App.transfers.hasFinished
            size: "sm"
            variant: "ghost"
            text: qsTr("Clear finished")
            onClicked: App.transfers.clearFinished()
        }

        DsListItem {
            visible: App.transfers.count === 0
            text: qsTr("Nothing sent or received yet")
        }

        Repeater {
            model: App.transfers

            delegate: DsListItem {
                id: row

                required property int index
                required property int transferId
                required property string name
                required property bool active
                required property real progress
                required property string statusText
                required property bool failed

                text: row.name
                subtitle: row.statusText
                separator: row.index < App.transfers.count - 1

                DsProgressBar {
                    anchors.verticalCenter: parent.verticalCenter
                    visible: row.active
                    width: 140
                    value: row.progress
                }
                DsBadge {
                    anchors.verticalCenter: parent.verticalCenter
                    visible: !row.active
                    text: row.failed ? qsTr("Failed") : qsTr("Done")
                    tone: row.failed ? "danger" : "success"
                }
                DsButton {
                    visible: row.active
                    iconName: "x"
                    variant: "ghost"
                    size: "sm"
                    Accessible.name: qsTr("Cancel %1").arg(row.name)
                    onClicked: App.cancelTransfer(row.transferId)
                }
            }
        }
    }
}
