# omarchy:summary=Remove Google's web apps
. (Join-Path $PSScriptRoot 'winakase-shortcuts.ps1')
$apps = 'Gmail', 'Google Calendar', 'Google Contacts', 'Google Docs', 'Google Drive', 'Google Meet', 'Google Messages', 'Google Photos', 'Google Sheets', 'Google Slides'
foreach ($name in Get-Shortcuts 'web' | Where-Object { $_ -in $apps }) { Remove-Shortcut 'web' $name; "$name has been removed." }
