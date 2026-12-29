#!/usr/bin/env python3
"""Runs qmllint, with the Verify plugin, over QML files. Fails if it warns.

    lint.py --qmllint QMLLINT --plugin PLUGIN --summarize summarize.sh --qmltypes qmltypes.py
        --layout-types plugins.qmltypes [--module "URI FILE..."] [--backend "URI SOURCE.rt..."]
        [--beside FILE] FILE.qml...

It gives qmllint what the files import:

  - each --module, QML files with that URI, with a qmldir made the way qml_module makes it;
  - each --backend, the types of a program's module, which qmltypes.py writes from the qobject!,
    gadget! and served::object! declarations in its Rattle sources;
  - VerifyLayout, for a program's tests/<name>_states.qml.

A loop may go through the components a file uses, so Verify first sums up every file: the modules',
the ones to lint, and each file --beside them.

scripts/lint_qml.sh runs this over the repo, and qml_lint_test (bazel/defs.bzl) over a program.
"""

import argparse
import json
import os
import pathlib
import shutil
import subprocess
import sys
import tempfile


def listed(argument):
    """The URI and the files of "URI FILE..."."""
    uri, *files = argument.split()
    if not files:
        sys.exit("lint: no files for %s" % uri)
    return uri, files


def make_module(folder, files):
    """Copies a module's files to an import folder. Returns each file's copy."""
    root = min((os.path.dirname(file) for file in files), key=len)
    copies, types = {}, []
    for file in sorted(files):
        name = os.path.relpath(file, root)
        copy = folder / name
        copy.parent.mkdir(parents=True, exist_ok=True)
        shutil.copyfile(file, copy)
        copies[os.path.abspath(file)] = str(copy)
        if name.endswith(".qml") and "/" not in name and name[0].isupper():
            lines = pathlib.Path(file).read_text(encoding="utf-8").splitlines()
            singleton = any(line.startswith("pragma Singleton") for line in lines)
            types.append("%s%s 1.0 %s" % ("singleton " if singleton else "", name[:-len(".qml")], name))
    return copies, types


def main():
    parser = argparse.ArgumentParser(description=__doc__.split("\n")[0])
    for option in ("qmllint", "plugin", "summarize", "qmltypes", "layout-types"):
        parser.add_argument("--" + option, required=True)
    for option in ("module", "backend", "beside"):
        parser.add_argument("--" + option, action="append", default=[])
    parser.add_argument("files", nargs="+", metavar="FILE.qml")
    options = parser.parse_args()

    with tempfile.TemporaryDirectory() as temporary:
        return lint(options, pathlib.Path(temporary))


def lint(options, temporary):
    imports = temporary / "imports"
    copies = {}
    for uri, files in map(listed, options.module):
        folder = imports / uri.replace(".", "/")
        copied, types = make_module(folder, files)
        copies.update(copied)
        (folder / "qmldir").write_text("\n".join(["module " + uri, *types]) + "\n", encoding="utf-8")
    for uri, sources in map(listed, options.backend):
        subprocess.run([sys.executable, "-I", options.qmltypes, uri, str(imports / uri.replace(".", "/")), *sources],
                       check=True)
    layout = imports / "VerifyLayout"
    layout.mkdir(parents=True)
    shutil.copyfile(options.layout_types, layout / "plugins.qmltypes")
    (layout / "qmldir").write_text("module VerifyLayout\ntypeinfo plugins.qmltypes\n", encoding="utf-8")

    # A module's file is linted where its qmldir is. `shown` has each file as it was given.
    shown = {copies.get(os.path.abspath(file), os.path.abspath(file)): file for file in options.files}
    beside = [os.path.abspath(file) for file in options.beside]
    # qmllint loads every plugin of the folder it is given, by an absolute path.
    qmllint = [os.path.abspath(options.qmllint), "-P", os.path.dirname(os.path.abspath(options.plugin)), "-I", str(imports)]
    summaries = str(temporary / "summaries")
    every = dict.fromkeys([copy for copy in copies.values() if copy.endswith(".qml")] + beside + list(shown))
    subprocess.run(["bash", options.summarize, summaries, *qmllint, *every], check=True)

    report = temporary / "report.json"
    done = subprocess.run([*qmllint, "--json", str(report), *shown], env=dict(os.environ, VERIFY_SUMMARIES=summaries),
                          stdout=subprocess.PIPE, stderr=subprocess.STDOUT, text=True)
    read = json.loads(report.read_text(encoding="utf-8")).get("files", []) if report.exists() else []
    if len(read) != len(shown):
        print("lint: qmllint reported on %d of %d files:\n%s" % (len(read), len(shown), done.stdout), file=sys.stderr)
        return 1
    found = 0
    for entry in read:
        for warning in entry.get("warnings", []):
            if warning.get("type") in ("warning", "critical"):
                found += 1
                print("%s:%d:%d: %s [%s]" % (shown.get(entry["filename"], entry["filename"]), warning.get("line", 0),
                                             warning.get("column", 0), warning.get("message", "").strip(),
                                             warning.get("id", "")))
    if found:
        print("qmllint: %d warning(s)" % found, file=sys.stderr)
        return 1
    print("qmllint: %d file(s), no warnings" % len(shown))
    return 0


if __name__ == "__main__":
    try:
        sys.exit(main())
    except subprocess.CalledProcessError as error:
        sys.exit("lint: %s failed" % error.cmd[2 if error.cmd[0] == sys.executable else 1])
