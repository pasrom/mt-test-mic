#!/bin/sh
# SPDX-License-Identifier: Apache-2.0
# Tests of app/cmake/fw_id.cmake on throwaway git repositories:
#   sh tests/scripts/test_fw_id.sh
set -u
here=$(cd "$(dirname "$0")" && pwd)
script="$here/../../app/cmake/fw_id.cmake"
work=$(mktemp -d)
trap 'rm -rf "$work"' EXIT
fails=0

# check NAME WANT DIR [-DGIT=...]: the FW_ID line written for DIR.
check() {
	name=$1 want=$2 dir=$3
	shift 3
	rm -f "$work/fw_id.h"
	cmake -DSRC="$dir" -DOUT="$work/fw_id.h" "$@" -P "$script" > /dev/null 2>&1
	got=$(cat "$work/fw_id.h" 2> /dev/null)
	if [ "$got" = "#define FW_ID \"$want\"" ]; then
		echo "ok   $name"
	else
		echo "FAIL $name: got '$got', want '$want'"
		fails=$((fails + 1))
	fi
}

git_q() {
	d=$1
	shift
	git -C "$d" -c user.name=t -c user.email=t@t -c commit.gpgsign=false "$@"
}

# A repository with the app in a subdirectory, as here.
repo="$work/repo"
mkdir -p "$repo/app"
git init -q "$repo"
echo one > "$repo/app/CMakeLists.txt"
echo doc > "$repo/README"
git_q "$repo" add -A && git_q "$repo" commit -q -m one
sha=$(git -C "$repo" rev-parse HEAD | cut -c1-12)

check clean "$sha" "$repo/app"
echo new > "$repo/app/untracked.c"
check "untracked files are not a change" "$sha" "$repo/app"
echo two > "$repo/README"
check "a change outside the app is dirty" "$sha-dirty" "$repo/app"
git -C "$repo" checkout -q -- README
echo two > "$repo/app/CMakeLists.txt"
git -C "$repo" add app/CMakeLists.txt
check "a staged change is dirty" "$sha-dirty" "$repo/app"
git -C "$repo" reset -q --hard
check "git missing" unknown "$repo/app" -DGIT="$work/no-git"

# The app copied out of git, and into some other repository.
mkdir -p "$work/archive"
cp "$repo/app/CMakeLists.txt" "$work/archive/"
check "no repository" unknown "$work/archive"
other="$work/other"
mkdir -p "$other/app"
git init -q "$other"
echo x > "$other/README"
git_q "$other" add -A && git_q "$other" commit -q -m x
cp "$repo/app/CMakeLists.txt" "$other/app/"
check "untracked in another repository" unknown "$other/app"

# A repository without a commit yet.
fresh="$work/fresh"
mkdir -p "$fresh"
git init -q "$fresh"
cp "$repo/app/CMakeLists.txt" "$fresh/"
git -C "$fresh" add CMakeLists.txt
check "no commit" unknown "$fresh"

# The header is only rewritten when the value changes.
check "same value" "$sha" "$repo/app"
touch -t 200001010000 "$work/fw_id.h"
touch -t 200101010000 "$work/marker"
cmake -DSRC="$repo/app" -DOUT="$work/fw_id.h" -P "$script" > /dev/null 2>&1
if [ "$(find "$work/fw_id.h" -newer "$work/marker")" ]; then
	echo "FAIL the header was rewritten with the same value"
	fails=$((fails + 1))
else
	echo "ok   unchanged header kept"
fi

if [ $fails -ne 0 ]; then
	echo "$fails failed"
	exit 1
fi
echo "all passed"
