#!/usr/bin/env python3
# Copyright (c) 2026 Evlers
# SPDX-License-Identifier: Apache-2.0
"""Generate small PCM16 WAV test signals for the audio example."""

import argparse
import array
import math
import os
import sys
import wave


def write_wav(path, rate, channels, samples):
    data = array.array("h", samples)
    if sys.byteorder != "little":
        data.byteswap()
    with wave.open(path, "wb") as w:
        w.setnchannels(channels)
        w.setsampwidth(2)
        w.setframerate(rate)
        w.writeframes(data.tobytes())
    frames = len(samples) // channels
    print("%-32s %6u Hz %s %5.1f s" %
          (os.path.basename(path), rate, "mono  " if channels == 1 else "stereo",
           frames / rate))


def scale(dbfs):
    return 10.0 ** (dbfs / 20.0)


def sine(rate, freq, seconds, dbfs=-1.0, channels=2,
         left_freq=None, right_freq=None):
    frames = int(rate * seconds)
    amp = 32767.0 * scale(dbfs)
    lf = left_freq if left_freq is not None else freq
    rf = right_freq if right_freq is not None else freq
    out = array.array("h")
    for n in range(frames):
        t = n / rate
        if channels == 1:
            out.append(int(round(amp * math.sin(2.0 * math.pi * lf * t))))
        else:
            out.append(int(round(amp * math.sin(2.0 * math.pi * lf * t))))
            out.append(int(round(amp * math.sin(2.0 * math.pi * rf * t))))
    return out


def log_sweep(rate, f0, f1, seconds, dbfs=-6.0, channels=2):
    frames = int(rate * seconds)
    amp = 32767.0 * scale(dbfs)
    k = math.log(f1 / f0)
    out = array.array("h")
    for n in range(frames):
        t = n / rate
        phase = f0 * seconds / k * (math.exp(k * t / seconds) - 1.0)
        v = int(round(amp * math.sin(2.0 * math.pi * phase)))
        for _ in range(channels):
            out.append(v)
    return out


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--out", default=".",
                        help="output directory (default: current directory)")
    args = parser.parse_args()
    os.makedirs(args.out, exist_ok=True)

    def target(name):
        return os.path.join(args.out, name)

    write_wav(target("sine_1k_48k_stereo.wav"), 48000, 2,
              sine(48000, 1000.0, 5.0, dbfs=-1.0))
    write_wav(target("sine_1k_44k1_stereo.wav"), 44100, 2,
              sine(44100, 1000.0, 5.0, dbfs=-1.0))
    write_wav(target("sine_1k_16k_mono.wav"), 16000, 1,
              sine(16000, 1000.0, 3.0, channels=1, dbfs=-1.0))
    write_wav(target("sweep_20-20k_48k_stereo.wav"), 48000, 2,
              log_sweep(48000, 20.0, 20000.0, 10.0))
    write_wav(target("lr_440-880_48k_stereo.wav"), 48000, 2,
              sine(48000, 0.0, 3.0, dbfs=-6.0,
                   left_freq=440.0, right_freq=880.0))
    write_wav(target("zeros_48k_stereo.wav"), 48000, 2,
              array.array("h", [0]) * (48000 * 2 * 5))


if __name__ == "__main__":
    main()
