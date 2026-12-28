import QtQuick

// A binding that calls a function follows what the function reads, through the functions it
// calls: the root's height follows the panel's, which follows the root's.
// expect: Binding loop: panel.height -> root.height -> root.total() -> root.inner() -> panel.height
// expect: Binding loop: badge.width -> root.half() -> badge.width
// qt: Rectangle height
// qt: Rectangle width
Item {
    id: root

    function total(): real {
        return inner() + 4
    }
    function inner(): real {
        return panel.height
    }
    function half(): real {
        return badge.width / 2
    }

    width: 400
    height: total()

    Rectangle {
        id: panel
        width: 10
        height: root.height / 2
    }
    Rectangle {
        id: badge
        width: root.half()
        height: 10
    }
}
