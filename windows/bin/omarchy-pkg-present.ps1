# Omarchy's bin/omarchy-pkg-present on Windows: exit code 0 when all of the named packages
# are installed, by the names in windows/packages.txt. An unknown name is missing.
. (Join-Path $PSScriptRoot 'winakase-packages.ps1')
$map = Read-PackageMap
foreach ($name in $args) { if (-not (Test-PackageName $map $name)) { exit 1 } }
exit 0
