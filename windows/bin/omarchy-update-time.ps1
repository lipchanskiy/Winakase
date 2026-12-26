# omarchy:summary=Set the clock from the network
. (Join-Path $PSScriptRoot 'winakase-elevate.ps1')
"Updating time...`n"
Invoke-Elevated 'Start-Service w32time; w32tm /resync /force | Out-Null; if ($LASTEXITCODE) { throw }'
"It is $(Get-Date -Format 'HH:mm:ss')."
