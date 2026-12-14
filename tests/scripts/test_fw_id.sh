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

# check NAME ID DIR [-DGIT=...]: the header written for DIR, with FW_ID ID
# and FW_VER $ver.
ver=dev
check() {
	name=$1 want=$2 dir=$3
	shift 3
	rm -f "$work/fw_id.h"
	cmake -DSRC="$dir" -DOUT="$work/fw_id.h" "$@" -P "$script" > /dev/null 2>&1
	got=$(cat "$work/fw_id.h" 2> /dev/null)
	exp=$(printf '#define FW_ID "%s"\n#define FW_VER "%s"' "$want" "$ver")
	if [ "$got" = "$exp" ]; then
		echo "ok   $name"
	else
		echo "FAIL $name: got '$got', want '$exp'"
		fails=$((fails + 1))
	fi
}

git_q() {
	d=$1
	shift
	git -C "$d" -c user.name=t -c user.email=t@t -c commit.gpgsign=false -c tag.gpgsign=false "$@"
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

# Versions from tags on the commit.
git_q "$repo" tag v0.1.0
ver=0.1.0; check "release tag" "$sha" "$repo/app"
echo two > "$repo/README"
ver=dev; check "a tagged commit with changes" "$sha-dirty" "$repo/app"
git -C "$repo" checkout -q -- README
git_q "$repo" tag v0.1.0-rc.1
ver=0.1.0; check "a release wins over a pre-release" "$sha" "$repo/app"
git -C "$repo" tag -d v0.1.0 > /dev/null
ver=0.1.0-rc.1; check "a pre-release alone" "$sha" "$repo/app"
git_q "$repo" tag v0.1.0-rc.2
ver=0.1.0-rc.2; check "the higher pre-release" "$sha" "$repo/app"
git -C "$repo" tag -d v0.1.0-rc.2 > /dev/null
git_q "$repo" tag -a -m two v0.2.0
ver=0.2.0; check "an annotated tag" "$sha" "$repo/app"
git_q "$repo" tag v0.10.0
ver=0.10.0; check "versions compare as numbers" "$sha" "$repo/app"
git -C "$repo" tag -d v0.1.0-rc.1 v0.2.0 v0.10.0 > /dev/null
for t in v1.2 v01.0.0 v1.0.0+build release-1.0.0; do
	git_q "$repo" tag "$t"
done
ver=dev; check "no semver tag" "$sha" "$repo/app"
git -C "$repo" tag -d v1.2 v01.0.0 v1.0.0+build release-1.0.0 > /dev/null
git_q "$repo" tag v0.3.0
echo three > "$repo/README"
git_q "$repo" commit -q -am three
sha=$(git -C "$repo" rev-parse HEAD | cut -c1-12)
ver=dev; check "a commit after the tag" "$sha" "$repo/app"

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
