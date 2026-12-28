pragma ComponentBehavior: Bound

import QtQuick
import counter

// Drives `Counter` (src/main.rt) through every section of qobject!, gadgets in each, then through a
// worker thread: its notifications, its signal and its picture. Prints ALL PASSED, and exits with 1
// if a check fails.

Item {
    id: root

    property var wraps: []
    property int clears: 0
    property int tickNotes: 0
    property var framed: []
    property var rowSizes: []
    property int fails: 0

    function check(ok, what) {
        console.log((ok ? "ok   " : "FAIL ") + what)
        if (!ok) fails++
    }

    function finish() {
        console.log(fails ? "FAILED" : "ALL PASSED")
        Qt.exit(fails ? 1 : 0)
    }

    Connections {
        target: Counter
        function onWrapped(count, label) { root.wraps.push(count + ":" + label) }
        function onCleared() { root.clears++ }
        function onTicksChanged() { root.tickNotes++ }
        function onFramed(frame) { root.framed.push(frame.title + ":" + frame.size.height) }
        function onCounted(ticks, size) {
            root.check(ticks === 5 && Counter.ticks === 5, "counted(int, Size) comes from the thread after its five ticks")
            root.check(size.width === 5 && size.height === 1, "with a gadget the thread made")
            root.check(root.tickNotes >= 1, "the thread's notifications reach QML first")
            picture.source = "image://rattle/counter?1"
        }
    }

    // A gadget in a list model's role.
    Repeater {
        model: Counter.sizes

        Item {
            required property var size
            Component.onCompleted: root.rowSizes.push(size.width + "x" + size.height)
        }
    }

    Image {
        id: picture
        cache: false
        onStatusChanged: {
            if (status === Image.Ready) {
                root.check(sourceSize.width === 4 && sourceSize.height === 2, "the thread's picture loads, 4 x 2")
                root.finish()
            } else if (status === Image.Error) {
                root.check(false, "the thread's picture loads")
                root.finish()
            }
        }
    }

    Timer {
        interval: 10000
        running: true
        onTriggered: {
            root.check(false, "the thread finishes within 10 s")
            root.finish()
        }
    }

    Component.onCompleted: {
        check(Counter.count === 0 && Counter.step === 1 && Counter.label === "start", "initial properties")
        Counter.step = 4
        check(Counter.step === 4, "a written int property reads back")
        Counter.label = "zażółć"
        check(Counter.label === "zażółć", "a written string property reads back, UTF-8 intact")
        Counter.bump(); Counter.bump()
        check(Counter.count === 8 && Counter.ratio === 2.0, "bump uses the step; ratio is a double")
        Counter.bump()
        check(Counter.count === 2, "bump wraps at 10")
        check(wraps.length === 1 && wraps[0] === "2:zażółć", "wrapped(int, string) carries both arguments")
        check(Counter.add(5) === 7 && Counter.count === 7, "add(int) -> int returns and changes")
        check(Counter.greet("qml", false) === "hello, qml", "greet(string, bool) -> string")
        check(Counter.greet("qml", true) === "HELLO, QML", "and its bool argument")
        check(Counter.half(5) === 2.5, "half(double) -> double")
        Counter.clear()
        check(Counter.count === 0 && clears === 1, "a signal with no arguments")
        check(Counter.ticks === 0, "ticks starts at 0")

        // Gadgets
        check(Counter.frame.title === "none" && Counter.frame.size.width === 0 && Counter.frame.scale === 1.0
              && Counter.frame.shown === false, "a gadget property, with a gadget in it")
        Counter.frame.title = "first"
        check(Counter.frame.title === "first", "a field written in QML goes through the property's setter")
        check(framed.length === 1 && framed[0] === "first:0", "which emits framed(Frame), the gadget whole")
        Counter.frame.size.height = 3
        check(Counter.frame.size.height === 3 && Counter.frame.title === "first", "a field of a gadget in a gadget")
        check(framed.length === 2 && framed[1] === "first:3", "goes through the setter too")
        const frame = Counter.frame
        frame.size = Counter.sized(7, 8)
        Counter.frame = frame
        check(Counter.frame.size.width === 7 && Counter.frame.title === "first", "a gadget in a gadget, written whole")
        Counter.frame.scale = 1.5
        Counter.frame.shown = true
        check(Counter.frame.scale === 1.5 && Counter.frame.shown === true, "double and bool fields")
        const size = Counter.sized(4, 5)
        check(size.width === 4 && size.height === 5, "a method returns a gadget")
        check(Counter.area(size) === 20, "and takes one")
        size.width = 6
        check(Counter.area(size) === 30, "which QML changed")
        check(Counter.sized(1, 2) === Counter.sized(1, 2) && Counter.sized(1, 2) !== Counter.sized(1, 3),
              "=== compares gadgets field by field")
        check(rowSizes.join() === "1x2,2x2", "a list model's role holds a gadget")
        Counter.countUp(5) // onCounted goes on
    }
}
