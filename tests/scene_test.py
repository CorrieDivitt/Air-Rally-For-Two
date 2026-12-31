# SPDX-License-Identifier: GPL-3.0-or-later
"""Draws the song's last scenery as it passes the camera, with SDL's software renderer (test pictures use it).

A sprite there grows to 40,000 pixels and more, which used to end the game inside SDL. Needs a built game and an
import; AIR_RALLY_EXE names another build. Not run by "unittest discover": python tests\\scene_test.py
"""

import os
import pathlib
import subprocess
import tempfile
import unittest

ROOT = pathlib.Path(__file__).resolve().parent.parent
EXE = pathlib.Path(os.environ.get("AIR_RALLY_EXE", ROOT / "build" / "cmake" / "Release" / "air-rally.exe"))
DATA = ROOT / "build" / "import"


class SceneryPassingTheCamera(unittest.TestCase):
    def test_after_the_song(self):
        if not EXE.exists() or not (DATA / "scene.json").exists():
            self.skipTest("needs a built game and an imported disc")
        beats = ",".join("%.1f" % (320 + i / 10) for i in range(70))
        env = dict(os.environ, SDL_VIDEO_DRIVER="offscreen", SDL_AUDIO_DRIVER="dummy")
        for mode in ("cpu", "easy"):
            with tempfile.TemporaryDirectory() as out:
                done = subprocess.run([str(EXE), "--data", str(DATA), "--test-no-log", "--test-shots", out, "--test-mode", mode,
                                       "--test-solo", "--test-beats", beats], env=env, capture_output=True, timeout=600)
                self.assertEqual(done.returncode, 0, mode)
                self.assertTrue(list(pathlib.Path(out).glob("*_0326.90.png")), mode)


if __name__ == "__main__":
    unittest.main()
