<#
.SYNOPSIS
    Runs one packaged server and one client through a timetable of network emulation profiles, checks the
    run and the applied settings, and aggregates the network statistics per segment and per profile.

.DESCRIPTION
    The client gets the timetable at startup through -ExecCmds:

        finals.Net.EmulationSchedule <SegmentSec> Off Good Off Average Off Bad Off ...

    UFinalsNetStatsSubsystem starts it once the client has joined, switches the profile every SegmentSec
    and logs the settings it applied (NetEmuSchedule Seg=N) and the connection statistics once per
    second (NetStats ... Seg=N). Every profile segment sits between two Off segments, so its values are
    compared with the Off segments measured moments before and after it. Emulation runs on the client
    only; the server runs without it.

    Three areas are reported separately:
      Execution       the processes ran, the client joined, the schedule ran as requested and complete,
                      and every segment has enough samples.
      Configuration   every segment applied exactly the settings this script expects. They are defined
                      below, independently of the package, and compared field by field with the logs.
      Network Effect  measured and aggregated, but NOT judged: the pass criteria are set in Step 5-6.

    Exit code: 0 when Execution and Configuration pass, 1 otherwise. Exit code 0 does NOT mean that the
    emulation produced the expected network effect.

    Each run writes Server.log, Client.log and Result.json to Saved\Logs\EmulationTest\<time>_<id>.
    Requires a package built with UFinalsNetStatsSubsystem and the profiles in Config/DefaultEngine.ini.

.PARAMETER NetEmulation
    Profiles to test, each between two Off segments. Off is the baseline and cannot be listed.
.PARAMETER Rounds
    Number of times the profile list is repeated.
.PARAMETER SegmentSec
    Length of each segment in seconds.
.PARAMETER SettleSec
    Seconds at the start of each segment that are left out of the statistics.
.PARAMETER Port
    UDP port of the server.
.PARAMETER ConnectTimeoutSec
    Applies to each wait: the server starting to listen, then the client joining.

.EXAMPLE
    ./Scripts/TestNetEmulation.ps1
    ./Scripts/TestNetEmulation.ps1 -NetEmulation Bad
    ./Scripts/TestNetEmulation.ps1 -NetEmulation Good,Average
    ./Scripts/TestNetEmulation.ps1 -Rounds 2 -SegmentSec 20 -SettleSec 5
#>
param(
    [ValidateNotNullOrEmpty()][ValidateSet('Good', 'Average', 'Bad')][string[]]$NetEmulation = @('Good', 'Average', 'Bad'),
    [ValidateRange(1, 100)][int]$Rounds = 4,
    [ValidateRange(1, 600)][int]$SegmentSec = 15,
    [ValidateRange(0, 599)][int]$SettleSec = 4,
    [ValidateRange(1, 65535)][int]$Port = 7777,
    [ValidateRange(1, 3600)][int]$ConnectTimeoutSec = 120
)

$ErrorActionPreference = 'Stop'
Import-Module (Join-Path $PSScriptRoot 'FinalsTestCommon.psm1') -Force

$ProjectRoot = (Resolve-Path (Join-Path $PSScriptRoot '..')).Path
$Inv = [System.Globalization.CultureInfo]::InvariantCulture

# --- Test constants ------------------------------------------------------------------------------

# Shortest settled part of a segment. With fewer seconds the sample count below drops under 3.
$MinSettledSec = 5
# NetStats is logged once per second. A settled window of W seconds normally holds about W samples; one
# can be lost at each end (the first statistics period after a switch, the line that races the next
# switch), so W - 2 are required.
$SampleShortfall = 2
# Largest allowed time without a sample inside a settled window (also from its start to the first sample
# and from the last sample to its end). A gap above 2.5 s means two or more 1 s logs were missed in a row:
# the game thread stalled or the connection stopped delivering statistics.
$MaxSampleGapSec = 2.5
# The C++ schedule switches on a 0.05 s ticker, so a segment that ends far from SegmentSec is reported.
$SegmentLengthToleranceSec = 1.0
# -ExecCmds runs on the first frame, before the client joins, so the schedule is registered by then.
$ScheduleRegisterGraceSec = 10

# --- Expected settings ---------------------------------------------------------------------------
# The FPacketSimulationSettings fields, in declaration order (Engine/Classes/Engine/NetDriver.h). They are
# all logged by NetEmuSchedule Seg=N. NetEmulation.Off resets every field to 0, and a profile resets them
# to 0 before reading its section (FPacketSimulationSettings::LoadEmulationProfile).
$SettingNames = @(
    'PktLoss', 'PktLossMaxSize', 'PktLossMinSize', 'PktOrder', 'PktDup', 'PktLag', 'PktLagVariance',
    'PktLagMin', 'PktLagMax', 'PktIncomingLagMin', 'PktIncomingLagMax', 'PktIncomingLoss', 'PktJitter',
    'PktFrameDelay', 'PktIncomingFrameDelay', 'PktBufferBloatInMS', 'PktIncomingBufferBloatInMS'
)
# The agreed network conditions, defined here on purpose instead of read from the package. Only the fields
# that differ from 0 are listed. Lag in ms per direction (PktLag* = sent, PktIncomingLag* = received),
# loss in percent per direction. If a profile is changed on purpose, review these values and the network
# effect criteria together.
$ProfileChanges = [ordered]@{
    Off     = @{}
    Good    = @{ PktLagMin = 15; PktLagMax = 15; PktIncomingLagMin = 15; PktIncomingLagMax = 15 }
    Average = @{ PktLagMin = 45; PktLagMax = 55; PktIncomingLagMin = 45; PktIncomingLagMax = 55; PktLoss = 1; PktIncomingLoss = 1 }
    Bad     = @{ PktLagMin = 88; PktLagMax = 112; PktIncomingLagMin = 88; PktIncomingLagMax = 112; PktLoss = 5; PktIncomingLoss = 5 }
}
# Fields that NetStats prints in Emu=[...]; the other non-zero fields appear in Other=[...].
$EmuFieldNames = @('PktLagMin', 'PktLagMax', 'PktIncomingLagMin', 'PktIncomingLagMax', 'PktLoss', 'PktIncomingLoss')

function Get-ExpectedSettings {
    param([Parameter(Mandatory)][string]$ProfileName)
    $settings = [ordered]@{}
    foreach ($name in $SettingNames) { $settings[$name] = 0 }
    foreach ($name in $ProfileChanges[$ProfileName].Keys) { $settings[$name] = $ProfileChanges[$ProfileName][$name] }
    $settings
}

function Format-EmuSummary {
    <# The Emu=[...] text that NetStats prints for these settings. #>
    param([Parameter(Mandatory)]$Settings)
    'Out={0}-{1} In={2}-{3} Loss={4}/{5}' -f $Settings['PktLagMin'], $Settings['PktLagMax'],
        $Settings['PktIncomingLagMin'], $Settings['PktIncomingLagMax'], $Settings['PktLoss'], $Settings['PktIncomingLoss']
}

