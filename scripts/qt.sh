# Sourced by the other scripts: picks the Qt 6 to build with.
#   QT6_DIR=~/Qt/6.12.1/gcc_64   a Qt installation. By default the newest one under ~/Qt,
#                                and with none there, the system's (qtpaths6 on PATH).
if [ -z "${QT6_DIR:-}" ]; then
  QT6_DIR=$(ls -d "$HOME"/Qt/6.*/gcc_64 2>/dev/null | sort -V | tail -n 1 || true)
fi
export QT6_DIR
if [ -n "$QT6_DIR" ]; then
  qt_version=$(basename "$(dirname "$QT6_DIR")")
else
  qt_version=system
fi
