#!/bin/bash
# Runs qmllint over the repo's QML, in WSL. Fails if it warns.
#   scripts/lint_qml.sh               every .qml file of the repo, new ones too, but Verify's tests
#                                     (they break the checks on purpose)
#   scripts/lint_qml.sh FILE.qml ...  only these
#
# verify/lint.py does the work: qmllint runs with the repo's own plugin, Verify, which Bazel builds.
# This gives it the repo's files: `import common` resolves to demos/common/qml, and a program's
# module, as `import life`, to the types of its backend. It needs no Rattle compiler, and
# `bazel test //...` lints the same files, a test for each program (qml_lint_test).
set -euo pipefail
src=$(cd "$(dirname "$0")/.." && pwd)
cd "$src"
source scripts/qt.sh

qtpaths=${QT6_DIR:+$QT6_DIR/bin/}qtpaths6
qmllint=$("$qtpaths" --query QT_INSTALL_BINS)/qmllint
[ -x "$qmllint" ] || { echo "No qmllint at $qmllint" >&2; exit 1; }

log=$(mktemp)
trap 'rm -f "$log"' EXIT
if ! bazel build --repo_env=QT6_DIR="$QT6_DIR" //verify:qmllint_plugins >"$log" 2>&1; then
  cat "$log" >&2
  echo "The Verify plugin didn't build" >&2
  exit 1
fi
plugin="$(bazel info --repo_env=QT6_DIR="$QT6_DIR" bazel-bin 2>/dev/null)/verify/qmllint/libverifyplugin.so"

args=(--module "common $(echo demos/common/qml/*.qml)")
# Each program's backend, with its module's URI: the `uri` of its rattle_qt_app or
# rattle_qt_proved_app, or by default its folder's name.
while read -r build; do
  dir=$(dirname "$build")
  uri=$(sed -n 's/^ *uri *= *"\([^"]*\)".*/\1/p' "$build" | head -1)
  args+=(--backend "${uri:-$(basename "$dir")} $(find "$dir/src" -name '*.rt' | sort | tr '\n' ' ')")
done < <(git ls-files --cached --others --exclude-standard '*BUILD.bazel' | xargs grep -lE '^rattle_qt_(proved_)?app\(')

mapfile -t all < <(git ls-files --cached --others --exclude-standard '*.qml' ':!verify/tests/*' ':!verify/layout/*')
# To lint one file, the others are read too: a file's loops may go through its components.
for file in "${all[@]}"; do args+=(--beside "$file"); done
[ $# -gt 0 ] || set -- "${all[@]}"

python3 -I verify/lint.py --qmllint "$qmllint" --plugin "$plugin" --summarize verify/summarize.sh \
  --qmltypes scripts/qmltypes.py --layout-types verify/layout/plugins.qmltypes "${args[@]}" "$@"