function Get-OtherSettings {
    <# The non-zero settings outside Emu=[...], which NetStats prints in Other=[...]. #>
    param([Parameter(Mandatory)]$Settings)
    $other = [ordered]@{}
    foreach ($name in $SettingNames) {
        if ($EmuFieldNames -notcontains $name -and $Settings[$name] -ne 0) { $other[$name] = $Settings[$name] }
    }
    $other
}

function Format-Settings {
    param($Settings)
    if (-not $Settings -or $Settings.Count -eq 0) { return '' }
    (@($Settings.Keys) | ForEach-Object { "$_=$($Settings[$_])" }) -join ' '
}

function Test-ProjectEmulationConfig {
    <#
    Compares the [PacketSimulationProfile.<Name>] sections of the project's DefaultEngine.ini with the
    expected settings. Returns one message per problem. Only what the file states can be checked: a field
    it leaves out may still come from the engine's BaseEngine.ini, which is not read here; the run checks
    all fields as applied.
    #>
    param([Parameter(Mandatory)][AllowEmptyString()][string]$IniText, [Parameter(Mandatory)][string[]]$ProfileNames)

    $sections = @{}
    $problems = New-Object System.Collections.Generic.List[string]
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
        if ($line -notmatch '^(?<key>[A-Za-z_]\w*)\s*=\s*(?<value>.*)$') {
            # +Key, -Key, .Key, !Key and other forms change how the engine merges values; not interpreted here.
            $problems.Add("${where}: unsupported syntax"); continue
        }
        $key = $Matches['key']; $valueText = $Matches['value']
        if ($key -eq 'PacketSimulationSettings') { $problems.Add("${where}: the one-line struct form is not supported"); continue }
        if ($SettingNames -notcontains $key) { $problems.Add("${where}: unknown setting"); continue }
        $value = 0
        if (-not [int]::TryParse($valueText, [System.Globalization.NumberStyles]::Integer, $Inv, [ref]$value)) {
            $problems.Add("${where}: not an integer"); continue
        }
        if ($sections[$section].ContainsKey($key)) { $problems.Add("${where}: $key is set more than once"); continue }
        $sections[$section][$key] = $value
    }

    foreach ($profileName in $ProfileNames) {
        $name = "PacketSimulationProfile.$profileName"
        if (-not $sections.ContainsKey($name)) { $problems.Add("[$name] is missing"); continue }
        $expected = Get-ExpectedSettings $profileName
        foreach ($key in $sections[$name].Keys) {
            if ($sections[$name][$key] -ne $expected[$key]) {
                $problems.Add("[$name] $key=$($sections[$name][$key]), expected $($expected[$key])")
            }
        }
        foreach ($key in $ProfileChanges[$profileName].Keys) {
            if (-not $sections[$name].ContainsKey($key)) { $problems.Add("[$name] does not set $key (expected $($expected[$key]))") }
        }
    }
    $problems.ToArray()
}

# --- Schedule ------------------------------------------------------------------------------------

function New-EmulationSchedule {
    <# Off, then each profile followed by Off, Rounds times: 1 + profiles x 2 x rounds segments. #>
    param([Parameter(Mandatory)][string[]]$ProfileNames, [Parameter(Mandatory)][int]$Rounds)
    $schedule = New-Object System.Collections.Generic.List[string]
    $schedule.Add('Off')
    for ($round = 0; $round -lt $Rounds; $round++) {
        foreach ($profileName in $ProfileNames) { $schedule.Add($profileName); $schedule.Add('Off') }
    }
    , $schedule.ToArray()
}

function Get-ArgumentProblem {
    <# Checks that need more than one parameter. Returns one message per problem. #>
    $problems = @()
    $duplicates = @($NetEmulation | Group-Object | Where-Object Count -gt 1 | ForEach-Object Name)
    if ($duplicates) { $problems += "NetEmulation lists $($duplicates -join ', ') more than once" }
    if ($SettleSec -ge $SegmentSec) { $problems += "SettleSec ($SettleSec) must be less than SegmentSec ($SegmentSec)" }
    elseif ($SegmentSec - $SettleSec -lt $MinSettledSec) {
        $problems += "SegmentSec - SettleSec is $($SegmentSec - $SettleSec) s; at least $MinSettledSec s is needed for enough samples"
    }
    $problems
}

# --- Log parsing ---------------------------------------------------------------------------------
# Formats are those of UE_LOG in Source/FinalsGame/Debug/FinalsNetStatsSubsystem.cpp. A line is
# "[yyyy.MM.dd-HH.mm.ss:fff][frame]LogFinalsNet: " + "Warning: " / "Error: " for those verbosities.

$LinePattern = '(?m)^\[(?<time>\d{4}\.\d{2}\.\d{2}-\d{2}\.\d{2}\.\d{2}:\d{3})\]\[ *\d+\]LogFinalsNet: (?:(?<severity>Warning|Error): )?(?<body>(?:NetStats|NetEmuSchedule) [^\r\n]*)'
$Number = '\d+(?:\.\d+)?'
$BodyPatterns = [ordered]@{
    Stats    = "^NetStats Profile=(?<profile>\S+) Emu=\[(?<emu>Out=\d+-\d+ In=\d+-\d+ Loss=\d+/\d+)\] Other=\[(?<other>[^\]]*)\] RttMs=(?<rtt>$Number) JitterMs=(?<jitter>$Number) InLoss=(?<inLoss>$Number) OutLoss=(?<outLoss>$Number) InPps=(?<inPps>\d+) OutPps=(?<outPps>\d+) Seg=(?<seg>\d+)$"
    Start    = "^NetEmuSchedule Start SegmentSec=(?<seconds>$Number) Segments=(?<count>\d+) Profiles=(?<profiles>\S*)$"
    Segment  = '^NetEmuSchedule Seg=(?<seg>\d+) Profile=(?<profile>\S+) Executed=(?<executed>[01]) Applied=(?<applied>[01]) Actual=(?<actual>\S+) Settings=\[(?<settings>[^\]]*)\]$'
    Done     = '^NetEmuSchedule Done Segments=(?<count>\d+)$'
    Aborted  = '^NetEmuSchedule Aborted Seg=(?<seg>\d+) Reason=(?<reason>\S+) Detail="(?<detail>.*)"$'
    Rejected = '^NetEmuSchedule Rejected Detail="(?<detail>.*)"$'
}
# Printed by the engine when the package does not have the command (built before the subsystem existed).
$CommandMissingPattern = 'Command not recognized: finals\.Net\.EmulationSchedule'

function ConvertFrom-LogTime([string]$Text) { [datetime]::ParseExact($Text, 'yyyy.MM.dd-HH.mm.ss:fff', $Inv) }
function ConvertFrom-LogNumber([string]$Text) { [double]::Parse($Text, $Inv) }

