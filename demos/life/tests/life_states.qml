import VerifyLayout
import life

// The states of Life's window whose layout is proved, besides the one it opens in.
LayoutStates {
    // The longest note over the board. Set here, it stays: no timer runs.
    function toast() {
        waitFor("Settled");
        window.toast = "Settled into a period-60 oscillation at generation 2147483647";
    }

    // The board with the keyboard's cursor.
    function cursor() {
        focus("Board");
    }

    // The widest numbers: an int's, and a full board's.
    function numbers() {
        Life.clear();
        replace("0", "2,147,483,647");
        replace(Life.columns + " × " + Life.rows + " cells · click or drag to draw\n"
                + "Space play · S step · R randomize · C clear",
                "1000 × 1000 cells · click or drag to draw\nSpace play · S step · R randomize · C clear");
    }

    // The other texts of the buttons that change.
    function walls() {
        Life.wrap = !Life.wrap;
        replace("Play", "Pause");
    }
}
