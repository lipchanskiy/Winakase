# Dot-sourced by omarchy-webapp-* and omarchy-tui-*: apps of the user's own making. On Omarchy
# each is a .desktop file; here a shortcut in the Start menu, where the launcher finds it too.
. (Join-Path $PSScriptRoot 'winakase-defaults.ps1')
$script:shortcutRoot = if ($env:WINAKASE_SHORTCUTS) { $env:WINAKASE_SHORTCUTS } else { [Environment]::GetFolderPath('Programs') }
$script:shortcutIcons = Join-Path $env:LOCALAPPDATA 'Winakase\app-icons'
if ($env:WINAKASE_SHORTCUTS) { $script:shortcutIcons = Join-Path $env:WINAKASE_SHORTCUTS 'icons' }
$script:shortcutFolders = @{ web = 'Winakase Web Apps'; tui = 'Winakase Terminal Apps' }

function Stop-With([string]$why) { [Console]::Error.WriteLine($why); exit 1 }
function Get-ShortcutFolder([string]$kind) { Join-Path $script:shortcutRoot $script:shortcutFolders[$kind] }
function Get-Shortcuts([string]$kind) { @(Get-ChildItem -LiteralPath (Get-ShortcutFolder $kind) -Filter *.lnk -ErrorAction SilentlyContinue | ForEach-Object BaseName | Sort-Object) }
# The name becomes a file's.
function Assert-Name([string]$name) {
  if (-not $name.Trim() -or $name -in '.', '..' -or $name.IndexOfAny([IO.Path]::GetInvalidFileNameChars()) -ge 0) { Stop-With "This can't be an app's name: $name" }
}
function Get-IconFile([string]$kind, [string]$name) { Join-Path $script:shortcutIcons "$kind-$(($name.ToLowerInvariant() -replace '[^\p{L}\p{Nd}]+', '-').Trim('-')).ico" }

# Any picture Windows can read becomes an .ico of 256 dots; false when it is none.
function Save-Icon([byte[]]$bytes, [string]$file) {
  Add-Type -AssemblyName System.Drawing
  try {
    $source = [Drawing.Image]::FromStream([IO.MemoryStream]::new($bytes))
    $square = [Drawing.Bitmap]::new(256, 256)
    $canvas = [Drawing.Graphics]::FromImage($square)
    $canvas.InterpolationMode = 'HighQualityBicubic'
    $scale = [Math]::Min(256 / $source.Width, 256 / $source.Height)
    $w = $source.Width * $scale; $h = $source.Height * $scale
    $canvas.DrawImage($source, [single]((256 - $w) / 2), [single]((256 - $h) / 2), [single]$w, [single]$h)
    $png = [IO.MemoryStream]::new(); $square.Save($png, [Drawing.Imaging.ImageFormat]::Png)
    $canvas.Dispose(); $square.Dispose(); $source.Dispose()
  } catch { return $false }
  New-Item -ItemType Directory -Force (Split-Path $file) | Out-Null
  $out = [IO.BinaryWriter]::new([IO.File]::Create($file))
  # One picture, 256 x 256 (written as 0), 32 bits, a PNG that starts at byte 22.
  $out.Write([byte[]](0, 0, 1, 0, 1, 0, 0, 0, 0, 0, 1, 0, 32, 0)); $out.Write([int]$png.Length); $out.Write([int]22); $out.Write($png.ToArray()); $out.Dispose()
  $true
}
function Get-Download([string]$url) {
  try { $answer = Invoke-WebRequest -Uri $url -TimeoutSec 10 -UseBasicParsing -ErrorAction Stop; if ($answer.Content -is [byte[]]) { $answer.Content } else { [Text.Encoding]::UTF8.GetBytes([string]$answer.Content) } } catch { $null }
}
# From an address, or a file on this computer.
function Save-IconFrom([string]$ref, [string]$file) {
  $bytes = if ($ref -match '^https?://') { Get-Download $ref } elseif ($ref) { $path = ConvertTo-NativePath $ref; if (Test-Path -LiteralPath $path -PathType Leaf) { [IO.File]::ReadAllBytes($path) } }
  [bool]($bytes -and (Save-Icon $bytes $file))
}
# The site's own icon, as Omarchy looks for it: the page's, the well-known one, Google's copy.
function Save-SiteIcon([string]$url, [string]$file) {
  $site = [Uri]$url
  $page = Get-Download $url
  if ($page) {
    $link = [regex]::Match([Text.Encoding]::UTF8.GetString($page), '<link[^>]*rel=["''][^"'']*apple-touch-icon[^"'']*["''][^>]*>', 'IgnoreCase').Value
    $href = [regex]::Match($link, 'href=["'']([^"'']+)', 'IgnoreCase').Groups[1].Value
    if ($href -and (Save-IconFrom ([Uri]::new($site, [Net.WebUtility]::HtmlDecode($href))).AbsoluteUri $file)) { return $true }
  }
  (Save-IconFrom ([Uri]::new($site, '/apple-touch-icon.png')).AbsoluteUri $file) -or (Save-IconFrom "https://www.google.com/s2/favicons?domain=$($site.Host)&sz=256" $file)
}

function New-Shortcut([string]$kind, [string]$name, [string]$target, [string]$arguments, [int]$window = 1) {
  $folder = Get-ShortcutFolder $kind
  New-Item -ItemType Directory -Force $folder | Out-Null
  $link = (New-Object -ComObject WScript.Shell).CreateShortcut((Join-Path $folder "$name.lnk"))
  $link.TargetPath = $target; $link.Arguments = $arguments; $link.Description = $name; $link.WindowStyle = $window; $link.WorkingDirectory = $env:USERPROFILE
  $icon = Get-IconFile $kind $name
  if (Test-Path -LiteralPath $icon) { $link.IconLocation = "$icon,0" }
  $link.Save()
}
function Remove-Shortcut([string]$kind, [string]$name) {
  $folder = Get-ShortcutFolder $kind
  Remove-Item -LiteralPath (Join-Path $folder "$name.lnk") -ErrorAction Stop
  Remove-Item -LiteralPath (Get-IconFile $kind $name) -ErrorAction SilentlyContinue
  if (-not (Get-ChildItem -LiteralPath $folder -Force)) { Remove-Item -LiteralPath $folder }
}
# With names: those. Without: picked from the menu.
function Remove-Shortcuts([string]$kind, [string]$prompt, $names) {
  $have = Get-Shortcuts $kind
  if (-not $have) { Stop-With 'There are none to remove.' }
  $name = if ($names) { $names -join ' ' } else { [string](& (ConvertTo-NativePath $env:WINAKASE_CLI) --run omarchy-menu-select $prompt @have) }
  if (-not $name) { exit 0 }
  if ($name -notin $have) { Stop-With "There is no $name. There are: $($have -join ', ')" }
  Remove-Shortcut $kind $name
  "$name has been removed."
}