function ConvertFrom-SettingList {
    <# "Name=Value Name=Value" -> ordered dictionary, or $null when a token is malformed. #>
    param([AllowEmptyString()][string]$Text)
    $settings = [ordered]@{}
    foreach ($token in ($Text -split ' ' | Where-Object { $_ })) {
        if ($token -notmatch '^(?<name>\w+)=(?<value>-?\d+)$') { return $null }
        $settings[$Matches['name']] = [int]$Matches['value']
    }
    $settings
}

function Read-EmulationLog {
    <# Parses every LogFinalsNet NetStats / NetEmuSchedule line of a client log. #>
    param([Parameter(Mandatory)][AllowEmptyString()][string]$Text)

    $log = [ordered]@{
        Stats = @(); Starts = @(); Segments = @(); Done = @(); Aborted = @(); Rejected = @(); Unparsed = @()
        CommandMissing = $Text -match $CommandMissingPattern
    }
    $lists = @{}
    foreach ($key in @('Stats', 'Starts', 'Segments', 'Done', 'Aborted', 'Rejected', 'Unparsed')) {
        $lists[$key] = New-Object System.Collections.Generic.List[object]
    }

    foreach ($line in [regex]::Matches($Text, $LinePattern)) {
        $time = ConvertFrom-LogTime $line.Groups['time'].Value
        $severity = $line.Groups['severity'].Value
        $body = $line.Groups['body'].Value
        $kind = $null; $m = $null
        foreach ($candidate in $BodyPatterns.Keys) {
            $m = [regex]::Match($body, $BodyPatterns[$candidate])
            if ($m.Success) { $kind = $candidate; break }
        }
        if (-not $kind) { $lists['Unparsed'].Add([pscustomobject]@{ Time = $time; Line = $body }); continue }
        $g = $m.Groups
        switch ($kind) {
            'Stats' {
                $other = ConvertFrom-SettingList $g['other'].Value
                if ($null -eq $other) { $lists['Unparsed'].Add([pscustomobject]@{ Time = $time; Line = $body }); continue }
                $lists['Stats'].Add([pscustomobject]@{
                    Time = $time; Seg = [int]$g['seg'].Value; Profile = $g['profile'].Value; Emu = $g['emu'].Value
                    Other = $other; Rtt = ConvertFrom-LogNumber $g['rtt'].Value; Jitter = ConvertFrom-LogNumber $g['jitter'].Value
                    InLoss = ConvertFrom-LogNumber $g['inLoss'].Value; OutLoss = ConvertFrom-LogNumber $g['outLoss'].Value
                    InPps = [int]$g['inPps'].Value; OutPps = [int]$g['outPps'].Value
                })
            }
            'Start' {
                $lists['Starts'].Add([pscustomobject]@{
                    Time = $time; SegmentSec = ConvertFrom-LogNumber $g['seconds'].Value; Count = [int]$g['count'].Value
                    Profiles = @($g['profiles'].Value -split ',' | Where-Object { $_ })
                })
            }
            'Segment' {
                $settings = ConvertFrom-SettingList $g['settings'].Value
                if ($null -eq $settings) { $lists['Unparsed'].Add([pscustomobject]@{ Time = $time; Line = $body }); continue }
                $lists['Segments'].Add([pscustomobject]@{
                    Time = $time; Seg = [int]$g['seg'].Value; Profile = $g['profile'].Value
                    Executed = [int]$g['executed'].Value; Applied = [int]$g['applied'].Value; Actual = $g['actual'].Value
                    Settings = $settings
                })
            }
            'Done' { $lists['Done'].Add([pscustomobject]@{ Time = $time; Count = [int]$g['count'].Value }) }
            'Aborted' {
                $lists['Aborted'].Add([pscustomobject]@{ Time = $time; Seg = [int]$g['seg'].Value; Reason = $g['reason'].Value; Detail = $g['detail'].Value; Severity = $severity })
            }
            'Rejected' { $lists['Rejected'].Add([pscustomobject]@{ Time = $time; Detail = $g['detail'].Value; Severity = $severity }) }
        }
    }
    foreach ($key in $lists.Keys) { $log[$key] = $lists[$key].ToArray() }
    [pscustomobject]$log
}

# --- Waiting -------------------------------------------------------------------------------------

function Get-ScheduleRegistration {
    <# Judges whether the client accepted the schedule command. #>
    param([AllowEmptyString()][string]$ClientLog)
    $stage = 'ScheduleRegistered'
    if ($ClientLog -match $CommandMissingPattern) {
        return New-FinalsResult Fail $stage 'the package does not have finals.Net.EmulationSchedule (built before the subsystem?)' 'CommandMissing'
    }
    $rejected = [regex]::Match($ClientLog, 'NetEmuSchedule Rejected Detail="[^\r\n]*')
    if ($rejected.Success) { return New-FinalsResult Fail $stage $rejected.Value 'ScheduleRejected' }
    if ($ClientLog -match 'LogFinalsNet: NetEmuSchedule Start ') { return New-FinalsResult Pass $stage 'schedule registered' }
    New-FinalsResult Pending $stage "no 'NetEmuSchedule Start' line yet"
}

function Get-ScheduleProgress {
    <# Judges the running schedule from the client log. Reports each new segment on the console. #>
    param([AllowEmptyString()][string]$ClientLog, [Parameter(Mandatory)][string[]]$Schedule, [Parameter(Mandatory)][hashtable]$Progress)
    $stage = 'Schedule'
    $aborted = [regex]::Match($ClientLog, 'NetEmuSchedule Aborted (?<rest>[^\r\n]*)')
    if ($aborted.Success) { return New-FinalsResult Fail $stage $aborted.Groups['rest'].Value 'ScheduleAborted' }

    $segments = [regex]::Matches($ClientLog, 'LogFinalsNet: NetEmuSchedule Seg=(?<seg>\d+) Profile=(?<profile>\S+)')
    if ($segments.Count -gt 0) {
        $last = $segments[$segments.Count - 1]
        $seg = [int]$last.Groups['seg'].Value
        if ($seg -ne $Progress.Seg) {
            $Progress.Seg = $seg
            Write-Host ('  {0:HH:mm:ss} segment {1}/{2} {3}' -f (Get-Date), $seg, $Schedule.Count, $last.Groups['profile'].Value)
        }
    }
    if ($ClientLog -match 'LogFinalsNet: NetEmuSchedule Done ') { return New-FinalsResult Pass $stage 'schedule done' }
    New-FinalsResult Pending $stage "segment $($Progress.Seg)/$($Schedule.Count) running"
}

# --- Checks and measurements ---------------------------------------------------------------------

function New-Check {
    param([string]$Name, [string]$Status, [string]$Detail = '', [string]$Kind = '')
    [pscustomobject][ordered]@{ Name = $Name; Status = $Status; Kind = $Kind; Detail = $Detail }
}

function Get-Mean {
    <# Arithmetic mean, or $null when there is nothing to average (never 0 for "no data"). #>
    param([object[]]$Values)
    $numbers = @($Values | Where-Object { $null -ne $_ })
    if ($numbers.Count -eq 0) { return $null }
    $sum = 0.0
    foreach ($n in $numbers) { $sum += [double]$n }
    $sum / $numbers.Count
}

