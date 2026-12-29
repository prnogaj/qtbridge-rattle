#!/usr/bin/env python3
"""Keeps the counterexamples of a window with faults, and tries them again as the window changes.

    keep_test.py check.py ARGUMENTS OF check.py...
"""

import os
import pathlib
import subprocess
import sys
import tempfile

check, *arguments = sys.argv[1:]

# Wrong as it opens at widths that only Z3 finds, and in a state at the least size.
WINDOW = """import QtQuick

Window {
    id: root

    width: 400
    height: 300
    minimumWidth: 400
    minimumHeight: 300
    visible: true

    Rectangle {
        x: root.width > 700 && root.width < 720 ? 690 : 0
        width: 100
        height: 100
    }
    Text {
        y: 200
        text: "Short"
    }
}
"""
STATES = """import VerifyLayout

LayoutStates {
    function longText() {
        replace("Short", "A text that is a good deal longer than the window is wide when it is as small as it can be, and then some");
    }
}
"""
FIXED = WINDOW.replace("? 690", "? 600").replace("minimumWidth: 400", "minimumWidth: 1200")

failed = 0


def expect(ok, what, output=""):
    global failed
    print("ok  " if ok else "FAIL", what)
    if not ok:
        failed += 1
        print(output)


with tempfile.TemporaryDirectory() as name:
    folder = pathlib.Path(name)
    window, states, cases = folder / "window.qml", folder / "window_states.qml", folder / "layout"

    def run(*more):
        env = {key: value for key, value in os.environ.items() if key not in ("TEST_TARGET", "BUILD_WORKSPACE_DIRECTORY")}
        done = subprocess.run([sys.executable, check, "--source", window.as_uri(), "--states", str(states),
                               "--cases", str(cases), *arguments, *more],
                              stdout=subprocess.PIPE, stderr=subprocess.STDOUT, text=True, env=env)
        return done.returncode, done.stdout

    window.write_text(WINDOW)
    states.write_text(STATES)
    status, output = run()
    expect(status == 1 and not cases.exists(), "nothing is kept unasked", output)

    status, output = run("--keep")
    files = sorted(cases.glob("*.qml"))
    opens = [file for file in files if file.stem.startswith("opens_7")]
    longs = [file for file in files if file.stem == "longText_400x300"]
    expect(status == 1 and output.count("\nkept: ") == len(files) and opens and longs,
           "each state and size with a fault is kept, and the check still fails", output)
    text = longs[0].read_text() if longs else ""
    expect("//   window.qml:17 Text sticks out of the window sideways\n" in text and 'state: "longText"' in text,
           "a case says what was wrong", text)

    status, output = run("--keep")
    expect(output.count("already kept: ") == len(files) and "\nkept: " not in output, "a case is kept once", output)
    expect(all("wrong in case %s: " % file.stem in output for file in files), "a case fails while the fault is there", output)

    window.write_text(FIXED)
    status, output = run()
    expect(status == 0 and output.count(": holds") == len(files), "the cases hold once it is fixed", output)
    expect("case longText_400x300: tried at 1200x300: holds" in output,
           "a size that the window can't have any more is brought to the nearest", output)

    states.write_text(STATES.replace("longText", "longer"))
    status, output = run()
    expect(status == 1 and "wrong in case longText_400x300: it can't be tried" in output,
           "a case whose state is gone fails", output)

sys.exit(1 if failed else 0)
