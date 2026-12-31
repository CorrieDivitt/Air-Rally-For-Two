# SPDX-License-Identifier: GPL-3.0-or-later
"""TRIAL, two shuttles: the song at 50 to 90% speed, same pitch, as music_50.wav ... beside a built game.

Needs an import and an ffmpeg with Rubber Band. Without these files the trial still runs, with the music lower in pitch.
The output is made from your disc and stays under build/.
"""

import array
import pathlib
import sys
import wave

ROOT = pathlib.Path(__file__).resolve().parent.parent
sys.path.insert(0, str(ROOT))
from airrally import tempo  # noqa: E402


def main():
    out = pathlib.Path(sys.argv[1]) if len(sys.argv) > 1 else ROOT / "build" / "twin"
    ffmpeg = tempo.find_ffmpeg()
    if not ffmpeg:
        sys.exit("no ffmpeg with Rubber Band found")
    with wave.open(str(ROOT / "build" / "import" / "music.wav"), "rb") as f:
        channels, rate = f.getnchannels(), f.getframerate()
        music = array.array("h", f.readframes(f.getnframes()))
    out.mkdir(parents=True, exist_ok=True)
    for percent in (50, 60, 70, 80, 90):
        speed = percent / 100
        late = int(round(tempo._lateness(ffmpeg, rate, speed)))
        got = tempo._filter(ffmpeg, music, channels, rate, speed)
        got = got[late * channels:] if late >= 0 else array.array("h", bytes(-2 * late * channels)) + got
        with wave.open(str(out / ("music_%d.wav" % percent)), "wb") as f:
            f.setnchannels(channels)
            f.setsampwidth(2)
            f.setframerate(rate)
            f.writeframes(got.tobytes())
        print("music_%d.wav: %.0f s" % (percent, len(got) / channels / rate))


if __name__ == "__main__":
    main()