function Get-ScheduleChecks {
    <# Execution checks that come from the client log: registration, order, completeness. #>
    param([Parameter(Mandatory)]$Log, [Parameter(Mandatory)][string[]]$Schedule)
    $checks = @()

    if ($Log.CommandMissing) { $checks += New-Check 'ScheduleCommand' Fail 'the package does not have finals.Net.EmulationSchedule' 'CommandMissing' }
    foreach ($r in $Log.Rejected) { $checks += New-Check 'ScheduleRejected' Fail $r.Detail 'ScheduleRejected' }

    $requested = $Schedule -join ','
    if ($Log.Starts.Count -eq 0) { $checks += New-Check 'ScheduleStart' Fail "no 'NetEmuSchedule Start' line" 'ScheduleNotRegistered' }
    elseif ($Log.Starts.Count -gt 1) { $checks += New-Check 'ScheduleStart' Fail "$($Log.Starts.Count) 'NetEmuSchedule Start' lines; a later one replaced the schedule" 'ScheduleMismatch' }
    else {
        $start = $Log.Starts[0]
        $problems = @()
        if (($start.Profiles -join ',') -ne $requested) { $problems += "profiles $($start.Profiles -join ',') != requested $requested" }
        if ($start.Count -ne $Schedule.Count) { $problems += "Segments=$($start.Count) != $($Schedule.Count)" }
        if ($start.SegmentSec -ne $SegmentSec) { $problems += "SegmentSec=$($start.SegmentSec) != $SegmentSec" }
        if ($problems) { $checks += New-Check 'ScheduleStart' Fail ($problems -join '; ') 'ScheduleMismatch' }
        else { $checks += New-Check 'ScheduleStart' Pass "$($Schedule.Count) segments of $SegmentSec s as requested" }
    }

    $problems = @()
    for ($i = 1; $i -le $Schedule.Count; $i++) {
        $lines = @($Log.Segments | Where-Object Seg -eq $i)
        if ($lines.Count -eq 0) { $problems += "segment $i is missing" }
        elseif ($lines.Count -gt 1) { $problems += "segment $i appears $($lines.Count) times" }
        elseif ($lines[0].Profile -ne $Schedule[$i - 1]) { $problems += "segment $i ran $($lines[0].Profile), requested $($Schedule[$i - 1])" }
    }
    foreach ($line in @($Log.Segments | Where-Object { $_.Seg -lt 1 -or $_.Seg -gt $Schedule.Count })) { $problems += "unexpected segment number $($line.Seg)" }
    $order = @($Log.Segments | ForEach-Object Seg)
    for ($i = 1; $i -lt $order.Count; $i++) {
        if ($order[$i] -le $order[$i - 1]) { $problems += "segment $($order[$i]) logged after segment $($order[$i - 1])"; break }
    }
    if ($problems) { $checks += New-Check 'SegmentSequence' Fail ($problems -join '; ') 'ScheduleMismatch' }
    else { $checks += New-Check 'SegmentSequence' Pass "segments 1-$($Schedule.Count) ran once each, in the requested order" }

    foreach ($a in $Log.Aborted) { $checks += New-Check 'ScheduleAborted' Fail "segment $($a.Seg): $($a.Reason) $($a.Detail)".Trim() 'ScheduleAborted' }
    if ($Log.Done.Count -eq 0) { $checks += New-Check 'ScheduleDone' Fail "no 'NetEmuSchedule Done' line" 'ScheduleIncomplete' }
    elseif ($Log.Done.Count -gt 1 -or $Log.Done[0].Count -ne $Schedule.Count) {
        $checks += New-Check 'ScheduleDone' Fail "Done reported $(($Log.Done | ForEach-Object Count) -join ', ') segments, expected $($Schedule.Count)" 'ScheduleIncomplete'
    }
    else { $checks += New-Check 'ScheduleDone' Pass "Done after $($Schedule.Count) segments" }

    if ($Log.Unparsed.Count -gt 0) {
        $first = @($Log.Unparsed | Select-Object -First 3 | ForEach-Object Line) -join ' | '
        $checks += New-Check 'LogFormat' Fail "$($Log.Unparsed.Count) LogFinalsNet line(s) do not match the expected format: $first" 'UnparsedLine'
    }
    else { $checks += New-Check 'LogFormat' Pass 'every NetStats / NetEmuSchedule line parsed' }

    if ($Log.Stats.Count -eq 0) { $checks += New-Check 'NetStats' Fail 'no NetStats line in the client log' 'NoStats' }
    $checks
}

function Get-SegmentConfiguration {
    <#
    Compares one segment with its expected settings: the NetEmuSchedule Seg=N line (Executed, Applied,
    Actual and all 17 fields) and every NetStats line of the segment (Profile, Emu, Other).
    Applied=1 is not trusted on its own: the subsystem compares with the profiles inside the package,
    which may be older than this script's expectation.
    #>
    param([Parameter(Mandatory)][int]$Seg, [Parameter(Mandatory)][string]$ProfileName, $Line, [object[]]$Stats)

    $expected = Get-ExpectedSettings $ProfileName
    $mismatches = @()
    $add = { param($Source, $Item, $Expected, $Actual, $Samples = $null)
        [pscustomobject][ordered]@{ Source = $Source; Item = $Item; Expected = "$Expected"; Actual = "$Actual"; Samples = $Samples } }

    if (-not $Line) {
        return [pscustomobject][ordered]@{
            Seg = $Seg; Profile = $ProfileName; Status = 'NotEvaluated'; Detail = 'no NetEmuSchedule Seg line'
            Executed = $null; Applied = $null; Actual = $null; ActualSettings = $null; PackageConfigMismatch = $false; Mismatches = @()
        }
    }
    if ($Line.Executed -ne 1) { $mismatches += & $add 'NetEmuSchedule' 'Executed' 1 $Line.Executed }
    if ($Line.Applied -ne 1) { $mismatches += & $add 'NetEmuSchedule' 'Applied' 1 $Line.Applied }
    if ($Line.Actual -ne $ProfileName) { $mismatches += & $add 'NetEmuSchedule' 'Actual' $ProfileName $Line.Actual }
    $fieldMismatch = $false
    foreach ($name in $SettingNames) {
        $actual = if ($Line.Settings.Contains($name)) { $Line.Settings[$name] } else { '(missing)' }
        if ("$actual" -ne "$($expected[$name])") { $mismatches += & $add 'NetEmuSchedule' $name $expected[$name] $actual; $fieldMismatch = $true }
    }
    foreach ($name in @($Line.Settings.Keys | Where-Object { $SettingNames -notcontains $_ })) {
        $mismatches += & $add 'NetEmuSchedule' $name '(not a known setting)' $Line.Settings[$name]; $fieldMismatch = $true
    }

    # NetStats lines: every one of the segment must show the same settings, settle time included.
    $expectedEmu = Format-EmuSummary $expected
    $expectedOther = Format-Settings (Get-OtherSettings $expected)
    $mine = @($Stats | Where-Object Seg -eq $Seg)
    foreach ($group in @($mine | Group-Object Profile)) {
        if ($group.Name -ne $ProfileName) { $mismatches += & $add 'NetStats' 'Profile' $ProfileName $group.Name $group.Count }
    }
    foreach ($group in @($mine | Group-Object Emu)) {
        if ($group.Name -ne $expectedEmu) { $mismatches += & $add 'NetStats' 'Emu' $expectedEmu $group.Name $group.Count }
    }
    foreach ($group in @($mine | Group-Object { Format-Settings $_.Other })) {
        # Compared as sets: the order in which the engine lists the fields is not relied on.
        $sorted = (@($group.Name -split ' ' | Where-Object { $_ } | Sort-Object) -join ' ')
        if ($sorted -ne (@($expectedOther -split ' ' | Where-Object { $_ } | Sort-Object) -join ' ')) {
            $mismatches += & $add 'NetStats' 'Other' $expectedOther $group.Name $group.Count
        }
    }

    $status = if ($mismatches.Count -gt 0) { 'Fail' } elseif ($mine.Count -eq 0) { 'NotEvaluated' } else { 'Pass' }
    $detail = if ($mine.Count -eq 0 -and $mismatches.Count -eq 0) { 'no NetStats line to confirm that the settings held' }
        elseif ($ProfileName -eq 'Off' -and $fieldMismatch) { 'settings left over after switching to Off' }
        elseif ($Line.Applied -eq 1 -and $fieldMismatch) { 'Applied=1 but the settings differ: the package profiles differ from this test' }
        else { '' }
    [pscustomobject][ordered]@{
        Seg = $Seg; Profile = $ProfileName; Status = $status; Detail = $detail
        Executed = $Line.Executed; Applied = $Line.Applied; Actual = $Line.Actual; ActualSettings = $Line.Settings
        PackageConfigMismatch = ($Line.Applied -eq 1 -and $fieldMismatch); Mismatches = $mismatches
    }
}

