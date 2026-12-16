# Compile the FCAnimTools editor plugin for Unreal 5.3 into the animation project's work folder.
param([string]$EngineDir = "$env:USERPROFILE\Epic Games\UE_5.3", [string]$WorkDir = "$env:TEMP\FCAnim")
$ErrorActionPreference = 'Stop'
$src = Join-Path $PSScriptRoot 'plugin\FCAnimTools'
$stage = "$env:TEMP\claude\FCAT"   # short path: UBT's intermediate paths get long
Remove-Item -Recurse -Force $stage -ErrorAction SilentlyContinue
New-Item -ItemType Directory -Force "$stage\src" | Out-Null
Copy-Item "$src\*" "$stage\src" -Recurse
& (Join-Path $EngineDir 'Engine\Build\BatchFiles\RunUAT.bat') BuildPlugin -Plugin="$stage\src\FCAnimTools.uplugin" -Package="$stage\out" -TargetPlatforms=Win64
if ($LASTEXITCODE) { throw "plugin build failed ($LASTEXITCODE)" }
$dest = Join-Path $WorkDir 'Plugins\FCAnimTools'
Remove-Item -Recurse -Force $dest -ErrorAction SilentlyContinue
New-Item -ItemType Directory -Force (Split-Path $dest) | Out-Null
Copy-Item "$stage\out" $dest -Recurse
Write-Host "plugin installed to $dest"
