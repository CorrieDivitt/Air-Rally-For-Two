# SPDX-License-Identifier: GPL-3.0-or-later
# Builds the game into build\game. Needs Visual Studio with C++ and CMake.
# -SdlSource: a folder with the SDL 3.4.10 sources; without it CMake downloads them.
param([string]$SdlSource = '')
$ErrorActionPreference = 'Stop'
$root = Split-Path -Parent $PSScriptRoot
$work = Join-Path $root 'build\cmake'
$out = Join-Path $root 'build\game'
$arguments = @('-S', $root, '-B', $work, '-A', 'x64')
if ($SdlSource) { $arguments += "-DSDL_SOURCE=$($SdlSource -replace '\\', '/')" }
cmake @arguments
if ($LASTEXITCODE) { throw 'CMake could not set up the build.' }
cmake --build $work --config Release --target air-rally test_game test_net --parallel
if ($LASTEXITCODE) { throw 'The build failed.' }
New-Item -ItemType Directory -Force $out | Out-Null
Copy-Item (Join-Path $work 'Release\air-rally.exe') $out -Force
Write-Host "Built $out\air-rally.exe"
