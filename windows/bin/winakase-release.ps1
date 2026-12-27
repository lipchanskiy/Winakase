# Winakase's own versions: its releases on GitHub.
#   winakase-release check            0 and its number when a newer one is out
#   winakase-release install          fetches it; it starts with Winakase's next start
#   winakase-release rollback         back to the version before
#   winakase-release auto [on|ask|off]  whether new versions install by themselves
#   winakase-release daily            what the shell runs: at most one look a day
# Windows itself takes a package only when its signer is the one of the package it replaces;
# that is looked at here too, before Windows is asked.
param([string]$verb = 'check', [string]$value)
$ErrorActionPreference = 'Stop'
$ProgressPreference = 'SilentlyContinue'
[Console]::OutputEncoding = [Text.Encoding]::UTF8
if ($PSVersionTable.PSVersion.Major -lt 6) { $env:PSModulePath = [Environment]::GetEnvironmentVariable('PSModulePath', 'Machine') } # not PowerShell 7's
$dry = $env:WINAKASE_DRY_RUN -eq '1'
$data = if ($env:WINAKASE_DATA) { $env:WINAKASE_DATA } else { "$env:LOCALAPPDATA\Winakase" }
$folder = "$data\updates"
$null = New-Item -ItemType Directory -Force $folder
function Stop-With($text, $code = 1) { [Console]::Error.WriteLine($text); exit $code }
function Read-State($name) { $f = "$folder\$name"; if (Test-Path $f) { (Get-Content $f -Raw).Trim() } }
function Write-State($name, $text) { Set-Content "$folder\$name" $text -Encoding ascii }
. (Join-Path $PSScriptRoot 'winakase-version.ps1')
. (Join-Path $PSScriptRoot 'winakase-outside.ps1')
function Get-Name($text) { "$text" -replace '^v' }

$mode = Read-State 'mode'
if ($mode -notin 'on', 'ask', 'off') { $mode = 'on' }
if ($verb -eq 'auto') {
  if (-not $value) { $mode; exit 0 }
  if ($value -notin 'on', 'ask', 'off') { Stop-With 'Usage: winakase autoupdate [on|ask|off]' 2 }
  Write-State 'mode' $value
  @{ on = 'New versions install by themselves, for the next start.'; ask = 'You are told of new versions.'; off = 'Winakase does not look for new versions.' }[$value]
  exit 0
}
if ($verb -notin 'check', 'install', 'rollback', 'daily') { Stop-With 'Usage: winakase-release check|install|rollback|auto|daily' 2 }

$have = Get-PackageVersion $env:WINAKASE_VERSION
$mine = Get-Name $env:WINAKASE_VERSION
if (-not $have -or $have -le [version]'0.0.0.0') { 'This is a build of its own: no updates.'; exit 1 }
$exe = if ($env:WINAKASE_EXE) { Split-Path $env:WINAKASE_EXE } else { '' }
$package = if ($exe) { Get-AppxPackage -Name Winakase | Where-Object { $exe.StartsWith($_.InstallLocation, 'OrdinalIgnoreCase') } | Select-Object -First 1 }

function Get-Release($which) {
  # A test's own list instead of GitHub's: a file with the JSON of its releases.
  if ($dry -and $env:WINAKASE_RELEASES) {
    $all = @(Get-Content $env:WINAKASE_RELEASES -Raw | ConvertFrom-Json)
    if ($which -eq 'latest') { return $all[0] }
    return $all | Where-Object tag_name -eq ($which -replace '^tags/')
  }
  # Not GitHub's API: that answers 60 questions an hour for everyone behind one address.
  # The page of the latest release leads to its number, and a package's name follows from it.
  $site = 'https://github.com/lipchanskiy/Winakase/releases'
  $tag = $which -replace '^tags/'
  if ($which -eq 'latest' -and $mine -like '*-dev*') {
    # A test version goes on to the next one, or to the release when that is out.
    $feed = (Invoke-WebRequest "$site.atom" -TimeoutSec 15 -UseBasicParsing -UserAgent 'Winakase').Content
    $tag = [regex]::Matches($feed, '/releases/tag/(v[\w.-]+)"') | ForEach-Object { $_.Groups[1].Value } | Where-Object { Get-PackageVersion $_ } | Sort-Object { Get-PackageVersion $_ } | Select-Object -Last 1
    if (-not $tag) { throw 'no release' }
  } elseif ($which -eq 'latest') {
    $ask = [Net.HttpWebRequest]::Create("$site/latest")
    $ask.Method = 'HEAD'; $ask.AllowAutoRedirect = $false; $ask.Timeout = 15000; $ask.UserAgent = 'Winakase'
    $answer = $ask.GetResponse()
    $tag = ("$($answer.Headers['Location'])" -split '/tag/')[1]
    $answer.Close()
    if (-not $tag) { throw 'no release' }
  }
  $number = Get-PackageVersion $tag
  [pscustomobject]@{ tag_name = $tag; html_url = "$site/tag/$tag"; assets = @('x64', 'arm64' | ForEach-Object { $name = "Winakase-$number-$_.msix"; [pscustomobject]@{ name = $name; browser_download_url = "$site/download/$tag/$name" } }) }
}

