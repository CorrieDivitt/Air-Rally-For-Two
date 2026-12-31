# SPDX-License-Identifier: GPL-3.0-or-later
"""Two shuttles between two copies of the game on this PC, a whole song (about two minutes): both must count the same.

    python tests/twin_test.py [folder for pictures]
"""

import os
import re
import subprocess
import sys
import threading

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
EXE = os.environ.get("AIR_RALLY_EXE") or os.path.join(ROOT, "build", "cmake", "Release", "air-rally.exe")


def main():
    env = dict(os.environ, SDL_VIDEO_DRIVER="offscreen", SDL_AUDIO_DRIVER="dummy")
    out = [[], []]
    games = []

    def read(i, p):
        for line in p.stdout:
            out[i].append(line.strip())
            if line.startswith("songs apart"):
                return

    for i in range(2):
        shots = ["--test-snap", os.path.abspath(sys.argv[1])] if i and len(sys.argv) > 1 else []
        games.append(subprocess.Popen([EXE, "--data", os.path.join(ROOT, "build", "import"), "--mute", "--test-no-log", "--test-mode", "twin", "--lan-cpu", "--cpu-misses", "10",
                                       "--net-delay", "40", "--hide-delay", "3", "--test-no-lan", "--leave-after", "3", "--net-peer", "127.0.0.1", "--test-ports", str(48700 + i), str(48701 - i),
                                       "--lan-join" if i else "--lan-host"] + shots, stdout=subprocess.PIPE, stderr=subprocess.DEVNULL, text=True, env=env))
    readers = [threading.Thread(target=read, args=(i, p), daemon=True) for i, p in enumerate(games)]
    for t in readers:
        t.start()
    for t in readers:
        t.join(200)
    if len(sys.argv) > 1:
        try:
            games[1].wait(10)                 # takes its picture of the result
        except subprocess.TimeoutExpired:
            pass
    for p in games:
        p.kill()
        p.wait()
    count = [next((x for x in o if x.startswith("two shuttles")), None) for o in out]
    ok = count[0] and count[0] == count[1] and all(any("out of step 0;" in x for x in o) for o in out) and int(re.search(r"total hits (\d+)", count[0])[1]) > 100
    print("%s %s" % ("ok  " if ok else "FAIL", count[0]))
    if not ok or "-v" in sys.argv:
        print("\n".join(out[0] + ["----"] + out[1]))
    return 0 if ok else 1


if __name__ == "__main__":
    sys.exit(main())
