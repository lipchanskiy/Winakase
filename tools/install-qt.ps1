<#
.SYNOPSIS
  Installs the Qt modules Winakase builds against from Qt's official online
  repository: download.qt.io, archives checked against their SHA-1.

.DESCRIPTION
  For CI. Qt 6.12's repository keeps one folder per architecture
  (qt6_6121/qt6_6121_msvc2022_64), which aqtinstall 3.3 does not read yet.
  -Arch msvc2022_arm64 installs the native Windows on Arm build, which lives in
  the windows_arm64 tree as qt6_6121/qt6_6121.
  Prints the Qt prefix (for CMAKE_PREFIX_PATH and QT_ROOT_DIR).

.EXAMPLE
  pwsh tools\install-qt.ps1 -Version 6.12.1 -Dest C:\Qt
#>
param(
  [string]$Version = "6.12.1",
  [string]$Arch = "msvc2022_64",
  [string]$Dest = "C:\Qt",
  [string[]]$Modules = @("qtbase", "qtdeclarative", "qtsvg"),
  [string]$Mirror = "https://download.qt.io/online/qtsdkrepository"
)
$ErrorActionPreference = "Stop"
$ProgressPreference = "SilentlyContinue"

$v = $Version -replace '\.', ''
$repo = if ($Arch -match 'arm64$') { "$Mirror/windows_arm64/desktop/qt6_$v/qt6_$v" } else { "$Mirror/windows_x86/desktop/qt6_$v/qt6_${v}_$Arch" }
$package = "qt.qt6.$v.win64_$Arch"
[xml]$updates = (Invoke-WebRequest "$repo/Updates.xml").Content
$entry = $updates.Updates.PackageUpdate | Where-Object { $_.Name -eq $package }
if (-not $entry) { throw "no $package in $repo/Updates.xml" }
$archives = $entry.DownloadableArchives -split ',\s*' | Where-Object { $_ -match "^($($Modules -join '|'))-" }
if ($archives.Count -ne $Modules.Count) { throw "expected $($Modules -join ', '), found: $($archives -join ', ')" }

$prefix = Join-Path $Dest "$Version\$Arch"
$temp = Join-Path ([IO.Path]::GetTempPath()) "qt-$v"
New-Item -ItemType Directory -Force $temp, $prefix | Out-Null
foreach ($archive in $archives) {
  $name = "$($entry.Version)$archive"
  $file = Join-Path $temp $name
  Invoke-WebRequest "$repo/$package/$name" -OutFile $file
  $sha1 = (Invoke-WebRequest "$repo/$package/$name.sha1").Content
  if ($sha1 -is [byte[]]) { $sha1 = [Text.Encoding]::ASCII.GetString($sha1) }
  $expected = ($sha1.Trim() -split '\s+')[0]
  $actual = (Get-FileHash $file -Algorithm SHA1).Hash
  if ($actual -ne $expected) { throw "$name`: SHA-1 $actual, expected $expected" }
  # Qt 6.12's archives hold the prefix's contents (bin, lib, ...) at their root.
  # Windows' own tar (libarchive) reads 7z.
  & "$env:SystemRoot\System32\tar.exe" -xf $file -C $prefix
  if ($LASTEXITCODE) { throw "tar failed on $name" }
  Remove-Item $file
}
# No symbols: they are most of the 2 GB. The debug libraries stay: Qt's CMake
# packages check that every file they name exists, Release build or not.
Get-ChildItem $prefix -Recurse -File -Include *.pdb | Remove-Item
if (-not (Test-Path (Join-Path $prefix "bin\qmake.exe"))) { throw "no qmake in ${prefix}: archive layout changed?" }
# As Qt's installer does: qmake and CMake find the install where it is.
Set-Content (Join-Path $prefix "bin\qt.conf") "[Paths]`nPrefix=..`n"
Write-Output $prefix
