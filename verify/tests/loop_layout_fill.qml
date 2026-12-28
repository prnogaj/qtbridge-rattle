import QtQuick
import QtQuick.Layouts

// A layout gives a filling child the room its siblings' hints leave, so the field's width follows
// the label's implicit width, even with the layout's size set.
// expect: Binding loop: field.width -> row.implicitWidth (a layout sizes its children from its size and their hints) -> name.implicitWidth (a layout's implicit size follows its children's size hints) -> name.text (a Text's size follows its text and font) -> field.width
// qt: polish
Item {
    id: root

    width: 300
    height: 40

    RowLayout {
        id: row
        anchors.fill: parent

        Text {
            id: name
            text: "w " + field.width
        }
        Rectangle {
            id: field
            implicitHeight: 20
            Layout.fillWidth: true
        }
    }
}
