#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
"""Extract the player's own disc image and check that it is the supported version.

Copied from tools/import_disc.py of our own Rhythm-Heaven-Fever-VR repository (commit 9435ae9
plus working changes), same licence. Changed here: the list of expected files and the revision check.
Disc images are read with nodtool (https://github.com/encounter/nod); a pinned release is
downloaded and its SHA-256 checked if none is found. Standard library only.
"""

import datetime
import hashlib
import json
import os
import platform
import shutil
import stat
import subprocess
import sys
import urllib.request

REPO_ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
DEFAULT_OUT = os.path.join(REPO_ROOT, "build", "disc")
DEFAULT_TOOLS = os.path.join(REPO_ROOT, "build", "tools")
MANIFEST = "import.json"

# Supported versions, keyed by the SHA-1 of sys/main.dol.
SUPPORTED = {
    "d96d2c7e50b0c713cb8fcb18835258351ada5576": {"game_id": "SOME01", "name": "Rhythm Heaven Fever (USA)"},
}

# Files the rest of the build expects, relative to the extracted partition.
EXPECTED = [
    "files/EN/content2/rev_tengoku.brsar",
    "files/EN/content2/cellanim/badminton/ver0/cellanim.szs",
]

NODTOOL_VERSION = "v2.0.0-alpha.12"
NODTOOL_URL = "https://github.com/encounter/nod/releases/download/%s/%s"
# asset name -> SHA-256, as published with the release
NODTOOL_ASSETS = {
    "nodtool-windows-x86_64.exe": "f65de62c44f0ad5d179eff85bd1e92099713ffacbf717f651fb761129a25c7bc",
    "nodtool-windows-arm64.exe": "463d5f7fd7d753fde05c6772f8114ec6f8ab6eaf054790ed9b95a89ef8c63526",
    "nodtool-windows-x86.exe": "293ad6cb4eed336c65e154878106a8edcc920905cb667e5d04a7baa4c3d65621",
    "nodtool-linux-x86_64": "ee8345c004248eb82a86dd0c6068e0fcf3dc75baf68d18fe949bf4589822f5a5",
    "nodtool-linux-aarch64": "33e801c0e4aee7e714ad84e89521f50e2f79005571b9d4779b695e44ea21ff99",
    "nodtool-linux-i686": "efaa034f4d32a14856d5150c7eee45876ec38c07f75572cb6b4c33423c5850ce",
    "nodtool-macos-arm64": "524c0b27c0c4289e435df4474d288ea7e63d6a34814cc7c650231688dd1e53b4",
    "nodtool-macos-x86_64": "d1e7ba904c2e557fafbd3bf2d9b75a7901a2bf1568c0fb3a505fca0f30b0a833",
}


class DiscImportError(Exception):
    """A problem the user can act on; printed without a traceback."""


def say(msg):
    sys.stdout.write(msg + "\n")
    sys.stdout.flush()


# --------------------------------------------------------------------------- nodtool


def nodtool_asset(system=None, machine=None):
    """Name of the release asset for this computer."""
    system = (system or platform.system()).lower()
    machine = (machine or platform.machine()).lower()
    arch = {
        "amd64": "x86_64", "x86_64": "x86_64", "x64": "x86_64",
        "arm64": "arm64", "aarch64": "arm64",
        "x86": "x86", "i386": "x86", "i686": "x86",
    }.get(machine)
    if arch is None:
        raise DiscImportError("No nodtool build is known for a '%s' processor. Install nodtool yourself and pass --nodtool." % machine)
    if system == "windows":
        name = "nodtool-windows-%s.exe" % arch
    elif system == "darwin":
        name = "nodtool-macos-%s" % arch
    elif system == "linux":
        name = "nodtool-linux-%s" % {"arm64": "aarch64", "x86": "i686"}.get(arch, arch)
    else:
        raise DiscImportError("No nodtool build is known for %s. Install nodtool yourself and pass --nodtool." % system)
    if name not in NODTOOL_ASSETS:
        raise DiscImportError("No pinned nodtool build for this computer (%s). Install nodtool yourself and pass --nodtool." % name)
    return name


def verify_sha256(data, expected, what):
    got = hashlib.sha256(data).hexdigest()
    if got != expected:
        raise DiscImportError("%s does not match its published SHA-256.\n  expected %s\n  got      %s\nNothing was saved or run." % (what, expected, got))


