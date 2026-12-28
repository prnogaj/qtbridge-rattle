#!/usr/bin/env bash
# Runs qmllint with the Verify plugin over each .qml file here. A file's "// expect:" lines give
# the warnings it must get, in any order, and a file without them must get none.
#   verify_test.sh <qmllint> <the plugin, in its folder> <a file of this folder> <summarize.sh>
set -u
shopt -s nullglob
qmllint="$1"
plugins=$(cd "$(dirname "$2")" && pwd)
here=$(dirname "$3")
files=("$here"/*.qml)
[ ${#files[@]} -gt 1 ] || { echo "FAIL  no files in $here"; exit 1; }
export XDG_RUNTIME_DIR="${TEST_TMPDIR:-/tmp}"

# What each file's component passes on to the files that use it.
export VERIFY_SUMMARIES="${TEST_TMPDIR:-$(mktemp -d)}/summaries"
bash "$4" "$VERIFY_SUMMARIES" "$qmllint" -P "$plugins" "${files[@]}" || exit 1

failures=0
for file in "${files[@]}"; do
  output=$("$qmllint" -P "$plugins" "$file" 2>&1)
  got=$(sed -n 's/^.*: \(Binding loop: .*\) \[Plugin\.Verify\.binding-loop\]$/\1/p' <<<"$output" | sort)
  want=$(sed -n 's|^ *// expect: ||p' "$file" | sort)
  if [ "$got" = "$want" ]; then
    echo "PASS  $(basename "$file")"
  else
    echo "FAIL  $(basename "$file")"
    echo "  want:"; sed 's/^/    /' <<<"$want"
    echo "  got:"; sed 's/^/    /' <<<"$got"
    echo "  qmllint said:"; sed 's/^/    /' <<<"$output"
    failures=$((failures + 1))
  fi
done
[ "$failures" = 0 ]
