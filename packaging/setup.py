# SPDX-License-Identifier: GPL-3.0-or-later
"""Run by the game on its first start, or by the launcher: setup.py DISC OUT [UNPACKED]. Tells the game how far it is ("STEP n text") and what went wrong ("ERROR text").

Python, nodtool and ffmpeg are in this folder, so nothing is installed or downloaded.
"""

import os
import shutil
import sys
import traceback

HERE = os.path.dirname(os.path.abspath(__file__))
os.environ["PATH"] = HERE + os.pathsep + os.environ.get("PATH", "")
os.environ["NODTOOL"] = os.path.join(HERE, "nodtool.exe")
sys.path.insert(0, HERE)
from airrally import disc, importer  # noqa: E402

NEEDED = 1500 * 1000 * 1000            # bytes free while importing
STEPS = {"Extracting": 1, "Copying": 1, "Reading the chart": 2, "Decoding the music": 3, "Stretching": 4, "Rendering": 5, "Decoding sprites": 6}


def main(source, out, unpacked=None):
    log = open(os.path.join(os.path.dirname(out), "setup-log.txt"), "w", encoding="utf-8")

    def tell(line):
        print(line, flush=True)
        log.write(line + "\n")
        log.flush()

    def say(line):
        step = next((n for start, n in STEPS.items() if line.startswith(start)), None)
        tell("STEP %d %s" % (step, line.split(" (")[0]) if step else line.replace("\n", " "))

    def fail(message):
        for line in message.splitlines():
            tell("ERROR " + line.strip())
        return 1

    disc.say = say
    cache = unpacked or out + ".disc"          # look.py has checked and unpacked that disc already
    try:
        if shutil.disk_usage(os.path.dirname(out)).free < NEEDED:
            return fail("There is not enough free space on this drive. 1.5 GB is needed while the disc is read, and about 100 MB afterwards.")
        for left in (out + ".disc", cache + ".partial"):
            shutil.rmtree(left, ignore_errors=True)
        summary = importer.run(source, out, cache, say=say)
        if summary["problems"]:
            shutil.rmtree(out, ignore_errors=True)
            return fail("The disc was read, but something in it is not as expected: " + "; ".join(summary["problems"]))
    except disc.DiscImportError as exc:
        log.write(str(exc) + "\n")
        if "not a supported version" in str(exc):
            return fail("This is a different game or a different version. It has to be the USA version of Rhythm Heaven Fever, unchanged.")
        if "could not read" in str(exc):
            return fail("This file could not be read as a Wii disc image. Choose your ISO, RVZ or WBFS file of Rhythm Heaven Fever (USA).")
        return fail(str(exc))
    except Exception as exc:  # the player needs a sentence, the log gets the rest
        log.write(traceback.format_exc())
        return fail("Something went wrong (%s). Details are in setup-log.txt next to the game." % exc)
    finally:
        for left in (cache, cache + ".partial", out + ".partial"):
            shutil.rmtree(left, ignore_errors=True)
    tell("Done.")
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv[1], *[os.path.abspath(a) for a in sys.argv[2:4]]))
