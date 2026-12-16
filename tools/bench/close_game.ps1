# Close the game: ask its window to close, as its X button does, so it can finish saving. Never force it: a killed game says
# "the save file is corrupted, so a backup file is being loaded" on the next start. If it doesn't close, this fails (exit 1) and
# it's up to the player. The saves are copied first, to Documents\DragonSword save backups (the last 10 are kept).
param([int]$Wait = 120, [string]$Saves = 'C:\Program Files (x86)\Steam\steamapps\common\DragonSword  Awakening\DS\Saved\SaveGames')
Add-Type @"
using System; using System.Runtime.InteropServices; using System.Text;
public static class FcClose {
  public delegate bool EnumProc(IntPtr h, IntPtr p);
  [DllImport("user32.dll")] public static extern bool EnumWindows(EnumProc f, IntPtr p);
  [DllImport("user32.dll")] public static extern uint GetWindowThreadProcessId(IntPtr h, out uint pid);
  [DllImport("user32.dll")] public static extern bool PostMessage(IntPtr h, uint m, IntPtr w, IntPtr l);
  [DllImport("user32.dll", CharSet=CharSet.Unicode)] public static extern int GetClassName(IntPtr h, StringBuilder s, int n);
}
"@
$p = Get-Process DSClient-Win64-Shipping -ErrorAction SilentlyContinue
if (-not $p) { "game not running"; exit 0 }
$id = $p.Id
if (Test-Path $Saves) {
  $to = Join-Path ([Environment]::GetFolderPath('MyDocuments')) 'DragonSword save backups'
  New-Item -ItemType Directory -Force $to | Out-Null
  Copy-Item $Saves (Join-Path $to (Get-Date -Format 'yyyy-MM-dd HHmmss')) -Recurse
  Get-ChildItem $to -Directory | Where-Object Name -match '^\d{4}-\d\d-\d\d \d{6}$' | Sort-Object Name -Descending | Select-Object -Skip 10 | Remove-Item -Recurse -Force
}
[FcClose]::EnumWindows({ param($h,$x) $q=0; [void][FcClose]::GetWindowThreadProcessId($h,[ref]$q); if ($q -eq $id) { $sb=New-Object Text.StringBuilder 64; [void][FcClose]::GetClassName($h,$sb,64); if ($sb.ToString() -eq 'UnrealWindow') { [void][FcClose]::PostMessage($h, 0x10, [IntPtr]::Zero, [IntPtr]::Zero) } }; $true }, [IntPtr]::Zero) | Out-Null
if ($p.WaitForExit($Wait * 1000)) { "game closed normally"; exit 0 }
"GAME DID NOT CLOSE: close it yourself, then run this again"
exit 1
