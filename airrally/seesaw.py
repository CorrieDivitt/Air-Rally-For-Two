# SPDX-License-Identifier: GPL-3.0-or-later
"""See-Saw: turn an extracted disc into build/import_seesaw (chart, tempo map, music, sounds, sprites).

Only addresses, sound numbers and structure are written here (sys/main.dol, USA, SOME01 rev 0).
The landing lists, the chart's times, the tempo map and every number of the motion are read from
the user's own copy of the game.
"""

import json
import math
import os
import shutil
import struct

from . import brsar, chart as charts, disc, dol as dols, dsp, render, rseq, sprites, wav

MAIN_SCRIPT = 0x80211194
TEMPO_TABLE = 0x802E7D28       # {u32 beats, u32 samples, u32 flags} rows; the top flag bit marks the last
MUSIC_SOUND = 20
MUSIC_RATE = 32000
EFFECTS_FILE, BANK_ID = 263, 24
SOUNDS = range(871, 892)
VOICES = range(888, 892)       # two syllables each: the second is kept apart, so that it can be on time over a network
SECOND = 100                   # sound number of a voice's second syllable
PANNED = {880: 96}             # its sequence has no pan command; the game plays it from the right (0-127, 64 middle)
BASE_BPM = 120.0               # every sequence is written at this tempo and played at the song's
ARCHIVE = "files/EN/content2/rev_tengoku.brsar"
SPRITES = "files/EN/content2/cellanim/seesaw/ver0/cellanim.szs"

OP_REST, OP_ASYNC, OP_STOP, OP_RETURN = 0x09, 0x00, 0x03, 0x02
OP_MUSIC, OP_CHAR, OP_BIG, OP_BURST, OP_LIST, OP_TINT = 0x39, 0x200, 0x202, 0x203, 0x204, 0x205

# Where the program keeps its numbers. FLOATS and DOUBLES are data; IMMEDIATES are the low half of an instruction.
FLOATS = {
    "seesaw_y": 0x80322138, "spark_y": 0x8032213C, "sky_tile": 0x80322158,
    "camera_margin": 0x80322190, "camera_early": 0x80322194,
    "g_x": 0x8032219C, "g_y": 0x803221A0, "o_x": 0x803221A4, "o_y": 0x803221A8, "i_x": 0x803221B0, "i_y": 0x803221B4,
    "spread": 0x80322170, "jitter": 0x80322178, "spark_reach": 0x8032217C, "spark_ticks": 0x80322180,
    "speed_extra": 0x803221C4, "speed_min": 0x803221C0, "drift_min": 0x803221D0, "drag": 0x803221D4,
    "slow_min": 0x803221DC, "slow_extra": 0x803221E0, "size_min": 0x803221E4, "height_step": 0x803221E8,
    "window_early": 0x803221EC, "window_good_early": 0x803221F0, "window_good_late": 0x803221F4, "window_late": 0x803221F8,
}
DOUBLES = {"height_big": 0x80322208, "height_plain": 0x80322210}
IMMEDIATES = {
    "from_o_x": 0x8002DE20, "from_g_x": 0x8002DE28 + 4, "from_i_x": 0x8002DE34,
    "from_o_y": 0x8002DE54, "from_g_y": 0x8002DE60, "from_i_y": 0x8002DE68,
    "y1_outer": 0x8002DED8, "y1_o_to_i": 0x8002DF00, "y1_level": 0x8002DF24, "y1_i_to_o": 0x8002DF2C,
    "rise": 0x8002DF44, "rise_short": 0x8002DF50,
}


def _immediate(dol, address):
    word = dol.u32(address)
    if word >> 26 != 14:    # li / addi
        raise ValueError("no number is loaded at %08X" % address)
    value = word & 0xFFFF
    return value - 0x10000 if value & 0x8000 else value


def constants(dol):
    out = {name: dol.f32(a) for name, a in FLOATS.items()}
    out.update({name: struct.unpack(">d", dol.read(a, 8))[0] for name, a in DOUBLES.items()})
    out.update({name: _immediate(dol, a) for name, a in IMMEDIATES.items()})
    return out


