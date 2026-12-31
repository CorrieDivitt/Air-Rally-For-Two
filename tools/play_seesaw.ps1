# SPDX-License-Identifier: GPL-3.0-or-later
# Starts See-Saw (build\seesaw\see-saw.exe).
$root = Split-Path -Parent $PSScriptRoot
$game = Join-Path $root 'build\seesaw\see-saw.exe'
if (-not (Test-Path $game)) {
    throw "Build See-Saw first:`n  cmake -S `"$root`" -B `"$root\build\cmake_seesaw`" -A x64`n  cmake --build `"$root\build\cmake_seesaw`" --config Release --target see-saw`n  New-Item -ItemType Directory -Force `"$root\build\seesaw`"; Copy-Item `"$root\build\cmake_seesaw\Release\see-saw.exe`" `"$root\build\seesaw`" -Force"
}
if (-not (Test-Path (Join-Path $root 'build\import_seesaw\chart.json'))) {
    throw "See-Saw has not been imported from your disc yet. Run:`n  python `"$root\tools\import_seesaw.py`" `"path to your disc image`""
}
& $game @args
