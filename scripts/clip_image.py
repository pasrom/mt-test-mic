#!/usr/bin/env python3
# SPDX-License-Identifier: Apache-2.0
"""Build the flash image of an audio clip (layout: app/src/clip_fmt.h).

clip_image.py IN.msbc OUT.bin [--max-size BYTES]
    wrap raw 57-byte mSBC frames, print the SHA-256 of the frames. Nothing is
    written when the image (header included) would be larger than BYTES, by
    default the size of clip_partition.
"""

import argparse
import hashlib
import struct
import sys
import zlib

FRAME_LEN = 57
SYNC = 0xAD
HDR_LEN = 64
# Size of clip_partition in app/boards/esp32_devkitc_esp32_procpu.overlay; it
# must match CLIP_OFFSET and CLIP_END in clip.sh (see tests/scripts).
PARTITION_SIZE = 2240 * 1024


def image(data):
    """The image of the frames in data, and their SHA-256."""
    if not data or len(data) % FRAME_LEN:
        raise ValueError(f"{len(data)} bytes, not a whole number of {FRAME_LEN}-byte frames")
    if any(data[i] != SYNC for i in range(0, len(data), FRAME_LEN)):
        raise ValueError(f"not mSBC frames (sync byte 0x{SYNC:02x} missing)")
    frames = len(data) // FRAME_LEN
    sha = hashlib.sha256(data).digest()
    hdr = b"MTCL" + struct.pack("<BBHII", 1, FRAME_LEN, 0, frames, zlib.crc32(data))
    hdr += sha + bytes(16)
    assert len(hdr) == HDR_LEN
    return hdr + data, sha


def main(argv=None):
    ap = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    ap.add_argument("src")
    ap.add_argument("out")
    ap.add_argument("--max-size", type=int, default=PARTITION_SIZE)
    a = ap.parse_args(argv)
    data = open(a.src, "rb").read()
    try:
        img, sha = image(data)
    except ValueError as e:
        sys.exit(f"{a.src}: {e}")
    if len(img) > a.max_size:
        frames = len(data) // FRAME_LEN
        most = (a.max_size - HDR_LEN) // FRAME_LEN
        sys.exit(
            f"{a.src}: {frames} frames ({frames * 7.5 / 1000:.1f} s) do not fit, "
            f"at most {most} frames ({most * 7.5 / 1000:.1f} s)"
        )
    with open(a.out, "wb") as f:
        f.write(img)
    print(sha.hex())


if __name__ == "__main__":
    main()
