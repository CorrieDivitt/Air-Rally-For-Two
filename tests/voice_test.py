# SPDX-License-Identifier: GPL-3.0-or-later
"""Voice from one copy of the game to another. The microphones and speakers are files: nothing is heard or recorded.

    python tests/voice_test.py [folder for pictures]
"""
import array
import math
import os
import subprocess
import sys
import tempfile
import threading
import time

import online_test as online


def speech(path, rate=44100):
    """A second of a 500 Hz tone, a second of faint noise, and so on. As SDL's file microphone wants it: 16 bit, mono."""
    a = array.array("h")
    for i in range(rate * 30):
        a.append(int(9000 * math.sin(i * 2 * math.pi * 500 / rate)) if i // rate % 2 else i * 7919 % 41 - 20)
    with open(path, "wb") as f:
        a.tofile(f)


def heard(path):
    """Seconds of clear 500 Hz tone, and seconds of anything else, in what came out of the speakers (floats, stereo, 48 kHz)."""
    with open(path, "rb") as f:
        data = f.read()
    a = array.array("f", data[:len(data) // 8 * 8])[::2]
    n, tone, other = 2400, 0, 0                                      # 50 ms: 25 periods
    turn = [(math.sin(i * 2 * math.pi * 500 / 48000), math.cos(i * 2 * math.pi * 500 / 48000)) for i in range(0, n, 3)]
    for at in range(0, len(a) - n, n):
        part = a[at:at + n:3]
        loud = math.sqrt(2 * sum(x * x for x in part) / len(part))
        if loud > 0.01:
            s, c = (sum(x * t[k] for x, t in zip(part, turn)) * 2 / len(part) for k in (0, 1))
            clear = math.hypot(s, c) > 0.85 * loud
            tone, other = tone + clear, other + (not clear)
    return tone / 20, other / 20


def talk(name, base, host, guest, match, seconds, expect_host, expect_guest, pictures=None):
    world = online.World(base, True)
    folder = tempfile.mkdtemp()
    mic = os.path.join(folder, "mic.raw")
    speech(mic)
    common = [online.EXE, "--data", os.path.join(online.ROOT, "build", "import"), "--mute", "--test-no-log", "--test-no-lan", "--leave-after", "0.5"]
    common += [x for s in world.stun for x in ("--test-stun", "%s:%d" % s.getsockname())]
    games, outs = [], [os.path.join(folder, "%d.raw" % i) for i in range(2)]

    def start(i, extra):
        env = dict(os.environ, SDL_VIDEO_DRIVER="offscreen", SDL_AUDIO_DRIVER="disk", SDL_AUDIO_DISK_INPUT_FILE=mic, SDL_AUDIO_DISK_OUTPUT_FILE=outs[i])
        games.append(subprocess.Popen(common + ["--test-ports", str(base + i), str(base + 1 - i)] + extra, stdout=subprocess.PIPE, stderr=subprocess.DEVNULL,
                                      text=True, env=env))
        return games[-1]

    cpu = ["--lan-cpu"] if match else []
    p = start(0, ["--online-host", "--test-router", world.router, "--test-voice", str(host)] + cpu + (["--test-snap", pictures] if pictures else []))
    line = ""
    while not line.startswith("code: "):
        line = p.stdout.readline()
        if not line:
            break
    if line:
        start(1, ["--online-join", line.split()[1]] + guest + cpu)
        time.sleep(seconds)
    alive = len(games) == 2 and all(g.poll() is None for g in games)
    for g in games:
        g.kill()
        g.wait()
    world.done = True
    got = [heard(o) if os.path.exists(o) else (0, 0) for o in outs]
    ok = alive
    for (tone, other), expected in zip(got, (expect_host, expect_guest)):
        ok = ok and (tone > 1.5 and other < 0.35 * tone if expected else tone + other < 0.05)
    print("%s %s: the host heard %.1f s of voice (%.1f s of other sounds), the guest %.1f s (%.1f s)" % (("ok  " if ok else "FAIL", name) + got[0] + got[1]))
    sys.stdout.flush()
    return ok


if __name__ == "__main__":
    pictures = next(iter(sys.argv[1:]), None)
    cases = [("open microphones", 48600, 2, ["--test-voice", "2"], False, 15, True, True),
             ("the guest holds V, the host is off", 48700, 0, ["--test-voice", "1"], False, 15, True, False),
             ("the host has muted the guest", 48800, 102, ["--test-voice", "2"], False, 15, False, True),
             ("in a match", 48900, 10, ["--test-voice", "10"], True, 15, True, True),
             ("in a match, but the guest has it off", 49000, 10, ["--test-voice", "2"], True, 15, None, None),
             ("the computer repeats what it hears", 49100, 2, ["--test-computer-here"], False, 15, True, False)]
    cases = [c if c[6] is not None else c[:6] + (False, False) for c in cases]
    done = []
    threads = [threading.Thread(target=lambda c=c: done.append(talk(*c, pictures=pictures if c[1] == 48600 else None))) for c in cases]
    for t in threads:
        t.start()
    for t in threads:
        t.join()
    sys.stdout.flush()
    os._exit(0 if len(done) == len(cases) and all(done) else 1)
