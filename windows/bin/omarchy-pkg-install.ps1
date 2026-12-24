# omarchy:summary=Search for a package and install it
# Omarchy's bin/omarchy-pkg-install on Windows: winakase-pkg's own list, in this terminal or,
# without one, in a new one.
. (Join-Path $PSScriptRoot 'winakase-user-env.ps1')
if ($env:WINAKASE_DRY_RUN -eq '1') { 'winakase-pkg install'; exit 0 }
& (Join-Path $PSScriptRoot 'winakase-pkg.ps1') install -InTerminal:(-not [Console]::IsInputRedirected)
exit $LASTEXITCODE
