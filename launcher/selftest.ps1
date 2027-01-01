# Tests of the launcher without showing a window or starting the game. Everything is written below -Work.
# powershell -NoProfile -STA -ExecutionPolicy Bypass -File launcher\selftest.ps1 -Release "build\release\Air Rally" [-Disc <your disc image>]
# With -Disc: the whole way from the disc image to the installed game (about a minute).
param([Parameter(Mandatory = $true)][string]$Release, [string]$Disc = '', [string]$Work = (Join-Path $env:TEMP "air_rally_launcher_test_$PID"))
$ErrorActionPreference = 'Stop'
$script:Fails = 0; $script:Count = 0
function Check([string]$name, $ok) { $script:Count++; if ($ok) { Write-Host "  ok    $name" } else { $script:Fails++; Write-Host "  FAIL  $name" } }
$root = Join-Path $Work "Air Rally & it's (a) test"      # a folder name that breaks careless quoting
[void][IO.Directory]::CreateDirectory($root)
$root = [IO.Path]::GetFullPath($root)      # a long user name makes TEMP a short path (NAME~1); the launcher uses the full one
Copy-Item -Path (Join-Path $Release '*') -Destination $root -Recurse
foreach ($f in 'launcher.ps1', 'core.ps1', 'window.xaml') { Copy-Item -LiteralPath (Join-Path $PSScriptRoot $f) -Destination (Join-Path $root 'launcher') -Force }
try {
    . (Join-Path $root 'launcher\launcher.ps1') -InstallRoot $root -Library
    $ErrorActionPreference = 'Stop'
    function Wait-Job2([int]$seconds) {
        $clock = [Diagnostics.Stopwatch]::StartNew()
        while ($script:S.Child -and $clock.Elapsed.TotalSeconds -lt $seconds) { Update-Job; Start-Sleep -Milliseconds 50 }
        if ($script:S.Child) { Stop-Work; throw "still busy after $seconds s" }
        $clock.Elapsed.TotalSeconds
    }

    $script:Opened = @()
    function Open-Page([string]$url) { $script:Opened += $url }
    function Open-Folder([string]$path, [switch]$Select) { $script:Opened += "folder $path" }
    function New-DesktopShortcut([string]$r, [string]$n, [string]$d) { $script:Opened += "shortcut $n"; 'made' }

    Write-Host 'Help and new versions'
    $rows = @($U.HelpRight.Children | ForEach-Object { $_.Child.Children } | Where-Object { $_ -is [Windows.Controls.Button] })
    $press = { param($n) $b = @($rows | Where-Object { [Windows.Automation.AutomationProperties]::GetName($_) -like "*: $n" })[0]; $b.RaiseEvent((New-Object Windows.RoutedEventArgs([Windows.Controls.Primitives.ButtonBase]::ClickEvent))) }
    Check 'every row has a button' ($rows.Count -eq 6)
    & $press 'Game folder'; & $press 'Source code'; & $press 'Desktop shortcut'; Close-Sheet
    Check 'folder, source code and shortcut' (($script:Opened -join '|') -eq "folder $root|$script:Web|shortcut $script:AppName")
    & $press 'Your own voices'; $none = $U.SheetTitle.Text; Close-Sheet
    [void][IO.Directory]::CreateDirectory((Join-Path $root 'voices')); & $press 'Your own voices'
    Check 'own voices, with and without recordings' ($none -eq 'No recordings yet' -and $script:Opened[-1] -eq "folder $(Join-Path $root 'voices')")
    [IO.Directory]::Delete((Join-Path $root 'voices'))
    & $press 'Remove the game'; $ask = $U.SheetTitle.Text; Close-Sheet
    Check 'removing asks first' ($ask -eq 'Remove the game?')
    $web = New-Object Net.HttpListener; $web.Prefixes.Add('http://localhost:47890/'); $web.Start()
    $script:LatestUrl = 'http://localhost:47890/'
    $answer = { param($code, $text, $asked)
        $script:S.Newer = ''; Show-When $U.BtnNewer $false; Close-Sheet; $U.SheetTitle.Text = ''
        if ($asked) { & $press 'New version' } else { Start-AskingVersion }
        $c = $web.GetContext(); $c.Response.StatusCode = $code
        $b = [Text.Encoding]::UTF8.GetBytes($text); $c.Response.OutputStream.Write($b, 0, $b.Length); $c.Response.Close()
        for ($i = 0; $i -lt 100 -and $script:S.Version; $i++) { Start-Sleep -Milliseconds 30; Update-Version }
        "$($U.BtnNewer.Visibility) $($U.SheetTitle.Text)" }
    try {
        Check 'a newer version shows its button' ((& $answer 200 '{"tag_name":"v99.1"}' $false) -eq 'Visible ' -and $U.BtnNewer.Content -eq 'Get version 99.1')
        Check 'the same or an older one does not' ((& $answer 200 "{`"tag_name`":`"v$script:AppVersion`"}" $false) -eq 'Collapsed ' -and (& $answer 200 '{"tag_name":"0.1"}' $false) -eq 'Collapsed ')
        Check 'no release, or nonsense: nothing is said' ((& $answer 404 '{}' $false) -eq 'Collapsed ' -and (& $answer 200 '{"tag_name":"9.9; calc"}' $false) -eq 'Collapsed ' -and (& $answer 200 'x' $false) -eq 'Collapsed ')
        Check 'asked for: always an answer' ((& $answer 200 "{`"tag_name`":`"v$script:AppVersion`"}" $true) -eq 'Collapsed You have the newest version' -and (& $answer 404 '{}' $true) -eq 'Collapsed Could not check' -and (& $answer 200 '{"tag_name":"v99.1"}' $true) -eq 'Visible Version 99.1 is out')
    } finally { $web.Close(); Close-Sheet }

    Write-Host 'Settings and controls'
    $f = $script:P.Settings
    [IO.File]::WriteAllText($f, "delay_ms -35`npicture_late_ms 0`nvoice_volume 50`nkey_0 20`npad_1 101`ndevice_2 2`n")
    Update-Settings
    Check 'reads what the game wrote' ($script:S.SettingUi['voice_volume'].SelectedItem.Content -eq '50%' -and $U.TimingText.Text -match 'sound -35 ms, picture 0 ms')
    Set-Setting 'mute_friend' '1'; Set-Setting 'voice_volume' '150'
    $t = [IO.File]::ReadAllText($f)
    Check 'changes its own lines only' ($t -eq "delay_ms -35`npicture_late_ms 0`nvoice_volume 150`nkey_0 20`npad_1 101`ndevice_2 2`nmute_friend 1`n")
    Check 'refuses a line that is not its own' $(try { Save-Settings $f @{ delay_ms = '4' }; $false } catch { $true })
    Reset-Settings
    Check 'default settings keep the calibration' ((Read-Settings $f).delay_ms -eq '-35' -and (Read-Settings $f).mute_friend -eq '0')
    $v = { $x = Read-Settings $f; "$($x.voice_mode) $($x.voice_in_matches)" }
    $script:S.Talk = '1'; Set-VoiceChat $true; $a = & $v; Set-Setting 'voice_mode' '2'; Set-Setting 'voice_in_matches' '1'; Set-VoiceChat $false; $b = & $v
    Check 'voice chat off closes the microphone everywhere' ($a -eq '1 0' -and $b -eq '0 0' -and -not $script:S.SettingUi['voice_mode'].IsEnabled)
    Set-VoiceChat $true
    Check 'and on keeps the way of talking' ((& $v) -eq '2 0' -and $script:S.VoiceSwitch.IsChecked)

    $c = Get-Controls (Read-Settings $f)
    Check 'reads the controls' ("$($c.Keys)|$($c.Pads)|$($c.Devices[1].Kind)" -eq '20 44 27 0 54 89 55 90|0 101 1 3 0 2 1 3|2')
    foreach ($l in 'LIST', "MIC`t77`tDesk microphone", "PAD`t5`t0`tXbox Controller`t0=A;1=B;9=LB;11=D-PAD UP;101=RT;", "PAD`t5`t1`tXbox Controller`t0=A;1=B;", 'END') { $what = Read-DeviceLine $script:S.Devices $l }
    Check 'reads what is connected' ($what -eq 'list' -and $script:S.Devices.Pads[1].Shown -eq 'Xbox Controller 2' -and $script:S.Devices.Pads[0].Buttons[11] -eq 'D-pad up' -and $script:S.Devices.Pads[0].Buttons[101] -eq 'RT')
    Update-Settings
    $m = $script:S.SettingUi['microphone']; $m.SelectedItem = @($m.Items | Where-Object { $_.Content -eq 'Desk microphone' })[0]; Update-Settings
    Check 'chooses a microphone' ((Read-Settings $f).microphone -eq '77' -and $m.SelectedItem.Content -eq 'Desk microphone')
    Select-Tab 'controls'
    Set-Device 0 @{ Kind = 2; Id = 5; Nth = 1 }
    Check 'gives a player a gamepad, the other cannot take it' ((Read-Settings $f).device_1_nth -eq '1' -and @((New-DeviceDrop (Get-Controls (Read-Settings $f)) 1 $true).Items | Where-Object { $_.Content -eq 'Xbox Controller 2' }).Count -eq 0)
    $key = { param($n) [int](Read-Settings $f)["key_$n"] }
    Start-Asking 'Keys' 0; Receive-Key (ConvertTo-GameKey 0x1E $false)
    Check 'sets a key by its place' ((& $key 0) -eq 4 -and -not $script:S.Asking)
    Start-Asking 'Keys' 0; Receive-Key (ConvertTo-GameKey 0x33 $false)
    Check 'swaps with the other player' ((& $key 0) -eq 54 -and (& $key 4) -eq 4)
    Start-Asking 'Keys' 3; Receive-Key 54
    Check 'no shot loses its only key' ((& $key 0) -eq 54 -and (& $key 3) -eq 0 -and $script:S.ControlNote[0] -match 'in use')
    Start-Asking 'Keys' 0; Receive-Key 58; $still = [bool]$script:S.Asking; Receive-Key 41
    Check 'F1 is refused, Esc cancels' ($still -and -not $script:S.Asking -and (& $key 0) -eq 54)
    Start-Asking 'Pads' 4; Receive-Button 101
    Check 'sets a gamepad button' ((Read-Settings $f).pad_4 -eq '101' -and (Read-Settings $f).pad_1 -eq '101')
    Start-Asking 'Keys' 1; Clear-Control
    Check 'leaves a second key empty' ((& $key 1) -eq 0)
    Set-Device 1 @{ Kind = 0; Id = 0; Nth = 0 }
    $rows = { param($p) @($p.Children | Where-Object { $_ -is [Windows.Controls.Border] }).Count }
    Check 'no keyboard rows for a player with a gamepad' ((& $rows $U.ControlsLeft) -eq 3 -and (& $rows $U.ControlsRight) -eq 5)
    Reset-ControlsOf 0
    Check 'default controls keep the gamepad, and leave the hidden keys alone' ((Read-Settings $f).device_1_nth -eq '1' -and (Read-Settings $f).pad_1 -eq '2' -and (& $key 0) -eq 54)
    Set-Device 0 @{ Kind = 1; Id = 0; Nth = 0 }
    Reset-ControlsOf 0; Reset-ControlsOf 1
    $c = Get-Controls (Read-Settings $f); $n = Get-NormalControls
    Check 'default controls' ("$($c.Keys)|$($c.Pads)|$($c.Devices[0].Kind)" -eq "$($n.Keys)|$($n.Pads)|1")
    Start-Helper
    $clock = [Diagnostics.Stopwatch]::StartNew(); $script:S.Devices.Known = $false
    while (-not $script:S.Devices.Known -and $clock.Elapsed.TotalSeconds -lt 20) { foreach ($l in (Receive-Child $script:S.Helper).Lines) { [void](Read-DeviceLine $script:S.Devices $l) }; Start-Sleep -Milliseconds 50 }
    Check 'the game lists what is connected, and does not count as running' ($script:S.Devices.Known -and -not (Get-GameProcess $script:P))
    $id = $script:HelperId; Stop-Helper
    Check 'and is stopped again' (-not (Get-Process -Id $id -ErrorAction SilentlyContinue))
    foreach ($n in 'play', 'settings', 'controls', 'help', 'install') { Select-Tab $n }
    Check 'every tab opens' ($U.PageInstall.Visibility -eq 'Visible')
    Update-Play
    Check 'no Play before the installation' (-not $U.BtnPlay.IsEnabled)

    Write-Host 'Choosing the wrong file'
    $wrong = Join-Path $Work 'not a disc.iso'; [IO.File]::WriteAllText($wrong, 'x' * 5000)
    Start-Check $wrong; [void](Wait-Job2 30)
    Check 'says so' ($script:S.Install -eq 'refused' -and $U.Refused.Text -match 'could not be read as a Wii disc image')
    Start-Check $Work; [void](Wait-Job2 30)
    Check 'a folder is refused' ($script:S.Install -eq 'refused' -and $U.Refused.Text -match 'not a folder')

    if ($Disc) {
        Write-Host 'From the disc image to the game'
        Start-Check $Disc
        $clock = [Diagnostics.Stopwatch]::StartNew()
        while (-not $U.SkyReal.Source -and $script:S.Child -and $clock.Elapsed.TotalSeconds -lt 60) { Update-Job; Start-Sleep -Milliseconds 50 }
        Check ('real art, {0:N1} s after the choice' -f $clock.Elapsed.TotalSeconds) ($U.SkyReal.Source -and $U.RedReal.Source -and $U.BlueReal.Source -and $U.BirdReal.Source -and $U.FoundIcon.Source)
        [void](Wait-Job2 60)
        Check 'found' ($script:S.Install -eq 'found' -and $script:S.Found -eq 'Rhythm Heaven Fever (USA)')
        Start-Install
        $took = Wait-Job2 400
        Check ('installed in {0:N0} s' -f $took) ($script:S.Install -eq 'done' -and (Test-Installed $script:P))
        Check 'the unpacked disc is gone' (-not (Test-Path -LiteralPath $script:P.Disc))
        Check 'on Play, ready' ($script:S.Tab -eq 'play' -and $U.BtnPlay.IsEnabled)
        Remove-Tree $script:P.Art; Update-Art; Start-Art; [void](Wait-Job2 60)
        Check 'lost pictures are drawn again' ($null -ne $U.RedReal.Source)
        Check 'nothing left running' (-not (Get-GameProcess $script:P))
    }

    Write-Host 'Report and removal'
    [IO.File]::WriteAllText((Join-Path $root 'network-log.txt'), "from 81.23.4.5:47800 code AB12-CD34-EF56 by $env:USERNAME in $root")
    [void][IO.Directory]::CreateDirectory($script:P.Logs)
    Add-Content -LiteralPath (Join-Path $script:P.Logs 'launcher.log') -Value ((1..40 | ForEach-Object { "ERROR $_ from 81.23.4.5:47800 by $env:USERNAME in $root " + ('x' * 90) }) -join "`r`n") -Encoding UTF8
    $script:Opened = @(); New-HelpReport
    $zip = @(Get-ChildItem -LiteralPath $script:P.Reports -Filter '*.zip')[-1].FullName
    $url = $script:Opened[1]; $said = [Uri]::UnescapeDataString($url)
    Check 'a bug report shows the zip and opens the page' ($script:Opened[0] -eq "folder $zip" -and $url.StartsWith("$script:Web/issues/new?title=") -and $url.Length -lt 2000)
    Check 'with the details and the last error' ($said -match [regex]::Escape([IO.Path]::GetFileName($zip)) -and $said -match "$([regex]::Escape($script:AppVersion))" -and $said -match 'Windows:' -and $said -match 'ERROR 40')
    Check 'and no names, folders or addresses' (-not ($said -match '81\.23' -or $said -match [regex]::Escape($env:USERNAME) -or $said -match [regex]::Escape($root)))
    Add-Type -AssemblyName System.IO.Compression.FileSystem
    $z = [IO.Compression.ZipFile]::OpenRead($zip)
    $all = foreach ($e in $z.Entries) { $r = New-Object IO.StreamReader($e.Open()); $r.ReadToEnd(); $r.Dispose() }
    $names = @($z.Entries | ForEach-Object { $_.FullName }); $z.Dispose()
    Check 'the report has the logs and settings' ($names -contains 'network-log.txt' -and $names -contains 'settings.txt' -and $names -contains 'system.txt')
    Check 'without names, addresses or codes' (-not ("$all" -match '81\.23|AB12' -or "$all" -match [regex]::Escape($env:USERNAME)))
    Invoke-DoUninstall $false; Close-Sheet
    Check 'removal keeps settings, game and launcher' ((Test-Path -LiteralPath $f) -and (Test-Path -LiteralPath $script:P.Exe) -and -not (Test-Path -LiteralPath $script:P.Import) -and -not (Test-Path -LiteralPath $script:P.Data))
    Check 'and starts over' ($script:S.Tab -eq 'install' -and $script:S.Install -eq 'nodisc' -and -not $U.SkyReal.Source)
}
finally { if ($script:P) { Stop-Helper; Stop-Work }; Set-Location $PSScriptRoot; Remove-Item -LiteralPath $Work -Recurse -Force -ErrorAction SilentlyContinue }
Write-Host "$script:Count checks, $script:Fails failed"
exit $script:Fails
