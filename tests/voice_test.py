# SPDX-License-Identifier: GPL-3.0-or-later
"""Voice from one copy of the game to another. The microphones and speakers are files: nothing is heard or recorded.

    python tests/voice_test.py [folder for pictures]

It also plays LAN matches in which each copy has its own prepared voice clips (tones), and checks that both play both.
"""
import array
import math
import os
import re
import subprocess
import sys
import tempfile
import threading
import time
import wave

import online_test as online

# Own voices: fast shot, slow shot, miss. Host is player 1, guest player 2; every clip has its own pitch and length.
CLIPS = [[(3100, 4800), (3700, 12800), (4300, 22400)], [(4900, 6400), (5500, 16000), (6100, 27200)]]
# Each also has clips for the other's plane, known by their lengths. They play only for a copy that does not hear the other's clips.
OTHERS = [[(1900, 5600), (1900, 14400), (1900, 24000)], [(1900, 7200), (1900, 17600), (1900, 28800)]]
NAMES = ["fast.wav", "slow.wav", "miss.wav", "forthington_fast.wav", "forthington_slow.wav", "forthington_miss.wav"]


def mixed(path, hz):
    """How loud this pitch ever is in the game's mix (floats, stereo, 48 kHz), over 50 ms."""
    with open(path, "rb") as f:
        data = f.read()
    a = array.array("f", data[:len(data) // 8 * 8])[::2]
    n, k = 2400, 2 * math.cos(2 * math.pi * hz / 48000)
    most = 0.0
    for at in range(0, len(a) - n, n // 2):
        x = y = 0.0
        for v in a[at:at + n]:
            x, y = v + k * x - y, x
        most = max(most, 2 / n * math.sqrt(max(0.0, x * x + y * y - k * x * y)))
    return most


def own_voices(name, base, has, extra, hears, mine=None):
    """has: which of the two have clips. hears: for each copy, whose clips (players 0, 1) it must play.
    mine: a copy that must play its own clips on the other's plane."""
    folder = tempfile.mkdtemp()
    games, mixes, outputs = [], [], []
    for i in range(2):
        voices = os.path.join(folder, "voices%d" % i)
        os.mkdir(voices)
        for (hz, n), file in zip(CLIPS[i] + OTHERS[i] if i == 0 else OTHERS[i] + CLIPS[i], NAMES):
            if has[i]:
                with wave.open(os.path.join(voices, file), "wb") as w:
                    w.setnchannels(1)
                    w.setsampwidth(2)
                    w.setframerate(16000)
                    w.writeframes(array.array("h", (int(7000 * math.sin(j * 2 * math.pi * hz / 16000)) for j in range(n))).tobytes())
        mixes.append(os.path.join(folder, "mix%d.raw" % i))
        outputs.append(open(os.path.join(folder, "out%d.txt" % i), "w+"))
        games.append(subprocess.Popen(
            [online.EXE, "--data", os.path.join(online.ROOT, "build", "import"), "--mute", "--test-no-log", "--lan-cpu", "--cpu-misses", "35",
             "--test-voices", voices, "--test-sounds", "--test-record", mixes[i], "--test-ready-after", "3", "--test-until", "70",
             "--leave-after", "0.3", "--test-ports", str(base + i), str(base + 1 - i)]
            + (["--lan-host"] if i == 0 else ["--lan-join", "--net-peer", "127.0.0.1"]) + extra[i],
            stdout=outputs[i], stderr=subprocess.STDOUT, env=dict(os.environ, SDL_VIDEO_DRIVER="offscreen", SDL_AUDIO_DRIVER="dummy")))
    for g in games:
        try:
            g.wait(90)
        except subprocess.TimeoutExpired:
            g.kill()
            g.wait()
    ok, said = True, []
    for i in range(2):
        outputs[i].seek(0)
        lines = outputs[i].read()
        outputs[i].close()
        played = {(int(p) - 1, NAMES.index(f) - 3 * (int(p) - 1), int(n)) for p, f, n in re.findall(r"own voice: player (\d) (\w+\.wav), (\d+) samples", lines)}
        wanted = {(p, k, CLIPS[p][k][1]) for p in hears[i] for k in range(3)}
        if i == mine:
            wanted |= {(1 - i, k, OTHERS[i][k][1]) for k in range(3)}
        loud = [[mixed(mixes[i], hz) for hz, _ in CLIPS[p]] if os.path.exists(mixes[i]) else [0] * 3 for p in range(2)]
        ok = ok and played == wanted and "result" in lines and all((v > 0.08) == (p in hears[i]) for p in range(2) for v in loud[p])
        said.append("%s played %s of %s clips (loudest of each pitch %s)" % (("the host", "the guest")[i], len(played), len(wanted),
                    " ".join("%.2f" % v for p in loud for v in p)))
    print("%s %s: %s" % ("ok  " if ok else "FAIL", name, "; ".join(said)))
    if not ok:
        for i in range(2):
            with open(os.path.join(folder, "out%d.txt" % i)) as f:
                print("".join(f.readlines()[-12:]))
    sys.stdout.flush()
    return ok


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
    own = [("own voices, both ways", 49200, [True, True], [[], []], [(0, 1), (0, 1)]),
           ("own voices, the guest has muted the host", 49300, [True, True], [[], ["--test-voice", "100"]], [(0, 1), (1,)]),
           ("own voices, only the guest has clips", 49400, [False, True], [[], []], [(1,), (1,)]),
           ("own voices, the guest hears only its own", 49500, [True, True], [[], ["--test-own-only"]], [(0, 1), (1,)], 1)]
    for t in threads:                                                # not all at once: the voice needs its time kept
        t.join()
    threads += [threading.Thread(target=lambda c=c: done.append(own_voices(*c))) for c in own]
    for t in threads[len(cases):]:
        t.start()
    for t in threads:
        t.join()
    sys.stdout.flush()
    os._exit(0 if len(done) == len(threads) and all(done) else 1)
