param(
  [string]$Out = 'game',
  [string]$Modes = 'normal,reversible,morph,simple,morph_heavy,psy',
  [int]$Stage = 3,
  [int]$Mode = 0,
  [switch]$NoBake
)
$ErrorActionPreference = 'Stop'
$buildArgs = @('--out', $Out, '--modes', $Modes, '--stage', $Stage, '--mode', $Mode)
if (-not $NoBake) { $buildArgs += '--bake' }
& python (Join-Path $PSScriptRoot '../tools/build_game.py') @buildArgs
if ($LASTEXITCODE -ne 0) { throw 'Game build failed' }
