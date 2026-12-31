#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
# Copied from our own Rhythm-Heaven-Fever-VR repository (commit 9435ae9 plus working changes), GPL-3.0-or-later.
"""Clean-repo guard.

Refuses anything that is, or is derived from, game data: disc images, the game
executable, Nintendo file formats, decoded audio and images, compiled binaries,
recompiler or disassembler output, and console keys.

Usage:
    python scripts/check_clean.py --staged     what is about to be committed (pre-commit hook)
    python scripts/check_clean.py --all        every tracked file (CI)
    python scripts/check_clean.py --history    every blob in every commit (CI)
    python scripts/check_clean.py PATH...      files or folders on disk

Exit status is 0 when clean and 1 when anything is refused.
Standard library only; Python 3.8 or newer. Policy: docs/clean-repo-policy.md
"""

import argparse
import hashlib
import os
import re
import struct
import subprocess
import sys

# --------------------------------------------------------------------------- policy

MAX_BYTES = 2 * 1024 * 1024  # nothing this project writes by hand is larger

# Folder names that must never appear in a tracked path (compared lower-case).
BLOCKED_DIRS = {
    "game files", "game-files", "gamefiles", "roms", "rom", "isos", "dumps", "dump",
    "extracted", "orig", "generated", "recompiled", "translated",
}

DISC_EXT = {
    ".iso", ".rvz", ".wbfs", ".wia", ".gcz", ".gcm", ".ciso", ".nkit", ".tgc",
    ".3ds", ".cia", ".cci", ".cxi", ".cfa", ".ncch", ".nds", ".app", ".wad",
}
EXECUTABLE_EXT = {".dol", ".rel", ".elf", ".exe", ".dll", ".so", ".dylib", ".o", ".obj", ".a", ".lib", ".apk"}
NINTENDO_EXT = {
    # Wii
    ".szs", ".arc", ".carc", ".u8", ".brcad", ".tpl", ".brsar", ".brstm", ".brwav", ".rwav",
    ".brwsd", ".brbnk", ".brseq", ".brwar", ".brlyt", ".brlan", ".brfnt", ".brres", ".bmg",
    ".bnr", ".thp", ".brctr",
    # 3DS
    ".bccad", ".ctpk", ".bcsar", ".bcstm", ".bcwav", ".bcgrp", ".bcwar", ".bcbnk", ".bcseq",
    ".bclyt", ".bclan", ".bcfnt", ".bflyt", ".bflan", ".bffnt", ".bcres", ".bch", ".shbin",
    ".sarc", ".darc", ".zlib", ".msbt", ".smdh", ".cdc",
    # saves and movies made from the game
    ".sav", ".dtm", ".gci",
}
AUDIO_EXT = {".wav", ".ogg", ".mp3", ".flac", ".aac", ".m4a", ".opus", ".dsp", ".adpcm", ".mid", ".midi"}
VIDEO_EXT = {".mp4", ".mkv", ".avi", ".mov", ".webm"}
IMAGE_EXT = {".png", ".jpg", ".jpeg", ".gif", ".bmp", ".webp", ".tga", ".dds", ".ktx", ".ktx2", ".tif", ".tiff", ".psd"}
ARCHIVE_EXT = {".zip", ".7z", ".rar", ".tar", ".gz", ".xz", ".bz2", ".zst"}

# Images are refused everywhere except under these prefixes (our own screenshots
# of tools and diagrams). In-game screenshots do not belong there either.
IMAGE_ALLOWED_PREFIXES = ("docs/images/",)

# Paths excused from the *text heuristics* only. One path per line, '#' starts a
# comment. Extension, magic, hash and size rules can never be excused.
ALLOWLIST_FILE = "scripts/clean_repo_allow.txt"

