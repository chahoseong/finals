<#
.SYNOPSIS
    Prepares the Lyra character, rifle and rifle animations under Content\ThirdParty\Lyra from a local
    copy of the Lyra Starter Game.

.DESCRIPTION
    Lyra's content may not be redistributed, so it is not in the repository (see .gitignore). Anyone who
    has the Lyra Starter Game from Fab can recreate it with this script. See Docs\ExternalContent.md.

    1. Copies the packages listed in LyraContent.txt from the Lyra project into a staging project
       (Saved\ExternalContent\LyraStaging) that uses Finals' config and editor binaries, so the
       CoreRedirects in Config\DefaultEngine.ini turn Lyra's notify and physical material classes
       into Finals classes while the packages load.
    2. Runs LyraContent.py there: records the clips' data, moves every package from /Game/<folder> to
       /Game/ThirdParty/Lyra/<folder>, removes the redirectors and saves everything.
    3. Copies the result to the destination (Content\ThirdParty\Lyra by default).
    4. Unless -SkipVerify, runs LyraContent.py in Finals to compare the data there with step 2.

    Never deletes an existing destination. With -Replace it is moved to Saved\ExternalContent\Backup-<time>.
    Build the FinalsEditor target first: the staging project loads Finals' module from Binaries\Win64.
    Logs and reports are written to Saved\ExternalContent\<time>\.

    Exit code: 0 when the content was prepared and, unless skipped, verified without differences.

.EXAMPLE
    ./Scripts/ExternalContent/Prepare-LyraContent.ps1 -LyraDir 'D:\Projects\LyraStarterGame'
.EXAMPLE
    # Prepare a second copy elsewhere, for example to check that the result can be reproduced.
    ./Scripts/ExternalContent/Prepare-LyraContent.ps1 -Destination 'D:\Temp\Lyra' -StagingDir 'D:\Temp\LyraStaging' -SkipVerify
.EXAMPLE
    # Check the content already in Finals again, for example after changing the redirects.
    ./Scripts/ExternalContent/Prepare-LyraContent.ps1 -VerifyOnly
#>
[CmdletBinding()]
param(
    # The Lyra Starter Game project folder (contains LyraStarterGame.uproject). Default: next to Finals.
    [string]$LyraDir,
    # Where the prepared /Game/ThirdParty/Lyra folder goes. Default: Content\ThirdParty\Lyra in Finals.
    [string]$Destination,
    # Scratch project used for the move. Must not exist yet, or be one this script created.
    [string]$StagingDir,
    # Move an existing destination aside instead of stopping.
    [switch]$Replace,
    # Do not run the comparison in Finals (used when the destination is not Finals' Content folder).
    [switch]$SkipVerify,
    # Only run the comparison in Finals, against the record of the most recent preparation.
    [switch]$VerifyOnly,
    # Root of the engine (the folder that contains Engine\). Default: the engine registered for the project.
    [string]$EngineDir
)

$ErrorActionPreference = 'Stop'

