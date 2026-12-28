import QtQuick

// A Column sizes to its children, and this child fills the Column.
// expect: Binding loop: column.height -> column.implicitHeight (its implicit size, as its size isn't set) -> filler.height (a positioner's size follows its children) -> column.height (anchors.fill)
// expect: Binding loop: column.implicitWidth -> filler.width (a positioner's size follows its children) -> column.width (anchors.fill) -> column.implicitWidth (its implicit size, as its size isn't set)
Item {
    Column {
        id: column

        Rectangle {
            id: filler
            anchors.fill: parent
        }
    }
}
