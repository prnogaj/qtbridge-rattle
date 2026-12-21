#!/bin/bash
# Runs a program with a QML check in place of its own QML, offscreen. The check exits with 0 to pass.
#   qml_test.sh PROGRAM CHECK.qml
set -euo pipefail
export QT_QPA_PLATFORM=offscreen
export RB_LOAD_QML="$PWD/$2"
export XDG_RUNTIME_DIR="${TEST_TMPDIR:-/tmp}"
exec "$1"
