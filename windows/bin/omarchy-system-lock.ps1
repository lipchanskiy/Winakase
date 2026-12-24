# Omarchy's bin/omarchy-system-lock: Windows' own lock screen.
if ($args.Count) { [Console]::Error.WriteLine('Usage: omarchy-system-lock'); exit 2 }
& (Join-Path $PSScriptRoot 'winakase-system.ps1') lock
