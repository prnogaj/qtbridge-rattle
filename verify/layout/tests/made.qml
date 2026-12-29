// An item that is made and destroyed as the size changes.
import QtQuick

Window {
    id: root

    width: 400
    height: 300
    minimumWidth: 400
    minimumHeight: 300
    visible: true

    Loader {
        active: root.width < 500
        // expect: not proved: made.qml:16 Rectangle shows at some sizes and not at others
        sourceComponent: Rectangle {
            width: 50
            height: 50
        }
    }
}
