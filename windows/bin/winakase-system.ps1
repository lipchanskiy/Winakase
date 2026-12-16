# Session and power actions of the System menu, with Windows' own means.
#   lock | sleep | hibernate | logout | reboot | firmware | shutdown
#   emoji | clipboard        Windows' emoji panel / clipboard history (Win+. / Win+V)
$ErrorActionPreference = 'Stop'
Add-Type @"
using System; using System.Runtime.InteropServices;
public static class WinakaseSys {
  [DllImport("user32.dll")] public static extern bool LockWorkStation();
  [DllImport("powrprof.dll")] public static extern bool SetSuspendState(bool hibernate, bool force, bool wakeupEventsDisabled);
  [StructLayout(LayoutKind.Sequential)] struct KI { public ushort vk, scan; public uint flags, time; public IntPtr extra; }
  [StructLayout(LayoutKind.Sequential)] struct IN { public uint type; public KI ki; public long pad; }
  [DllImport("user32.dll")] static extern uint SendInput(uint n, IN[] i, int size);
  // Marked as the shell's own input, so its hotkey hook lets the chord through to Windows.
  public static void Chord(ushort key) {
    var extra = (IntPtr)0x574E4B53;
    var list = new IN[] {
      new IN { type = 1, ki = new KI { vk = 0x5B, extra = extra } },
      new IN { type = 1, ki = new KI { vk = key, extra = extra } },
      new IN { type = 1, ki = new KI { vk = key, flags = 2, extra = extra } },
      new IN { type = 1, ki = new KI { vk = 0x5B, flags = 2, extra = extra } } };
    SendInput((uint)list.Length, list, Marshal.SizeOf(typeof(IN)));
  }
}
"@
switch ($args[0]) {
  'lock' { [WinakaseSys]::LockWorkStation() | Out-Null }
  'sleep' { [WinakaseSys]::SetSuspendState($false, $false, $false) | Out-Null }
  'hibernate' { [WinakaseSys]::SetSuspendState($true, $false, $false) | Out-Null }
  # No /f: apps with unsaved work get to ask, as from the Start menu.
  'logout' { shutdown.exe /l }
  'reboot' { shutdown.exe /r /t 0 }
  'firmware' { shutdown.exe /r /fw /t 0 }
  'shutdown' { shutdown.exe /s /t 0 }
  # The menu has just closed: give focus a moment to return to the app first.
  'emoji' { Start-Sleep -Milliseconds 250; [WinakaseSys]::Chord(0xBE) }
  'clipboard' { Start-Sleep -Milliseconds 250; [WinakaseSys]::Chord(0x56) }
  default { [Console]::Error.WriteLine('Usage: winakase-system lock|sleep|hibernate|logout|reboot|firmware|shutdown|emoji|clipboard'); exit 2 }
}
