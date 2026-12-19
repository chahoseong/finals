<#
.SYNOPSIS
    Starts a packaged game client that connects to a server, and returns its process.

.DESCRIPTION
    -NetEmulation selects a [PacketSimulationProfile.<Name>] section of Config/DefaultEngine.ini. The
    package must have been built with those profiles. Keep the ValidateSet below in sync with them.

    -DisablePsoPrecaching is a workaround for a client that hangs while starting (seen in about 5% of the
    D3D12 launches with NVIDIA driver 621.47). It affects this launch only. New effects may then hitch
    when first drawn, so leave it off when measuring performance.

.EXAMPLE
    ./Scripts/StartClient.ps1
    ./Scripts/StartClient.ps1 -Name A -NetEmulation Good
    ./Scripts/StartClient.ps1 -ExecCmds 'stat fps', 'stat net'
    ./Scripts/StartClient.ps1 -DisablePsoPrecaching
#>
param(
    [ValidatePattern('^[^-\s"][^\s"]*$')][string]$Address = '127.0.0.1:7777',
    # Names the default log file; keeps the logs of several clients apart.
    [ValidatePattern('^[\w-]+$')][string]$Name = 'Client',
    [ValidateSet('Off', 'Good', 'Average', 'Bad')][string]$NetEmulation = 'Off',
    # New .log file. Default: Saved\Logs\Local\<time>_<id>\<Name>.log
    [string]$LogPath,
    [int]$ResX = 1280,
    [int]$ResY = 720,
    # Window position on the desktop. Default: chosen by Windows.
    [int]$WinX = -1,
    [int]$WinY = -1,
    # Console commands to run at startup. Commands cannot contain commas or double quotes.
    [ValidatePattern('^[^",]+$')][string[]]$ExecCmds,
    [switch]$DisablePsoPrecaching
)

$ErrorActionPreference = 'Stop'
Import-Module (Join-Path $PSScriptRoot 'FinalsTestCommon.psm1') -Force

$exe = Get-FinalsExe -Role Client
if (-not $LogPath) { $LogPath = Join-Path (New-FinalsLogDirectory -Folder 'Local') "$Name.log" }
$LogPath = Resolve-FinalsLogPath -Path $LogPath

# The address has to come first: the engine takes the first argument without a dash as the URL to open.
$arguments = @(
    $Address, '-windowed', "-ResX=$ResX", "-ResY=$ResY",
    "-PktEmulationProfile=$NetEmulation", "-abslog=`"$LogPath`""
)
if ($WinX -ge 0 -and $WinY -ge 0) { $arguments += "-WinX=$WinX", "-WinY=$WinY" }
if ($ExecCmds) { $arguments += "-ExecCmds=`"$($ExecCmds -join ',')`"" }
# -dpcvars, not -ExecCmds: the engine applies it before it creates the renderer, which starts precaching.
if ($DisablePsoPrecaching) { $arguments += '-dpcvars=r.PSOPrecaching=0' }

$precaching = if ($DisablePsoPrecaching) { ', PSO precaching disabled' } else { '' }
Write-Host "Starting client '$Name' -> $Address, NetEmulation=$NetEmulation$precaching (log: $LogPath)"
$process = Start-Process $exe -PassThru -ArgumentList $arguments
# Opens the handle now; without it ExitCode is not available after the process has exited.
$null = $process.Handle
$process
