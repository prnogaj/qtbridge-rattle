pragma ComponentBehavior: Bound
import QtQuick
import common
import life

// The grid of cells. Each cell reads the `alive`, `age` and `trail` roles of Life.cells.
Item {
    id: root

    property bool animate: true
    // The distance from one cell to the next, and the gap on each side of a cell's square.
    readonly property real cell: Math.max(4, Math.floor(Math.min(width / Life.columns, height / Life.rows)))
    readonly property real gap: Math.max(1, cell * 0.09)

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
