// 605 / 55 is 11, which rounded arithmetic would have just below it, and floor then one less.
import QtQuick

Window {
    id: root

    width: 605
    height: 200
    minimumWidth: 605
    minimumHeight: 200
    visible: true

    Rectangle {
        width: Math.floor(root.width / 55) * 50
        height: 20
    }
}
