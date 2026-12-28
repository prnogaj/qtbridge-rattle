import QtQuick

// A component made of another.
Item {
    id: pair

    implicitHeight: first.height

    Card {
        id: first
        width: pair.width
        text: "Some words that wrap"
    }
}
