# SPDX-License-Identifier: GPL-3.0-or-later
"""Play NW4R sequences with a sound bank into PCM, the way the console's sound library does (approximately).

The synthesis rules here (volume curves, envelope, pan law, voice limits) are our own
implementation of how NW4R behaves; docs/import-format.md lists which parts are guesses.
"""

import array
import heapq
import math
import random

from . import rseq

RATE = 32000            # the console's sound chip mixes at 32 kHz
BLOCK = 32              # 1 ms: how often volume, pitch and envelope are updated
TIMEBASE = 48
SILENCE = -904.0        # envelope floor, in 0.1 dB
ATTACK_TABLE = (0, 1, 5, 14, 26, 38, 51, 63, 73, 84, 92, 100, 109, 116, 123, 127, 132, 137, 143)
UNSUPPORTED = ("tie", "mod_depth", "mod_type", "mod_delay", "mod_speed", "mod_range", "lpf_cutoff",
               "biquad_type", "biquad_value", "damper", "main_send", "fx_send_a", "fx_send_b", "fx_send_c",
               "velocity_range", "monophonic", "env_hold", "surround_pan", "mute", "env_reset", "timebase")
MAX_COMMANDS = 10000


def attack_rate(value):
    return 255 - value if value < 109 else ATTACK_TABLE[127 - value]


def release_rate(value):
    """Envelope fall in 0.1 dB per millisecond."""
    if value >= 127:
        return 65535.0
    if value == 126:
        return 24.0
    if value < 50:
        return (2 * value + 1) / 640.0
    return 60.0 / (126 - value) / 5.0


class Param:
    """A track setting that can change over time, possibly gradually."""

    def __init__(self, value):
        self.changes = [(0.0, 0.0, value, value)]  # start, end, from, to

    def at(self, t):
        for start, end, a, b in reversed(self.changes):
            if t >= start - 1e-9:
                if end <= start or t >= end:
                    return b
                return a + (b - a) * (t - start) / (end - start)
        return self.changes[0][2]

    def set(self, t, value, duration=0.0):
        self.changes.append((t, t + duration, self.at(t), value))


class Track:
    def __init__(self, sound, pc):
        self.sound = sound
        self.pc = pc
        self.stack = []
        self.loops = []
        self.program = 0
        self.note_wait = True
        self.flag = True
        self.transpose = 0
        self.bend_range = 2
        self.attack = self.decay = self.sustain = self.release = None
        self.variables = {}
        # Pitch slides: a sweep (in semitones) that dies away, and gliding from the key named before.
        self.sweep = 0.0
        self.porta = False
        self.porta_key = 60
        self.porta_time = 0
        self.volume = Param(127)
        self.volume2 = Param(127)
        self.main_volume = Param(127)
        self.pan = Param(64)
        self.init_pan = Param(64)
        self.bend = Param(0)
        self.done = False


class Sound:
    def __init__(self, name, start, info, rng, order):
        self.name = name
        self.start = start
        self.volume = info["volume"]  # already a ratio: 1.0 is the archive value 127
        self.player = info.get("player", -1)
        self.limit = info.get("limit", 0)
        self.priority = info.get("priority", 0)
        self.rng = rng
        self.order = order
        self.local = {}
        self.tracks = []
        self.voices = []
        self.stopped = None  # time at which the voice limit cut this sound off

    def end_time(self):
        return max([v.end for v in self.voices] or [self.start])

    def alive(self, t):
        if self.stopped is not None:
            return False
        return any(not tr.done for tr in self.tracks) or self.end_time() > t


