# omarchy:summary=Remove a terminal app from the launcher
# omarchy:args=[name]
. (Join-Path $PSScriptRoot 'winakase-shortcuts.ps1')
Remove-Shortcuts 'tui' 'Remove a terminal app' $args
