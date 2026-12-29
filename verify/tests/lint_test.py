#!/usr/bin/env python3
"""Runs lint.py over small programs, one with nothing wrong and others with one fault each.

    lint_test.py lint.py ARGUMENTS OF lint.py...
"""

import pathlib
import subprocess
import sys
import tempfile

lint, *arguments = sys.argv[1:]

BACKEND = """#![dialect(Rust)]
qt::qobject! {
    singleton Lamp {
        properties { level: i64 }
    }
}
"""
THEME = "pragma Singleton\nimport QtQuick\n\nQtObject {\n    readonly property color ink: \"black\"\n}\n"
WIDE = "import QtQuick\n\nItem {\n    property real extra\n\n    implicitWidth: extra + 10\n}\n"
MAIN = """import QtQuick
import look
import lamp

Rectangle {
    id: root

    color: Theme.ink
    height: Lamp.level

    Wide {
        id: wide

        extra: 5
    }
    MouseArea {
        activeFocusOnTab: true
        onClicked: root.height = 1
    }
}
"""

# Each fault: what it changes in Main.qml, and what lint.py has to say, if anything.
CASES = {
    "clean": ("", "", None),
    "a misspelt member of the backend": ("Lamp.level", "Lamp.levle", 'Main.qml:9:18: Member "levle" not found'),
    "a misspelt member of a module's singleton": ("Theme.ink", "Theme.inc", 'Main.qml:8:18: Member "inc" not found'),
    "a loop through a module's component": ("extra: 5", "extra: implicitWidth", "Plugin.Verify.binding-loop"),
    "what Tab can't reach": ("activeFocusOnTab: true", "activeFocusOnTab: false", "Plugin.Verify.unreachable"),
    "a module that isn't given": ("import look", "import looks", "looks"),
    "a syntax error": ("extra: 5", "extra: (5", "Main.qml:"),
}

failures = 0
for case, (old, new, wanted) in CASES.items():
    with tempfile.TemporaryDirectory() as folder:
        folder = pathlib.Path(folder)
        for name, text in {"src/main.rt": BACKEND, "look/Theme.qml": THEME, "look/Wide.qml": WIDE,
                           "qml/Main.qml": MAIN.replace(old, new) if old else MAIN}.items():
            (folder / name).parent.mkdir(exist_ok=True)
            (folder / name).write_text(text)
        done = subprocess.run([sys.executable, lint, *arguments,
                               "--module", "look %s %s" % (folder / "look/Theme.qml", folder / "look/Wide.qml"),
                               "--backend", "lamp %s" % (folder / "src/main.rt"), str(folder / "qml/Main.qml")],
                              stdout=subprocess.PIPE, stderr=subprocess.STDOUT, text=True)
    ok = done.returncode == 0 if wanted is None else done.returncode == 1 and wanted in done.stdout
    failures += not ok
    print("%s  %s" % ("PASS" if ok else "FAIL", case))
    if not ok:
        print("  ended with %d, and should say %r:\n%s" % (done.returncode, wanted, done.stdout))
sys.exit(1 if failures else 0)
