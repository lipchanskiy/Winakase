# Omarchy's bin/omarchy-system with Windows' own means (winakase-system). Apps with unsaved
# work get to ask, as from the Start menu.
$action = @{ suspend = 'sleep'; hibernate = 'hibernate'; logout = 'logout'; reboot = 'reboot'; firmware = 'firmware'; shutdown = 'shutdown' }[[string]$args[0]]
$usage = 'Usage: omarchy-system <suspend|hibernate|logout|reboot|firmware|shutdown>'
if ($args -contains '-h' -or $args -contains '--help') { $usage; exit 0 }
if (-not $action -or $args.Count -ne 1) { [Console]::Error.WriteLine($usage); exit 2 }
& (Join-Path $PSScriptRoot 'winakase-system.ps1') $action
