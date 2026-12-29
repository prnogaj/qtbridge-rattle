// Wrong only at widths that no corner of the range has, so that it takes Z3 to find it.
import QtQuick

Window {
    id: root

    width: 400
    height: 300
    minimumWidth: 400
    minimumHeight: 300
    visible: true

    Rectangle {
        // expect: wrong: between_corners.qml:13 Rectangle sticks out of the window sideways at 7
        x: root.width > 700 && root.width < 720 ? 690 : 0
        width: 100
        height: 100
    }
}
