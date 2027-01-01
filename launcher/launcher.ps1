# The launcher window (Windows PowerShell 5.1 + WPF; both are part of Windows 10 and 11). Started by "Start Air Rally.cmd" in the game folder.
# Plain ASCII. Based on our Treasure Tracker VR launcher (MIT), see NOTICES.md.
#   -InstallRoot <folder>   the game folder (default: the folder above this one, if a Start*.cmd is there)
#   -Snapshot <png> [-Tab install|play|settings|controls|help] [-State <name>] [-Scale 1.5] [-Screen 1366x768] [-ArtDir <folder>]
#       renders the window off screen (never shown) into a PNG. States: nodisc refused checking found installing failed done ready uninstall crash
#   -Library                defines everything and builds the window without showing it (tests)
param(
    [string]$InstallRoot = '',
    [string]$Snapshot = '', [string]$Tab = '', [string]$State = '', [double]$Scale = 1, [string]$Screen = '', [string]$ArtDir = '',
    [switch]$Library
)
$ErrorActionPreference = 'Stop'
$script:Dir = $PSScriptRoot
$script:Testing = [bool]($Snapshot -or $Library)

function Show-Fatal([string]$text) {
    [Console]::Error.WriteLine($text)
    if ($script:Testing -or $env:AR_NOBOX) { return }
    try { Add-Type -AssemblyName PresentationFramework; [void][Windows.MessageBox]::Show($text, 'Launcher', 'OK', 'Error') } catch { }
}
if ($ExecutionContext.SessionState.LanguageMode -ne 'FullLanguage') {
    Show-Fatal ("Windows runs PowerShell in a restricted mode here ({0}) and the launcher cannot work in it. This is a security setting of this PC (AppLocker, Device Guard or Smart App Control)." -f $ExecutionContext.SessionState.LanguageMode)
    exit 6
}
try {
    # a PSModulePath inherited from PowerShell 7 breaks Windows PowerShell's own modules
    $mp = [Environment]::GetEnvironmentVariable('PSModulePath', 'Machine'); if ($mp) { $env:PSModulePath = $mp }
    if ($script:Dir -match '\.zip\\') { throw 'The launcher was started from inside the zip file. Unzip the whole zip into a folder of its own first, then start it there.' }
    . (Join-Path $script:Dir 'core.ps1')
    if (-not $InstallRoot) {
        $up = Split-Path $script:Dir -Parent
        if (-not (Get-ChildItem -LiteralPath $up -Filter 'Start*.cmd' -ErrorAction SilentlyContinue)) { throw 'Start the launcher with the Start file in the game folder (for tests: -InstallRoot <folder>).' }
        $InstallRoot = $up
    }
    $script:P = Get-Paths ([IO.Path]::GetFullPath($InstallRoot))
    if (-not $script:Testing) {
        [void][IO.Directory]::CreateDirectory($script:P.Logs)
        $script:LogFile = Join-Path $script:P.Logs 'launcher.log'
        Limit-Log $script:LogFile
        Write-LLog "---- launcher $script:AppVersion starting, PowerShell $($PSVersionTable.PSVersion), Windows $([Environment]::OSVersion.Version)"
    }
    Add-Type -AssemblyName PresentationFramework, PresentationCore, WindowsBase, System.Windows.Forms
}
catch {
    Show-Fatal ("The launcher could not start.`r`n`r`n" + $_.Exception.Message)
    exit 1
}

# ------------------------------------------------------------------ the window
$script:Ui = @{}
$xaml = [IO.File]::ReadAllText((Join-Path $script:Dir 'window.xaml'))
$win = [Windows.Markup.XamlReader]::Parse($xaml)
foreach ($m in [regex]::Matches($xaml, 'x:Name="(\w+)"')) { $n = $m.Groups[1].Value; $c = $win.FindName($n); if ($c) { $script:Ui[$n] = $c } }
$U = $script:Ui
$win.Title = $script:AppName
try { $win.Icon = [Windows.Media.Imaging.BitmapFrame]::Create((New-Object Uri((Join-Path $script:Dir 'icon.ico'))), 'None', 'OnLoad') } catch { }   # without it Windows shows a standard icon
$U.BrandVersion.Text = "for two  $script:AppVersion"

$script:Motion = [Windows.SystemParameters]::ClientAreaAnimation -and -not $script:Testing
$script:S = @{ Install = 'nodisc'; Source = ''; Found = ''; Reason = ''; Child = $null; Job = ''; InstallLog = ''; FailText = ''; GameProc = $null; Loading = $false; SettingUi = @{}; Tab = ''; Helper = $null; Devices = (New-DeviceList); Asking = $null; ControlNote = @('', ''); Talk = '1'; Version = $null; Asked = $false; Newer = '' }

function New-Brush([string]$c) { [Windows.Media.BrushConverter]::new().ConvertFromString($c) }
function Show-When($element, [bool]$on) { $element.Visibility = $(if ($on) { 'Visible' } else { 'Collapsed' }) }
function New-Text([string]$text, [string]$style = '') {
    $t = New-Object Windows.Controls.TextBlock
    if ($style) { $t.Style = $win.FindResource($style) }
    $t.TextWrapping = 'Wrap'; $t.Text = $text
    $t
}

function Invoke-Safe([string]$what, [scriptblock]$action) {
    try { & $action }
    catch {
        Write-LLog ("ERROR in ${what}: $($_.Exception.Message)`r`n" + $_.ScriptStackTrace)
        Show-Sheet 'Something went wrong' "$($_.Exception.Message)`r`n`r`nThe details are in the launcher log. A report (Help tab) includes it." @(@{ Text = 'Close' })
    }
}

# ---------------- the sheet (questions and notices inside the window)
function Show-Sheet([string]$title, [string]$text, $buttons, [string]$check = '') {
    $U.SheetTitle.Text = $title
    $U.SheetText.Text = $text
    Show-When $U.SheetCheck ($check -ne '')
    $U.SheetCheck.Content = $check
    $U.SheetCheck.IsChecked = $false
    $U.SheetButtons.Children.Clear()
    $first = $null
    foreach ($b in $buttons) {
        $btn = New-Object Windows.Controls.Button
        $btn.Style = $win.FindResource($(if ($b.Primary) { 'Primary' } else { 'Alt' }))
        $btn.Content = $b.Text; $btn.Margin = '12,0,0,8'; $btn.Tag = $b.Action
        $btn.Add_Click({ param($s, $e) $a = $s.Tag; $ticked = [bool]$U.SheetCheck.IsChecked; Close-Sheet; if ($a) { Invoke-Safe 'dialog' { & $a $ticked } } })
        [void]$U.SheetButtons.Children.Add($btn)
        if (-not $b.Primary -and -not $first) { $first = $btn }
    }
    if (-not $first) { $first = $U.SheetButtons.Children[0] }
    $U.Main.IsEnabled = $false
    $U.Sheet.Visibility = 'Visible'
    [void]$first.Focus()
}
function Close-Sheet { $U.Sheet.Visibility = 'Collapsed'; $U.Main.IsEnabled = $true }

