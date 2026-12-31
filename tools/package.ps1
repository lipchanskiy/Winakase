<#
.SYNOPSIS
  Lays out a self-contained Winakase folder: the shell, the Qt it needs, the MSVC
  runtime and share\winakase (Omarchy's shell and Winakase's own files).

.EXAMPLE
  pwsh tools\package.ps1                      # build\ -> dist\Winakase
  pwsh tools\package.ps1 -BuildDir build -Out dist -QtDir C:\Qt\6.12.1\msvc2022_64
#>
param(
  [string]$BuildDir = "build",
  [string]$Out = "dist",
  [string]$QtDir = $(if ($env:QT_ROOT_DIR) { $env:QT_ROOT_DIR } else { "C:\Qt\6.12.1\msvc2022_64" })
)
$ErrorActionPreference = "Stop"
$root = Split-Path -Parent $PSScriptRoot
Set-Location $root

$exe = Join-Path $BuildDir "winakase-shell.exe"
if (-not (Test-Path $exe)) { throw "no ${exe}: build first" }
# The architecture the exe was built for, from its PE header: x64 or arm64.
function Get-ExeArch([string]$path) {
  $bytes = [IO.File]::ReadAllBytes($path)
  $machine = [BitConverter]::ToUInt16($bytes, [BitConverter]::ToInt32($bytes, 0x3c) + 4)
  switch ($machine) { 0x8664 { "x64" } 0xAA64 { "arm64" } default { throw ("unknown machine 0x{0:x} in $path" -f $machine) } }
}
$arch = Get-ExeArch $exe
# No package without a way out of the shell in its menu.
$menu = Get-Content windows\overlay\default\omarchy\omarchy-menu.jsonc -Raw
if ($menu -notmatch '"system\.quit": \{[^\r\n]*"action":"winakase-quit"') { throw "Quit Winakase is missing from the menu (windows\menu\build-menu.py)" }
$app = Join-Path $Out "Winakase"
if (Test-Path $app) { Remove-Item -Recurse -Force $app }
New-Item -ItemType Directory -Force $app | Out-Null
Copy-Item $exe, (Join-Path $BuildDir "winakase.exe"), (Join-Path $BuildDir "winakase-screensaver.exe") $app

# jq and gum, which Omarchy's scripts expect, with their licences.
& (Join-Path $PSScriptRoot "fetch-tools.ps1") -Arch $arch
$tools = Join-Path $app "tools"
New-Item -ItemType Directory -Force $tools | Out-Null
Copy-Item "build-tools\$arch\jq.exe", "build-tools\$arch\gum.exe", "build-tools\$arch\gum-LICENSE.txt", packaging\licenses\jq-COPYING.txt $tools

# Qt: the libraries, plugins and QML modules that Omarchy's shell and our stubs import.
& (Join-Path $QtDir "bin\windeployqt.exe") --qmldir stubs --qmldir vendor\omarchy\shell --qmldir tools\qml-imports `
  --no-translations --no-system-d3d-compiler --no-opengl-sw --no-compiler-runtime `
  (Join-Path $app "winakase-shell.exe") | Out-Null
if ($LASTEXITCODE) { throw "windeployqt failed ($LASTEXITCODE)" }

# The MSVC runtime, app-local: nothing to install first.
$redist = $env:VCToolsRedistDir
if (-not $redist) {
  $vs = & "${env:ProgramFiles(x86)}\Microsoft Visual Studio\Installer\vswhere.exe" -latest -products * -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath
  $redist = Get-ChildItem (Join-Path $vs "VC\Redist\MSVC") -Directory | Where-Object Name -match '^\d' |
    Sort-Object { [version]$_.Name } | Select-Object -Last 1 -ExpandProperty FullName
}
$crt = Get-ChildItem (Join-Path $redist $arch) -Directory -Filter "Microsoft.VC*.CRT" | Select-Object -First 1
if (-not $crt) { throw "no MSVC runtime under $redist" }
Copy-Item (Join-Path $crt.FullName "*.dll") $app

# share\winakase: what paths.cpp looks for beside the exe.
$share = Join-Path $app "share\winakase"
function Copy-Tree($from, $to, [string[]]$skip = @()) {
  New-Item -ItemType Directory -Force $to | Out-Null
  robocopy $from $to /E /NFL /NDL /NJH /NJS /NP /XD .git __pycache__ @skip | Out-Null
  if ($LASTEXITCODE -ge 8) { throw "copy ${from} failed ($LASTEXITCODE)" }
}
Copy-Tree stubs (Join-Path $share "stubs")
Copy-Tree plugins (Join-Path $share "plugins")
Copy-Tree branding (Join-Path $share "branding") @("tools")
Copy-Tree windows (Join-Path $share "windows") @("menu")

# Omarchy: the parts the shell runs on (the desktop, its defaults, themes, icons and
# commands), not its installer, manual or tests.
$omarchy = Join-Path $share "omarchy"
foreach ($dir in "shell", "default", "config", "themes", "icons", "bin") {
  Copy-Tree (Join-Path "vendor\omarchy" $dir) (Join-Path $omarchy $dir)
}
Copy-Item vendor\omarchy\version, vendor\omarchy\LICENSE $omarchy
Copy-Item LICENSE $app

$size = (Get-ChildItem $app -Recurse -File | Measure-Object Length -Sum).Sum / 1MB
"{0}: {1:N0} MB" -f $app, $size
# robocopy returns 1-7 on success; GitHub runs scripts with "exit $LASTEXITCODE" after them.
exit 0
