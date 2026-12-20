<#
.SYNOPSIS
    Plays a scripted scene with the packaged server and two clients, records both screens and judges it.

.DESCRIPTION
    Starts the packaged server and clients A and B side by side. One client, the actor, plays a timed
    input script into its game viewport (FINALS_INPUT_SCRIPT); the input then takes the same path as a
    keyboard and mouse would. The other client observes. All three processes log every character once per
    frame (Finals.Trace.Movement), and TestPlay.py compares what the server, the actor and the observer
    saw. The run directory gets the logs, the input script, Both.mp4, Run.json (the conditions and the
    package) and Judgment.json. The exit code is 0 for a pass, 1 for a failure and 2 when the logs do not
    hold enough samples to judge.

    Needs a Development package: the input driver and the trace are not built in Shipping.

    Scenarios (timelines in TestPlay.py):
      Demo   The actor strafes left and right facing the other player, walks backwards, stops, turns 90
             degrees with the mouse, walks forward, then forward-right, and stops.
      Close  The actor moves along the four diagonals in front of the observer, and turns around once close
             to the observer's camera to show the rifle from every side.
      Focus  The actor holds W, and while it runs the observer's window takes the keyboard focus.
      Aim    The actor aims standing still, in all eight directions while running, with quick clicks, and
             together with changes of direction.
      AimFocus  The actor runs and aims, loses the keyboard focus, gets it back and does both again.
      AimPose  The actor looks up and down standing, aiming, running and walking aimed, and while the pose changes.

.EXAMPLE
    ./Scripts/TestPlay.ps1
    ./Scripts/TestPlay.ps1 -Actor B
    ./Scripts/TestPlay.ps1 -NetEmulation Average
    ./Scripts/TestPlay.ps1 -Scenario Focus
    ./Scripts/TestPlay.ps1 -DisablePsoPrecaching
    ./Scripts/TestPlay.ps1 -Scenario Aim -ForceCorrections 0.2
#>
[CmdletBinding()]
param(
    [ValidateSet('Demo', 'Close', 'Focus', 'Aim', 'AimFocus', 'AimPose')][string]$Scenario = 'Demo',
    # The client that plays the input. The other one observes.
    [ValidateSet('A', 'B')][string]$Actor = 'A',
    # Network emulation for the actor's client only. The server and the observer run without.
    [ValidateSet('Off', 'Good', 'Average', 'Bad')][string]$NetEmulation = 'Off',
    # Starts both clients with PSO precaching disabled; see StartClient.ps1.
    [switch]$DisablePsoPrecaching,
    # Share of the moves the server corrects although they are right, so that the client has to replay.
    [ValidateRange(0, 1)][double]$ForceCorrections = 0,
    # Default: Saved\TestPlay\<time>-<Scenario>-<Actor>-<NetEmulation>[-NoPsoPrecaching]
    [string]$OutDir,
    [switch]$NoRecord,
    # Size of each client window. The two windows are placed side by side.
    [ValidateRange(320, 3840)][int]$ResX = 960,
    [ValidateRange(180, 2160)][int]$ResY = 540,
    [ValidateRange(1, 65535)][int]$Port = 7777,
    # Seconds from starting the clients to script second 0. Both clients must have joined by then.
    [ValidateRange(5, 300)][int]$StartDelaySec = 20
)

$ErrorActionPreference = 'Stop'
Import-Module (Join-Path $PSScriptRoot 'FinalsTestCommon.psm1') -Force

$ProjectRoot = (Resolve-Path (Join-Path $PSScriptRoot '..')).Path
$ProjectFile = Join-Path $ProjectRoot 'Finals.uproject'
$Observer = if ($Actor -eq 'A') { 'B' } else { 'A' }
if (-not $OutDir) {
    $OutDir = Join-Path $ProjectRoot ("Saved\TestPlay\{0}-{1}-{2}-{3}{4}" -f (Get-Date -Format 'yyyyMMdd-HHmmss'), $Scenario, $Actor, $NetEmulation,
        $(if ($DisablePsoPrecaching) { '-NoPsoPrecaching' }))
}
New-Item -ItemType Directory -Force -Path $OutDir | Out-Null
$OutDir = (Resolve-Path $OutDir).Path

