# omarchy:summary=Open a terminal
# Omarchy's bin/omarchy-launch-terminal on Windows: a new Windows Terminal window in the
# user's home folder, else PowerShell in a console. Omarchy's --pid (start where the
# focused terminal is) is accepted and not used.
$choice = "$env:HOME/.local/state/omarchy/defaults/terminal" -replace '^/([a-zA-Z])/', '$1:/'
$default = if ($env:HOME -and (Test-Path -LiteralPath $choice)) { "$(Get-Content -LiteralPath $choice -TotalCount 1)".Trim() }
. (Join-Path $PSScriptRoot 'winakase-user-env.ps1')
$dir = $env:USERPROFILE
# Setup > Defaults > Terminal (tools-bin/omarchy-default-terminal).
$rex = Join-Path $env:LOCALAPPDATA 'Superlogical\Rex\bin\rex.exe'
if ($default -eq 'rex' -and (Test-Path -LiteralPath $rex)) {
  if ($env:WINAKASE_DRY_RUN) { "$rex app $dir"; exit 0 }
  & $rex app $dir
  if ($LASTEXITCODE -eq 0) { exit 0 }
}
$wt = Get-Command wt.exe -ErrorAction SilentlyContinue
if ($wt) {
  Start-Process -FilePath $wt.Source -ArgumentList @('-w', 'new', '-d', "`"$dir`"")
} else {
  $pwsh = (Get-Command pwsh.exe -ErrorAction SilentlyContinue).Source
  if (-not $pwsh) { $pwsh = (Get-Command powershell.exe).Source }
  Start-Process -FilePath $pwsh -WorkingDirectory $dir
}
