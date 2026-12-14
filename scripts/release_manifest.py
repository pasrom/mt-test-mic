#!/usr/bin/env python3
# SPDX-License-Identifier: Apache-2.0
"""Write the flash manifest of a release from its firmware build.

release_manifest.py TAG BUILD_DIR APP_FILE OUT.json
    TAG is the release tag (v0.1.0), BUILD_DIR the build of the firmware,
    APP_FILE the name its zephyr.bin is published under. Fails, and writes
    nothing, unless the build is of TAG: its ver is TAG without the "v" and
    its fw a clean 12-digit commit. The flash settings and the app's offset
    come from the build's runners.yaml, the clip partition from its
    devicetree; the app must end before the clip partition starts.
"""

import json
import os
import re
import sys


def esp32_args(runners_yaml):
    """The --esp-NAME=VALUE arguments of the esp32 runner, as {NAME: VALUE}."""
    args = {}
    for m in re.finditer(r"^\s*- --esp-([a-z-]+)=(\S+)\s*$", runners_yaml, re.M):
        args.setdefault(m.group(1), m.group(2))
    return args


def clip_partition(dts):
    """(offset, size) of clip_partition in the final devicetree."""
    m = re.search(r"clip_partition: partition@[0-9a-f]+ \{[^}]*?reg = < (0x[0-9a-f]+) (0x[0-9a-f]+) >",
                  dts)
    if not m:
        raise ValueError("no clip_partition in the devicetree")
    return int(m.group(1), 16), int(m.group(2), 16)


def fw_id(header):
    """(FW_ID, FW_VER) from the build's fw_id.h."""
    vals = dict(re.findall(r'^#define (FW_ID|FW_VER) "([^"]*)"$', header, re.M))
    return vals.get("FW_ID"), vals.get("FW_VER")


def manifest(tag, runners_yaml, dts, header, app_file, app_size):
    fw, ver = fw_id(header)
    if ver != tag[1:] or not tag.startswith("v"):
        raise ValueError(f"the build has ver={ver}, not the version of {tag}")
    if not fw or not re.fullmatch(r"[0-9a-f]{12}", fw):
        raise ValueError(f"the build has fw={fw}, not a clean commit")
    args = esp32_args(runners_yaml)
    for name in ("app-address", "flash-mode", "flash-freq", "flash-size"):
        if name not in args:
            raise ValueError(f"no --esp-{name} in runners.yaml")
    app = int(args["app-address"], 16)
    clip, clip_size = clip_partition(dts)
    if app + app_size > clip:
        raise ValueError(f"the app ends at 0x{app + app_size:x}, inside the clip partition")
    return {
        "tag": tag,
        "version": ver,
        "fw": fw,
        "chip": "esp32",
        "flash_mode": args["flash-mode"],
        "flash_freq": args["flash-freq"],
        "flash_size": args["flash-size"],
        "app": {"file": app_file, "offset": f"0x{app:x}"},
        "clip": {"offset": f"0x{clip:x}", "size": f"0x{clip_size:x}"},
    }


def main(argv=None):
    argv = sys.argv[1:] if argv is None else argv
    if len(argv) != 4:
        sys.exit(__doc__.strip().splitlines()[2].strip())
    tag, build, app_file, out = argv

    def read(*path):
        with open(os.path.join(build, *path)) as f:
            return f.read()

    try:
        m = manifest(tag, read("zephyr", "runners.yaml"), read("zephyr", "zephyr.dts"),
                     read("fw_id", "fw_id.h"), app_file,
                     os.path.getsize(os.path.join(build, "zephyr", "zephyr.bin")))
    except (OSError, ValueError) as e:
        sys.exit(f"{build}: {e}")
    with open(out, "w") as f:
        json.dump(m, f, indent=2)
        f.write("\n")


if __name__ == "__main__":
    main()
