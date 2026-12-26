# omarchy:summary=Remove Microsoft's web apps
. (Join-Path $PSScriptRoot 'winakase-shortcuts.ps1')
foreach ($name in Get-Shortcuts 'web' | Where-Object { $_ -in 'Outlook', 'Word', 'Excel', 'PowerPoint', 'Teams', 'OneDrive' | ForEach-Object { "Microsoft $_" } }) { Remove-Shortcut 'web' $name; "$name has been removed." }
