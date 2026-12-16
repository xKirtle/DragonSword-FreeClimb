# Copies the FreeClimb mod into the game's UE4SS Mods folder: the Lua script and the native part (dlls/main.dll,
# built with CMake into native/build; see native/CMakeLists.txt). The game must be closed to replace the DLL.
# -DebugKeys installs the script with DEBUG = true (F7 toggle, F6 probe);
# the copy in this repo stays DEBUG = false.
param(
  [string]$GameDir = 'C:\Program Files (x86)\Steam\steamapps\common\DragonSword  Awakening',
  [switch]$DebugKeys,
  [string]$BuildDir = (Join-Path $PSScriptRoot "..\native\build"),
  # animation build output (tools\anim\build.ps1): the pak and the limb paths
  [string]$AnimDir = "$env:TEMP\claude\FreeClimbAnim"
)
$ErrorActionPreference = 'Stop'
$mods = Join-Path $GameDir 'DS\Binaries\Win64\ue4ss\Mods'
if (-not (Test-Path $mods)) { throw "UE4SS Mods folder not found: $mods (is UE4SS installed?)" }
$dst = Join-Path $mods 'FreeClimb'
New-Item -ItemType Directory -Force (Join-Path $dst 'Scripts') | Out-Null

$lua = Get-Content (Join-Path $PSScriptRoot '..\FreeClimb\Scripts\main.lua') -Raw
if ($DebugKeys) {
  $lua = $lua -replace 'DEBUG = false', 'DEBUG = true '
  if ($lua -notmatch 'DEBUG = true') { throw 'could not switch DEBUG on' }
}
[IO.File]::WriteAllText((Join-Path $dst 'Scripts\main.lua'), $lua, (New-Object Text.UTF8Encoding $false))
if (-not (Test-Path (Join-Path $dst 'enabled.txt'))) { New-Item -ItemType File (Join-Path $dst 'enabled.txt') | Out-Null }
Write-Host ("Installed the Lua script to $dst" + $(if ($DebugKeys) { ' (debug keys on)' } else { '' }))

$dll = Get-ChildItem $BuildDir -Recurse -Filter 'main.dll' -ErrorAction SilentlyContinue |
       Where-Object { $_.FullName -match 'Game__Shipping__Win64' } | Sort-Object LastWriteTime -Descending | Select-Object -First 1
$target = Join-Path $dst 'dlls\main.dll'
if (-not $dll) {
  Write-Warning 'No built DLL in native\build: build the native part first (see native\CMakeLists.txt)'
} elseif ((Test-Path $target) -and ((Get-FileHash $target).Hash -eq (Get-FileHash $dll.FullName).Hash)) {
  Write-Host 'Native part already up to date'
} elseif (Get-Process DSClient-Win64-Shipping -ErrorAction SilentlyContinue) {
  Write-Warning 'The game is running: close it, then run this again to install the native part'
} else {
  New-Item -ItemType Directory -Force (Join-Path $dst 'dlls') | Out-Null
  Copy-Item $dll.FullName $target -Force
  Write-Host "Installed the native part to $target"
}

$pak = Join-Path $AnimDir 'zz_FreeClimb-WindowsClient_P.pak'
if (Test-Path $pak) {
  $paks = Join-Path $GameDir 'DS\Content\Paks'
  if (Get-Process DSClient-Win64-Shipping -ErrorAction SilentlyContinue) {
    Write-Warning 'The game is running: close it, then run this again to install the animation pak'
  } else {
    Copy-Item $pak $paks -Force
    Write-Host "Installed the animation pak to $paks"
  }
  $limbs = Join-Path $AnimDir 'limbs'
  if (Test-Path $limbs) {
    Remove-Item -Recurse -Force (Join-Path $dst 'limbs') -ErrorAction SilentlyContinue
    Copy-Item $limbs (Join-Path $dst 'limbs') -Recurse
    Write-Host 'Installed the limb paths'
  }
} else {
  Write-Warning "No animation pak in $AnimDir (run tools\anim\build.ps1): climbing runs without animation"
}

# The recording scenarios and their keys (tools\film\README.md): only with -DebugKeys. Scenes saved in the game stay.
if ($DebugKeys) {
  New-Item -ItemType Directory -Force (Join-Path $dst 'film\scenes') | Out-Null
  Copy-Item (Join-Path $PSScriptRoot 'film\scenes\*.txt') (Join-Path $dst 'film\scenes') -Force
}