# Written first, so that a run that hangs or fails to start can still be told apart.
$package = @{}
foreach ($role in 'Server', 'Client') {
    $info = Join-Path $ProjectRoot "Saved\Packages\$role\PackageInfo.txt"
    $package[$role] = if (Test-Path -LiteralPath $info) { @(Get-Content -LiteralPath $info | ForEach-Object { "$_" }) } else { @() }
}
[ordered]@{ Scenario = $Scenario; Actor = $Actor; NetEmulation = $NetEmulation; PsoPrecachingDisabled = [bool]$DisablePsoPrecaching; ForceCorrections = $ForceCorrections
    StartedAt = (Get-Date).ToString('o'); Package = $package } |
    ConvertTo-Json -Depth 4 | Set-Content -LiteralPath (Join-Path $OutDir 'Run.json') -Encoding UTF8

# The engine's own Python runs TestPlay.py, so nothing has to be installed.
$association = (Get-Content -LiteralPath $ProjectFile -Raw | ConvertFrom-Json).EngineAssociation
$engineDir = (Get-ItemProperty -LiteralPath 'HKCU:\Software\Epic Games\Unreal Engine\Builds' -ErrorAction SilentlyContinue).$association
$python = if ($engineDir) { Join-Path $engineDir 'Engine\Binaries\ThirdParty\Python3\3.13\Win64\python.exe' }
if (-not $python -or -not (Test-Path -LiteralPath $python)) { throw "The engine's Python was not found (engine '$association')." }
$judge = Join-Path $PSScriptRoot 'TestPlay.py'
$record = -not $NoRecord -and [bool](Get-Command ffmpeg -ErrorAction SilentlyContinue)
if (-not $NoRecord -and -not $record) { Write-Warning 'ffmpeg not found; recording is skipped.' }

Add-Type -TypeDefinition @'
using System;
using System.Runtime.InteropServices;
public static class FinalsWindow {
    [StructLayout(LayoutKind.Sequential)] public struct RECT { public int Left, Top, Right, Bottom; }
    [StructLayout(LayoutKind.Sequential)] public struct POINT { public int X, Y; }
    [DllImport("user32.dll")] public static extern bool SetProcessDPIAware();
    [DllImport("user32.dll")] public static extern bool GetClientRect(IntPtr hWnd, out RECT rect);
    [DllImport("user32.dll")] public static extern bool ClientToScreen(IntPtr hWnd, ref POINT point);
    [DllImport("user32.dll")] public static extern bool SetForegroundWindow(IntPtr hWnd);
    [DllImport("user32.dll")] public static extern IntPtr GetForegroundWindow();
    [DllImport("user32.dll")] public static extern uint GetWindowThreadProcessId(IntPtr hWnd, out uint processId);
    [DllImport("user32.dll")] public static extern bool AttachThreadInput(uint attach, uint attachTo, bool doAttach);
    [DllImport("user32.dll")] public static extern bool BringWindowToTop(IntPtr hWnd);
    [DllImport("kernel32.dll")] public static extern uint GetCurrentThreadId();
}
'@
[void][FinalsWindow]::SetProcessDPIAware()

# Same clock as FPlatformTime::Seconds() in the game: the performance counter plus the engine's offset.
function Get-PlatformSeconds { [Diagnostics.Stopwatch]::GetTimestamp() / [double][Diagnostics.Stopwatch]::Frequency + 16777216.0 }

function Get-ClientArea([Diagnostics.Process]$Process) {
    $Process.Refresh()
    $handle = $Process.MainWindowHandle
    if ($handle -eq [IntPtr]::Zero) { return $null }
    $rect = New-Object FinalsWindow+RECT
    $origin = New-Object FinalsWindow+POINT
    [void][FinalsWindow]::GetClientRect($handle, [ref]$rect)
    [void][FinalsWindow]::ClientToScreen($handle, [ref]$origin)
    [pscustomobject]@{ Handle = $handle; X = $origin.X; Y = $origin.Y; Width = $rect.Right; Height = $rect.Bottom }
}

