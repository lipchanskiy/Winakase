# `winakase uninstall`: removes Winakase, after putting back how Windows and the apps looked
# before its first theme, if the user wants that. Windows gives an app package no way to do
# this when it is removed in Settings.
#   winakase uninstall [--yes] [--restore-look | --keep-look]
$known = '--yes', '--restore-look', '--keep-look'
if (@($args | Where-Object { $_ -notin $known }).Count -or ('--restore-look' -in $args -and '--keep-look' -in $args)) {
  [Console]::Error.WriteLine('Usage: winakase uninstall [--yes] [--restore-look | --keep-look]'); exit 2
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

if ($dry) { "would quit $env:WINAKASE_EXE" } else { & $env:WINAKASE_EXE quit | Out-Null }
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
if (Test-Path "$data\wallpapers\version") { if ($dry) { "would delete $data\wallpapers" } else { Remove-Item "$data\wallpapers" -Recurse -Force } }

$package = Get-AppxPackage -Name Winakase | Where-Object { $folder.StartsWith($_.InstallLocation, 'OrdinalIgnoreCase') } | Select-Object -First 1
if (-not $package) { "This copy of Winakase isn't installed. Delete its folder: $folder"; exit 0 }
'Your settings stay in ~/.config/winakase. Removing Winakase...'
# Windows ends the package's programs as it goes, this one among them: another process does it.
$command = "powershell.exe -NoProfile -WindowStyle Hidden -Command `"Start-Sleep 2; Remove-AppxPackage -Package '$($package.PackageFullName)'`""
if ($dry) { "would run $command"; exit 0 }
$made = Invoke-CimMethod Win32_Process Create @{ CommandLine = $command }
if ($made.ReturnValue) { [Console]::Error.WriteLine('Windows did not start the removal. Remove Winakase in Settings > Apps.'); exit 1 }