class Voice:
    def __init__(self, track, t, key, velocity, inst, wave, gate):
        self.track = track
        self.start = t
        self.key = key
        self.velocity = velocity
        self.inst = inst
        self.wave = wave
        self.gate = gate  # seconds until release, or None
        self.attack = inst["attack"] if track.attack is None else track.attack
        self.decay = inst["decay"] if track.decay is None else track.decay
        self.sustain = inst["sustain"] if track.sustain is None else track.sustain
        self.release = inst["release"] if track.release is None else track.release
        self.sweep, self.sweep_seconds = track.sweep, 0.0
        if track.porta:
            self.sweep += track.porta_key - key
            track.porta_key = key
        if self.sweep:
            if track.porta_time:   # NW4R: time grows with the square of the setting and with the distance, in 5 ms steps
                self.sweep_seconds = int(track.porta_time ** 2 * abs(self.sweep)) // 32 * 0.005
            else:                  # over the length of the note
                self.sweep_seconds = gate or 0.0
        self.end = t + (len(wave["channels"][0]) / wave["rate"]) / self.ratio(t + self.sweep_seconds if self.sweep > 0 else t)
        if wave["loop"]:
            self.end = math.inf if gate is None else t + gate + 1.0

    def ratio(self, t):
        tr = self.track
        semitones = self.key - self.inst["key"] + tr.transpose + tr.bend.at(t) / 128.0 * tr.bend_range
        if self.sweep_seconds > 0 and t < self.start + self.sweep_seconds:
            semitones += self.sweep * (1.0 - (t - self.start) / self.sweep_seconds)
        return 2.0 ** (semitones / 12.0) * self.inst["tune"]