# ---------------- art
function Get-Picture([string]$path) {
    if (-not (Test-Path -LiteralPath $path)) { return $null }
    try {
        $b = New-Object Windows.Media.Imaging.BitmapImage
        $b.BeginInit(); $b.CacheOption = 'OnLoad'; $b.CreateOptions = 'IgnoreImageCache'; $b.UriSource = New-Object Uri($path); $b.EndInit()
        $b
    } catch { $null }
}
# ---------------- art: the launcher's own drawings until there is something from the disc
function Update-Art([switch]$Fade) {
    $dir = $(if ($ArtDir) { $ArtDir } else { $script:P.Art })
    foreach ($a in @(@('Sky', 'sky'), @('Red', 'baxter'), @('Blue', 'forthington'), @('Bird', 'shuttle'))) {
        $image = $U["$($a[0])Real"]
        $image.Source = Get-Picture (Join-Path $dir "$($a[1]).png")
        $drawn = $U["$($a[0])Drawn"]
        if ($drawn) { $drawn.Opacity = $(if ($image.Source) { 0 } else { 1 }) }
        if ($Fade -and $image.Source -and $script:Motion) {
            $time = New-Object Windows.Duration([TimeSpan]::FromMilliseconds(700))
            $image.BeginAnimation([Windows.UIElement]::OpacityProperty, (New-Object Windows.Media.Animation.DoubleAnimation(0, 1, $time)))
            if ($drawn) { $drawn.BeginAnimation([Windows.UIElement]::OpacityProperty, (New-Object Windows.Media.Animation.DoubleAnimation(1, 0, $time, 'Stop'))) }
        }
    }
    $U.FoundIcon.Source = $U.RedReal.Source
    Show-When $U.FoundIcon ($null -ne $U.RedReal.Source)
}
# Where the planes fly: Left, Top, Width. Large on Play, small below the other pages.
function Move-Flight([bool]$play) {
    $where = $(if ($play) { @{ Red = 60, 235, 480; Blue = 620, 250, 480; Bird = 548, 205, 64 } } else { @{ Red = 150, 578, 290; Blue = 720, 584, 290; Bird = 552, 590, 46 } })
    foreach ($n in $where.Keys) {
        $i = 0
        foreach ($p in [Windows.Controls.Canvas]::LeftProperty, [Windows.Controls.Canvas]::TopProperty, [Windows.FrameworkElement]::WidthProperty) {
            $to = [double]$where[$n][$i++]
            if ($script:Motion -and $script:S.Tab) {
                $a = New-Object Windows.Media.Animation.DoubleAnimation($to, (New-Object Windows.Duration([TimeSpan]::FromMilliseconds(550))))
                $ease = New-Object Windows.Media.Animation.CubicEase; $ease.EasingMode = 'EaseInOut'; $a.EasingFunction = $ease
                $U[$n].BeginAnimation($p, $a)
            } else { $U[$n].BeginAnimation($p, $null); $U[$n].SetValue($p, $to) }
        }
    }
}
function Start-Bobbing {   # as in the game, the planes float gently
    if (-not $script:Motion) { return }
    foreach ($b in @(@('RedBob', 1.7), @('BlueBob', 2.1))) {
        $a = New-Object Windows.Media.Animation.DoubleAnimation(-5, 5, (New-Object Windows.Duration([TimeSpan]::FromSeconds($b[1]))))
        $a.AutoReverse = $true; $a.RepeatBehavior = [Windows.Media.Animation.RepeatBehavior]::Forever
        $ease = New-Object Windows.Media.Animation.SineEase; $ease.EasingMode = 'EaseInOut'; $a.EasingFunction = $ease
        $U[$b[0]].BeginAnimation([Windows.Media.TranslateTransform]::YProperty, $a)
    }
}

# ---------------- tabs
function Select-Tab([string]$name) {
    if ($script:S.Tab -eq $name) { return }
    $n = $name.Substring(0, 1).ToUpperInvariant() + $name.Substring(1)
    Move-Flight ($n -eq 'Play')
    $script:S.Asking = $null; $script:S.ControlNote = @('', ''); $script:S.HelperFailed = $false
    $script:S.Tab = $name
    $U["Tab$n"].IsChecked = $true
    Show-When $U.PagePlay ($n -eq 'Play')
    Show-When $U.Card ($n -ne 'Play')
    Show-When $U.Brand ($n -ne 'Play')
    foreach ($p in 'Install', 'Settings', 'Controls', 'Help') { Show-When $U["Page$p"] ($n -eq $p) }
    if ($n -eq 'Play') { Update-Play }
    if ($n -eq 'Settings') { Update-Settings }
    if ($n -eq 'Controls') { Update-Controls }
}

