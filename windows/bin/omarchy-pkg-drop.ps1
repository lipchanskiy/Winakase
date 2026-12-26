# omarchy:summary=Remove the named packages, by their names in Omarchy, if they are installed
# omarchy:args=<packages...>
# Omarchy's bin/omarchy-pkg-drop on Windows, with the names in windows/packages.txt: only
# those exact ids, through the manager that has them. WINAKASE_DRY_RUN=1 only prints the
# command lines.
. (Join-Path $PSScriptRoot 'winakase-user-env.ps1')
. (Join-Path $PSScriptRoot 'winakase-packages.ps1')
$packages = @(Resolve-Packages (Read-PackageMap) $args | Where-Object { Test-Package $_ })
$failed = $false
if ($packages | Where-Object { $_.Winget -eq 'Git.Git' }) {
  [Console]::Error.WriteLine("Winakase's commands run in Git's bash, so git stays. Nothing was changed. Settings > Apps can remove it.")
  exit 1
}
foreach ($package in $packages) {
  if ($package.Winget -like 'maker:*') {
    Remove-Own $package
    if (-not $script:worked) { [Console]::Error.WriteLine("Error: '$($package.Name)' was not removed."); $failed = $true }
    continue
  }
  $command = if ($package.Winget -like 'npm:*') { 'npm', 'uninstall', '-g', $package.Winget.Substring(4) }
  elseif ($package.Winget -like 'store:*') { 'winget', 'uninstall', '-e', '--id', $package.Winget.Substring(6), '--source', 'msstore', '--accept-source-agreements' }
  elseif (Test-Scoop $package.Scoop) { 'scoop', 'uninstall', $package.Scoop }
  elseif (Test-Choco $package.Choco) { 'choco', 'uninstall', '-y', $package.Choco }
  else { 'winget', 'uninstall', '-e', '--id', $package.Winget, '--source', 'winget', '--accept-source-agreements' }
  if (-not (Get-Command $command[0] -ErrorAction SilentlyContinue)) {
    [Console]::Error.WriteLine("$($package.Name): $($command[0]) isn't here. Remove it in Settings > Apps.")
    $failed = $true
    continue
  }
  Invoke-Manager $command
  if (-not $script:worked) { [Console]::Error.WriteLine("Error: Package '$($package.Name)' was not removed. Settings > Apps can remove what winget doesn't know by this id."); $failed = $true }
}
exit [int]$failed
