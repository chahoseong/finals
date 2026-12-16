<#
    Shared helpers for the Finals launch and test scripts.
    Works in Windows PowerShell 5.1 and PowerShell 7.
#>

$ProjectRoot = (Resolve-Path (Join-Path $PSScriptRoot '..')).Path
$PackageRoot = Join-Path $ProjectRoot 'Saved\Packages'

# Real game binaries, not the bootstrap launchers at the package root: a launcher only spawns the real
# exe as a child, so stopping the launcher would leave the server or client running.
$ServerExe = Join-Path $PackageRoot 'Server\WindowsServer\Finals\Binaries\Win64\FinalsServer.exe'
$ClientExe = Join-Path $PackageRoot 'Client\WindowsClient\Finals\Binaries\Win64\FinalsClient.exe'

function Get-FinalsExe {
    param([Parameter(Mandatory)][ValidateSet('Server', 'Client')][string]$Role)
    $exe = if ($Role -eq 'Server') { $ServerExe } else { $ClientExe }
    if (-not (Test-Path -LiteralPath $exe -PathType Leaf)) { throw "Missing packaged $Role executable: $exe" }
    $exe
}

# --- Logs --------------------------------------------------------------------------------------

function New-FinalsLogDirectory {
    <# Creates Saved\Logs\<Folder>\<time>_<id>, unique per call, so earlier logs are never reused. #>
    param([Parameter(Mandatory)][string]$Folder)
    $parent = Join-Path $ProjectRoot "Saved\Logs\$Folder"
    New-Item -ItemType Directory -Force $parent | Out-Null
    $dir = Join-Path $parent ('{0}_{1}' -f (Get-Date).ToString('yyyyMMdd-HHmmss'), [guid]::NewGuid().ToString('N').Substring(0, 8))
    # No -Force: fail instead of sharing a directory that already exists.
    New-Item -ItemType Directory $dir -ErrorAction Stop | Out-Null
    $dir
}

function Resolve-FinalsLogPath {
    <# Full path for -abslog. Refuses an existing file so that no earlier log is overwritten. #>
    param([Parameter(Mandatory)][string]$Path)
    $full = $ExecutionContext.SessionState.Path.GetUnresolvedProviderPathFromPSPath($Path)
    # The engine ignores a log file name with any other extension.
    if ([IO.Path]::GetExtension($full) -notin '.log', '.txt') { throw "Log path must end in .log or .txt: $full" }
    if (Test-Path -LiteralPath $full) { throw "Log file already exists: $full" }
    New-Item -ItemType Directory -Force (Split-Path $full -Parent) | Out-Null
    $full
}

function Read-FinalsLog {
    param([Parameter(Mandatory)][string]$Path)
    # The cast turns the $null that Get-Content returns for an empty file into ''.
    if (Test-Path -LiteralPath $Path) { [string](Get-Content -LiteralPath $Path -Raw) } else { '' }
}

# --- Judgment ----------------------------------------------------------------------------------
# A result is { Status = Pass | Fail | Pending; Kind; Stage; Reason }. Kind tells failures apart:
# PortConflict, ProcessExited, ConnectionFailed, Timeout, LaunchError.

function New-FinalsResult {
    param([string]$Status, [string]$Stage, [string]$Reason, [string]$Kind = '')
    [pscustomobject]@{ Status = $Status; Kind = $Kind; Stage = $Stage; Reason = $Reason }
}

function Get-FinalsPortOwner {
    <# Describes what holds the UDP port on loopback or on all addresses; $null when it is free. #>
    param([Parameter(Mandatory)][int]$Port)
    $endpoint = Get-NetUDPEndpoint -LocalPort $Port -ErrorAction SilentlyContinue |
        Where-Object { $_.LocalAddress -in '127.0.0.1', '0.0.0.0', '::' } | Select-Object -First 1
    if (-not $endpoint) { return $null }
    $name = (Get-Process -Id $endpoint.OwningProcess -ErrorAction SilentlyContinue).ProcessName
    "UDP $($endpoint.LocalAddress):$Port is in use by $name (pid $($endpoint.OwningProcess))"
}

