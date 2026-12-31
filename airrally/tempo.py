# SPDX-License-Identifier: GPL-3.0-or-later
"""The song for the speeding-up option: from half speed to one and a half, at the same pitch.

Stretching is done by ffmpeg's Rubber Band filter, if this PC has it. Without the file the game makes its own version,
which gets higher as it gets faster. The plan of speeds is the same as in src/game.h (Tempo).
"""

import array
import concurrent.futures
import shutil
import subprocess
import sys

BEAT = 48
MUSIC_START = -2                       # beats
LOOP_START, LOOP_END = 20, 292
MUSIC_END = 304                        # the end of the recording
STEP_FROM, STEP_BEATS = 36, 16         # the first change, and every how many beats one follows
SPEEDS = [(5 + k) / 10.0 for k in range(11)]
TOP = STEP_FROM + STEP_BEATS * (len(SPEEDS) - 2)          # from this beat on it stays at the last speed
FILTER = "rubberband=tempo=%s:transients=crisp:detector=compound:phase=laminar:window=standard:pitchq=quality"
JOIN = 0.01                            # seconds on either side of a change over which the two speeds are blended
TAIL = 0.1                             # seconds after the end, so that the end can be blended with the loop's start


def pieces(endless):
    """(first beat, last beat, speed) in playing order. Endless: the last two are one whole lap at full speed."""
    out = [(MUSIC_START, STEP_FROM, SPEEDS[0])]
    for k, speed in enumerate(SPEEDS[1:-1]):
        out.append((STEP_FROM + STEP_BEATS * k, STEP_FROM + STEP_BEATS * (k + 1), speed))
    if not endless:
        return out + [(TOP, MUSIC_END, SPEEDS[-1])]
    return out + [(TOP, LOOP_END, SPEEDS[-1]), (LOOP_START, TOP, SPEEDS[-1])]


def find_ffmpeg():
    path = shutil.which("ffmpeg")
    if not path:
        return None
    try:
        listing = subprocess.run([path, "-hide_banner", "-filters"], stdout=subprocess.PIPE, stderr=subprocess.DEVNULL, timeout=30)
    except (OSError, subprocess.SubprocessError):
        return None
    return path if b" rubberband " in listing.stdout else None


def _filter(ffmpeg, samples, channels, rate, speed):
    data = array.array("h", samples)
    if sys.byteorder == "big":
        data.byteswap()
    form = ["-f", "s16le", "-ar", str(rate), "-ac", str(channels)]
    done = subprocess.run([ffmpeg, "-v", "error"] + form + ["-i", "-", "-af", FILTER % speed] + form + ["-"],
                          input=data.tobytes(), stdout=subprocess.PIPE, check=True, timeout=300)
    out = array.array("h", done.stdout)
    if sys.byteorder == "big":
        out.byteswap()
    return out


def _lateness(ffmpeg, rate, speed):
    """Frames by which the filter puts a click later than it should."""
    at = rate * 2
    clicks = array.array("h", bytes(2 * rate * 4))
    for i in range(rate // 200):
        clicks[at + i] = 20000 if i % 16 < 8 else -20000
    out = _filter(ffmpeg, clicks, 1, rate, speed)
    peak = max(max(out), -min(out))
    first = next(i for i, v in enumerate(out) if abs(v) > peak / 2)
    return first - at / speed


def steady_songs(ffmpeg, channels, rate):
    """The whole song at 50 to 90% speed, for two shuttles: {percent: a list of channels}."""
    n = len(channels)
    music = array.array("h", bytes(2 * n * len(channels[0])))
    for i, c in enumerate(channels):
        music[i::n] = c

    def one(percent):
        late = int(round(_lateness(ffmpeg, rate, percent / 100)))
        got = _filter(ffmpeg, music, n, rate, percent / 100)
        got = got[late * n:] if late >= 0 else array.array("h", bytes(-2 * late * n)) + got
        return percent, [got[i::n] for i in range(n)]

    with concurrent.futures.ThreadPoolExecutor(3) as pool:      # ffmpeg does the work
        return dict(pool.map(one, (50, 60, 70, 80, 90)))


def stretch_song(ffmpeg, channels, rate, seconds_per_tick):
    """The plan as sound, a list of channels each: (once through to the end of the song, going round for ever)."""
    n = len(channels)
    beat = BEAT * seconds_per_tick * rate
    music = array.array("h", bytes(2 * n * len(channels[0])))
    for i, c in enumerate(channels):
        music[i::n] = c
    frames = len(channels[0])
    late = {speed: _lateness(ffmpeg, rate, speed) for speed in SPEEDS if speed != 1}
    join, lead = int(JOIN * rate), 2 * beat
    done = {}

    def piece(first, last, speed, before, after):
        """Frames for beats first to last, and some before and after."""
        start = (first - MUSIC_START) * beat - lead
        a, b = int(round(start)), int(round((last - MUSIC_START) * beat + lead))
        skip = max(0, -a)
        source = array.array("h", bytes(2 * n * skip)) + music[max(0, a) * n:min(b, frames) * n]
        source.extend(array.array("h", bytes(2 * n * max(0, b - frames))))
        if (first, last) not in done:
            done[first, last] = source if speed == 1 else _filter(ffmpeg, source, n, rate, speed)
        out = done[first, last]
        begin = int(round((lead + start - a) / speed + late.get(speed, 0))) - before
        count = before + int(round((last - first) * beat / speed)) + after
        got = out[begin * n:(begin + count) * n]
        if len(got) != count * n:
            raise ValueError("the stretched song is too short")
        return got

    def whole(endless):
        result, exact = array.array("h"), 0.0
        plan = pieces(endless)
        for i, (first, last, speed) in enumerate(plan):
            end = i == len(plan) - 1
            got = piece(first, last, speed, join if i else 0, int(TAIL * rate) if end else join + 2)
            if i:                                                  # blend over the change
                base = int(round(exact)) - join
                for f in range(2 * join):
                    t = (f + 0.5) / (2 * join)
                    for c in range(n):
                        k = (base + f) * n + c
                        got[f * n + c] = int(result[k] * (1 - t) + got[f * n + c] * t)
                del result[base * n:]
            result.extend(got)
            exact += (last - first) * beat / speed
        del result[(int(round(exact)) + int(TAIL * rate)) * n:]
        return [result[c::n] for c in range(n)]

    return whole(False), whole(True)


def stretch_words(ffmpeg, words, rate, speed):
    """Short sounds (each a list of channels) at another speed. The silence before a word is stretched with it: the disc
    starts these sounds half a beat early, so this keeps each word in its place against the beat."""
    n, gap = len(words[0]), rate                        # a second of silence around each, so that they do not touch
    joined, places = array.array("h", bytes(2 * n * gap)), []
    for word in words:
        places.append((len(joined) // n, len(word[0])))
        inter = array.array("h", bytes(2 * n * len(word[0])))
        for i, c in enumerate(word):
            inter[i::n] = array.array("h", c)
        joined.extend(inter)
        joined.extend(array.array("h", bytes(2 * n * gap)))
    out = _filter(ffmpeg, joined, n, rate, speed)
    late, result = _lateness(ffmpeg, rate, speed), []
    for start, length in places:
        begin = int(round(start / speed + late))
        count = int(round(length / speed)) + rate // 50
        piece = out[begin * n:(begin + count) * n]
        result.append([piece[c::n] for c in range(n)])
    return result
