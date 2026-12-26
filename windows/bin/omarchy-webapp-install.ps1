# omarchy:summary=Create a desktop launcher for a web app
# omarchy:args=[name] [url] [icon-url]
# omarchy:examples=omarchy webapp install | omarchy webapp install HEY https://app.hey.com
# Opens in a window of its own, in the browser chosen in Setup > Defaults if it can do that
# (Chrome, Edge, Brave, Chromium), else in Chrome or Edge.
. (Join-Path $PSScriptRoot 'winakase-shortcuts.ps1')
$name, $url, $icon = @($args) + $null, $null, $null | Select-Object -First 3
$asked = $args.Count -lt 2
if ($asked) {
  "A web app opens in a window of its own and is found by the launcher.`n"
  if (-not $name) { $name = Read-Host 'Name' }
  Assert-Name $name
  $url = Read-Host 'Address'
}
Assert-Name $name
if ($url -and $url -notmatch '^[a-zA-Z][a-zA-Z0-9+.-]*:') { $url = "https://$url" }
if ($url -notmatch '^https?://[^\s"]+$') { Stop-With 'The address must start with http or https and have no spaces.' }

$known = Get-OmarchyDefault 'browser'
$browser = foreach ($each in @($known) + 'chrome', 'edge') {
  if ($each -in 'chrome', 'edge', 'brave', 'chromium') { $found = Find-Program $script:browserExe[$each]; if ($found) { $found; break } }
}
if (-not $browser) { Stop-With 'Web apps need Chrome, Edge, Brave or Chromium.' }

$file = Get-IconFile 'web' $name
$saved = if ($icon) { Save-IconFrom $icon $file } else { Save-SiteIcon $url $file }
if (-not $saved -and $asked) { $icon = Read-Host "The site has no icon Windows can read. A picture's address or file, or Enter for none"; if ($icon) { $saved = Save-IconFrom $icon $file } }
if (-not $saved) { "No icon was found for ${name}: it has the browser's." }
New-Shortcut 'web' $name $browser "--app=`"$url`""
"You can now find $name in the launcher (Super + Space)."
