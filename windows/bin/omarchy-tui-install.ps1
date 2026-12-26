# omarchy:summary=Create a desktop launcher for a terminal app
# omarchy:args=[<name> <command> <float|tile> <icon-url or file>]
. (Join-Path $PSScriptRoot 'winakase-shortcuts.ps1')
if ($args.Count -eq 4) { $name, $command, $style, $icon = $args } else {
  "A terminal app opens in a terminal of its own and is found by the launcher.`n"
  $name = Read-Host 'Name'; Assert-Name $name
  $command = Read-Host 'Command (lazydocker, or: btop --utf-force)'
  $style = if ((Read-Host 'Window: float or tile [float]') -match '^t') { 'tile' } else { 'float' }
  $icon = Read-Host "Icon, a picture's address or file (https://dashboardicons.com has many), or Enter for none"
}
Assert-Name $name
if (-not $command) { Stop-With 'There must be a command to run.' }
if ($command.Contains('"')) { Stop-With "Use ' for quotes in the command." }
if ($style -notin 'float', 'tile') { Stop-With 'The window is float or tile.' }
if ($icon -and -not (Save-IconFrom $icon (Get-IconFile 'tui' $name))) { "The icon could not be read: $name has the terminal's." }
# An installed package moves with each version; the name Windows keeps for it doesn't.
$cli = ConvertTo-NativePath $env:WINAKASE_CLI
$alias = Join-Path $env:LOCALAPPDATA 'Microsoft\WindowsApps\winakase.exe'
if ($cli -like '*\WindowsApps\*' -and (Test-Path -LiteralPath $alias)) { $cli = $alias }
New-Shortcut 'tui' $name $cli "--run xdg-terminal-exec --app-id=TUI.$style `"--title=$name`" -e bash -lc `"$command`"" 7
"You can now find $name in the launcher (Super + Space)."
