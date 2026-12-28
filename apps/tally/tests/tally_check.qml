import QtQuick
import tally

// Drives `Tally` as qml/Main.qml would. It prints ALL PASSED, and exits with 1 if a check fails.
Item {
    id: root

    property int doubled: Tally.count * 2
    property int changes: 0
    property int seenInHandler: -1

    Connections {
        target: Tally

        // Reads back, in the middle of the notification that a call delivers.
        function onCountChanged() {
            root.changes++;
            root.seenInHandler = Tally.count;
        }
    }

    Component.onCompleted: {
        let fails = 0
        function check(ok, what) {
            console.log((ok ? "ok   " : "FAIL ") + what)
            if (!ok) fails++
        }
        check(Tally.count === 0 && !Tally.full, "starts empty")
        Tally.add(30)
        check(Tally.count === 30, "add(30)")
        check(root.changes === 1 && root.seenInHandler === 30, "countChanged comes before add returns")
        check(root.doubled === 60, "a binding follows")
        Tally.add(-5)
        check(Tally.count === 30, "a negative number adds nothing")
        Tally.add(2147483647)
        check(Tally.count === 100 && Tally.full, "the largest int fills it to the limit")
        Tally.add(-2147483648)
        check(Tally.count === 100, "the smallest int adds nothing")
        Tally.clear()
        check(Tally.count === 0 && !Tally.full, "clear")
        let refused = false
        // qmllint disable read-only-property
        try { Tally.count = 5 } catch (error) { refused = true }
        // qmllint enable read-only-property
        check(refused && Tally.count === 0, "count is read-only")
        function forever() { return forever() + 1 }
        let caught = false
        try { forever() } catch (error) { caught = error instanceof RangeError }
        check(caught, "endless recursion is still a RangeError")
        for (let i = 0; i < 20000; i++) Tally.count
        check(true, "20000 reads")
        Qt.callLater(() => {
            Tally.add(1)
            check(Tally.count === 1, "answers from the event loop too")
            console.log(fails ? "FAILED" : "ALL PASSED")
            Qt.exit(fails ? 1 : 0)
        })
    }
}