function Measure-Segment {
    <#
    Statistics of every segment. A segment starts at its NetEmuSchedule Seg=N line and ends at the next
    segment's line (or Done). Samples are its NetStats lines with t >= start + SettleSec and t < end, by
    log timestamp. A segment is valid when its configuration passed and its samples are sufficient.
    #>
    param([Parameter(Mandatory)]$Log, [Parameter(Mandatory)][string[]]$Schedule, [object[]]$Configuration)

    $minSamples = [math]::Max(1, ($SegmentSec - $SettleSec) - $SampleShortfall)
    $roundOf = @{}
    $segments = @()
    for ($i = 1; $i -le $Schedule.Count; $i++) {
        $profileName = $Schedule[$i - 1]
        $roundOf[$profileName] = 1 + [int]$roundOf[$profileName]
        $line = @($Log.Segments | Where-Object Seg -eq $i)
        $next = @($Log.Segments | Where-Object Seg -eq ($i + 1))
        $start = if ($line.Count -eq 1) { $line[0].Time } else { $null }
        $end = if ($i -lt $Schedule.Count) { if ($next.Count -eq 1) { $next[0].Time } else { $null } }
            elseif ($Log.Done.Count -eq 1) { $Log.Done[0].Time } else { $null }
        $all = @($Log.Stats | Where-Object Seg -eq $i)
        $config = @($Configuration | Where-Object Seg -eq $i | Select-Object -First 1)

        $valid = @(); $maxGap = $null; $length = $null; $problems = @()
        if ($start -and $end) {
            $from = $start.AddSeconds($SettleSec)
            $length = ($end - $start).TotalSeconds
            $valid = @($all | Where-Object { $_.Time -ge $from -and $_.Time -lt $end } | Sort-Object Time)
            $points = @($from) + @($valid | ForEach-Object Time) + @($end)
            $maxGap = 0.0
            for ($k = 1; $k -lt $points.Count; $k++) { $maxGap = [math]::Max($maxGap, ($points[$k] - $points[$k - 1]).TotalSeconds) }
            if ($valid.Count -lt $minSamples) { $problems += "$($valid.Count) settled samples, at least $minSamples needed" }
            if ($maxGap -gt $MaxSampleGapSec) { $problems += ('{0:0.0} s without a sample (limit {1} s)' -f $maxGap, $MaxSampleGapSec) }
        }
        else { $problems += 'start or end of the segment is not in the log' }

        $configStatus = if ($config) { $config[0].Status } else { 'NotEvaluated' }
        $hasValues = $valid.Count -gt 0
        $segments += [pscustomobject][ordered]@{
            Seg = $i; Profile = $profileName; Round = $roundOf[$profileName]
            Start = $start; End = $end; LengthSec = $length; SettleSec = $SettleSec
            TotalSamples = $all.Count; ValidSamples = $valid.Count; MaxGapSec = $maxGap
            SamplesOk = ($problems.Count -eq 0); SampleProblem = ($problems -join '; ')
            Configuration = $configStatus
            Valid = ($problems.Count -eq 0 -and $configStatus -eq 'Pass')
            RttMs = if ($hasValues) { Get-Mean @($valid | ForEach-Object Rtt) } else { $null }
            JitterMs = if ($hasValues) { Get-Mean @($valid | ForEach-Object Jitter) } else { $null }
            # Means of the engine's loss statistics (a rolling average over its last stat periods), not
            # loss computed from packet counts.
            EngineInLossPct = if ($hasValues) { Get-Mean @($valid | ForEach-Object InLoss) } else { $null }
            EngineOutLossPct = if ($hasValues) { Get-Mean @($valid | ForEach-Object OutLoss) } else { $null }
            InPps = if ($hasValues) { Get-Mean @($valid | ForEach-Object InPps) } else { $null }
            OutPps = if ($hasValues) { Get-Mean @($valid | ForEach-Object OutPps) } else { $null }
            BaselineRttMs = $null; AddedRttMs = $null; BaselineJitterMs = $null; JitterDeltaMs = $null; OffDriftMs = $null
        }
    }

    # Neighbouring Off segments. The schedule puts Off before and after every profile segment.
    foreach ($s in $segments) {
        if ($s.Profile -eq 'Off') { continue }
        $before = $segments[$s.Seg - 2]; $after = $segments[$s.Seg]
        if ($s.Valid -and $before.Valid -and $after.Valid) {
            $s.BaselineRttMs = ($before.RttMs + $after.RttMs) / 2
            $s.AddedRttMs = $s.RttMs - $s.BaselineRttMs
            $s.BaselineJitterMs = ($before.JitterMs + $after.JitterMs) / 2
            # Observed change only; not the jitter the emulator alone generated.
            $s.JitterDeltaMs = $s.JitterMs - $s.BaselineJitterMs
            $s.OffDriftMs = [math]::Abs($after.RttMs - $before.RttMs)
        }
    }
    , $segments
}

