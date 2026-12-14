#!/usr/bin/env python3
# SPDX-License-Identifier: Apache-2.0
"""Tests for scripts/mic_serial.py against a scripted console, no board."""

import contextlib
import io
import os
import sys
import time
import types
import unittest

sys.modules.setdefault("serial", types.SimpleNamespace(Serial=None))
sys.path.insert(0, os.path.join(os.path.dirname(__file__), "..", "..", "scripts"))
import mic_serial  # noqa: E402

mic_serial.ANSWER_TIMEOUT = 1.0
mic_serial.REASON_TIMEOUT = 0.1


class Console:
    """Answers each written line with what reply(line) returns. Lines
    queued before a write stay unread: reset_input_buffer() drops them, as
    on the real port, unless stale is set, which plays a late delivery."""

    def __init__(self, reply, stale=b""):
        self.reply = reply
        self.out = b""
        self.stale = stale
        self.written = []

    def reset_input_buffer(self):
        self.out = b""

    def write(self, data):
        line = data.decode().strip()
        self.written.append(line)
        self.out += self.stale + "".join(f"{l}\n" for l in self.reply(line)).encode()
        self.stale = b""

    @property
    def in_waiting(self):
        return len(self.out)

    def read(self, n):
        data, self.out = self.out[:n], self.out[n:]
        if not data:
            time.sleep(0.01)
        return data


class SlowPort(Console):
    """read(n) as pyserial does it: it returns before its timeout only once
    it has n bytes."""

    TIMEOUT = 0.2

    def read(self, n):
        if len(self.out) < n:
            time.sleep(self.TIMEOUT)
        return super().read(n)


def tag_of(line):
    return line.rsplit("#", 1)[1]


def new_firmware(line):
    """Takes tags; "play clip" is refused with a reason."""
    name = line.split()[0]
    tag = tag_of(line) if "#" in line else None
    req = f"req=#{tag} " if tag else ""
    if name == "status":
        return [f"cmd: ok {line}", f"status: {req}bond=yes link=up"]
    if name == "play":
        return [f"cmd: error -134 {line}", f"play: {req}the audio link does not run mSBC"]
    if name == "gap" and line.split()[1] == "0":
        return [f"cmd: error -22 {line}"]
    return [f"cmd: ok {line}"]


def old_firmware(line):
    """Refuses a tagged line as an extra argument."""
    if "#" in line:
        return [f"cmd: error -22 {line}"]
    if line == "status":
        return [f"cmd: ok {line}", "status: bond=yes link=up"]
    return [f"cmd: ok {line}"]


def run(console, *args, tries=3):
    err = io.StringIO()
    out = io.StringIO()
    with contextlib.redirect_stdout(out), contextlib.redirect_stderr(err):
        rc = mic_serial.cmd(console, list(args), tries=tries)
    return rc, out.getvalue(), err.getvalue()


class TagTest(unittest.TestCase):
    def test_tag_format(self):
        for _ in range(50):
            tag = mic_serial.new_tag()
            self.assertRegex(tag, r"^[0-9a-f]{8}$")

    def test_tag_keeps_leading_zeros(self):
        """A small value still makes 8 digits, as the board requires."""
        real = mic_serial.secrets.randbits
        try:
            mic_serial.secrets.randbits = lambda bits: 0x2a
            self.assertEqual(mic_serial.new_tag(), "0000002a")
        finally:
            mic_serial.secrets.randbits = real

    def test_ok(self):
        c = Console(new_firmware)
        rc, out, err = run(c, "mute")
        self.assertEqual((rc, out, err), (0, "cmd: ok mute\n", ""))
        self.assertRegex(c.written[0], r"^mute #[0-9a-f]{8}$")

    def test_status_answer(self):
        rc, out, _ = run(Console(new_firmware), "status")
        self.assertEqual((rc, out), (0, "cmd: ok status\nstatus: bond=yes link=up\n"))

    def test_stale_answer_does_not_count(self):
        stale = b"cmd: ok status #00000001\nstatus: req=#00000001 bond=no link=down\n"
        rc, out, _ = run(Console(new_firmware, stale), "status")
        self.assertEqual((rc, out), (0, "cmd: ok status\nstatus: bond=yes link=up\n"))

    def test_refusal_with_reason(self):
        rc, out, _ = run(Console(new_firmware), "play clip")
        self.assertEqual(rc, 1)
        self.assertEqual(out, "cmd: error -134 play clip\nplay: the audio link does not run mSBC\n")

    def test_refusal_without_reason_is_quick(self):
        c = Console(new_firmware)
        t0 = time.monotonic()
        rc, out, err = run(c, "gap 0")
        # Only the short wait for a reason line, not the whole answer wait:
        # the probe that follows is answered at once.
        self.assertLess(time.monotonic() - t0, 0.6)
        self.assertEqual((rc, out), (1, "cmd: error -22 gap 0\n"))
        # A real -22 from firmware with tags: probed, not resent without a tag.
        self.assertNotIn("takes no request tag", err)
        self.assertEqual([w.split()[0] for w in c.written], ["gap", "status"])
        self.assertTrue(all("#" in w for w in c.written))

    def test_old_firmware(self):
        c = Console(old_firmware)
        rc, out, err = run(c, "status")
        self.assertEqual((rc, out), (0, "cmd: ok status\nstatus: bond=yes link=up\n"))
        self.assertIn("takes no request tag", err)
        self.assertEqual(c.written[-1], "status")

    def test_no_answer(self):
        c = Console(lambda line: [])
        rc, _, err = run(c, "mute")
        self.assertEqual(rc, 1)
        self.assertIn("no answer to 'mute'", err)


    def test_once_stops_at_the_first_silence(self):
        c = Console(lambda line: [])
        rc, _, _ = run(c, "unmute", "gap 1", tries=1)
        self.assertEqual(rc, 1)
        self.assertEqual(len(c.written), 1)

    def test_once_from_the_command_line(self):
        c = Console(lambda line: [])
        real_open, real_argv = mic_serial.open_port, sys.argv
        try:
            mic_serial.open_port = lambda port: c
            sys.argv = ["mic_serial.py", "/dev/null", "cmd", "--once", "unmute", "gap 1"]
            with contextlib.redirect_stderr(io.StringIO()):
                with self.assertRaises(SystemExit) as end:
                    mic_serial.main()
        finally:
            mic_serial.open_port, sys.argv = real_open, real_argv
        self.assertEqual(end.exception.code, 1)
        self.assertEqual(len(c.written), 1)
        self.assertTrue(c.written[0].startswith("unmute #"))

    def test_retries_without_once(self):
        c = Console(lambda line: [])
        rc, _, _ = run(c, "unmute", "gap 1")
        self.assertEqual(rc, 1)
        self.assertEqual([w.split()[0] for w in c.written], ["unmute"] * 3 + ["gap"] * 3)


