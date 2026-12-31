# SPDX-License-Identifier: GPL-3.0-or-later
"""Turn the game's level scripts into a chart: hits, sound cues, distances and timing windows.

Only addresses and structure offsets are written here. Every value in the chart is
read from the user's own copy of the game.
"""

# Addresses in sys/main.dol of Rhythm Heaven Fever (USA, SOME01 rev 0).
MAIN_SCRIPT = 0x8024260C
EXCHANGE_TRACK = 0x802418D8
AUTOPLAY_TRACK = 0x802408B8
RULES_TABLE = 0x802508F8
RULE_SIZE = 0x34
RULE_COUNT = 6
WAVE_TEMPO_ENTRY = 0x802E85B0   # {u16 sound, u16 sample rate, pointer to {u32 beats, u32 samples, u32 flags}}
MUSIC_SOUND = 6

TICKS_PER_BEAT = 48
SLOW_FROM_TICKS = 72.0          # a flight this long or longer uses the slow sounds
SOUND_CATCH = 756

# Script commands.
OP_ASYNC_CALL, OP_CALL, OP_RETURN, OP_STOP, OP_REST, OP_UNREST = 0x00, 0x01, 0x02, 0x03, 0x09, 0x0C
OP_PLAY_SFX_VOL, OP_PLAY_SFX, OP_START_MUSIC, OP_PRESS = 0x22, 0x23, 0x39, 0x44
OP_WINDOW, OP_DISTANCE, OP_CPU_HIT, OP_CATCH, OP_FLIGHT, OP_VOICE = 0x200, 0x201, 0x203, 0x204, 0x20B, 0x212


def rules(dol):
    """The distance table: sounds and timing window per plane distance."""
    out = []
    for i in range(RULE_COUNT):
        a = RULES_TABLE + i * RULE_SIZE
        ids = [dol.u16(a + 0x10 + 2 * n) for n in range(10)]
        out.append({
            "distance": dol.f32(a),
            "sounds": {"player_fast": ids[0], "cpu_fast": ids[1], "player_slow": ids[2], "cpu_slow": ids[3],
                       "cpu_voice": ids[4], "change": ids[5], "count": ids[6:10]},
            # ticks around the perfect moment: barely early, early limit, late limit, barely late
            "window_ticks": [dol.f32(a + 0x24 + 4 * n) for n in range(4)],
        })
    return out


def commands(dol, address, start=0, follow_calls=True, limit=20000):
    """Run a script and yield (tick, opcode, argument0, arguments) in execution order.

    Branches and waits for the hardware are not evaluated: the tracks read here are
    straight lists of commands.
    """
    tick = start
    for _ in range(limit):
        word = dol.u32(address)
        op, count, a0 = word & 0x3FF, (word >> 10) & 15, word >> 14
        args = [dol.u32(address + 4 + 4 * i) for i in range(count)]
        address += 4 + 4 * count
        if op == OP_REST:
            tick += a0
        elif op == OP_UNREST:
            tick -= a0
        elif op in (OP_RETURN, OP_STOP):
            return tick
        elif op == OP_ASYNC_CALL or (op == OP_CALL and follow_calls):
            delay = args[1] if op == OP_ASYNC_CALL and len(args) > 1 else 0
            end = yield from commands(dol, args[0], tick + delay, follow_calls, limit)
            if op == OP_CALL:
                tick = end
        else:
            yield tick, op, a0, args
    raise ValueError("script at %08X does not end" % address)


def main_events(dol):
    """The level's main script: its own commands plus the tracks it starts side by side.

    Returns (events, music start tick, exchange start tick, end tick).
    """
    events, tracks = [], []
    tick, address = 0, MAIN_SCRIPT
    music = exchange = end = None
    for _ in range(2000):
        word = dol.u32(address)
        op, count, a0 = word & 0x3FF, (word >> 10) & 15, word >> 14
        args = [dol.u32(address + 4 + 4 * i) for i in range(count)]
        address += 4 + 4 * count
        if op == OP_REST:
            tick += a0
        elif op in (OP_RETURN, OP_STOP):
            break
        elif op == OP_CALL:
            continue  # helper waits and the jump to the next scene
        elif op == OP_ASYNC_CALL:
            delay = args[1] if len(args) > 1 else 0
            if args[0] == EXCHANGE_TRACK:
                exchange = tick + delay
            tracks.append((args[0], tick + delay))
        else:
            if op == OP_START_MUSIC and music is None:
                music = tick
            if op == OP_CATCH:
                end = tick
            events.append((tick, op, a0, args))
    if music is None or exchange is None:
        raise ValueError("the level script does not start the music and the rally as expected")
    for address, start in tracks:
        if address != AUTOPLAY_TRACK:
            events.extend(commands(dol, address, start))
    return events, music, exchange, end


