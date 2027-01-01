# Launcher core: no window here. Dot-sourced by launcher.ps1 and selftest.ps1. Plain ASCII, Windows PowerShell 5.1.
# Files, hidden names, logs, child processes, reports and the shortcut come from our Treasure Tracker VR launcher (MIT); the child process
# handling there follows ps2-native-recomp (MIT). See NOTICES.md.

$script:AppName = 'Air Rally for two'
$script:AppVersion = '0.9.1'
$script:Web = 'https://github.com/CorrieDivitt/Air-Rally-2P'
$script:LatestUrl = 'https://api.github.com/repos/CorrieDivitt/Air-Rally-2P/releases/latest'
$script:LogFile = ''
$script:ChildSeq = 0
$script:HelperId = -1     # the game listing what is connected, not being played

# ------------------------------------------------------------------ files
function Write-TextAtomic([string]$path, [string]$text) {
    $dir = [IO.Path]::GetDirectoryName($path)
    [void][IO.Directory]::CreateDirectory($dir)
    $tmp = "$path.new"
    [IO.File]::WriteAllText($tmp, $text, (New-Object Text.UTF8Encoding($false)))
    if ([IO.File]::Exists($path)) { [IO.File]::Replace($tmp, $path, [NullString]::Value) } else { [IO.File]::Move($tmp, $path) }
}
function Get-Paths([string]$root) {
    $data = Join-Path $root 'data'
    @{
        Root = $root; Data = $data; Art = Join-Path $data 'art'; Disc = Join-Path $data 'disc'
        Logs = Join-Path $root 'logs'; Reports = Join-Path $root 'reports'
        Exe = Join-Path $root 'Air Rally.exe'; Import = Join-Path $root 'import'; Settings = Join-Path $root 'settings.txt'
        Python = Join-Path $root 'tools\python\python.exe'; Look = Join-Path $root 'tools\look.py'; Setup = Join-Path $root 'tools\setup.py'
    }
}
function Test-Installed($paths) { Test-Path -LiteralPath (Join-Path $paths.Import 'scene.json') }

