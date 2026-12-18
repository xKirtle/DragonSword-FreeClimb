# Build FreeClimb's pak: for each game skeleton, rebuild it (Blender), import and verify it in Unreal 5.3 and make its
# blueprint (the nodes the mod poses the bones through), cook, and write zz_FreeClimb-WindowsClient_P.pak.
#   .\build.ps1 -Skeletons ch_dana_mesh_body_Skeleton,ch_othello_mesh_body_Skeleton   (default: every skeleton json)
param(
  [string[]]$Skeletons,
  [switch]$Reuse,   # keep the Blender results of an earlier run
  [string]$SkeletonDir = "$env:TEMP\claude\FreeClimbAnim\skeletons",   # from read_skeletons.py
  [string]$Work = "$env:TEMP\claude\FreeClimbAnim\work",
  [string]$Out = "$env:TEMP\claude\FreeClimbAnim\zz_FreeClimb-WindowsClient_P.pak",
  [string]$Blender = "C:\Program Files\Blender Foundation\Blender 5.3\blender.exe",
  [string]$PakWriter = "$env:USERPROFILE\Documents\DragonSword English VO\tools\pakwriter.py"
)
$ErrorActionPreference = 'Stop'
$here = $PSScriptRoot

if (-not $Skeletons) { $Skeletons = Get-ChildItem $SkeletonDir -Filter *.json | ForEach-Object BaseName | Where-Object { $_ -notmatch 'hair' } }
New-Item -ItemType Directory -Force "$Work\fbx" | Out-Null
$items = @()
foreach ($k in $Skeletons) {
  $json = Join-Path $SkeletonDir "$k.json"
  $fbx = Join-Path "$Work\fbx" "$k.fbx"
  if (-not ($Reuse -and (Test-Path $fbx))) { & $Blender -b --factory-startup --python "$here\build_skeleton_fbx.py" -- $json $fbx *> "$Work\fbx\$k.log" }
  if (-not (Test-Path $fbx)) { throw "skeleton build failed for $k (see $Work\fbx\$k.log)" }
  $items += @{ json = $json; fbx = $fbx }
  Write-Host "blender: $k"
}
$manifest = Join-Path $Work 'manifest.json'
@{ items = $items } | ConvertTo-Json -Depth 6 | Set-Content $manifest -Encoding utf8
$env:FC_MANIFEST = $manifest

$ue = "$env:TEMP\FCAnim"
Remove-Item -Recurse -Force "$ue\Content\Mods", "$ue\Saved\Cooked" -ErrorAction SilentlyContinue
& "$here\ue.ps1" -Script build.py *> "$Work\ue_build.log"
$log = Get-ChildItem "$ue\Saved\Logs" -Filter *.log | Sort-Object LastWriteTime | Select-Object -Last 1
Select-String -Path $log.FullName -Pattern 'LogPython: FC |LogPython: Error' | ForEach-Object { $_.Line -replace '^.*LogPython: (FC )?', '' }
& "$here\ue.ps1" -Cook *> "$Work\ue_cook.log"
if ($LASTEXITCODE) { throw "cook failed (see $Work\ue_cook.log)" }

$stage = Join-Path $Work 'pakroot'
Remove-Item -Recurse -Force $stage -ErrorAction SilentlyContinue
New-Item -ItemType Directory -Force "$stage\Mods" | Out-Null
Copy-Item -Recurse "$ue\Saved\Cooked\Windows\FCAnim\Content\Mods\FreeClimb" "$stage\Mods\"
& python -I $PakWriter $stage $Out
