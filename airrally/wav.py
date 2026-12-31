# SPDX-License-Identifier: GPL-3.0-or-later
"""16-bit PCM WAV files."""

import array
import sys
import wave


def write_wav(path, channels, rate):
    """Write a list of equal-length array('h') channels, interleaved."""
    n = len(channels)
    out = array.array("h", bytes(2 * n * len(channels[0])))
    for i, ch in enumerate(channels):
        out[i::n] = ch
    if sys.byteorder == "big":
        out.byteswap()
    with wave.open(path, "wb") as w:
        w.setnchannels(n)
        w.setsampwidth(2)
        w.setframerate(rate)
        w.writeframes(out.tobytes())


def read_wav(path):
    with wave.open(path, "rb") as w:
        n, rate = w.getnchannels(), w.getframerate()
        if w.getsampwidth() != 2:
            raise ValueError("only 16-bit WAV is supported")
        data = array.array("h", w.readframes(w.getnframes()))
    if sys.byteorder == "big":
        data.byteswap()
    return [data[i::n] for i in range(n)], rate
