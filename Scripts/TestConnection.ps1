<#
.SYNOPSIS
    Starts one packaged server and one client and judges from their logs whether the client joined.

.DESCRIPTION
    Passes when the server listens on the port, the client is welcomed and loads the server's map, and
    the server logs "Join succeeded". It does not check how long the connection holds afterwards.
    Each run writes to its own directory, Saved\Logs\ConnectTest\<time>_<id>.
    Exit code: 0 when the test passes, 1 when it fails.

.EXAMPLE
    ./Scripts/TestConnection.ps1
    ./Scripts/TestConnection.ps1 -Port 7778 -TimeoutSec 60
#>
param(
    [ValidateRange(1, 65535)][int]$Port = 7777,
    # Applies to each wait: the server starting to listen, then the client joining.
    [ValidateRange(1, 3600)][int]$TimeoutSec = 120
)

$ErrorActionPreference = 'Stop'
Import-Module (Join-Path $PSScriptRoot 'FinalsTestCommon.psm1') -Force

$server = $null
$client = $null
$logDir = $null
$stage = 'Precheck'
try {
    $null = Get-FinalsExe -Role Server
    $null = Get-FinalsExe -Role Client
    $owner = Get-FinalsPortOwner -Port $Port
    if ($owner) {
        $result = New-FinalsResult Fail $stage $owner 'PortConflict'
    }
    else {
        $logDir = New-FinalsLogDirectory -Folder 'ConnectTest'
        $serverLog = Join-Path $logDir 'Server.log'
        $clientLog = Join-Path $logDir 'Client.log'

        $stage = 'StartServer'
        $server = & (Join-Path $PSScriptRoot 'StartServer.ps1') -Port $Port -LogPath $serverLog
        $result = Wait-FinalsJudgment -TimeoutSec $TimeoutSec -Process $server -Judge {
            Test-FinalsServerListening -ServerLog (Read-FinalsLog $serverLog) -Port $Port
        }
        if ($result.Status -eq 'Pass') {
            $stage = 'StartClient'
            $client = & (Join-Path $PSScriptRoot 'StartClient.ps1') -Address "127.0.0.1:$Port" -LogPath $clientLog
            $result = Wait-FinalsJudgment -TimeoutSec $TimeoutSec -Process $server, $client -Judge {
                Test-FinalsConnection -ServerLog (Read-FinalsLog $serverLog) -ClientLog (Read-FinalsLog $clientLog) -Port $Port
            }
        }
    }
}
catch {
    $result = New-FinalsResult Fail $stage "$_" 'LaunchError'
}
finally {
    # The client goes first, so that it leaves while the server is still there.
    Stop-FinalsProcess -Process $client, $server
}

Write-FinalsResult $result
if ($logDir) { Write-Host "Logs: $logDir" }
exit ([int]($result.Status -ne 'Pass'))