# ---------------- rows that several pages use
function New-Row([string]$label, [string]$help, $right) {
    $dock = New-Object Windows.Controls.DockPanel
    if ($right) { [Windows.Controls.DockPanel]::SetDock($right, 'Right'); $right.VerticalAlignment = 'Center'; $right.Margin = '16,0,3,0'; [void]$dock.Children.Add($right) }
    $sp = New-Object Windows.Controls.StackPanel; $sp.VerticalAlignment = 'Center'
    $t = New-Text $label; $t.FontWeight = 'SemiBold'; [void]$sp.Children.Add($t)
    if ($help) { $h = New-Text $help 'P'; $h.FontSize = 13; $h.LineHeight = 17; [void]$sp.Children.Add($h) }
    [void]$dock.Children.Add($sp)
    $b = New-Object Windows.Controls.Border
    $b.BorderBrush = $win.FindResource('Line'); $b.BorderThickness = '0,0,0,1.5'; $b.Padding = '0,7'; $b.MinHeight = 50; $b.Child = $dock
    $b
}
# ---------------- the Install tab
function New-StepIcon([string]$state) {   # a shuttlecock: outline, then coloured
    $p = New-Object Windows.Shapes.Path
    $p.Data = $win.FindResource('Shuttle'); $p.Width = 42; $p.Height = 34; $p.Stretch = 'Uniform'; $p.Margin = '0,0,18,0'; $p.StrokeThickness = 2; $p.StrokeLineJoin = 'Round'
    $p.Stroke = New-Brush $(if ($state -eq 'later') { '#9DB6C6' } else { '#14283C' })
    $p.Fill = New-Brush $(if ($state -eq 'done') { '#FFE046' } else { '#FFFFFF' })
    $p
}
function Update-Steps([int]$current) {
    $U.Steps.Children.Clear()
    $all = @(@('Choose your disc image', 'Rhythm Heaven Fever, USA version'), @('Check it', 'The right game and version'), @('Install', 'Once, about a minute'))
    for ($i = 0; $i -lt 3; $i++) {
        $state = $(if ($i -lt $current) { 'done' } elseif ($i -eq $current) { 'now' } else { 'later' })
        $row = New-Object Windows.Controls.DockPanel
        [void]$row.Children.Add((New-StepIcon $state))
        $sp = New-Object Windows.Controls.StackPanel; $sp.VerticalAlignment = 'Center'
        $t = New-Text $all[$i][0]; $t.FontWeight = 'Bold'; $t.FontSize = 17
        [void]$sp.Children.Add($t)
        [void]$sp.Children.Add((New-Text $all[$i][1] 'P'))
        [void]$row.Children.Add($sp)
        $b = New-Object Windows.Controls.Border
        $b.BorderBrush = $win.FindResource('Line'); $b.BorderThickness = '0,0,0,1.5'; $b.Padding = '0,12'; $b.Child = $row
        [Windows.Automation.AutomationProperties]::SetName($b, "$($all[$i][0]): $(@{ done = 'done'; now = 'current step'; later = 'not yet' }[$state])")
        [void]$U.Steps.Children.Add($b)
    }
}
function Set-InstallState([string]$state) {
    $script:S.Install = $state
    Update-Steps (@{ nodisc = 0; refused = 0; checking = 1; found = 2; installing = 2; failed = 2; done = 3 }[$state])
    Show-When $U.PanelChoose ($state -in 'nodisc', 'refused')
    Show-When $U.PanelChecking ($state -eq 'checking')
    Show-When $U.PanelFound ($state -eq 'found')
    Show-When $U.PanelBuilding ($state -eq 'installing')
    Show-When $U.PanelFailed ($state -eq 'failed')
    Show-When $U.PanelDone ($state -eq 'done')
    Show-When $U.CardFound ($state -in 'found', 'installing', 'failed' -and $script:S.Found)
    Show-When $U.Refused ($state -eq 'refused')
    $U.Refused.Text = $script:S.Reason
    $U.RightTitle.Text = @{ nodisc = 'Where is your disc image?'; refused = 'That one did not work'; checking = 'Checking your disc image'; found = 'Found it'; installing = 'Found it'; failed = 'Found it'; done = 'Ready to fly' }[$state]
    $U.FailText.Text = $script:S.FailText
    $U.FoundTitle.Text = $script:S.Found
    $U.FoundInfo.Text = 'The right version'
    $U.Warnings.Children.Clear()
    if ($state -eq 'found') {
        foreach ($w in @(Get-InstallWarnings $script:P.Root)) {
            $b = New-Object Windows.Controls.Border
            $b.Background = New-Brush '#FFF0A8'; $b.CornerRadius = 8; $b.Padding = '12,8'; $b.Margin = '0,0,0,8'; $b.Child = New-Text $w
            [void]$U.Warnings.Children.Add($b)
        }
    }
}
function Stop-Work {
    if ($script:S.Child) { Stop-Child $script:S.Child }
    $script:S.Child = $null; $script:S.Job = ''
}
function Clear-Disc {   # the unpacked disc is only kept between choosing and installing
    foreach ($d in $script:P.Disc, "$($script:P.Disc).partial") { try { Remove-Tree $d } catch { Write-LLog "left behind: $d" } }
}
function Start-Check([string]$path) {
    Stop-Work
    $script:S.Source = $path; $script:S.Found = ''; $script:S.Reason = ''
    if (-not (Test-Path -LiteralPath $script:P.Python)) { throw 'The folder "tools" is not beside the launcher. Unzip the whole zip again.' }
    Write-LLog "checking $path"
    $script:S.Child = Start-Child $script:P.Python @('-u', $script:P.Look, $path, $script:P.Disc, $script:P.Art, $script:P.Exe) @{ SDL_VIDEO_DRIVER = 'offscreen'; PYTHONUTF8 = '1' }
    $script:S.Job = 'check'
    $U.CheckBar.Value = 5; $U.CheckText.Text = 'Checking'
    Set-InstallState 'checking'
    Select-Tab 'install'
}
function Start-Install {
    Stop-Work
    [void][IO.Directory]::CreateDirectory($script:P.Logs)
    $script:S.InstallLog = Join-Path $script:P.Logs ('install_{0}.log' -f (Get-Date -Format 'yyyyMMdd_HHmmss'))
    Write-LLog 'installation started'
    $script:S.FailText = ''
    $script:S.Child = Start-Child $script:P.Python @('-u', $script:P.Setup, $script:S.Source, $script:P.Import, $script:P.Disc) @{ PYTHONUTF8 = '1' }
    $script:S.Job = 'install'
    $U.BuildBar.Value = 2; $U.BuildStep.Text = 'Starting'
    Set-InstallState 'installing'
}
function Complete-Install([int]$code) {
    Write-LLog "installation ended with exit code $code"
    if ($code -eq 0 -and (Test-Installed $script:P)) { Set-InstallState 'done'; Select-Tab 'play'; return }
    if (-not $script:S.FailText) { $script:S.FailText = "It ended unexpectedly (code $code). A report has the details." }
    Set-InstallState 'failed'
}
function Update-Job {
    if (-not $script:S.Child) { return }
    $job = $script:S.Job
    $r = Receive-Child $script:S.Child
    foreach ($l in $r.Lines) {
        $e = ConvertFrom-EngineLine $l
        if ($job -eq 'install') { try { Add-Content -LiteralPath $script:S.InstallLog -Value (Protect-Text $l $script:P.Root) -Encoding UTF8 } catch { } }
        elseif ($e.Type -ne 'progress') { Write-LLog "$($job): $l" }
        switch ($e.Type) {
            'progress' { $U.CheckBar.Value = $e.Value; $U.CheckText.Text = $e.Text }
            'found' { $script:S.Found = $e.Text }
            'art' { Update-Art -Fade }
            'error' { if ($job -eq 'install') { $script:S.FailText = ($script:S.FailText + ' ' + $e.Text).Trim() } else { $script:S.Reason = ($script:S.Reason + ' ' + $e.Text).Trim() } }
            'step' { $U.BuildStep.Text = $e.Text; $U.BuildBar.Value = @(2, 5, 15, 25, 45, 70, 92)[[Math]::Min($e.N, 6)] }
        }
    }
    if ($null -eq $r.Code) { return }
    Stop-Work
    if ($job -eq 'install') { Complete-Install $r.Code }
    elseif ($job -eq 'art') { Update-Art -Fade }
    elseif ($job -eq 'check') {
        if ($r.Code -eq 0 -and $script:S.Found) { Set-InstallState 'found' }
        else {
            if (-not $script:S.Reason) { $script:S.Reason = "The check ended unexpectedly (code $($r.Code)). A report (Help tab) has the details." }
            Set-InstallState 'refused'
        }
    }
}
# Installed with the game's own first start, or the pictures were deleted: the game draws them again from what it has.
function Start-Art {
    [void][IO.Directory]::CreateDirectory($script:P.Art)
    $script:S.Child = Start-Child $script:P.Exe @('--data', $script:P.Import, '--pictures', $script:P.Art) @{ SDL_VIDEO_DRIVER = 'offscreen' }
    $script:S.Job = 'art'
}
function Select-DiscFile {
    $d = New-Object Microsoft.Win32.OpenFileDialog
    $d.Filter = 'Wii disc images|*.iso;*.rvz;*.wbfs;*.wia;*.gcz;*.ciso|All files|*.*'
    $d.Title = 'Choose your disc image of Rhythm Heaven Fever (USA)'
    $d.InitialDirectory = $script:P.Root
    if ($d.ShowDialog($win)) { Start-Check $d.FileName }
}
function Reset-Choice { Clear-Disc; $script:S.Found = ''; Set-InstallState 'nodisc' }

