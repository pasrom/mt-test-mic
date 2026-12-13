#!/bin/sh
# SPDX-License-Identifier: Apache-2.0
# record.sh NAME SECONDS OUT.wav: record the macOS input device whose name contains NAME
# at its native rate as mono 16-bit PCM. A watchdog stops a recorder that blocks on a
# link that went away. ffmpeg's log goes to OUT.wav.log; its "Stream #0" line shows the
# input format.
#
# The first PREROLL seconds (environment, default 0) are recorded and dropped.
# With an A2DP sink next to the hands-free unit, macOS switches profiles at the
# start of each capture, and the start can come out short or with a jump in its
# timestamps; PREROLL=0.5 keeps that out of the recording.
set -u
name=$1 secs=$2 out=$3
preroll=${PREROLL:-0}
idx=$(ffmpeg -hide_banner -f avfoundation -list_devices true -i "" 2>&1 |
	sed -n '/audio devices/,$p' | grep -F "$name" | head -1 | sed -E 's/.*\[([0-9]+)\].*/\1/')
if [ -z "$idx" ]; then
	echo "input device '$name' not found" >&2
	exit 1
fi
rm -f "$out"
ffmpeg -hide_banner -loglevel info -nostats -y -f avfoundation -i ":$idx" -ss "$preroll" -t "$secs" -ac 1 \
	-c:a pcm_s16le "$out" 2> "$out.log" &
rp=$!
# The recording takes secs + preroll; the watchdog allows 9 s more.
wd=$(awk -v s="$secs" -v p="$preroll" 'BEGIN { w = s + p + 9; print (w == int(w)) ? w : int(w) + 1 }')
( sleep "$wd"; kill -9 $rp 2>/dev/null ) &
wp=$!
wait $rp
rc=$?
kill $wp 2>/dev/null
if [ $rc -ne 0 ] || [ ! -s "$out" ]; then
	echo "recording failed (rc $rc)" >&2
	tail -3 "$out.log" >&2
	exit 1
fi