def tempo_map(dol):
    rows, address = [], TEMPO_TABLE
    for _ in range(64):
        beats, samples, flags = dol.u32(address), dol.u32(address + 4), dol.u32(address + 8)
        rows.append({"beats": beats, "samples": samples})
        if flags & 0x80000000:
            return rows
        address += 12
    raise ValueError("the tempo table does not end")


def script(dol, address=MAIN_SCRIPT):
    """The level's script as (tick, opcode, argument0, arguments), in order, branches not taken into account."""
    tick = 0
    for _ in range(2000):
        word = dol.u32(address)
        op, count, a0 = word & 0x3FF, (word >> 10) & 15, word >> 14
        args = [dol.u32(address + 4 + 4 * i) for i in range(count)]
        address += 4 + 4 * count
        if op == OP_REST:
            tick += a0
        else:
            yield tick, op, a0, args
            if op in (OP_STOP, OP_RETURN):
                return
    raise ValueError("the level script does not end")


def read_list(dol, address, count):
    return [dol.u32(address + 4 * i) for i in range(count)]


def replay(lists, first_launch):
    """Run the exchange from the two landing lists (0 outer, 1 inner, 2 ground), as the game does.

    Whoever lands throws the other one. A flight takes 2 beats from the outer end or the ground, 1 from the inner end.
    """
    place = [2, 0]                  # left starts on the ground, right on the outer end
    index = [0, 0]
    tick, who, out = first_launch, 0, []
    for _ in range(1000):
        flight = 48 if place[who] == 1 else 96
        target = lists[who][index[who]]
        index[who] += 1
        if target > 2:
            raise ValueError("unknown place %d in a landing list" % target)
        tick += flight
        out.append({"tick": tick, "who": who, "from": place[who], "to": target, "flight": flight})
        place[who] = target
        if target == 2:
            return out
        who = 1 - who
    raise ValueError("the exchange does not end")


class _Words:
    """A landing list, read from the executable only as far as it is asked for."""

    def __init__(self, dol, address):
        self.dol, self.address = dol, address

    def __getitem__(self, i):
        return self.dol.u32(self.address + 4 * i)


def build_chart(dol):
    events = list(script(dol))
    music = [t for t, op, _, _ in events if op == OP_MUSIC]
    ending = next(t for t, op, _, _ in events if op == OP_BURST)   # later tracks are the epilogue's
    autoplay = [(t, args) for t, op, _, args in events if op == OP_ASYNC and t < ending]
    lists = {a0: args[0] for _, op, a0, args in events if op == OP_LIST}
    throws = [t for t, op, a0, _ in events if op == OP_CHAR and a0 == 0]
    if not music or len(autoplay) != 1 or sorted(lists) != [0, 1] or not throws:
        raise ValueError("the level script is not as expected")
    origin, address = autoplay[0][0], autoplay[0][1][0]
    presses = sorted(t for t, op, a0, args in charts.commands(dol, address) if op == charts.OP_PRESS and a0 == 1 and args == [4])
    landings = replay([_Words(dol, lists[0]), _Words(dol, lists[1])], throws[0] - origin)
    chart = {
        "format": 1,
        "ticks_per_beat": 48,
        "music": {"file": "music.wav", "start_tick": music[0] - origin, "sample_rate": MUSIC_RATE},
        "tempo": tempo_map(dol),
        "first_launch": throws[0] - origin,
        "end_tick": events[-1][0] - origin,
        "landings": landings,
        "high": [{"tick": t - origin, "on": a0 != 0} for t, op, a0, _ in events if op == OP_BIG],
        # kind: 0 bounce on the beat, 1 guitar stroke, 2 the last note held
        "poses": [{"tick": t - origin, "who": 1 - args[0], "kind": args[1]} for t, op, a0, args in events
                  if op == OP_CHAR and a0 == 2 and t >= music[0]],
        "tint_tick": next(t for t, op, _, _ in events if op == OP_TINT) - origin,
        "tint_ticks": next(args[-1] for _, op, _, args in events if op == OP_TINT),
        "burst_tick": next(t for t, op, _, _ in events if op == OP_BURST) - origin,
    }
    return chart, presses


