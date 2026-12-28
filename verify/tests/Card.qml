import QtQuick

// A component that the tests use: its height follows its width, through the text that wraps in it.
Item {
    id: card

    property alias text: label.text
    property real padding: 4

    function area(): real {
        return card.width * 10
    }

    implicitHeight: label.implicitHeight + 2 * card.padding

    Text {
        id: label
        x: card.padding
        width: card.width - 2 * card.padding
        wrapMode: Text.WordWrap
    }
}
