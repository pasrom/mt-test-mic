#!/bin/sh
# SPDX-License-Identifier: Apache-2.0
# Tests of scripts/flash-release.sh against a release in a local directory,
# with a fake esptool, console and ffmpeg:
#   sh tests/scripts/test_flash_release.sh
# Each case checks the exit code and what esptool was asked to do.
set -u
here=$(cd "$(dirname "$0")" && pwd)
root=$(cd "$here/../.." && pwd)
work=$(mktemp -d)
trap 'rm -rf "$work"' EXIT
fails=0

mkdir -p "$work/scripts" "$work/bin" "$work/t"
cp "$root/scripts/flash-release.sh" "$root/scripts/clip_image.py" "$work/scripts/"
# The console: FAKE_STATUS as the status line.
cat > "$work/scripts/mic_serial.py" <<'FAKE'
import os
import sys
if sys.argv[2:] != ["cmd", "status"]:
    sys.exit(f"fake console: unexpected arguments {sys.argv[1:]}")
print("cmd: ok status")
print("status: " + os.environ["FAKE_STATUS"])
FAKE
# Python: esptool only notes what it was asked to do.
cat > "$work/bin/python" <<'FAKE'
#!/bin/sh
if [ "$1" = "-m" ] && [ "$2" = esptool ]; then
	shift 2
	echo "$*" >> "$CALLS"
	exit 0
fi
exec python3 "$@"
FAKE
# ffmpeg: three mSBC frames into its last argument.
cat > "$work/bin/ffmpeg" <<'FAKE'
#!/bin/sh
for out; do :; done
python3 -c "import sys; open(sys.argv[1], 'wb').write((b'\xad' + bytes(56)) * 3)" "$out"
FAKE
chmod +x "$work/bin/python" "$work/bin/ffmpeg"

# A release v0.1.0 of fw 0123456789ab.
rel="$work/rel/v0.1.0"
mkdir -p "$rel"
printf 'app image' > "$rel/mt-test-mic-v0.1.0.bin"
# manifest TAG CLIP_SIZE: the manifest of the release.
manifest() {
	cat > "$rel/mt-test-mic-v0.1.0.json" <<EOF
{"tag": "$1", "version": "0.1.0", "fw": "0123456789ab", "chip": "esp32",
 "flash_mode": "dio", "flash_freq": "40m", "flash_size": "4MB",
 "app": {"file": "mt-test-mic-v0.1.0.bin", "offset": "0x1000"},
 "clip": {"offset": "0x170000", "size": "$2"}}
EOF
	(cd "$rel" && python3 -c 'import hashlib, sys
for n in sys.argv[1:]:
    print(hashlib.sha256(open(n, "rb").read()).hexdigest() + "  " + n)' \
		mt-test-mic-v0.1.0.bin mt-test-mic-v0.1.0.json > SHA256SUMS)
}
manifest v0.1.0 0x230000
# A clip image of three frames, and its SHA-256.
python3 -c "import sys; open(sys.argv[1], 'wb').write((b'\xad' + bytes(56)) * 3)" "$work/clip.msbc"
clip_sha=$(python3 "$root/scripts/clip_image.py" "$work/clip.msbc" "$work/clip.bin")
printf 'RIFF audio' > "$work/clip.wav"

good="bond=no link=down ver=0.1.0 fw=0123456789ab"
flags="--before default-reset --after hard-reset"
wargs="write-flash -u --flash-mode dio --flash-freq 40m --flash-size 4MB"
# run NAME RC CALLS STATUS ARGS...: flash-release.sh ARGS must exit with RC
# after asking esptool for CALLS (one line per call, without port and baud;
# TMP is the script's temporary directory, W this test's).
run() {
	name=$1 rc=$2 want=$3 status=$4
	shift 4
	: > "$work/calls"
	got_rc=0
	CALLS="$work/calls" FAKE_STATUS="$status" PATH="$work/bin:$PATH" PYTHON=python \
		MT_RELEASES="file://$work/rel" TMPDIR="$work/t" sh "$work/scripts/flash-release.sh" "$@" \
		> "$work/out" 2>&1 || got_rc=$?
	got=$(sed -E "s|--port PORT --baud 921600 ||; s|$work/t/[^/ ]+|TMP|g; s|$work|W|g" "$work/calls")
	if [ "$got_rc" = "$rc" ] && [ "$got" = "$want" ]; then
		echo "ok   $name"
	else
		echo "FAIL $name: exit $got_rc (want $rc), esptool:"
		echo "$got"
		echo "want:"
		echo "$want"
		sed 's/^/     /' "$work/out"
		fails=$((fails + 1))
	fi
}
run "app only, no erase" 0 "$flags $wargs 0x1000 TMP/mt-test-mic-v0.1.0.bin" "$good" v0.1.0 PORT
run "--full erases first" 0 "$flags erase-flash
$flags $wargs 0x1000 TMP/mt-test-mic-v0.1.0.bin" "$good" --full v0.1.0 PORT
run "--full with a clip image" 0 "$flags erase-flash
$flags $wargs 0x1000 TMP/mt-test-mic-v0.1.0.bin 0x170000 W/clip.bin" \
	"$good clip=$clip_sha" --full --clip "$work/clip.bin" --clip-sha "$clip_sha" v0.1.0 PORT
run "--full with audio" 0 "$flags erase-flash
$flags $wargs 0x1000 TMP/mt-test-mic-v0.1.0.bin 0x170000 TMP/clip.bin" \
	"$good clip=$clip_sha" --full --clip "$work/clip.wav" v0.1.0 PORT
run "the board shows another clip" 1 "$flags erase-flash
$flags $wargs 0x1000 TMP/mt-test-mic-v0.1.0.bin 0x170000 W/clip.bin" \
	"$good clip=00" --full --clip "$work/clip.bin" v0.1.0 PORT
run "the clip is not the one asked for" 1 "" "$good" \
	--full --clip "$work/clip.bin" --clip-sha 00 v0.1.0 PORT
run "the board runs another version" 1 "$flags $wargs 0x1000 TMP/mt-test-mic-v0.1.0.bin" \
	"bond=no ver=dev fw=0123456789ab" v0.1.0 PORT
run "the board runs another commit" 1 "$flags $wargs 0x1000 TMP/mt-test-mic-v0.1.0.bin" \
	"bond=no ver=0.1.0 fw=0123456789ab-dirty" v0.1.0 PORT
run "--clip without --full" 2 "" "$good" --clip "$work/clip.bin" v0.1.0 PORT
run "--clip-sha without --clip" 2 "" "$good" --full --clip-sha 00 v0.1.0 PORT
run "no such release" 1 "" "$good" v9.9.9 PORT
manifest v0.1.0 0x40
run "a clip larger than the partition" 1 "" "$good" --full --clip "$work/clip.bin" v0.1.0 PORT
manifest v0.0.9 0x230000
run "the manifest of another tag" 1 "" "$good" v0.1.0 PORT
manifest v0.1.0 0x230000
printf 'other image' > "$rel/mt-test-mic-v0.1.0.bin"
run "an image that does not match SHA256SUMS" 1 "" "$good" v0.1.0 PORT

if [ $fails -ne 0 ]; then
	echo "$fails failed"
	exit 1
fi
echo "all passed"
