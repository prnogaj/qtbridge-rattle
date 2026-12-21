#!/bin/bash
# Sets up the Bazel build, in WSL: which Qt (in user.bazelrc) and which Rattle checkout.
#   RATTLE=path/to/rattle-repo/rattle scripts/setup_bazel.sh   (default: ~/rattle-src/rattle)
#   QT6_DIR=... as in scripts/qt.sh
set -euo pipefail
src=$(cd "$(dirname "$0")/.." && pwd)
source "$src/scripts/qt.sh"

if [ -n "$QT6_DIR" ]; then
  echo "common --repo_env=QT6_DIR=$QT6_DIR" >"$src/user.bazelrc"
else
  : >"$src/user.bazelrc"
fi
echo "Qt: $qt_version"

rattle=${RATTLE:-$HOME/rattle-src/rattle}
[ -f "$rattle/MODULE.bazel" ] || { echo "No Rattle checkout at $rattle" >&2; exit 1; }
mkdir -p "$src/third_party"
ln -sfn "$rattle" "$src/third_party/rattle"
echo "third_party/rattle -> $rattle"
[ -x "$rattle/build/rattle" ] || echo "Rattle demos need the compiler: run $rattle/bootstrap.sh" >&2
