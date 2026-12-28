import QtQuick

// Inside Card.qml the implicit height follows the width and the text; here they follow it back.
// CardPair.qml passes that on, one file further.
// expect: Binding loop: card.height -> card.implicitHeight (its implicit size, as its size isn't set) -> card.width (inside Card) -> card.height
// expect: Binding loop: titled.height -> titled.implicitHeight (its implicit size, as its size isn't set) -> titled.text (inside Card) -> titled.height
// expect: Binding loop: pair.implicitHeight -> pair.width (inside CardPair) -> pair.implicitHeight
// expect: Binding loop: called.area() -> called.width (inside Card) -> called.area()
// qt: Card implicitHeight
// qt: Card width
// qt: CardPair width
Item {
    Card {
        id: card
        width: card.height * 2
        text: "Some words that wrap"
    }
    Card {
        id: titled
        width: 60
        text: "height " + titled.height
    }
    CardPair {
        id: pair
        width: pair.implicitHeight
    }
    Card {
        id: called
        width: called.area() / 20
    }
}
