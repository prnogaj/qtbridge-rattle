import QtQuick

// A wrapping Text's height follows its width, and here its width follows its height.
// expect: Binding loop: note.height -> note.implicitHeight (its implicit size, as its size isn't set) -> note.width (a wrapping Text's height follows its width) -> note.height
// qt: Text width
Item {
    Text {
        id: note
        width: note.height * 2
        wrapMode: Text.WordWrap
        text: "Some words that wrap"
    }
}