# (offset, bytes, what it is)
MAGIC = [
    (0x18, b"\x5d\x1c\x9e\xa3", "Wii disc image"),
    (0x1C, b"\xc2\x33\x9f\x3d", "GameCube disc image"),
    (0, b"RVZ\x01", "RVZ disc image"),
    (0, b"WIA\x01", "WIA disc image"),
    (0, b"WBFS", "WBFS disc image"),
    (0, b"CISO", "CISO disc image"),
    (0, b"\x01\xc0\x0b\xb1", "GCZ disc image"),
    (0x100, b"NCSD", "3DS cartridge image"),
    (0x100, b"NCCH", "3DS NCCH container"),
    (0, b"\x20\x20\x00\x00\x00\x00\x00\x00", "3DS CIA"),
    (0, b"Yaz0", "Yaz0-compressed game archive"),
    (0, b"Yay0", "Yay0-compressed game archive"),
    (0, b"U\xaa8-", "U8 game archive"),
    (0, b"\x00\x20\xaf\x30", "TPL texture"),
    (0, b"\x01\x32\xb4\xd8", "BRCAD cell animation"),
    (0, b"\xbf\x2c\x33\x01", "BCCAD cell animation"),
    (0, b"RSAR", "BRSAR sound archive"),
    (0, b"RSTM", "BRSTM audio stream"),
    (0, b"RWAV", "RWAV audio"),
    (0, b"RWSD", "RWSD wave sound data"),
    (0, b"RBNK", "RBNK sound bank"),
    (0, b"RSEQ", "RSEQ sequence"),
    (0, b"RWAR", "RWAR wave archive"),
    (0, b"RLYT", "BRLYT layout"),
    (0, b"RLAN", "BRLAN layout animation"),
    (0, b"RFNT", "BRFNT font"),
    (0, b"bres", "BRRES resource"),
    (0, b"MESGbmg1", "BMG message file"),
    (0, b"SARC", "SARC game archive"),
    (0, b"darc", "darc game archive"),
    (0, b"CTPK", "CTPK texture package"),
    (0, b"CSAR", "BCSAR sound archive"),
    (0, b"CSTM", "BCSTM audio stream"),
    (0, b"CWAV", "BCWAV audio"),
    (0, b"CGFX", "CGFX resource"),
    (0, b"CLYT", "BCLYT layout"),
    (0, b"FLYT", "BFLYT layout"),
    (0, b"CFNT", "BCFNT font"),
    (0, b"SMDH", "3DS icon data"),
    (0, b"\x7fELF", "compiled binary (ELF)"),
    (0, b"MZ\x90\x00", "compiled binary (Windows PE)"),
    (0, b"OggS", "audio (Ogg)"),
    (0, b"fLaC", "audio (FLAC)"),
    (0, b"ID3", "audio (MP3)"),
    (0, b"MThd", "MIDI sequence"),
]
IMAGE_MAGIC = [
    (0, b"\x89PNG\r\n\x1a\n"), (0, b"\xff\xd8\xff"), (0, b"GIF8"), (0, b"DDS "),
    (0, b"\xabKTX"), (8, b"WEBP"),
]

# SHA-1 of files that must never be committed whatever they are called.
KNOWN_SHA1 = {
    "d96d2c7e50b0c713cb8fcb18835258351ada5576": "Rhythm Heaven Fever (USA, SOME01) main.dol",
}

# SHA-256 of console keys written as 32 hex digits. Only digests are stored
# here, so this file does not contain the keys it looks for.
KEY_SHA256 = {
    "8d5ba5a1349f1ad89fb3dff7517f4a8d3d987268b7e262110c97e7718cf7ced7": "the Wii common key",
    "719aba4aaaae8837a199b2d3aeb93f17300cdfcbe9e8b22df3e7a72c77c7d7e7": "the Wii Korean common key",
}

AUTO_SYMBOL = re.compile(r"\b(?:fn|lbl|func|sub|jump|switch)_8[0-9A-Fa-f]{7}\b")
AUTO_SYMBOL_LIMIT = 150      # distinct auto-named game symbols in one file
DISASM_LINE = re.compile(r"^\s*/\*\s*8[0-9A-Fa-f]{7}\s+[0-9A-Fa-f]{8}\s+(?:[0-9A-Fa-f]{2} ){4}\*/", re.M)
DISASM_LIMIT = 20
RAW_INSN = re.compile(r"\.4byte\s+0x[0-9A-Fa-f]{8}|\.long\s+0x[0-9A-Fa-f]{8}")
RAW_INSN_LIMIT = 400
HEX32 = re.compile(r"(?<![0-9A-Fa-f])[0-9A-Fa-f]{32}(?![0-9A-Fa-f])")
HEX_BYTES16 = re.compile(r"(?:0x[0-9A-Fa-f]{2}\s*,\s*){15}0x[0-9A-Fa-f]{2}")

# --------------------------------------------------------------------------- checks


def looks_like_dol(head):
    """A DOL has no magic number, so recognise its header layout."""
    if len(head) < 0x100:
        return False
    offs = struct.unpack(">18I", head[0x00:0x48])
    addrs = struct.unpack(">18I", head[0x48:0x90])
    sizes = struct.unpack(">18I", head[0x90:0xD8])
    bss_addr, bss_size, entry = struct.unpack(">3I", head[0xD8:0xE4])
    if offs[0] != 0x100 or sizes[0] == 0:
        return False
    in_ram = lambda a: 0x80003000 <= a < 0x81800000
    used = [(o, a, s) for o, a, s in zip(offs, addrs, sizes) if s]
    if len(used) < 2 or not all(in_ram(a) and o >= 0x100 and o % 0x20 == 0 for o, a, s in used):
        return False
    return in_ram(entry) and (bss_size == 0 or in_ram(bss_addr))


