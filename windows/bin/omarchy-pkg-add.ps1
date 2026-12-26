# omarchy:summary=Install packages by their names in Omarchy if they are missing
# omarchy:args=<packages...>
# omarchy:examples=omarchy pkg add jq ripgrep
# Omarchy's bin/omarchy-pkg-add on Windows, with the names in windows/packages.txt: through
# winget, else scoop, else Chocolatey, as winakase-pkg; a few through npm or their maker's
# own installer. WINAKASE_DRY_RUN=1 only prints the
# command lines.
. (Join-Path $PSScriptRoot 'winakase-user-env.ps1')
. (Join-Path $PSScriptRoot 'winakase-packages.ps1')
$packages = @(Resolve-Packages (Read-PackageMap) $args | Where-Object { -not (Test-Package $_) })
foreach ($package in $packages) {
  $command = @(Get-InstallCommand $package)
  if (-not $command) {
    [Console]::Error.WriteLine("None of the package managers here has $($package.Name). Install App Installer (winget) from the Microsoft Store.")
    exit 1
  }
  if ($command[0] -eq 'npm') { Install-Npm; if (-not (Get-Command npm -ErrorAction SilentlyContinue) -and $env:WINAKASE_DRY_RUN -ne '1') { [Console]::Error.WriteLine('npm is not here yet. Sign out and in, then try again.'); exit 1 } }
  if ($command[0] -eq 'maker') { Invoke-Maker $command[1] } else { Invoke-Manager $command }
  if (-not $script:worked) { [Console]::Error.WriteLine("Error: Package '$($package.Name)' did not install"); exit 1 }
}
exit 0
