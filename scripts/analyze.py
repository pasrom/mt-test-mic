#!/usr/bin/env python3
# SPDX-License-Identifier: Apache-2.0
"""Print the sample rate, RMS level and dominant frequency of a 16-bit WAV file.

  analyze.py FILE [--expect-rate HZ] [--expect-dur S] [--expect-hz HZ]
             [--min-dbfs DB] [--max-dbfs DB] [--silent]

Exit 2 when the recording itself is wrong: not 16-bit PCM, or with --expect-rate
or --expect-dur another rate or length (tolerance 0.3 s or 10 %, the larger).
Exit 1 when the signal does not meet an expectation. --silent expects silence:
no sample above -60 dBFS. Not digital zero: the Mac's mSBC decoder conceals a
lost packet with a few samples of a few LSB, also when the board sends zeros.
"""

import argparse
import sys
import wave

import numpy as np


def stats(x, sr):
    rms = float(np.sqrt(np.mean(x**2))) if len(x) else 0.0
    db = 20 * np.log10(rms) if rms > 0 else -999.0
    if len(x) < 256:
        return db, 0.0
    sp = np.abs(np.fft.rfft(x * np.hanning(len(x))))
    f = np.fft.rfftfreq(len(x), 1 / sr)
    return db, float(f[np.argmax(sp[1:]) + 1])


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("file")
    ap.add_argument("--expect-rate", type=int)
    ap.add_argument("--expect-dur", type=float)
    ap.add_argument("--expect-hz", type=float)
    ap.add_argument("--hz-tolerance", type=float, default=10.0)
    ap.add_argument("--min-dbfs", type=float)
    ap.add_argument("--max-dbfs", type=float)
    ap.add_argument("--silent", action="store_true")
    a = ap.parse_args()

    w = wave.open(a.file)
    sr, n, ch = w.getframerate(), w.getnframes(), w.getnchannels()
    if w.getsampwidth() != 2 or w.getcomptype() != "NONE":
        print(f"FAIL: not 16-bit PCM ({w.getsampwidth() * 8}-bit, {w.getcomptype()})")
        sys.exit(2)
    raw = np.frombuffer(w.readframes(n), dtype=np.int16)
    if ch > 1:
        raw = raw.reshape(-1, ch)[:, 0]
    x = raw.astype(np.float64) / 32768.0
    db, hz = stats(x, sr)
    peak = int(np.max(np.abs(raw))) if len(raw) else 0
    print(
        f"rate={sr} dur={len(x) / sr:.2f}s rms={db:.1f}dBFS peak_hz={hz:.0f} peak={peak}"
    )

    bad = []
    if a.expect_rate is not None and sr != a.expect_rate:
        bad.append(f"rate {sr} != {a.expect_rate}")
    dur = len(x) / sr
    if a.expect_dur is not None and abs(dur - a.expect_dur) > max(
        0.3, a.expect_dur / 10
    ):
        bad.append(f"length {dur:.2f} s, not {a.expect_dur:.2f} s")
    for f in bad:
        print("FAIL:", f)
    if bad:
        sys.exit(2)

    fail = []
    if a.expect_hz is not None and abs(hz - a.expect_hz) > a.hz_tolerance:
        fail.append(
            f"frequency {hz:.0f} Hz not within {a.hz_tolerance:.0f} Hz of {a.expect_hz:.0f}"
        )
    if a.min_dbfs is not None and db < a.min_dbfs:
        fail.append(f"level {db:.1f} dBFS below {a.min_dbfs}")
    if a.max_dbfs is not None and db > a.max_dbfs:
        fail.append(f"level {db:.1f} dBFS above {a.max_dbfs}")
    if a.silent and peak > 32:
        fail.append(f"not silent, peak sample {peak}")
    for f in fail:
        print("FAIL:", f)
    sys.exit(1 if fail else 0)


if __name__ == "__main__":
    main()