def download_nodtool(tools_dir, fetch=None):
    asset = nodtool_asset()
    dest = os.path.join(tools_dir, "%s-%s" % (NODTOOL_VERSION, asset))
    if os.path.isfile(dest):
        with open(dest, "rb") as fh:
            verify_sha256(fh.read(), NODTOOL_ASSETS[asset], dest)
        return dest
    url = NODTOOL_URL % (NODTOOL_VERSION, asset)
    say("Downloading nodtool %s from %s" % (NODTOOL_VERSION, url))
    if fetch is None:
        def fetch(u):
            with urllib.request.urlopen(u, timeout=120) as resp:
                return resp.read()
    try:
        data = fetch(url)
    except Exception as exc:  # network errors come in many types
        raise DiscImportError("Could not download nodtool (%s).\nDownload it yourself from https://github.com/encounter/nod/releases and pass --nodtool PATH." % exc)
    verify_sha256(data, NODTOOL_ASSETS[asset], "The nodtool download")
    os.makedirs(tools_dir, exist_ok=True)
    with open(dest, "wb") as fh:
        fh.write(data)
    os.chmod(dest, os.stat(dest).st_mode | stat.S_IXUSR | stat.S_IXGRP | stat.S_IXOTH)
    return dest


def find_nodtool(explicit, tools_dir, allow_download=True):
    """Return the command (a list) that runs nodtool."""
    if explicit:
        if not os.path.isfile(explicit):
            raise DiscImportError("--nodtool: no such file: %s" % explicit)
        return [explicit]
    env = os.environ.get("NODTOOL")
    if env and os.path.isfile(env):
        return [env]
    on_path = shutil.which("nodtool")
    if on_path:
        return [on_path]
    if not allow_download:
        raise DiscImportError("nodtool was not found. Install it from https://github.com/encounter/nod/releases, or run again without --no-download.")
    return [download_nodtool(tools_dir)]


def extract_image(nodtool_cmd, image, dest):
    cmd = list(nodtool_cmd) + ["extract", "-q", "-p", "data", image, dest]
    say("Extracting the game partition (this takes a minute)...")
    result = subprocess.run(cmd, stdout=subprocess.PIPE, stderr=subprocess.STDOUT)
    if result.returncode != 0:
        tail = result.stdout.decode("utf-8", "replace").strip().splitlines()[-8:]
        raise DiscImportError("nodtool could not read the disc image:\n  " + "\n  ".join(tail))


# --------------------------------------------------------------------------- checks


def find_partition_root(folder):
    """Find the folder that holds sys/main.dol, looking a few levels down.

    nodtool and Dolphin lay the result out slightly differently (Dolphin adds a
    DATA folder), so search instead of assuming.
    """
    folder = os.path.abspath(folder)
    base_depth = folder.rstrip(os.sep).count(os.sep)
    for current, dirs, files in os.walk(folder):
        if current.count(os.sep) - base_depth > 3:
            dirs[:] = []
            continue
        if os.path.basename(current).lower() == "sys" and "main.dol" in files:
            root = os.path.dirname(current)
            if os.path.isdir(os.path.join(root, "files")):
                return root
    return None


def sha1_file(path):
    h = hashlib.sha1()
    with open(path, "rb") as fh:
        for block in iter(lambda: fh.read(1 << 20), b""):
            h.update(block)
    return h.hexdigest()


def identify(root):
    """Return (sha1 of main.dol, game id, revision) for an extracted partition."""
    game_id, revision = "unknown", None
    boot = os.path.join(root, "sys", "boot.bin")
    if os.path.isfile(boot):
        with open(boot, "rb") as fh:
            head = fh.read(8)
        if len(head) == 8:
            game_id = head[:6].decode("ascii", "replace")
            revision = head[7]
    return sha1_file(os.path.join(root, "sys", "main.dol")), game_id, revision


def check_supported(root):
    digest, game_id, revision = identify(root)
    info = SUPPORTED.get(digest)
    if info is None or revision not in (None, 0):
        names = ", ".join("%s (%s)" % (v["name"], v["game_id"]) for v in SUPPORTED.values())
        raise DiscImportError(
            "This is not a supported version of the game.\n"
            "  found      game ID %s, revision %s, main.dol SHA-1 %s\n"
            "  supported  %s\n"
            "Other regions and modified discs cannot be used yet." % (game_id, "?" if revision is None else revision, digest, names))
    return digest, game_id, revision, info


def tree_stats(root):
    count = total = 0
    for current, _, files in os.walk(root):
        for name in files:
            if name == MANIFEST:
                continue
            count += 1
            total += os.path.getsize(os.path.join(current, name))
    return count, total


