#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
"""Import See-Saw from your own Rhythm Heaven Fever disc into build/import_seesaw.

    python tools/import_seesaw.py "D:\\path\\to\\your disc image.iso"
"""

import argparse
import os
import sys

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
sys.path.insert(0, ROOT)
from airrally import disc, seesaw  # noqa: E402


def main(argv=None):
    ap = argparse.ArgumentParser(description="Import See-Saw from your own disc.")
    ap.add_argument("source", help="disc image (ISO, RVZ, WBFS, ...) or a folder with the extracted disc")
    ap.add_argument("--nodtool", help="path to a nodtool you already have")
    ap.add_argument("--keep-disc", action="store_true", help="keep the extracted disc for a faster next import")
    args = ap.parse_args(argv)
    try:
        s = seesaw.run(args.source, os.path.join(ROOT, "build", "import_seesaw"), os.path.join(ROOT, "build", "disc_seesaw"),
                       args.nodtool, args.keep_disc)
    except disc.DiscImportError as exc:
        sys.stderr.write("\nImport failed: %s\n\n" % exc)
        return 1
    print("\nLandings: %(left)d left, %(right)d right; demonstration presses: %(presses)d" % s)
    print("Music: %(seconds).3f s in %(tempos)d tempo parts. Sprite sheets: %(textures)d." % s)
    for item in s["skipped"]:
        print("Skipped: " + item)
    for command, names in s["unsupported"].items():
        print("Not simulated: %s (in %d sounds)" % (command, len(names)))
    for problem in s["problems"]:
        print("PROBLEM: " + problem)
    print("Written to build/import_seesaw")
    return 1 if s["problems"] else 0


if __name__ == "__main__":
    sys.exit(main())