# ---------------- the Settings tab
function Set-Setting([string]$key, [string]$value) {
    if ($script:S.Loading) { return }
    if (Get-GameProcess $script:P) { Update-Settings; return }
    if ($key -eq 'voice_mode') { $script:S.Talk = $value }
    Save-Settings $script:P.Settings @{ $key = $value }
    Write-LLog "setting $key $value"
}
function Set-VoiceChat([bool]$on) {   # off: the microphone stays closed, in matches too
    if ($script:S.Loading -or (Get-GameProcess $script:P)) { Update-Settings; return }
    Save-Settings $script:P.Settings $(if ($on) { @{ voice_mode = $script:S.Talk } } else { @{ voice_mode = '0'; voice_in_matches = '0' } })
    Write-LLog "voice chat $on"
    Update-Settings
}
function Update-Microphones([string]$chosen) {
    $c = $script:S.SettingUi['microphone']
    $c.Items.Clear()
    $all = @(@{ Id = 0; Name = 'Windows default' }) + $script:S.Devices.Mics
    if ($chosen -ne '0' -and -not @($all | Where-Object { "$($_.Id)" -eq $chosen }).Count) { $all += @{ Id = $chosen; Name = $(if ($script:S.Devices.Known) { 'Not connected' } else { 'Looking...' }) } }
    foreach ($m in $all) { $i = New-Object Windows.Controls.ComboBoxItem; $i.Content = $m.Name; $i.Tag = "$($m.Id)"; $i.Padding = '10,5'; [void]$c.Items.Add($i) }
}
function Initialize-Settings {
    $v = New-Object Windows.Controls.CheckBox
    $v.Style = $win.FindResource('Switch')
    $v.Add_Click({ param($s, $e) Invoke-Safe 'voice chat' { Set-VoiceChat ([bool]$s.IsChecked) } })
    [Windows.Automation.AutomationProperties]::SetName($v, 'Voice chat')
    [void]$U.SettingsRight.Children.Add((New-Row 'Voice chat' 'Talk with the other player, in LAN and online games' $v))
    $script:S.VoiceSwitch = $v
    foreach ($def in Get-SettingDefs) {
        if (-not $def.Choices) {
            $c = New-Object Windows.Controls.CheckBox
            $c.Style = $win.FindResource('Switch'); $c.Tag = $def.Key
            $c.Add_Click({ param($s, $e) Invoke-Safe 'setting' { Set-Setting $s.Tag $(if ($s.IsChecked) { '1' } else { '0' }) } })
        } else {
            $c = New-Object Windows.Controls.ComboBox
            $c.Style = $win.FindResource('Drop'); $c.Tag = $def.Key
            foreach ($ch in $def.Choices) { $i = New-Object Windows.Controls.ComboBoxItem; $i.Content = $ch[1]; $i.Tag = $ch[0]; $i.Padding = '10,5'; [void]$c.Items.Add($i) }
            $c.Add_SelectionChanged({ param($s, $e) if ($s.SelectedItem -and $s.SelectedItem.Tag -ne '?') { Invoke-Safe 'setting' { Set-Setting $s.Tag $s.SelectedItem.Tag } } })
        }
        if ($def.Key -eq 'microphone') { $c.Width = 230 }
        [Windows.Automation.AutomationProperties]::SetName($c, $def.Label)
        [void]$(if ($def.Page -eq 1) { $U.SettingsLeft } else { $U.SettingsRight }).Children.Add((New-Row $def.Label $def.Help $c))
        $script:S.SettingUi[$def.Key] = $c
    }
}
function Update-Settings {
    $script:S.Loading = $true
    try {
        $values = Read-Settings $script:P.Settings
        $running = [bool](Get-GameProcess $script:P)
        Update-Microphones $(if ("$($values.microphone)" -ne '') { "$($values.microphone)" } else { '0' })
        $mode = "0$($values.voice_mode)" -replace '^0(?=\d)', ''
        $chat = $mode -ne '0' -or "$($values.voice_in_matches)" -eq '1'
        if ($mode -ne '0') { $script:S.Talk = $mode }
        elseif ($chat) { $values['voice_mode'] = 'Only in matches' }
        else { $values['voice_mode'] = $script:S.Talk }
        $script:S.VoiceSwitch.IsChecked = $chat; $script:S.VoiceSwitch.IsEnabled = -not $running
        foreach ($d in Get-SettingDefs) {
            $c = $script:S.SettingUi[$d.Key]
            $v = Get-SettingValue $values $d
            if (-not $d.Choices) { $c.IsChecked = ($v -ne '0') }
            else {
                for ($i = $c.Items.Count - 1; $i -ge 0; $i--) { if ($c.Items[$i].Tag -eq '?') { $c.Items.RemoveAt($i) } }
                $hit = @($c.Items | Where-Object { $_.Tag -eq $v })[0]
                if (-not $hit) { $hit = New-Object Windows.Controls.ComboBoxItem; $hit.Content = $v; $hit.Tag = '?'; [void]$c.Items.Add($hit) }   # set in the game to something else: shown, not changed
                $c.SelectedItem = $hit
            }
            $c.IsEnabled = -not $running -and ($chat -or $d.Key -notin 'voice_mode', 'voice_in_matches')
        }
        $ready = (Test-Installed $script:P) -and -not $running
        $U.BtnCalibrate.IsEnabled = $ready; $U.BtnDefaults.IsEnabled = -not $running
        $sound = [int]("$($values.delay_ms)" -replace '^$', '0')
        $picture = $(if ("$($values.picture_late_ms)" -ne '') { [int]$values.picture_late_ms } else { [Math]::Max(0, $sound) })
        $U.TimingText.Text = "For a TV, Bluetooth sound, or if hits feel off. Now: sound $sound ms, picture $picture ms."
        $U.SettingsBusy.Text = $(if ($running) { 'The game is running: change settings there, or close it first.' } else { '' })
    } finally { $script:S.Loading = $false }
}
function Reset-Settings {
    $all = @{}; foreach ($d in Get-SettingDefs) { $all[$d.Key] = $d.Def }
    Save-Settings $script:P.Settings $all
    Update-Settings
}

# ---------------- what is connected, asked from the game while a page needs it
function Start-Helper {
    if ($script:S.Helper -or -not (Test-Path -LiteralPath $script:P.Exe) -or (Get-GameProcess $script:P)) { return }
    $script:S.Helper = Start-Child $script:P.Exe @('--devices')
    $script:HelperId = $script:S.Helper.Process.Id
}
function Stop-Helper {
    if (-not $script:S.Helper) { return }
    Stop-Child $script:S.Helper
    $script:S.Helper = $null; $script:HelperId = -1
}
function Update-Helper {
    $wanted = ($U.PageSettings.IsVisible -or $U.PageControls.IsVisible) -and -not $script:S.GameProc
    if (-not $wanted) { Stop-Helper; return }
    if (-not $script:S.Helper) { if (-not $script:S.HelperFailed) { Start-Helper }; return }
    $got = Receive-Child $script:S.Helper
    foreach ($line in $got.Lines) {
        $what = Read-DeviceLine $script:S.Devices $line
        if ($what -is [string] -and $what -eq 'list') { if ($U.PageControls.IsVisible) { Update-Controls } elseif ($U.PageSettings.IsVisible) { Update-Settings } }
        elseif ($what -is [hashtable]) { Receive-Button $what.Button }
        elseif ($line -like 'ERROR*') { Write-LLog "devices: $line" }
    }
    if ($null -ne $got.Code) { Write-LLog "the list of devices ended with code $($got.Code)"; Stop-Helper; $script:S.HelperFailed = $true }
}