# Gives a window the keyboard focus, as clicking on it would. Windows lets only the foreground thread
# move the foreground, so this thread shares input state with it for the call. No key is sent: a key
# event would reach the game window that has the focus.
# Returns the process that has the focus afterwards. Windows hands it over asynchronously and reports no
# foreground window meanwhile (10-25 ms seen), so this waits for the handover, at most 0.5 s.
function Set-Foreground([IntPtr]$Handle) {
    $pid0 = [uint32]0
    $foregroundThread = [FinalsWindow]::GetWindowThreadProcessId([FinalsWindow]::GetForegroundWindow(), [ref]$pid0)
    $thisThread = [FinalsWindow]::GetCurrentThreadId()
    $attached = $foregroundThread -ne $thisThread -and [FinalsWindow]::AttachThreadInput($thisThread, $foregroundThread, $true)
    try {
        [void][FinalsWindow]::BringWindowToTop($Handle)
        [void][FinalsWindow]::SetForegroundWindow($Handle)
    }
    finally {
        if ($attached) { [void][FinalsWindow]::AttachThreadInput($thisThread, $foregroundThread, $false) }
    }
    $target = [uint32]0
    [void][FinalsWindow]::GetWindowThreadProcessId($Handle, [ref]$target)
    $wait = [Diagnostics.Stopwatch]::StartNew()
    while ((Get-ForegroundProcessId) -ne $target -and $wait.ElapsedMilliseconds -lt 500) { Start-Sleep -Milliseconds 5 }
    Get-ForegroundProcessId
}

function Get-ForegroundProcessId {
    $processId = [uint32]0
    [void][FinalsWindow]::GetWindowThreadProcessId([FinalsWindow]::GetForegroundWindow(), [ref]$processId)
    [int]$processId
}

