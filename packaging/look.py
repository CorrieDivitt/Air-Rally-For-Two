# SPDX-License-Identifier: GPL-3.0-or-later
"""Run by the launcher as soon as a disc image was chosen: look.py DISC WORK ART GAME.EXE.

Checks the disc (its game ID first, so that another game is refused at once), unpacks it into WORK, where the installation then finds
it, and draws the launcher's pictures into ART. Prints "PROGRESS percent text", "FOUND name" once the disc is accepted, or
"ERROR text". A problem with the pictures alone is no error: the launcher keeps its own.
"""

import os
import shutil
import subprocess
import sys
import traceback

HERE = os.path.dirname(os.path.abspath(__file__))
os.environ["NODTOOL"] = os.environ.get("NODTOOL") or os.path.join(HERE, "nodtool.exe")
sys.path.insert(0, HERE if os.path.isdir(os.path.join(HERE, "airrally")) else os.path.dirname(HERE))
from airrally import brsar, chart, disc, dol, importer, scene, sprites  # noqa: E402

NEEDED = 1500 * 1000 * 1000
WRONG = "This is a different game or a different version. It has to be the USA version of Rhythm Heaven Fever, unchanged."
UNREADABLE = "This file could not be read as a Wii disc image. Choose your ISO, RVZ or WBFS file of Rhythm Heaven Fever (USA)."
QUIET = getattr(subprocess, "CREATE_NO_WINDOW", 0)


def tell(line):
    print(line, flush=True)


def game_id(source):
    """The disc's own game ID, without unpacking it."""
    done = subprocess.run([os.environ["NODTOOL"], "info", source], stdout=subprocess.PIPE, stderr=subprocess.STDOUT, creationflags=QUIET)
    for line in done.stdout.decode("utf-8", "replace").splitlines():
        if done.returncode == 0 and line.startswith("Game ID:"):
            return line.split(":", 1)[1].strip()
    return None


def pictures(root, art, exe):
    """What the pictures need of an import, then the game draws them. ART changes only when all of them are there."""
    source, new = art + ".source", art + ".new"
    for folder in (source, new):
        shutil.rmtree(folder, ignore_errors=True)
        os.makedirs(folder)
    try:
        code = dol.Dol(importer._read(root, "sys/main.dol"))
        archive = brsar.Archive(importer._read(root, importer.ARCHIVE))
        song = chart.build_chart(code, archive.name)
        song["music"]["volume"] = 1             # the import reads it with the music
        importer._write_json(os.path.join(source, "chart.json"), song)
        importer._write_json(os.path.join(source, "scene.json"), scene.build(code))
        art_files = sprites.export(importer._read(root, importer.SPRITES), os.path.join(source, "sprites"))
        importer._write_json(os.path.join(source, "sprites", "sprites.json"), art_files)
        tell("PROGRESS 70 Taking the pictures out")
        done = subprocess.run([exe, "--data", source, "--pictures", new], stdout=subprocess.PIPE, stderr=subprocess.STDOUT, timeout=120, creationflags=QUIET)
        if done.returncode:
            raise RuntimeError("the game drew no pictures: " + done.stdout.decode("utf-8", "replace").strip())
        shutil.rmtree(art, ignore_errors=True)
        os.replace(new, art)
    finally:
        for folder in (source, new):
            shutil.rmtree(folder, ignore_errors=True)


def main(source, work, art, exe):
    try:
        os.makedirs(os.path.dirname(work), exist_ok=True)
        tell("PROGRESS 10 Reading the disc's name")
        if not os.path.isfile(source):
            tell("ERROR " + ("Choose the disc image itself, not a folder." if os.path.isdir(source) else "That file is not there any more."))
            return 1
        found = game_id(source)
        if found is None:
            tell("ERROR " + UNREADABLE)
            return 1
        if found not in [v["game_id"] for v in disc.SUPPORTED.values()]:
            tell("ERROR " + WRONG)
            return 1
        if shutil.disk_usage(os.path.dirname(work)).free < NEEDED:
            tell("ERROR There is not enough free space on this drive. 1.5 GB is needed for a moment, and about 100 MB afterwards.")
            return 1
        tell("PROGRESS 25 Reading the disc")
        disc.say = lambda line: None
        shutil.rmtree(work, ignore_errors=True)
        shutil.rmtree(work + ".partial", ignore_errors=True)
        name = disc.import_disc(source, work)["name"]
    except disc.DiscImportError as exc:
        print(exc)
        tell("ERROR " + (WRONG if "not a supported version" in str(exc) else UNREADABLE if "could not read" in str(exc) else str(exc).splitlines()[0]))
        return 1
    except Exception as exc:
        traceback.print_exc(file=sys.stdout)
        tell("ERROR Something went wrong while reading the disc (%s)." % exc)
        return 1
    tell("PROGRESS 55 Taking the pictures out")
    tell("FOUND " + name)
    try:
        pictures(disc.find_partition_root(work), art, exe)
        tell("ART")
    except Exception:
        traceback.print_exc(file=sys.stdout)
    return 0


if __name__ == "__main__":
    sys.exit(main(os.path.abspath(sys.argv[1]), os.path.abspath(sys.argv[2]), os.path.abspath(sys.argv[3]), os.path.abspath(sys.argv[4])))
