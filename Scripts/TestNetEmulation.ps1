<#
.SYNOPSIS
    Checks that each network emulation profile is applied to the NetDriver of a packaged client.

.DESCRIPTION
    Starts one dedicated server, then one client per profile (Off, Good, Average, Bad), one after the
    other. Each client starts with -PktEmulationProfile=<Profile> and logs its statistics once per second
    (finals.NetStats.Log 1). The script waits until the client has joined and logged at least one NetStats
    line, stops the client, and compares every NetStats line of its log with the settings expected below:
    Profile=<Profile>, the delay ranges and loss rates in Emu=[...], and no other setting in Other=[...].
    A profile fails when its client does not join, when no NetStats line is logged within 30 seconds of
    the join, or when any line differs. Lines written while the client is being stopped do not make up
    for a failed wait. The server runs without emulation; when it exits, the remaining profiles are not run.

    The expected settings are defined in this script, not read from the package, and are compared with
    Config/DefaultEngine.ini before anything starts.

    The measured RTT, jitter, loss and packet rates are not judged. PASS means that the settings were
    applied, not that the delay, jitter or loss they cause was measured.

    Exit code: 0 when every profile connected and had the expected settings applied, 1 otherwise.
    Each run writes Server.log and Client-<Profile>.log to Saved\Logs\EmulationTest\<time>_<id>.

.EXAMPLE
    ./Scripts/TestNetEmulation.ps1
    ./Scripts/TestNetEmulation.ps1 -Port 7778 -ConnectTimeoutSec 60
#>
# CmdletBinding rejects parameters this script does not have, instead of ignoring them.
[CmdletBinding()]
param(
    [ValidateRange(1, 65535)][int]$Port = 7777,
    # Applies to each wait: the server starting to listen, then each client joining.
    [ValidateRange(1, 3600)][int]$ConnectTimeoutSec = 120
)

$ErrorActionPreference = 'Stop'
Import-Module (Join-Path $PSScriptRoot 'FinalsTestCommon.psm1') -Force

$ProjectRoot = (Resolve-Path (Join-Path $PSScriptRoot '..')).Path

# Time for a joined client to log its first statistics. The engine measures the connection once per second
# and the client logs once per second.
$StatsTimeoutSec = 30

# --- Expected settings ---------------------------------------------------------------------------
# The settings NetStats prints in Emu=[Out=<PktLagMin>-<PktLagMax> In=<PktIncomingLagMin>-<PktIncomingLagMax>
# Loss=<PktLoss>/<PktIncomingLoss>], in that order. Delay in ms, loss in percent; Out = sent by the client,
# In = received. Every other packet simulation setting is expected to be 0, which NetStats shows as an
# empty Other=[]. Off is the state after the engine resets every setting.
# If a profile is changed on purpose, change it here as well.
$EmuFields = @('PktLagMin', 'PktLagMax', 'PktIncomingLagMin', 'PktIncomingLagMax', 'PktLoss', 'PktIncomingLoss')
$Expected = [ordered]@{
    Off     = @{ PktLagMin = 0;  PktLagMax = 0;   PktIncomingLagMin = 0;  PktIncomingLagMax = 0;   PktLoss = 0; PktIncomingLoss = 0 }
    Good    = @{ PktLagMin = 15; PktLagMax = 15;  PktIncomingLagMin = 15; PktIncomingLagMax = 15;  PktLoss = 0; PktIncomingLoss = 0 }
    Average = @{ PktLagMin = 45; PktLagMax = 55;  PktIncomingLagMin = 45; PktIncomingLagMax = 55;  PktLoss = 1; PktIncomingLoss = 1 }
    Bad     = @{ PktLagMin = 88; PktLagMax = 112; PktIncomingLagMin = 88; PktIncomingLagMax = 112; PktLoss = 5; PktIncomingLoss = 5 }
}

