# Whether a newer Winakase is out: 0 when there is one.
& (Join-Path $PSScriptRoot 'winakase-release.ps1') check
exit $LASTEXITCODE
