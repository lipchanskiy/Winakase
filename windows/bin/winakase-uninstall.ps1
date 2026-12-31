# `winakase uninstall`: removes Winakase, after putting back how Windows and the apps looked
# before its first theme, if the user wants that. Windows gives an app package no way to do
# this when it is removed in Settings.
#   winakase uninstall [--yes] [--restore-look | --keep-look] [--purge]
# --purge: the user's settings and history go too.
$known = '--yes', '--restore-look', '--keep-look', '--purge'
if (@($args | Where-Object { $_ -notin $known }).Count -or ('--restore-look' -in $args -and '--keep-look' -in $args)) {
  [Console]::Error.WriteLine('Usage: winakase uninstall [--yes] [--restore-look | --keep-look] [--purge]'); exit 2
}
$dry = $env:WINAKASE_DRY_RUN -eq '1'
$folder = Split-Path $env:WINAKASE_EXE
if ('--yes' -notin $args) {
  if ([Console]::IsInputRedirected) { [Console]::Error.WriteLine('Nobody to ask: add --yes.'); exit 2 }
  if ((Read-Host 'Remove Winakase from this computer? [y/N]') -notmatch '^\s*y') { 'Nothing was changed.'; exit 0 }
}
$restore = '--keep-look' -notin $args
if ($restore -and '--restore-look' -notin $args -and '--yes' -notin $args) {
  $restore = (Read-Host 'Put back how Windows and your apps looked before Winakase? [Y/n]') -notmatch '^\s*n'
}
$purge = '--purge' -in $args
if (-not $purge -and '--yes' -notin $args) {
  $purge = (Read-Host 'Delete your Winakase settings, plugins and clipboard history too? [y/N]') -match '^\s*y'
}

if ($dry) { "would quit $env:WINAKASE_EXE" } else {
  & $env:WINAKASE_EXE quit | Out-Null
  # Its data has the list of windows to bring back: nothing goes while it still runs.
  if ($LASTEXITCODE) { [Console]::Error.WriteLine("Winakase didn't quit, so nothing was removed. Quit it from its menu and run this again."); exit 1 }
}
. (Join-Path $PSScriptRoot 'winakase-outside.ps1')
$browser = Join-Path $PSScriptRoot 'winakase-browser-theme.ps1'
$failed = $false
if ($restore -and $dry -and -not $env:WINAKASE_INSTANCE) { 'would put the looks back' }
elseif ($restore) {
  & $env:WINAKASE_EXE --restore-looks
  if ($LASTEXITCODE) { $failed = $true }
}
if ($dry) { "would run $browser $(if ($restore) { 'remove' } else { 'forget' })" }
else {
  & $browser $(if ($restore) { 'remove' } else { 'forget' })
  if ($LASTEXITCODE) { $failed = $true }
}
if ($failed) {
  [Console]::Error.WriteLine('Not everything could be put back, so Winakase is still installed. See above, then run this again, or add --keep-look.')
  exit 1
}
if ($restore) { 'Windows and your apps look as they did before.' }
$data = if ($env:WINAKASE_DATA) { $env:WINAKASE_DATA } else { "$env:LOCALAPPDATA\Winakase" }

# Windows' screensaver, while it is ours: its file goes with the data.
$desktop = 'HKCU:\Control Panel\Desktop'
$saver = (Get-ItemProperty $desktop -ErrorAction SilentlyContinue).'SCRNSAVE.EXE'
if ($saver -and (Test-Path -LiteralPath $saver) -and (Get-Item -LiteralPath $saver).FullName -eq [IO.Path]::GetFullPath("$data\Winakase.scr")) {
  if ($dry) { "would leave Windows without a screensaver" } else { Remove-ItemProperty $desktop 'SCRNSAVE.EXE' }
}

# rmdir takes a junction away without touching what it leads to; Remove-Item didn't always.
function Remove-Tree($path) {
  if (-not (Test-Path -LiteralPath $path)) { return }
  if ($dry) { "would delete $path"; return }
  if ((Get-Item -LiteralPath $path -Force) -is [IO.DirectoryInfo]) { cmd /c rmdir /s /q "$path" } else { Remove-Item -LiteralPath $path -Force }
}
$profileHome = if ($env:WINAKASE_HOME) { $env:WINAKASE_HOME } else { $env:USERPROFILE }
# The skills it gave the coding agents carry its marker.
foreach ($agent in '.agents', '.claude', '.codex', '.pi\agent', '.gemini\config', '.hermes') {
  Get-ChildItem "$profileHome\$agent\skills" -Directory -ErrorAction SilentlyContinue | Where-Object { Test-Path "$($_.FullName)\.winakase" } | ForEach-Object { Remove-Tree $_.FullName }
}
# Omarchy's names for its folders, when they are only links to them.
foreach ($link in "$profileHome\.config\omarchy", "$profileHome\.local\state\omarchy") {
  if ((Get-Item -LiteralPath $link -Force -ErrorAction SilentlyContinue).LinkType -eq 'Junction') { if ($dry) { "would delete $link" } else { cmd /c rmdir "$link" } }
}
foreach ($path in $data, "$profileHome\.cache\omarchy") { Remove-Tree $path }
if ($purge) {
  foreach ($path in '.config\winakase', '.local\state\winakase', '.config\hypr\bindings.lua', '.config\hypr\hyprland.lua') { Remove-Tree "$profileHome\$path" }
  $hypr = "$profileHome\.config\hypr"
  if (-not $dry -and (Test-Path $hypr) -and -not (Get-ChildItem $hypr -Force)) { Remove-Item $hypr }
}

$package = Get-AppxPackage -Name Winakase | Where-Object { $folder.StartsWith($_.InstallLocation, 'OrdinalIgnoreCase') } | Select-Object -First 1
if (-not $package) { "This copy of Winakase isn't installed. Delete its folder: $folder"; exit 0 }
if (-not $purge) { 'Your settings stay in ~/.config/winakase, ~/.config/hypr and ~/.local/state/winakase.' }
'Removing Winakase...'
# Windows ends the package's programs as it goes, this one among them: another process does it.
$command = "Start-Sleep 2; Remove-AppxPackage -Package '$($package.PackageFullName)'"
if ($dry) { "would run $command"; exit 0 }
if (-not (Start-Outside $command)) { [Console]::Error.WriteLine('Windows did not start the removal. Remove Winakase in Settings > Apps.'); exit 1 }