function Test-ProjectEmulationConfig {
    <#
    Compares the [PacketSimulationProfile.<Name>] sections of Config/DefaultEngine.ini with the expected
    settings and returns one message per problem. Only what the file states is checked; the engine's own
    configuration is not read. The client's log shows the settings actually applied.
    #>
    param([Parameter(Mandatory)][AllowEmptyString()][string]$IniText, [Parameter(Mandatory)][string[]]$ProfileNames)

    $sections = @{}
    $problems = @()
    $section = $null
    foreach ($raw in ($IniText -split '\r?\n')) {
        $line = $raw.Trim()
        if (-not $line -or $line.StartsWith(';') -or $line.StartsWith('#')) { continue }
        if ($line -match '^\[(?<name>[^\]]+)\]$') {
            $section = $Matches['name']
            if ($section -like 'PacketSimulationProfile.*' -and -not $sections.ContainsKey($section)) { $sections[$section] = @{} }
            continue
        }
        if (-not $section -or $section -notlike 'PacketSimulationProfile.*') { continue }

        $where = "[$section] '$line'"
        # +Key, -Key, .Key, !Key and the one-line struct form change how the engine reads values.
        if ($line -notmatch '^(?<key>[A-Za-z_]\w*)\s*=\s*(?<value>-?\d+)$' -or $Matches['key'] -eq 'PacketSimulationSettings') {
            $problems += "${where}: not a plain Name=<integer> line"; continue
        }
        if ($sections[$section].ContainsKey($Matches['key'])) { $problems += "${where}: set more than once"; continue }
        $sections[$section][$Matches['key']] = [int]$Matches['value']
    }

    foreach ($profileName in $ProfileNames) {
        $name = "PacketSimulationProfile.$profileName"
        if (-not $sections.ContainsKey($name)) { $problems += "[$name] is missing"; continue }
        foreach ($key in $sections[$name].Keys) {
            $want = if ($EmuFields -contains $key) { $Expected[$profileName][$key] } else { 0 }
            if ($sections[$name][$key] -ne $want) { $problems += "[$name] $key=$($sections[$name][$key]), expected $want" }
        }
        foreach ($key in $EmuFields) {
            if ($Expected[$profileName][$key] -ne 0 -and -not $sections[$name].ContainsKey($key)) {
                $problems += "[$name] does not set $key (expected $($Expected[$profileName][$key]))"
            }
        }
    }
    $problems
}

# --- NetStats ------------------------------------------------------------------------------------
# Written by UFinalsNetStatsSubsystem::LogStats (Source/FinalsGame/Debug/FinalsNetStatsSubsystem.cpp):
# NetStats Profile=Bad Emu=[Out=88-112 In=88-112 Loss=5/5] Other=[] RttMs=... (measured values, not read)

$NetStatsLinePattern = '(?m)^\[[^\]\r\n]*\]\[ *\d+\]LogFinalsNet: (?<body>NetStats [^\r\n]*)'
$NetStatsBodyPattern = '^NetStats Profile=(?<profile>\S+) Emu=\[Out=(?<PktLagMin>\d+)-(?<PktLagMax>\d+) In=(?<PktIncomingLagMin>\d+)-(?<PktIncomingLagMax>\d+) Loss=(?<PktLoss>\d+)/(?<PktIncomingLoss>\d+)\] Other=\[(?<other>[^\]]*)\] RttMs='

function Read-NetStats {
    <# The settings in every NetStats line of a client log. Lines in another format are returned apart. #>
    param([Parameter(Mandatory)][AllowEmptyString()][string]$Text)
    $lines = @()
    $unparsed = @()
    foreach ($line in [regex]::Matches($Text, $NetStatsLinePattern)) {
        $body = $line.Groups['body'].Value
        $m = [regex]::Match($body, $NetStatsBodyPattern)
        $other = @($m.Groups['other'].Value -split ' ' | Where-Object { $_ })
        if (-not $m.Success -or @($other | Where-Object { $_ -notmatch '^\w+=-?\d+$' }).Count) { $unparsed += $body; continue }

        $settings = [ordered]@{}
        foreach ($field in $EmuFields) { $settings[$field] = [int]$m.Groups[$field].Value }
        foreach ($token in $other) { $name, $value = $token -split '='; $settings[$name] = [int]$value }
        $lines += [pscustomobject]@{ Profile = $m.Groups['profile'].Value; Settings = $settings }
    }
    [pscustomobject]@{ Lines = $lines; Unparsed = $unparsed }
}