# ---------------- the Controls tab
function Get-PlayerPad($c, [int]$who) {   # the gamepad whose names the buttons get
    $pads = @($script:S.Devices.Pads)
    $is = { param($p, $d) $d.Kind -eq 2 -and $p.Id -eq $d.Id -and $p.Nth -eq $d.Nth }
    $mine = @($pads | Where-Object { & $is $_ $c.Devices[$who] })[0]
    if ($mine) { return $mine }
    @(@($pads | Where-Object { -not (& $is $_ $c.Devices[1 - $who]) }) + $pads)[0]
}
function Save-ControlPage($c, [string]$log) {
    Save-Controls $script:P.Settings $c
    Write-LLog "controls: $log"
}
function New-DeviceDrop($c, [int]$who, [bool]$on) {
    $drop = New-Object Windows.Controls.ComboBox
    $drop.Style = $win.FindResource('Drop'); $drop.Width = 262; $drop.IsEnabled = $on; $drop.Tag = $who
    $mine = $c.Devices[$who]; $theirs = $c.Devices[1 - $who]
    $all = @(@{ Name = 'Automatic'; D = @{ Kind = 0; Id = 0; Nth = 0 } }, @{ Name = 'Keyboard'; D = @{ Kind = 1; Id = 0; Nth = 0 } })
    foreach ($p in $script:S.Devices.Pads) { if (-not ($theirs.Kind -eq 2 -and $theirs.Id -eq $p.Id -and $theirs.Nth -eq $p.Nth)) { $all += @{ Name = $p.Shown; D = @{ Kind = 2; Id = $p.Id; Nth = $p.Nth } } } }
    $same = { param($d) $d.Kind -eq $mine.Kind -and ($d.Kind -ne 2 -or ($d.Id -eq $mine.Id -and $d.Nth -eq $mine.Nth)) }
    if (-not @($all | Where-Object { & $same $_.D }).Count) { $all += @{ Name = $(if ($script:S.Devices.Known) { 'Gamepad not connected' } else { 'Looking for the gamepad...' }); D = $mine } }
    foreach ($a in $all) {
        $i = New-Object Windows.Controls.ComboBoxItem; $i.Content = $a.Name; $i.Tag = $a.D; $i.Padding = '10,5'; [void]$drop.Items.Add($i)
        if (& $same $a.D) { $drop.SelectedItem = $i }
    }
    $drop.Add_SelectionChanged({ param($s, $e) if ($s.SelectedItem) { Invoke-Safe 'device' { Set-Device ([int]$s.Tag) $s.SelectedItem.Tag } } })
    [Windows.Automation.AutomationProperties]::SetName($drop, "Player $($who + 1) plays with")
    $drop
}
function Set-Device([int]$who, $device) {
    $c = Get-Controls (Read-Settings $script:P.Settings)
    $c.Devices[$who] = $device
    Save-ControlPage $c "player $($who + 1) plays with $($device.Kind)"
    $script:S.Asking = $null; $script:S.ControlNote = @('', '')
    Update-Controls
}
function New-SmallButton([string]$text, $tag, [scriptblock]$do) {
    $b = New-Object Windows.Controls.Button
    $b.Style = $win.FindResource('Alt'); $b.Content = $text; $b.Padding = '12,5'; $b.FontSize = 14; $b.Margin = '0,0,8,0'; $b.Tag = $tag
    $b.Add_Click($do)
    $b
}
function Update-Controls {
    $c = Get-Controls (Read-Settings $script:P.Settings)
    $free = -not (Get-GameProcess $script:P)
    if (-not $free) { $script:S.Asking = $null }
    $ask = $script:S.Asking
    foreach ($who in 0, 1) {
        $panel = $(if ($who) { $U.ControlsRight } else { $U.ControlsLeft })
        $panel.Children.Clear()
        [void]$panel.Children.Add((New-Text @('Player 1: Baxter', 'Player 2: Forthington')[$who] 'H2'))
        [void]$panel.Children.Add((New-Row 'Plays with' '' (New-DeviceDrop $c $who $free)))
        $pad = Get-PlayerPad $c $who
        foreach ($r in @(@('Fast shot', 'Keys', 0), @('Slow shot', 'Keys', 2), @('Fast shot', 'Pads', 0), @('Slow shot', 'Pads', 2))) {
            if ($r[1] -eq 'Keys' -and $c.Devices[$who].Kind -eq 2) { continue }   # plays with a gamepad
            $both = New-Object Windows.Controls.StackPanel; $both.Orientation = 'Horizontal'
            foreach ($slot in 0, 1) {
                $at = 4 * $who + $r[2] + $slot
                $v = $c[$r[1]][$at]
                $name = $(if ($r[1] -eq 'Keys') { if ($v) { Get-KeyName $v } else { '-' } } elseif ($v -lt 0) { '-' } elseif ($pad -and $pad.Buttons[$v]) { $pad.Buttons[$v] } else { Get-ButtonName $v })
                $asked = $ask -and $ask.Kind -eq $r[1] -and $ask.At -eq $at
                $b = New-SmallButton $(if ($asked) { 'Press it...' } else { $name }) @{ Kind = $r[1]; At = $at } { param($s, $e) $t = $s.Tag; Invoke-Safe 'control' { Start-Asking $t.Kind $t.At } }
                $b.Width = 127; $b.Padding = '4,5'; $b.Margin = '8,0,0,0'; $b.IsEnabled = $free
                if ($asked) { $b.Foreground = New-Brush '#B01C25' }
                [Windows.Automation.AutomationProperties]::SetName($b, "Player $($who + 1), $($r[0]), $(@('first', 'second')[$slot]) $(if ($r[1] -eq 'Keys') { 'key' } else { 'button' }): $name")
                [void]$both.Children.Add($b)
            }
            [void]$panel.Children.Add((New-Row $r[0] $(if ($r[1] -eq 'Keys') { 'Keyboard' } else { 'Gamepad' }) $both))
        }
        $below = New-Object Windows.Controls.WrapPanel; $below.Margin = '0,12,0,0'
        if ($ask -and [Math]::Floor($ask.At / 4) -eq $who) {
            [void]$below.Children.Add((New-SmallButton 'Cancel' $null { Invoke-Safe 'control' { Stop-Asking '' } }))
            if ($ask.At % 2 -and $c[$ask.Kind][$ask.At] -ne $(if ($ask.Kind -eq 'Keys') { 0 } else { -1 })) { [void]$below.Children.Add((New-SmallButton 'Leave it empty' $null { Invoke-Safe 'control' { Clear-Control } })) }
        } else {
            $b = New-SmallButton 'Default controls' $who { param($s, $e) $w = [int]$s.Tag; Invoke-Safe 'control' { Reset-ControlsOf $w } }
            $b.IsEnabled = $free
            [void]$below.Children.Add($b)
        }
        [void]$panel.Children.Add($below)
        $n = New-Text $(if (-not $free) { 'The game is running: change controls there, or close it first.' } elseif ($script:S.ControlNote[$who]) { $script:S.ControlNote[$who] } elseif ($who) { 'Alone or over a network, everything on this page is yours.' } else { 'Click a button to change it.' }) 'P'
        $n.Margin = '0,10,0,0'
        [void]$panel.Children.Add($n)
    }
}
function Start-Asking([string]$kind, [int]$at) {
    $who = [int][Math]::Floor($at / 4)
    $script:S.ControlNote = @('', '')
    if ($kind -eq 'Pads' -and -not @($script:S.Devices.Pads).Count) { $script:S.Asking = $null; $script:S.ControlNote[$who] = 'Connect a gamepad first.' }
    else { $script:S.Asking = @{ Kind = $kind; At = $at }; $script:S.ControlNote[$who] = $(if ($kind -eq 'Keys') { 'Press the key. Esc: cancel.' } else { 'Press the button on the gamepad. Esc: cancel.' }) }
    Update-Controls
    [void]$win.Focus()
}
function Stop-Asking([string]$note) {
    if (-not $script:S.Asking) { return }
    $who = [int][Math]::Floor($script:S.Asking.At / 4)
    $script:S.Asking = $null; $script:S.ControlNote = @('', ''); $script:S.ControlNote[$who] = $note
    Update-Controls
}
function Set-Asked([int]$value) {
    $c = Get-Controls (Read-Settings $script:P.Settings)
    $ask = $script:S.Asking
    $note = Set-Control $c $ask.Kind $ask.At $value
    Save-ControlPage $c "$($ask.Kind) $($ask.At) = $value $note"
    Stop-Asking $note
}
function Clear-Control { Set-Asked $(if ($script:S.Asking.Kind -eq 'Keys') { 0 } else { -1 }) }
function Receive-Button([int]$b) {   # from the helper
    if (-not $script:S.Asking) { return }
    if ($script:S.Asking.Kind -ne 'Pads') { return }
    if ($b -in 4, 5, 6) { Stop-Asking 'The game needs that button for its menus. Choose another.'; return }
    Set-Asked $b
}
function Receive-Key([int]$key) {
    if ($key -eq 41) { Stop-Asking ''; return }
    if ($script:S.Asking.Kind -ne 'Keys') { return }
    $who = [int][Math]::Floor($script:S.Asking.At / 4)
    if ($key -in 0, 58, 59, 60, 68, 227, 231) { $script:S.ControlNote[$who] = 'The game or Windows needs that key. Press another.'; Update-Controls; [void]$win.Focus(); return }
    Set-Asked $key
}
function Reset-ControlsOf([int]$who) {
    $c = Get-Controls (Read-Settings $script:P.Settings)
    Reset-Player $c $who
    Save-ControlPage $c "default for player $($who + 1)"
    $script:S.ControlNote = @('', '')
    Update-Controls
}