function Install-Release($release, [switch]$older) {
  $number = Get-PackageVersion $release.tag_name
  $name = Get-Name $release.tag_name
  if (-not $package -and -not $dry) { Stop-With "This copy of Winakase isn't installed as an app. Get $name at $($release.html_url)" }
  $arch = if ($package) { "$($package.Architecture)".ToLower() } elseif ($env:PROCESSOR_ARCHITECTURE -eq 'ARM64') { 'arm64' } else { 'x64' }
  $asset = $release.assets | Where-Object name -like "*-$arch.msix" | Select-Object -First 1
  if (-not $asset) { Stop-With "$($release.tag_name) has no package for $arch." }
  $file = "$folder\Winakase-$number-$arch.msix"
  if (-not (Test-Path $file)) {
    # The package of the version that runs stays: the way back, also when its release is gone.
    Get-ChildItem $folder -File | Where-Object { $_.Name -match '\.(msix|part)$' -and $_.Name -ne "Winakase-$have-$arch.msix" } | Remove-Item -Force
    if ($dry -and $asset.browser_download_url -like 'file:*') { Copy-Item ([uri]$asset.browser_download_url).LocalPath "$file.part" }
    else {
      try { Invoke-WebRequest $asset.browser_download_url -OutFile "$file.part" -UseBasicParsing }
      catch { Remove-Item "$file.part" -ErrorAction SilentlyContinue; Stop-With "$($release.tag_name) could not be downloaded: $($_.Exception.Message)" }
    }
    Move-Item "$file.part" $file -Force
  }
  # Covers every byte of the package: a damaged download fails here as well.
  $signature = Get-AuthenticodeSignature $file
  if ($signature.Status -ne 'Valid' -or ($package -and $signature.SignerCertificate.Subject -ne $package.Publisher)) {
    Remove-Item $file; Stop-With "The package isn't signed by Winakase's maker ($($signature.Status)). Nothing was changed."
  }
  if ($dry) { "would install $name $(if ($older) { 'over the newer one' } else { 'for the next start' })"; return }
  if ($older) {
    # Over a newer version, and at once: Windows ends the package's programs for it, this
    # one among them, so another process does it.
    $app = "shell:AppsFolder\$($package.PackageFamilyName)!Winakase"
    # Winakase quits by itself first, which gives the windows and the taskbar back; it starts
    # again whatever came of the installation.
    $line = "Start-Sleep 3`n" + (Get-WaitLine $package.InstallLocation) + "try { Add-AppxPackage -Path '$file' -ForceUpdateFromAnyVersion -ForceApplicationShutdown } finally { explorer.exe '$app' }"
    if (-not (Start-Outside $line)) { Stop-With 'Windows did not start the installation. Nothing was changed.' }
    & $env:WINAKASE_EXE quit | Out-Null
  } else {
    Add-AppxPackage -Path $file -DeferRegistrationWhenPackagesAreInUse
  }
}

if ($verb -eq 'rollback') {
  $back = Read-State 'previous'
  if (-not $back) { Stop-With 'No earlier version is known here. All of them: https://github.com/lipchanskiy/Winakase/releases' }
  if ((Get-PackageVersion $back) -ge $have) { Stop-With "Winakase $mine is not newer than $back." }
  try { $release = Get-Release "tags/v$back" } catch { Stop-With 'GitHub gives no answer.' }
  if (-not $release) { Stop-With "There is no release $back." }
  Install-Release $release -older
  Write-State 'skip' "$mine" # it doesn't come back by itself; the one after it does
  "Winakase goes back to $back. $mine won't install by itself again."
  exit 0
}

if ($verb -eq 'daily') {
  if ($mode -eq 'off' -or (-not $package -and -not $dry)) { exit 0 }
  $last = "$folder\looked"
  if ((Test-Path $last) -and (Get-Item $last).LastWriteTime -gt (Get-Date).AddHours(-20)) { exit 0 }
  Write-State 'looked' 'Winakase looked for a new version of itself.'
}
try { $release = Get-Release 'latest' } catch { if ($verb -ne 'daily') { 'GitHub gives no answer.' }; exit 1 }
$number = Get-PackageVersion $release.tag_name
$new = Get-Name $release.tag_name
if (-not $number -or $number -le $have) { if ($verb -ne 'daily') { 'Winakase is up to date' }; exit 1 }
if ($verb -eq 'check') { "Winakase $new is out: $($release.html_url)"; exit 0 }

function Send-Note([string[]]$words) { if ($dry) { "would tell: $($words -join ' | ')" } else { & $env:WINAKASE_EXE --run omarchy-notification-send @words | Out-Null } }
if ($verb -eq 'daily') {
  if ("$new" -eq (Read-State 'skip') -or "$new" -eq (Read-State 'ready')) { exit 0 }
  # Not over a connection that is paid by the megabyte.
  $metered = try { [void][Windows.Networking.Connectivity.NetworkInformation, Windows.Networking.Connectivity, ContentType = WindowsRuntime]
    [Windows.Networking.Connectivity.NetworkInformation]::GetInternetConnectionProfile().GetConnectionCost().NetworkCostType -ne 'Unrestricted' } catch { $false }
  if ($mode -eq 'ask' -or $metered) {
    if ("$new" -ne (Read-State 'told')) {
      Send-Note "Winakase $new is out", 'It installs in the background and starts with the next start.', '--action', 'Install', 'winakase-release', 'install', '--action', 'What is new', 'omarchy-launch-browser', "$($release.html_url)"
      Write-State 'told' "$new"
    }
    exit 0
  }
}
Install-Release $release
Write-State 'previous' "$mine"
Write-State 'ready' "$new"
if ($verb -eq 'daily') { Send-Note "Winakase $new is ready", 'It starts the next time Winakase does.', '--action', 'Restart now', 'omarchy-restart-winakase', '--action', 'What is new', 'omarchy-launch-browser', "$($release.html_url)" }
else { "Winakase $new is ready. It starts the next time Winakase does: winakase restart winakase" }
