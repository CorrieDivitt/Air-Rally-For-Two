# SPDX-License-Identifier: GPL-3.0-or-later
"""Turn an extracted disc into build/import: music, effects, sprites and the chart."""

import json
import os
import shutil

from . import audio, brsar, chart as charts, disc, dol as dols, dsp, render, rseq, scene, sprites, tempo, wav

EFFECTS_FILE = 258
BANK_ID = 19
ARCHIVE = "files/EN/content2/rev_tengoku.brsar"
SPRITES = "files/EN/content2/cellanim/badminton/ver0/cellanim.szs"
VARIANT_SEEDS = 40
MAX_VARIANTS = 4
MISS_SOUND = 227             # the general "miss" sound, from the common effects file


def _read(root, rel):
    with open(os.path.join(root, *rel.split("/")), "rb") as fh:
        return fh.read()


def _write_json(path, value):
    with open(path, "w", encoding="utf-8", newline="\n") as fh:
        json.dump(value, fh, indent=1)
        fh.write("\n")


def _music(archive, folder):
    info = archive.sound(charts.MUSIC_SOUND)
    _, waves = archive.file_blocks(info["file"])
    wave = dsp.decode_rwav(brsar.rwar_waves(waves)[0])
    wav.write_wav(os.path.join(folder, "music.wav"), wave["channels"], wave["rate"])
    return {"volume": info["volume"] / 127.0, "samples_decoded": len(wave["channels"][0]),
            "channels": len(wave["channels"]), "rate": wave["rate"], "pcm": wave["channels"]}


def _raw_effects(archive, folder):
    raw = os.path.join(folder, "raw")
    os.makedirs(raw)
    sequences, _ = archive.file_blocks(EFFECTS_FILE)
    bank, waves = archive.file_blocks(archive.bank_file(BANK_ID))
    for name, data in (("effects.brseq", sequences), ("bank.brbnk", bank), ("waves.brwar", waves)):
        with open(os.path.join(raw, name), "wb") as fh:
            fh.write(data)
    sounds = {}
    for i in audio.SEQUENCE_FILE_SOUNDS:
        info = archive.sound(i)
        sequence = archive.sequence_info(i)
        if info["file"] != EFFECTS_FILE or sequence["bank"] != BANK_ID:
            raise ValueError("sound %d is not where it is expected in the archive" % i)
        sounds[i] = {"name": archive.name(i), "offset": sequence["offset"], "volume": info["volume"] / 127.0,
                     "priority": sequence["priority"], "player": info["player"],
                     "limit": archive.player_limit(info["player"])}
    _write_json(os.path.join(raw, "effects.json"), sounds)


def _render_effects(folder, say):
    effects = audio.Effects(folder)
    rendered, unsupported = [], {}
    for sound in sorted(effects.sounds):
        seen = []
        for seed in range(VARIANT_SEEDS):
            seq = effects.sequencer(seed)
            seq.globals[audio.CAT_SWITCH] = 0
            played = effects.schedule(seq, 0.0, sound)
            seq.run(until=audio.ALONE_LIMIT)
            # Sounds with random choices: keep one file per different set of waves and notes.
            key = sorted((v.inst["wave"], v.key, round(v.start, 3)) for v in played.voices)
            if key not in [k for k, _, _ in seen]:
                seen.append((key, played, seq))
            if len(seen) >= MAX_VARIANTS or not seq.choices:
                break
        for n, (_, played, seq) in enumerate(seen):
            left, right = render.render_sound(played, audio.ALONE_LIMIT)
            for command, names in seq.used.items():
                unsupported.setdefault(command, set()).update(names)
            rendered.append((sound, n, left, right))
    peak = max([max(max(c), -min(c)) for _, _, l, r in rendered for c in (l, r) if len(c)] or [1.0])
    gain = min(1.0, 32000.0 / peak)
    os.makedirs(os.path.join(folder, "sounds"))
    listing = []
    for sound, n, left, right in rendered:
        name = "%d_%s%s.wav" % (sound, effects.sounds[sound]["name"], "" if n == 0 else "_v%d" % (n + 1))
        silent = not len(left) or max(max(left), -min(left), max(right), -min(right)) < 1
        if not len(left):
            left = right = [0.0]
        wav.write_wav(os.path.join(folder, "sounds", name),
                      [render.to_pcm(left, gain), render.to_pcm(right, gain)], render.RATE)
        onset = None if silent else render.onset_seconds([left, right])
        listing.append({"sound": sound, "file": "sounds/" + name, "silent": silent,
                        "seconds": len(left) / float(render.RATE),
                        "attack_ms": None if onset is None else round(onset * 1000.0, 1)})
    say("Rendered %d effect and voice files." % len(listing))
    return {"gain": gain, "files": listing,
            "unsupported_commands": {k: sorted(v) for k, v in sorted(unsupported.items())}}


