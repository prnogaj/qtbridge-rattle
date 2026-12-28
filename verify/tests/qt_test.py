#!/usr/bin/env python3
"""Runs each .qml file here in Qt, and checks which binding loops Qt itself reports, and where Tab goes.

    qt_test.py <the qml tool> <qmltestrunner> <a file of this folder>

Qt reports a loop only when a binding runs again while it runs, and most loops rest at a value
where nothing does. So each binding that reads something gets a nudge added, which then changes a
few times. A file's "// qt:" lines give what Qt must report, as `<type> <property>`, or `polish` for a
layout that keeps asking to be laid out. A file whose loops Qt never sees says `// qt: silent` and
why. A file without such lines must get no report: so Verify's near misses are no loops in Qt either.

A file with a "// tab:" line is about focus instead: Tab, pressed again and again from the start,
must get to those ids, in that order, and to nothing else.
"""

import concurrent.futures
import os
import re
import shutil
import subprocess
import sys
import tempfile

ROOT = (
    "Item { property real nudge_: 0; Timer { interval: 80; repeat: true; running: true; "
    "property int step: 0; onTriggered: { if (++step > 5) { console.warn('nudged'); Qt.quit() } "
    "else nudge_ = [0, 37, 3, 90, 11, 55][step] } } "
)
BINDING = re.compile(r"^(\s+)([A-Za-z.]+): (.+)$")
READS = re.compile(r"[a-z]\w*\.[a-z]|\w\(\)|\bx\b|childrenRect")
NUMBER = re.compile(r"(idth|eight|Margin|Size|^x|^y)$")


def nudged(source):
    """The source, on the same lines, with a nudge in each number and text that a binding gives."""
    lines = []
    for line in source.split("\n"):
        binding = BINDING.match(line)
        if binding and READS.search(binding[3]):
            indent, name, value = binding.groups()
            if name == "text":
                line = f'{indent}text: ({value}) + "x".repeat(nudge_)'
            elif NUMBER.search(name):
                line = f"{indent}{name}: ({value}) + nudge_"
        lines.append(line)
    source, count = re.subn(r"^Item \{", lambda _: ROOT, "\n".join(lines), count=1, flags=re.M)
    assert count == 1, "the root must be an Item"
    return source


def environment(folder):
    return dict(os.environ, QT_QPA_PLATFORM="offscreen", XDG_RUNTIME_DIR=folder, HOME=folder,
                QT_FORCE_STDERR_LOGGING="1")


PRESSES = """import QtQuick
import QtTest
Item {
    id: top
    width: 400
    height: 400
    Subject { id: subject }
    TestCase {
        when: windowShown
        function test_tab() {
            subject.forceActiveFocus()
            for (let i = 0; i < 12; ++i) {
                keyClick(Qt.Key_Tab)
                console.warn("focus:" + top.Window.window.activeFocusItem.objectName)
            }
        }
    }
}
"""


def check_tab(runner, source, want):
    with tempfile.TemporaryDirectory() as folder:
        with open(os.path.join(folder, "Subject.qml"), "w", encoding="utf-8") as file:
            file.write(re.sub(r"^(\s+)id: (\w+)$", r'\1id: \2; objectName: "\2"', source, flags=re.M))
        with open(os.path.join(folder, "tst_tab.qml"), "w", encoding="utf-8") as file:
            file.write(PRESSES)
        done = subprocess.run([runner, "-input", folder], capture_output=True, text=True, timeout=40,
                              env=environment(folder), check=False)
    output = done.stdout + done.stderr
    got = list(dict.fromkeys(re.findall(r"focus:(\w*)", output)))
    return ([] if got == want.split() else [f"want Tab to reach {want.split()}, got {got}"]), output


def check(qml, runner, path):
    with open(path, encoding="utf-8") as file:
        source = file.read()
    tab = re.search(r"^// tab: (.*)$", source, re.M)
    if tab:
        return check_tab(runner, source, tab[1])
    said = re.findall(r"^// qt: (.*)$", source, re.M)
    want = sorted(line for line in said if not line.startswith("silent"))
    with tempfile.TemporaryDirectory() as folder:
        copy = os.path.join(folder, "Nudged.qml")
        with open(copy, "w", encoding="utf-8") as file:
            file.write(nudged(source))
        for name in os.listdir(os.path.dirname(path)):
            if re.match(r"[A-Z].*\.qml$", name):
                shutil.copy(os.path.join(os.path.dirname(path), name), folder)
        output = subprocess.run([qml, copy], capture_output=True, text=True, timeout=40,
                                env=environment(folder), check=False).stderr
    got = {f"{kind} {name}" for kind, name in
           re.findall(r'QML (\w+): Binding loop detected for property "([\w.]+)"', output)}
    if "polish() loop" in output:
        got.add("polish")
    problems = []
    if "nudged" not in output:
        problems.append("the file didn't run to its end")
    if "// expect:" in source and not said:
        problems.append("it has loops, but no `// qt:` line")
    if sorted(got) != want:
        problems.append(f"want {want}, got {sorted(got)}")
    return problems, output


def main():
    qml, runner, sample = sys.argv[1:]
    folder = os.path.dirname(sample)
    # A file whose name starts with a capital is a component that the others use.
    names = sorted(name for name in os.listdir(folder) if re.match(r"[a-z].*\.qml$", name))
    assert len(names) > 1, f"no files in {folder}"
    failed = False
    with concurrent.futures.ThreadPoolExecutor(4) as pool:
        results = pool.map(lambda name: check(qml, runner, os.path.join(folder, name)), names)
        for name, (problems, output) in zip(names, results):
            print("FAIL " if problems else "PASS ", name)
            for problem in problems:
                failed = True
                print("   ", problem)
            if problems:
                print("    Qt said:\n" + output)
    sys.exit(failed)


main()
