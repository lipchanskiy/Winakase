# omarchy:summary=Restart Windows' sound
. (Join-Path $PSScriptRoot 'winakase-elevate.ps1')
"Restarting Windows' sound...`n"
Invoke-Elevated 'Restart-Service AudioEndpointBuilder -Force; Start-Service Audiosrv'
'Done. A program that has gone silent must be started again.'
