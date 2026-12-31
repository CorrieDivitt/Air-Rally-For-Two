#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
"""Import Air Rally from your own Rhythm Heaven Fever disc into build/import.

    python tools/import_disc.py "D:\\path\\to\\your disc image.iso"
"""

import argparse
import os
import sys

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
sys.path.insert(0, ROOT)
from airrally import disc, importer  # noqa: E402


def main(argv=None):
    ap = argparse.ArgumentParser(description="Import Air Rally from your own disc.")
    ap.add_argument("source", help="disc image (ISO, RVZ, WBFS, ...) or a folder extracted by Dolphin")
    ap.add_argument("--nodtool", help="path to a nodtool you already have")
    ap.add_argument("--keep-disc", action="store_true", help="keep the extracted disc for a faster next import")
    args = ap.parse_args(argv)
    try:
        s = importer.run(args.source, os.path.join(ROOT, "build", "import"), os.path.join(ROOT, "build", "disc"),
                         args.nodtool, args.keep_disc)
    except disc.DiscImportError as exc:
        sys.stderr.write("\nImport failed: %s\n\n" % exc)
        return 1
    print("\nHits: %(cpu_hits)d CPU side, %(player_hits)d player side (%(fast)d fast, %(slow)d slow); "
          "demonstration presses: %(presses)d" % s)
    print("Music: %(music_seconds).2f s, %(beats)d beats at %(bpm).2f BPM. Sprite sheets: %(textures)d." % s)
    for item in s["skipped"]:
        print("Skipped: " + item)
    for command, names in s["unsupported"].items():
        print("Not simulated: %s (in %d sounds)" % (command, len(names)))
    for problem in s["problems"]:
        print("PROBLEM: " + problem)
    print("Written to build/import")
    return 1 if s["problems"] else 0


if __name__ == "__main__":
    sys.exit(main())
