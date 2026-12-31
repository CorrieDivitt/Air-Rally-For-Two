# SPDX-License-Identifier: GPL-3.0-or-later
# Starts a trial copy in build\trial (or build\<Copy>), which keeps its own settings and network log apart from build\game.
[CmdletBinding(PositionalBinding = $false)]
param([string]$Copy = 'trial', [Parameter(ValueFromRemainingArguments = $true)][string[]]$Rest)
$root = Split-Path -Parent $PSScriptRoot
$game = Join-Path $root "build\$Copy\air-rally.exe"
if (-not (Test-Path $game)) { throw "Build the copy first (see README.md): $game" }
if (-not (Test-Path (Join-Path $root 'build\import\scene.json'))) { throw 'Import your disc first: python tools\import_disc.py "path to your disc image"' }
& $game @Rest