def check_blob(path, size, head, data, allow=frozenset()):
    """Return the reasons this file is refused (empty list when it is fine).

    path  repository-relative, forward slashes
    size  full size in bytes
    head  the first bytes of the file (at least 0x200 when the file is that long)
    data  the whole file, or None when it is larger than MAX_BYTES
    """
    reasons = []
    lower = path.lower()
    parts = lower.split("/")
    ext = os.path.splitext(parts[-1])[1]
    if parts[-1].endswith(".nkit.iso") or parts[-1].endswith(".nkit.gcz"):
        ext = ".nkit"

    for part in parts[:-1]:
        if part in BLOCKED_DIRS:
            reasons.append("is inside a '%s' folder, which is reserved for game data or generated code" % part)
            break

    if ext in DISC_EXT:
        reasons.append("disc or cartridge image (%s)" % ext)
    elif ext in EXECUTABLE_EXT:
        reasons.append("executable or compiled code (%s)" % ext)
    elif ext in NINTENDO_EXT:
        reasons.append("Nintendo game file format (%s)" % ext)
    elif ext in AUDIO_EXT:
        reasons.append("audio file (%s); decoded game audio must stay local" % ext)
    elif ext in VIDEO_EXT:
        reasons.append("video file (%s)" % ext)
    elif ext in ARCHIVE_EXT:
        reasons.append("archive (%s); its contents cannot be checked" % ext)

    # Printable-ASCII signatures only count in files that also contain a NUL byte
    # early on, so a text file that merely starts with "RSAR" is not mistaken for one.
    binary_head = b"\0" in head
    is_image = ext in IMAGE_EXT or (binary_head and (
        any(head[o:o + len(m)] == m for o, m in IMAGE_MAGIC)
        or (head[:2] == b"BM" and head[6:10] == b"\0\0\0\0")))
    if is_image and not lower.startswith(IMAGE_ALLOWED_PREFIXES):
        reasons.append("image outside %s; decoded game art must stay local" % " or ".join(IMAGE_ALLOWED_PREFIXES))

    for off, magic, what in MAGIC:
        if head[off:off + len(magic)] == magic and (binary_head or not magic.isalnum()):
            reasons.append("content is a %s" % what)
            break
    else:
        if binary_head and head[:4] == b"RIFF" and head[8:12] in (b"WAVE", b"AVI "):
            reasons.append("content is audio or video (RIFF)")
        elif looks_like_dol(head):
            reasons.append("content looks like a GameCube/Wii DOL executable")

    if size > MAX_BYTES:
        reasons.append("is %.1f MB; the limit is %.0f MB" % (size / 1048576.0, MAX_BYTES / 1048576.0))

    if data is not None:
        known = KNOWN_SHA1.get(hashlib.sha1(data).hexdigest())
        if known:
            reasons.append("is %s" % known)
        if b"\0" in data[:8192]:
            if not reasons and not is_image:
                reasons.append("binary file of an unrecognised type; this repo holds source text only")
        else:
            reasons.extend(check_text(path, data.decode("utf-8", "replace"), path in allow))
    return reasons


def check_text(path, text, excused=False):
    reasons = []
    for token in HEX32.findall(text):
        what = KEY_SHA256.get(hashlib.sha256(token.lower().encode()).hexdigest())
        if what:
            reasons.append("contains %s" % what)
    for run in HEX_BYTES16.findall(text):
        token = "".join(re.findall(r"0x([0-9A-Fa-f]{2})", run)).lower()
        what = KEY_SHA256.get(hashlib.sha256(token.encode()).hexdigest())
        if what:
            reasons.append("contains %s" % what)
    if excused:
        return reasons
    symbols = len(set(AUTO_SYMBOL.findall(text)))
    if symbols > AUTO_SYMBOL_LIMIT:
        reasons.append("names %d auto-labelled game functions; looks like translated or decompiled game code" % symbols)
    if len(DISASM_LINE.findall(text)) >= DISASM_LIMIT:
        reasons.append("looks like a disassembly listing of the game")
    if len(RAW_INSN.findall(text)) >= RAW_INSN_LIMIT:
        reasons.append("looks like a raw dump of game code or data")
    return reasons


# --------------------------------------------------------------------------- git plumbing