def check_chart(chart, presses):
    problems = []
    right = [l["tick"] for l in chart["landings"] if l["who"] == 1]
    if right != presses:
        problems.append("the right player's landings (%d) differ from the game's demonstration presses (%d)"
                        % (len(right), len(presses)))
    off = [l for l in chart["landings"] if l["tick"] % 48]
    if off:
        problems.append("%d landings are not on a whole beat" % len(off))
    return problems


def segment_bpm(row, rate=MUSIC_RATE):
    return 60.0 * row["beats"] * rate / row["samples"]


def panned(left, right, pan):
    """A centred sound moved to this pan position, by the same law as the renderer's."""
    p = (pan - 64) / 63.0
    return [v * math.sqrt(1.0 - p) for v in left], [v * math.sqrt(1.0 + p) for v in right]


def _render(effects, sound, speed):
    """One sound at a tempo: a list of (part, seconds after the trigger, left, right)."""
    info, sequence, seq_body, bank, waves = effects[sound]
    seq = render.Sequencer(seq_body, bank.instrument, waves)
    seq.speed = speed
    played = seq.schedule(0.0, info["name"], sequence["offset"], {"volume": info["volume"] / 127.0})
    seq.run(until=10.0)
    used = set(seq.used)
    if sound not in VOICES:
        left, right = render.render_sound(played, 10.0)
        if sound in PANNED:
            left, right = panned(left, right, PANNED[sound])
        return [(0, 0.0, left, right)], used
    voices = sorted(played.voices, key=lambda v: v.start)
    later = [v for v in voices if v.start > voices[0].start + 0.01]
    if not later:
        raise ValueError("voice %d does not have two syllables" % sound)
    out = []
    for part, chosen in ((0, [v for v in voices if v not in later]), (1, later)):
        played.voices = chosen
        begin = 0.0 if part == 0 else chosen[0].start
        left, right = render.render_sound(played, 10.0)
        first = int(round(begin * render.RATE))
        out.append((part, begin, left[first:], right[first:]))
    return out, used


def _sounds(archive, folder, rows, say):
    effects = {}
    banks = {}
    for i in SOUNDS:
        info, sequence = archive.sound(i), archive.sequence_info(i)
        if info["file"] != EFFECTS_FILE or sequence["bank"] != BANK_ID:
            raise ValueError("sound %d is not where it is expected in the archive" % i)
        info["name"] = archive.name(i)
        if not banks:
            data, _ = archive.file_blocks(EFFECTS_FILE)
            bank, waves = archive.file_blocks(archive.bank_file(BANK_ID))
            banks = (rseq.body(data), brsar.Bank(bank), [dsp.decode_rwav(w) for w in brsar.rwar_waves(waves)])
        effects[i] = (info, sequence) + banks
    tempos = sorted({int(round(segment_bpm(r))) for r in rows})
    rendered, unsupported = [], {}
    for sound in SOUNDS:
        for bpm in tempos:
            parts, used = _render(effects, sound, bpm / BASE_BPM)
            for command in used:
                unsupported.setdefault(command, set()).add(effects[sound][0]["name"])
            for part, after, left, right in parts:
                rendered.append((sound + SECOND * part, bpm, effects[sound][0]["name"], after, left, right))
    peak = max([max(max(l), -min(l), max(r), -min(r)) for *_, l, r in rendered if len(l)] or [1.0])
    gain = min(1.0, 32000.0 / peak)
    os.makedirs(os.path.join(folder, "sounds"))
    listing = []
    for sound, bpm, name, after, left, right in rendered:
        file = "sounds/%d_%s_%d.wav" % (sound, name, bpm)
        if not len(left):
            left = right = [0.0]
        wav.write_wav(os.path.join(folder, *file.split("/")),
                      [render.to_pcm(left, gain), render.to_pcm(right, gain)], render.RATE)
        # sound: number * 1000 + beats per minute, as the game asks for them
        listing.append({"sound": sound * 1000 + bpm, "file": file, "after_seconds": after,
                        "seconds": len(left) / float(render.RATE)})
    say("Rendered %d sounds at %d tempos." % (len(listing), len(tempos)))
    return {"gain": gain, "files": listing,
            "unsupported_commands": {k: sorted(v) for k, v in sorted(unsupported.items())}}


