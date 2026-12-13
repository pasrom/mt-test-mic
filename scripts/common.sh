# SPDX-License-Identifier: Apache-2.0
# shellcheck shell=sh
# Settings shared by the scripts. Source it, do not run it.
#   MIC_PORT  serial port of the board, e.g. /dev/cu.usbserial-0001
#   MIC_ADDR  Bluetooth address of the board as blueutil writes it (xx-xx-xx-xx-xx-xx)
#   MIC_NAME  input device name on the Mac (default "MT Test Mic")
#   PYTHON    Python with pyserial and numpy (default python3)
: "${MIC_PORT:?set MIC_PORT to the serial port of the board}"
: "${MIC_ADDR:?set MIC_ADDR to the Bluetooth address of the board (xx-xx-xx-xx-xx-xx)}"
MIC_NAME=${MIC_NAME:-MT Test Mic}
PYTHON=${PYTHON:-python3}

# Whether this Mac holds a pairing with the board: 0 yes, 1 no, 2 unknown
# (blueutil failed).
mac_paired() {
	_paired=$(blueutil --paired) || return 2
	printf '%s\n' "$_paired" | grep -qi "address: $MIC_ADDR"
}

SCRIPTS=$(cd "$(dirname "$0")" && pwd)

mic() {
	"$PYTHON" -I "$SCRIPTS/mic_serial.py" "$MIC_PORT" "$@"
}
