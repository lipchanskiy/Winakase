# omarchy:summary=Install packages by their names in Omarchy if they are missing
# omarchy:args=<packages...>
# omarchy:examples=omarchy pkg add jq ripgrep
# Omarchy's bin/omarchy-pkg-add on Windows, with the names in windows/packages.txt: through
# winget, else scoop, else Chocolatey, as winakase-pkg. WINAKASE_DRY_RUN=1 only prints the
# command lines.
. (Join-Path $PSScriptRoot 'winakase-user-env.ps1')
. (Join-Path $PSScriptRoot 'winakase-packages.ps1')
$packages = @(Resolve-Packages (Read-PackageMap) $args | Where-Object { -not (Test-Package $_) })
foreach ($package in $packages) {
  $command = if (Get-Command winget -ErrorAction SilentlyContinue) {
    'winget', 'install', '-e', '--id', $package.Winget, '--source', 'winget', '--accept-source-agreements', '--accept-package-agreements'
  } elseif ($package.Scoop -and (Get-Command scoop -ErrorAction SilentlyContinue)) { 'scoop', 'install', $package.Scoop }
  elseif ($package.Choco -and (Get-Command choco -ErrorAction SilentlyContinue)) { 'choco', 'install', '-y', $package.Choco }
  if (-not $command) {
    [Console]::Error.WriteLine("None of the package managers here has $($package.Name). Install App Installer (winget) from the Microsoft Store.")
    exit 1
  }
  Invoke-Manager $command
  if (-not $script:worked) { [Console]::Error.WriteLine("Error: Package '$($package.Name)' did not install"); exit 1 }
}
exit 0
