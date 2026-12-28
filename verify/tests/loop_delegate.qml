pragma ComponentBehavior: Bound
import QtQuick

// A Repeater's delegates are children of its parent, which `parent` is in them; a ListView's
// content follows its delegates.
// expect: Binding loop: Rectangle@15.height -> column.height -> column.implicitHeight (its implicit size, as its size isn't set) -> Rectangle@15.height (a positioner's size follows its children)
// expect: Binding loop: Rectangle@26.width -> row.width -> row.implicitWidth (its implicit size, as its size isn't set) -> Rectangle@26.width (a positioner's size follows its children)
// expect: Binding loop: Rectangle@37.height -> list.height -> list.contentHeight -> Rectangle@37.height (a view's content size follows its delegates)
// qt: polish
Item {
    Column {
        id: column
        Repeater {
            model: 2
            Rectangle {
                width: 10
                height: column.height / 4
            }
        }
    }
    Row {
        id: row
        Repeater {
            model: 2
            delegate: Component {
                Rectangle {
                    width: parent.width / 4
                    height: 10
                }
            }
        }
    }
    ListView {
        id: list
        height: list.contentHeight
        model: 2
        delegate: Rectangle {
            width: 10
            height: list.height / 4
        }
    }
}
