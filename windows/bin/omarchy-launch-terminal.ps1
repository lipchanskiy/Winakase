# omarchy:summary=Open a terminal
# Omarchy's bin/omarchy-launch-terminal on Windows: a new Windows Terminal window in the
# user's home folder, else PowerShell in a console. Omarchy's --pid (start where the
# focused terminal is) is accepted and not used.
. (Join-Path $PSScriptRoot 'winakase-user-env.ps1')
$dir = $env:USERPROFILE
$wt = Get-Command wt.exe -ErrorAction SilentlyContinue
if ($wt) {
  Start-Process -FilePath $wt.Source -ArgumentList @('-w', 'new', '-d', "`"$dir`"")
} else {
  $pwsh = (Get-Command pwsh.exe -ErrorAction SilentlyContinue).Source
  if (-not $pwsh) { $pwsh = (Get-Command powershell.exe).Source }
  Start-Process -FilePath $pwsh -WorkingDirectory $dir
}
