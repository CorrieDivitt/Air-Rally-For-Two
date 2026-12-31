# SPDX-License-Identifier: GPL-3.0-or-later
# Starts the game.
$root = Split-Path -Parent $PSScriptRoot
$game = Join-Path $root 'build\game\air-rally.exe'
if (-not (Test-Path $game)) { throw 'Build the game first: tools\build_game.ps1' }
if (-not (Test-Path (Join-Path $root 'build\import\scene.json'))) { throw 'Import your disc first: python tools\import_disc.py "path to your disc image"' }
& $game @args