def with_noise(reply, before=(), after_first=()):
    """reply() with lines added: before the answer, and right after its
    first line. "{tag}" stands for the request's tag."""
    def wrapped(line):
        tag = tag_of(line) if "#" in line else ""
        lines = reply(line)
        fill = lambda ls: [l.replace("{tag}", tag) for l in ls]
        return fill(before) + lines[:1] + fill(after_first) + lines[1:]
    return wrapped


class MatchTest(unittest.TestCase):
    """Lines that look like an answer but are not one."""

    def test_stale_status_after_ok(self):
        c = Console(with_noise(new_firmware, after_first=[
            "status: bond=no link=down",
            "status: req=#00000001 bond=no link=down"]))
        rc, out, _ = run(c, "status")
        self.assertEqual((rc, out), (0, "cmd: ok status\nstatus: bond=yes link=up\n"))

    def test_untagged_reason_after_error(self):
        c = Console(with_noise(new_firmware, after_first=[
            "play: an old reason", "play: req=#00000001 another request's reason"]))
        rc, out, _ = run(c, "play clip")
        self.assertEqual(out, "cmd: error -134 play clip\nplay: the audio link does not run mSBC\n")

    def test_error_echo_of_another_line(self):
        c = Console(with_noise(new_firmware, before=["cmd: error -22 mute #{tag}"]))
        rc, out, _ = run(c, "status")
        self.assertEqual((rc, out), (0, "cmd: ok status\nstatus: bond=yes link=up\n"))

    def test_probe_without_answer(self):
        """A probe that gets no answer leaves the refusal as it is."""
        def reply(line):
            if line.startswith("status"):
                return []
            return [f"cmd: error -22 {line}"]
        c = Console(reply)
        rc, out, err = run(c, "gap 0")
        self.assertEqual((rc, out), (1, "cmd: error -22 gap 0\n"))
        self.assertNotIn("takes no request tag", err)
        self.assertTrue(all("#" in w for w in c.written))

    def test_probe_only_on_einval(self):
        c = Console(new_firmware)
        rc, _, _ = run(c, "play clip")
        self.assertEqual(rc, 1)
        self.assertEqual(len(c.written), 1)

    def test_status_without_its_answer(self):
        c = Console(lambda line: [f"cmd: ok {line}"])
        rc, _, err = run(c, "status")
        self.assertEqual(rc, 1)
        self.assertIn("no answer to 'status'", err)


class ReadTest(unittest.TestCase):
    def test_answer_without_the_read_timeout(self):
        """An answer that is there is taken at once, not after the port's
        read timeout."""
        c = SlowPort(new_firmware)
        t0 = time.monotonic()
        rc, out, _ = run(c, "mute", "status")
        self.assertEqual(rc, 0)
        self.assertIn("status: bond=yes link=up", out)
        self.assertLess(time.monotonic() - t0, SlowPort.TIMEOUT)


if __name__ == "__main__":
    unittest.main()