class Sequencer:
    """Runs any number of sequence sounds on one shared timeline, so shared variables behave.

    bank(program, key, velocity) returns an instrument; waves[i] is a decoded wave.
    """

    def __init__(self, body, bank, waves, seed=0):
        self.body = body
        self.bank = bank
        self.waves = waves
        self.seed = seed
        self.speed = 1.0    # of every sequence: the song's tempo over the tempo the sequences are written at
        self.globals = {}
        self.sounds = []
        self.queue = []
        self.counter = 0
        self.used = {}      # command name -> set of sound names that contain it
        self.choices = []   # random draws, to tell variants apart

    def schedule(self, t, name, offset, info):
        sound = Sound(name, t, info, random.Random("%s/%d/%d" % (name, self.seed, len(self.sounds))),
                      len(self.sounds))
        self.sounds.append(sound)
        self._push(t, "start", sound, offset)
        return sound

    def _push(self, t, kind, obj, arg=None):
        self.counter += 1
        heapq.heappush(self.queue, (round(t, 9), self.counter, kind, obj, arg))

    def run(self, until=math.inf):
        while self.queue and self.queue[0][0] <= until:
            t, _, kind, obj, arg = heapq.heappop(self.queue)
            if kind == "start":
                self._make_room(obj, t)
                track = Track(obj, arg)
                obj.tracks.append(track)
                self._push(t, "track", track)
            elif not obj.done and obj.sound.stopped is None:
                self._step(obj, t)
        return self.sounds

    def _make_room(self, new, t):
        if not new.limit:
            return
        playing = [s for s in self.sounds
                   if s is not new and s.player == new.player and s.start <= t and s.tracks and s.alive(t)]
        playing.sort(key=lambda s: (s.priority, s.start, s.order))
        for old in playing[:max(0, len(playing) + 1 - new.limit)]:
            old.stopped = t

    def _step(self, tr, t):
        sound = tr.sound
        tick = 60.0 / (getattr(sound, "tempo", 120) * self.speed * TIMEBASE)
        for _ in range(MAX_COMMANDS):
            c = rseq.decode(self.body, tr.pc)
            tr.pc = c.next
            if c.name in UNSUPPORTED:
                self.used.setdefault(c.name, set()).add(sound.name)
            if c.conditional and not tr.flag:
                continue
            args = list(c.args)
            if c.random is not None:
                value = sound.rng.randint(min(c.random), max(c.random))
                self.choices.append((c.name, value))
                args.append(value)
            elif c.variable is not None:
                args.append(self._var(sound, c.variable))
            ramp = (c.ramp or 0) * tick
            n = c.name
            if n == "note":
                wait = self._note(tr, t, args[0], args[1], args[2] * tick)
                if wait and tr.note_wait:
                    self._push(t + args[2] * tick, "track", tr)
                    return
            elif n == "wait":
                if args[0] > 0:
                    self._push(t + args[0] * tick, "track", tr)
                    return
            elif n == "open_track":
                child = Track(sound, args[1])
                sound.tracks.append(child)
                self._push(t, "track", child)
            elif n == "jump":
                tr.pc = args[0]
            elif n == "call":
                tr.stack.append(tr.pc)
                tr.pc = args[0]
            elif n == "return":
                if not tr.stack:
                    break
                tr.pc = tr.stack.pop()
            elif n == "end":
                break
            elif n == "loop_start":
                tr.loops.append([tr.pc, args[0]])
            elif n == "loop_end":
                if tr.loops:
                    start, count = tr.loops[-1]
                    if count == 0:          # endless
                        tr.pc = start
                    elif count > 1:
                        tr.loops[-1][1] = count - 1
                        tr.pc = start
                    else:
                        tr.loops.pop()
            elif n == "tempo":
                sound.tempo = args[0]
                tick = 60.0 / (args[0] * self.speed * TIMEBASE)
            elif n == "program":
                tr.program = args[0]
            elif n == "note_wait":
                tr.note_wait = bool(args[0])
            elif n in ("volume", "volume2", "main_volume", "pan", "init_pan"):
                getattr(tr, n).set(t, args[0], ramp)
            elif n == "pitch_bend":
                value = args[0] - 256 if args[0] > 127 else args[0]
                tr.bend.set(t, value, ramp)
            elif n == "bend_range":
                tr.bend_range = args[0]
            elif n == "transpose":
                tr.transpose = args[0]
            elif n == "sweep_pitch":
                tr.sweep = args[0] / 64.0
            elif n == "porta_key":
                tr.porta_key, tr.porta = args[0] + tr.transpose, True
            elif n == "porta_switch":
                tr.porta = bool(args[0])
            elif n == "porta_time":
                tr.porta_time = args[0]
            elif n in ("attack", "decay", "sustain", "release"):
                setattr(tr, n, args[0])
            elif n == "priority":
                pass  # only matters when the console runs out of voices
            elif n.startswith("var_"):
                self._variable_command(tr, n[4:], args[0], args[1])
            elif n not in UNSUPPORTED:
                raise rseq.SequenceError("command %s in %s is not supported" % (n, sound.name))
        else:
            raise rseq.SequenceError("%s runs without ever waiting or ending" % sound.name)
        tr.done = True

    def _var(self, sound, number):
        store = self.globals if number >= 16 else sound.local
        return store.get(number, -1)  # the console library starts every variable at -1

    def _variable_command(self, tr, op, number, value):
        sound = tr.sound
        store = self.globals if number >= 16 else sound.local
        old = self._var(sound, number)
        compare = {"eq": old == value, "ne": old != value, "ge": old >= value,
                   "gt": old > value, "le": old <= value, "lt": old < value}
        if op in compare:
            tr.flag = compare[op]
        elif op == "set":
            store[number] = value
        elif op == "add":
            store[number] = old + value
        elif op == "sub":
            store[number] = old - value
        else:
            raise rseq.SequenceError("variable operation %s is not supported" % op)

    def _note(self, tr, t, key, velocity, length):
        inst = self.bank(tr.program, max(0, min(127, key + tr.transpose)), velocity)
        if inst is None:
            raise rseq.SequenceError("%s plays program %d key %d, which the bank does not have"
                                     % (tr.sound.name, tr.program, key))
        wave = self.waves[inst["wave"]]
        tr.sound.voices.append(Voice(tr, t, key, velocity, inst, wave, length if length > 0 else None))
        return length > 0


