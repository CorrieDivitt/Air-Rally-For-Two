# SPDX-License-Identifier: GPL-3.0-or-later
"""See-Saw's importer. The exchange rule is tested on made-up lists; the rest needs build/import_seesaw."""

import json
import os
import sys
import unittest

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
sys.path.insert(0, ROOT)
from airrally import seesaw  # noqa: E402

IMPORT = os.path.join(ROOT, "build", "import_seesaw")


class Replay(unittest.TestCase):
    def test_flight_length_follows_the_flyers_own_place(self):
        # made-up lists: left goes to the inner end, then outer, then the ground
        out = seesaw.replay([[1, 0, 2], [1, 0]], -96)
        self.assertEqual([l["who"] for l in out], [0, 1, 0, 1, 0])
        self.assertEqual([l["flight"] for l in out], [96, 96, 48, 48, 96])
        self.assertEqual([l["tick"] for l in out], [0, 96, 144, 192, 288])
        self.assertEqual(out[-1]["to"], 2)


@unittest.skipUnless(os.path.isfile(os.path.join(IMPORT, "chart.json")), "See-Saw has not been imported")
class Imported(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        with open(os.path.join(IMPORT, "chart.json"), encoding="utf-8") as fh:
            cls.chart = json.load(fh)
        with open(os.path.join(IMPORT, "sounds.json"), encoding="utf-8") as fh:
            cls.sounds = json.load(fh)

    def test_120_landings_to_press(self):
        landings = self.chart["landings"]
        self.assertEqual(len(landings), 121)
        self.assertEqual(sum(l["who"] == 1 for l in landings[:-1]), 60)
        self.assertEqual(sum(l["who"] == 0 for l in landings[:-1]), 60)
        self.assertEqual(landings[-1]["to"], 2)

    def test_replay_matches_the_discs_demonstration_presses(self):
        disc_root = os.environ.get("SEESAW_DISC")
        if not disc_root:
            self.skipTest("set SEESAW_DISC to an extracted disc to compare again (the importer compares every time)")
        from airrally import dol
        with open(os.path.join(disc_root, "sys", "main.dol"), "rb") as fh:
            chart, presses = seesaw.build_chart(dol.Dol(fh.read()))
        self.assertEqual(seesaw.check_chart(chart, presses), [])
        self.assertEqual(chart["landings"], self.chart["landings"])

    def test_tempo_map_ends_with_the_music(self):
        music = self.chart["music"]
        self.assertEqual(sum(r["samples"] for r in self.chart["tempo"]), music["samples"])
        size = os.path.getsize(os.path.join(IMPORT, "music.wav"))
        self.assertAlmostEqual(size / (music["sample_rate"] * 4), music["samples"] / music["sample_rate"], delta=0.01)

    def test_every_sound_at_every_tempo(self):
        tempos = {int(round(seesaw.segment_bpm(r))) for r in self.chart["tempo"]}
        have = {f["sound"] for f in self.sounds["files"]}
        for bpm in tempos:
            for sound in seesaw.SOUNDS:
                self.assertIn(sound * 1000 + bpm, have)
            for voice in seesaw.VOICES:
                self.assertIn((voice + seesaw.SECOND) * 1000 + bpm, have)


if __name__ == "__main__":
    unittest.main()
