# Visible group bars of the shell: count and rectangles.
Add-Type @"
using System; using System.Runtime.InteropServices;
public class GB {
  [DllImport("user32.dll")] public static extern IntPtr FindWindowEx(IntPtr p, IntPtr a, string c, string t);
  [DllImport("user32.dll")] public static extern bool IsWindowVisible(IntPtr h);
  [DllImport("user32.dll")] public static extern bool GetWindowRect(IntPtr h, out RECT r);
  [DllImport("user32.dll")] public static extern bool SetProcessDPIAware();
  public struct RECT { public int l, t, r, b; }
}
"@
[GB]::SetProcessDPIAware() | Out-Null
$h = [IntPtr]::Zero
while (($h = [GB]::FindWindowEx([IntPtr]::Zero, $h, 'WinakaseGroupBar', $null)) -ne [IntPtr]::Zero) {
  if ([GB]::IsWindowVisible($h)) { $r = New-Object GB+RECT; [GB]::GetWindowRect($h, [ref]$r) | Out-Null; "groupbar rect={0},{1} {2}x{3}" -f $r.l, $r.t, ($r.r-$r.l), ($r.b-$r.t) }
}
