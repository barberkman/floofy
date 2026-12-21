import QtQuick.Templates as T
import Bites.DesignSystem
import Floofy

// Asked once, on the first start; the role can be changed later on the Settings page.
BDialog {
    id: dialog

    title: qsTr("How will this PC be used?")
    text: qsTr("Choose Master on the PC whose keyboard and mouse you use, and Slave on each PC it should control. You can change this later in Settings.")
    acceptText: qsTr("Continue")
    rejectText: ""
    closePolicy: T.Popup.NoAutoClose
    onAccepted: App.role = roleChoice.currentIndex === 0 ? App.Master : App.Slave

    BSegmentedControl {
        id: roleChoice
        model: [qsTr("Master"), qsTr("Slave")]
    }
}
