# SPDX-License-Identifier: GPL-3.0-or-later
"""The imported sound data, and rendering it: single sounds and whole excerpts."""

import array
import json
import math
import os

from . import brsar, chart as charts, dsp, render, rseq, wav

SEQUENCE_FILE_SOUNDS = range(714, 757)   # Air Rally's effects and voices
CAT_SWITCH = 21                          # shared variable that mutes the instructor's voice on hits
ALONE_LIMIT = 10.0                       # endless sounds are cut here


class Effects:
    """build/import/raw: the sequences, bank and waves of the effects, plus their settings."""

    def __init__(self, folder):
        raw = os.path.join(folder, "raw")

        def load(name):
            with open(os.path.join(raw, name), "rb") as fh:
                return fh.read()

        self.body = rseq.body(load("effects.brseq"))
        self.bank = brsar.Bank(load("bank.brbnk"))
        self.waves = [dsp.decode_rwav(w) for w in brsar.rwar_waves(load("waves.brwar"))]
        with open(os.path.join(raw, "effects.json"), encoding="utf-8") as fh:
            self.sounds = {int(k): v for k, v in json.load(fh).items()}

    def sequencer(self, seed=0):
        return render.Sequencer(self.body, self.bank.instrument, self.waves, seed)

    def schedule(self, seq, t, sound, volume=1.0):
        info = dict(self.sounds[sound])
        info["volume"] *= volume
        return seq.schedule(t, info["name"], info["offset"], info)

    def alone(self, sound, seed=0):
        """One sound from its trigger on: (left, right, sequencer)."""
        seq = self.sequencer(seed)
        seq.globals[CAT_SWITCH] = 0  # the state after the count-in; -1 would mute the voice on hits
        played = self.schedule(seq, 0.0, sound)
        seq.run(until=ALONE_LIMIT)
        left, right = render.render_sound(played, ALONE_LIMIT)
        return left, right, seq


def excerpt_cues(chart, start, end):
    """(seconds after the music starts, cue) for the excerpt, including an ambience already running."""
    out = []
    for cue in chart["cues"]:
        t = charts.tick_seconds(chart, cue["tick"])
        running = cue["kind"] == "scene" and "KANKYO" in cue["name"] and t < start
        if start <= t < end or running:
            out.append((t, cue))
    return out


def target_tick(cue, ticks_per_beat):
    """The beat the cue is meant to be heard on. Voices are triggered half a beat ahead of it."""
    if cue["kind"] in ("count", "change"):
        return int(math.ceil(cue["tick"] / float(ticks_per_beat))) * ticks_per_beat
    return cue["tick"]


def render_excerpt(folder, start, seconds, seed=0, say=print):
    """Render the excerpt. Returns a dict with the stereo mixes and the timing measurements."""
    with open(os.path.join(folder, "chart.json"), encoding="utf-8") as fh:
        chart = json.load(fh)
    effects = Effects(folder)
    music, rate = wav.read_wav(os.path.join(folder, chart["music"]["file"]))
    if rate != render.RATE:
        raise ValueError("expected %d Hz music, found %d" % (render.RATE, rate))
    end = start + seconds
    frames = int(seconds * rate)
    seq = effects.sequencer(seed)
    played = []
    for t, cue in excerpt_cues(chart, start, end):
        sound = effects.schedule(seq, t, cue["sound"], cue.get("volume", 1.0))
        played.append((t, cue, sound))
    seq.run(until=end)

    cues = [array.array("d", bytes(8 * frames)) for _ in range(2)]
    ambience = [array.array("d", bytes(8 * frames)) for _ in range(2)]
    timing = []
    say("Rendering %d sound cues..." % len(played))
    for t, cue, sound in played:
        left, right = render.render_sound(sound, max(0.0, end - t))
        target = ambience if cue["kind"] == "scene" else cues
        at = int(round((t - start) * rate))
        render.mix_into(target[0], left, at)
        render.mix_into(target[1], right, at)
        if cue["kind"] == "scene":
            continue
        onset = render.onset_seconds([left, right]) if len(left) else None
        beat = charts.tick_seconds(chart, target_tick(cue, chart["ticks_per_beat"]))
        if beat >= end - 0.5:
            continue
        timing.append({"sound": sound.name, "kind": cue["kind"], "who": cue["who"], "trigger": t, "beat": beat,
                       "offset_ms": None if onset is None else (t + onset - beat) * 1000.0})

    music_gain = chart["music"]["volume"]
    first = int(round(start * rate))
    full = [array.array("d", bytes(8 * frames)) for _ in range(2)]
    for side in range(2):
        source = music[min(side, len(music) - 1)]
        render.mix_into(full[side], source, -first, music_gain)
        render.mix_into(full[side], cues[side], 0)
        render.mix_into(full[side], ambience[side], 0)
    peak = max(max(max(c), -min(c)) for c in full + cues)
    gain = min(1.0, 32000.0 / peak) if peak else 1.0
    return {"rate": rate, "gain": gain,
            "full": [render.to_pcm(c, gain) for c in full],
            "cues": [render.to_pcm(c, gain) for c in cues],
            "timing": timing, "unsupported": seq.used}


def mark_silent_cues(folder, chart, seed=0):
    """Set "silent" on cues that a shared variable mutes, by running the whole song's cues in order."""
    effects = Effects(folder)
    seq = effects.sequencer(seed)
    start = charts.tick_seconds(chart, min(c["tick"] for c in chart["cues"]))
    played = [(c, effects.schedule(seq, charts.tick_seconds(chart, c["tick"]) - start, c["sound"]))
              for c in chart["cues"] if c["kind"] != "scene"]
    seq.run(until=charts.tick_seconds(chart, chart["end_tick"]) - start + 5.0)
    for cue, sound in played:
        cue["silent"] = not sound.voices
    return sum(1 for cue, _ in played if cue["silent"])