# ------------------------------------------------------------------ hiding private things
function Protect-Text([string]$text, [string]$root = '') {
    if ([string]::IsNullOrEmpty($text)) { return $text }
    $o = [Text.RegularExpressions.RegexOptions]'IgnoreCase, CultureInvariant'
    $R = [Text.RegularExpressions.Regex]
    foreach ($pair in @(@($root, '<install>'), @($env:USERPROFILE, '~'))) {
        $h = ([string]$pair[0]).TrimEnd('\', '/')
        if ($h.Length -lt 4) { continue }
        $pat = (($h -split '[\\/]') | ForEach-Object { $R::Escape($_) }) -join '[\\/]{1,2}'
        $text = $R::Replace($text, $pat, $pair[1], $o)
    }
    $text = $R::Replace($text, '(?<![\w.~$\\/-])[a-z]:[\\/]{1,2}(?:users|documents and settings)[\\/]{1,2}[^\\/\r\n"''<>|:*?]+', '~', $o)
    $text = $R::Replace($text, 'OneDrive - [^\\/\r\n"''<>|:*?]+', 'OneDrive - <org>', $o)
    $text = $R::Replace($text, '[\w.+-]+@[\w-]+(\.[\w-]+)+', '<e-mail>', $o)
    # any other full path: only its last part stays
    $text = $R::Replace($text, '(?<![\w])[a-z]:[\\/]{1,2}(?:[^\\/\r\n"<>|*?:]+[\\/]{1,2})*([^\\/\r\n"<>|*?:\s,;)]*)', '<path>\$1', $o)
    $text = $R::Replace($text, '(?<![\w\\])\\\\[\w.$-]+\\[^\\\s"''<>|]+', '\\<server>\<share>', $o)
    foreach ($pair in @(@($env:USERNAME, '<user>'), @($env:USERDOMAIN, '<pc>'), @($env:COMPUTERNAME, '<pc>'))) {
        $word = [string]$pair[0]
        if ($word.Length -ge 3) { $text = $R::Replace($text, "(?<!\p{L})" + $R::Escape($word) + "(?!\p{L})", $pair[1], $o) }
    }
    $text
}

# ------------------------------------------------------------------ logs
function Limit-Log([string]$f, [int]$max = 200KB) {   # name.log -> name.1.log -> name.2.log
    try {
        if (-not (Test-Path -LiteralPath $f) -or (Get-Item -LiteralPath $f).Length -le $max) { return }
        $base = $f -replace '\.log$', ''
        if (Test-Path -LiteralPath "$base.2.log") { Remove-Item -LiteralPath "$base.2.log" -Force }
        if (Test-Path -LiteralPath "$base.1.log") { Move-Item -LiteralPath "$base.1.log" -Destination "$base.2.log" -Force }
        Move-Item -LiteralPath $f -Destination "$base.1.log" -Force
    } catch { }
}
function Write-LLog([string]$msg) {
    if (-not $script:LogFile) { return }
    $line = '{0} {1}' -f (Get-Date -Format 'yyyy-MM-dd HH:mm:ss'), (Protect-Text $msg)
    try { Add-Content -LiteralPath $script:LogFile -Value $line -Encoding UTF8 -ErrorAction Stop } catch { }
}

# ------------------------------------------------------------------ settings.txt (the game's own file: "name number" on each line)
# Key, Page (1 left, 2 right), Label, Help, Def, Choices (value, text); no choices = on or off
function Get-SettingDefs {
    $d = { param($key, $page, $label, $help, $def, $choices) [pscustomobject]@{ Key = $key; Page = $page; Label = $label; Help = $help; Def = $def; Choices = $choices } }
    @(
        (& $d 'full_screen' 1 'Full screen' 'Also with F11 in the game' '0' $null)
        (& $d 'voice_mode' 2 'Talk by' 'In the lobby and between matches' '0' @(@('1', 'Holding V'), @('2', 'Just speaking')))
        (& $d 'microphone' 2 'Microphone' '' '0' @(,@('0', 'Windows default')))
        (& $d 'voice_in_matches' 2 'Voice chat during matches' 'If the other player turns it on too' '0' $null)
        (& $d 'voice_volume' 2 'Volume of the other player' '' '100' @(@('0', 'Off'), @('50', '50%'), @('100', '100%'), @('150', '150%'), @('200', '200%')))
        (& $d 'mute_friend' 2 'Mute the other player' 'Their voice and their sound bites. Also F3 in the game' '0' $null)
    )
}
$script:ControlKeys = @(0..7 | ForEach-Object { "key_$_"; "pad_$_" }) + @(1, 2 | ForEach-Object { "device_$_"; "device_$($_)_id"; "device_$($_)_nth" })
function Read-Settings([string]$path) {
    $v = @{}
    if (Test-Path -LiteralPath $path) {
        foreach ($l in [IO.File]::ReadAllLines($path)) { if ($l -match '^(\w+) (-?\d+)\s*$') { $v[$Matches[1]] = $Matches[2] } }
    }
    $v
}
function Get-SettingValue($values, $def) { $s = [string]$values[$def.Key]; if ($s -eq '') { $def.Def } else { $s } }
# Changes only the named lines; every other line stays as the game wrote it.
function Save-Settings([string]$path, [hashtable]$changes) {
    $owned = @(Get-SettingDefs | ForEach-Object { $_.Key }) + $script:ControlKeys
    foreach ($k in $changes.Keys) { if ($owned -cnotcontains $k -or [string]$changes[$k] -notmatch '^-?\d+$') { throw "not a setting of the launcher: $k" } }
    $lines = New-Object 'Collections.Generic.List[string]'
    if (Test-Path -LiteralPath $path) { $lines.AddRange([string[]][IO.File]::ReadAllLines($path)) }
    foreach ($k in $changes.Keys) {
        $found = $false
        for ($i = 0; $i -lt $lines.Count; $i++) { if ($lines[$i].StartsWith("$k ", [StringComparison]::Ordinal)) { $lines[$i] = "$k $($changes[$k])"; $found = $true } }
        if (-not $found) { $lines.Add("$k $($changes[$k])") }
    }
    Write-TextAtomic $path (($lines -join "`n") + "`n")
}

# ------------------------------------------------------------------ controls: the same rules as src\app_controls.cpp
function Get-KeyName([int]$code) {   # SDL scancodes = USB key numbers: the place on a US keyboard
    if ($code -ge 4 -and $code -le 29) { return [string][char](61 + $code) }
    if ($code -ge 30 -and $code -le 39) { return [string](($code - 29) % 10) }
    if ($code -ge 58 -and $code -le 69) { return "F$($code - 57)" }
    if ($code -ge 89 -and $code -le 98) { return "Keypad $(($code - 88) % 10)" }
    $n = @{ 40 = 'Enter'; 42 = 'Backspace'; 43 = 'Tab'; 44 = 'Space'; 45 = '-'; 46 = '='; 47 = '['; 48 = ']'; 49 = '\'; 51 = ';'; 52 = "'"; 53 = '`'; 54 = 'Comma'; 55 = 'Period'; 56 = '/'
        73 = 'Insert'; 74 = 'Home'; 75 = 'Page Up'; 76 = 'Delete'; 77 = 'End'; 78 = 'Page Down'; 79 = 'Right'; 80 = 'Left'; 81 = 'Down'; 82 = 'Up'; 88 = 'Keypad Enter'; 99 = 'Keypad .'
        224 = 'Left Ctrl'; 225 = 'Left Shift'; 226 = 'Left Alt'; 228 = 'Right Ctrl'; 229 = 'Right Shift'; 230 = 'Right Alt' }[$code]
    if ($n) { $n } else { "Key $code" }
}
function Get-ButtonName([int]$b) {   # Xbox names, or the place
    $n = @{ 0 = 'Bottom button'; 1 = 'Right button'; 2 = 'Left button'; 3 = 'Top button'; 7 = 'Left stick'; 8 = 'Right stick'; 9 = 'Left shoulder'; 10 = 'Right shoulder'
        11 = 'D-pad up'; 12 = 'D-pad down'; 13 = 'D-pad left'; 14 = 'D-pad right'; 100 = 'Left trigger'; 101 = 'Right trigger' }[$b]
    if ($n) { $n } else { "Button $b" }
}
# Keys and Pads: 8 numbers each, player * 4 + shot * 2 + slot. Nothing chosen: a key is 0, a button is -1.
function Get-NormalControls { @{ Keys = @(29, 44, 27, 0, 54, 89, 55, 90); Pads = @(0, 2, 1, 3, 0, 2, 1, 3); Devices = @(@{ Kind = 0; Id = 0; Nth = 0 }, @{ Kind = 0; Id = 0; Nth = 0 }) } }
function Get-Controls($values) {
    $c = Get-NormalControls
    foreach ($i in 0..7) {
        if ("$($values["key_$i"])" -ne '') { $c.Keys[$i] = [int]$values["key_$i"] }
        if ("$($values["pad_$i"])" -ne '') { $c.Pads[$i] = [int]$values["pad_$i"] }
    }
    foreach ($w in 0, 1) { $c.Devices[$w] = @{ Kind = [int]"0$($values["device_$($w + 1)"])"; Id = [int]"0$($values["device_$($w + 1)_id"])"; Nth = [int]"0$($values["device_$($w + 1)_nth"])" } }
    $c
}
function Save-Controls([string]$path, $c) {
    $new = @{}
    foreach ($i in 0..7) { $new["key_$i"] = $c.Keys[$i]; $new["pad_$i"] = $c.Pads[$i] }
    foreach ($w in 0, 1) { $d = $c.Devices[$w]; $new["device_$($w + 1)"] = $d.Kind; $new["device_$($w + 1)_id"] = $d.Id; $new["device_$($w + 1)_nth"] = $d.Nth }
    Save-Settings $path $new
}
# Gives one place a key or button. Whatever had it before gets the old one instead. Returns what to tell the player.
function Set-Control($c, [string]$kind, [int]$at, [int]$value) {
    $list = $c[$kind]; $none = $(if ($kind -eq 'Keys') { 0 } else { -1 })
    $before = -1
    foreach ($i in 0..7) { if ($i -ne $at -and $list[$i] -eq $value -and ($kind -eq 'Keys' -or [Math]::Floor($i / 4) -eq [Math]::Floor($at / 4))) { $before = $i } }   # each gamepad has its own set, the keyboard is shared
    if ($before -ge 0 -and $list[$at] -eq $none -and $before % 2 -eq 0) { return 'That one is in use, and would leave a shot without a button.' }
    if ($before -ge 0) { $list[$before] = $list[$at] }
    $list[$at] = $value
    if ($before -ge 0) { 'Swapped: it was in use for something else.' } else { '' }
}
function Reset-Player($c, [int]$who) {   # the keys and buttons only; the keys of somebody with a gamepad are not on the page and stay
    $n = Get-NormalControls
    $at = 4 * $who; $other = 4 * (1 - $who)
    $mine = @($n.Keys[$at..($at + 3)] | Where-Object { $_ })
    foreach ($i in 0..3) { $c.Pads[$at + $i] = $n.Pads[$at + $i] }
    if ($c.Devices[$who].Kind -eq 2) { return }
    foreach ($i in 0..3) {
        $c.Keys[$at + $i] = $n.Keys[$at + $i]
        if ($mine -contains $c.Keys[$other + $i]) { $c.Keys[$other + $i] = 0 }   # a key belongs to one player
    }
    foreach ($i in $other, ($other + 2)) {   # the other player must not be left without a key
        if (-not $c.Keys[$i]) { $c.Keys[$i] = $c.Keys[$i + 1]; $c.Keys[$i + 1] = 0; if (-not $c.Keys[$i]) { $c.Keys[$i] = $n.Keys[$i] } }
    }
}
# Windows' number of the place on the keyboard -> the game's (0: no use for it)
$script:ScanCodes = @{}
$n = 0; foreach ($k in 41, 30, 31, 32, 33, 34, 35, 36, 37, 38, 39, 45, 46, 42, 43, 20, 26, 8, 21, 23, 28, 24, 12, 18, 19, 47, 48, 40, 224, 4, 22, 7, 9, 10, 11, 13, 14, 15, 51, 52, 53, 225, 49, 29, 27, 6, 25, 5, 17, 16, 54, 55, 56, 229, 85, 226, 44, 57, 58, 59, 60, 61, 62, 63, 64, 65, 66, 67, 83, 71, 95, 96, 97, 86, 92, 93, 94, 87, 89, 90, 91, 98, 99) { $n++; $script:ScanCodes[$n] = $k }
$script:ScanCodes[0x56] = 100; $script:ScanCodes[0x57] = 68; $script:ScanCodes[0x58] = 69
$script:ScanCodesExtended = @{ 0x1C = 88; 0x1D = 228; 0x35 = 84; 0x38 = 230; 0x47 = 74; 0x48 = 82; 0x49 = 75; 0x4B = 80; 0x4D = 79; 0x4F = 77; 0x50 = 81; 0x51 = 78; 0x52 = 73; 0x53 = 76; 0x5B = 227; 0x5C = 231 }
function ConvertTo-GameKey([int]$scan, [bool]$extended) { [int]$(if ($extended) { $script:ScanCodesExtended[$scan] } else { $script:ScanCodes[$scan] }) }

# ------------------------------------------------------------------ what is connected: lines of the game's --devices
function New-DeviceList { @{ Mics = @(); Pads = @(); NewMics = @(); NewPads = @(); Known = $false } }
function Read-DeviceLine($list, [string]$line) {   # returns 'list' when a new list is complete, a button as @{...}, else nothing
    $f = $line -split "`t"
    switch ($f[0]) {
        'LIST' { $list.NewMics = @(); $list.NewPads = @() }
        'MIC' { if ($f.Count -ge 3) { $list.NewMics += @{ Id = [int]$f[1]; Name = $f[2] } } }
        'PAD' {
            if ($f.Count -ge 5) {
                $names = @{}; foreach ($p in $f[4] -split ';') { if ($p -match '^(\d+)=(.+)$') { $names[[int]$Matches[1]] = $Matches[2].Substring(0, 1) + $Matches[2].Substring(1).ToLowerInvariant() } }
                foreach ($k in @($names.Keys)) { if ($names[$k].Length -le 2) { $names[$k] = $names[$k].ToUpperInvariant() } }
                $list.NewPads += @{ Id = [int]$f[1]; Nth = [int]$f[2]; Name = $f[3]; Buttons = $names }
            }
        }
        'END' {
            foreach ($p in $list.NewPads) { $same = @($list.NewPads | Where-Object { $_.Name -eq $p.Name }); if ($same.Count -gt 1) { $p.Shown = "$($p.Name) $([array]::IndexOf($same, $p) + 1)" } else { $p.Shown = $p.Name } }
            $list.Mics = $list.NewMics; $list.Pads = $list.NewPads; $list.Known = $true
            return 'list'
        }
        'BUTTON' { if ($f.Count -ge 4) { return @{ Id = [int]$f[1]; Nth = [int]$f[2]; Button = [int]$f[3] } } }
    }
}

# ------------------------------------------------------------------ child processes
function Format-Arg([string]$a) {   # quoting as the C runtime splits it
    if ($a -ne '' -and $a -notmatch '[\s"]') { return $a }
    $a = $a -replace '(\\*)"', '$1$1\"'
    $a = $a -replace '(\\+)$', '$1$1'
    '"' + $a + '"'
}
function Start-Child([string]$exe, [string[]]$arguments, [hashtable]$environment = @{}) {
    $psi = New-Object Diagnostics.ProcessStartInfo
    $psi.FileName = $exe
    $psi.Arguments = (@($arguments | ForEach-Object { Format-Arg $_ }) -join ' ')
    $psi.UseShellExecute = $false; $psi.CreateNoWindow = $true
    $psi.RedirectStandardOutput = $true; $psi.RedirectStandardError = $true
    $psi.StandardOutputEncoding = [Text.Encoding]::UTF8; $psi.StandardErrorEncoding = [Text.Encoding]::UTF8
    foreach ($k in $environment.Keys) { $psi.EnvironmentVariables[$k] = [string]$environment[$k] }
    $proc = New-Object Diagnostics.Process
    $proc.StartInfo = $psi
    $script:ChildSeq++
    $id = "archild$($script:ChildSeq)"
    [void](Register-ObjectEvent -InputObject $proc -EventName OutputDataReceived -SourceIdentifier "$id.out")
    [void](Register-ObjectEvent -InputObject $proc -EventName ErrorDataReceived -SourceIdentifier "$id.err")
    [void]$proc.Start()
    $proc.BeginOutputReadLine(); $proc.BeginErrorReadLine()
    @{ Process = $proc; Id = $id }
}
function Read-ChildOutput($ch) {
    $lines = New-Object 'Collections.Generic.List[string]'
    $events = @(Get-Event -ErrorAction SilentlyContinue | Where-Object { $_.SourceIdentifier -like "$($ch.Id).*" } | Sort-Object EventIdentifier)
    foreach ($e in $events) {
        $data = $e.SourceEventArgs.Data
        Remove-Event -EventIdentifier $e.EventIdentifier -ErrorAction SilentlyContinue
        if ($null -ne $data) { $lines.Add($data) }
    }
    ,$lines
}
function Receive-Child($ch) {
    $lines = Read-ChildOutput $ch
    $code = $null
    if ($ch.Process.HasExited) {
        $ch.Process.WaitForExit()   # flushes the redirected output
        Start-Sleep -Milliseconds 100
        $lines.AddRange((Read-ChildOutput $ch))
        $code = $ch.Process.ExitCode
    }
    @{ Code = $code; Lines = $lines }
}
function Stop-Child($ch) {   # kills the whole process tree
    if ($null -eq $ch) { return }
    try { if (-not $ch.Process.HasExited) { & "$env:SystemRoot\System32\taskkill.exe" /PID $ch.Process.Id /T /F 2>&1 | Out-Null } } catch { }
    foreach ($sub in @(Get-EventSubscriber -ErrorAction SilentlyContinue | Where-Object { $_.SourceIdentifier -like "$($ch.Id).*" })) { Unregister-Event -SubscriptionId $sub.SubscriptionId -ErrorAction SilentlyContinue }
    foreach ($e in @(Get-Event -ErrorAction SilentlyContinue | Where-Object { $_.SourceIdentifier -like "$($ch.Id).*" })) { Remove-Event -EventIdentifier $e.EventIdentifier -ErrorAction SilentlyContinue }
}

# ------------------------------------------------------------------ what tools\look.py and tools\setup.py print
function ConvertFrom-EngineLine([string]$line) {
    if ($line -match '^PROGRESS (\d{1,3}) (.*)$') { return @{ Type = 'progress'; Value = [Math]::Min(100, [int]$Matches[1]); Text = $Matches[2] } }
    if ($line -match '^STEP (\d+) (.*)$') { return @{ Type = 'step'; N = [int]$Matches[1]; Text = $Matches[2].TrimEnd('.') } }
    if ($line -match '^ERROR (.*)$') { return @{ Type = 'error'; Text = $Matches[1] } }
    if ($line -match '^FOUND (.*)$') { return @{ Type = 'found'; Text = $Matches[1] } }
    if ($line -eq 'ART') { return @{ Type = 'art'; Text = '' } }
    @{ Type = 'log'; Text = $line }
}

# ------------------------------------------------------------------ the game
function Get-GameProcess($paths) {   # this folder's game, not another copy
    @(Get-Process -Name 'Air Rally' -ErrorAction SilentlyContinue | Where-Object { try { $_.Id -ne $script:HelperId -and $_.Path -eq $paths.Exe } catch { $false } })[0]
}
function Start-Game($paths, [string]$page = '') {
    $psi = New-Object Diagnostics.ProcessStartInfo
    $psi.FileName = $paths.Exe; $psi.WorkingDirectory = $paths.Root; $psi.UseShellExecute = $false
    if ($page) { $psi.Arguments = "--open $page" }
    [Diagnostics.Process]::Start($psi)
}

# ------------------------------------------------------------------ warnings before an install
function Get-DriveFacts([string]$path) {
    try {
        $d = New-Object IO.DriveInfo ([IO.Path]::GetPathRoot($path))
        @{ Format = $d.DriveFormat; FreeGB = $d.AvailableFreeSpace / 1GB }
    } catch { @{ Format = ''; FreeGB = -1 } }
}
function Get-InstallWarnings([string]$root, $facts = $null) {
    if (-not $facts) { $facts = Get-DriveFacts $root }
    $w = @()
    if ($root -match '\\OneDrive( - [^\\]+)?(\\|$)') { $w += 'This folder is inside OneDrive, which can lock files while they are written. A folder such as C:\Games is safer.' }
    if ($facts.FreeGB -ge 0 -and $facts.FreeGB -lt 1.5) { $w += ('Not much free space: 1.5 GB is needed for a moment and this drive has {0:N1} GB.' -f $facts.FreeGB) }
    $w
}

# ------------------------------------------------------------------ report
function Read-Capped([string]$path, [int]$max = 1MB) {
    $fs = [IO.File]::Open($path, 'Open', 'Read', 'ReadWrite')
    try {
        $take = { param($from, $n) $b = New-Object byte[] $n; [void]$fs.Seek($from, 'Begin'); $got = $fs.Read($b, 0, $n); [Text.Encoding]::UTF8.GetString($b, 0, $got) }
        if ($fs.Length -le $max) { return (& $take 0 ([int]$fs.Length)) }
        $half = [int]($max / 2)
        (& $take 0 $half) + "`r`n[... the middle of this file was left out ...]`r`n" + (& $take ($fs.Length - $half) $half)
    } finally { $fs.Dispose() }
}
function Hide-Addresses([string]$text) {   # internet addresses, and game codes, which contain one
    $text = [regex]::Replace($text, '(?<![\d.])\d{1,3}(?:\.\d{1,3}){3}(?![\d.])', '<address>')
    [regex]::Replace($text, '\b[0-9A-Z]{4}-[0-9A-Z]{4}-[0-9A-Z]{4}\b', '<code>')
}
function Get-SystemText($paths) {
    $t = @()
    try { $os = Get-CimInstance Win32_OperatingSystem -OperationTimeoutSec 5; $t += "Windows: $($os.Caption) $($os.Version)"; $t += 'Memory: {0:N0} GB' -f ($os.TotalVisibleMemorySize / 1MB) } catch { }
    try { foreach ($g in Get-CimInstance Win32_VideoController -OperationTimeoutSec 5) { $t += "Graphics: $($g.Name), driver $($g.DriverVersion)" } } catch { }
    try { foreach ($g in Get-CimInstance Win32_SoundDevice -OperationTimeoutSec 5) { $t += "Sound: $($g.Name)" } } catch { }
    $t += "Installed: $(Test-Installed $paths)"
    $t -join "`r`n"
}
# A zip of a few named text files, with names, paths and addresses hidden. Never anything from the disc.
function New-Report($paths, [string]$appLine) {
    Add-Type -AssemblyName System.IO.Compression
    [void][IO.Directory]::CreateDirectory($paths.Reports)
    $zip = Join-Path $paths.Reports ('report_{0}.zip' -f (Get-Date -Format 'yyyyMMdd_HHmmss_fff'))
    $files = @(Get-ChildItem -LiteralPath $paths.Logs -File -ErrorAction SilentlyContinue | Where-Object { $_.Name -match '\.(log|txt)$' } | Sort-Object LastWriteTime | Select-Object -Last 8 | ForEach-Object { $_.FullName })
    $files += @('setup-log.txt', 'network-log.txt', 'settings.txt' | ForEach-Object { Join-Path $paths.Root $_ } | Where-Object { Test-Path -LiteralPath $_ })
    $stream = [IO.File]::Open($zip, 'CreateNew')
    try {
        $za = New-Object IO.Compression.ZipArchive($stream, [IO.Compression.ZipArchiveMode]::Create)
        try {
            $add = { param($name, $text)
                $w = New-Object IO.StreamWriter($za.CreateEntry($name).Open(), (New-Object Text.UTF8Encoding($false)))
                try { $w.Write((Hide-Addresses (Protect-Text $text $paths.Root))) } finally { $w.Dispose() } }
            & $add 'system.txt' ($appLine + "`r`n" + (Get-SystemText $paths))
            foreach ($f in $files) { $n = [IO.Path]::GetFileName($f); try { & $add $n (Read-Capped $f) } catch { & $add "$n.unreadable.txt" $_.Exception.Message } }
        } finally { $za.Dispose() }
    } finally { $stream.Dispose() }
    $zip
}

# The address of a new issue with the details filled in. The player reads it, adds the zip and sends it, or not.
# Windows does not open much longer addresses than 2000 characters, so only the last errors that fit go along.
function Get-IssueUrl($paths, [string]$appLine, [string]$zipName) {
    $hide = { param($t) Hide-Addresses (Protect-Text $t $paths.Root) }
    $system = @((Get-SystemText $paths) -split "`r`n" | Where-Object { $_ -notlike 'Sound:*' }) -join "`n"
    $head = "**What happened?**`n(Please describe it here: what did you do, and what did you see or hear?)`n`n" +
        "**Report file**`nPlease drag ``$zipName`` from the folder that just opened into this box.`n`n" +
        "**Details**`n" + (& $hide "$appLine`n$system")
    $make = { param($body) "$script:Web/issues/new?title=$([Uri]::EscapeDataString('Problem: '))&body=$([Uri]::EscapeDataString($body))" }
    $errors = @()
    foreach ($f in 'launcher.log', '..\setup-log.txt', '..\network-log.txt') {
        $f = Join-Path $paths.Logs $f
        if (Test-Path -LiteralPath $f) { $errors += @((Read-Capped $f 64KB) -split '\r?\n' | Where-Object { $_ -cmatch 'ERROR|FATAL|ended with code (?!0\b)|exit code (?!0\b)|LOST|DIFFERENT' } | Select-Object -Last 4) }
    }
    $url = & $make $head
    $tail = ''
    for ($i = $errors.Count - 1; $i -ge 0; $i--) {
        $line = (& $hide $errors[$i]) -replace '`', "'"
        if ($line.Length -gt 300) { $line = $line.Substring(0, 300) }
        $longer = "$line`n$tail"
        $try = & $make "$head`n`n**Last errors**`n``````$("`n")$longer``````"
        if ($try.Length -gt 1950) { break }
        $tail = $longer; $url = $try
    }
    $url
}

# ------------------------------------------------------------------ is there a newer version?
# Asks GitHub for the latest release, once per start and in the background. Nothing about the player is sent. No answer: nothing is said.
function Start-VersionCheck {
    Add-Type -AssemblyName System.Net.Http
    [Net.ServicePointManager]::SecurityProtocol = [Net.ServicePointManager]::SecurityProtocol -bor [Net.SecurityProtocolType]::Tls12
    $http = New-Object Net.Http.HttpClient
    $http.Timeout = [TimeSpan]::FromSeconds(10)
    $http.MaxResponseContentBufferSize = 1MB
    [void]$http.DefaultRequestHeaders.UserAgent.TryParseAdd('Air-Rally-launcher')
    @{ Http = $http; Task = $http.GetStringAsync($script:LatestUrl) }
}
# $null while waiting; otherwise Ok (GitHub answered) and New (the newer version, or '')
function Receive-VersionCheck($check) {
    if (-not $check.Task.IsCompleted) { return $null }
    try {
        if ($check.Task.Status -ne 'RanToCompletion') { return @{ Ok = $false; New = '' } }
        $tag = [string](ConvertFrom-Json $check.Task.Result).tag_name
        if ($tag -notmatch '^v?(\d{1,4}(\.\d{1,4}){1,3})$') { return @{ Ok = $false; New = '' } }
        $new = $Matches[1]
        @{ Ok = $true; New = $(if ([Version]$new -gt [Version]$script:AppVersion) { $new } else { '' }) }
    } catch { @{ Ok = $false; New = '' } }
    finally { $check.Http.Dispose() }
}

# ------------------------------------------------------------------ remove
# Only what the installation made. The player's own voices and settings stay unless asked for.
function Get-UninstallList($paths, [bool]$own) {
    $names = @('import', 'import.disc', 'import.partial', 'data', 'reports', 'setup-log.txt', 'network-log.txt')
    if ($own) { $names += 'settings.txt', 'voices' }
    @($names | ForEach-Object { Join-Path $paths.Root $_ } | Where-Object { Test-Path -LiteralPath $_ })
}
function Invoke-Uninstall($paths, [bool]$own) {
    if ([IO.Path]::GetPathRoot($paths.Root).TrimEnd('\') -eq $paths.Root.TrimEnd('\')) { throw 'The launcher will not delete from the top of a drive.' }
    $failed = @()
    foreach ($p in (Get-UninstallList $paths $own)) { try { Remove-Tree $p } catch { $failed += $p } }
    $failed
}
function Remove-Tree([string]$path) {   # a link or junction is removed itself, never what it points to
    $item = Get-Item -LiteralPath $path -Force -ErrorAction SilentlyContinue
    if (-not $item) { return }
    if ($item.PSIsContainer) {
        if (-not ($item.Attributes -band [IO.FileAttributes]::ReparsePoint)) {
            foreach ($c in @(Get-ChildItem -LiteralPath $path -Force)) { Remove-Tree $c.FullName }
        }
        [IO.Directory]::Delete($path, $false)
    } else {
        [IO.File]::SetAttributes($path, 'Normal')
        [IO.File]::Delete($path)
    }
}
function New-DesktopShortcut([string]$root, [string]$name, [string]$desktop) {
    $start = @(Get-ChildItem -LiteralPath $root -File -Filter 'Start *.cmd')[0]
    if (-not $start) { throw 'The start file is not in the game folder.' }
    $path = Join-Path $desktop "$name.lnk"
    $lnk = (New-Object -ComObject WScript.Shell).CreateShortcut($path)
    $lnk.TargetPath = $start.FullName
    $lnk.WorkingDirectory = $root
    $lnk.IconLocation = (Join-Path $PSScriptRoot 'icon.ico') + ',0'
    $lnk.Save()
    $path
}
