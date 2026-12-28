import QtQuick
import QtQuick.Layouts

// A layout's implicit size follows its children's size hints: a child's implicit width, or its
// Layout.preferredHeight. Without a size of its own, the layout takes its implicit size.
// expect: Binding loop: caption.implicitWidth -> caption.text (a Text's size follows its text and font) -> column.width -> column.implicitWidth (its implicit size, as its size isn't set) -> caption.implicitWidth (a layout's implicit size follows its children's size hints)
// expect: Binding loop: bar.Layout.preferredHeight -> column.height -> column.implicitHeight (its implicit size, as its size isn't set) -> bar.Layout.preferredHeight (a layout's implicit size follows its children's size hints)
// qt: silent, as a layout takes its new size only when it is next laid out
Item {
    ColumnLayout {
        id: column

        Text {
            id: caption
            text: "width " + column.width
        }
        Rectangle {
            id: bar
            implicitWidth: 20
            Layout.preferredHeight: column.height / 4
        }
    }
}
