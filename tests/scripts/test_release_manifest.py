#!/usr/bin/env python3
# SPDX-License-Identifier: Apache-2.0
"""Tests of scripts/release_manifest.py:
    python3 tests/scripts/test_release_manifest.py
"""

import json
import os
import sys
import tempfile
import unittest

sys.path.insert(0, os.path.join(os.path.dirname(__file__), "..", "..", "scripts"))
import release_manifest  # noqa: E402

# As a build writes them, cut down.
RUNNERS = """\
flash-runner: esp32
args:
  esp32:
    - --esp-monitor-baud=115200
    - --esp-idf-path=/a
    - --esp-app-address=0x1000
    - --esp-flash-size=4MB
    - --esp-flash-freq=40m
    - --esp-flash-mode=dio
    - --esp-idf-path=/b
"""
DTS = """\
\t\t\t\t\tclip_partition: partition@170000 {
\t\t\t\t\t\tcompatible = "zephyr,mapped-partition"; /* in a.overlay:17 */
\t\t\t\t\t\treg = < 0x170000 0x230000 >;            /* in a.overlay:18 */
\t\t\t\t\t\tlabel = "clip";
\t\t\t\t\t};
"""


def header(fw="0123456789ab", ver="0.1.0"):
    return f'#define FW_ID "{fw}"\n#define FW_VER "{ver}"\n'


def make(tag="v0.1.0", runners=RUNNERS, dts=DTS, hdr=None, size=1000):
    return release_manifest.manifest(tag, runners, dts, header() if hdr is None else hdr,
                                     "app.bin", size)


class ManifestTest(unittest.TestCase):
    def test_manifest(self):
        self.assertEqual(make(), {
            "tag": "v0.1.0", "version": "0.1.0", "fw": "0123456789ab", "chip": "esp32",
            "flash_mode": "dio", "flash_freq": "40m", "flash_size": "4MB",
            "app": {"file": "app.bin", "offset": "0x1000"},
            "clip": {"offset": "0x170000", "size": "0x230000"},
        })

    def test_pre_release(self):
        self.assertEqual(make("v0.2.0-rc.1", hdr=header(ver="0.2.0-rc.1"))["version"],
                         "0.2.0-rc.1")

    def test_refuses_another_version(self):
        for tag, ver in (("v0.1.0", "dev"), ("v0.1.0", "0.1.1"), ("0.1.0", "0.1.0"),
                         ("x0.1.0", "0.1.0"), ("v0.1.0", None)):
            hdr = header(ver=ver) if ver else '#define FW_ID "0123456789ab"\n'
            with self.subTest(tag=tag, ver=ver), self.assertRaisesRegex(ValueError, "ver="):
                make(tag, hdr=hdr)

    def test_refuses_a_build_that_is_not_a_clean_commit(self):
        for fw in ("0123456789ab-dirty", "unknown", "0123456789a", "0123456789abc",
                   "0123456789AB"):
            with self.subTest(fw=fw), self.assertRaisesRegex(ValueError, "fw="):
                make(hdr=header(fw=fw))

    def test_refuses_missing_flash_settings(self):
        for name in ("app-address", "flash-mode", "flash-freq", "flash-size"):
            runners = "".join(line for line in RUNNERS.splitlines(True) if name not in line)
            with self.subTest(name=name), self.assertRaisesRegex(ValueError, name):
                make(runners=runners)

    def test_first_of_repeated_arguments(self):
        self.assertEqual(release_manifest.esp32_args(RUNNERS)["idf-path"], "/a")

    def test_refuses_an_app_that_reaches_the_clip(self):
        self.assertEqual(make(size=0x16F000)["app"]["offset"], "0x1000")
        with self.assertRaisesRegex(ValueError, "inside the clip partition"):
            make(size=0x16F001)

    def test_refuses_a_devicetree_without_clip(self):
        with self.assertRaisesRegex(ValueError, "clip_partition"):
            make(dts=DTS.replace("clip_partition", "storage_partition"))


class MainTest(unittest.TestCase):
    def build(self, tmp, hdr):
        for d in ("zephyr", "fw_id"):
            os.makedirs(os.path.join(tmp, d))
        for path, text in (("zephyr/runners.yaml", RUNNERS), ("zephyr/zephyr.dts", DTS),
                           ("fw_id/fw_id.h", hdr)):
            with open(os.path.join(tmp, path), "w") as f:
                f.write(text)
        with open(os.path.join(tmp, "zephyr", "zephyr.bin"), "wb") as f:
            f.write(bytes(100))

    def test_writes_the_manifest(self):
        with tempfile.TemporaryDirectory() as tmp:
            self.build(tmp, header())
            out = os.path.join(tmp, "m.json")
            release_manifest.main(["v0.1.0", tmp, "app.bin", out])
            with open(out) as f:
                self.assertEqual(json.load(f)["fw"], "0123456789ab")

    def test_writes_nothing_for_another_build(self):
        with tempfile.TemporaryDirectory() as tmp:
            self.build(tmp, header(ver="dev"))
            out = os.path.join(tmp, "m.json")
            with self.assertRaises(SystemExit) as e:
                release_manifest.main(["v0.1.0", tmp, "app.bin", out])
            self.assertIn("ver=dev", str(e.exception.code))
            self.assertFalse(os.path.exists(out))

    def test_usage(self):
        with self.assertRaises(SystemExit) as e:
            release_manifest.main(["v0.1.0"])
        self.assertIn("TAG BUILD_DIR APP_FILE OUT.json", str(e.exception.code))


if __name__ == "__main__":
    unittest.main()