function Measure-Profile {
    <#
    Per profile: every value is the mean of the per-segment means (each round weighs the same, which keeps
    a segment paired with its own Off neighbours). Only valid segments count; baseline values only count
    segments whose two Off neighbours are valid too. Sample counts are sums.
    #>
    param([Parameter(Mandatory)][object[]]$Segments, [Parameter(Mandatory)][string[]]$ProfileNames)
    foreach ($profileName in $ProfileNames) {
        $mine = @($Segments | Where-Object Profile -eq $profileName)
        $valid = @($mine | Where-Object Valid)
        $paired = @($valid | Where-Object { $null -ne $_.BaselineRttMs })
        $sampleSum = 0
        foreach ($s in $valid) { $sampleSum += $s.ValidSamples }
        $drift = @($paired | ForEach-Object OffDriftMs)
        [pscustomobject][ordered]@{
            Profile = $profileName
            Segments = $mine.Count; ValidSegments = $valid.Count; BaselineSegments = $paired.Count; ValidSamples = $sampleSum
            RttMs = Get-Mean @($valid | ForEach-Object RttMs)
            BaselineRttMs = Get-Mean @($paired | ForEach-Object BaselineRttMs)
            AddedRttMs = Get-Mean @($paired | ForEach-Object AddedRttMs)
            JitterMs = Get-Mean @($valid | ForEach-Object JitterMs)
            BaselineJitterMs = Get-Mean @($paired | ForEach-Object BaselineJitterMs)
            JitterDeltaMs = Get-Mean @($paired | ForEach-Object JitterDeltaMs)
            EngineInLossPct = Get-Mean @($valid | ForEach-Object EngineInLossPct)
            EngineOutLossPct = Get-Mean @($valid | ForEach-Object EngineOutLossPct)
            InPps = Get-Mean @($valid | ForEach-Object InPps)
            OutPps = Get-Mean @($valid | ForEach-Object OutPps)
            OffDriftMeanMs = Get-Mean $drift
            OffDriftMaxMs = if ($drift.Count) { ($drift | Measure-Object -Maximum).Maximum } else { $null }
            Rounds = @($mine | ForEach-Object {
                [pscustomobject][ordered]@{
                    Round = $_.Round; Seg = $_.Seg; Valid = $_.Valid; RttMs = $_.RttMs; AddedRttMs = $_.AddedRttMs
                    JitterDeltaMs = $_.JitterDeltaMs; EngineInLossPct = $_.EngineInLossPct; EngineOutLossPct = $_.EngineOutLossPct; OffDriftMs = $_.OffDriftMs
                }
            })
        }
    }
}

function Get-OverallStatus {
    <# Fail if anything failed, NotEvaluated if something could not be judged, else Pass. #>
    param([string[]]$Statuses)
    if (-not $Statuses -or $Statuses.Count -eq 0) { return 'NotEvaluated' }
    if ($Statuses -contains 'Fail') { return 'Fail' }
    if ($Statuses | Where-Object { $_ -ne 'Pass' }) { return 'NotEvaluated' }
    'Pass'
}

# --- Result -------------------------------------------------------------------------------------

function Get-FileIdentity {
    param([string]$Path)
    if (-not $Path -or -not (Test-Path -LiteralPath $Path -PathType Leaf)) { return $null }
    $file = Get-Item -LiteralPath $Path
    [ordered]@{
        Path = $file.FullName; SizeBytes = $file.Length; LastWriteTimeUtc = $file.LastWriteTimeUtc.ToString('o', $Inv)
        Sha256 = (Get-FileHash -LiteralPath $file.FullName -Algorithm SHA256).Hash
    }
}

function Get-ProjectRevision {
    <# The project's Git state when the test ran. It is not known to be what the package was built from. #>
    $previous = $ErrorActionPreference
    $ErrorActionPreference = 'Continue'
    try {
        $head = & git -C $ProjectRoot rev-parse HEAD 2>$null
        if ($LASTEXITCODE -ne 0) { return [ordered]@{ Head = $null; Note = 'git rev-parse failed' } }
        $changes = @(& git -C $ProjectRoot status --porcelain 2>$null)
        [ordered]@{ Head = "$head".Trim(); Dirty = ($changes.Count -gt 0); Changes = $changes }
    }
    catch { [ordered]@{ Head = $null; Note = "git is not available: $_" } }
    finally { $ErrorActionPreference = $previous }
}

function Get-LogValue {
    param([AllowEmptyString()][string]$Text, [string]$Pattern)
    $m = [regex]::Match($Text, $Pattern)
    if ($m.Success) { $m.Groups[1].Value.Trim() } else { $null }
}

function Format-Number {
    param($Value, [string]$Format = '0.0', [switch]$Signed)
    if ($null -eq $Value) { return '--' }
    $text = ([double]$Value).ToString($Format, $Inv)
    if ($Signed -and [double]$Value -ge 0) { "+$text" } else { $text }
}

function ConvertTo-JsonValue {
    <# Rounds doubles and turns dates into strings, so that the JSON is the same in PowerShell 5.1 and 7. #>
    param($Value)
    if ($null -eq $Value) { return $null }
    if ($Value -is [datetime]) { return $Value.ToString('yyyy-MM-ddTHH:mm:ss.fff', $Inv) }
    if ($Value -is [double] -or $Value -is [single]) { return [math]::Round([double]$Value, 3) }
    if ($Value -is [string] -or $Value -is [ValueType]) { return $Value }
    if ($Value -is [System.Collections.IDictionary]) {
        $copy = [ordered]@{}
        foreach ($key in $Value.Keys) { $copy["$key"] = ConvertTo-JsonValue $Value[$key] }
        return $copy
    }
    if ($Value -is [System.Collections.IEnumerable]) { return , @($Value | ForEach-Object { ConvertTo-JsonValue $_ }) }
    $copy = [ordered]@{}
    foreach ($property in $Value.PSObject.Properties) { $copy[$property.Name] = ConvertTo-JsonValue $property.Value }
    $copy
}

function Write-Summary {
    param([Parameter(Mandatory)]$Result)
    Write-Host ''
    foreach ($area in @('Execution', 'Configuration', 'NetworkEffect')) {
        $status = $Result.Summary[$area]
        $label = switch ($status) { 'Pass' { 'PASS' } 'Fail' { 'FAIL' } 'NotRun' { 'NOT RUN' } default { 'NOT EVALUATED' } }
        $color = switch ($status) { 'Pass' { 'Green' } 'Fail' { 'Red' } default { 'Yellow' } }
        $note = if ($area -eq 'NetworkEffect') { '  (pass criteria are decided in Step 5-6)' } else { '' }
        Write-Host ('{0,-15} {1}{2}' -f ($area -replace 'NetworkEffect', 'Network Effect'), $label, $note) -ForegroundColor $color
    }
}

# --- Run -----------------------------------------------------------------------------------------

