#!/usr/bin/env python3
# SPDX-License-Identifier: Apache-2.0
"""Tests of scripts/clip_image.py: python3 tests/scripts/test_clip_image.py"""

import contextlib
import hashlib
import io
import os
import pathlib
import re
import struct
import sys
import tempfile
import unittest
import zlib

ROOT = pathlib.Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / "scripts"))
import clip_image  # noqa: E402

FRAME = bytes([clip_image.SYNC]) + bytes(clip_image.FRAME_LEN - 1)


def frames_for(seconds):
    return round(seconds * 1000 / 7.5)


class ClipImage(unittest.TestCase):
    def setUp(self):
        self.dir = tempfile.TemporaryDirectory()
        self.src = os.path.join(self.dir.name, "in.msbc")
        self.out = os.path.join(self.dir.name, "out.bin")

    def tearDown(self):
        self.dir.cleanup()

    def run_tool(self, frames, *args):
        with open(self.src, "wb") as f:
            f.write(FRAME * frames)
        stdout = io.StringIO()
        with contextlib.redirect_stdout(stdout):
            clip_image.main([self.src, self.out, *args])
        return stdout.getvalue().strip()

    def test_layout(self):
        # Frames that differ, so that order and content are checked.
        frames = [bytes([clip_image.SYNC, i]) + bytes(range(i, i + 55)) for i in range(3)]
        with open(self.src, "wb") as f:
            f.write(b"".join(frames))
        stdout = io.StringIO()
        with contextlib.redirect_stdout(stdout):
            clip_image.main([self.src, self.out])
        sha = stdout.getvalue().strip()
        img = open(self.out, "rb").read()

        self.assertEqual(len(img), 64 + 3 * 57)
        self.assertEqual(img[:4], b"MTCL")
        version, frame_len, reserved, count, crc = struct.unpack_from("<BBHII", img, 4)
        self.assertEqual((version, frame_len, reserved, count), (1, 57, 0, 3))
        payload = img[64:]
        self.assertEqual([payload[i:i + 57] for i in range(0, len(payload), 57)], frames)
        expected_sha = hashlib.sha256(b"".join(frames)).digest()
        self.assertEqual(crc, zlib.crc32(b"".join(frames)))
        self.assertEqual(img[16:48], expected_sha)
        self.assertEqual(img[48:64], bytes(16))
        self.assertEqual(sha, expected_sha.hex())

    def test_a_full_partition_fits(self):
        most = (clip_image.PARTITION_SIZE - clip_image.HDR_LEN) // clip_image.FRAME_LEN
        self.run_tool(most)
        self.assertLessEqual(os.path.getsize(self.out), clip_image.PARTITION_SIZE)

    def test_303_s_is_refused_before_any_write(self):
        with self.assertRaises(SystemExit) as e:
            self.run_tool(frames_for(303))
        self.assertIn("do not fit", str(e.exception.code))
        self.assertFalse(os.path.exists(self.out))

    def test_one_frame_over_is_refused(self):
        most = (clip_image.PARTITION_SIZE - clip_image.HDR_LEN) // clip_image.FRAME_LEN
        with self.assertRaises(SystemExit):
            self.run_tool(most + 1)
        self.assertFalse(os.path.exists(self.out))

    def test_max_size_option(self):
        with self.assertRaises(SystemExit):
            self.run_tool(2, "--max-size", str(clip_image.HDR_LEN + clip_image.FRAME_LEN))
        self.run_tool(1, "--max-size", str(clip_image.HDR_LEN + clip_image.FRAME_LEN))

    def test_not_msbc_is_refused(self):
        with open(self.src, "wb") as f:
            f.write(bytes(clip_image.FRAME_LEN))
        with self.assertRaises(SystemExit):
            clip_image.main([self.src, self.out])
        self.assertFalse(os.path.exists(self.out))

    def sha_of(self, path, *args):
        stdout = io.StringIO()
        with contextlib.redirect_stdout(stdout):
            clip_image.main(["--sha-of", path, *args])
        return stdout.getvalue().strip()

    def test_sha_of_an_image(self):
        sha = self.run_tool(3)
        self.assertEqual(self.sha_of(self.out), sha)
        size = str(os.path.getsize(self.out))
        self.assertEqual(self.sha_of(self.out, "--max-size", size), sha)
        with self.assertRaises(SystemExit) as e:
            self.sha_of(self.out, "--max-size", str(int(size) - 1))
        self.assertIn("larger than", str(e.exception.code))

    def test_sha_of_refuses_what_is_not_an_image(self):
        for data in (FRAME * 3, b"MTCL" + bytes(clip_image.HDR_LEN - 5)):
            with open(self.out, "wb") as f:
                f.write(data)
            with self.subTest(size=len(data)), self.assertRaises(SystemExit) as e:
                self.sha_of(self.out)
            self.assertIn("not a clip image", str(e.exception.code))

    def test_sha_of_takes_no_in_and_out(self):
        with contextlib.redirect_stderr(io.StringIO()), self.assertRaises(SystemExit) as e:
            clip_image.main(["--sha-of", self.out, self.src])
        self.assertEqual(e.exception.code, 2)


class PartitionAgrees(unittest.TestCase):
    """The overlay, clip_image.py and clip.sh name the same partition."""

    def test_overlay_clip_image_and_clip_sh(self):
        dts = (ROOT / "app/boards/esp32_devkitc_esp32_procpu.overlay").read_text()
        m = re.search(r"clip_partition: partition@([0-9a-f]+)\s*\{.*?reg = <0x([0-9a-f]+) DT_SIZE_K\((\d+)\)>",
                      dts, re.S)
        self.assertIsNotNone(m)
        node, offset, size = int(m.group(1), 16), int(m.group(2), 16), int(m.group(3)) * 1024
        self.assertEqual(node, offset)
        self.assertEqual(size, clip_image.PARTITION_SIZE)

        sh = (ROOT / "scripts/clip.sh").read_text()
        sh_offset = int(re.search(r"^CLIP_OFFSET=0x([0-9A-Fa-f]+)$", sh, re.M).group(1), 16)
        sh_end = int(re.search(r"^CLIP_END=0x([0-9A-Fa-f]+)$", sh, re.M).group(1), 16)
        self.assertEqual(sh_offset, offset)
        self.assertEqual(sh_end, offset + size)


if __name__ == "__main__":
    unittest.main()
