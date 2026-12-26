# omarchy:summary=Remove a web app
# omarchy:args=[name]
. (Join-Path $PSScriptRoot 'winakase-shortcuts.ps1')
Remove-Shortcuts 'web' 'Remove a web app' $args
