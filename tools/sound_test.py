#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
"""Render the listening test from build/import into build/soundtest. Plays nothing by itself."""

import argparse
import json
import os
import sys

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
sys.path.insert(0, ROOT)
from airrally import audio, wav  # noqa: E402


def main(argv=None):
    ap = argparse.ArgumentParser(description="Render the Air Rally listening test.")
    ap.add_argument("--start", type=float, default=0.0, help="seconds into the song (default 0)")
    ap.add_argument("--seconds", type=float, default=55.0, help="length of the excerpt (default 55)")
    args = ap.parse_args(argv)
    source = os.path.join(ROOT, "build", "import")
    if not os.path.isfile(os.path.join(source, "chart.json")):
        sys.stderr.write("Run tools/import_disc.py first.\n")
        return 1
    out = os.path.join(ROOT, "build", "soundtest")
    os.makedirs(out, exist_ok=True)
    result = audio.render_excerpt(source, args.start, args.seconds)
    paths = [os.path.join(out, "1_music_and_cues.wav"), os.path.join(out, "2_cues_only.wav")]
    wav.write_wav(paths[0], result["full"], result["rate"])
    wav.write_wav(paths[1], result["cues"], result["rate"])
    with open(os.path.join(out, "timing.json"), "w", encoding="utf-8") as fh:
        json.dump(result["timing"], fh, indent=1)

    print("\nSound start compared with its beat, in ms (negative = early), at 10% of the sound's peak:")
    groups = {}
    for row in result["timing"]:
        if row["offset_ms"] is not None:
            label = "%s %s" % (row["kind"], row["who"]) if row["who"] else row["kind"]
            groups.setdefault(label, []).append(row["offset_ms"])
    for label, values in sorted(groups.items()):
        values.sort()
        print("  %-16s n=%-3d min %7.1f  median %7.1f  max %7.1f"
              % (label, len(values), values[0], values[len(values) // 2], values[-1]))
    silent = [r for r in result["timing"] if r["offset_ms"] is None]
    print("  %d cues made no sound (the game mutes some voices during slow exchanges)." % len(silent))
    print("Master gain %.3f (both files).\n" % result["gain"])
    for path in paths:
        print(path)
    return 0


if __name__ == "__main__":
    sys.exit(main())
