# SPDX-License-Identifier: GPL-3.0-or-later
# Copied from our own Rhythm-Heaven-Fever-VR repository (commit 9435ae9 plus working changes), GPL-3.0-or-later.
"""Tests for scripts/check_clean.py.

Every fixture is synthetic: a few signature bytes followed by filler. No game
data is used or needed.

    python -m unittest discover -s tests -v
"""

import hashlib
import os
import shutil
import struct
import subprocess
import sys
import tempfile
import unittest

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
sys.path.insert(0, os.path.join(ROOT, "scripts"))
import check_clean as cc  # noqa: E402


def reasons(path, data, allow=frozenset()):
    return cc.check_blob(path, len(data), data[:0x200], data, allow)


def at(offset, magic, total=0x400):
    return b"\0" * offset + magic + b"\0" * (total - offset - len(magic))


class Refused(unittest.TestCase):
    def assertRefused(self, path, data, needle):
        got = reasons(path, data)
        self.assertTrue(any(needle in r for r in got), "%s: expected %r in %r" % (path, needle, got))

    def test_disc_images_by_extension(self):
        for name in ("game.iso", "game.rvz", "game.wbfs", "Game.3DS", "game.cia", "main.ncch", "x.nkit.iso"):
            self.assertRefused(name, b"hello", "disc or cartridge image")

    def test_nintendo_formats_by_extension(self):
        for name in ("cellanim.szs", "a.brcad", "a.bccad", "a.tpl", "rev.brsar", "a.brlyt", "a.bmg", "a.ctpk", "a.zlib"):
            self.assertRefused(name, b"hello", "Nintendo game file format")

    def test_executables_by_extension(self):
        for name in ("main.dol", "StaticR.rel", "game.exe", "libgame.so", "game.apk"):
            self.assertRefused(name, b"hello", "executable or compiled code")

    def test_renamed_files_are_caught_by_content(self):
        cases = [
            (at(0x18, b"\x5d\x1c\x9e\xa3"), "Wii disc image"),
            (at(0, b"RVZ\x01"), "RVZ disc image"),
            (at(0x100, b"NCSD"), "3DS cartridge image"),
            (at(0x100, b"NCCH"), "3DS NCCH container"),
            (at(0, b"Yaz0"), "Yaz0"),
            (at(0, b"U\xaa8-"), "U8 game archive"),
            (at(0, b"\x00\x20\xaf\x30"), "TPL texture"),
            (at(0, b"\x01\x32\xb4\xd8"), "BRCAD"),
            (at(0, b"\xbf\x2c\x33\x01"), "BCCAD"),
            (at(0, b"RSAR"), "BRSAR"),
            (at(0, b"SARC"), "SARC"),
            (at(0, b"\x7fELF"), "compiled binary"),
            (b"RIFF\x24\0\0\0WAVEfmt " + b"\0" * 64, "audio or video"),
        ]
        for data, needle in cases:
            self.assertRefused("notes/readme.txt", data, needle)

    def test_dol_header_is_recognised(self):
        offs = [0x100, 0x2820] + [0] * 5 + [0x1F2E00] + [0] * 10
        addrs = [0x80004000, 0x80006F00] + [0] * 5 + [0x80006720] + [0] * 10
        sizes = [0x2720, 0x1F05E0] + [0] * 5 + [0x340] + [0] * 10
        head = struct.pack(">18I", *offs) + struct.pack(">18I", *addrs) + struct.pack(">18I", *sizes)
        head += struct.pack(">3I", 0x80320140, 0xB5C48, 0x80004050) + b"\0" * 0x1C
        self.assertEqual(len(head), 0x100)
        self.assertRefused("data/blob.dat", head + b"\0" * 0x100, "DOL executable")

    def test_known_hash(self):
        data = b"stand-in for a file whose hash is on the list\n"
        old = dict(cc.KNOWN_SHA1)
        cc.KNOWN_SHA1[hashlib.sha1(data).hexdigest()] = "a listed file"
        try:
            self.assertRefused("src/thing.txt", data, "is a listed file")
        finally:
            cc.KNOWN_SHA1.clear()
            cc.KNOWN_SHA1.update(old)

    def test_reserved_folders(self):
        self.assertRefused("Game files/readme.txt", b"hi\n", "reserved for game data")
        self.assertRefused("build/generated/funcs.c", b"int x;\n", "reserved for game data")

    def test_media(self):
        self.assertRefused("sfx/hit.wav", b"x", "audio file")
        self.assertRefused("art/karate.png", b"\x89PNG\r\n\x1a\n" + b"\0" * 32, "image outside")
        self.assertRefused("src/sheet.dat", b"\x89PNG\r\n\x1a\n" + b"\0" * 32, "image outside")
        self.assertRefused("pack.zip", b"PK\x03\x04", "archive")

    def test_size_limit(self):
        self.assertTrue(any("limit" in r for r in cc.check_blob("big.txt", cc.MAX_BYTES + 1, b"a" * 0x200, None)))

    def test_unknown_binary(self):
        self.assertRefused("src/mystery.dat", b"\x12\x34\0\0\x56\x78" * 20, "unrecognised type")

    def test_translated_code(self):
        body = "".join("void fn_80%06X(void) { }\n" % (0x100000 + i * 4) for i in range(200))
        self.assertRefused("src/funcs.c", body.encode(), "translated or decompiled")

    def test_disassembly_listing(self):
        body = "".join("/* 80%06X 0000%04X  7C 08 02 A6 */\tmflr r0\n" % (0x4000 + i * 4, i * 4) for i in range(40))
        self.assertRefused("asm/main.s", body.encode(), "disassembly listing")

    def test_console_key(self):
        token = "00112233445566778899aabbccddeeff"
        cc.KEY_SHA256[hashlib.sha256(token.encode()).hexdigest()] = "a test key"
        try:
            self.assertRefused("src/keys.h", ("static const char *k = \"%s\";\n" % token.upper()).encode(), "contains a test key")
            as_bytes = ", ".join("0x" + token[i:i + 2] for i in range(0, 32, 2))
            self.assertRefused("src/keys.c", ("unsigned char k[16] = { %s };\n" % as_bytes).encode(), "contains a test key")
        finally:
            del cc.KEY_SHA256[hashlib.sha256(token.encode()).hexdigest()]


