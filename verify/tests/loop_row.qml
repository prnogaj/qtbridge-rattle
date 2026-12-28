import QtQuick

// A Row sizes to its children, and this child sizes to the Row.
// expect: Binding loop: cell.width -> row.width -> row.implicitWidth (its implicit size, as its size isn't set) -> cell.width (a positioner's size follows its children)
// qt: silent, as a Row takes its new size only when it is next laid out
Item {
    Row {
        id: row

        Rectangle {
            id: cell
            width: row.width / 2
            height: 10
        }
    }
}
