#!/bin/bash
# Runs qmllint over the repo's QML, in WSL. Fails if it warns.
#   scripts/lint_qml.sh               every .qml file of the repo, new ones too
#   scripts/lint_qml.sh FILE.qml ...  only these
#
# The programs' objects reach QML as context properties, which qmllint can't see, so its
# "unqualified access" warnings about their names are left out: the names that the Rattle code
# passes to expose("..."), and that C passes to rb_expose(S("...")).
# `import common` resolves to demos/common/qml, with a qmldir made the way qml_module makes it.
set -euo pipefail
src=$(cd "$(dirname "$0")/.." && pwd)
cd "$src"
source scripts/qt.sh

qtpaths=${QT6_DIR:+$QT6_DIR/bin/}qtpaths6
qmllint=$("$qtpaths" --query QT_INSTALL_BINS)/qmllint
[ -x "$qmllint" ] || { echo "No qmllint at $qmllint" >&2; exit 1; }

tmp=$(mktemp -d)
trap 'rm -rf "$tmp"' EXIT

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

if [ $# -gt 0 ]; then
  files=("$@")
else
  mapfile -t files < <(git ls-files --cached --others --exclude-standard '*.qml')
fi
# The common module's own files are linted from the import folder, where the qmldir is.
targets=()
for file in "${files[@]}"; do
  case "$file" in
    demos/common/qml/*) targets+=("$tmp/common/$(basename "$file")") ;;
    *) targets+=("$src/$file") ;;
  esac
done

"$qmllint" --json "$tmp/report.json" -I "$tmp" "${targets[@]}" >/dev/null 2>&1 || true
[ -s "$tmp/report.json" ] || { echo "qmllint wrote no report" >&2; exit 1; }

exposed=$(git ls-files --cached --others --exclude-standard '*.rt' '*.c' \
  | xargs grep -hoE '(\.expose\(|rb_expose\(S\()"[A-Za-z_][A-Za-z0-9_]*"' \
  | grep -oE '"[^"]+"' | tr -d '"' | sort -u | tr '\n' ' ')

python3 -I - "$tmp/report.json" "$tmp/common/" "demos/common/qml/" "$src/" "${#targets[@]}" "$exposed" <<'PY'
import json, re, sys

report, copies, originals, root, count, exposed = sys.argv[1:7]
context = set(exposed.split())
sources = {}

def name_at(path, line, column):
    """The identifier that starts at line:column of a file, both counted from 1."""
    if path not in sources:
        with open(path, encoding="utf-8") as f:
            sources[path] = f.read().splitlines()
    text = sources[path][line - 1] if 0 < line <= len(sources[path]) else ""
    match = re.match(r"[A-Za-z_]\w*", text[column - 1:])
    return match.group(0) if match else ""

found = 0
for entry in json.load(open(report, encoding="utf-8")).get("files", []):
    path = entry["filename"]
    shown = path.replace(copies, originals).replace(root, "")
    for warning in entry.get("warnings", []):
        if warning.get("type") not in ("warning", "critical"):
            continue
        kind = warning.get("id", "")
        line, column = warning.get("line", 0), warning.get("column", 0)
        unqualified = kind == "unqualified" or warning.get("message", "").startswith("Unqualified access")
        if unqualified and name_at(path, line, column) in context:
            continue
        found += 1
        print(f"{shown}:{line}:{column}: {warning.get('message', '').strip()} [{kind}]")

if found:
    print(f"qmllint: {found} warning(s)", file=sys.stderr)
    sys.exit(1)
print(f"qmllint: {count} file(s), no warnings")
PY
