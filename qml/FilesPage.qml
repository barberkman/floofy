pragma ComponentBehavior: Bound
import QtQuick
import QtQuick.Layouts
import QtQuick.Templates as T
import Bites.DesignSystem
import Floofy

Item {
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
                    text: qsTr("Files")
                    variant: "largeTitle"
                }
                BText {
                    width: parent.width
                    text: qsTr("Received files are saved in %1.").arg(App.receiveFolder)
                    color: Theme.color.labelSecondary
                    wrapMode: Text.WordWrap
                }
            }

            // Sending takes two steps: select the files, then confirm with Upload.
            Column {
                width: parent.width
                spacing: Theme.space.sm

                RowLayout {
                    width: parent.width
                    spacing: Theme.space.sm

                    BText {
                        Layout.fillWidth: true
                        text: qsTr("Send")
                        variant: "title3"
                    }
                    BButton {
                        variant: "neutral"
                        text: qsTr("Open received files")
                        onClicked: App.openReceiveFolder()
                    }
                    BButton {
                        variant: "secondary"
                        iconName: "plus"
                        text: App.pendingFiles.length > 0 ? qsTr("Add files") : qsTr("Select files")
                        onClicked: App.selectFiles()
                    }
                }

                BCard {
                    width: parent.width
                    padding: Theme.space.xs

                    Column {
                        width: parent.width

                        BListItem {
                            visible: App.pendingFiles.length === 0
                            text: qsTr("No files selected")
                            subtitle: qsTr("Select files, check the list, then press Upload to send them.")
                            interactive: false
                        }

                        Repeater {
                            model: App.pendingFiles

                            delegate: BListItem {
                                required property var modelData

                                text: modelData.name
                                trailingText: modelData.size
                                interactive: false
                                separator: true
                            }
                        }

                        RowLayout {
                            width: parent.width
                            visible: App.pendingFiles.length > 0
                            spacing: Theme.space.sm

                            BText {
                                Layout.fillWidth: true
                                Layout.leftMargin: Theme.space.md
                                text: page.targets.length === 0
                                    ? (App.role === App.Slave ? qsTr("Waiting for the master to connect.")
                                                              : qsTr("Waiting for a slave to connect."))
                                    : App.pendingFiles.length === 1 ? qsTr("1 file ready")
                                                                    : qsTr("%1 files ready").arg(App.pendingFiles.length)
                                variant: "callout"
                                color: Theme.color.labelSecondary
                                elide: Text.ElideRight
                            }
                            BButton {
                                Layout.topMargin: Theme.space.sm
                                Layout.bottomMargin: Theme.space.sm
                                variant: "neutral"
                                text: qsTr("Clear")
                                onClicked: App.clearPendingFiles()
                            }
                            BComboBox {
                                Layout.preferredWidth: 180
                                visible: page.targets.length > 1
                                model: page.targets
                                textRole: "name"
                                currentIndex: page.targetIndex
                                Accessible.name: qsTr("Send to")
                                onActivated: (index) => page.targetId = page.targets[index].id
                            }
                            BButton {
                                Layout.rightMargin: Theme.space.sm
                                iconName: "share"
                                text: page.targets.length === 1 ? qsTr("Upload to %1").arg(page.targets[0].name)
                                                                : qsTr("Upload")
                                enabled: page.targetIndex >= 0
                                onClicked: App.uploadPendingFiles(page.targets[page.targetIndex].id)
                            }
                        }
                    }
                }
            }

            Column {
                width: parent.width
                spacing: Theme.space.sm

                RowLayout {
                    width: parent.width

                    BText {
                        Layout.fillWidth: true
                        text: qsTr("Transfers")
                        variant: "title3"
                    }
                    BButton {
                        visible: App.transfers.hasFinished
                        size: "sm"
                        variant: "ghost"
                        text: qsTr("Clear finished")
                        onClicked: App.transfers.clearFinished()
                    }
                }

                BCard {
                    width: parent.width
                    padding: Theme.space.xs

                    Column {
                        width: parent.width

                        BListItem {
                            visible: App.transfers.count === 0
                            text: qsTr("Nothing sent or received yet")
                            interactive: false
                        }

                        Repeater {
                            model: App.transfers

                            delegate: BListItem {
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
                                interactive: false
                                separator: row.index < App.transfers.count - 1

                                Row {
                                    spacing: Theme.space.md

                                    BProgressBar {
                                        anchors.verticalCenter: parent.verticalCenter
                                        visible: row.active
                                        width: 140
                                        value: row.progress
                                    }
                                    BBadge {
                                        anchors.verticalCenter: parent.verticalCenter
                                        visible: !row.active
                                        text: row.failed ? qsTr("Failed") : qsTr("Done")
                                        tone: row.failed ? "danger" : "success"
                                    }
                                    BButton {
                                        visible: row.active
                                        iconName: "close"
                                        variant: "ghost"
                                        size: "sm"
                                        Accessible.name: qsTr("Cancel %1").arg(row.name)
                                        onClicked: App.cancelTransfer(row.transferId)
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
