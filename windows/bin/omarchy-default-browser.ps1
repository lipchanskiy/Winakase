# omarchy:summary=Set the default browser for Omarchy's hotkeys and launchers
# omarchy:args=[chrome|edge|firefox|brave|zen|chromium]
# Omarchy's bin/omarchy-default-browser on Windows. Without an argument: the browser in
# use, Winakase's own choice, else the one Windows opens links with. Windows lets no
# program change its own default browser, so a choice here is for Winakase: Super+Shift+B
# and the other launchers. Links clicked in apps still open in Windows' default.
. (Join-Path $PSScriptRoot 'winakase-defaults.ps1')
$choice = $args | Select-Object -First 1
if (-not $choice) {
  $current = Get-OmarchyDefault browser
  if (-not $current) { $current = Get-WindowsBrowser }
  $current
  exit 0
}
if (-not $script:browserExe.Contains($choice)) {
  [Console]::Error.WriteLine("Usage: omarchy-default-browser <$($script:browserExe.Keys -join '|')>")
  exit 1
}
if (-not (Find-Program $script:browserExe[$choice])) { [Console]::Error.WriteLine("$choice is not installed."); exit 1 }
Set-OmarchyDefault browser $choice
