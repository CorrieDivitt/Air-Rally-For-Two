# SPDX-License-Identifier: GPL-3.0-or-later
"""Make the version for other players: build/release/Air Rally.zip, everything included except the disc.

    python packaging/pack.py --nodtool PATH

Python and ffmpeg (with Rubber Band) are taken from this PC; Pillow draws the icon. Every file that goes in is named here, so nothing from a disc can.
"""

import argparse
import hashlib
import os
import shutil
import subprocess
import sys
import zipfile

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
sys.path.insert(0, ROOT)
sys.path.insert(0, os.path.join(ROOT, "packaging"))
from airrally import disc, tempo  # noqa: E402
import icon  # noqa: E402

LEAVE_OUT = {"test", "idlelib", "tkinter", "ensurepip", "site-packages", "turtledemo", "pydoc_data", "venv", "__pycache__", "unittest", "sqlite3", "curses"}
PARTS = ["_bz2.pyd", "_ctypes.pyd", "_hashlib.pyd", "_lzma.pyd", "_socket.pyd", "_ssl.pyd", "_wmi.pyd", "_zstd.pyd", "select.pyd", "unicodedata.pyd",
         "libcrypto-3.dll", "libssl-3.dll", "libffi-8.dll", "zlib1.dll"]
LAUNCHER, START = ["launcher.ps1", "core.ps1", "window.xaml"], "Start Air Rally.cmd"
FORBIDDEN = {".iso", ".rvz", ".wbfs", ".dol", ".szs", ".brsar", ".wav", ".png", ".raw", ".json", ".dtm", ".sav"}


def python(folder):
    home, name = sys.base_prefix, "python%d%d" % sys.version_info[:2]
    os.makedirs(folder)
    for f in ("python.exe", name + ".dll", "vcruntime140.dll", "vcruntime140_1.dll"):
        shutil.copy2(os.path.join(home, f), folder)
    for f in PARTS:
        shutil.copy2(os.path.join(home, "DLLs", f), folder)
    with open(os.path.join(folder, name + "._pth"), "w") as f:        # look nowhere else, whatever is installed on the PC
        f.write(name + ".zip\n.\n")
    lib = os.path.join(home, "Lib")
    with zipfile.ZipFile(os.path.join(folder, name + ".zip"), "w", zipfile.ZIP_DEFLATED) as z:
        for current, dirs, files in os.walk(lib):
            dirs[:] = [d for d in dirs if d not in LEAVE_OUT]
            for f in files:
                if f.endswith(".py"):
                    path = os.path.join(current, f)
                    z.write(path, os.path.relpath(path, lib))


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--nodtool", required=True)
    ap.add_argument("--out", default=os.path.join(ROOT, "build", "release"))
    args = ap.parse_args()
    out = os.path.abspath(args.out)
    top = os.path.join(out, "Air Rally")
    shutil.rmtree(top, ignore_errors=True)
    tools, licences = os.path.join(top, "tools"), os.path.join(top, "licences")
    os.makedirs(os.path.join(tools, "airrally"))
    os.makedirs(licences)

    with open(args.nodtool, "rb") as f:
        data = f.read()
    if hashlib.sha256(data).hexdigest() != disc.NODTOOL_ASSETS["nodtool-windows-x86_64.exe"]:
        sys.exit("that nodtool is not the pinned release")
    with open(os.path.join(tools, "nodtool.exe"), "wb") as f:
        f.write(data)
    ffmpeg = tempo.find_ffmpeg()
    if not ffmpeg:
        sys.exit("no ffmpeg with Rubber Band on this PC")
    ffmpeg = os.path.realpath(ffmpeg)
    shutil.copy2(ffmpeg, os.path.join(tools, "ffmpeg.exe"))
    shutil.copy2(os.path.join(os.path.dirname(os.path.dirname(ffmpeg)), "LICENSE"), os.path.join(licences, "ffmpeg.txt"))
    version = subprocess.run([ffmpeg, "-hide_banner", "-version"], stdout=subprocess.PIPE, text=True).stdout.splitlines()[0]
    python(os.path.join(tools, "python"))
    shutil.copy2(os.path.join(sys.base_prefix, "LICENSE.txt"), os.path.join(licences, "python.txt"))
    for f in sorted(os.listdir(os.path.join(ROOT, "airrally"))):
        if f.endswith(".py"):
            shutil.copy2(os.path.join(ROOT, "airrally", f), os.path.join(tools, "airrally"))
    for f in ("setup.py", "look.py"):
        shutil.copy2(os.path.join(ROOT, "packaging", f), tools)
    os.makedirs(os.path.join(top, "launcher"))
    for f in LAUNCHER:
        shutil.copy2(os.path.join(ROOT, "launcher", f), os.path.join(top, "launcher"))
    icon.draw(os.path.join(top, "launcher", "icon.ico"))
    shutil.copy2(os.path.join(ROOT, "launcher", START), top)
    shutil.copy2(os.path.join(ROOT, "launcher", "NOTICES.md"), os.path.join(licences, "launcher.txt"))
    shutil.copy2(os.path.join(ROOT, "build", "cmake", "Release", "Air Rally.exe"), top)
    shutil.copy2(os.path.join(ROOT, "packaging", "READ ME FIRST.txt"), top)
    shutil.copy2(os.path.join(ROOT, "LICENSE"), os.path.join(licences, "air-rally.txt"))
    with open(os.path.join(licences, "about.txt"), "w", encoding="utf-8") as f:
        f.write("Air Rally for two: GPL-3.0-or-later (air-rally.txt). Uses SDL 3.4.10 (zlib licence, https://libsdl.org).\n"
                "Its source code: https://github.com/CorrieDivitt/Air-Rally-2P\n"
                "In the folder tools, unchanged programs of others:\n"
                "nodtool %s: MIT or Apache-2.0, https://github.com/encounter/nod\n"
                "%s: GPL-3.0 (ffmpeg.txt), program and source from https://www.gyan.dev/ffmpeg/builds\n"
                "Python %s: PSF licence (python.txt), https://www.python.org\n" % (disc.NODTOOL_VERSION, version, sys.version.split()[0]))

    target, count = os.path.join(out, "Air Rally.zip"), 0
    with zipfile.ZipFile(target + ".new", "w", zipfile.ZIP_DEFLATED, compresslevel=9) as z:
        for current, _, files in os.walk(top):
            for f in files:
                if os.path.splitext(f)[1].lower() in FORBIDDEN:
                    sys.exit("this must not go in: " + f)
                z.write(os.path.join(current, f), os.path.relpath(os.path.join(current, f), out))
                count += 1
    os.replace(target + ".new", target)
    print("%s: %d files, %.0f MB" % (target, count, os.path.getsize(target) / 1e6))


if __name__ == "__main__":
    main()
