# Windows whose program is ended leave no empty tile behind. The shell and the windows run on a
# desktop of Windows' own that is never shown: nothing reaches the screen or a running Winakase.
#   closing.ps1 <winakase-shell.exe> <winakase.exe>  (by closing.sh)
Add-Type -TypeDefinition @'
using System; using System.Runtime.InteropServices;
public static class Hidden {
  [StructLayout(LayoutKind.Sequential, CharSet = CharSet.Unicode)] struct SI { public int cb; public string r, desktop, title; public int x, y, w, h, cx, cy, fill, flags; public short show, n; public IntPtr p, i, o, e; }
  [StructLayout(LayoutKind.Sequential)] struct PI { public IntPtr p, t; public int pid, tid; }
  [DllImport("user32.dll", CharSet = CharSet.Unicode)] static extern IntPtr CreateDesktopW(string n, IntPtr d, IntPtr m, int f, uint a, IntPtr s);
  [DllImport("kernel32.dll", CharSet = CharSet.Unicode, SetLastError = true)] static extern bool CreateProcessW(string a, System.Text.StringBuilder c, IntPtr p, IntPtr t, bool i, uint f, IntPtr e, string d, ref SI s, out PI o);
  static IntPtr desktop;
  public static int Run(string line) {
    if (desktop == IntPtr.Zero) desktop = CreateDesktopW("winakase-test", IntPtr.Zero, IntPtr.Zero, 0, 0x10000000, IntPtr.Zero);
    var s = new SI(); s.cb = Marshal.SizeOf(typeof(SI)); s.desktop = "winakase-test"; PI o;
    if (!CreateProcessW(null, new System.Text.StringBuilder(line), IntPtr.Zero, IntPtr.Zero, false, 0x08000000, IntPtr.Zero, null, ref s, out o)) throw new System.ComponentModel.Win32Exception();
    return o.pid;
  }
}
'@
$shell, $cli, $windows = $args[0], $args[1], (Join-Path $PSScriptRoot 'testwin2.ps1')
function Get-Listed { @((& $cli --in-shell hyprctl clients -j | ConvertFrom-Json) | Where-Object { $_ }) }
function Wait-For($what) { foreach ($i in 1..60) { if (& $what) { return $true }; Start-Sleep -Milliseconds 250 }; $false }
$own = @()
try {
  $own += [Hidden]::Run("`"$shell`"")
  $started = Get-Process -Id $own[0] -ErrorAction Ignore; [void]$started.Handle # keeps its exit code
  if (-not (Wait-For { & $cli --in-shell hyprctl clients -j 2>$null | Out-Null; $LASTEXITCODE -eq 0 })) { "FAIL the shell did not start ($($started.HasExited) $($started.ExitCode))"; exit 1 }
  $stays = [Hidden]::Run("pwsh -NoProfile -File `"$windows`" wktest-stays"); $own += $stays
  if (-not (Wait-For { (Get-Listed).Count -eq 1 })) { 'FAIL the window was not taken in'; exit 1 }
  Start-Sleep 1; $alone = (Get-Listed)[0].size -join 'x'
  $quick = 1..3 | ForEach-Object { [Hidden]::Run("pwsh -NoProfile -File `"$windows`" wktest-quick$_") }; $own += $quick
  $all = Wait-For { (Get-Listed).Count -eq 4 }
  Start-Sleep 1; $shared = (Get-Listed | Where-Object pid -eq $stays).size -join 'x'
  $quick | ForEach-Object { Stop-Process -Id $_ -Force } # its windows go with it, at once
  Start-Sleep 2; $left = Get-Listed; $after = ($left | Where-Object pid -eq $stays).size -join 'x'
  "taken in: $all; alone $alone, shared $shared, alone again $after; listed $($left.Count)"
  if ($all -and $left.Count -eq 1 -and $after -eq $alone -and $shared -ne $alone) { 'ok   closed windows give their tiles back' } else { 'FAIL closed windows keep their tiles'; exit 1 }
} finally {
  & $cli quit | Out-Null
  $own | ForEach-Object { Stop-Process -Id $_ -Force -ErrorAction Ignore }
}