def _render_short_calls(folder, effects_list, sounds, seconds_per_tick):
    """The "change" call without its first syllable, for competitive play: whole (sound number * 10), its first
    beat alone (+ 1) and the rest (+ 2), so that in a network game the rest can be on time when the start is late.
    For a song that changes speed: the second (+ 3) and third (+ 4) beat alone, and the first syllable alone (+ 5).

    The first syllable is a pickup ahead of the beat. It is left out together with its echoes; the other
    three keep their own sound and spacing, one beat apart. Some recordings begin a little before their beat, so
    the rest always starts at tick 70 of the call: 46 ticks after the beat of the first; the third at tick 118.
    """
    effects = audio.Effects(folder)
    for sound in sounds:
        _, _, seq = effects.alone(sound)
        played = seq.sounds[0]
        voices = sorted(played.voices, key=lambda v: v.start)
        order = []
        for v in voices:
            if v.inst["wave"] not in order:
                order.append(v.inst["wave"])
        if len(order) != 4:
            raise ValueError("the call %d does not have four syllables" % sound)
        for part, waves, tag in ((0, order[1:], "SHORT"), (1, order[1:2], "SHORT_1"), (2, order[2:], "SHORT_2"),
                                 (3, order[2:3], "SHORT_3"), (4, order[3:], "SHORT_4"),
                                 (5, order[:1], "SHORT_5")):
            played.voices = [v for v in voices if v.inst["wave"] in waves]
            begin = played.voices[0].start - played.start
            if 2 <= part <= 4:
                tick = 118 if part == 4 else 70
                if begin < (tick - 0.1) * seconds_per_tick:
                    raise ValueError("the call %d is timed differently than expected" % sound)
                begin = tick * seconds_per_tick
            first = int(round(begin * render.RATE))
            left, right = render.render_sound(played, audio.ALONE_LIMIT)
            name = "%d_%s_%s.wav" % (sound * 10 + part, effects.sounds[sound]["name"], tag)
            wav.write_wav(os.path.join(folder, "sounds", name),
                          [render.to_pcm(c[first:], effects_list["gain"]) for c in (left, right)], render.RATE)
            effects_list["files"].append({"sound": sound * 10 + part, "file": "sounds/" + name, "silent": False,
                                          "seconds": (len(left) - first) / float(render.RATE), "attack_ms": None})


def _stretch_counts(ffmpeg, folder, effects_list, chart):
    """The spoken 1, 2, 3, 4 at every speed of the speeding-up option: sound number + 100000 * the speed in tenths."""
    ids = {i for r in chart["rules"] for i in r["sounds"]["count"]} | {c["sound"] for c in chart["cues"] if c["kind"] == "count"}
    files, words = [], []
    for f in effects_list["files"]:
        if f["sound"] in ids and not f["silent"] and f["sound"] not in [g["sound"] for g in files]:
            channels = wav.read_wav(os.path.join(folder, f["file"]))[0]
            files.append(f)
            words.append(channels)
    for speed in tempo.SPEEDS:
        if speed == 1:
            continue
        for f, word in zip(files, tempo.stretch_words(ffmpeg, words, render.RATE, speed)):
            name = "%s_AT_%d.wav" % (f["file"][:-4], round(speed * 100))
            wav.write_wav(os.path.join(folder, name), word, render.RATE)
            effects_list["files"].append({"sound": f["sound"] + 100000 * round(speed * 10), "file": name, "silent": False,
                                          "seconds": len(word[0]) / float(render.RATE), "attack_ms": None})


def _render_miss(archive, folder, effects):
    """The miss sound lives in another file with another bank, so it is rendered on its own."""
    info, sequence = archive.sound(MISS_SOUND), archive.sequence_info(MISS_SOUND)
    data, _ = archive.file_blocks(info["file"])
    bank, waves = archive.file_blocks(archive.bank_file(sequence["bank"]))
    seq = render.Sequencer(rseq.body(data), brsar.Bank(bank).instrument,
                           [dsp.decode_rwav(w) for w in brsar.rwar_waves(waves)])
    played = seq.schedule(0.0, archive.name(MISS_SOUND), sequence["offset"], {"volume": info["volume"] / 127.0})
    seq.run(until=5.0)
    left, right = render.render_sound(played, 5.0)
    name = "%d_%s.wav" % (MISS_SOUND, archive.name(MISS_SOUND))
    wav.write_wav(os.path.join(folder, "sounds", name),
                  [render.to_pcm(left, effects["gain"]), render.to_pcm(right, effects["gain"])], render.RATE)
    effects["files"].append({"sound": MISS_SOUND, "file": "sounds/" + name, "silent": False,
                             "seconds": len(left) / float(render.RATE), "attack_ms": None})


