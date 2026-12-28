#!/usr/bin/env bash
# Runs qmllint with the Verify plugin until the summaries that it writes of each file, which
# other files' checks read, no longer change: once more than components are nested.
#   summarize.sh <folder for the summaries> <qmllint> <its arguments and files>...
# Then run the same qmllint with VERIFY_SUMMARIES set to the folder, for the warnings.
set -u
export VERIFY_SUMMARIES="$1"
shift
mkdir -p "$VERIFY_SUMMARIES"
before=none
for _ in $(seq 20); do
  "$@" >/dev/null 2>&1
  after=$(cd "$VERIFY_SUMMARIES" && sha1sum -- * 2>/dev/null)
  [ "$after" = "$before" ] && exit 0
  before="$after"
done
echo "summarize.sh: the summaries didn't settle in 20 rounds" >&2
exit 1
