<#
.SYNOPSIS
  Packs the folder tools\package.ps1 laid out (dist\Winakase) into an MSIX.

.DESCRIPTION
  Fills in packaging\AppxManifest.xml, draws the tile icons from
  branding\winakase-mark.svg and runs makeappx. Signing is a separate step
  (Azure Artifact Signing in the release workflow, or signtool locally).

.EXAMPLE
  pwsh tools\msix.ps1 -Version 0.1.0 -Publisher "CN=Alexey Lipchanskiy, O=Alexey Lipchanskiy, L=..., C=..."
#>
param(
  [Parameter(Mandatory)][string]$Version,
  # The signing certificate's subject, character for character: Windows refuses a
  # package whose Publisher differs from the signature's.
  [Parameter(Mandatory)][string]$Publisher,
  [string]$App = "dist\Winakase",
  [string]$Out = "dist"
)
$ErrorActionPreference = "Stop"
Set-Location (Split-Path -Parent $PSScriptRoot)

# MSIX versions have four parts; the fourth must be 0 for Store-style packages.
$v = [version]($Version -replace '^v', '' -replace '-.*$', '')
$msixVersion = "{0}.{1}.{2}.0" -f $v.Major, $v.Minor, [math]::Max($v.Build, 0)

# The architecture the exe was built for, from its PE header: x64 or arm64.
function Get-ExeArch([string]$path) {
  $bytes = [IO.File]::ReadAllBytes($path)
  $machine = [BitConverter]::ToUInt16($bytes, [BitConverter]::ToInt32($bytes, 0x3c) + 4)
  switch ($machine) { 0x8664 { "x64" } 0xAA64 { "arm64" } default { throw ("unknown machine 0x{0:x} in $path" -f $machine) } }
}
$arch = Get-ExeArch (Join-Path $App "winakase-shell.exe")

$manifest = Get-Content packaging\AppxManifest.xml -Raw
$manifest = $manifest.Replace("{Version}", $msixVersion).Replace("{Arch}", $arch).Replace("{Publisher}", [Security.SecurityElement]::Escape($Publisher))
Set-Content (Join-Path $App "AppxManifest.xml") $manifest -Encoding utf8NoBOM

# Tile icons: the mark's rectangles scaled onto a transparent square with a margin.
Add-Type -AssemblyName System.Drawing
[xml]$svg = Get-Content branding\winakase-mark.svg -Raw
$box = $svg.svg.viewBox -split ' ' | ForEach-Object { [double]$_ }
$color = [Drawing.ColorTranslator]::FromHtml($svg.svg.fill)
$assets = Join-Path $App "Assets"
New-Item -ItemType Directory -Force $assets | Out-Null
foreach ($icon in @(@{ Name = "Square44x44Logo"; Size = 44 }, @{ Name = "Square150x150Logo"; Size = 150 }, @{ Name = "StoreLogo"; Size = 50 })) {
  $size = $icon.Size
  $bitmap = New-Object Drawing.Bitmap $size, $size
  $g = [Drawing.Graphics]::FromImage($bitmap)
  $g.Clear([Drawing.Color]::Transparent)
  $scale = ($size * 0.75) / [math]::Max($box[2], $box[3])
  $offset = ($size - [math]::Max($box[2], $box[3]) * $scale) / 2
  $brush = New-Object Drawing.SolidBrush $color
  foreach ($r in $svg.svg.rect) {
    $g.FillRectangle($brush, [single]($offset + [double]$r.x * $scale), [single]($offset + [double]$r.y * $scale),
      [single]([double]$r.width * $scale), [single]([double]$r.height * $scale))
  }
  $g.Dispose()
  $bitmap.Save((Join-Path (Resolve-Path $assets) "$($icon.Name).png"), [Drawing.Imaging.ImageFormat]::Png)
  $bitmap.Dispose()
}

# makeappx from the newest Windows SDK.
$kits = "${env:ProgramFiles(x86)}\Windows Kits\10\bin"
$makeappx = Get-ChildItem $kits -Directory | Where-Object Name -match '^10\.' | Sort-Object { [version]$_.Name } -Descending |
  ForEach-Object { Join-Path $_.FullName "x64\makeappx.exe" } | Where-Object { Test-Path $_ } | Select-Object -First 1
if (-not $makeappx) { throw "makeappx.exe not found under $kits (Windows SDK)" }

$msix = Join-Path $Out "Winakase-$msixVersion-$arch.msix"
& $makeappx pack /o /h SHA256 /d $App /p $msix | Select-String -Pattern "error|succeeded" | ForEach-Object { $_.Line }
if ($LASTEXITCODE) { throw "makeappx failed ($LASTEXITCODE)" }
Write-Output $msix