def output_is_safe(out_dir, repo_root):
    """Game data may only be written outside the repo or to an ignored path."""
    out_dir = os.path.abspath(out_dir)
    repo_root = os.path.abspath(repo_root)
    try:
        inside = os.path.commonpath([out_dir, repo_root]) == repo_root
    except ValueError:  # different drives on Windows
        inside = False
    if not inside:
        return True
    rel = os.path.relpath(out_dir, repo_root).replace(os.sep, "/")
    try:
        ignored = subprocess.run(["git", "-C", repo_root, "check-ignore", "-q", rel],
                                 stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL).returncode == 0
    except OSError:
        ignored = False
    return ignored or rel == "build" or rel.startswith("build/")


def read_manifest(out_dir):
    try:
        with open(os.path.join(out_dir, MANIFEST), encoding="utf-8") as fh:
            return json.load(fh)
    except (OSError, ValueError):
        return None


# --------------------------------------------------------------------------- import


def import_disc(source, out_dir=DEFAULT_OUT, nodtool_cmd=None, tools_dir=DEFAULT_TOOLS,
                force=False, allow_download=True, repo_root=REPO_ROOT):
    """Import SOURCE (image file or extracted folder) into OUT_DIR. Returns the manifest."""
    source = os.path.abspath(source)
    out_dir = os.path.abspath(out_dir)
    if not os.path.exists(source):
        raise DiscImportError("No such file or folder: %s" % source)
    if not output_is_safe(out_dir, repo_root):
        raise DiscImportError("%s is inside the repository and is not ignored by git.\nGame data must go under build/ or outside the repository." % out_dir)

    existing = read_manifest(out_dir)
    if existing and not force:
        root = find_partition_root(out_dir)
        recorded = existing.get("main_dol_sha1")
        if root and recorded in SUPPORTED and sha1_file(os.path.join(root, "sys", "main.dol")) == recorded:
            say("Already imported: %s in %s (use --force to import again)." % (existing.get("name"), out_dir))
            return existing
    if os.path.exists(out_dir):
        if os.listdir(out_dir) and not existing:
            raise DiscImportError("%s already exists and was not made by this script. Remove it or choose another --out." % out_dir)
        shutil.rmtree(out_dir)

    partial = out_dir + ".partial"
    if os.path.exists(partial):
        shutil.rmtree(partial)
    os.makedirs(os.path.dirname(out_dir), exist_ok=True)

    try:
        if os.path.isdir(source):
            src_root = find_partition_root(source)
            if src_root is None:
                raise DiscImportError("%s does not look like an extracted disc: no sys/main.dol beside a files folder." % source)
            check_supported(src_root)  # fail before copying 400 MB
            say("Copying the extracted disc...")
            os.makedirs(partial)
            for part in ("sys", "files"):
                shutil.copytree(os.path.join(src_root, part), os.path.join(partial, part))
            tool = "extracted folder"
        else:
            cmd = nodtool_cmd or find_nodtool(None, tools_dir, allow_download)
            extract_image(cmd, source, partial)
            tool = "nodtool " + NODTOOL_VERSION if nodtool_cmd is None else "nodtool"

        root = find_partition_root(partial)
        if root is None:
            raise DiscImportError("Extraction finished but sys/main.dol was not found. Is this a Wii disc image?")
        digest, game_id, revision, info = check_supported(root)
        missing = [p for p in EXPECTED if not os.path.exists(os.path.join(root, *p.split("/")))]
        if missing:
            raise DiscImportError("The disc matched but these expected files are missing:\n  " + "\n  ".join(missing))

        count, total = tree_stats(root)
        manifest = {
            "name": info["name"],
            "game_id": game_id,
            "revision": revision,
            "main_dol_sha1": digest,
            "partition_root": os.path.relpath(root, partial).replace(os.sep, "/"),
            "files": count,
            "bytes": total,
            "source": os.path.basename(source),
            "tool": tool,
            "imported_at": datetime.datetime.now(datetime.timezone.utc).strftime("%Y-%m-%dT%H:%M:%SZ"),
        }
        with open(os.path.join(partial, MANIFEST), "w", encoding="utf-8") as fh:
            json.dump(manifest, fh, indent=2)
            fh.write("\n")
        os.replace(partial, out_dir)
    except BaseException:
        shutil.rmtree(partial, ignore_errors=True)
        raise

    say("Imported %s (%s rev %s): %d files, %.1f MB\n  into %s" % (
        manifest["name"], game_id, revision, count, total / 1e6, out_dir))
    return manifest
