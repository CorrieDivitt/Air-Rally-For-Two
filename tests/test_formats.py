# SPDX-License-Identifier: GPL-3.0-or-later
"""Decoder, chart and sequence tests. All data here is made up; none comes from the game."""

import array
import os
import struct
import sys
import unittest

sys.path.insert(0, os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
from airrally import audio, chart, dol, dsp, render, rseq, sprites  # noqa: E402


def wave(samples=None, rate=render.RATE):
    data = array.array("h", samples or [10000] * 3200)
    return {"rate": rate, "loop": False, "loop_start": 0, "channels": [data]}


def bank(program, key, velocity):
    return {"wave": 0, "attack": 127, "decay": 127, "sustain": 127, "release": 127, "hold": 0,
            "key": 60, "volume": 127, "pan": 64, "tune": 1.0}


INFO = {"volume": 1.0, "player": 0, "limit": 0, "priority": 64}
NOTE = bytes([60, 127, 0])
END = b"\xff"
TEMPO_125 = b"\xe1" + struct.pack(">h", 125)  # 125 BPM x 48 = exactly 10 ms per tick


def sequencer(body, **kw):
    return render.Sequencer(body, bank, [wave()], **kw)


class Adpcm(unittest.TestCase):
    def test_zero_predictor(self):
        frame = bytes([0x01, 0x12, 0xEF, 0, 0, 0, 0, 0])  # scale 2, nibbles 1 2 -2 -1
        out = dsp.decode_adpcm(frame, 0, [0] * 16, 0, 0, 6)
        self.assertEqual(list(out), [2, 4, -4, -2, 0, 0])

    def test_predictor_uses_history(self):
        coefs = [2048, 0] + [0] * 14  # next = previous + residual
        frame = bytes([0x00, 0x11, 0, 0, 0, 0, 0, 0])
        self.assertEqual(list(dsp.decode_adpcm(frame, 0, coefs, 100, 0, 3)), [101, 102, 102])

    def test_nibble_addresses(self):
        self.assertEqual(dsp.samples_from_nibbles(16), 14)
        self.assertEqual(dsp.samples_from_nibbles(21), 17)


class Commands(unittest.TestCase):
    def test_prefixes(self):
        c = rseq.decode(bytes([0xA3, 0xC1, 80, 0, 72]), 0)
        self.assertEqual((c.name, c.args, c.ramp, c.next), ("volume", [80], 72, 5))
        c = rseq.decode(bytes([0xA2, 0xA0, 0xF0, 0x80, 3, 0, 1, 0, 9]), 0)
        self.assertEqual((c.name, c.args, c.random, c.conditional), ("var_set", [3], (1, 9), True))

    def test_unknown_command_is_an_error(self):
        with self.assertRaises(rseq.SequenceError):
            rseq.decode(bytes([0xF5]), 0)


class Rendering(unittest.TestCase):
    def test_leading_wait_is_kept(self):
        seq = sequencer(TEMPO_125 + b"\x80\x15" + NOTE + END)  # wait 21 ticks
        sound = seq.schedule(0.0, "x", 0, INFO)
        seq.run()
        left, right = render.render_sound(sound, 2.0)
        self.assertAlmostEqual(render.onset_seconds([left, right]), 0.21, delta=0.001)

    def test_shared_variable_mutes_a_later_sound(self):
        mute = b"\xf0\x80\x15" + struct.pack(">h", 1) + END
        voice = b"\xf0\x95\x15" + struct.pack(">h", 0) + b"\xa2\xff" + NOTE + END
        seq = sequencer(mute + voice)
        seq.globals[21] = 0
        first = seq.schedule(0.0, "voice", len(mute), INFO)
        seq.schedule(1.0, "mute", 0, INFO)
        second = seq.schedule(2.0, "voice", len(mute), INFO)
        seq.run()
        self.assertEqual((len(first.voices), len(second.voices)), (1, 0))

    def test_voice_limit_stops_the_oldest(self):
        seq = sequencer(NOTE + END)
        info = dict(INFO, limit=1)
        first = seq.schedule(0.0, "a", 0, info)
        second = seq.schedule(0.02, "b", 0, info)
        seq.run()
        self.assertEqual((first.stopped, second.stopped), (0.02, None))

    def test_extra_track_plays_alongside(self):
        body = TEMPO_125 + b"\x88\x01" + (12).to_bytes(3, "big") + NOTE + END + b"\x80\x0a" + NOTE + END
        seq = sequencer(body)
        sound = seq.schedule(0.0, "x", 0, INFO)
        seq.run()
        self.assertEqual(sorted(round(v.start, 3) for v in sound.voices), [0.0, 0.1])

    def test_volume_is_applied_once(self):
        seq = sequencer(NOTE + END)
        sound = seq.schedule(0.0, "x", 0, INFO)
        seq.run()
        left, right = render.render_sound(sound, 1.0)
        self.assertAlmostEqual(max(left), 10000 * 0.5 ** 0.5, delta=2)


class FakeScripts:
    """Enough of an executable to run scripts from."""

    def __init__(self):
        self.words = {}

    def script(self, address, *commands):
        for op, a0, args in commands:
            for value in [op | len(args) << 10 | a0 << 14] + list(args):
                self.words[address] = value
                address += 4

    def u32(self, address):
        return self.words[address]


class Charts(unittest.TestCase):
    def test_scripts_run_with_delays_and_calls(self):
        fake = FakeScripts()
        fake.script(0x100, (chart.OP_REST, 48, []), (chart.OP_ASYNC_CALL, 0, [0x200, 24]),
                    (chart.OP_REST, 48, []), (chart.OP_CATCH, 0, []), (chart.OP_STOP, 0, []))
        fake.script(0x200, (chart.OP_CPU_HIT, 0, []), (chart.OP_STOP, 0, []))
        got = sorted((t, op) for t, op, _, _ in chart.commands(fake, 0x100))
        self.assertEqual(got, [(72, chart.OP_CPU_HIT), (96, chart.OP_CATCH)])

    def test_hits_and_cues(self):
        table = [{"sounds": {"player_fast": 10 * i + 1, "cpu_fast": 10 * i + 2, "player_slow": 10 * i + 3,
                             "cpu_slow": 10 * i + 4, "cpu_voice": 10 * i + 5, "change": 10 * i + 6,
                             "count": [1, 2, 3, 4]}, "window_ticks": [-4, -2, 2, 4]} for i in range(2)]
        events = [(0, chart.OP_DISTANCE, 1, [0, 0]), (100, chart.OP_FLIGHT, 48, []),
                  (100, chart.OP_CPU_HIT, 0, []), (100, chart.OP_WINDOW, 0, []),
                  (150, chart.OP_DISTANCE, 1, [1, 0]), (196, chart.OP_FLIGHT, 96, []),
                  (196, chart.OP_CPU_HIT, 0, []), (196, chart.OP_WINDOW, 0, []),
                  (268, chart.OP_VOICE, 0, [])]
        hits, cues, _ = chart.build_cues(events, table, 100)
        self.assertEqual([(h["tick"], h["who"], h["shot"]) for h in hits],
                         [(0, "cpu", "fast"), (48, "player", "fast"), (96, "cpu", "slow"), (192, "player", "slow")])
        self.assertEqual([c["sound"] for c in cues], [2, 5, 1, 14, 15, 16, 13])

    def test_voices_aim_at_the_next_beat(self):
        self.assertEqual(audio.target_tick({"kind": "count", "tick": 72}, 48), 96)
        self.assertEqual(audio.target_tick({"kind": "racket", "tick": 96}, 48), 96)

    def test_checks_report_disagreement(self):
        made = {"hits": [{"who": "player", "tick": 50}]}
        self.assertEqual(len(chart.check_chart(made, [48])), 2)

    def test_executable_addresses(self):
        head = [0] * 54
        head[0], head[18], head[36] = 0x100, 0x80004000, 8
        data = struct.pack(">54I", *head).ljust(0x100, b"\0") + struct.pack(">II", 7, 9)
        self.assertEqual(dol.Dol(data).u32(0x80004004), 9)
        with self.assertRaises(ValueError):
            dol.Dol(data).u32(0x80004008)


class Containers(unittest.TestCase):
    def test_yaz0_back_reference(self):
        data = b"Yaz0" + struct.pack(">I", 8) + bytes(8) + bytes([0xC0, 65, 66, 0x40, 0x01])
        self.assertEqual(sprites.yaz0(data), b"ABABABAB")

    def test_cell_animation(self):
        part = struct.pack(">5H2x2h3f3Bx", 1, 2, 3, 4, 0, -5, 6, 1.0, 1.0, 0.0, 0, 1, 255)
        key = struct.pack(">HHhhfffB3x", 0, 6, 1, -1, 1.0, 1.0, 0.0, 200)
        data = (struct.pack(">IB3x6H", 1, 0, 2, 0, 64, 32, 1, 0) + struct.pack(">H2x", 1) + part
                + struct.pack(">H2xH2x", 1, 1) + key)
        got = sprites.brcad(data)
        self.assertEqual(got["cells"][0][0]["pos"], [-5, 6])
        self.assertEqual(got["animations"][0][0]["frames"], 6)


if __name__ == "__main__":
    unittest.main()
