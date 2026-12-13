#!/bin/sh
# SPDX-License-Identifier: Apache-2.0
# clip.sh AUDIO_FILE: store AUDIO_FILE as the board's clip, for "play clip".
#
# ffmpeg encodes it to mSBC (16 kHz mono), clip_image.py adds the header, and
# esptool writes it to the clip partition. The firmware and the bond are not
# touched. Nothing is written when the board already holds the same clip, or
# when the clip does not fit the partition (at most about 300 s).
set -eu
if [ $# -ne 1 ]; then
	echo "usage: clip.sh AUDIO_FILE" >&2
	exit 2
fi
. "$(dirname "$0")/common.sh"
# clip_partition in app/boards/esp32_devkitc_esp32_procpu.overlay, as is
# PARTITION_SIZE in clip_image.py; tests/scripts/test_clip_image.py checks that
# the three agree. Fixed on purpose: the storage partition with the bond starts
# right after its end.
CLIP_OFFSET=0x170000
CLIP_END=0x3A0000
max=$((CLIP_END - CLIP_OFFSET))
tmp=$(mktemp -d)
trap 'rm -rf "$tmp"' EXIT
ffmpeg -hide_banner -loglevel error -y -i "$1" -ac 1 -ar 16000 -c:a sbc -msbc 1 -f sbc \
	"$tmp/clip.msbc"
sha=$("$PYTHON" -I "$SCRIPTS/clip_image.py" "$tmp/clip.msbc" "$tmp/clip.bin" --max-size "$max")
size=$(wc -c < "$tmp/clip.bin")
if [ $((CLIP_OFFSET + size)) -gt $((CLIP_END)) ]; then
	echo "the image ($size bytes) does not fit the clip partition" >&2
	exit 1
fi
if mic cmd status | grep -q " clip=$sha "; then
	echo "the board already holds this clip ($sha)"
	exit 0
fi
"$PYTHON" -m esptool --port "$MIC_PORT" write_flash "$CLIP_OFFSET" "$tmp/clip.bin"
echo "clip written ($sha); the board restarts and reconnects"