def cubic(data, pos):
    """Catmull-Rom interpolation."""
    i = int(pos)
    f = pos - i
    n = len(data)
    a = data[i - 1] if i > 0 else 0
    b = data[i]
    c = data[i + 1] if i + 1 < n else 0
    d = data[i + 2] if i + 2 < n else 0
    return b + 0.5 * f * (c - a + f * (2 * a - 5 * b + 4 * c - d + f * (3 * (b - c) + d - a)))


def render_sound(sound, limit_seconds):
    """Render one sound. Returns (left, right) array('d') starting at sound.start."""
    stop = sound.start + limit_seconds
    if sound.stopped is not None:
        stop = min(stop, sound.stopped + 0.005)
    length = max(0, int((min(stop, sound.end_time() + 0.05) - sound.start) * RATE) + BLOCK)
    left = array.array("d", bytes(8 * length))
    right = array.array("d", bytes(8 * length))
    for voice in sound.voices:
        _render_voice(voice, sound, left, right, stop)
    return left, right


def _render_voice(v, sound, left, right, stop):
    tr = v.track
    wave = v.wave
    data = wave["channels"][0]
    size = len(data)
    loop_len = size - wave["loop_start"]
    first = int(round((v.start - sound.start) * RATE))
    pos = 0.0
    n = first
    env = SILENCE
    attacking, releasing = True, False
    rate = attack_rate(v.attack)
    sustain = SILENCE if v.sustain <= 0 else 400.0 * math.log10(v.sustain / 127.0)
    base = sound.volume * v.inst["volume"] / 127.0 * (v.velocity / 127.0) ** 2
    previous = None
    if rate == 0:
        env, attacking = 0.0, False
    while n < len(left):
        t = sound.start + n / RATE
        if t >= stop:
            return
        if v.gate is not None and t >= v.start + v.gate:
            releasing = True
        if releasing:
            env -= release_rate(v.release)
            if env <= SILENCE:
                return
        elif attacking:
            env *= rate / 256.0
            if env > -1.0 / 32:
                env, attacking = 0.0, False
        elif env > sustain:
            env = max(sustain, env - release_rate(v.decay))
        gain = base * 10.0 ** (env / 200.0)
        gain *= (tr.volume.at(t) * tr.volume2.at(t) * tr.main_volume.at(t) / 127.0 ** 3) ** 2
        if sound.stopped is not None and t > sound.stopped:
            gain = 0.0
        pan = (tr.pan.at(t) + tr.init_pan.at(t) + v.inst["pan"] - 3 * 64) / 63.0
        pan = max(-1.0, min(1.0, pan))
        gl, gr = gain * math.sqrt((1 - pan) / 2), gain * math.sqrt((1 + pan) / 2)
        if previous is None:
            previous = (gl, gr) if not attacking else (0.0, 0.0)
        step = v.ratio(t) * wave["rate"] / RATE
        count = min(BLOCK, len(left) - n)
        dl = (gl - previous[0]) / count
        dr = (gr - previous[1]) / count
        al, ar = previous
        for i in range(n, n + count):
            if pos >= size:
                if not wave["loop"]:
                    return
                pos -= loop_len
            x = cubic(data, pos)
            al += dl
            ar += dr
            left[i] += x * al
            right[i] += x * ar
            pos += step
        previous = (gl, gr)
        n += count


def mix_into(target, source, at, gain=1.0):
    """Add SOURCE (array of samples) into TARGET starting at sample AT."""
    lo = max(0, -at)
    hi = min(len(source), len(target) - at)
    for i in range(lo, hi):
        target[at + i] += source[i] * gain


def to_pcm(samples, gain):
    return array.array("h", [max(-32768, min(32767, int(round(x * gain)))) for x in samples])


def onset_seconds(channels, fraction=0.1):
    """Time of the first sample louder than FRACTION of the peak."""
    peak = max(max(max(c), -min(c)) for c in channels if len(c))
    if peak <= 0:
        return None
    level = peak * fraction
    firsts = [next((i for i, x in enumerate(c) if x > level or x < -level), None) for c in channels]
    return min(i for i in firsts if i is not None) / RATE