$started = @()
$ffmpeg = $null
$exitCode = 1
try {
    $trace = 'Finals.Trace.Movement 1'
    $started += & (Join-Path $PSScriptRoot 'StartServer.ps1') -Port $Port -LogPath (Join-Path $OutDir 'Server.log') `
        -ExecCmds $trace, 'p.NetShowCorrections 1', "p.NetForceClientAdjustmentPercent $($ForceCorrections.ToString([cultureinfo]::InvariantCulture))"
    $serverLog = Join-Path $OutDir 'Server.log'
    $listening = Wait-FinalsJudgment -TimeoutSec 60 -Process $started[0] -Judge {
        Test-FinalsServerListening -ServerLog (Read-FinalsLog -Path $serverLog) -Port $Port }
    if ($listening.Status -ne 'Pass') { throw "Server did not start: $($listening.Reason)" }

    $startUnixMs = [DateTimeOffset]::UtcNow.ToUnixTimeMilliseconds() + $StartDelaySec * 1000
    $inputScript = Join-Path $OutDir "Input-$Actor.txt"
    & $python $judge script --scenario $Scenario --start-unix-ms $startUnixMs --out $inputScript
    if ($LASTEXITCODE -ne 0) { throw 'Could not write the input script.' }

    $clients = @{}
    foreach ($name in 'A', 'B') {
        $isActor = $name -eq $Actor
        $env:FINALS_INPUT_SCRIPT = if ($isActor) { $inputScript } else { $null }
        $clients[$name] = & (Join-Path $PSScriptRoot 'StartClient.ps1') -Address "127.0.0.1:$Port" -Name $name `
            -NetEmulation $(if ($isActor) { $NetEmulation } else { 'Off' }) -LogPath (Join-Path $OutDir "$name.log") `
            -ResX $ResX -ResY $ResY -WinX $(if ($name -eq 'A') { 0 } else { $ResX }) -WinY 60 `
            -ExecCmds $(if ($ForceCorrections) { $trace, 'log LogNetPlayerMovement Verbose' } else { $trace }) `
            -DisablePsoPrecaching:$DisablePsoPrecaching
        $env:FINALS_INPUT_SCRIPT = $null
        $started += $clients[$name]
    }

    # Both players must have joined before the script starts.
    $deadline = [DateTimeOffset]::FromUnixTimeMilliseconds($startUnixMs - 2000).LocalDateTime
    do {
        Start-Sleep -Milliseconds 500
        $joined = @(Select-String -LiteralPath $serverLog -Pattern 'LogFinalsGameMode: Possessed:' -ErrorAction SilentlyContinue).Count
    } while ($joined -lt 2 -and (Get-Date) -lt $deadline)
    if ($joined -lt 2) { throw "Only $joined of 2 players joined within $StartDelaySec s. Raise -StartDelaySec." }

    $endSec = @{ Demo = 16.0; Close = 16.0; Focus = 5.0; Aim = 39.0; AimFocus = 6.0; AimPose = 25.0 }[$Scenario]
    $areas = @{ A = Get-ClientArea $clients['A']; B = Get-ClientArea $clients['B'] }
    if ($record -and $areas['A'] -and $areas['B']) {
        # One video with both screens: the union of the two client areas, nothing else of the desktop.
        $left = [Math]::Min($areas['A'].X, $areas['B'].X); $top = [Math]::Min($areas['A'].Y, $areas['B'].Y)
        $right = [Math]::Max($areas['A'].X + $areas['A'].Width, $areas['B'].X + $areas['B'].Width)
        $bottom = [Math]::Max($areas['A'].Y + $areas['A'].Height, $areas['B'].Y + $areas['B'].Height)
        $width = ($right - $left) -band -2; $height = ($bottom - $top) -band -2
        $toStart = ($startUnixMs - [DateTimeOffset]::UtcNow.ToUnixTimeMilliseconds()) / 1000.0
        $duration = [Math]::Ceiling($toStart + $endSec + 3)
        $ffmpeg = Start-Process ffmpeg -PassThru -WindowStyle Hidden -RedirectStandardError (Join-Path $OutDir 'ffmpeg.log') -ArgumentList @(
            '-y', '-f', 'lavfi', '-i', "ddagrab=framerate=30:offset_x=${left}:offset_y=${top}:video_size=${width}x${height}:draw_mouse=0",
            '-vf', 'hwdownload,format=bgra', '-c:v', 'libx264', '-preset', 'veryfast', '-pix_fmt', 'yuv420p', '-t', $duration,
            "`"$(Join-Path $OutDir 'Both.mp4')`"")
        Write-Host ("Recording {0}x{1} at {2},{3} for {4} s (script second 0 is {5:0.0} s into the video)" -f $width, $height, $left, $top, $duration, $toStart)
    }

    $focus = @{}
    function Wait-ScriptTime([double]$Seconds) {
        $ms = $startUnixMs + $Seconds * 1000 - [DateTimeOffset]::UtcNow.ToUnixTimeMilliseconds()
        if ($ms -gt 0) { Start-Sleep -Milliseconds $ms }
    }
    if ($Scenario -eq 'Focus') {
        # The actor's window has the focus while W goes down, then the observer's window takes it.
        Wait-ScriptTime -1.0
        $focus.actor_foreground_before = (Set-Foreground $areas[$Actor].Handle) -eq $clients[$Actor].Id
        # The actor runs into the observer's character at about 1.4 s. The switch has to come more than
        # FOCUS_STOP_SEC (0.5 s) before that: otherwise a key that stays down would look released.
        Wait-ScriptTime 0.7
        $focus.switch_platform = Get-PlatformSeconds
        $focus.observer_foreground_after = (Set-Foreground $areas[$Observer].Handle) -eq $clients[$Observer].Id
        Wait-ScriptTime 4.5
        $focus.observer_foreground_at_end = (Get-ForegroundProcessId) -eq $clients[$Observer].Id
    }
    if ($Scenario -eq 'AimFocus') {
        # The actor, 8 m from the other character, would run into it at about 2.3 s.
        Wait-ScriptTime -1.0
        $focus.actor_foreground_before = (Set-Foreground $areas[$Actor].Handle) -eq $clients[$Actor].Id
        Wait-ScriptTime 1.2
        $focus.switch_platform = Get-PlatformSeconds
        $focus.observer_foreground_after = (Set-Foreground $areas[$Observer].Handle) -eq $clients[$Observer].Id
        Wait-ScriptTime 3.0
        $focus.back_platform = Get-PlatformSeconds
        $focus.actor_foreground_again = (Set-Foreground $areas[$Actor].Handle) -eq $clients[$Actor].Id
    }
    Wait-ScriptTime ($endSec + 2.5)
    if ($ffmpeg) { [void]$ffmpeg.WaitForExit(15000) }
    $focus | ConvertTo-Json | Set-Content -LiteralPath (Join-Path $OutDir 'Focus.json') -Encoding UTF8
}
finally {
    Stop-FinalsProcess -Process ($started | Select-Object -Skip 1)
    Stop-FinalsProcess -Process ($started | Select-Object -First 1)
    if ($ffmpeg -and -not $ffmpeg.HasExited) { $ffmpeg.Kill() }
}

$judgeArgs = @('--dir', $OutDir, '--scenario', $Scenario, '--actor', $Actor, '--net-emulation', $NetEmulation,
    '--focus-file', (Join-Path $OutDir 'Focus.json'))
if ($DisablePsoPrecaching) { $judgeArgs += '--pso-precaching-disabled' }
if ($ForceCorrections) { $judgeArgs += '--forced-corrections', $ForceCorrections.ToString([cultureinfo]::InvariantCulture) }
& $python $judge judge @judgeArgs
$exitCode = $LASTEXITCODE
Write-Host "Run directory: $OutDir"
exit $exitCode
