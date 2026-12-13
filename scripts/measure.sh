#!/bin/sh
# SPDX-License-Identifier: Apache-2.0
# measure.sh [SECONDS] [OUT.wav] [analyze.py options]: record the board's microphone
# signal on the Mac and print rate, level and frequency.
set -eu
. "$(dirname "$0")/common.sh"
secs=${1:-5}
out=${2:-mic.wav}
if [ $# -ge 2 ]; then shift 2; else shift $#; fi
"$SCRIPTS/record.sh" "$MIC_NAME" "$secs" "$out"
"$PYTHON" -I "$SCRIPTS/analyze.py" "$out" --expect-dur "$secs" "$@"