function Test-FinalsServerListening {
    param([string]$ServerLog, [Parameter(Mandatory)][int]$Port)
    $stage = 'ServerListening'
    $m = [regex]::Match($ServerLog, 'IpNetDriver listening on port (\d+)\r?\n')
    if (-not $m.Success) { return New-FinalsResult Pending $stage 'server is not listening yet' }
    # When the port is taken the engine silently moves on to the next free one (MaxPortCountToTry).
    $actual = [int]$m.Groups[1].Value
    if ($actual -ne $Port) {
        return New-FinalsResult Fail $stage "server listens on port $actual instead of $Port" 'PortConflict'
    }
    New-FinalsResult Pass $stage "server is listening on port $Port"
}

function Test-FinalsConnection {
    <#
    Judges one server and one client from their log texts, walking the stages in connection order.
    -ServerLogStart: character offset in the server log where this client's attempt begins. Join and
    failure lines before it belong to earlier clients of the same server and are ignored.
    #>
    param([string]$ServerLog, [string]$ClientLog, [Parameter(Mandatory)][int]$Port, [int]$ServerLogStart = 0)

    $listening = Test-FinalsServerListening -ServerLog $ServerLog -Port $Port
    if ($listening.Status -ne 'Pass') { return $listening }
    $ServerLog = $ServerLog.Substring([math]::Min([math]::Max($ServerLogStart, 0), $ServerLog.Length))

    # The map is not checked: the server picks it, and the client asks to join only after loading it.
    $stages = @(
        @{ Name = 'ClientWelcomed'; Log = $ClientLog; Pattern = 'Welcomed by server' }
        @{ Name = 'ServerJoined';   Log = $ServerLog; Pattern = 'Join succeeded:' }
    )
    $waiting = $stages | Where-Object { $_.Log -cnotmatch $_.Pattern } | Select-Object -First 1
    if (-not $waiting) { return New-FinalsResult Pass 'Done' 'client was welcomed and joined' }

    $failure = [regex]::Match("$ClientLog`n$ServerLog", '(NetworkFailure|TravelFailure|PreLogin failure|Join failure): [^\r\n]*')
    if ($failure.Success) { return New-FinalsResult Fail $waiting.Name $failure.Value 'ConnectionFailed' }
    New-FinalsResult Pending $waiting.Name "no log line matches '$($waiting.Pattern)'"
}

function Wait-FinalsJudgment {
    <#
    Polls $Judge (a scriptblock returning a result) until it is not Pending. Fails when a process in
    $Process exits first, or when $TimeoutSec elapses; the result names the stage that was waited on.
    #>
    param(
        [Parameter(Mandatory)][scriptblock]$Judge,
        [Parameter(Mandatory)][int]$TimeoutSec,
        [System.Diagnostics.Process[]]$Process = @()
    )
    # Names are read now because an exited process no longer has one.
    $names = @{}
    foreach ($p in $Process) { $names[$p.Id] = if ($p.HasExited) { 'process' } else { $p.ProcessName } }
    $deadline = (Get-Date).AddSeconds($TimeoutSec)
    while ($true) {
        # Look for exits before reading the logs, so the last lines of an exited process are judged too.
        $exited = @($Process | Where-Object { $_.HasExited })
        $result = & $Judge
        if ($result.Status -eq 'Fail') { return $result }
        if ($exited) {
            $who = ($exited | ForEach-Object { '{0} (pid {1}, exit code {2})' -f $names[$_.Id], $_.Id, $_.ExitCode }) -join ', '
            return New-FinalsResult Fail $result.Stage "exited during the test: $who" 'ProcessExited'
        }
        if ($result.Status -eq 'Pass') { return $result }
        if ((Get-Date) -ge $deadline) {
            return New-FinalsResult Fail $result.Stage "timed out after $TimeoutSec s: $($result.Reason)" 'Timeout'
        }
        Start-Sleep -Milliseconds 500
    }
}

