#!/usr/bin/env python3
# SPDX-License-Identifier: Apache-2.0
"""Talk to the MT Test Mic serial console without resetting the board.

mic_serial.py PORT cmd LINE [LINE...]   send each line, print the answer, exit 1 on an error
mic_serial.py PORT cmd --once LINE...   the same, one attempt per line, stop at the first unanswered
mic_serial.py PORT reset                 hard-reset the board (EN over RTS)

Each line goes out with a request tag ("status #001a2b3c"), which the board
repeats in its answers ("cmd: ok status #001a2b3c", "status: req=#001a2b3c
..."). Only answers with the tag count, so a line that the serial path delivers
twice or late can never pass for the answer to a later request. The tag is not
printed. A refused command is followed by a line with the reason, where the
firmware gives one ("play: req=#001a2b3c ..."), which is printed too.

Firmware without tags refuses every tagged line. When a tagged line is refused,
a tagged "status" (which takes no arguments) tells the two apart: refused as
well, the firmware takes no tags, and the line is sent again without one; that
is reported, since its answer is then not tied to the request.
"""

import secrets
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
    """Lines read until deadline[0], which the caller may move."""
    buf = b""
    while time.monotonic() < deadline[0]:
        # What has arrived, or one byte: a read of more waits for the
        # port's timeout unless all of it is there.
        buf += s.read(max(1, s.in_waiting))
        while b"\n" in buf:
            line, buf = buf.split(b"\n", 1)
            yield line.decode("utf-8", "replace").rstrip("\r")


# How long to wait for an answer, and for the reason line after a refusal.
ANSWER_TIMEOUT = 3.0
REASON_TIMEOUT = 0.5

# Commands the reconnect thread answers after "cmd: ok", with this prefix.
ASYNC = {"status": "status: ", "forget": "forget: "}


def find(line, marker):
    """The line from marker on: a log line of another thread may have been
    printed into the same line."""
    i = line.find(marker)
    return None if i < 0 else line[i:]


def new_tag():
    """A tag as the board takes and prints it: 8 hex digits."""
    return format(secrets.randbits(32), "08x")


def send(s, text, tag):
    """Send one command; return its answer lines, or None without an answer.
    With a tag, only lines that carry it are taken; they are returned
    without it."""
    line = f"{text} #{tag}" if tag else text
    s.reset_input_buffer()
    s.write(line.encode() + b"\r\n")
    # What follows "cmd: ok": the answer of the reconnect thread, if any.
    follow = ASYNC.get(text.strip())
    if follow is not None and tag:
        follow += f"req=#{tag} "
    answer = []
    reason = False
    deadline = [time.monotonic() + ANSWER_TIMEOUT]
    for got_line in lines(s, deadline):
        if not answer:
            got = find(got_line, "cmd: ")
            if got is None:
                continue
            if tag and got != f"cmd: ok {line}" and not (
                got.startswith("cmd: error ") and got.endswith(f" {line}")
            ):
                continue
            answer.append(got)
            if got.startswith("cmd: error"):
                if not tag:
                    break
                # The reason follows at once, if the firmware gives one:
                # "<command>: req=#<tag> <reason>".
                reason = True
                deadline[0] = time.monotonic() + REASON_TIMEOUT
            elif follow is None:
                break
        elif reason:
            got = find(got_line, f": req=#{tag} ")
            if got is not None:
                # The command's name comes before the tag.
                name = got_line[: len(got_line) - len(got)].split()[-1:]
                answer.append("".join(name) + got)
                break
        elif follow is not None:
            got = find(got_line, follow)
            if got is not None:
                answer.append(got)
                break
    if not answer or (follow is not None and not reason and len(answer) == 1):
        return None
    if tag:
        answer = [a.replace(f" #{tag}", "").replace(f"req=#{tag} ", "") for a in answer]
    return answer


def takes_tags(s):
    """Whether the firmware takes request tags: a tagged "status", which has
    no arguments to refuse, is refused only by firmware without tags."""
    probe = send(s, "status", new_tag())
    return probe is None or not probe[0].startswith("cmd: error")


def ask(s, text):
    """send() with a new tag, and without one for firmware that refuses it."""
    answer = send(s, text, new_tag())
    if answer is not None and answer[0].startswith("cmd: error -22 ") and not takes_tags(s):
        print(f"{text!r}: the firmware takes no request tag; the answer is not"
              " tied to the request", file=sys.stderr)
        return send(s, text, None)
    return answer


def cmd(s, args, tries=3):
    rc = 0
    for text in args:
        # Every command can be repeated without harm; one whose answer got
        # lost on the serial line is sent again, and the resend is reported.
        for attempt in range(tries):
            answer = ask(s, text)
            if answer is not None:
                break
            print(f"no answer to {text!r}, attempt {attempt + 1}", file=sys.stderr)
        if answer is None:
            print(f"no answer to {text!r}", file=sys.stderr)
            if tries == 1:
                # A board that does not answer once is not asked further.
                return 1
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
    if action == "cmd" and args[:1] == ["--once"]:
        sys.exit(cmd(s, args[1:], tries=1))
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
