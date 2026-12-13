#!/bin/sh
# SPDX-License-Identifier: Apache-2.0
# pair.sh: pair the board with this Mac from scratch, on both sides.
#
# Never remove the pairing on the Mac alone: a board that still holds its bond
# keeps paging a Mac that forgot it, and macOS then shows a connection dialog.
# So: "forget" on the board first (stop here if it does not answer), then unpair
# on the Mac, then pair and connect.
# Exit status: 0 paired and connected, 2 the board did not forget its bond or
# keeps a link after it,
# 3 the Mac could not pair, 4 paired but no hands-free connection.
set -eu
. "$(dirname "$0")/common.sh"
mic cmd forget || exit 2
# Unpair on the Mac only once the board holds neither the bond nor a link: a
# page of the board that the Mac still answers would otherwise end up as a
# link to a peer without a bond.
i=0
until mic cmd status 2> /dev/null | grep -q "bond=no peer=- link=down"; do
	i=$((i + 1))
	[ "$i" -ge 10 ] && { echo "the board still holds a link after forget" >&2; exit 2; }
	sleep 1
done
blueutil --unpair "$MIC_ADDR" || true
sleep 2
# A pairing that falls into one of the board's pages can fail with "No Connection":
# try a few times.
for i in 1 2 3; do
	if blueutil --pair "$MIC_ADDR"; then
		break
	fi
	[ "$i" = 3 ] && { echo "pairing failed" >&2; exit 3; }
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
exit 4