class Allowed(unittest.TestCase):
    def assertClean(self, path, data, allow=frozenset()):
        self.assertEqual(reasons(path, data, allow), [], path)

    def test_source_and_docs(self):
        self.assertClean("src/stage/renderer.cpp", b"// stage renderer\nint main() { return 0; }\n")
        self.assertClean("docs/notes.md", "# Notes\n\nCafé Rhythm Test offsets.\n".encode())
        self.assertClean("config/depth/karateman.json", b'{"layers": {"0": 0.0, "1": 0.12}}\n')

    def test_text_that_only_mentions_a_format(self):
        self.assertClean("docs/formats.md", b"RSAR is the sound archive format; Yaz0 is the compression.\n")
        self.assertClean("docs/sarc.txt", b"SARC archives hold the 3DS cell animations.\n")

    def test_a_few_game_symbols_are_fine(self):
        hooks = "\n".join("hook fn_80%06X" % (0x1EB130 + i * 0x40) for i in range(40)).encode()
        self.assertClean("config/hooks.txt", hooks)

    def test_own_image_in_docs(self):
        self.assertClean("docs/images/dashboard.png", b"\x89PNG\r\n\x1a\n" + b"\0" * 64)

    def test_allowlist_excuses_text_heuristics_only(self):
        body = "".join("fn_80%06X\n" % (0x100000 + i * 4) for i in range(200)).encode()
        self.assertClean("config/symbols-of-interest.txt", body, frozenset({"config/symbols-of-interest.txt"}))
        self.assertNotEqual(reasons("x.iso", b"hi", frozenset({"x.iso"})), [])

    def test_repository_files_pass_their_own_check(self):
        # Tracked and not-yet-added files, as git sees them. Ignored paths
        # (build/) and submodule contents (external/) are not ours to check.
        try:
            listed = subprocess.run(["git", "-C", ROOT, "ls-files", "-z", "--cached", "--others", "--exclude-standard"],
                                    stdout=subprocess.PIPE, stderr=subprocess.DEVNULL, check=True).stdout
            paths = [p.decode("utf-8", "surrogateescape") for p in listed.split(b"\0") if p]
        except (OSError, subprocess.CalledProcessError):
            self.skipTest("not a git checkout")
        self.assertIn("scripts/check_clean.py", paths)
        for rel in paths:
            full = os.path.join(ROOT, *rel.split("/"))
            if os.path.isfile(full) and not os.path.islink(full):
                with open(full, "rb") as fh:
                    self.assertClean(rel, fh.read())


@unittest.skipUnless(shutil.which("git"), "git is not installed")
class StagedMode(unittest.TestCase):
    def setUp(self):
        self.tmp = tempfile.mkdtemp()
        self.run_git("init", "-q")
        self.run_git("config", "user.email", "test@example.invalid")
        self.run_git("config", "user.name", "Test")

    def tearDown(self):
        shutil.rmtree(self.tmp, ignore_errors=True)

    def run_git(self, *args):
        subprocess.run(("git",) + args, cwd=self.tmp, check=True, stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)

    def check(self, *args):
        script = os.path.join(ROOT, "scripts", "check_clean.py")
        return subprocess.run([sys.executable, script] + list(args), cwd=self.tmp, stdout=subprocess.PIPE, stderr=subprocess.PIPE)

    def write(self, rel, data):
        full = os.path.join(self.tmp, rel)
        os.makedirs(os.path.dirname(full) or self.tmp, exist_ok=True)
        with open(full, "wb") as fh:
            fh.write(data)

    def test_staged_then_history(self):
        self.write("README.md", b"# test\n")
        self.run_git("add", "README.md")
        self.assertEqual(self.check("--staged").returncode, 0)
        self.run_git("commit", "-q", "-m", "one")

        self.write("assets/cellanim.dat", at(0, b"Yaz0"))
        self.run_git("add", "-f", "assets/cellanim.dat")
        result = self.check("--staged")
        self.assertEqual(result.returncode, 1)
        self.assertIn(b"assets/cellanim.dat", result.stderr)
        self.assertIn(b"Yaz0", result.stderr)

        # Committed and then deleted: gone from the tree, still in history.
        self.run_git("commit", "-q", "--no-verify", "-m", "two")
        self.run_git("rm", "-q", "assets/cellanim.dat")
        self.run_git("commit", "-q", "--no-verify", "-m", "three")
        self.assertEqual(self.check("--all").returncode, 0)
        self.assertEqual(self.check("--history").returncode, 1)


if __name__ == "__main__":
    unittest.main()