$ProjectRoot = (Resolve-Path (Join-Path $PSScriptRoot '..\..')).Path
$ProjectFile = Join-Path $ProjectRoot 'Finals.uproject'
$Manifest = Join-Path $PSScriptRoot 'LyraContent.txt'
$EditorScript = (Join-Path $PSScriptRoot 'LyraContent.py').Replace('\', '/')
$StagingMarker = '.finals-lyra-staging'
# Top-level Lyra folders the manifest uses (LyraContent.py moves the same ones).
$oldFolders = 'Characters', 'Effects', 'PhysicsMaterials', 'Weapons'

if (-not $LyraDir) { $LyraDir = Join-Path (Split-Path $ProjectRoot -Parent) 'LyraStarterGame' }
if (-not $Destination) { $Destination = Join-Path $ProjectRoot 'Content\ThirdParty\Lyra' }
if (-not $StagingDir) { $StagingDir = Join-Path $ProjectRoot 'Saved\ExternalContent\LyraStaging' }
$DefaultDestination = [IO.Path]::GetFullPath((Join-Path $ProjectRoot 'Content\ThirdParty\Lyra'))
$Destination = [IO.Path]::GetFullPath($Destination)
$StagingDir = [IO.Path]::GetFullPath($StagingDir)
if (-not $SkipVerify -and $Destination -ne $DefaultDestination) {
    throw 'Verification reads /Game/ThirdParty/Lyra in Finals. Pass -SkipVerify for another destination.'
}

$lyraProject = Join-Path $LyraDir 'LyraStarterGame.uproject'
if (-not $VerifyOnly -and -not (Test-Path -LiteralPath $lyraProject -PathType Leaf)) {
    throw "Lyra Starter Game not found at '$LyraDir'. Get it from Fab and pass its folder with -LyraDir."
}

if (-not $EngineDir) {
    $association = (Get-Content -LiteralPath $ProjectFile -Raw | ConvertFrom-Json).EngineAssociation
    $builds = Get-ItemProperty -LiteralPath 'HKCU:\Software\Epic Games\Unreal Engine\Builds' -ErrorAction SilentlyContinue
    if (-not $builds -or -not $builds.$association) {
        throw "Engine '$association' of Finals.uproject is not registered. Pass -EngineDir."
    }
    $EngineDir = $builds.$association
}
$editor = Join-Path $EngineDir 'Engine\Binaries\Win64\UnrealEditor-Cmd.exe'
if (-not (Test-Path -LiteralPath $editor -PathType Leaf)) { throw "UnrealEditor-Cmd.exe not found: $editor" }

$binaries = Join-Path $ProjectRoot 'Binaries\Win64'
$moduleFiles = 'UnrealEditor-FinalsGame.dll', 'UnrealEditor.modules', 'FinalsEditor.target'
foreach ($file in $moduleFiles) {
    if (-not (Test-Path -LiteralPath (Join-Path $binaries $file) -PathType Leaf)) {
        throw "Binaries\Win64\$file is missing. Build the FinalsEditor target first."
    }
}

if (-not $VerifyOnly -and (Test-Path -LiteralPath $Destination) -and -not $Replace) {
    throw "'$Destination' already exists. Pass -Replace to move it aside and prepare it again."
}
if (-not $VerifyOnly -and (Test-Path -LiteralPath $StagingDir)) {
    if (-not (Test-Path -LiteralPath (Join-Path $StagingDir $StagingMarker))) {
        throw "'$StagingDir' exists and was not created by this script. Choose another -StagingDir."
    }
    Remove-Item -LiteralPath $StagingDir -Recurse -Force
}

$runDir = Join-Path $ProjectRoot ('Saved\ExternalContent\' + (Get-Date -Format 'yyyyMMdd-HHmmss'))
New-Item -ItemType Directory -Force -Path $runDir | Out-Null

# Errors the editor logged, without the copies it repeats in its closing summary.
function Get-LoggedError([string]$Log) {
    @(Select-String -LiteralPath $Log -Pattern '(Error|Fatal):' |
        Where-Object { $_.Line -notmatch 'LogInit: Display:' } | ForEach-Object { $_.Line })
}

# Runs LyraContent.py. With -AllowOldPathErrors, errors about packages at Lyra's original paths are
# reported but do not fail the step: while the staging project moves the packages, the engine reloads
# some of the copies left at the old paths and logs errors about them. Those copies are discarded.
function Invoke-Editor([string]$Project, [hashtable]$Environment, [string]$Name, [switch]$AllowOldPathErrors) {
    $log = Join-Path $runDir "$Name.log"
    Write-Host "Running $Name (log: $log)"
    foreach ($key in $Environment.Keys) { Set-Item -LiteralPath "Env:$key" -Value $Environment[$key] }
    # -NoAssetRegistryCacheRead: the registry does not notice files added by swapping a whole folder. Reading
    # its old cache, it leaves them out, and cooking then fails on them. This run writes the cache anew.
    $editorArgs = @("`"$Project`"", '-run=pythonscript', "-script=`"$EditorScript`"",
        '-unattended', '-nop4', '-nosplash', '-NoSound', '-NoAssetRegistryCacheRead', "-abslog=`"$log`"")
    # The editor also prints its whole log. Keep the console readable.
    $process = Start-Process -FilePath $editor -ArgumentList $editorArgs -NoNewWindow -Wait -PassThru `
        -RedirectStandardOutput (Join-Path $runDir "$Name.stdout.txt") -RedirectStandardError (Join-Path $runDir "$Name.stderr.txt")
    foreach ($key in $Environment.Keys) { Remove-Item -LiteralPath "Env:$key" }
    if (-not (Select-String -LiteralPath $log -Pattern 'Python script executed successfully' -Quiet)) {
        throw "$Name failed: the script did not finish. See $log"
    }
    $errors = Get-LoggedError $log
    if ($AllowOldPathErrors) {
        $stagingContent = [regex]::Escape((Join-Path $StagingDir 'Content\'))
        $unexpected = @($errors | Where-Object {
            $_ -match 'ThirdParty' -or ($_ -notmatch "/Game/($($oldFolders -join '|'))/" -and $_ -notmatch $stagingContent) })
        if ($unexpected) {
            $unexpected | Select-Object -First 10 | ForEach-Object { Write-Host "  $_" }
            throw "$Name logged $($unexpected.Count) errors about the prepared packages. See $log"
        }
        if ($errors) { Write-Host "$Name logged $($errors.Count) errors about the discarded copies at the old paths (expected)." }
    }
    elseif ($process.ExitCode -ne 0 -or $errors) {
        $errors | Select-Object -First 10 | ForEach-Object { Write-Host "  $_" }
        throw "$Name failed (exit code $($process.ExitCode), $($errors.Count) errors). See $log"
    }
    return $log
}

if ($VerifyOnly) {
    $latest = Get-ChildItem -LiteralPath (Join-Path $ProjectRoot 'Saved\ExternalContent') -Directory |
        Where-Object { Test-Path -LiteralPath (Join-Path $_.FullName 'before.json') } | Sort-Object Name | Select-Object -Last 1
    if (-not $latest) { throw 'No earlier preparation found under Saved\ExternalContent.' }
    $before = Join-Path $latest.FullName 'before.json'
    Write-Host "Comparing with $before"
}
else {
    # 1. Staging project: Finals' project file, config and editor module, and the Lyra packages at their
    #    original paths so their references still resolve.
    $packages = @(Get-Content -LiteralPath $Manifest | Where-Object { $_ -and -not $_.StartsWith('#') } | ForEach-Object { $_.Trim() })
    $lyraContent = Join-Path $LyraDir 'Content'
    $missing = @($packages | Where-Object { -not (Test-Path -LiteralPath (Join-Path $lyraContent "$_.uasset") -PathType Leaf) })
    if ($missing) { throw "Lyra is missing $($missing.Count) packages of the manifest, for example $($missing[0]). Is it another version?" }

    New-Item -ItemType Directory -Force -Path (Join-Path $StagingDir 'Binaries\Win64') | Out-Null
    Set-Content -LiteralPath (Join-Path $StagingDir $StagingMarker) -Value 'Created by Prepare-LyraContent.ps1. Safe to delete.'
    Copy-Item -LiteralPath $ProjectFile -Destination $StagingDir
    Copy-Item -LiteralPath (Join-Path $ProjectRoot 'Config') -Destination $StagingDir -Recurse
    foreach ($file in $moduleFiles) { Copy-Item -LiteralPath (Join-Path $binaries $file) -Destination (Join-Path $StagingDir 'Binaries\Win64') }
    foreach ($package in $packages) {
        $target = Join-Path $StagingDir "Content\$package.uasset"
        New-Item -ItemType Directory -Force -Path (Split-Path $target -Parent) | Out-Null
        Copy-Item -LiteralPath (Join-Path $lyraContent "$package.uasset") -Destination $target
    }
    Write-Host "Copied $($packages.Count) packages from $lyraContent"

    # 2. Move and resave in the staging project.
    $before = Join-Path $runDir 'before.json'
    Invoke-Editor (Join-Path $StagingDir 'Finals.uproject') @{ LYRA_CONTENT_MODE = 'prepare'; LYRA_CONTENT_OUT = $before } 'Prepare' -AllowOldPathErrors | Out-Null
    $prepared = Join-Path $StagingDir 'Content\ThirdParty\Lyra'
    $preparedCount = @(Get-ChildItem -LiteralPath $prepared -Recurse -File -Filter *.uasset).Count
    if ($preparedCount -ne $packages.Count) { throw "Expected $($packages.Count) prepared packages, found $preparedCount." }

    # 3. Copy to the destination, keeping any previous copy.
    if (Test-Path -LiteralPath $Destination) {
        $backup = Join-Path $ProjectRoot ('Saved\ExternalContent\Backup-' + (Split-Path $runDir -Leaf))
        Move-Item -LiteralPath $Destination -Destination $backup
        Write-Host "Moved the previous content to $backup"
    }
    New-Item -ItemType Directory -Force -Path (Split-Path $Destination -Parent) | Out-Null
    Copy-Item -LiteralPath $prepared -Destination $Destination -Recurse

    $lyraVersion = (Get-Content -LiteralPath $lyraProject -Raw | ConvertFrom-Json).EngineAssociation
    [ordered]@{
        Source         = $lyraContent
        LyraEngine     = $lyraVersion
        Packages       = $packages.Count
        Destination    = $Destination
        FinalsCommit   = (git -C $ProjectRoot rev-parse HEAD 2>$null)
        PreparedAt     = (Get-Date).ToString('s')
    } | ConvertTo-Json | Set-Content -LiteralPath (Join-Path $runDir 'PrepareInfo.json')
    Write-Host "Prepared $preparedCount packages in $Destination"
}

# 4. Compare what Finals loads with what the staging project recorded before the move.
if (-not $SkipVerify) {
    $after = Join-Path $runDir 'after.json'
    Invoke-Editor $ProjectFile @{ LYRA_CONTENT_MODE = 'verify'; LYRA_CONTENT_BEFORE = $before; LYRA_CONTENT_OUT = $after } 'Verify' | Out-Null
    $result = Get-Content -LiteralPath $after -Raw | ConvertFrom-Json
    Write-Host "Compared $($result.compared) assets, found $($result.found), differences: $($result.differences.Count)"
    if ($result.differences.Count -gt 0 -or $result.compared -ne $result.found) {
        $result.differences | Select-Object -First 20 | ForEach-Object { Write-Host "  $_" }
        throw "The prepared content differs from Lyra's. See $after"
    }
}
Write-Host "Reports: $runDir"
