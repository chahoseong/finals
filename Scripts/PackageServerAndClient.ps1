<#
.SYNOPSIS
    Builds, cooks and packages the dedicated server and the game client (Development, Win64).

.DESCRIPTION
    Runs the engine's BuildCookRun once per target and archives the result where StartServer.ps1 and
    StartClient.ps1 look for it:
        Saved\Packages\Server\WindowsServer\...   (FinalsServer)
        Saved\Packages\Client\WindowsClient\...   (FinalsClient)
    Only the default map, /Game/Finals/Maps/L_Default, is cooked.

    Each package gets a PackageInfo.txt with the commit it was built from and whether the working tree had
    uncommitted changes, so a test run can name the code it tested.

    The engine is the one the .uproject is associated with (registered under
    HKCU\Software\Epic Games\Unreal Engine\Builds), unless -EngineDir is given.
    Fails before anything is built when a packaged server or client is still running, because their files
    would be locked.

    Exit code: 0 when every requested target was packaged, 1 otherwise. A full build of both targets
    takes about half an hour on this machine.

.EXAMPLE
    ./Scripts/PackageServerAndClient.ps1
    ./Scripts/PackageServerAndClient.ps1 -Target Client
#>
# CmdletBinding rejects parameters this script does not have, instead of ignoring them.
[CmdletBinding()]
param(
    [ValidateSet('Server', 'Client')][string[]]$Target = @('Server', 'Client'),
    # Root of the engine (the folder that contains Engine\). Default: the engine registered for the project.
    [string]$EngineDir
)

$ErrorActionPreference = 'Stop'

$ProjectRoot = (Resolve-Path (Join-Path $PSScriptRoot '..')).Path
$ProjectFile = Join-Path $ProjectRoot 'Finals.uproject'
$PackageRoot = Join-Path $ProjectRoot 'Saved\Packages'

if (-not $EngineDir) {
    $association = (Get-Content -LiteralPath $ProjectFile -Raw | ConvertFrom-Json).EngineAssociation
    $builds = Get-ItemProperty -LiteralPath 'HKCU:\Software\Epic Games\Unreal Engine\Builds' -ErrorAction SilentlyContinue
    if (-not $builds -or -not $builds.$association) {
        throw "Engine '$association' of Finals.uproject is not registered. Pass -EngineDir."
    }
    $EngineDir = $builds.$association
}
$uat = Join-Path $EngineDir 'Engine\Build\BatchFiles\RunUAT.bat'
if (-not (Test-Path -LiteralPath $uat -PathType Leaf)) { throw "RunUAT.bat not found: $uat" }

$running = @(Get-Process FinalsServer, FinalsClient -ErrorAction SilentlyContinue)
if ($running) {
    throw ('Stop the running packaged processes first: ' + (($running | ForEach-Object { "$($_.ProcessName) (pid $($_.Id))" }) -join ', '))
}

$commit = (git -C $ProjectRoot rev-parse HEAD 2>$null)
$dirty = [bool](git -C $ProjectRoot status --porcelain 2>$null)
# Fingerprint of the uncommitted changes, so that two packages built from the same commit can be told apart:
# the diff against HEAD plus the content of every untracked file that is not ignored. Empty when clean.
function Get-WorkingTreeHash {
    $sha = [Security.Cryptography.SHA256]::Create()
    $stream = New-Object IO.MemoryStream
    $diff = [Text.Encoding]::UTF8.GetBytes(((git -C $ProjectRoot diff HEAD --binary 2>$null) -join "`n"))
    $stream.Write($diff, 0, $diff.Length)
    foreach ($file in (git -C $ProjectRoot ls-files --others --exclude-standard 2>$null)) {
        $name = [Text.Encoding]::UTF8.GetBytes("`n$file`n")
        $stream.Write($name, 0, $name.Length)
        $bytes = [IO.File]::ReadAllBytes((Join-Path $ProjectRoot $file))
        $stream.Write($bytes, 0, $bytes.Length)
    }
    -join ($sha.ComputeHash($stream.ToArray()) | ForEach-Object { $_.ToString('x2') })
}
$workingTreeHash = if ($dirty) { Get-WorkingTreeHash } else { '' }

$failed = @()
foreach ($role in $Target) {
    $archive = Join-Path $PackageRoot $role
    $targetArgs = if ($role -eq 'Server') { @('-target=FinalsServer', '-serverconfig=Development') }
                  else { @('-target=FinalsClient', '-clientconfig=Development') }
    $uatArgs = @('BuildCookRun', "-project=$ProjectFile", '-platform=Win64') + $targetArgs + @(
        '-build', '-cook', '-MapsToCook=/Game/Finals/Maps/L_Default', '-stage', '-pak', '-iostore', '-package',
        '-archive', "-archivedirectory=$archive", '-nodebuginfo', '-unattended', '-utf8output'
    )

    Write-Host "=== Packaging $role -> $archive"
    $started = Get-Date
    & $uat @uatArgs
    $exitCode = $LASTEXITCODE
    $elapsed = (Get-Date) - $started
    Write-Host ("=== {0}: exit code {1} after {2:hh\:mm\:ss}" -f $role, $exitCode, $elapsed)

    if ($exitCode -ne 0) { $failed += $role; continue }
    @(
        "Target=Finals$role Development Win64"
        "Commit=$commit"
        "UncommittedChanges=$dirty"
        "WorkingTreeHash=$workingTreeHash"
        "PackagedAt=$((Get-Date).ToString('o'))"
        "Engine=$EngineDir"
    ) | Set-Content -LiteralPath (Join-Path $archive 'PackageInfo.txt') -Encoding ASCII
}

if ($failed) {
    Write-Host "Result: FAIL ($($failed -join ', '))" -ForegroundColor Red
    exit 1
}
Write-Host 'Result: PASS' -ForegroundColor Green
exit 0
