import QtQuick
import QtQuick.Layouts
import QtQuick.Templates as T
import Bites.DesignSystem
import Floofy

// A slave's screen. While the window has the focus, the whole keyboard belongs to the slave.
T.ApplicationWindow {
    id: window

    required property int slaveId
    required property string slaveName
    readonly property bool fullScreen: visibility === Window.FullScreen

    width: 1280
    height: 760
    minimumWidth: 480
    minimumHeight: 320
    visible: true
    title: qsTr("%1 \u2013 Floofy").arg(slaveName)
    color: Theme.color.bgCanvas
    locale: Qt.locale("en_US")
    transientParent: null // it goes its own way, whatever the main window does
    onClosing: App.closeRemoteDesktop(slaveId)

    Connections {
        target: App

        function onRemoteDesktopRequested(id: int) {
            if (id !== window.slaveId)
                return
            if (window.visibility === Window.Minimized)
                window.showNormal()
            window.raise()
            window.requestActivate()
        }
    }

    // In full screen it hides, and slides in when the cursor rests at the top edge. A pane, so what
    // happens on it does not reach the slave.
    T.Pane {
        id: bar

        property bool open: true

        width: window.fullScreen ? Math.min(parent.width, 560) : parent.width
        height: barRow.implicitHeight + Theme.space.xs * 2
        x: (parent.width - width) / 2
        y: open ? 0 : -height
        z: 1
        background: Rectangle {
            color: Theme.color.bgSurface
        }

        Behavior on y {
            enabled: window.fullScreen
            BNumberAnimation {}
        }

        HoverHandler {
            id: barHover
            blocking: true
        }

        RowLayout {
            id: barRow

            anchors.fill: parent
            anchors.leftMargin: Theme.space.lg
            anchors.rightMargin: Theme.space.sm
            anchors.topMargin: Theme.space.xs
            anchors.bottomMargin: Theme.space.xs
            spacing: Theme.space.sm

            BText {
                Layout.fillWidth: true
                text: window.slaveName
                variant: "callout"
                elide: Text.ElideRight
            }
            BText {
                visible: screen.status === RemoteScreen.Showing && screen.framesPerSecond > 0
                text: qsTr("%1 fps \u00b7 %2 ms").arg(screen.framesPerSecond).arg(screen.delay.toFixed(0))
                variant: "footnote"
                color: Theme.color.labelSecondary
            }
            BButton {
                visible: window.fullScreen
                size: "sm"
                variant: "ghost"
                iconName: "minus"
                Accessible.name: qsTr("Minimize")
                onClicked: window.showMinimized()
            }
            BButton {
                size: "sm"
                variant: "ghost"
                text: window.fullScreen ? qsTr("Exit full screen") : qsTr("Full screen")
                onClicked: window.fullScreen ? window.showNormal() : window.showFullScreen()
            }
            BButton {
                visible: window.fullScreen
                size: "sm"
                variant: "ghost"
                iconName: "close"
                Accessible.name: qsTr("Close")
                onClicked: window.close()
            }
        }
    }

    Timer {
        interval: 400
        running: window.fullScreen && (bar.open ? !barHover.hovered && !screen.atTopEdge : screen.atTopEdge)
        onTriggered: bar.open = !bar.open
    }
    onFullScreenChanged: bar.open = true

    RemoteScreen {
        id: screen

        anchors.fill: parent
        anchors.topMargin: window.fullScreen ? 0 : bar.height
        slaveId: window.slaveId
        focused: window.active
        paused: window.visibility === Window.Minimized
    }

    // What there is to say while there is no picture, or only an old one.
    Rectangle {
        anchors.centerIn: screen
        visible: screen.status !== RemoteScreen.Showing
        width: Math.min(messageText.implicitWidth, screen.width * 0.8, 520) + Theme.space.xl * 2
        height: messageText.implicitHeight + Theme.space.lg * 2
        radius: Theme.radius.lg
        color: Theme.color.bgElevated
        border.width: Theme.size.strokeHairline
        border.color: Theme.color.border

        BText {
            id: messageText

            anchors.centerIn: parent
            width: parent.width - Theme.space.xl * 2
            horizontalAlignment: Text.AlignHCenter
            wrapMode: Text.WordWrap
            text: {
                switch (screen.status) {
                case RemoteScreen.Protected:
                    return qsTr("%1 shows a UAC prompt or its lock screen. To see and use those from here, turn on \u201cPrograms that run as administrator\u201d in Floofy's settings on %1.").arg(window.slaveName)
                case RemoteScreen.NoDisplay:
                    return qsTr("%1 has no display that is on, so there is nothing to show.").arg(window.slaveName)
                case RemoteScreen.Failed:
                    return qsTr("The screen of %1 cannot be shown: Windows cannot capture it, or the video cannot be encoded or decoded.").arg(window.slaveName)
                default:
                    return qsTr("Connecting to %1\u2026").arg(window.slaveName)
                }
            }
        }
    }
}
