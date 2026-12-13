#!/bin/sh
# SPDX-License-Identifier: Apache-2.0
# flash.sh [--erase] [BUILD_DIR]: flash the firmware (default build dir: build).
#
# --erase wipes the whole flash first, which deletes the board's bond. The Mac's
# pairing is removed after it, so that neither side keeps a bond the other lost.
# Without --erase the bond stays on both sides; if the Mac holds no pairing, the
# flash is erased anyway.
#
# The board must never hold a bond the Mac does not: it then pages the Mac, and
# macOS shows a connection dialog. The other way round is harmless, so the board's
# bond goes first and the Mac's after it.
set -eu
. "$(dirname "$0")/common.sh"
erase=
if [ "${1:-}" = "--erase" ]; then
	erase=--erase
	shift
fi
build=${1:-build}
if [ -z "$erase" ]; then
	paired=0
	mac_paired || paired=$?
	if [ "$paired" = 2 ]; then
		echo "cannot read the Mac's pairings (blueutil failed): not flashing;" \
			"pass --erase to erase the board anyway" >&2
		exit 1
	fi
	if [ "$paired" = 1 ]; then
		echo "the Mac holds no pairing with the board: erasing the board's bond too"
		erase=--erase
	fi
fi
west flash -d "$build" --esp-device "$MIC_PORT" $erase
if [ -n "$erase" ]; then
	blueutil --unpair "$MIC_ADDR" || true
fi
