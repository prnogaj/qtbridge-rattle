pragma ComponentBehavior: Bound
import QtQuick
import common
import life

// The grid of cells. Each cell reads the `alive`, `age` and `trail` roles of Life.cells. Tab gives it
// focus: the arrow keys then move a cursor, and Space or Enter toggles the cell under it.
Item {
    id: root

    property bool animate: true
    // The distance from one cell to the next, and the gap on each side of a cell's square.
    readonly property real cell: Math.max(4, Math.floor(Math.min(width / Life.columns, height / Life.rows)))
    readonly property real gap: Math.max(1, cell * 0.09)

    // The cursor's cell, for the keyboard.
    property int cursorColumn: Math.floor(Life.columns / 2)
    property int cursorRow: Math.floor(Life.rows / 2)

    component Cell: Rectangle {
        required property bool alive
        required property int age
        required property int trail

        width: root.cell - 2 * root.gap
        height: width
        radius: width * 0.32
        color: root.cellColor(alive, age, trail)
        scale: alive ? 1 : 0.72

        Behavior on color {
            enabled: root.animate
            ColorAnimation { duration: 140 }
        }
        Behavior on scale {
            enabled: root.animate
            NumberAnimation { duration: 160; easing.type: Easing.OutBack }
        }
    }

    function cellColor(alive: bool, age: int, trail: int): color {
        if (alive) {
            if (age <= 1)
                return Theme.mint;
            if (age <= 4)
                return Theme.sky;
            if (age <= 16)
                return Theme.violet;
            return Theme.indigo;
        }
        if (trail > 0)
            return Qt.rgba(Theme.mint.r, Theme.mint.g, Theme.mint.b, 0.30 * (1 - trail / 12));
        return Theme.cellEmpty;
    }

    // Moves the cursor, which stays on the grid.
    function move(columns: int, rows: int) {
        cursorColumn = Math.max(0, Math.min(Life.columns - 1, cursorColumn + columns));
        cursorRow = Math.max(0, Math.min(Life.rows - 1, cursorRow + rows));
    }

    function toggleCursor() {
        move(0, 0); // onto the grid, if that has shrunk
        Life.toggle(cursorRow * Life.columns + cursorColumn);
    }

    activeFocusOnTab: true

    Keys.onLeftPressed: move(-1, 0)
    Keys.onRightPressed: move(1, 0)
    Keys.onUpPressed: move(0, -1)
    Keys.onDownPressed: move(0, 1)
    Keys.onSpacePressed: toggleCursor()
    Keys.onReturnPressed: toggleCursor()
    Keys.onEnterPressed: toggleCursor()

    Grid {
        id: grid

        anchors.centerIn: parent
        columns: Life.columns
        spacing: 2 * root.gap

        Repeater {
            id: cells

            model: Life.cells

            delegate: Cell {}
        }
    }

    Rectangle {
        visible: root.activeFocus
        x: grid.x + root.cursorColumn * root.cell - root.gap
        y: grid.y + root.cursorRow * root.cell - root.gap
        width: root.cell
        height: root.cell
        radius: width * 0.32
        color: "transparent"
        border.color: Theme.text
        border.width: 2
    }

    // Click toggles a cell; dragging paints with the state the first cell took.
    MouseArea {
        property bool paintAlive: true
        property int last: -1

        // The cell under a point of the grid, counting half of each gap to the cell beside it.
        function indexAt(x: real, y: real): int {
            const col = Math.floor((x + root.gap) / root.cell), row = Math.floor((y + root.gap) / root.cell);
            if (col < 0 || row < 0 || col >= Life.columns || row >= Life.rows)
                return -1;
            return row * Life.columns + col;
        }

        anchors.fill: grid
        cursorShape: Qt.CrossCursor

        onPressed: mouse => {
            const i = indexAt(mouse.x, mouse.y);
            if (i < 0)
                return;
            paintAlive = !(cells.itemAt(i) as Cell).alive;
            Life.paint(i, paintAlive);
            last = i;
        }
        onPositionChanged: mouse => {
            const i = indexAt(mouse.x, mouse.y);
            if (i >= 0 && i !== last) {
                Life.paint(i, paintAlive);
                last = i;
            }
        }
        onReleased: last = -1
    }
}
