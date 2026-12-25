pragma ComponentBehavior: Bound
import QtQuick
import QtQuick.Layouts
import QtQuick.Templates as T
import Bites.DesignSystem
import Floofy

T.ApplicationWindow {
    id: window

    property int currentIndex: 0
    property int remoteId: 0 // the slave whose screen is shown instead of a page; 0: none
    readonly property bool fullScreen: visibility === Window.FullScreen
    property int visibilityBefore: Window.Windowed // full screen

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
        function onNotify(text: string, tone: string) {
            window.showToast(text, tone)
        }
    }

    Component.onCompleted: {
        if (App.role === App.Unset)
            roleDialog.open()
    }

    // An entry of the sidebar: just its icon while that is collapsed.
    component SidebarItem: BNavItem {
        id: item

        property string title

        Layout.fillWidth: true
        text: App.sidebarCollapsed ? "" : title
        Accessible.name: title

        BToolTip {
            x: item.width + Theme.space.xs
            y: (item.height - implicitHeight) / 2
            text: item.title
            visible: App.sidebarCollapsed && item.hovered
        }
    }

    RowLayout {
        anchors.fill: parent
        spacing: 0

        Rectangle {
            id: sidebar

            readonly property real iconWidth: Theme.size.iconSm + Theme.space.xxs + Theme.space.md * 2
            property real shownWidth: App.sidebarCollapsed ? iconWidth + Theme.space.md * 2 : 200

            Layout.fillHeight: true
            Layout.preferredWidth: shownWidth
            visible: !(window.fullScreen && window.remoteId !== 0)
            color: Theme.color.bgSurface
            clip: true

            Behavior on shownWidth {
                BNumberAnimation {}
            }

            ColumnLayout {
                anchors.fill: parent
                anchors.margins: Theme.space.md
                spacing: Theme.space.xxs

                RowLayout {
                    Layout.fillWidth: true
                    Layout.bottomMargin: Theme.space.md
                    spacing: 0

                    BText {
                        Layout.fillWidth: true
                        Layout.leftMargin: Theme.space.md
                        visible: !App.sidebarCollapsed
                        text: window.title
                        variant: "headline"
                        elide: Text.ElideRight
                    }
                    BButton {
                        Layout.alignment: Qt.AlignHCenter
                        variant: "ghost"
                        iconName: App.sidebarCollapsed ? "chevron-right" : "chevron-left"
                        Accessible.name: App.sidebarCollapsed ? qsTr("Expand the sidebar") : qsTr("Collapse the sidebar")
                        onClicked: App.sidebarCollapsed = !App.sidebarCollapsed
                    }
                }

                Repeater {
                    model: window.pages

                    delegate: SidebarItem {
                        required property var modelData
                        required property int index

                        title: modelData.title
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

                    delegate: SidebarItem {
                        required property int slaveId
                        required property string name
                        required property bool remoteDesktop

                        visible: remoteDesktop && App.role === App.Master
                        title: name
                        iconName: "layout"
                        selected: window.remoteId === slaveId
                        onClicked: App.openRemoteDesktop(slaveId)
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
                    readonly property bool available: remoteDesktop && App.role === App.Master
                    readonly property bool shown: available && window.remoteId === slaveId
                                                  && window.visibility !== Window.Hidden
                                                  && window.visibility !== Window.Minimized
                    // Stays connected for a while after it was shown, so coming back is instant.
                    property bool kept: false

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
                        shown: remote.shown
                        fullScreen: window.fullScreen
                        onFullScreenRequested: (on) => window.setFullScreen(on)
                        onMinimizeRequested: App.minimize(window)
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

    BToastHost {
        id: toasts
        anchors.fill: parent
    }
}
