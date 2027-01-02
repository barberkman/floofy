import QtQuick
import QtQuick.Layouts
import QtQuick.Templates as T
import QmlDesignSystem
import Floofy

// A slave's screen. While the picture has the focus, the whole keyboard belongs to the slave.
Item {
    id: page

    required property int slaveId
    required property string slaveName
    // How its screen is shown until the user picks another way in the bar.
    required property int defaultMode
    // Someone can see this page; otherwise the slave makes no pictures.
    required property bool shown
    // The window fills the display, with nothing but this page.
    required property bool fullScreen

    signal fullScreenRequested(bool on)
    signal minimizeRequested()
    signal closeRequested() // disconnect, and show a page again
    // The desktop should fit the window, but the slave has no virtual display, or could not use it.
    signal displayMissing()
    signal displayFailed()

    // The keyboard goes to the slave right away, as with a window that has just been opened.
    onShownChanged: {
        if (shown)
            screen.forceActiveFocus()
    }
    Component.onCompleted: {
        if (shown)
            screen.forceActiveFocus()
    }
    onFullScreenChanged: {
        bar.open = true
        screen.forceActiveFocus()
    }

    // In full screen it hides, and slides in when the cursor rests at the top edge. A pane, so what
    // happens on it does not reach the slave.
    T.Pane {
        id: bar

        property bool open: true

        width: page.fullScreen ? Math.min(parent.width, 760) : parent.width
        height: barRow.implicitHeight + Theme.space.xs * 2
        x: (parent.width - width) / 2
        y: open ? 0 : -height
        z: 1
        background: Rectangle {
            color: Theme.color.surface
        }

        Behavior on y {
            enabled: page.fullScreen
            DsNumberAnimation {}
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

            DsText {
                text: page.slaveName
                variant: "small"
            }
            DsText {
                Layout.fillWidth: true
                text: screen.status !== RemoteScreen.Showing ? ""
                    : screen.focused ? qsTr("Your keyboard is on %1").arg(page.slaveName)
                    : qsTr("Click the picture to type on %1").arg(page.slaveName)
                variant: "caption"
                color: screen.focused ? Theme.color.accentText : Theme.color.textMuted
                elide: Text.ElideRight
            }
            DsText {
                visible: screen.status === RemoteScreen.Showing && screen.framesPerSecond > 0
                text: qsTr("%1 fps \u00b7 %2 ms").arg(screen.framesPerSecond).arg(screen.delay.toFixed(0))
                variant: "caption"
                color: Theme.color.textMuted
            }
            DsButton {
                id: modeButton

                visible: screen.status === RemoteScreen.Showing
                size: "sm"
                variant: "ghost"
                iconName: "monitor"
                text: qsTr("Display")
                onClicked: modeMenu.open()

                DsMenu {
                    id: modeMenu

                    // What it looks like now, which is not always what was picked.
                    readonly property int shownMode: screen.displayStatus === RemoteScreen.DisplayNotInstalled
                                                     ? RemoteScreen.OwnScreen : screen.mode

                    function pick(mode: int) {
                        screen.mode = mode
                        screen.forceActiveFocus()
                    }

                    x: modeButton.width - width
                    y: modeButton.height + Theme.space.xs

                    DsMenuItem {
                        T.ButtonGroup.group: modeGroup
                        checkable: true
                        checked: modeMenu.shownMode === RemoteScreen.FitAlone
                        enabled: screen.displayStatus !== RemoteScreen.DisplayNotInstalled
                        text: qsTr("Fit the window, its monitor off")
                        onTriggered: modeMenu.pick(RemoteScreen.FitAlone)
                    }
                    DsMenuItem {
                        T.ButtonGroup.group: modeGroup
                        checkable: true
                        checked: modeMenu.shownMode === RemoteScreen.FitBeside
                        enabled: screen.displayStatus !== RemoteScreen.DisplayNotInstalled
                        text: qsTr("Fit the window, its monitor on")
                        onTriggered: modeMenu.pick(RemoteScreen.FitBeside)
                    }
                    DsMenuItem {
                        T.ButtonGroup.group: modeGroup
                        checkable: true
                        checked: modeMenu.shownMode === RemoteScreen.OwnScreen
                        text: qsTr("Its own screen size")
                        onTriggered: modeMenu.pick(RemoteScreen.OwnScreen)
                    }
                    DsMenuSeparator {
                        visible: modeNote.visible
                    }
                    // Why the first two cannot be picked. It wraps to the width of the entries.
                    Item {
                        id: modeNote

                        visible: screen.displayStatus === RemoteScreen.DisplayNotInstalled
                        height: visible ? noteText.implicitHeight + Theme.space.xs + Theme.space.sm : 0

                        DsText {
                            id: noteText

                            x: Theme.space.md
                            y: Theme.space.xs
                            width: parent.width - Theme.space.md * 2
                            text: qsTr("To fit the window, turn on \u201cVirtual display\u201d in Floofy's settings on %1.").arg(page.slaveName)
                            variant: "caption"
                            color: Theme.color.textMuted
                            wrapMode: Text.WordWrap
                        }
                    }
                }
                T.ButtonGroup {
                    id: modeGroup
                }
            }
            DsButton {
                visible: page.fullScreen
                size: "sm"
                variant: "ghost"
                iconName: "minus"
                Accessible.name: qsTr("Minimize")
                onClicked: page.minimizeRequested()
            }
            DsButton {
                size: "sm"
                variant: "ghost"
                text: page.fullScreen ? qsTr("Exit full screen") : qsTr("Full screen")
                onClicked: page.fullScreenRequested(!page.fullScreen)
            }
            DsButton {
                id: closeButton

                size: "sm"
                variant: "ghost"
                iconName: "x"
                Accessible.name: qsTr("Close the remote desktop")
                onClicked: page.closeRequested()

                DsToolTip {
                    y: closeButton.height + Theme.space.xs // the bar is at the window's top edge
                    visible: closeButton.hovered
                    text: closeButton.Accessible.name
                }
            }
        }
    }

    Timer {
        interval: 400
        running: page.fullScreen && (bar.open ? !barHover.hovered && !modeMenu.visible && !screen.atTopEdge : screen.atTopEdge)
        onTriggered: bar.open = !bar.open
    }

    RemoteScreen {
        id: screen

        anchors.fill: parent
        anchors.topMargin: page.fullScreen ? 0 : bar.height
        slaveId: page.slaveId
        mode: page.defaultMode
        focused: activeFocus && Window.active
        paused: !page.shown
        onDisplayStatusChanged: {
            if (displayStatus === RemoteScreen.DisplayNotInstalled && mode !== RemoteScreen.OwnScreen)
                page.displayMissing()
            else if (displayStatus === RemoteScreen.DisplayFailed)
                page.displayFailed()
        }
    }

    // What there is to say while there is no picture, or only an old one.
    Rectangle {
        anchors.centerIn: screen
        visible: screen.status !== RemoteScreen.Showing
        width: Math.min(messageText.implicitWidth, screen.width * 0.8, 520) + Theme.space.xl * 2
        height: messageText.implicitHeight + Theme.space.lg * 2
        radius: Theme.radius.lg
        color: Theme.color.raised
        border.width: Theme.size.hairline
        border.color: Theme.color.border

        DsText {
            id: messageText

            anchors.centerIn: parent
            width: parent.width - Theme.space.xl * 2
            horizontalAlignment: Text.AlignHCenter
            wrapMode: Text.WordWrap
            text: {
                switch (screen.status) {
                case RemoteScreen.Protected:
                    return qsTr("%1 shows its lock screen or a UAC prompt, and cannot show that here. If it is a Windows PC, turn on \u201cPrograms that run as administrator\u201d in Floofy's settings there. Otherwise, unlock it there.").arg(page.slaveName)
                case RemoteScreen.NoDisplay:
                    return qsTr("%1 has no display that is on, so there is nothing to show.").arg(page.slaveName)
                case RemoteScreen.Failed:
                    return qsTr("The screen of %1 cannot be shown: it cannot be captured, or the video cannot be encoded or decoded. If it is a Mac, allow \u201cScreen Recording\u201d for Floofy there.").arg(page.slaveName)
                default:
                    return qsTr("Connecting to %1\u2026").arg(page.slaveName)
                }
            }
        }
    }
}
