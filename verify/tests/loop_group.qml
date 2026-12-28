import QtQuick

// A font size that follows the size of the text in that font.
// expect: Binding loop: title.font -> title.font.pixelSize -> title.implicitWidth -> title.font (a Text's size follows its text and font)
// qt: Text font.pixelSize
Item {
    Text {
        id: title
        font.pixelSize: title.implicitWidth / 10
        text: "Title"
    }
}