# ---------------- the Play tab
function Set-PlayStatus([string]$state, [string]$detail, [bool]$canPlay) { $U.PlayState.Text = $state; $U.PlayDetail.Text = $detail; $U.BtnPlay.IsEnabled = $canPlay }
function Update-Play {
    if ($script:S.GameProc -or (Get-GameProcess $script:P)) { Set-PlayStatus 'Playing' 'Close the game to come back here.' $false }
    elseif (-not (Test-Installed $script:P)) { Set-PlayStatus 'Not installed yet' 'Choose your disc image on the Install tab first.' $false }
    else { Set-PlayStatus 'Ready to fly' 'Alone, on one couch, on your network or online.' $true }
}
function Start-Play([string]$page = '') {
    Update-Play
    if (-not $U.BtnPlay.IsEnabled) { return }
    Write-LLog "starting the game $page"
    Stop-Helper
    $script:S.GameProc = Start-Game $script:P $page
    Update-Play
    if ($U.PageSettings.IsVisible) { Update-Settings }
    if ($U.PageControls.IsVisible) { Update-Controls }
}
function Update-Game {
    $p = $script:S.GameProc
    if (-not $p -or -not $p.HasExited) { return }
    $code = $p.ExitCode
    $script:S.GameProc = $null
    Write-LLog "the game ended with code $code"
    Update-Play
    if ($U.PageSettings.IsVisible) { Update-Settings }
    if ($U.PageControls.IsVisible) { Update-Controls }
    if ($code -ne 0) { Show-CrashOffer }
}
function Show-CrashOffer {
    Show-Sheet 'The game stopped unexpectedly' 'Would you like to report it? This makes a zip file with the logs and opens a page on GitHub with the details filled in. Nothing is sent until you send it there.' @(
        @{ Text = 'Not now' }, @{ Text = 'Report a bug'; Primary = $true; Action = { Select-Tab 'help'; New-HelpReport } })
}

