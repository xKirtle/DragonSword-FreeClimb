# Build FreeClimb's animation pak: for each game skeleton, rebuild it (Blender), import and verify it in Unreal 5.3 and
# make its blueprint, cook, and write zz_FreeClimb-WindowsClient_P.pak. The -Animated ones also get the Mixamo
# animations retargeted onto them, for the older animation-led climbing.
#   .\build.ps1 -Skeletons ch_dana_mesh_body_Skeleton,ch_othello_mesh_body_Skeleton   (default: every skeleton json)
param(
  [string[]]$Skeletons,
  # the ones that also get the retargeted animations of the older climbing (Climbing = 0); about 3 minutes each
  [string[]]$Animated = @('ch_dana_mesh_body_Skeleton', 'ch_othello_mesh_body_Skeleton'),
  [switch]$Reuse,   # keep the Blender results of an earlier run
  [string]$SkeletonDir = "$env:TEMP\claude\FreeClimbAnim\skeletons",   # from read_skeletons.py
  [string]$Mixamo = "$env:USERPROFILE\Downloads\Mixamo",
  [string]$Work = "$env:TEMP\claude\FreeClimbAnim\work",
  [string]$Out = "$env:TEMP\claude\FreeClimbAnim\zz_FreeClimb-WindowsClient_P.pak",
  [string]$Blender = "C:\Program Files\Blender Foundation\Blender 5.3\blender.exe",
  [string]$PakWriter = "$env:USERPROFILE\Documents\DragonSword English VO\tools\pakwriter.py"
)
$ErrorActionPreference = 'Stop'
$here = $PSScriptRoot
# Mixamo file -> the name the mod loads
# The first is the climbing loop; the others have their hips moved to where it holds them (FC_HIPS_TARGET).
$AnimNames = [ordered]@{ 'Climbing Up Wall' = 'FC_ClimbUp'; 'Braced Hang Shimmy (1)' = 'FC_ShimmyR'; 'Braced Hang Shimmy' = 'FC_ShimmyL' }

if (-not $Skeletons) { $Skeletons = Get-ChildItem $SkeletonDir -Filter *.json | ForEach-Object BaseName | Where-Object { $_ -notmatch 'hair' } }
New-Item -ItemType Directory -Force "$Work\fbx", "$Work\anim" | Out-Null
$items = @()
foreach ($k in $Skeletons) {
  $json = Join-Path $SkeletonDir "$k.json"
  $fbx = Join-Path "$Work\fbx" "$k.fbx"
  if (-not ($Reuse -and (Test-Path $fbx))) { & $Blender -b --factory-startup --python "$here\build_skeleton_fbx.py" -- $json $fbx *> "$Work\fbx\$k.log" }
  if (-not (Test-Path $fbx)) { throw "skeleton build failed for $k (see $Work\fbx\$k.log)" }
  $animList = @()
  $env:FC_HIPS_TARGET = $null
  foreach ($a in $AnimNames.Keys) {
    if ($Animated -notcontains $k) { break }
    $name = $AnimNames[$a]
    $afbx = Join-Path "$Work\anim" "${k}_$name.fbx"; $chk = "$afbx.check.json"
    if (-not ($Reuse -and (Test-Path $afbx))) { & $Blender -b --factory-startup --python "$here\retarget_blender.py" -- $json (Join-Path $Mixamo "$a.fbx") $afbx $chk *> "$afbx.log" }
    if (-not (Test-Path $afbx)) { throw "retarget failed: $k / $a (see $afbx.log)" }
    if (-not $env:FC_HIPS_TARGET) {
      $m = Select-String -Path "$afbx.log" -Pattern 'RETARGET hips mean (\S+)' | Select-Object -First 1
      if ($m) { $env:FC_HIPS_TARGET = $m.Matches[0].Groups[1].Value }
    }
    $animList += @{ fbx = $afbx; name = $name; check = $chk }
  }
  $env:FC_HIPS_TARGET = $null
  $items += @{ json = $json; fbx = $fbx; anims = @($animList) }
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
# limb paths for the mod (Mods\FreeClimb\limbs\<skeleton>\<anim>.txt)
$limbs = Join-Path (Split-Path $Out) 'limbs'
Remove-Item -Recurse -Force $limbs -ErrorAction SilentlyContinue
foreach ($k in $Skeletons) { foreach ($a in $AnimNames.Keys) {
  $name = $AnimNames[$a]; $src = Join-Path "$Work\anim" "${k}_$name.limbs.txt"
  if (Test-Path $src) { New-Item -ItemType Directory -Force "$limbs\$k" | Out-Null; Copy-Item $src "$limbs\$k\$name.txt" }
} }
Write-Host "limb paths: $limbs"
