# omarchy:summary=Restart Windows' Bluetooth
. (Join-Path $PSScriptRoot 'winakase-elevate.ps1')
"Restarting Bluetooth...`n"
Invoke-Elevated 'Restart-Service bthserv -Force'
'Done. Devices connect again by themselves.'
