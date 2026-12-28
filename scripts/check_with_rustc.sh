#!/bin/bash
# Checks the qt crate, its macros and the programs that use them with rustc, in WSL.
#   scripts/check_with_rustc.sh
#
# Rattle's Rust dialect is close enough to Rust for rustc to compile them, so this runs in seconds
# and needs no Rattle compiler. Each program is linked with the real bridge and Qt and run through
# its QML check (RB_LOAD_QML), offscreen, and the unit tests of Life's rules run too. A pass shows that they
# work with the bridge; only Rattle's compiler shows that Rattle accepts them (bazel test //...).
# The tracer is left out: it uses Rattle's ray tracer, which only Rattle compiles.
set -euo pipefail
src=$(cd "$(dirname "$0")/.." && pwd)
cd "$src"
export PATH=$HOME/.cargo/bin:$HOME/.local/bin:$PATH
source scripts/qt.sh
command -v rustc >/dev/null || { echo "rustc is needed: https://rustup.rs" >&2; exit 1; }

qtpaths=${QT6_DIR:+$QT6_DIR/bin/}qtpaths6
qt_libs=$("$qtpaths" --query QT_INSTALL_LIBS)
out=$HOME/rb-build/rustc-$qt_version
mkdir -p "$out"

# The bridge, which the programs link.
if ! bazel build --repo_env=QT6_DIR="$QT6_DIR" //:bridge >"$out/bazel.log" 2>&1; then
  cat "$out/bazel.log" >&2
  exit 1
fi
bridge=
for candidate in bazel-bin/libbridge.pic.a bazel-bin/libbridge.a; do
  [ -f "$candidate" ] && { bridge=$candidate; break; }
done
[ -n "$bridge" ] || { echo "Bazel made no libbridge.a" >&2; exit 1; }

# A Rattle source as Rust: no dialect attribute, and a main that Rust lets return a u8.
as_rust() {
  sed -e '/^#!\[dialect(Rust)\]/d' -e 's/^fn main() -> u8 {/fn rattle_main() -> u8 {/' "$1" >"$2"
  if grep -q '^fn rattle_main() -> u8' "$2"; then
    echo 'fn main() { std::process::exit(rattle_main() as i32) }' >>"$2"
  fi
}

# A plain Rattle module as Rust: without the lines that are its clauses, ghost imports and fields, and marks.
without_contracts() {
  sed -E -e '/^\s*(requires|ensures)( [a-z_]+)? \{.*\}$/d' -e '/^\s*ghost .*\}[;,]$/d' \
    -e '/^\s*#!?\[(total|never_panics|partial|derive\(Drop\))\]$/d' -e '/^#!\[dialect\(Rust\)\]$/d' "$1" >"$2"
}

flags=(--edition 2024 -A dead_code -A improper_ctypes)
link=(-C "link-arg=$src/$bridge"
      -L "native=$qt_libs" -l Qt6Quick -l Qt6QmlModels -l Qt6Qml -l Qt6OpenGL -l Qt6Network -l Qt6Gui -l Qt6Core
      -l stdc++ -C "link-arg=-Wl,-rpath,$qt_libs")

# The crates, then the programs, which may use any of them.
# Life's rules are plain Rattle with contracts, which rustc reads once they are taken out.
mkdir -p "$out/life_rules"
for file in demos/life/rules/src/*.rt; do
  without_contracts "$file" "$out/life_rules/$(basename "$file" .rt).rs"
done
as_rust qt/src/lib.rt "$out/qt.rs"
crates=()
for crate in "qt:$out/qt.rs" "life_rules:$out/life_rules/lib.rs"; do
  name=${crate%%:*}
  rustc "${flags[@]}" --crate-type rlib --crate-name "$name" "${crate#*:}" -o "$out/lib$name.rlib"
  crates+=(--extern "$name=$out/lib$name.rlib")
done
for program in apps/hello qt/tests/counter; do
  name=$(basename "$program")
  as_rust "$program/src/main.rt" "$out/$name.rs"
  rustc "${flags[@]}" "${crates[@]}" "$out/$name.rs" -o "$out/$name" "${link[@]}"
done
rustc "${flags[@]}" --test --crate-name life_rules "$out/life_rules/lib.rs" -o "$out/life_rules_tests"
echo "rustc built qt, life_rules, hello and counter"

failed=0
check() {
  local name=$1 qml=$2 program=$3
  echo "--- $name"
  if ! QT_QPA_PLATFORM=offscreen RB_LOAD_QML="$src/$qml" timeout 60 "$program" 2>&1 | sed 's/^qml: /  /'; then
    failed=1
  fi
}
check "hello" apps/hello/tests/hello_check.qml "$out/hello"
check "counter" qt/tests/counter/qml/Main.qml "$out/counter"
echo "--- life_rules' unit tests"
"$out/life_rules_tests" -q 2>&1 | sed 's/^/  /' || failed=1

if [ $failed = 0 ]; then
  echo "All checks passed."
else
  echo "A check failed." >&2
  exit 1
fi
