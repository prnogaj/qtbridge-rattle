import QtQuick
import QtTest
import life

// Checks that Life's board can be drawn on with the keyboard: it presses keys in a window with only
// the board in it. Run it in the program's place with RB_LOAD_QML (`bazel test //demos/life:all` does;
// the rustc build has no Board.qml in it). Exits 1 on any failure.
Window {
    id: root

    property int failures: 0
    property var board: null

    function check(ok: bool, what: string) {
        if (!ok)
            failures++;
        console.log(ok ? "ok  " : "FAIL", what);
    }

    function press(...keys) {
        for (const key of keys)
            event.keyClick(key, Qt.NoModifier, -1);
    }

    function alive(column: int, row: int): bool {
        return Life.cells.data(Life.cells.index(row * Life.columns + column, 0), Qt.UserRole);
    }

    function run() {
        Life.resize(16, 12);
        Life.clear();
        press(Qt.Key_Tab);
        check(board.activeFocus, "Tab gives the board focus");
        board.cursorColumn = 3;
        board.cursorRow = 2;
        press(Qt.Key_Right, Qt.Key_Down, Qt.Key_Down, Qt.Key_Space);
        check(Life.population === 1 && alive(4, 4), "the arrows move the cursor, and Space sets its cell");
        press(Qt.Key_Left, Qt.Key_Up, Qt.Key_Return);
        check(Life.population === 2 && alive(3, 3), "and so does Enter");
        press(Qt.Key_Return);
        check(Life.population === 1 && !alive(3, 3), "which clears it again");
        for (let i = 0; i < 20; i++)
            press(Qt.Key_Left, Qt.Key_Up);
        press(Qt.Key_Space);
        check(alive(0, 0), "the cursor stops at the edges");

        console.log(failures ? failures + " FAILED" : "ALL PASSED");
        Qt.exit(failures ? 1 : 0);
    }

    width: 400
    height: 300
    visible: true

    Loader {
        anchors.fill: parent
        // The program's own file: its module has no type for it.
        source: "qrc:/qt/qml/life/Board.qml"
        onStatusChanged: {
            if (status === Loader.Error)
                Qt.exit(1);
        }
        onLoaded: {
            root.board = item;
            start.start();
        }

        TestEvent {
            id: event
        }
    }
    Timer {
        id: start
        interval: 200
        onTriggered: {
            try {
                root.run();
            } catch (error) {
                console.log("FAIL", error);
                Qt.exit(1);
            }
        }
    }
}
