#!/bin/sh
# SPDX-License-Identifier: Apache-2.0
# hil.sh [--flash BUILD_DIR] [--erase] [--cvsd] [--reset-bound SECONDS]
#
# Hardware-in-the-loop test of a board next to this Mac. Exit 0 when every check
# passes, 1 at the first that fails. Steps:
#   1. flash (optional; --erase wipes the bond, see flash.sh)
#   2. pair from scratch on both sides (pair.sh, once more if the Mac could not pair)
#   3. 5 s recording: 16 kHz (8 kHz with --cvsd), 1000 Hz, level in the window
#   4. hard reset: the tone must be back within the bound (default 20 s)
#   5. console: mute gives silence, tone 440 gives 440 Hz, a gap is silent
#   6. forget and pair again on both sides, tone again
# PREROLL=0.5 in the environment drops the first half second of each recording,
# for a build with the A2DP sink (see record.sh).
# Needs blueutil, ffmpeg and a Python with pyserial and numpy (see common.sh).
set -eu
. "$(dirname "$0")/common.sh"

build='' erase='' rate=16000 bound=20
while [ $# -gt 0 ]; do
	case $1 in
	--flash) build=$2; shift ;;
	--erase) erase=--erase ;;
	--cvsd) rate=8000 ;;
	--reset-bound) bound=$2; shift ;;
	*) echo "unknown option $1" >&2; exit 2 ;;
	esac
	shift
done

tmp=$(mktemp -d)
# A run that stops part way can leave the board muted, in a gap or on 440 Hz:
# put the console state back (unmuted, no gap, 1000 Hz; "tone" keeps the
# amplitude) on every exit, in one console call. A board that does not answer
# at the first attempt is left as it is, so a dead board costs one timeout.
restore() {
	# "play stop" last: firmware without the clip refuses it, after the rest.
	mic cmd --once unmute "gap 1" "tone 1000" "play stop" > /dev/null 2>&1 || true
}
trap 'restore; rm -rf "$tmp"' EXIT
step() { echo "== $*"; }
fail() { echo "FAIL: $*"; exit 1; }
# measure NAME SECONDS [analyze.py options]: record and check the rate and length,
# then the options. A recording of the wrong format or length (exit 2) is made once
# more, with ffmpeg's input stream line shown.
measure() {
	f=$1 secs=$2
	shift 2
	for try in 1 2; do
		"$SCRIPTS/record.sh" "$MIC_NAME" "$secs" "$tmp/$f.wav" || return 1
		"$PYTHON" -I "$SCRIPTS/analyze.py" "$tmp/$f.wav" --expect-rate "$rate" \
			--expect-dur "$secs" "$@"
		rc=$?
		[ "$rc" = 2 ] || return "$rc"
		grep -m1 "Stream #0" "$tmp/$f.wav.log"
		[ "$try" = 1 ] && echo "recording again"
	done
	return 1
}
# pair_both: pair.sh, and once more when the Mac could not pair (exit 3). pair.sh
# starts with "forget" on the board and only then unpairs the Mac, so running it
# again keeps that order. A board that did not forget, or a pairing without a
# hands-free connection after it, fails at once: the latter can be a bond that
# the board did not keep.
retries=0
pair_both() {
	rc=0
	"$SCRIPTS/pair.sh" || rc=$?
	[ "$rc" = 3 ] || return "$rc"
	echo "the Mac could not pair, once more"
	retries=$((retries + 1))
	"$SCRIPTS/pair.sh"
}
# The tone at a level around the -15.3 dBFS of the default tone.
measure_tone() { measure "$@" --min-dbfs -17 --max-dbfs -14; }

if [ -n "$build" ]; then
	step "flash $build $erase"
	"$SCRIPTS/flash.sh" $erase "$build" > "$tmp/flash.log" 2>&1 || { tail "$tmp/flash.log"; fail flash; }
	# The console answers once the board has booted.
	for i in 1 2 3 4 5 6 7 8 9 10; do
		mic cmd status > /dev/null 2>&1 && break
		[ "$i" = 10 ] && fail "board does not answer after flashing"
		sleep 1
	done
fi

step "pair on both sides"
pair_both || fail pairing

step "5 s recording"
measure_tone tone 5 --expect-hz 1000 || fail "tone"

step "hard reset, tone back within $bound s"
mic reset
t0=$(date +%s)
back=
while [ $(( $(date +%s) - t0 )) -lt "$bound" ]; do
	if measure after_reset 1 --expect-hz 1000 --min-dbfs -30 > /dev/null 2>&1; then
		back=$(( $(date +%s) - t0 ))
		break
	fi
	sleep 0.5
done
[ -n "$back" ] || fail "tone not back within $bound s after the reset"
echo "tone back after ${back} s"
# A measurement that started inside the bound can end after it.
[ "$back" -le "$bound" ] || fail "tone back after ${back} s, over the bound of $bound s"

step "console: mute"
mic cmd mute || fail "mute"
measure mute 3 --silent || fail "mute is not silent"
mic cmd unmute || fail "unmute"

step "console: tone 440"
mic cmd "tone 440" || fail "tone 440"
measure_tone tone440 3 --expect-hz 440 || fail "tone 440"
mic cmd "tone 1000" || fail "tone 1000"

step "console: gap"
mic cmd "gap 20000" || fail "gap"
measure gap 3 --silent || fail "gap is not silent"
mic cmd "gap 1" || fail "gap 1"
measure_tone after_gap 3 --expect-hz 1000 || fail "tone after the gap"

step "forget and pair again on both sides"
pair_both || fail "pairing again"
measure_tone repaired 3 --expect-hz 1000 || fail "tone after pairing again"

mic cmd status
if [ "$retries" -gt 0 ]; then
	echo "PASS (pairing retried $retries time(s))"
else
	echo "PASS"
fi
