# omarchy:summary=Open the default browser
# omarchy:args=[--private] [url]
# Omarchy's bin/omarchy-launch-browser on Windows: a new window of the browser Windows
# opens web links with, private with --private.
. (Join-Path $PSScriptRoot 'winakase-user-env.ps1')
$private = $args -contains '--private'
$rest = @($args | Where-Object { $_ -ne '--private' })

$progId = (Get-ItemProperty 'HKCU:\Software\Microsoft\Windows\Shell\Associations\UrlAssociations\https\UserChoice' -ErrorAction SilentlyContinue).ProgId
$exe = $null
if ($progId) {
  $command = (Get-ItemProperty "Registry::HKEY_CLASSES_ROOT\$progId\shell\open\command" -ErrorAction SilentlyContinue).'(default)'
  if ($command -match '^\s*"([^"]+)"' -or $command -match '^\s*(\S+)') { $exe = $Matches[1] }
}
if (-not $exe -or -not (Test-Path $exe)) {
  # No browser of the user's own on record: Edge, which Windows always has.
  if ($rest) { Start-Process $rest[0] } else { Start-Process 'microsoft-edge:' }
  exit 0
}
$name = [IO.Path]::GetFileNameWithoutExtension($exe).ToLowerInvariant()
$flags = switch -Wildcard ($name) {
  'firefox*' { if ($private) { '-private-window' } else { '-new-window' } }
  'msedge' { '--new-window'; if ($private) { '--inprivate' } }
  default { '--new-window'; if ($private) { '--incognito' } }  # Chromium browsers
}
Start-Process -FilePath $exe -ArgumentList (@($flags) + $rest)
