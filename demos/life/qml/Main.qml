pragma ComponentBehavior: Bound
import QtQuick
import QtQuick.Layouts
import common
import life

// Conway's Game of Life. The rules run in Rattle (`Life`, from src/main.rt); this file only draws.
Window {
    id: root

    property bool playing: false
    property var history: []   // the population of recent generations
    property string toast: ""
    property color toastColor: Theme.mint
    // Whether the grid has been fitted to the board, which happens once, when the board has a size.
    property bool fitted: false

    function record() {
        if (Life.generation === 0)
            history = [Life.population];
        else
            history = history.concat([Life.population]).slice(-160);
    }

    function showToast(message: string, tint: color) {
        toast = message;
        toastColor = tint;
        toastTimer.restart();
    }

    width: 1400
    height: 920
    minimumWidth: 1100
    minimumHeight: 920
    visible: true
    title: "Game of Life · Rattle × Qt Quick"
    color: Theme.background

    // Once the board has its size, fit the grid to it at about 15 px a cell, and start with the glider gun.
    Timer {
        id: fitTimer

        interval: 60
        onTriggered: {
            if (root.fitted || board.width < 120 || board.height < 120)
                return;
            root.fitted = true;
            Life.resize(Math.floor(board.width / 15), Math.floor(board.height / 15));
            Life.place("gun");
            root.record();
            if (Qt.application.arguments.indexOf("--autoplay") >= 0)
                root.playing = true;
        }
    }

    Connections {
        target: Life

        function onGenerationChanged() {
            root.record();
        }
        function onPopulationChanged() {
            if (Life.generation === 0)
                root.record();
        }
        function onExtinct(generation) {
            root.playing = false;
            root.showToast("Life went extinct at generation " + generation, Theme.rose);
        }
        function onSettled(generation, period) {
            root.showToast(period === 1 ? "Settled into a still life at generation " + generation
                                        : "Settled into a period-" + period + " oscillation at generation " + generation,
                           Theme.amber);
        }
    }

    Timer {
        interval: 1000 / speed.value
        running: root.playing
        repeat: true
        onTriggered: Life.step()
    }

    Timer {
        id: toastTimer

        interval: 3200
        onTriggered: root.toast = ""
    }

    // Off while a button or the board has focus, so that Space presses it or toggles a cell.
    Shortcut {
        sequence: "Space"
        enabled: !(root.activeFocusItem as PillButton) && !board.activeFocus
        onActivated: root.playing = !root.playing
    }
    Shortcut {
        sequence: "S"
        onActivated: {
            root.playing = false;
            Life.step();
        }
    }
    Shortcut {
        sequence: "R"
        onActivated: Life.randomize(density.value / 100)
    }
    Shortcut {
        sequence: "C"
        onActivated: {
            root.playing = false;
            Life.clear();
        }
    }

    Backdrop {
        anchors.fill: parent
    }

    RowLayout {
        anchors {
            fill: parent
            margins: 24
        }
        spacing: 24

        // ---- The board ----
        Rectangle {
            radius: Theme.radius
            color: "#0d1324"
            border.color: Theme.cardBorder
            Layout.fillWidth: true
            Layout.fillHeight: true

            Board {
                id: board

                anchors {
                    fill: parent
                    margins: 20
                }
                animate: speed.value <= 24
                onWidthChanged: fitTimer.restart()
                onHeightChanged: fitTimer.restart()
            }

            // A note when the pattern dies out or settles.
            Rectangle {
                anchors {
                    horizontalCenter: parent.horizontalCenter
                    top: parent.top
                    topMargin: root.toast ? 22 : -height
                }
                width: toastText.implicitWidth + 40
                height: 42
                radius: 21
                color: "#0b1122"
                border.color: root.toastColor
                opacity: root.toast ? 1 : 0

                Behavior on anchors.topMargin { NumberAnimation { duration: 260; easing.type: Easing.OutCubic } }
                Behavior on opacity { NumberAnimation { duration: 200 } }

                Text {
                    id: toastText

                    anchors.centerIn: parent
                    text: root.toast
                    textFormat: Text.PlainText
                    color: root.toastColor
                    font {
                        pixelSize: 14
                        weight: Font.DemiBold
                    }
                }
            }
        }

        // ---- The side panel ----
        ColumnLayout {
            spacing: 14
            Layout.preferredWidth: 360
            Layout.maximumWidth: 360
            Layout.fillHeight: true

            Masthead {
                title: "Game of Life"
                blurb: "The rules run in Rattle, reached through a C ABI bridge. Qt Quick only draws."
                Layout.fillWidth: true
            }

            GridLayout {
                columns: 2
                rowSpacing: 12
                columnSpacing: 12
                Layout.fillWidth: true

                StatCard {
                    label: "Generation"
                    value: Life.generation
                    Layout.fillWidth: true
                }
                StatCard {
                    label: "Population"
                    value: Life.population
                    accent: Theme.sky
                    Layout.fillWidth: true
                }
                StatCard {
                    label: "Births"
                    value: Life.births
                    accent: Theme.mint
                    Layout.fillWidth: true
                }
                StatCard {
                    label: "Deaths"
                    value: Life.deaths
                    accent: Theme.rose
                    Layout.fillWidth: true
                }
            }

            Card {
                Layout.fillWidth: true
                Layout.preferredHeight: 104

                SectionLabel {
                    x: 18
                    y: 14
                    text: "Population"
                }
                Sparkline {
                    anchors {
                        fill: parent
                        margins: 14
                        topMargin: 36
                    }
                    values: root.history
                    stroke: Theme.sky
                }
            }

            RowLayout {
                spacing: 10
                Layout.fillWidth: true

                PillButton {
                    text: root.playing ? "Pause" : "Play"
                    primary: true
                    accent: root.playing ? Theme.amber : Theme.mint
                    Layout.fillWidth: true
                    onClicked: root.playing = !root.playing
                }
                PillButton {
                    text: "Step"
                    onClicked: {
                        root.playing = false;
                        Life.step();
                    }
                }
                PillButton {
                    text: "Clear"
                    onClicked: {
                        root.playing = false;
                        Life.clear();
                    }
                }
            }

            Card {
                implicitHeight: controls.implicitHeight + 32
                Layout.fillWidth: true

                Column {
                    id: controls

                    anchors {
                        fill: parent
                        margins: 16
                    }
                    spacing: 14

                    ValueSlider {
                        id: speed

                        width: parent.width
                        label: "Speed"
                        unit: " gen/s"
                        from: 1
                        to: 60
                        stepSize: 1
                        value: 12
                    }
                    ValueSlider {
                        id: density

                        width: parent.width
                        label: "Random fill"
                        unit: "%"
                        from: 5
                        to: 60
                        stepSize: 1
                        value: 28
                        accent: Theme.violet
                    }
                    Row {
                        spacing: 10

                        PillButton {
                            text: "Randomize"
                            onClicked: Life.randomize(density.value / 100)
                        }
                        PillButton {
                            text: Life.wrap ? "Edges wrap" : "Edges are walls"
                            checked: Life.wrap
                            accent: Theme.sky
                            onClicked: Life.wrap = !Life.wrap
                        }
                    }
                }
            }

            SectionLabel {
                text: "Patterns"
            }
            Flow {
                spacing: 8
                Layout.fillWidth: true

                Repeater {
                    model: [["Glider gun", "gun"], ["Glider", "glider"], ["Spaceship", "spaceship"],
                            ["Pulsar", "pulsar"], ["R-pentomino", "rpentomino"], ["Acorn", "acorn"]]

                    PillButton {
                        required property var modelData

                        text: modelData[0]
                        implicitHeight: 34
                        onClicked: Life.place(modelData[1])
                    }
                }
            }

            Item {
                Layout.fillHeight: true
            }

            Text {
                text: Life.columns + " × " + Life.rows + " cells · click or drag to draw\n"
                      + "Space play · S step · R randomize · C clear"
                textFormat: Text.PlainText
                wrapMode: Text.WordWrap
                lineHeight: 1.3
                color: Theme.textFaint
                font.pixelSize: 12
                Layout.fillWidth: true
            }
        }
    }
}
