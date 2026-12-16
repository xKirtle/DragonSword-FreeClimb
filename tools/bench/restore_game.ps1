# Restore the game's minimized Unreal window (it starts minimized when launched from a script)
Add-Type @"
using System; using System.Runtime.InteropServices; using System.Text;
public static class FcW {
  public delegate bool EnumProc(IntPtr h, IntPtr p);
  [DllImport("user32.dll")] public static extern bool EnumWindows(EnumProc f, IntPtr p);
  [DllImport("user32.dll")] public static extern uint GetWindowThreadProcessId(IntPtr h, out uint pid);
  [DllImport("user32.dll")] public static extern bool IsIconic(IntPtr h);
  [DllImport("user32.dll")] public static extern bool ShowWindow(IntPtr h, int c);
  [DllImport("user32.dll")] public static extern bool SetForegroundWindow(IntPtr h);
  [DllImport("user32.dll", CharSet=CharSet.Unicode)] public static extern int GetClassName(IntPtr h, StringBuilder s, int n);
}
"@
$p = Get-Process DSClient-Win64-Shipping -ErrorAction SilentlyContinue
if (-not $p) { "game not running"; exit 1 }
$id = $p.Id
[FcW]::EnumWindows({ param($h,$x) $q=0; [void][FcW]::GetWindowThreadProcessId($h,[ref]$q); if ($q -eq $id) { $sb=New-Object Text.StringBuilder 64; [void][FcW]::GetClassName($h,$sb,64); if ($sb.ToString() -eq 'UnrealWindow') { [void][FcW]::ShowWindow($h, 9); [void][FcW]::SetForegroundWindow($h); "restored" | Write-Host } }; $true }, [IntPtr]::Zero) | Out-Null
