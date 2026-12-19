<#
.SYNOPSIS
    Starts the packaged dedicated server on 127.0.0.1 and returns its process.

.DESCRIPTION
    The server opens a console window (-log), which is what allows it to be stopped cleanly with Ctrl+C.
    Do not add -unattended: with it, Ctrl+C terminates the server at once instead of shutting it down.
    If the calling shell ignores Ctrl+C (Git Bash starts programs that way), the server inherits that and
    Stop-FinalsProcess has to kill it after its timeout.

.EXAMPLE
    ./Scripts/StartServer.ps1
    ./Scripts/StartServer.ps1 -Port 7778
    ./Scripts/StartServer.ps1 -ExecCmds 'Finals.Trace.Movement 1'
#>
param(
    [ValidateRange(1, 65535)][int]$Port = 7777,
    # New .log file. Default: Saved\Logs\Local\<time>_<id>\Server.log
    [string]$LogPath,
    # Console commands to run at startup. Commands cannot contain commas or double quotes.
    [ValidatePattern('^[^",]+$')][string[]]$ExecCmds
)

$ErrorActionPreference = 'Stop'
Import-Module (Join-Path $PSScriptRoot 'FinalsTestCommon.psm1') -Force

$exe = Get-FinalsExe -Role Server
$owner = Get-FinalsPortOwner -Port $Port
if ($owner) { throw "Port conflict: $owner" }
if (-not $LogPath) { $LogPath = Join-Path (New-FinalsLogDirectory -Folder 'Local') 'Server.log' }
$LogPath = Resolve-FinalsLogPath -Path $LogPath

Write-Host "Starting server on 127.0.0.1:$Port (log: $LogPath)"
$arguments = @('-log', '-MULTIHOME=127.0.0.1', "-port=$Port", "-abslog=`"$LogPath`"")
if ($ExecCmds) { $arguments += "-ExecCmds=`"$($ExecCmds -join ',')`"" }
$process = Start-Process $exe -PassThru -ArgumentList $arguments
# Opens the handle now; without it ExitCode is not available after the process has exited.
$null = $process.Handle
$process
