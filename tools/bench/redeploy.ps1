param([string]$BuildDir = $(if ($env:FC_BUILD_DIR) { $env:FC_BUILD_DIR } else { "$PSScriptRoot/../../native/build" }))
# Build the native part, close the game, install, relaunch, and restore its window.
$root = Split-Path (Split-Path $PSScriptRoot)
$env:PATH = "$HOME\.cargo\bin;$env:PATH"
# The build folder must be configured from THIS project's native folder (CMakeLists.txt says how) and have a short path.
# One made from another copy of the source builds that copy instead.
$build = $BuildDir
$src = (Select-String -Path "$build/CMakeCache.txt" -Pattern '^CMAKE_HOME_DIRECTORY:INTERNAL=(.*)$').Matches[0].Groups[1].Value
if ((Resolve-Path $src).Path -ne (Resolve-Path "$root/native").Path) { "BUILD FAILED: $build builds $src, not this project"; exit 1 }
& "C:\Program Files\Microsoft Visual Studio\2022\Community\Common7\IDE\CommonExtensions\Microsoft\CMake\CMake\bin\cmake.exe" --build $build --config Game__Shipping__Win64 --target FreeClimbNative 2>&1 | Select-String " error |FreeClimbNative.vcxproj ->" | ForEach-Object { $_.Line -replace '.*dllmain.cpp','dllmain.cpp' } | Select-Object -First 10
if ($LASTEXITCODE -ne 0) { "BUILD FAILED"; exit 1 }
Get-Process DSClient-Win64-Shipping -ErrorAction SilentlyContinue | Stop-Process -Force
$t=0; while ((Get-Process DSClient-Win64-Shipping -ErrorAction SilentlyContinue) -and $t -lt 60) { Start-Sleep 1; $t++ }
Start-Sleep 3
& "$root\tools\install.ps1" -DebugKeys -BuildDir "$build\Game__Shipping__Win64" *>&1 | Out-String | Select-String "native part" | ForEach-Object { $_.Line.Trim() }
Start-Process "steam://rungameid/4570720"
$t=0; while (-not (Get-Process DSClient-Win64-Shipping -ErrorAction SilentlyContinue) -and $t -lt 90) { Start-Sleep 3; $t+=3 }
Start-Sleep 30
& "$PSScriptRoot\restore_game.ps1"
Start-Sleep 5
& "$PSScriptRoot\restore_game.ps1"