function Write-FinalsResult {
    param([Parameter(Mandatory)]$Result)
    $color = if ($Result.Status -eq 'Pass') { 'Green' } else { 'Red' }
    $kind = if ($Result.Kind) { " $($Result.Kind)" } else { '' }
    Write-Host ('[{0}]{1} stage={2}: {3}' -f $Result.Status.ToUpper(), $kind, $Result.Stage, $Result.Reason) -ForegroundColor $color
}

# --- Process cleanup ---------------------------------------------------------------------------

function Send-FinalsCtrlC {
    <#
    Sends Ctrl+C to the console of a server started with -log. Returns whether it was sent.
    A helper process does it, because the sender has to leave its own console and attach to the server's.
    #>
    param([Parameter(Mandatory)][int]$ProcessId)
    $helper = @'
Add-Type -Namespace Finals -Name Console -MemberDefinition @"
[DllImport("kernel32.dll")] public static extern bool FreeConsole();
[DllImport("kernel32.dll")] public static extern bool AttachConsole(uint processId);
[DllImport("kernel32.dll")] public static extern bool SetConsoleCtrlHandler(System.IntPtr handler, bool add);
[DllImport("kernel32.dll")] public static extern bool GenerateConsoleCtrlEvent(uint ctrlEvent, uint groupId);
"@
[void][Finals.Console]::FreeConsole()
if (-not [Finals.Console]::AttachConsole(__PID__)) { exit 1 }
[void][Finals.Console]::SetConsoleCtrlHandler([IntPtr]::Zero, $true)
if (-not [Finals.Console]::GenerateConsoleCtrlEvent(0, 0)) { exit 1 }
exit 0
'@.Replace('__PID__', "$ProcessId")
    $encoded = [Convert]::ToBase64String([Text.Encoding]::Unicode.GetBytes($helper))
    $shell = Join-Path $env:SystemRoot 'System32\WindowsPowerShell\v1.0\powershell.exe'
    $p = Start-Process $shell -ArgumentList "-NoProfile -EncodedCommand $encoded" -WindowStyle Hidden -PassThru -Wait
    $p.ExitCode -eq 0
}

function Stop-FinalsProcess {
    <#
    Stops exactly the given processes, in order: asks each to exit and kills it only if it is still
    running after $TimeoutSec. Pass the objects returned by StartServer.ps1 and StartClient.ps1.
    #>
    param([System.Diagnostics.Process[]]$Process, [int]$TimeoutSec = 15)
    foreach ($p in $Process) {
        if (-not $p -or $p.HasExited) { continue }
        $label = "$($p.ProcessName) (pid $($p.Id))"
        # A problem with one process must not keep the others from being stopped.
        try {
            $isServer = $p.ProcessName -eq 'FinalsServer'
            $deadline = (Get-Date).AddSeconds($TimeoutSec)
            $asked = $false
            while (-not $p.HasExited -and (Get-Date) -lt $deadline) {
                # A process that is still starting has no window or console yet, so keep trying.
                if (-not $asked) {
                    $p.Refresh()
                    $asked = if ($isServer) { Send-FinalsCtrlC -ProcessId $p.Id } else { $p.CloseMainWindow() }
                }
                [void]$p.WaitForExit(500)
            }
            if ($p.HasExited) { Write-Host "Stopped $label"; continue }
        }
        catch { Write-Warning "Could not ask $label to exit: $_" }
        try {
            if (-not $p.HasExited) {
                $p.Kill()
                [void]$p.WaitForExit(5000)
                Write-Warning "Killed $label"
            }
        }
        catch { Write-Warning "Could not kill ${label}: $_" }
    }
}

Export-ModuleMember -Function Get-FinalsExe, New-FinalsLogDirectory, Resolve-FinalsLogPath, Read-FinalsLog,
    New-FinalsResult, Get-FinalsPortOwner, Test-FinalsServerListening, Test-FinalsConnection,
    Wait-FinalsJudgment, Write-FinalsResult, Stop-FinalsProcess