def import_from(root, out_dir, say=print):
    """ROOT is an extracted, checked disc. Returns a summary."""
    executable = _read(root, "sys/main.dol")
    archive = brsar.Archive(_read(root, ARCHIVE))
    partial = out_dir + ".partial"
    shutil.rmtree(partial, ignore_errors=True)
    os.makedirs(partial)

    say("Reading the chart...")
    dol = dols.Dol(executable)
    chart = charts.build_chart(dol, archive.name)
    presses = charts.autoplay_presses(dol)
    problems = charts.check_chart(chart, presses)

    say("Decoding the music...")
    music = _music(archive, partial)
    chart["music"]["volume"] = music["volume"]
    if music["samples_decoded"] != chart["music"]["samples"]:
        problems.append("music is %d samples, the tempo table says %d"
                        % (music["samples_decoded"], chart["music"]["samples"]))
    ffmpeg = tempo.find_ffmpeg()
    if ffmpeg:
        say("Stretching the music for the speeding-up option...")
        stretched = tempo.stretch_song(ffmpeg, music["pcm"], music["rate"], chart["seconds_per_tick"])
        for name, channels in zip(("music_speedup.wav", "music_speedup_loop.wav"), stretched):
            wav.write_wav(os.path.join(partial, name), channels, music["rate"])
        for percent, channels in tempo.steady_songs(ffmpeg, music["pcm"], music["rate"]).items():
            wav.write_wav(os.path.join(partial, "music_%d.wav" % percent), channels, music["rate"])
    else:
        say("No ffmpeg with Rubber Band here: at other speeds the music will change pitch with its speed.")
    _write_json(os.path.join(partial, "scene.json"), scene.build(dol))

    say("Rendering effects and voices...")
    _raw_effects(archive, partial)
    effects = _render_effects(partial, say)
    _render_miss(archive, partial, effects)
    _render_short_calls(partial, effects, sorted({r["sounds"]["change"] for r in chart["rules"]}), chart["seconds_per_tick"])
    if ffmpeg:
        _stretch_counts(ffmpeg, partial, effects, chart)
    _write_json(os.path.join(partial, "sounds.json"), effects)
    audio.mark_silent_cues(partial, chart)
    _write_json(os.path.join(partial, "chart.json"), chart)

    say("Decoding sprites...")
    description = sprites.export(_read(root, SPRITES), os.path.join(partial, "sprites"))
    _write_json(os.path.join(partial, "sprites", "sprites.json"), description)

    shutil.rmtree(out_dir, ignore_errors=True)
    os.replace(partial, out_dir)
    hits = chart["hits"]
    return {
        "problems": problems,
        "cpu_hits": sum(1 for h in hits if h["who"] == "cpu"),
        "player_hits": sum(1 for h in hits if h["who"] == "player"),
        "fast": sum(1 for h in hits if h["who"] == "player" and h["shot"] == "fast"),
        "slow": sum(1 for h in hits if h["who"] == "player" and h["shot"] == "slow"),
        "presses": len(presses), "beats": chart["beats"], "bpm": chart["bpm"],
        "music_seconds": music["samples_decoded"] / float(music["rate"]),
        "textures": len(description["textures"]), "skipped": description["skipped"],
        "unsupported": effects["unsupported_commands"],
    }


def run(source, out_dir, cache_dir, nodtool=None, keep_disc=False, say=print):
    nodtool_cmd = disc.find_nodtool(nodtool, disc.DEFAULT_TOOLS) if nodtool else None
    if not disc.output_is_safe(out_dir, disc.REPO_ROOT):
        raise disc.DiscImportError("%s is not ignored by git; game data must go under build/." % out_dir)
    disc.import_disc(source, cache_dir, nodtool_cmd, force=False)
    root = disc.find_partition_root(cache_dir)
    disc.check_supported(root)
    summary = import_from(root, os.path.abspath(out_dir), say)
    if not keep_disc:
        shutil.rmtree(cache_dir, ignore_errors=True)
    return summary