def autoplay_presses(dol):
    """Ticks (from the start of the rally) at which the game's demonstration presses A."""
    return sorted(t for t, op, a0, args in commands(dol, AUTOPLAY_TRACK)
                  if op == OP_PRESS and a0 == 1 and args == [4])


def music_timing(dol):
    """(beats, samples, sample rate) of the music, from the game's tempo table."""
    sound, rate = dol.u16(WAVE_TEMPO_ENTRY), dol.u16(WAVE_TEMPO_ENTRY + 2)
    if sound != MUSIC_SOUND:
        raise ValueError("tempo table entry is for sound %d, expected %d" % (sound, MUSIC_SOUND))
    table = dol.u32(WAVE_TEMPO_ENTRY + 4)
    return dol.u32(table), dol.u32(table + 4), rate


def build_cues(events, table, origin):
    """Turn script events into hits, sound cues and distance changes, on ticks counted from ORIGIN."""
    # Stable sort: commands on the same tick keep the order the scripts ran them in.
    events = sorted(events, key=lambda e: e[0])
    distance, changes = 0, []
    for tick, op, a0, args in events:
        if op == OP_DISTANCE and a0 == 1:  # a0 = which plane; 1 is the one that picks the sounds
            changes.append((tick - origin, args[0]))
    if not changes:
        raise ValueError("no plane distance is ever set")

    def distance_at(t):
        current = changes[0][1]
        for when, index in changes:
            if when <= t:
                current = index
        return current

    hits, cues, flight = [], [], None

    def cue(t, kind, sound, who=None, **extra):
        cues.append(dict(tick=t, kind=kind, sound=sound, who=who, distance=distance_at(t), **extra))

    for tick, op, a0, args in events:
        t = tick - origin
        sounds = table[distance_at(t)]["sounds"]
        if op == OP_FLIGHT:
            flight = a0
        elif op == OP_CPU_HIT:
            shot = "fast" if flight < SLOW_FROM_TICKS else "slow"
            hits.append({"tick": t, "who": "cpu", "shot": shot, "flight_ticks": flight})
            cue(t, "racket", sounds["cpu_" + shot], "cpu")
            cue(t, "cpu_voice", sounds["cpu_voice"], "cpu")
        elif op == OP_WINDOW:
            shot = "fast" if flight < SLOW_FROM_TICKS else "slow"
            at = t + flight
            hits.append({"tick": at, "who": "player", "shot": shot, "flight_ticks": flight,
                         "distance": distance_at(at), "window_ticks": table[distance_at(at)]["window_ticks"]})
            cue(at, "racket", table[distance_at(at)]["sounds"]["player_" + shot], "player")
        elif op == OP_VOICE:
            if a0 == 0:
                cue(t, "change", sounds["change"])
            else:
                cue(t, "count", sounds["count"][a0 - 1], count=a0)
        elif op == OP_CATCH:
            cue(t, "catch", SOUND_CATCH)
        elif op == OP_PLAY_SFX_VOL:
            cue(t, "scene", args[0], volume=args[1] / 256.0)
        elif op == OP_PLAY_SFX:
            cue(t, "scene", args[0], volume=args[1] / 256.0 if len(args) > 1 else 1.0)
    hits.sort(key=lambda h: h["tick"])
    cues.sort(key=lambda c: c["tick"])
    return hits, cues, [{"tick": t, "index": i} for t, i in changes]


def build_chart(dol, names=lambda sound: ""):
    table = rules(dol)
    events, music, origin, end = main_events(dol)
    beats, samples, rate = music_timing(dol)
    hits, cues, distances = build_cues(events, table, origin)
    for c in cues:
        c["name"] = names(c["sound"])
    return {
        "format": 1,
        "ticks_per_beat": TICKS_PER_BEAT,
        "beats": beats,
        "seconds_per_tick": samples / float(rate) / beats / TICKS_PER_BEAT,
        "bpm": 60.0 * beats * rate / samples,
        "music": {"file": "music.wav", "start_tick": music - origin, "sample_rate": rate, "samples": samples},
        "end_tick": None if end is None else end - origin,
        "hits": hits,
        "cues": cues,
        "distances": distances,
        "rules": table,
    }


def tick_seconds(chart, tick):
    """Seconds after the music starts."""
    return (tick - chart["music"]["start_tick"]) * chart["seconds_per_tick"]


def check_chart(chart, presses):
    """Sanity checks. Returns a list of problems (empty when the chart agrees with itself)."""
    problems = []
    player = [h["tick"] for h in chart["hits"] if h["who"] == "player"]
    if sorted(player) != sorted(presses):
        problems.append("player hits (%d) differ from the game's demonstration presses (%d)"
                        % (len(player), len(presses)))
    off = [h["tick"] for h in chart["hits"] if h["tick"] % TICKS_PER_BEAT]
    if off:
        problems.append("%d hits are not on a whole beat" % len(off))
    return problems
