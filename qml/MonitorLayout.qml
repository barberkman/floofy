pragma ComponentBehavior: Bound
import QtQuick
import Bites.DesignSystem
import Floofy

// This PC's monitors and the slaves' screens, drawn to scale like Windows display settings.
// A slave's screen can be dragged; when released it snaps against the nearest edge. The
// cursor crosses between PCs wherever two screens touch. A slave that shares this PC's main
// display is named on that display instead of having a screen of its own, and a remote desktop
// is not here at all.
Item {
    id: view

    readonly property rect bounds: App.layoutBounds
    readonly property real margin: Theme.space.xl
    // Layout pixels to view pixels, so that everything fits.
    readonly property real factor: Math.min((width - 2 * margin) / Math.max(bounds.width, 1),
                                            (height - 2 * margin) / Math.max(bounds.height, 1))
    readonly property real originX: (width - bounds.width * factor) / 2
    readonly property real originY: (height - bounds.height * factor) / 2

    implicitHeight: 260

    Repeater {
        model: App.monitors

        delegate: Rectangle {
            id: monitor

            required property var modelData
            required property int index
            readonly property string pcName: App.monitors.length > 1 ? qsTr("This PC %1").arg(index + 1) : qsTr("This PC")
            readonly property bool shared: App.sharedSlaveName.length > 0 && modelData.x === 0 && modelData.y === 0

            x: view.originX + (monitor.modelData.x - view.bounds.x) * view.factor
            y: view.originY + (monitor.modelData.y - view.bounds.y) * view.factor
            width: monitor.modelData.width * view.factor
            height: monitor.modelData.height * view.factor
            radius: Theme.radius.sm
            color: Theme.color.fillSecondary
            border.width: Theme.size.strokeHairline
            border.color: Theme.color.border

            BText {
                anchors.centerIn: parent
                width: parent.width - Theme.space.sm * 2
                horizontalAlignment: Text.AlignHCenter
                text: monitor.shared ? qsTr("%1 / %2").arg(monitor.pcName).arg(App.sharedSlaveName) : monitor.pcName
                variant: "callout"
                color: Theme.color.labelSecondary
                elide: Text.ElideRight
            }
        }
    }

    Repeater {
        model: App.slaves

        delegate: Rectangle {
            id: slave

            required property int slaveId
            required property string name
            required property bool connected
            required property int screenX
            required property int screenY
            required property int screenWidth
            required property int screenHeight
            required property bool beside

            // How far it has been dragged from its place, in view pixels.
            property point dragged: Qt.point(0, 0)

            x: view.originX + (slave.screenX - view.bounds.x) * view.factor + slave.dragged.x
            y: view.originY + (slave.screenY - view.bounds.y) * view.factor + slave.dragged.y
            z: drag.active ? 1 : 0
            visible: slave.beside
            width: slave.screenWidth * view.factor
            height: slave.screenHeight * view.factor
            radius: Theme.radius.sm
            color: slave.connected ? Theme.color.accentSubtle : Theme.color.fillTertiary
            border.width: Theme.size.strokeHairline
            border.color: slave.connected || drag.active ? Theme.color.accent : Theme.color.border

            Accessible.name: qsTr("Screen of %1; drag to place it").arg(slave.name)

            BText {
                anchors.centerIn: parent
                width: parent.width - Theme.space.sm * 2
                horizontalAlignment: Text.AlignHCenter
                text: slave.name
                variant: "callout"
                color: slave.connected ? Theme.color.accentText : Theme.color.labelSecondary
                elide: Text.ElideRight
            }

            HoverHandler {
                cursorShape: drag.active ? Qt.ClosedHandCursor : Qt.OpenHandCursor
            }

            DragHandler {
                id: drag

                target: null
                onActiveTranslationChanged: {
                    if (active)
                        slave.dragged = Qt.point(activeTranslation.x, activeTranslation.y)
                }
                onActiveChanged: {
                    if (active)
                        return
                    App.moveSlave(slave.slaveId,
                                  Math.round(slave.screenX + slave.dragged.x / view.factor),
                                  Math.round(slave.screenY + slave.dragged.y / view.factor))
                    slave.dragged = Qt.point(0, 0)
                }
            }
        }
    }
}
