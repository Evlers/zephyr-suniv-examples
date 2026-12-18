#!/usr/bin/env python3
# Copyright (c) 2026 Evlers
# SPDX-License-Identifier: Apache-2.0
"""Trim a PCM16 WAV file: trim_wav.py SRC DST START_SECONDS SECONDS."""

import sys
import wave


def main():
    if len(sys.argv) != 5:
        sys.exit(__doc__)
    src, dst = sys.argv[1], sys.argv[2]
    start = float(sys.argv[3])
    seconds = float(sys.argv[4])
    with wave.open(src, "rb") as r:
        if r.getsampwidth() != 2:
            sys.exit(f"{src}: only 16-bit PCM is supported")
        ch, rate = r.getnchannels(), r.getframerate()
        first = int(start * rate)
        frames = int(seconds * rate)
        r.setpos(min(first, r.getnframes()))
        data = r.readframes(frames)
        with wave.open(dst, "wb") as w:
            w.setnchannels(ch)
            w.setsampwidth(2)
            w.setframerate(rate)
            w.writeframes(data)
    print(f"{dst}: {ch}ch {rate}Hz {len(data) // (2 * ch) / rate:.2f}s "
          f"({len(data)} bytes)")


if __name__ == "__main__":
    main()
