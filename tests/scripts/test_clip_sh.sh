#!/bin/sh
# SPDX-License-Identifier: Apache-2.0
# Tests of scripts/clip.sh with a fake ffmpeg, esptool and console:
#   sh tests/scripts/test_clip_sh.sh
# Each case runs a copy of the scripts in a temporary directory and checks
# whether esptool was asked to write.
set -u
here=$(cd "$(dirname "$0")" && pwd)
root=$(cd "$here/../.." && pwd)
work=$(mktemp -d)
trap 'rm -rf "$work"' EXIT
fails=0

mkdir -p "$work/scripts" "$work/bin"
cp "$root/scripts/clip.sh" "$root/scripts/common.sh" "$root/scripts/clip_image.py" "$work/scripts/"

# ffmpeg: FAKE_FRAMES mSBC frames into its last argument.
cat > "$work/bin/ffmpeg" <<'FAKE'
#!/bin/sh
for out; do :; done
python3 -c "import sys; open(sys.argv[1], 'wb').write((b'\xad' + bytes(56)) * int(sys.argv[2]))" \
	"$out" "$FAKE_FRAMES"
FAKE
# The console: a status line with FAKE_CLIP as the clip field.
cat > "$work/scripts/mic_serial.py" <<'FAKE'
import os
import sys
if sys.argv[2:] != ["cmd", "status"]:
    sys.exit(f"fake console: unexpected arguments {sys.argv[1:]}")
print("cmd: ok status")
print("status: bond=yes link=up slc=up mute=0 gap=0 clip=" + os.environ["FAKE_CLIP"]
      + " clip_frames=1 play=tone sent=0 underruns=0")
FAKE
# Python: esptool only notes the write; FAKE_NO_MAX drops clip_image.py's own
# bound (in its calls only), so that the one in clip.sh is tested.
cat > "$work/bin/python" <<'FAKE'
#!/bin/sh
if [ "$1" = "-m" ] && [ "$2" = esptool ]; then
	echo "$*" >> "$WRITES"
	exit 0
fi
if [ -n "${FAKE_NO_MAX:-}" ] && case "$*" in *clip_image.py*) true ;; *) false ;; esac; then
	# Rebuild the arguments without "--max-size N", quoted as they came.
	n=$#
	skip=
	while [ "$n" -gt 0 ]; do
		a=$1
		shift
		n=$((n - 1))
		if [ -n "$skip" ]; then skip=; continue; fi
		if [ "$a" = --max-size ]; then skip=1; continue; fi
		set -- "$@" "$a"
	done
	exec python3 "$@" --max-size 99999999
fi
exec python3 "$@"
FAKE
chmod +x "$work/bin/ffmpeg" "$work/bin/python"
touch "$work/in.wav"

# sha256 of n fake frames, as clip_image.py prints it.
sha_of() {
	python3 -c "import hashlib, sys; print(hashlib.sha256((b'\xad' + bytes(56)) * int(sys.argv[1])).hexdigest())" "$1"
}

# run NAME FRAMES CLIP EXPECT RC TEXT [ENV...]: EXPECT is write or nowrite,
# RC the exit status of clip.sh, TEXT a fixed string its output must contain.
run() {
	name=$1 frames=$2 clip=$3 expect=$4 want_rc=$5 text=$6
	shift 6
	rm -f "$work/writes"
	env PATH="$work/bin:$PATH" MIC_PORT=/dev/null MIC_ADDR=00-00-00-00-00-00 \
		PYTHON="$work/bin/python" WRITES="$work/writes" FAKE_FRAMES="$frames" \
		FAKE_CLIP="$clip" "$@" sh "$work/scripts/clip.sh" "$work/in.wav" \
		> "$work/out" 2>&1
	rc=$?
	if [ -s "$work/writes" ]; then got=write; else got=nowrite; fi
	# One write, to the clip partition, and nothing else.
	if [ "$got" = write ] && { [ "$(wc -l < "$work/writes")" -ne 1 ] ||
		! grep -q "^-m esptool --port /dev/null write_flash 0x170000 [^ ]*clip.bin$" \
			"$work/writes"; }; then
		got="other writes: $(tr '\n' '|' < "$work/writes")"
	fi
	if [ "$rc" != "$want_rc" ]; then
		got="$got, exit $rc"
		expect="$expect, exit $want_rc"
	fi
	if ! grep -qF -- "$text" "$work/out"; then
		got="$got, no \"$text\" in the output"
	fi
	if [ "$got" = "$expect" ]; then
		echo "ok   $name"
	else
		echo "FAIL $name: expected $expect, got $got"
		sed 's/^/     /' "$work/out"
		fails=$((fails + 1))
	fi
}

sha=$(sha_of 100)
prefix=$(echo "$sha" | cut -c1-63)
most=40240

run "same clip: no write" 100 "$sha" nowrite 0 "already holds this clip"
run "other clip: write" 100 "$(sha_of 101)" write 0 "clip written"
run "no clip: write" 100 none write 0 "clip written"
run "prefix of the sha: write" 100 "$prefix" write 0 "clip written"
run "sha with more after it: write" 100 "${sha}0" write 0 "clip written"
run "full partition: write" "$most" none write 0 "clip written"
run "one frame over, clip_image.py: no write" $((most + 1)) none nowrite 1 "do not fit"
run "one frame over, clip.sh bound: no write" $((most + 1)) none nowrite 1 \
	"does not fit the clip partition" FAKE_NO_MAX=1
run "303 s: no write" 40400 none nowrite 1 "40400 frames (303.0 s) do not fit"

sh "$work/scripts/clip.sh" > "$work/out" 2>&1
rc=$?
if [ "$rc" = 2 ] && grep -qF "usage: clip.sh AUDIO_FILE" "$work/out"; then
	echo "ok   no argument: usage, exit 2"
else
	echo "FAIL no argument: exit $rc"
	sed 's/^/     /' "$work/out"
	fails=$((fails + 1))
fi

[ "$fails" = 0 ] && echo "all passed" || echo "$fails failed"
[ "$fails" = 0 ]
