pragma ComponentBehavior: Bound
import QtQuick
import QtQuick.Layouts
import QtQuick.Templates as T
import Bites.DesignSystem
import Floofy

T.ApplicationWindow {
    id: window

    property int currentIndex: 0

    readonly property var pages: [
        { title: qsTr("Settings"), icon: "window" },
        { title: qsTr("Files"), icon: "share" },
        { title: qsTr("Sync"), icon: "copy" }
    ]

    width: 940
    height: 700
    minimumWidth: 760
    minimumHeight: 640 // the tallest dialog, "Edit slave", fits
    visible: true
    title: qsTr("Floofy")
    color: Theme.color.bgCanvas
    locale: Qt.locale("en_US")

    // Errors stay until closed; everything else fades out by itself.
    function showToast(text: string, tone: string) {
        if (tone === "danger")
            toasts.show({ text: text, tone: tone, timeout: 0 })
        else
            toasts.show({ text: text, tone: tone })
    }

    Connections {
        target: App

        function onNotify(text: string, tone: string) {
            window.showToast(text, tone)
        }
    }

    Component.onCompleted: {
        if (App.role === App.Unset)
            roleDialog.open()
    }

    RowLayout {
        anchors.fill: parent
        spacing: 0

        Rectangle {
            Layout.fillHeight: true
            Layout.preferredWidth: 200
            color: Theme.color.bgSurface

            ColumnLayout {
                anchors.fill: parent
                anchors.margins: Theme.space.md
                spacing: Theme.space.xxs

                BText {
                    Layout.leftMargin: Theme.space.md
                    Layout.topMargin: Theme.space.sm
                    Layout.bottomMargin: Theme.space.lg
                    text: window.title
                    variant: "headline"
                }

                Repeater {
                    model: window.pages

                    delegate: BNavItem {
                        required property var modelData
                        required property int index

                        Layout.fillWidth: true
                        text: modelData.title
                        iconName: modelData.icon
                        selected: window.currentIndex === index
                        onClicked: window.currentIndex = index
                    }
                }

                Item { Layout.fillHeight: true }
            }

            BDivider {
                anchors.right: parent.right
                orientation: Qt.Vertical
                height: parent.height
            }
        }

        StackLayout {
            Layout.fillWidth: true
            Layout.fillHeight: true
            currentIndex: window.currentIndex

            SettingsPage {
                onNotify: (text, tone) => window.showToast(text, tone)
            }
            FilesPage {}
            SyncPage {}
        }
    }

    // The remote desktops: a window for every slave whose screen is open.
    Instantiator {
        model: App.slaves

        delegate: Loader {
            id: remote

            required property int slaveId
            required property string name
            required property bool viewOpen

            active: viewOpen
            sourceComponent: RemoteWindow {
                slaveId: remote.slaveId
                slaveName: remote.name
            }
        }
    }

    RoleDialog {
        id: roleDialog
    }

    BToastHost {
        id: toasts
        anchors.fill: parent
    }
}