def git(*args, **kw):
    return subprocess.run(("git",) + args, stdout=subprocess.PIPE, stderr=subprocess.PIPE, check=True, **kw).stdout


def decode(raw):
    return raw.decode("utf-8", "surrogateescape")


def blob_size(sha):
    return int(git("cat-file", "-s", sha).strip())


def blob_bytes(sha, limit=None):
    if limit is None:
        return git("cat-file", "blob", sha)
    proc = subprocess.Popen(("git", "cat-file", "blob", sha), stdout=subprocess.PIPE, stderr=subprocess.DEVNULL)
    try:
        return proc.stdout.read(limit)
    finally:
        proc.stdout.close()
        proc.kill()
        proc.wait()


def staged_blobs():
    raw = git("diff", "--cached", "--raw", "-z", "--no-renames", "--no-abbrev", "--diff-filter=AMT")
    fields = raw.split(b"\0")
    for meta, path in zip(fields[0::2], fields[1::2]):
        _, mode, _, sha, _ = decode(meta).lstrip(":").split(" ")
        if mode != "160000":  # submodule pointer
            yield decode(path), sha


def tracked_blobs():
    for entry in git("ls-files", "-s", "-z").split(b"\0"):
        if entry:
            meta, path = entry.split(b"\t", 1)
            mode, sha, _ = decode(meta).split(" ")
            if mode != "160000":
                yield decode(path), sha


def history_blobs():
    seen = set()
    for line in git("rev-list", "--objects", "--all").splitlines():
        sha, _, path = line.partition(b" ")
        sha = decode(sha)
        if not path or (sha, path) in seen:
            continue
        seen.add((sha, path))
        if git("cat-file", "-t", sha).strip() == b"blob":
            yield decode(path), sha


def disk_files(paths):
    for root in paths:
        if os.path.isdir(root):
            for folder, dirs, files in os.walk(root):
                dirs[:] = [d for d in dirs if d != ".git"]
                for name in files:
                    yield os.path.join(folder, name)
        else:
            yield root


def load_allowlist():
    allow = set()
    try:
        top = decode(git("rev-parse", "--show-toplevel").strip())
    except (subprocess.CalledProcessError, OSError):
        top = "."
    try:
        with open(os.path.join(top, ALLOWLIST_FILE), encoding="utf-8") as fh:
            for line in fh:
                line = line.split("#", 1)[0].strip()
                if line:
                    allow.add(line.replace("\\", "/"))
    except OSError:
        pass
    return frozenset(allow)


# --------------------------------------------------------------------------- entry point


def main(argv=None):
    ap = argparse.ArgumentParser(description="Refuse game data and generated game code in this repository.")
    mode = ap.add_mutually_exclusive_group()
    mode.add_argument("--staged", action="store_true", help="check what is staged for commit")
    mode.add_argument("--all", action="store_true", help="check every tracked file")
    mode.add_argument("--history", action="store_true", help="check every blob in every commit")
    ap.add_argument("paths", nargs="*", help="files or folders on disk")
    args = ap.parse_args(argv)
    if not (args.staged or args.all or args.history or args.paths):
        ap.error("choose --staged, --all, --history, or give paths")

    allow = load_allowlist()
    problems = []
    count = 0

    if args.paths:
        for path in disk_files(args.paths):
            count += 1
            size = os.path.getsize(path)
            with open(path, "rb") as fh:
                head = fh.read(0x200)
                data = head + fh.read() if size <= MAX_BYTES else None
            rel = os.path.relpath(path).replace(os.sep, "/")
            problems += [(rel, r) for r in check_blob(rel, size, head, data, allow)]
    else:
        blobs = staged_blobs() if args.staged else tracked_blobs() if args.all else history_blobs()
        for path, sha in blobs:
            count += 1
            size = blob_size(sha)
            if size <= MAX_BYTES:
                data = blob_bytes(sha)
                head = data[:0x200]
            else:
                data, head = None, blob_bytes(sha, 0x200)
            problems += [(path, r) for r in check_blob(path, size, head, data, allow)]

    out = sys.stderr
    if problems:
        out.write("\nClean-repo check FAILED. These files must not be committed:\n\n")
        for path, reason in problems:
            out.write("  %s\n      %s\n" % (path.encode("utf-8", "backslashreplace").decode("ascii", "backslashreplace"), reason))
        out.write("\nGame data, anything decoded from it, and recompiler output stay on your own\n"
                  "disk, outside the repository. See docs/clean-repo-policy.md.\n\n")
        return 1
    sys.stdout.write("Clean-repo check passed (%d file%s).\n" % (count, "" if count == 1 else "s"))
    return 0


if __name__ == "__main__":
    sys.exit(main())
