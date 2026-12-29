import QtQuick
import VerifyLayout

// The states of stateful.qml.
LayoutStates {
    id: states

    Timer {
        id: later

        interval: 100
        onTriggered: {
            states.press("Open");
            states.ready = true;
        }
    }

    function longText() {
        replace("Short", "A text that is a good deal longer than the window is wide when it is as small as it can be");
    }

    function same() {
    }

    // A state that takes a moment to reach.
    function panel() {
        ready = false;
        waitFor("Open");
        later.start();
    }
}
