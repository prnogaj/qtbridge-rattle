#!/bin/bash
# Runs qmllint over the repo's QML, in WSL. Fails if it warns.
#   scripts/lint_qml.sh               every .qml file of the repo, new ones too, but Verify's tests
#                                     (they break the checks on purpose)
#   scripts/lint_qml.sh FILE.qml ...  only these
#
# qmllint runs with the repo's own plugin, Verify (verify/), which Bazel builds: it finds
# properties that depend on each other in a loop.
#
# `import common` resolves to demos/common/qml, with a qmldir made the way qml_module makes it.
# A program's module, as `import life`, resolves to the types of its backend, which
# scripts/qmltypes.py writes from the qobject! and gadget! declarations in its src/: its
# singletons and gadgets, so qmllint checks each use of them.
set -euo pipefail
src=$(cd "$(dirname "$0")/.." && pwd)
cd "$src"
source scripts/qt.sh

qtpaths=${QT6_DIR:+$QT6_DIR/bin/}qtpaths6
qmllint=$("$qtpaths" --query QT_INSTALL_BINS)/qmllint
[ -x "$qmllint" ] || { echo "No qmllint at $qmllint" >&2; exit 1; }

tmp=$(mktemp -d)
trap 'rm -rf "$tmp"' EXIT

# qmllint loads each plugin of the folder it is given, by an absolute path.
if ! bazel build --repo_env=QT6_DIR="$QT6_DIR" //verify:qmllint_plugins >"$tmp/bazel.log" 2>&1; then
  cat "$tmp/bazel.log" >&2
  echo "The Verify plugin didn't build" >&2
  exit 1
fi
plugins=$(cd "$(bazel info --repo_env=QT6_DIR="$QT6_DIR" bazel-bin 2>/dev/null)/verify/qmllint" && pwd)

# The common module, as an import folder: its files and a qmldir.
mkdir "$tmp/common"
cp demos/common/qml/*.qml "$tmp/common/"
{
  echo "module common"
  for file in demos/common/qml/[A-Z]*.qml; do
    type=$(basename "$file" .qml)
    if grep -q '^pragma Singleton' "$file"; then printf 'singleton '; fi
    echo "$type 1.0 $type.qml"
  done
} >"$tmp/common/qmldir"

# What a program's tests/<name>_states.qml imports, as types only.
mkdir "$tmp/VerifyLayout"
cp verify/layout/plugins.qmltypes "$tmp/VerifyLayout/"
printf 'module VerifyLayout\ntypeinfo plugins.qmltypes\n' >"$tmp/VerifyLayout/qmldir"

# Each program's backend, as an import folder of its module's URI (the `uri` of its rattle_qt_app or rattle_qt_proved_app, or by
# default its folder's name).
while read -r build; do
  dir=$(dirname "$build")
  uri=$(sed -n 's/^ *uri *= *"\([^"]*\)".*/\1/p' "$build" | head -1)
  uri=${uri:-$(basename "$dir")}
  mapfile -t sources < <(find "$dir/src" -name '*.rt' | sort)
  python3 -I scripts/qmltypes.py "$uri" "$tmp/${uri//.//}" "${sources[@]}"
done < <(git ls-files --cached --others --exclude-standard '*BUILD.bazel' | xargs grep -lE '^rattle_qt_(proved_)?app\(')

if [ $# -gt 0 ]; then
  files=("$@")
else
  mapfile -t files < <(git ls-files --cached --others --exclude-standard '*.qml' ':!verify/tests/*' ':!verify/layout/*')
fi
# The common module's own files are linted from the import folder, where the qmldir is.
targets=()
for file in "${files[@]}"; do
  case "$file" in
    demos/common/qml/*) targets+=("$tmp/common/$(basename "$file")") ;;
    *) targets+=("$src/$file") ;;
  esac
done

# Every file's summary first, even to lint one: a file's loops may go through its components.
mapfile -t all < <(git ls-files --cached --others --exclude-standard '*.qml' ':!verify/tests/*' ':!verify/layout/*' ':!demos/common/qml/*')
bash verify/summarize.sh "$tmp/summaries" "$qmllint" -P "$plugins" -I "$tmp" \
  "$tmp"/common/*.qml "${all[@]}" "${targets[@]}"
export VERIFY_SUMMARIES="$tmp/summaries"

"$qmllint" --json "$tmp/report.json" -P "$plugins" -I "$tmp" "${targets[@]}" >/dev/null 2>&1 || true
[ -s "$tmp/report.json" ] || { echo "qmllint wrote no report" >&2; exit 1; }

python3 -I - "$tmp/report.json" "$tmp/common/" "demos/common/qml/" "$src/" "${#targets[@]}" <<'PY'
import json, sys

report, copies, originals, root, count = sys.argv[1:6]
found = 0
for entry in json.load(open(report, encoding="utf-8")).get("files", []):
    path = entry["filename"]
    shown = path.replace(copies, originals).replace(root, "")
    for warning in entry.get("warnings", []):
        if warning.get("type") not in ("warning", "critical"):
            continue
        kind = warning.get("id", "")
        line, column = warning.get("line", 0), warning.get("column", 0)
        found += 1
        print(f"{shown}:{line}:{column}: {warning.get('message', '').strip()} [{kind}]")

if found:
    print(f"qmllint: {found} warning(s)", file=sys.stderr)
    sys.exit(1)
print(f"qmllint: {count} file(s), no warnings")
PY
