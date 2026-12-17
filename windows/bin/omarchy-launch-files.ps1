# omarchy:summary=Open the file manager
# Omarchy's bin/omarchy-launch-files on Windows: Explorer, in the user's home folder.
. (Join-Path $PSScriptRoot 'winakase-user-env.ps1')
Start-Process explorer.exe -ArgumentList "`"$env:USERPROFILE`""
