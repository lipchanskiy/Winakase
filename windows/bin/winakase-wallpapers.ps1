# Omarchy's wallpapers. On Omarchy a package of their own brings them; here they come from the
# same archive, which Omarchy publishes, checked against the sum in Omarchy's package.
#   winakase-wallpapers status | install [--quiet] | update | remove
# `status` ends with 0 when they are here. `--quiet`: nobody watches, so a notification tells.
$ErrorActionPreference = 'Stop'
$ProgressPreference = 'SilentlyContinue'
$dir = "$env:WINAKASE_WALLPAPERS" -replace '/', '\'
if (-not $dir) { [Console]::Error.WriteLine('Run it as winakase does: WINAKASE_WALLPAPERS is not set.'); exit 2 }
$repo = 'https://github.com/omacom/omarchy-themes-backgrounds'
$have = if (Test-Path "$dir\version") { (Get-Content "$dir\version" -TotalCount 1).Trim() }
$quiet = '--quiet' -in $args

function Send-Note($title, $text) {
  if ($quiet -and $env:WINAKASE_EXE) { & $env:WINAKASE_EXE --run omarchy-notification-send $title $text *> $null } else { "$title. $text" }
}
# The theme in use takes its pictures anew. The one it shows is chosen again if it goes: our
# drawn wallpaper when the theme's own come, the theme's own when they are removed.
function Update-Theme($going) {
  if (-not $env:WINAKASE_EXE) { return }
  $current = "$env:HOME" -replace '^/([a-zA-Z])/', '$1:/'
  $state = "$current/.local/state/winakase/current"
  if (-not (Test-Path "$state/theme.name")) { return }
  $chosen = $false
  try { $chosen = [string](Get-Item "$state/background").Target -match $going } catch { }
  $env:OMARCHY_THEME_WAIT = '1'
  if ($chosen) { & $env:WINAKASE_EXE --run omarchy-theme-set (Get-Content "$state/theme.name" -TotalCount 1).Trim() *> $null }
  else { & $env:WINAKASE_EXE --run omarchy-theme-refresh *> $null }
}

function Install-Wallpapers {
  # What Omarchy's own package has now; without an answer, the one known to be good.
  $version = '2026.12.23.1'; $sum = '65de4a94ede34d112a1cadb94115ae97aae9cbff59cbc307a601b8292557d475'
  try {
    $package = Invoke-RestMethod 'https://raw.githubusercontent.com/omacom/omarchy-pkgs/HEAD/pkgbuilds/omarchy-themes-backgrounds/PKGBUILD' -TimeoutSec 15
    if ($package -match '(?m)^pkgver=([\d.]+)\s*$') { $v = $Matches[1]; if ($package -match "(?m)^sha256sums=\('([0-9a-f]{64})'\)") { $version = $v; $sum = $Matches[1] } }
  } catch { }
  if ($version -eq $have) { Write-Host 'The wallpapers are up to date.'; return $false }
  $work = "$dir.new"
  Remove-Item $work -Recurse -Force -ErrorAction SilentlyContinue
  New-Item -ItemType Directory -Force "$work\x", "$work\themes" | Out-Null
  try {
    Write-Host "Downloading Omarchy's wallpapers $version (about 80 MB) from $repo"
    if ($env:WINAKASE_WALLPAPERS_ARCHIVE) { Copy-Item $env:WINAKASE_WALLPAPERS_ARCHIVE "$work\a.tar.gz" } # tests
    else { Invoke-WebRequest "$repo/archive/refs/tags/v$version.tar.gz" -OutFile "$work\a.tar.gz" -UseBasicParsing }
    if ((Get-FileHash "$work\a.tar.gz" -Algorithm SHA256).Hash -ne $sum) { throw 'The download is not what Omarchy published.' }
    & "$env:SystemRoot\System32\tar.exe" -xzf "$work\a.tar.gz" -C "$work\x" --strip-components=1
    if ($LASTEXITCODE) { throw 'The archive cannot be unpacked.' }
    $count = 0
    foreach ($theme in Get-ChildItem "$work\x" -Directory | Where-Object Name -match '^[a-z0-9][a-z0-9-]*$') {
      $files = @(Get-ChildItem $theme.FullName -File | Where-Object { $_.Name -match '^[\w.-]+\.(webp|jpe?g|png)$' -and -not $_.LinkType })
      if (-not $files) { continue }
      New-Item -ItemType Directory "$work\themes\$($theme.Name)\backgrounds" | Out-Null
      $files | Move-Item -Destination "$work\themes\$($theme.Name)\backgrounds"
      $count += $files.Count
    }
    if (-not $count) { throw 'There are no wallpapers in the archive.' }
    # Windows reads WebP with an extension from the Store, which may have been removed.
    $webp = Get-ChildItem "$work\themes" -Recurse -Filter *.webp | Sort-Object Length | Select-Object -First 1
    if ($webp -and $env:WINAKASE_EXE) {
      & $env:WINAKASE_EXE --image thumbnail $webp.FullName "$work\try.jpg" 32 18 *> $null
      if (-not (Test-Path "$work\try.jpg")) { throw 'Windows cannot read WebP pictures. Install "WebP Image Extensions" from the Microsoft Store and try again.' }
      Remove-Item "$work\try.jpg"
    }
    Copy-Item "$work\x\LICENSE" "$work\LICENSE"
    Set-Content "$work\version" $version
    Remove-Item "$work\x", "$work\a.tar.gz" -Recurse -Force
    if (Test-Path $dir) { Remove-Item $dir -Recurse -Force }
    Move-Item $work $dir
  } finally { Remove-Item $work -Recurse -Force -ErrorAction SilentlyContinue }
  Write-Host "$count wallpapers, under the MIT licence of Omarchy: $dir\LICENSE"
  return $true
}

switch ($args[0]) {
  'status' { if ($have) { "Omarchy's wallpapers $have"; exit 0 }; 'Not installed'; exit 1 }
  { $_ -in 'install', 'update' } {
    if ($_ -eq 'update' -and -not $have) { exit 0 }
    try { $new = Install-Wallpapers } catch {
      Send-Note "Omarchy's wallpapers were not installed" $_.Exception.Message
      exit 1
    }
    if (-not $new) { exit 0 }
    Update-Theme 'winakase[^/\\]*\.png$'
    Send-Note "Omarchy's wallpapers are here" 'Super + Ctrl + Space picks another one.'
  }
  'remove' {
    if (-not $have) { exit 0 }
    Remove-Item $dir -Recurse -Force
    Update-Theme 'current[/\\]theme[/\\]backgrounds[/\\]'
    Send-Note "Omarchy's wallpapers are removed" 'Themes show their drawn ones again.'
  }
  default { [Console]::Error.WriteLine('Usage: winakase-wallpapers status | install [--quiet] | update | remove'); exit 2 }
}
