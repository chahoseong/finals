<#
.SYNOPSIS
    Runs an off-screen Unreal Editor for this project and plays scenarios in it.

.DESCRIPTION
    start             Starts the editor, without a window, with its own settings file and log directory.
    status            Says whether it runs and whether its code is older than the source.
    run <file.py>     Runs a scenario in it. The scenario gets 'play' (Scripts/Editor/finals_play.py).
                      Results go to -OutDir, by default Saved\Verify\<time>_<name of the scenario>.
    compile           Patches changed .cpp files into the running editor (Live Coding).
    api <pattern>     Searches the editor's Python API and tools.
    stop              Closes the editor that start opened, and only that one.
    build             Builds the editor. The editor must not be running.

    Exit code: 0 when the command worked, 1 when it did not. It says nothing about whether the game
    behaved as intended: judging that is up to whoever wrote the scenario. See Docs/Testing.md.

.EXAMPLE
    ./Scripts/Editor.ps1 start
    ./Scripts/Editor.ps1 run Scripts/Editor/Example.py
    ./Scripts/Editor.ps1 stop
#>
param(
    [Parameter(Mandatory, Position = 0)][ValidateSet('start', 'status', 'run', 'compile', 'api', 'stop', 'build')][string]$Command,
    [Parameter(Position = 1)][string]$Argument,
    [string]$OutDir,
    [ValidateRange(1, 3600)][int]$TimeoutSec = 300
)

$ErrorActionPreference = 'Stop'
$project = (Resolve-Path (Join-Path $PSScriptRoot '..\Finals.uproject')).Path
$association = (Get-Content -LiteralPath $project -Raw | ConvertFrom-Json).EngineAssociation
$engine = (Get-ItemProperty -LiteralPath 'HKCU:\Software\Epic Games\Unreal Engine\Builds' -ErrorAction SilentlyContinue).$association
$python = if ($engine) { Join-Path $engine 'Engine\Binaries\ThirdParty\Python3\3.13\Win64\python.exe' }
if (-not $python -or -not (Test-Path -LiteralPath $python)) { throw "The engine's Python was not found (engine '$association')." }

$arguments = @((Join-Path $PSScriptRoot 'Editor\editor.py'), '--engine', $engine, '--project', $project, '--timeout', $TimeoutSec)
if ($OutDir) { $arguments += '--out', $ExecutionContext.SessionState.Path.GetUnresolvedProviderPathFromPSPath($OutDir) }
$arguments += $Command
if ($Argument) { $arguments += if ($Command -eq 'run') { (Resolve-Path -LiteralPath $Argument).Path } else { $Argument } }
& $python -X utf8 -B @arguments
exit $LASTEXITCODE
