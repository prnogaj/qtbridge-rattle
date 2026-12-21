#!/bin/bash
# Says what this machine has and lacks for building and running the bridge's programs.
#   scripts/doctor.sh
# It changes nothing. It exits with 1 when something the build needs is missing.
set -uo pipefail
src=$(cd "$(dirname "$0")/.." && pwd)
cd "$src"
export PATH=$HOME/.local/bin:$HOME/.cargo/bin:$PATH

missing=0
ok() { printf '  ok    %s\n' "$*"; }
warn() { printf '  note  %s\n' "$*"; }
bad() { printf '  MISS  %s\n' "$*"; missing=1; }

echo "System"
if [ "$(uname -s)/$(uname -m)" = Linux/x86_64 ]; then
  ok "x86-64 Linux$(grep -qi microsoft /proc/sys/kernel/osrelease 2>/dev/null && echo ', under WSL')"
else
  bad "x86-64 Linux is needed (Rattle targets nothing else); this is $(uname -s)/$(uname -m)"
fi
if command -v c++ >/dev/null; then ok "C++ compiler: $(c++ --version | head -n 1)"; else bad "a C++ compiler: sudo apt install build-essential"; fi
stack=$(ulimit -s)
if [ "$stack" = unlimited ] || [ "$stack" -ge 8192 ]; then
  ok "stack limit $stack KiB (Qt takes 4 MiB of it under Rattle's main)"
else
  bad "stack limit $stack KiB: raise it to 8192 or more (ulimit -s 8192)"
fi

echo "Bazel"
if command -v bazel >/dev/null; then
  ok "bazel at $(command -v bazel) (.bazelversion wants $(cat .bazelversion); Bazelisk fetches it)"
else
  bad "bazel: install Bazelisk as bazel, from https://github.com/bazelbuild/bazelisk"
fi

echo "Qt"
source scripts/qt.sh
qtpaths=
# As bazel/qt.bzl does: QT6_DIR's own qtpaths, or else the one on PATH.
if [ -n "${QT6_DIR:-}" ]; then
  for candidate in "$QT6_DIR/bin/qtpaths6" "$QT6_DIR/bin/qtpaths"; do
    if [ -x "$candidate" ]; then qtpaths=$candidate; break; fi
  done
else
  qtpaths=$(command -v qtpaths6 || command -v qtpaths || true)
fi
if [ -z "$qtpaths" ]; then
  if [ -n "${QT6_DIR:-}" ]; then
    bad "QT6_DIR is $QT6_DIR, which has no bin/qtpaths6 or bin/qtpaths"
  else
    bad "Qt 6: install it under ~/Qt (docs/getting-started.md), or set QT6_DIR"
  fi
else
  version=$("$qtpaths" --query QT_VERSION 2>/dev/null)
  headers=$("$qtpaths" --query QT_INSTALL_HEADERS 2>/dev/null)
  minor=${version#6.}
  minor=${minor%%.*}
  case $version in
    6.*) ;;
    *) minor= ;;
  esac
  if [ -n "$minor" ] && [ "$minor" -ge 12 ] 2>/dev/null; then
    ok "Qt $version from $qtpaths"
  else
    bad "Qt 6.12 or newer is needed; $qtpaths gives Qt '$version'"
  fi
  if [ -f "$headers/QtCore/$version/QtCore/private/qmetaobjectbuilder_p.h" ]; then
    ok "Qt's private headers"
  else
    bad "Qt's private headers: for a distribution's Qt, install its private headers (qt6-base-private-dev)"
  fi
  if [ -n "${QT6_DIR:-}" ] && grep -qxF "common --repo_env=QT6_DIR=$QT6_DIR" user.bazelrc 2>/dev/null; then
    ok "user.bazelrc points Bazel at this Qt"
  elif [ -f user.bazelrc ] && [ -z "${QT6_DIR:-}" ] && [ ! -s user.bazelrc ]; then
    ok "user.bazelrc leaves Bazel to the system's Qt"
  else
    bad "user.bazelrc doesn't name this Qt: run scripts/setup_bazel.sh"
  fi
fi

echo "Rattle"
if [ -f third_party/rattle/MODULE.bazel ]; then
  ok "checkout at $(readlink -f third_party/rattle)"
  if [ -x third_party/rattle/build/rattle ]; then
    ok "compiler built: the Rattle programs build"
  else
    warn "no compiler yet (third_party/rattle/build/rattle): run bootstrap.sh there; until then use"
    warn "scripts/check_with_rustc.sh and bazel test //bridge/..."
  fi
else
  bad "third_party/rattle: clone https://github.com/anthropics/rattle, then run scripts/setup_bazel.sh"
fi
if command -v rustc >/dev/null; then
  ok "rustc $(rustc --version | cut -d' ' -f2), for scripts/check_with_rustc.sh"
else
  warn "no rustc: scripts/check_with_rustc.sh needs it (https://rustup.rs)"
fi

echo "Display"
if [ -n "${WAYLAND_DISPLAY:-}" ]; then
  ok "Wayland display $WAYLAND_DISPLAY"
elif [ -n "${DISPLAY:-}" ]; then
  ok "X display $DISPLAY"
  ldconfig -p 2>/dev/null | grep -q libxcb-cursor.so.0 ||
    warn "Qt's xcb plugin needs libxcb-cursor0 (sudo apt install libxcb-cursor0)"
else
  warn "no display: windows won't show, but tests run offscreen (QT_QPA_PLATFORM=offscreen)"
fi

echo
if [ $missing = 0 ]; then
  echo "Ready."
else
  echo "Something the build needs is missing (MISS above)."
  exit 1
fi
