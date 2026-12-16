param([string]$action = "list", [string]$title = "")
Add-Type @"
using System; using System.Text; using System.Runtime.InteropServices;
public class P {
  public delegate bool E(IntPtr h, IntPtr l);
  [DllImport("user32.dll")] public static extern bool EnumWindows(E e, IntPtr l);
  [DllImport("user32.dll")] public static extern int GetWindowText(IntPtr h, StringBuilder s, int n);
  [DllImport("user32.dll")] public static extern bool IsWindowVisible(IntPtr h);
  [DllImport("user32.dll")] public static extern bool IsIconic(IntPtr h);
  [DllImport("user32.dll")] public static extern bool GetWindowRect(IntPtr h, out RECT r);
  [DllImport("user32.dll")] public static extern IntPtr GetForegroundWindow();
  [DllImport("user32.dll")] public static extern bool ShowWindow(IntPtr h, int c);
  [DllImport("user32.dll")] public static extern bool SetProcessDPIAware();
  [DllImport("user32.dll")] public static extern bool SetWindowPos(IntPtr h, IntPtr a, int x, int y, int cx, int cy, uint f);
  public struct RECT { public int l, t, r, b; }
  [DllImport("dwmapi.dll")] public static extern int DwmGetWindowAttribute(IntPtr h, int a, out int v, int s);
}
"@
[P]::SetProcessDPIAware() | Out-Null
$fg = [P]::GetForegroundWindow()
$found = @()
[P]::EnumWindows({ param($h, $l) $sb = New-Object Text.StringBuilder 256; [P]::GetWindowText($h, $sb, 256) | Out-Null; if ($sb.ToString() -like "winakase-tile-test-*") { $script:found += ,@($h, $sb.ToString()) }; $true }, [IntPtr]::Zero) | Out-Null
foreach ($w in $found) {
  $h = $w[0]; $t = $w[1]
  if ($action -eq "minimize" -and $t -eq $title) { [P]::ShowWindow($h, 6) | Out-Null; continue }
  if ($action -eq "top") { [P]::SetWindowPos($h, [IntPtr](-1), 0, 0, 0, 0, 0x13) | Out-Null; continue }
  $r = New-Object P+RECT; [P]::GetWindowRect($h, [ref]$r) | Out-Null
  $c = 0; [P]::DwmGetWindowAttribute($h, 14, [ref]$c, 4) | Out-Null
  "{0} vis={1} cloaked={8} min={2} fg={3} rect={4},{5} {6}x{7}" -f $t, [P]::IsWindowVisible($h), [P]::IsIconic($h), ($h -eq $fg), $r.l, $r.t, ($r.r - $r.l), ($r.b - $r.t), $c
}