function Compare-NetStats {
    <#
    Compares every NetStats line with the expected settings of a profile. Returns one entry per
    difference, with the number of lines that show it; none when every line matches.
    #>
    param([Parameter(Mandatory)][string]$ProfileName, [object[]]$Lines)
    $found = [ordered]@{}
    foreach ($line in $Lines) {
        $differences = @()
        if ($line.Profile -ne $ProfileName) { $differences += , @('Profile', $ProfileName, $line.Profile) }
        foreach ($name in $line.Settings.Keys) {
            $want = if ($EmuFields -contains $name) { $Expected[$ProfileName][$name] } else { 0 }
            if ($line.Settings[$name] -ne $want) { $differences += , @($name, $want, $line.Settings[$name]) }
        }
        foreach ($d in $differences) {
            $key = $d -join '|'
            if (-not $found.Contains($key)) { $found[$key] = [pscustomobject]@{ Setting = $d[0]; Expected = "$($d[1])"; Actual = "$($d[2])"; Lines = 0 } }
            $found[$key].Lines++
        }
    }
    @($found.Values)
}

function Get-NetStatsReadiness {
    <# Pending until the client has logged a NetStats line. #>
    param([AllowEmptyString()][string]$ClientLog)
    if ($ClientLog -match $NetStatsLinePattern) { return New-FinalsResult Pass 'NetStats' 'client logged its statistics' }
    New-FinalsResult Pending 'NetStats' 'no NetStats line yet'
}

# --- Run -----------------------------------------------------------------------------------------

Write-Host 'Network Emulation Profile Test'
Write-Host ''

# Precheck: nothing is started when one of these fails.
$precheck = $null
try {
    $null = Get-FinalsExe -Role Server
    $null = Get-FinalsExe -Role Client
    $iniPath = Join-Path $ProjectRoot 'Config\DefaultEngine.ini'
    if (-not (Test-Path -LiteralPath $iniPath -PathType Leaf)) { throw "Missing $iniPath" }
    $configProblems = @(Test-ProjectEmulationConfig -IniText (Read-FinalsLog $iniPath) -ProfileNames @($Expected.Keys | Where-Object { $_ -ne 'Off' }))
    if ($configProblems) {
        $precheck = New-FinalsResult Fail 'Precheck' ('Config/DefaultEngine.ini differs from the expected settings: ' + ($configProblems -join '; ')) 'ConfigMismatch'
    }
    elseif ($owner = Get-FinalsPortOwner -Port $Port) {
        $precheck = New-FinalsResult Fail 'Precheck' $owner 'PortConflict'
    }
}
catch { $precheck = New-FinalsResult Fail 'Precheck' "$_" 'LaunchError' }
if ($precheck) {
    Write-FinalsResult $precheck
    Write-Host 'Result: FAIL (nothing was started)'
    exit 1
}

$logDir = New-FinalsLogDirectory -Folder 'EmulationTest'
$serverLog = Join-Path $logDir 'Server.log'
$results = foreach ($profileName in $Expected.Keys) {
    [pscustomobject]@{ Profile = $profileName; Connection = 'NOT RUN'; Settings = 'NOT RUN'; Detail = ''; Mismatches = @() }
}

