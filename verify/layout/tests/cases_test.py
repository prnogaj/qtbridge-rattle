#!/usr/bin/env python3
"""Checks each window in tests/ with check.py. Its `// expect:` lines are how the lines of the report
start, but for the summaries, and there are no others. NAME_states.qml has the states of NAME.qml.

    cases_test.py check.py tests/holds.qml ARGUMENTS OF check.py...
"""

import concurrent.futures
import pathlib
import subprocess
import sys

check, first, *arguments = sys.argv[1:]


def problems(case):
    expected = [line.split("// expect: ")[1] for line in case.read_text().splitlines() if "// expect: " in line]
    states = case.with_name(case.stem + "_states.qml")
    more = ["--states", str(states)] if states.exists() else []
    done = subprocess.run([sys.executable, check, "--source", case.resolve().as_uri(), *more, *arguments],
                          stdout=subprocess.PIPE, stderr=subprocess.STDOUT, text=True)
    lines = done.stdout.splitlines()
    if not lines or " things proved, " not in lines[0] or done.returncode != (1 if expected else 0):
        return ["ended with %d: %s" % (done.returncode, done.stdout)]
    reported = [line for line in lines if " things proved, " not in line]
    found = []
    for wanted in expected:
        match = next((line for line in reported if line.startswith(wanted)), None)
        if match:
            reported.remove(match)
        else:
            found.append("not reported: " + wanted)
    return found + ["not expected: " + line for line in reported]


cases = sorted(file for file in pathlib.Path(first).parent.glob("*.qml") if not file.stem.endswith("_states"))
failed = 0
with concurrent.futures.ThreadPoolExecutor(4) as pool:
    for case, found in zip(cases, pool.map(problems, cases)):
        print("%s: %s" % (case.name, "as expected" if not found else ""))
        for line in found:
            print("  " + line)
        failed += bool(found)
print("%d of %d windows as expected" % (len(cases) - failed, len(cases)))
sys.exit(1 if failed or len(cases) < 2 else 0)
