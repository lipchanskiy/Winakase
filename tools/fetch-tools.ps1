<#
.SYNOPSIS
  Downloads the small programs Omarchy's scripts expect and Windows lacks, jq and gum,
  into build-tools\<arch>. Versions and checksums are pinned here; a file that doesn't
  match its checksum is refused.

.EXAMPLE
  pwsh tools\fetch-tools.ps1 -Arch x64
#>
param([ValidateSet("x64", "arm64")][string]$Arch = "x64")
$ErrorActionPreference = "Stop"
$ProgressPreference = "SilentlyContinue"
$root = Split-Path -Parent $PSScriptRoot
$out = Join-Path $root "build-tools\$Arch"
New-Item -ItemType Directory -Force $out | Out-Null

function Get-Checked([string]$url, [string]$sha256, [string]$to) {
  $part = "$to.part"
  Invoke-WebRequest -Uri $url -OutFile $part
  $got = (Get-FileHash $part -Algorithm SHA256).Hash
  if ($got -ne $sha256) { Remove-Item $part; throw "checksum of $url is $got, not $sha256" }
  Move-Item -Force $part $to
}

$jq = @{
  x64   = @("jq-windows-amd64.exe", "a6fc67fedaf9128a3309a1e2ebb8b986aeccf70122ee46d2cb4849e423f0c627")
  arm64 = @("jq-windows-arm64.exe", "083b5377392bc57cf27052b6d20a2d927770683bca844632901ff38b4b7b0ac7")
}[$Arch]
$jqExe = Join-Path $out "jq.exe"
if (-not (Test-Path $jqExe) -or (Get-FileHash $jqExe -Algorithm SHA256).Hash -ne $jq[1]) {
  Get-Checked "https://github.com/jqlang/jq/releases/download/jq-1.8.2/$($jq[0])" $jq[1] $jqExe
}

# gum has no ARM64 build for Windows; Windows on Arm runs the x64 one.
$gumSha = "0397091dec9b4e8f00e02b90fd3eb07bf45acabbdb61d67437950f18e03a8b79"
$gumStamp = Join-Path $out "gum.sha256"
if (-not (Test-Path (Join-Path $out "gum.exe")) -or (Get-Content $gumStamp -ErrorAction SilentlyContinue) -ne $gumSha) {
  $zip = Join-Path $out "gum.zip"
  $dir = Join-Path $out "gum-unpacked"
  Get-Checked "https://github.com/charmbracelet/gum/releases/download/v2.0.2/gum_2.0.2_Windows_x86_64.zip" $gumSha $zip
  if (Test-Path $dir) { Remove-Item -Recurse -Force $dir }
  Expand-Archive $zip $dir
  Copy-Item (Get-ChildItem $dir -Recurse -Filter gum.exe | Select-Object -First 1).FullName (Join-Path $out "gum.exe")
  Copy-Item (Get-ChildItem $dir -Recurse -Filter "LICENSE*" | Select-Object -First 1).FullName (Join-Path $out "gum-LICENSE.txt")
  Remove-Item -Recurse -Force $dir, $zip
  Set-Content $gumStamp $gumSha
}
"tools ($Arch): $out"
