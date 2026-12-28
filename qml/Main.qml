pragma ComponentBehavior: Bound
import QtQuick
import QtQuick.Layouts
import QtQuick.Templates as T
import QmlDesignSystem
import Floofy

T.ApplicationWindow {
    id: window

    property int currentIndex: 0
    property int remoteId: 0 // the slave whose screen is shown instead of a page; 0: none
    readonly property bool fullScreen: visibility === Window.FullScreen
    property int visibilityBefore: Window.Windowed // full screen

    readonly property var pages: [
        { title: qsTr("Settings"), icon: "settings" },
        { title: qsTr("Files"), icon: "files" },
        { title: qsTr("Sync"), icon: "folder-sync" }
    ]

    width: 940
    height: 700
    minimumWidth: 760
    minimumHeight: 680 // the tallest dialog, "Edit slave", fits
    visible: true
    title: qsTr("Floofy")
    color: Theme.color.canvas
    locale: Qt.locale("en_US")

    // Errors stay until closed; everything else fades out by itself.
    function showToast(text: string, tone: string) {
        if (tone === "danger")
            toasts.show({ text: text, tone: tone, timeout: 0 })
        else
            toasts.show({ text: text, tone: tone })
    }

    function setFullScreen(on: bool) {
        if (on === fullScreen)
            return
        if (on)
            visibilityBefore = visibility
        visibility = on ? Window.FullScreen : visibilityBefore
    }

    // Only a slave's screen fills the display. It may be gone while the window was minimised.
    onRemoteIdChanged: {
        if (remoteId === 0)
            setFullScreen(false)
    }
    onFullScreenChanged: {
        if (remoteId === 0)
            setFullScreen(false)
    }

    Connections {
        target: App

        function onRemoteDesktopRequested(id: int) {
            window.remoteId = id
        }
        function onSettingsRequested() {
            window.remoteId = 0
            window.currentIndex = 0
        }
        // Stays until it is closed: the window may be in the tray now.
        function onUpdateAnnounced(text: string) {
            toasts.show({ text: text, tone: "accent", timeout: 0 })
        }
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
            id: sidebar

            property real shownWidth: App.sidebarCollapsed ? Theme.size.controlMd + Theme.space.md * 2 : 200

            Layout.fillHeight: true
            Layout.preferredWidth: shownWidth
            visible: !(window.fullScreen && window.remoteId !== 0)
            color: Theme.color.surface
            clip: true

            Behavior on shownWidth {
                DsNumberAnimation {}
            }

            ColumnLayout {
                anchors.fill: parent
                anchors.margins: Theme.space.md
                spacing: Theme.space.xxs

                RowLayout {
                    Layout.fillWidth: true
                    Layout.bottomMargin: Theme.space.md
                    spacing: 0

                    DsText {
                        Layout.fillWidth: true
                        Layout.leftMargin: Theme.space.md
                        visible: !App.sidebarCollapsed
                        text: window.title
                        variant: "title"
                        elide: Text.ElideRight
                    }
                    DsButton {
                        Layout.alignment: Qt.AlignHCenter
                        variant: "ghost"
                        iconName: App.sidebarCollapsed ? "chevron-right" : "chevron-left"
                        Accessible.name: App.sidebarCollapsed ? qsTr("Expand the sidebar") : qsTr("Collapse the sidebar")
                        onClicked: App.sidebarCollapsed = !App.sidebarCollapsed
                    }
                }

                Repeater {
                    model: window.pages

                    delegate: DsNavItem {
                        required property var modelData
                        required property int index

                        Layout.fillWidth: true
                        collapsed: App.sidebarCollapsed
                        text: modelData.title
                        iconName: modelData.icon
                        selected: window.remoteId === 0 && window.currentIndex === index
                        onClicked: {
                            window.remoteId = 0
                            window.currentIndex = index
                        }
                    }
                }

                // The remote desktops.
                Repeater {
                    model: App.slaves

                    delegate: DsNavItem {
                        required property int slaveId
                        required property string name
                        required property bool remoteDesktop

                        visible: remoteDesktop && App.role === App.Master
                        Layout.fillWidth: true
                        collapsed: App.sidebarCollapsed
                        text: name
                        iconName: "monitor"
                        selected: window.remoteId === slaveId
                        onClicked: App.openRemoteDesktop(slaveId)
                    }
                }

                Item { Layout.fillHeight: true }
            }

            DsDivider {
                anchors.right: parent.right
                orientation: Qt.Vertical
                height: parent.height
            }
        }

        Item {
            Layout.fillWidth: true
            Layout.fillHeight: true

            StackLayout {
                anchors.fill: parent
                visible: window.remoteId === 0
                currentIndex: window.currentIndex

                SettingsPage {
                    onNotify: (text, tone) => window.showToast(text, tone)
                }
                FilesPage {}
                SyncPage {}
            }

            Repeater {
                model: App.slaves

                delegate: Loader {
                    id: remote

                    required property int slaveId
                    required property string name
                    required property bool remoteDesktop
                    required property int viewMode
                    readonly property bool available: remoteDesktop && App.role === App.Master
                    readonly property bool shown: available && window.remoteId === slaveId
                                                  && window.visibility !== Window.Hidden
                                                  && window.visibility !== Window.Minimized
                    // Stays connected for a while after it was shown, so coming back is instant.
                    property bool kept: false
                    property bool toldAboutDisplay: false

                    anchors.fill: parent
                    visible: window.remoteId === slaveId
                    active: available && kept
                    onShownChanged: {
                        if (shown)
                            kept = true
                    }
                    onAvailableChanged: {
                        if (!available && window.remoteId === slaveId)
                            window.remoteId = 0
                    }
                    Component.onDestruction: {
                        if (window.remoteId === slaveId)
                            window.remoteId = 0
                    }
                    sourceComponent: RemotePage {
                        slaveId: remote.slaveId
                        slaveName: remote.name
                        defaultMode: remote.viewMode
                        shown: remote.shown
                        fullScreen: window.fullScreen
                        onFullScreenRequested: (on) => window.setFullScreen(on)
                        onMinimizeRequested: App.minimize(window)
                        onCloseRequested: {
                            window.remoteId = 0
                            remote.kept = false
                        }
                        onDisplayMissing: {
                            if (!remote.toldAboutDisplay)
                                window.showToast(qsTr("To make the desktop of %1 fit this window, turn on \u201cVirtual display\u201d in Floofy's settings there.").arg(remote.name), "neutral")
                            remote.toldAboutDisplay = true
                        }
                        onDisplayFailed: window.showToast(qsTr("%1 could not make its desktop fit this window.").arg(remote.name), "danger")
                    }

                    Timer {
                        interval: 30000
                        running: remote.kept && !remote.shown
                        onTriggered: remote.kept = false
                    }
                }
            }
        }
    }

    RoleDialog {
        id: roleDialog
    }

    DsToastHost {
        id: toasts
        anchors.fill: parent
    }
}
