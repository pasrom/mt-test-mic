#!/bin/sh
# SPDX-License-Identifier: Apache-2.0
# flash-release.sh [--full [--clip CLIP [--clip-sha SHA]]] TAG PORT: flash the firmware of the
# GitHub release TAG (v0.1.0) to the board on PORT.
#
# Downloads the release's manifest and app image, checks them against its
# SHA256SUMS, and writes the app image only: the clip and the bond stay. Then
# "status" must show the release's ver and fw.
#
# --full erases the whole flash first, for a new board or a new flash layout,
# and writes CLIP to the clip partition: a clip image from clip_image.py, or
# an audio file that ffmpeg encodes as clip.sh does. With --clip-sha nothing
# is flashed unless CLIP has that SHA-256 (the one "status" shows), and
# "status" must show it afterwards. Without --clip the board has no clip
# until scripts/clip.sh writes one. The erase deletes the board's bond, so
# remove the Mac's pairing too (blueutil --unpair, in a session with the
# Bluetooth permission).
#
# Needs curl and a Python with esptool 5 or later and pyserial (PYTHON, default python3);
# no Zephyr workspace and no Bluetooth or microphone permission. MT_RELEASES
# overrides where the releases are downloaded from.
set -eu
usage() {
	echo "usage: flash-release.sh [--full [--clip CLIP [--clip-sha SHA]]] TAG PORT" >&2
	exit 2
}
full='' clip='' want_clip=''
while [ $# -gt 0 ]; do
	case $1 in
	--full) full=1 ;;
	--clip) [ $# -ge 2 ] || usage; clip=$2; shift ;;
	--clip-sha) [ $# -ge 2 ] || usage; want_clip=$2; shift ;;
	-*) usage ;;
	*) break ;;
	esac
	shift
done
[ $# -eq 2 ] || usage
[ -z "$clip" ] || [ -n "$full" ] || usage
[ -z "$want_clip" ] || [ -n "$clip" ] || usage
tag=$1 port=$2
PYTHON=${PYTHON:-python3}
SCRIPTS=$(cd "$(dirname "$0")" && pwd)
releases=${MT_RELEASES:-https://github.com/pasrom/mt-test-mic/releases/download}
tmp=$(mktemp -d "${TMPDIR:-/tmp}/flash-release.XXXXXX")
trap 'rm -rf "$tmp"' EXIT
fail() {
	echo "flash-release: $*" >&2
	exit 1
}

get() { curl -fsSL --retry 3 -o "$tmp/$1" "$releases/$tag/$1" || fail "cannot download $1 of $tag"; }
# check FILE: FILE against its line in SHA256SUMS.
check() {
	"$PYTHON" -I -c 'import hashlib, os, sys
sums = {}
for line in open(os.path.join(sys.argv[1], "SHA256SUMS")):
    h, name = line.split(None, 1)
    sums[name.strip().lstrip("*")] = h
got = hashlib.sha256(open(os.path.join(sys.argv[1], sys.argv[2]), "rb").read()).hexdigest()
if sums.get(sys.argv[2]) != got:
    sys.exit(f"{sys.argv[2]}: SHA-256 {got} is not the one in SHA256SUMS")' "$tmp" "$1" ||
		fail "the download does not match SHA256SUMS: not flashing"
}
manifest=mt-test-mic-$tag.json
get SHA256SUMS
get "$manifest"
check "$manifest"
# The manifest's values as m_tag, m_app_file, m_clip_offset and so on.
eval "$("$PYTHON" -I -c 'import json, shlex, sys
def flat(prefix, v):
    for k, x in v.items():
        if isinstance(x, dict):
            flat(prefix + k + "_", x)
        else:
            print(f"m_{prefix}{k}={shlex.quote(str(x))}")
flat("", json.load(open(sys.argv[1])))' "$tmp/$manifest")"
[ "$m_tag" = "$tag" ] || fail "the manifest is for $m_tag, not $tag"
get "$m_app_file"
check "$m_app_file"

clip_sha=''
if [ -n "$clip" ]; then
	[ -f "$clip" ] || fail "no clip $clip"
	if [ "$(head -c 4 "$clip")" = MTCL ]; then
		clip_sha=$("$PYTHON" -I "$SCRIPTS/clip_image.py" --sha-of "$clip" \
			--max-size "$((m_clip_size))") || fail "not flashing"
	else
		# Audio: encoded as clip.sh does.
		ffmpeg -hide_banner -loglevel error -y -i "$clip" -ac 1 -ar 16000 -c:a sbc -msbc 1 \
			-f sbc "$tmp/clip.msbc" || fail "cannot encode $clip"
		clip_sha=$("$PYTHON" -I "$SCRIPTS/clip_image.py" "$tmp/clip.msbc" "$tmp/clip.bin" \
			--max-size "$((m_clip_size))") || fail "not flashing"
		clip=$tmp/clip.bin
	fi
	[ -z "$want_clip" ] || [ "$clip_sha" = "$want_clip" ] ||
		fail "the clip is $clip_sha, not $want_clip: not flashing"
fi

esptool() {
	"$PYTHON" -m esptool --port "$port" --baud 921600 --before default-reset --after hard-reset "$@"
}
set -- "$m_app_offset" "$tmp/$m_app_file"
[ -z "$clip" ] || set -- "$@" "$m_clip_offset" "$clip"
[ -z "$full" ] || esptool erase-flash || fail "erase failed"
esptool write-flash -u --flash-mode "$m_flash_mode" --flash-freq "$m_flash_freq" \
	--flash-size "$m_flash_size" "$@" || fail "flashing failed"
[ -z "$full" ] ||
	echo "the flash was erased, the board's bond with it: remove the Mac's pairing too"
ver=$m_version fw=$m_fw

# The console answers once the board has booted.
status=''
for i in 1 2 3 4 5 6 7 8 9 10; do
	status=$("$PYTHON" -I "$SCRIPTS/mic_serial.py" "$port" cmd status 2> /dev/null | grep '^status: ') && break
	[ "$i" = 10 ] && fail "the board does not answer after flashing"
	sleep 1
done
case " $status " in
*" ver=$ver fw=$fw "*) ;;
*) fail "the board does not run $tag (ver=$ver fw=$fw): $status" ;;
esac
if [ -n "$clip_sha" ]; then
	case " $status " in
	*" clip=$clip_sha "*) ;;
	*) fail "the board does not show the clip $clip_sha: $status" ;;
	esac
fi
echo "flashed $tag: ver=$ver fw=$fw"
