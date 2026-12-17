# omarchy:summary=Open the default browser
# omarchy:args=[--private] [url]
# Omarchy's bin/omarchy-launch-browser on Windows: a new window of the browser chosen with
# omarchy-default-browser, else of the one Windows opens web links with; private with
# --private.
. (Join-Path $PSScriptRoot 'winakase-defaults.ps1')
$browser = Get-OmarchyDefault browser
if (-not $browser) { $browser = Get-WindowsBrowser }
. (Join-Path $PSScriptRoot 'winakase-user-env.ps1')
$private = $args -contains '--private'
$rest = @($args | Where-Object { $_ -ne '--private' })

$exe = if ($script:browserExe.Contains($browser)) { Find-Program $script:browserExe[$browser] }
if (-not $exe) {
  # A browser Winakase doesn't know: let Windows open the page, or a blank one.
  if ($rest) { Start-Process $rest[0] } else { Start-Process 'about:blank' }
  exit 0
}
$flags = switch ($browser) {
  { $_ -in 'firefox', 'zen' } { if ($private) { '-private-window' } else { '-new-window' } }
  'edge' { '--new-window'; if ($private) { '--inprivate' } }
  default { '--new-window'; if ($private) { '--incognito' } }  # Chromium browsers
}
Start-Process -FilePath $exe -ArgumentList (@($flags) + $rest)
