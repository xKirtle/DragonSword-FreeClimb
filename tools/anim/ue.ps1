# Run a script of the FreeClimb animation project in Unreal 5.3, headless. The project is mirrored to a short
# folder (Unreal's cooker fails on long paths).   .\ue.ps1 -Script import_skeleton.py   |   .\ue.ps1 -Cook
param([string]$Script, [switch]$Cook, [string]$EngineDir = "$env:USERPROFILE\Epic Games\UE_5.3", [string]$WorkDir = "$env:TEMP\FCAnim")
$ErrorActionPreference = 'Stop'
$editor = Join-Path $EngineDir 'Engine\Binaries\Win64\UnrealEditor-Cmd.exe'
New-Item -ItemType Directory -Force $WorkDir | Out-Null
Copy-Item (Join-Path $PSScriptRoot 'project\Config') $WorkDir -Recurse -Force
Copy-Item (Join-Path $PSScriptRoot 'project\Scripts') $WorkDir -Recurse -Force
Copy-Item (Join-Path $PSScriptRoot 'project\FCAnim.uproject') $WorkDir -Force
$project = Join-Path $WorkDir 'FCAnim.uproject'
if ($Script) { & $editor $project -run=pythonscript -script="$WorkDir\Scripts\$Script" -unattended -nop4 -nosplash -stdout }
if ($Cook) { & $editor $project -run=cook -targetplatform=Windows -unversioned -unattended -nop4 -nosplash -stdout }
exit $LASTEXITCODE
