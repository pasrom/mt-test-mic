#!/bin/sh
# SPDX-License-Identifier: Apache-2.0
# pair.sh: pair the board with this Mac from scratch, on both sides.
#
# Never remove the pairing on the Mac alone: a board that still holds its bond
# keeps paging a Mac that forgot it, and macOS then shows a connection dialog.
# So: "forget" on the board first (stop here if it does not answer), then unpair
# on the Mac, then pair and connect.
set -eu
. "$(dirname "$0")/common.sh"
mic cmd forget
blueutil --unpair "$MIC_ADDR" || true
sleep 2
# A pairing that falls into one of the board's pages can fail with "No Connection":
# try a few times.
for i in 1 2 3; do
	if blueutil --pair "$MIC_ADDR"; then
		break
	fi
	[ "$i" = 3 ] && { echo "pairing failed" >&2; exit 1; }
	sleep 3
done
blueutil --connect "$MIC_ADDR" || true
# Connected once the board reports its hands-free connection.
for i in $(seq 1 30); do
	if mic cmd status | grep -q "slc=up"; then
		echo "paired and connected"
		exit 0
	fi
	sleep 1
done
echo "no hands-free connection after pairing" >&2
exit 1