$argumentProblems = @(Get-ArgumentProblem)
if ($argumentProblems) {
    foreach ($p in $argumentProblems) { Write-FinalsResult (New-FinalsResult Fail 'Arguments' $p 'InvalidArgument') }
    exit 1
}

# ValidateSet ignores case; use the canonical names, which the client logs and the expectations use.
$NetEmulation = @($NetEmulation | ForEach-Object { $name = $_; @('Good', 'Average', 'Bad') | Where-Object { $_ -eq $name } })
$startedAt = Get-Date
$schedule = New-EmulationSchedule -ProfileNames $NetEmulation -Rounds $Rounds
$scheduleSec = $schedule.Count * $SegmentSec
# The schedule starts only after the join and each switch waits for a game-thread tick, so allow 10 % and
# at least 60 s on top.
$scheduleTimeoutSec = $scheduleSec + [math]::Max(60, [int][math]::Ceiling($scheduleSec * 0.1))
$scheduleCommand = "finals.Net.EmulationSchedule $SegmentSec $($schedule -join ' ')"
$minSamples = [math]::Max(1, ($SegmentSec - $SettleSec) - $SampleShortfall)

Write-Host ('Profiles: {0}  Rounds: {1}  Segment: {2} s (settle {3} s)  Port: {4}' -f ($NetEmulation -join ','), $Rounds, $SegmentSec, $SettleSec, $Port)
Write-Host ('Schedule: {0} segments, {1:0.0} min: {2}' -f $schedule.Count, ($scheduleSec / 60), ($schedule -join ' '))

# Precheck: nothing is started when one of these fails.
$precheck = $null
try {
    $serverExe = Get-FinalsExe -Role Server
    $clientExe = Get-FinalsExe -Role Client
    $iniPath = Join-Path $ProjectRoot 'Config\DefaultEngine.ini'
    if (-not (Test-Path -LiteralPath $iniPath -PathType Leaf)) { throw "Missing $iniPath" }
    $configProblems = @(Test-ProjectEmulationConfig -IniText (Read-FinalsLog $iniPath) -ProfileNames $NetEmulation)
    if ($configProblems) {
        $precheck = New-FinalsResult Fail 'Precheck' ("Config/DefaultEngine.ini differs from the expected settings: " + ($configProblems -join '; ')) 'ConfigMismatch'
    }
    elseif ($owner = Get-FinalsPortOwner -Port $Port) {
        $precheck = New-FinalsResult Fail 'Precheck' $owner 'PortConflict'
    }
}
catch { $precheck = New-FinalsResult Fail 'Precheck' "$_" 'LaunchError' }
if ($precheck) {
    Write-FinalsResult $precheck
    Write-Host 'Nothing was started.'
    exit 1
}

$logDir = New-FinalsLogDirectory -Folder 'EmulationTest'
$serverLog = Join-Path $logDir 'Server.log'
$clientLog = Join-Path $logDir 'Client.log'
$resultPath = Join-Path $logDir 'Result.json'
Write-Host "Logs: $logDir"

$server = $null
$client = $null
$stage = 'StartServer'
$run = $null
try {
    $server = & (Join-Path $PSScriptRoot 'StartServer.ps1') -Port $Port -LogPath $serverLog
    $run = Wait-FinalsJudgment -TimeoutSec $ConnectTimeoutSec -Process $server -Judge {
        Test-FinalsServerListening -ServerLog (Read-FinalsLog $serverLog) -Port $Port
    }
    if ($run.Status -eq 'Pass') {
        $stage = 'StartClient'
        # The client starts with emulation Off (StartClient.ps1 default); the schedule switches it.
        $client = & (Join-Path $PSScriptRoot 'StartClient.ps1') -Address "127.0.0.1:$Port" -LogPath $clientLog -ExecCmds $scheduleCommand
        $run = Wait-FinalsJudgment -TimeoutSec $ConnectTimeoutSec -Process $server, $client -Judge {
            Test-FinalsConnection -ServerLog (Read-FinalsLog $serverLog) -ClientLog (Read-FinalsLog $clientLog) -Port $Port
        }
    }
    if ($run.Status -eq 'Pass') {
        $stage = 'ScheduleRegistered'
        $run = Wait-FinalsJudgment -TimeoutSec $ScheduleRegisterGraceSec -Process $server, $client -Judge {
            Get-ScheduleRegistration -ClientLog (Read-FinalsLog $clientLog)
        }
    }
    if ($run.Status -eq 'Pass') {
        $stage = 'Schedule'
        Write-Host "Running the schedule (timeout $scheduleTimeoutSec s)"
        $progress = @{ Seg = 0 }
        $run = Wait-FinalsJudgment -TimeoutSec $scheduleTimeoutSec -Process $server, $client -Judge {
            Get-ScheduleProgress -ClientLog (Read-FinalsLog $clientLog) -Schedule $schedule -Progress $progress
        }
    }
}
catch {
    $run = New-FinalsResult Fail $stage "$_" 'LaunchError'
}
finally {
    # The client goes first, so that it leaves while the server is still there. Stopping also flushes the
    # logs that are analysed below.
    Stop-FinalsProcess -Process $client, $server
}
Write-FinalsResult $run

# --- Analysis ------------------------------------------------------------------------------------

$executionChecks = @(New-Check 'Run' $run.Status "stage=$($run.Stage): $($run.Reason)" $run.Kind)
$configuration = @()
$segments = @()
$profiles = @()
$warnings = @()
$clientText = Read-FinalsLog $clientLog
$serverText = Read-FinalsLog $serverLog
try {
    # The server must run without emulation; it is never given a profile.
    if ($serverText -match 'Applying EmulationProfile (?!Off\b)\S+') {
        $executionChecks += New-Check 'ServerEmulation' Fail "server log: $($Matches[0])" 'ServerEmulation'
    }
    elseif ($serverText) { $executionChecks += New-Check 'ServerEmulation' Pass 'no emulation profile applied on the server' }

    if ($client) {
        $log = Read-EmulationLog -Text $clientText
        $executionChecks += @(Get-ScheduleChecks -Log $log -Schedule $schedule)
        for ($i = 1; $i -le $schedule.Count; $i++) {
            $line = @($log.Segments | Where-Object Seg -eq $i)
            $configuration += Get-SegmentConfiguration -Seg $i -ProfileName $schedule[$i - 1] -Line $(if ($line.Count -eq 1) { $line[0] } else { $null }) -Stats $log.Stats
        }
        $segments = Measure-Segment -Log $log -Schedule $schedule -Configuration $configuration
        $profiles = @(Measure-Profile -Segments $segments -ProfileNames (@('Off') + $NetEmulation))

        $short = @($segments | Where-Object { -not $_.SamplesOk })
        if ($short) {
            $executionChecks += New-Check 'Samples' Fail (($short | ForEach-Object { "segment $($_.Seg) $($_.Profile): $($_.SampleProblem)" }) -join '; ') 'InsufficientSamples'
        }
        else { $executionChecks += New-Check 'Samples' Pass "every segment has at least $minSamples settled samples, no gap over $MaxSampleGapSec s" }
        foreach ($s in @($segments | Where-Object { $null -ne $_.LengthSec -and [math]::Abs($_.LengthSec - $SegmentSec) -gt $SegmentLengthToleranceSec })) {
            $warnings += ('segment {0} {1} lasted {2:0.00} s instead of {3} s' -f $s.Seg, $s.Profile, $s.LengthSec, $SegmentSec)
        }
    }
}
catch {
    $executionChecks += New-Check 'Analysis' Fail "analysis failed: $_" 'AnalysisError'
}