# ---------------- the Help tab
function Initialize-Help {
    foreach ($h in @(@('Game folder', '', 'Open', { Open-Folder $script:P.Root }),
            @('Your own voices', 'The recordings you made in the game', 'Open', { $v = Join-Path $script:P.Root 'voices'; if (-not (Test-Path -LiteralPath $v)) { Show-Sheet 'No recordings yet' 'Record your own in the game: Settings, Your own voices.' @(@{ Text = 'Close'; Primary = $true }) } else { Open-Folder $v } }),
            @('New version', "You have $script:AppVersion", 'Check', { $script:S.Asked = $true; Start-AskingVersion }),
            @('Source code', 'On GitHub, licence GPL 3', 'Open', { Open-Page $script:Web }),
            @('Desktop shortcut', 'Opens this launcher', 'Make', { Add-Shortcut }),
            @('Remove the game', 'Keeps your voices and settings', 'Remove', { Show-Uninstall }))) {
        $b = New-Object Windows.Controls.Button
        $b.Style = $win.FindResource('Alt'); $b.Content = $h[2]; $b.Padding = '16,6'; $b.Tag = $h[3]
        [Windows.Automation.AutomationProperties]::SetName($b, "$($h[2]): $($h[0])")
        $b.Add_Click({ param($s, $e) $do = $s.Tag; Invoke-Safe 'help' { & $do } })
        [void]$U.HelpRight.Children.Add((New-Row $h[0] $h[1] $b))
    }
}
# The only two ways out of the launcher; the tests replace them.
function Open-Page([string]$url) { Start-Process $url }
function Open-Folder([string]$path, [switch]$Select) { Start-Process explorer.exe -ArgumentList $(if ($Select) { "/select,`"$path`"" } else { "`"$path`"" }) }

function Start-AskingVersion { if (-not $script:S.Version) { $script:S.Version = Start-VersionCheck } }
function Update-Version {
    if (-not $script:S.Version) { return }
    $r = Receive-VersionCheck $script:S.Version
    if ($null -eq $r) { return }
    $script:S.Version = $null
    $asked = $script:S.Asked; $script:S.Asked = $false
    Write-LLog "version check: answered $($r.Ok), newer '$($r.New)'"
    if ($r.New) { $script:S.Newer = $r.New; $U.BtnNewer.Content = "Get version $($r.New)"; Show-When $U.BtnNewer $true }
    if (-not $asked) { return }
    if ($r.New) { Show-Newer }
    elseif ($r.Ok) { Show-Sheet 'You have the newest version' "Version $script:AppVersion" @(@{ Text = 'Close'; Primary = $true }) }
    else { Show-Sheet 'Could not check' 'GitHub did not answer, or nothing has been released there yet.' @(@{ Text = 'Close' }, @{ Text = 'Open the page'; Primary = $true; Action = { Open-Page "$script:Web/releases" } }) }
}
function Show-Newer {
    Show-Sheet "Version $($script:S.Newer) is out" "You have $script:AppVersion. To play together, both of you need the same version.`r`n`r`nDownload the zip, close this launcher and the game, and extract it over your game folder. Your settings, your voices and the installed game stay." @(
        @{ Text = 'Later' }, @{ Text = 'Open the download page'; Primary = $true; Action = { Open-Page "$script:Web/releases/latest" } })
}
function New-HelpReport {
    $zip = New-Report $script:P "$script:AppName $script:AppVersion"
    Write-LLog "report made: $zip"
    $name = [IO.Path]::GetFileName($zip)
    $U.ReportDone.Text = "Saved: reports\$name. Drag it into the page that opened, then send it there."
    Show-When $U.ReportDone $true
    Open-Folder $zip -Select
    Open-Page (Get-IssueUrl $script:P "$script:AppName $script:AppVersion" $name)
}
function Add-Shortcut {
    Write-LLog "shortcut made: $(New-DesktopShortcut $script:P.Root $script:AppName ([Environment]::GetFolderPath('Desktop')))"
    Show-Sheet 'Shortcut made' "`"$script:AppName`" is on your desktop and opens this launcher. If you move the game folder, make a new one." @(@{ Text = 'Close'; Primary = $true })
}
function Show-Uninstall {
    if (Get-GameProcess $script:P) { Show-Sheet 'Close the game first' 'The game is still running.' @(@{ Text = 'Close' }); return }
    if ($script:S.Job) { Show-Sheet 'Still working' 'Wait until the Install tab has finished, or stop it there.' @(@{ Text = 'Close' }); return }
    $list = @(Get-UninstallList $script:P $false | ForEach-Object { '  ' + [IO.Path]::GetFileName($_) })
    if (-not $list.Count) { $list = @('  (nothing has been installed yet)') }
    Show-Sheet 'Remove the game?' "These are deleted from the game folder:`r`n`r`n$($list -join "`r`n")`r`n`r`nYour disc image and this launcher stay." @(
        @{ Text = 'Cancel' }, @{ Text = 'Remove'; Primary = $true; Action = { param($own) Invoke-DoUninstall $own } }) 'Also delete my settings and recorded voices'
}
function Invoke-DoUninstall([bool]$own) {
    Write-LLog "remove, own things too: $own"
    $failed = @(Invoke-Uninstall $script:P $own)
    $script:S.Found = ''; $script:S.Source = ''
    Set-InstallState 'nodisc'; Update-Art; $script:S.Tab = ''; Select-Tab 'install'
    if ($failed.Count) { Show-Sheet 'Not everything was deleted' ("Windows would not delete:`r`n" + ($failed -join "`r`n")) @(@{ Text = 'Close' }) }
    else { Show-Sheet 'Removed' 'To remove the launcher as well, delete the game folder and the desktop shortcut if you made one.' @(@{ Text = 'Close' }) }
}

# ------------------------------------------------------------------ wiring
Initialize-Settings
Initialize-Help
foreach ($n in 'Install', 'Play', 'Settings', 'Controls', 'Help') {
    $U["Tab$n"].Tag = $n.ToLowerInvariant()
    $U["Tab$n"].Add_Checked({ param($s, $e) Invoke-Safe 'tab' { Select-Tab $s.Tag } })
}
$U.BtnFile.Add_Click({ Invoke-Safe 'choose file' { Select-DiscFile } })
$U.BtnBuild.Add_Click({ Invoke-Safe 'install' { Start-Install } })
$U.BtnRetry.Add_Click({ Invoke-Safe 'install' { Start-Install } })
foreach ($n in 'BtnOther', 'BtnFailOther', 'BtnRebuild') { $U[$n].Add_Click({ Invoke-Safe 'other' { Reset-Choice } }) }
$U.BtnStop.Add_Click({ Invoke-Safe 'stop' { Show-Sheet 'Stop installing?' 'You can start again at any time.' @(@{ Text = 'Keep going' }, @{ Text = 'Stop'; Primary = $true; Action = { if ($script:S.Job -eq 'install') { Stop-Work; Write-LLog 'stopped by the player'; Set-InstallState 'found' } } }) } })
$U.BtnFailReport.Add_Click({ Invoke-Safe 'report' { Select-Tab 'help'; New-HelpReport } })
$U.BtnGoPlay.Add_Click({ Invoke-Safe 'go play' { Select-Tab 'play' } })
$U.BtnPlay.Add_Click({ Invoke-Safe 'play' { Start-Play } })
$U.BtnReport.Add_Click({ Invoke-Safe 'report' { New-HelpReport } })
$U.BtnNewer.Add_Click({ Invoke-Safe 'newer' { Show-Newer } })
$U.BtnShortcut.Add_Click({ Invoke-Safe 'shortcut' { Add-Shortcut } })
$U.BtnCalibrate.Add_Click({ Invoke-Safe 'calibrate' { Start-Play 'calibration' } })
$U.BtnDefaults.Add_Click({ Invoke-Safe 'defaults' { Reset-Settings } })

# the state the game folder is in
function Initialize-State {
    $installed = Test-Installed $script:P
    if (-not $script:Testing) {
        Clear-Disc
        if ($installed -and -not (Test-Path -LiteralPath (Join-Path $script:P.Art 'shuttle.png'))) { Start-Art }
    }
    Set-InstallState $(if ($installed) { 'done' } else { 'nodisc' })
    Update-Art
    Select-Tab $(if ($installed) { 'play' } else { 'install' })
}

# the window's size inside a work area given in device independent units
function Get-WindowSize([double]$workW, [double]$workH) {
    $w = [Math]::Min(1176, $workW - 8); $h = [Math]::Min(759, $workH - 8)
    # keep the design's shape so that no wide empty borders appear
    $k = [Math]::Min(($w - 16) / 1160, ($h - 39) / 720)
    @{ W = [Math]::Floor(1160 * $k + 16); H = [Math]::Floor(720 * $k + 39) }
}

# ------------------------------------------------------------------ snapshot (never shows the window)
function Set-SnapshotState([string]$name) {
    $script:S.Found = 'Rhythm Heaven Fever (USA)'
    switch ($name) {
        'nodisc' { Set-InstallState 'nodisc' }
        'refused' { $script:S.Reason = 'This is a different game or a different version. It has to be the USA version of Rhythm Heaven Fever, unchanged.'; Set-InstallState 'refused' }
        'checking' { Set-InstallState 'checking'; $U.CheckBar.Value = 55; $U.CheckText.Text = 'Taking the pictures out' }
        'found' { Set-InstallState 'found' }
        'installing' { Set-InstallState 'installing'; $U.BuildBar.Value = 45; $U.BuildStep.Text = 'Stretching the music for the speeding-up option' }
        'failed' { $script:S.FailText = 'There is not enough free space on this drive. This line is long on purpose, to show that it wraps onto a second one.'; Set-InstallState 'failed' }
        'done' { Set-InstallState 'done' }
        'ready' { Set-PlayStatus 'Ready to fly' 'Alone, on one couch, on your network or online.' $true }
        'uninstall' { Show-Uninstall }
        'crash' { Show-CrashOffer }
        'newer' { $script:S.Newer = '1.0'; $U.BtnNewer.Content = 'Get version 1.0'; Show-When $U.BtnNewer $true }
        'newersheet' { $script:S.Newer = '1.0'; Show-Newer }
        '' { }
        default { throw "unknown state $name" }
    }
}
function Save-Snapshot([string]$png, [double]$scale, [string]$screen) {
    $size = @{ W = 1176; H = 759 }
    if ($screen -match '^(\d+)x(\d+)$') { $size = Get-WindowSize ([double]$Matches[1] / $scale) ([double]$Matches[2] / $scale - 40) }
    $w = $size.W - 16; $h = $size.H - 39
    $root = $win.Content
    foreach ($i in 1, 2) {
        $root.Measure((New-Object Windows.Size($w, $h)))
        $root.Arrange((New-Object Windows.Rect(0, 0, $w, $h)))
        $root.UpdateLayout()
        [Windows.Threading.Dispatcher]::CurrentDispatcher.Invoke([Action] {}, [Windows.Threading.DispatcherPriority]::Background)
    }
    $bmp = New-Object Windows.Media.Imaging.RenderTargetBitmap([int][Math]::Round($w * $scale), [int][Math]::Round($h * $scale), (96 * $scale), (96 * $scale), [Windows.Media.PixelFormats]::Pbgra32)
    $bmp.Render($root)
    $enc = New-Object Windows.Media.Imaging.PngBitmapEncoder
    $enc.Frames.Add([Windows.Media.Imaging.BitmapFrame]::Create($bmp))
    $fs = [IO.File]::Create($png)
    try { $enc.Save($fs) } finally { $fs.Dispose() }
}

if ($Snapshot) {
    try {
        Initialize-State
        if ($Tab) { Select-Tab $Tab.ToLowerInvariant() }
        Set-SnapshotState $State
        Save-Snapshot ([IO.Path]::GetFullPath($Snapshot)) $Scale $Screen
        Write-Host "snapshot: $Snapshot"
        exit 0
    } catch { [Console]::Error.WriteLine("snapshot failed: $($_.Exception.Message)`r`n$($_.ScriptStackTrace)"); exit 1 }
}
if ($Library) { return }

# ------------------------------------------------------------------ run
try {
    Initialize-State
    $wa = [Windows.SystemParameters]::WorkArea
    $size = Get-WindowSize $wa.Width $wa.Height
    $win.MinWidth = [Math]::Min($win.MinWidth, $size.W); $win.MinHeight = [Math]::Min($win.MinHeight, $size.H)
    $win.Width = $size.W; $win.Height = $size.H

    $timer = New-Object Windows.Threading.DispatcherTimer
    $timer.Interval = [TimeSpan]::FromMilliseconds(200)
    $script:Tick = 0
    $timer.Add_Tick({
            Invoke-Safe 'timer' {
                Update-Job
                Update-Game
                Update-Helper
                Update-Version
                $script:Tick++
                if ($script:Tick % 15 -eq 0 -and $U.PagePlay.IsVisible) { Update-Play }
            } })
    $win.Add_Activated({ Invoke-Safe 'focus' { if ($U.PageSettings.IsVisible) { Update-Settings } elseif ($U.PageControls.IsVisible -and -not $script:S.Asking) { Update-Controls } elseif ($U.PagePlay.IsVisible) { Update-Play } } })
    $win.AllowDrop = $true
    $win.Add_PreviewDragOver({ param($s, $e)
            $ok = $e.Data.GetDataPresent([Windows.DataFormats]::FileDrop) -and $script:S.Install -in 'nodisc', 'refused', 'found', 'done' -and $U.PageInstall.IsVisible -and $U.Sheet.Visibility -ne 'Visible'
            $e.Effects = $(if ($ok) { [Windows.DragDropEffects]::Copy } else { [Windows.DragDropEffects]::None })
            $e.Handled = $true })
    $win.Add_Drop({ param($s, $e) Invoke-Safe 'drop' { $f = @($e.Data.GetData([Windows.DataFormats]::FileDrop)); if ($f.Count -and $script:S.Install -in 'nodisc', 'refused', 'found', 'done' -and $U.PageInstall.IsVisible) { Start-Check $f[0] } } })
    # the place of the key, which does not depend on the keyboard's language; WPF knows it but does not show it
    $script:ScanProperty = [Windows.Input.KeyEventArgs].GetProperty('ScanCode', [Reflection.BindingFlags]'Instance, NonPublic')
    $script:ExtendedProperty = [Windows.Input.KeyEventArgs].GetProperty('IsExtendedKey', [Reflection.BindingFlags]'Instance, NonPublic')
    $win.Add_PreviewKeyDown({ param($s, $e)
            if ($script:S.Asking -and $U.PageControls.IsVisible -and $U.Sheet.Visibility -ne 'Visible') {
                $e.Handled = $true
                if (-not $e.IsRepeat) { Invoke-Safe 'key' { Receive-Key (ConvertTo-GameKey ($script:ScanProperty.GetValue($e, $null)) ($script:ExtendedProperty.GetValue($e, $null))) } }
                return
            }
            if ($e.Key -eq 'Escape' -and $U.Sheet.Visibility -eq 'Visible') { Close-Sheet; $e.Handled = $true }
            if ($e.Key -eq 'Tab' -and ([Windows.Input.Keyboard]::Modifiers -band [Windows.Input.ModifierKeys]::Control) -and $U.Sheet.Visibility -ne 'Visible') {
                $order = 'install', 'play', 'settings', 'controls', 'help'
                $at = 0; for ($i = 0; $i -lt 5; $i++) { if ($U["Tab$($order[$i])"].IsChecked) { $at = $i } }
                $step = $(if ([Windows.Input.Keyboard]::Modifiers -band [Windows.Input.ModifierKeys]::Shift) { 4 } else { 1 })
                Invoke-Safe 'tab key' { Select-Tab $order[($at + $step) % 5] }
                $e.Handled = $true
            } })
    $win.Add_Closing({ param($s, $e)
            if ($script:S.Job -eq 'install') {
                $e.Cancel = $true
                Show-Sheet 'The game is still being installed' 'Closing now stops it.' @(@{ Text = 'Keep going' }, @{ Text = 'Stop and close'; Primary = $true; Action = { Stop-Work; $win.Close() } })
            } })
    $win.Add_Closed({ $timer.Stop(); Stop-Helper; Stop-Work; Clear-Disc })
    $win.Add_ContentRendered({
            Write-LLog 'window shown'
            if ($env:AR_FROM_CMD) {   # the console only matters when something fails: out of the way once the window is up
                try {
                    $api = Add-Type -Namespace AR -Name Win -PassThru -MemberDefinition '[DllImport("kernel32.dll")] public static extern System.IntPtr GetConsoleWindow(); [DllImport("user32.dll")] public static extern bool ShowWindow(System.IntPtr h, int c);'
                    [void]$api::ShowWindow($api::GetConsoleWindow(), 6)
                } catch { Write-LLog "(console not minimised: $($_.Exception.Message))" }
            } })
    [Windows.Threading.Dispatcher]::CurrentDispatcher.add_UnhandledException({ param($s, $a)
            Write-LLog ("ERROR (window): " + $a.Exception.ToString())
            $a.Handled = $true })
    Start-Bobbing
    $timer.Start()
    Invoke-Safe 'version' { Start-AskingVersion }
    if ($env:AR_SMOKE) {   # test only: the window opens far off screen, checks the folder AR_SMOKE, and closes by itself
        $win.WindowStartupLocation = 'Manual'; $win.Left = -32000; $win.Top = -32000; $win.ShowInTaskbar = $false; $win.ShowActivated = $false
        if ($env:AR_SMOKE -ne 'controls') { Start-Check $env:AR_SMOKE }
        $bye = New-Object Windows.Threading.DispatcherTimer
        $bye.Interval = [TimeSpan]::FromSeconds(15)
        $bye.Add_Tick({ $bye.Stop(); Write-LLog "smoke: state $($script:S.Install), real art $($null -ne $U.SkyReal.Source)"; $win.Close() })
        $bye.Start()
        if ($env:AR_SMOKE -eq 'controls') {   # opens the page, waits for the list of devices and presses a key as Windows would report it
            Select-Tab 'controls'
            $try = New-Object Windows.Threading.DispatcherTimer
            $try.Interval = [TimeSpan]::FromSeconds(8)
            $try.Add_Tick({ $try.Stop(); Invoke-Safe 'smoke' {
                        Start-Asking 'Keys' 1
                        $k = New-Object Windows.Input.KeyEventArgs([Windows.Input.Keyboard]::PrimaryDevice, [Windows.PresentationSource]::FromVisual($win), 0, [Windows.Input.Key]::A)
                        $k.RoutedEvent = [Windows.Input.Keyboard]::PreviewKeyDownEvent
                        $script:ScanProperty.SetValue($k, 0x1E, $null)
                        $win.RaiseEvent($k)
                        Write-LLog "smoke: list known $($script:S.Devices.Known), $($script:S.Devices.Pads.Count) gamepads, $($script:S.Devices.Mics.Count) microphones, key_1 is $((Read-Settings $script:P.Settings).key_1), still asking $([bool]$script:S.Asking)" } })
            $try.Start()
        }
    }
    [void]$win.ShowDialog()
    Write-LLog 'launcher closed'
    exit 0
}
catch {
    Write-LLog ("FATAL: $($_.Exception.Message)`r`n" + $_.ScriptStackTrace)
    Show-Fatal ("The launcher stopped with an error.`r`n`r`n$($_.Exception.Message)`r`n`r`nThe log is in: $($script:P.Logs)")
    exit 1
}