$server = $null
$client = $null
$serverResult = $null
try {
    $server = & (Join-Path $PSScriptRoot 'StartServer.ps1') -Port $Port -LogPath $serverLog
    $serverResult = Wait-FinalsJudgment -TimeoutSec $ConnectTimeoutSec -Process $server -Judge {
        Test-FinalsServerListening -ServerLog (Read-FinalsLog $serverLog) -Port $Port
    }
    Write-FinalsResult $serverResult

    foreach ($result in $results) {
        if ($serverResult.Status -ne 'Pass') { break }
        if ($server.HasExited) {
            $serverResult = New-FinalsResult Fail 'Server' "server exited (exit code $($server.ExitCode)); the remaining profiles were not run" 'ProcessExited'
            break
        }

        $profileName = $result.Profile
        $clientLog = Join-Path $logDir "Client-$profileName.log"
        # Join lines before this point belong to the clients before this one.
        $serverLogStart = (Read-FinalsLog $serverLog).Length
        $run = $null
        try {
            $client = & (Join-Path $PSScriptRoot 'StartClient.ps1') -Address "127.0.0.1:$Port" -Name $profileName `
                -NetEmulation $profileName -LogPath $clientLog -ExecCmds 'finals.NetStats.Log 1'
            $run = Wait-FinalsJudgment -TimeoutSec $ConnectTimeoutSec -Process $server, $client -Judge {
                Test-FinalsConnection -ServerLog (Read-FinalsLog $serverLog) -ClientLog (Read-FinalsLog $clientLog) -Port $Port -ServerLogStart $serverLogStart
            }
            $result.Connection = $run.Status.ToUpper()
            if ($run.Status -eq 'Pass') {
                $run = Wait-FinalsJudgment -TimeoutSec $StatsTimeoutSec -Process $server, $client -Judge {
                    Get-NetStatsReadiness -ClientLog (Read-FinalsLog $clientLog)
                }
            }
        }
        catch { $run = New-FinalsResult Fail 'StartClient' "$_" 'LaunchError'; $result.Connection = 'FAIL' }
        finally {
            # Stopping the client also flushes the rest of its log.
            Stop-FinalsProcess -Process $client
            $client = $null
        }

        # Every NetStats line counts, including the ones written after the first.
        $stats = Read-NetStats -Text (Read-FinalsLog $clientLog)
        if ($result.Connection -ne 'PASS') {
            $result.Detail = "$($run.Kind) $($run.Reason)".Trim()
        }
        elseif ($run.Status -ne 'Pass') {
            # After a join, $run is the NetStats wait. Lines the client wrote while it was being stopped do
            # not make up for a wait that timed out or ended with an exit.
            $result.Settings = 'FAIL'
            $result.Detail = "waiting for NetStats: $($run.Kind) $($run.Reason)".Trim()
        }
        elseif ($stats.Unparsed.Count -gt 0) {
            $result.Settings = 'FAIL'
            $result.Detail = "NetStats line in an unexpected format: $($stats.Unparsed[0])"
        }
        elseif ($stats.Lines.Count -eq 0) {
            $result.Settings = 'FAIL'
            $result.Detail = 'no NetStats line in the client log'
        }
        else {
            $result.Mismatches = @(Compare-NetStats -ProfileName $profileName -Lines $stats.Lines)
            $result.Settings = if ($result.Mismatches.Count) { 'FAIL' } else { 'PASS' }
            $result.Detail = "$($stats.Lines.Count) NetStats line(s) checked"
        }
        Write-Host ("{0}: connection {1}, settings {2}. {3}" -f $profileName, $result.Connection, $result.Settings, $result.Detail)
    }
}
catch {
    $serverResult = New-FinalsResult Fail 'StartServer' "$_" 'LaunchError'
}
finally {
    # A client is still set only if the loop stopped while it ran.
    Stop-FinalsProcess -Process $client, $server
}

# --- Report --------------------------------------------------------------------------------------

Write-Host ''
if ($serverResult.Status -ne 'Pass') { Write-FinalsResult $serverResult; Write-Host '' }
Write-Host ('{0,-10} {1,-13} {2,-11} {3}' -f 'Profile', 'Connection', 'Settings', 'Result')
Write-Host ('-' * 43)
foreach ($r in $results) {
    $verdict = if ($r.Connection -eq 'PASS' -and $r.Settings -eq 'PASS') { 'PASS' } elseif ($r.Connection -eq 'NOT RUN') { 'NOT RUN' } else { 'FAIL' }
    $color = switch ($verdict) { 'PASS' { 'Green' } 'FAIL' { 'Red' } default { 'Yellow' } }
    Write-Host ('{0,-10} {1,-13} {2,-11} {3}' -f $r.Profile, $r.Connection, $r.Settings, $verdict) -ForegroundColor $color
}

foreach ($r in @($results | Where-Object { $_.Connection -eq 'FAIL' -or $_.Settings -eq 'FAIL' })) {
    Write-Host ''
    Write-Host "[FAIL] $($r.Profile): $($r.Detail)" -ForegroundColor Red
    if ($r.Mismatches.Count) {
        Write-Host ('  {0,-28} {1,-10} {2,-10} {3}' -f 'Setting', 'Expected', 'Actual', 'Lines')
        foreach ($m in $r.Mismatches) { Write-Host ('  {0,-28} {1,-10} {2,-10} {3}' -f $m.Setting, $m.Expected, $m.Actual, $m.Lines) }
    }
}

$passed = $serverResult.Status -eq 'Pass' -and -not ($results | Where-Object { $_.Connection -ne 'PASS' -or $_.Settings -ne 'PASS' })
Write-Host ''
Write-Host ('Result: {0}' -f $(if ($passed) { 'PASS' } else { 'FAIL' })) -ForegroundColor $(if ($passed) { 'Green' } else { 'Red' })
Write-Host "Logs: $logDir"
exit ([int](-not $passed))
