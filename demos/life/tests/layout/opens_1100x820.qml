import VerifyLayout

// Kept by verify/layout/check.py. At this size this was wrong:
//   Main.qml:128 Rectangle sticks out of Main.qml:120 RowLayout up or down
//   Main.qml:180 ColumnLayout sticks out of Main.qml:120 RowLayout up or down
LayoutCase {
    source: "qrc:/qt/qml/life/Main.qml"
    width: 1100
    height: 820
}
