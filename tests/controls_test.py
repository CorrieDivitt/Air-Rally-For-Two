# SPDX-License-Identifier: GPL-3.0-or-later
"""The controls menu with two pretend gamepads, and what the settings file keeps of it.

    python tests/controls_test.py [folder for pictures]
"""

import os
import shutil
import subprocess
import sys
import tempfile

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
EXE = os.environ.get("AIR_RALLY_EXE") or os.path.join(ROOT, "build", "cmake", "Release", "air-rally.exe")


def main():
    folder = tempfile.mkdtemp()               # a copy, which has settings of its own
    exe = shutil.copy(EXE, folder)
    env = dict(os.environ, SDL_VIDEO_DRIVER="offscreen", SDL_AUDIO_DRIVER="dummy")
    out = ""
    try:
        for part in ("change", "check"):
            out += subprocess.run([exe, "--data", os.path.join(ROOT, "build", "import"), "--mute", "--test-controls", part]
                                  + (["--test-snap", os.path.abspath(sys.argv[1])] if len(sys.argv) > 1 else []),
                                  stdout=subprocess.PIPE, stderr=subprocess.DEVNULL, text=True, env=env, timeout=40).stdout
    finally:
        shutil.rmtree(folder)
    ok = "controls: 0 wrong" in out and "kept: right" in out and "WRONG" not in out
    print(out if not ok or "-v" in sys.argv else "ok")
    return 0 if ok else 1


if __name__ == "__main__":
    sys.exit(main())