def _write_json(path, value):
    with open(path, "w", encoding="utf-8", newline="\n") as fh:
        json.dump(value, fh, indent=1)
        fh.write("\n")


def import_from(root, out_dir, say=print):
    """ROOT is an extracted, checked disc. Returns a summary."""
    with open(os.path.join(root, "sys", "main.dol"), "rb") as fh:
        dol = dols.Dol(fh.read())
    with open(os.path.join(root, *ARCHIVE.split("/")), "rb") as fh:
        archive = brsar.Archive(fh.read())
    with open(os.path.join(root, *SPRITES.split("/")), "rb") as fh:
        cellanim = fh.read()
    partial = out_dir + ".partial"
    shutil.rmtree(partial, ignore_errors=True)
    os.makedirs(partial)

    say("Reading the chart...")
    chart, presses = build_chart(dol)
    problems = check_chart(chart, presses)

    say("Decoding the music...")
    info = archive.sound(MUSIC_SOUND)
    _, waves = archive.file_blocks(info["file"])
    wave = dsp.decode_rwav(brsar.rwar_waves(waves)[0])
    wav.write_wav(os.path.join(partial, "music.wav"), wave["channels"], wave["rate"])
    samples = len(wave["channels"][0])
    mapped = sum(r["samples"] for r in chart["tempo"])
    if wave["rate"] != MUSIC_RATE or samples != mapped:
        problems.append("music is %d samples at %d Hz, the tempo table says %d" % (samples, wave["rate"], mapped))
    chart["music"].update({"volume": info["volume"] / 127.0, "samples": samples})

    say("Rendering effects and voices...")
    effects = _sounds(archive, partial, chart["tempo"], say)
    _write_json(os.path.join(partial, "sounds.json"), effects)

    say("Decoding sprites...")
    description = sprites.export(cellanim, os.path.join(partial, "sprites"))
    _write_json(os.path.join(partial, "sprites", "sprites.json"), description)
    _write_json(os.path.join(partial, "scene.json"), {"constants": constants(dol)})
    _write_json(os.path.join(partial, "chart.json"), chart)

    shutil.rmtree(out_dir, ignore_errors=True)
    os.replace(partial, out_dir)
    landings = chart["landings"]
    return {
        "problems": problems,
        "left": sum(1 for l in landings if l["who"] == 0), "right": sum(1 for l in landings if l["who"] == 1),
        "presses": len(presses), "seconds": samples / float(MUSIC_RATE), "tempos": len(chart["tempo"]),
        "textures": len(description["textures"]), "skipped": description["skipped"],
        "unsupported": effects["unsupported_commands"],
    }


def run(source, out_dir, cache_dir, nodtool=None, keep_disc=False, say=print):
    """SOURCE: a disc image, or a folder the disc was already extracted to (read where it is)."""
    if not disc.output_is_safe(out_dir, disc.REPO_ROOT):
        raise disc.DiscImportError("%s is not ignored by git; game data must go under build/." % out_dir)
    root = disc.find_partition_root(source) if os.path.isdir(source) else None
    extracted = root is None
    if extracted:
        nodtool_cmd = disc.find_nodtool(nodtool, disc.DEFAULT_TOOLS) if nodtool else None
        disc.import_disc(source, cache_dir, nodtool_cmd, force=False)
        root = disc.find_partition_root(cache_dir)
    disc.check_supported(root)
    summary = import_from(root, os.path.abspath(out_dir), say)
    if extracted and not keep_disc:
        shutil.rmtree(cache_dir, ignore_errors=True)
    return summary
