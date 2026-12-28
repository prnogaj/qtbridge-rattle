pragma ComponentBehavior: Bound
import QtQuick

// A Loader without a size takes its item's; with one, it sizes the item.
// expect: Binding loop: Rectangle@13.width -> loader.width -> loader.implicitWidth (its implicit size, as its size isn't set) -> Rectangle@13.width (a Loader's implicit size follows its item)
// expect: Binding loop: item.height -> sized.height (a Loader with a size of its own sizes its item) -> sized.implicitHeight -> item.implicitHeight (a Loader's implicit size follows its item) -> item.height
// qt: Loader height
// qt: Rectangle width
Item {
    Loader {
        id: loader
        sourceComponent: Component {
            Rectangle {
                width: parent.width / 2
                height: 10
            }
        }
    }
    Loader {
        id: sized
        height: sized.implicitHeight
        sourceComponent: Rectangle {
            id: item
            implicitHeight: item.height / 2
        }
    }
}
