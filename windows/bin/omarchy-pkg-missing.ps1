# Omarchy's bin/omarchy-pkg-missing on Windows: exit code 0 when any of the named packages
# is missing, by the names in windows/packages.txt. An unknown name is missing.
. (Join-Path $PSScriptRoot 'winakase-packages.ps1')
$map = Read-PackageMap
foreach ($name in $args) { if (-not (Test-PackageName $map $name)) { exit 0 } }
exit 1
