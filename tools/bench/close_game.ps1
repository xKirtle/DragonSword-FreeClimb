# Close the game: ask its window to close, as its X button does, so it can finish saving. Only force it if it's still there
# after a while (a killed game says "the save file is corrupted, so a backup file is being loaded" on the next start).
param([int]$Wait = 30)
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
[FcClose]::EnumWindows({ param($h,$x) $q=0; [void][FcClose]::GetWindowThreadProcessId($h,[ref]$q); if ($q -eq $id) { $sb=New-Object Text.StringBuilder 64; [void][FcClose]::GetClassName($h,$sb,64); if ($sb.ToString() -eq 'UnrealWindow') { [void][FcClose]::PostMessage($h, 0x10, [IntPtr]::Zero, [IntPtr]::Zero) } }; $true }, [IntPtr]::Zero) | Out-Null
if ($p.WaitForExit($Wait * 1000)) { "game closed normally"; exit 0 }
Stop-Process -Id $id -Force
"game did not close by itself: forced"
