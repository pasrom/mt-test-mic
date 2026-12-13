#!/usr/bin/env python3
# SPDX-License-Identifier: Apache-2.0
"""Talk to the MT Test Mic serial console without resetting the board.

mic_serial.py PORT cmd LINE [LINE...]   send each line, print the answer, exit 1 on an error
mic_serial.py PORT reset                 hard-reset the board (EN over RTS)
"""

import sys
import time

import serial


def open_port(port):
    s = serial.Serial()
    s.port = port
    s.baudrate = 115200
    s.timeout = 0.2
    # DTR/RTS drive IO0/EN through the DevKitC's auto-reset circuit: EN is
    # pulled low (reset) while RTS is asserted and DTR is not. The port opens
    # with both asserted; pyserial then applies DTR before RTS. Release RTS
    # first and DTR after the open, so that the board keeps running.
    s.dtr = True
    s.rts = False
    s.open()
    s.dtr = False
    return s


def lines(s, deadline):
    buf = b""
    while time.monotonic() < deadline:
        buf += s.read(4096)
        while b"\n" in buf:
            line, buf = buf.split(b"\n", 1)
            yield line.decode("utf-8", "replace").rstrip("\r")


# Commands the reconnect thread answers after "cmd: ok", with this prefix.
ASYNC = {"status": "status: ", "forget": "forget: "}


def find(line, marker):
    """The line from marker on: a log line of another thread may have been
    printed into the same line."""
    i = line.find(marker)
    return None if i < 0 else line[i:]


def send(s, text):
    """Send one command; return its answer lines, or None without an answer."""
    s.reset_input_buffer()
    s.write(text.encode() + b"\r\n")
    result = ASYNC.get(text.strip())
    answer = []
    for line in lines(s, time.monotonic() + 3.0):
        got = find(line, "cmd: ")
        if got is not None:
            answer.append(got)
            if got.startswith("cmd: error") or result is None:
                return answer
        elif result is not None and answer:
            got = find(line, result)
            if got is not None:
                return answer + [got]
    return None


def cmd(s, args):
    rc = 0
    for text in args:
        # Every command can be repeated without harm; one whose answer got
        # lost on the serial line is sent again, and the resend is reported.
        for attempt in range(3):
            answer = send(s, text)
            if answer is not None:
                break
            print(f"no answer to {text!r}, attempt {attempt + 1}", file=sys.stderr)
        if answer is None:
            print(f"no answer to {text!r}", file=sys.stderr)
            rc = 1
            continue
        print("\n".join(answer))
        if answer[0].startswith("cmd: error"):
            rc = 1
    return rc


def main():
    if len(sys.argv) < 3:
        sys.exit(__doc__)
    port, action, args = sys.argv[1], sys.argv[2], sys.argv[3:]
    s = open_port(port)
    if action == "cmd":
        sys.exit(cmd(s, args))
    if action == "reset":
        s.rts = True
        time.sleep(0.15)
        s.rts = False
        sys.exit(0)
    sys.exit(__doc__)


if __name__ == "__main__":
    main()