$executionStatus = Get-OverallStatus @($executionChecks | ForEach-Object Status)
$configurationStatus = if ($configuration.Count) { Get-OverallStatus @($configuration | ForEach-Object Status) } else { 'NotEvaluated' }
$exitCode = if ($executionStatus -eq 'Pass' -and $configurationStatus -eq 'Pass') { 0 } else { 1 }
$exitMeaning = 'Exit code 0 means that Execution and Configuration passed. Network Effect is not evaluated yet (Step 5-6), so it does not mean that the emulation produced the expected network effect.'

# --- Output --------------------------------------------------------------------------------------

$result = [ordered]@{
    SchemaVersion = 1
    StartedAt = $startedAt
    FinishedAt = Get-Date
    Conditions = [ordered]@{
        NetEmulation = $NetEmulation; Rounds = $Rounds; SegmentSec = $SegmentSec; SettleSec = $SettleSec; Port = $Port
        ConnectTimeoutSec = $ConnectTimeoutSec; ScheduleTimeoutSec = $scheduleTimeoutSec
        MinValidSamples = $minSamples; MaxSampleGapSec = $MaxSampleGapSec; EmulationOn = 'client only'
    }
    Schedule = $schedule
    ScheduleCommand = $scheduleCommand
    ExpectedSettings = [ordered]@{}
    Environment = [ordered]@{
        Project = Get-ProjectRevision
        ProjectNote = 'Project Git state at test time. It is not confirmed to be the source the package was built from.'
        Package = [ordered]@{
            SourceCommit = 'Unconfirmed'
            Server = Get-FileIdentity $serverExe
            Client = Get-FileIdentity $clientExe
            EngineVersion = Get-LogValue $clientText 'LogInit: Engine Version: ([^\r\n]+)'
            BuildConfiguration = Get-LogValue $clientText 'LogInit: Build Configuration: ([^\r\n]+)'
            Compiled = Get-LogValue $clientText 'LogInit: Compiled \(64-bit\): ([^\r\n]+)'
        }
    }
    Summary = [ordered]@{
        Execution = $executionStatus; Configuration = $configurationStatus; NetworkEffect = 'NotEvaluated'
        ExitCode = $exitCode; ExitCodeMeaning = $exitMeaning
    }
    Execution = [ordered]@{ Status = $executionStatus; Checks = $executionChecks }
    Configuration = [ordered]@{ Status = $configurationStatus; Segments = $configuration }
    NetworkEffect = [ordered]@{
        Status = 'NotEvaluated'
        Note = 'Measured and aggregated only. Loss values are means of the engine loss statistics, not loss computed from packet counts. Pass criteria are decided in Step 5-6.'
        Segments = $segments
        Profiles = $profiles
    }
    Warnings = $warnings
    Logs = [ordered]@{ Directory = $logDir; Server = $serverLog; Client = $clientLog; Result = $resultPath }
}
foreach ($p in @('Off') + $NetEmulation) { $result.ExpectedSettings[$p] = Get-ExpectedSettings $p }

try {
    $json = ConvertTo-Json -InputObject (ConvertTo-JsonValue $result) -Depth 12
    [System.IO.File]::WriteAllText($resultPath, $json, (New-Object System.Text.UTF8Encoding($false)))
}
catch {
    Write-Warning "Could not write ${resultPath}: $_"
    $exitCode = 1
}

Write-Summary $result
foreach ($c in @($executionChecks | Where-Object Status -ne 'Pass')) { Write-Host ("  Execution: {0} {1}: {2}" -f $c.Name, $c.Kind, $c.Detail) -ForegroundColor Red }
foreach ($c in @($configuration | Where-Object Status -ne 'Pass')) {
    $color = if ($c.Status -eq 'Fail') { 'Red' } else { 'Yellow' }
    Write-Host ("  Configuration: segment {0} {1} {2} {3}" -f $c.Seg, $c.Profile, $c.Status.ToUpper(), $c.Detail) -ForegroundColor $color
    foreach ($m in @($c.Mismatches | Select-Object -First 8)) {
        $count = if ($null -ne $m.Samples) { " ($($m.Samples) samples)" } else { '' }
        Write-Host ("      {0} {1}: expected '{2}', actual '{3}'{4}" -f $m.Source, $m.Item, $m.Expected, $m.Actual, $count) -ForegroundColor $color
    }
}
foreach ($w in $warnings) { Write-Host "  Warning: $w" -ForegroundColor Yellow }

if ($profiles) {
    Write-Host ''
    Write-Host 'Measured values (not judged). Mean of segment means over valid segments. Out = client to server, In = server to client.'
    $rows = foreach ($p in $profiles) {
        [pscustomobject][ordered]@{
            'Profile'       = $p.Profile
            'Segs ok'       = "$($p.ValidSegments)/$($p.Segments)"
            'Samples'       = $p.ValidSamples
            'RTT ms'        = Format-Number $p.RttMs
            'Baseline ms'   = Format-Number $p.BaselineRttMs
            'Added ms'      = Format-Number $p.AddedRttMs -Signed
            'Jitter ms'     = Format-Number $p.JitterMs '0.00'
            'Jitter d ms'   = Format-Number $p.JitterDeltaMs '0.00' -Signed
            'Out loss %'    = Format-Number $p.EngineOutLossPct '0.00'
            'In loss %'     = Format-Number $p.EngineInLossPct '0.00'
            'Out pkt/s'     = Format-Number $p.OutPps '0'
            'In pkt/s'      = Format-Number $p.InPps '0'
            'Off drift max' = Format-Number $p.OffDriftMaxMs
        }
    }
    # -Property *: without it Format-Table shows only the first 10 columns.
    $rows | Format-Table -Property * -AutoSize | Out-String -Width 300 | Write-Host
    foreach ($p in @($profiles | Where-Object Profile -ne 'Off')) {
        $perRound = ($p.Rounds | ForEach-Object { Format-Number $_.AddedRttMs -Signed }) -join ' '
        Write-Host ('  Added RTT per round, {0}: {1} ms' -f $p.Profile, $perRound)
    }
    Write-Host '  Loss: mean of the engine loss statistics. Jitter d: observed change from the Off neighbours, not emulator jitter alone. --: not measured.'
}

Write-Host ''
Write-Host $exitMeaning
Write-Host "Result: $resultPath"
exit $exitCode
