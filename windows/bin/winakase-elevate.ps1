# Dot-sourced: one short script as administrator, after Windows has asked. Says how it ended.
function Invoke-Elevated([string]$script) {
  if ($env:WINAKASE_DRY_RUN -eq '1') { "as administrator: $script"; return }
  $encoded = [Convert]::ToBase64String([Text.Encoding]::Unicode.GetBytes("`$ErrorActionPreference = 'Stop'; try { $script } catch { exit 1 }"))
  try { $run = Start-Process "$env:SystemRoot\System32\WindowsPowerShell\v1.0\powershell.exe" -ArgumentList '-NoProfile', '-ExecutionPolicy', 'Bypass', '-EncodedCommand', $encoded -Verb RunAs -WindowStyle Hidden -Wait -PassThru }
  catch { [Console]::Error.WriteLine('Windows was not allowed to do this.'); exit 1 }
  if ($run.ExitCode) { [Console]::Error.WriteLine("It didn't work (code $($run.ExitCode))."); exit 1 }
}
