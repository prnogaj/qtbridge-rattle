import VerifyLayout

// Kept by verify/layout/check.py. At this size this was wrong:
//   StatCard.qml:26 Text (of Main.qml:198 StatCard) sticks out of StatCard.qml:13 Column (of Main.qml:198 StatCard) sideways
//   StatCard.qml:26 Text (of Main.qml:203 StatCard) sticks out of StatCard.qml:13 Column (of Main.qml:203 StatCard) sideways
//   StatCard.qml:26 Text (of Main.qml:209 StatCard) sticks out of StatCard.qml:13 Column (of Main.qml:209 StatCard) sideways
//   StatCard.qml:26 Text (of Main.qml:215 StatCard) sticks out of StatCard.qml:13 Column (of Main.qml:215 StatCard) sideways
LayoutCase {
    source: "qrc:/qt/qml/life/Main.qml"
    states: "../life_states.qml"
    state: "numbers"
    width: 1100
    height: 820
}
