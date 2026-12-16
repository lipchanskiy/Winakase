# omarchy:summary=Dock settings and pinned apps
# Omarchy's bin/omarchy-dock on Windows: the same subcommands, on the same shell.json.
#   position [top|bottom|left|right]   visibility [always|first-app|hidden|off]
#   background [auto|glassy|none]      pinned [<id>...]   pin <id>   unpin <id>
#   defaults                           sync-glass (nothing to sync: no compositor blur)
$ErrorActionPreference = 'Stop'
$command = $args[0]
$rest = @($args | Select-Object -Skip 1)

# HOME is handed to the shell in POSIX shape (/C:/...).
$homeDir = if ($env:HOME) { $env:HOME -replace '^/([A-Za-z]:)', '$1' } else { $env:USERPROFILE }
$configFile = Join-Path $homeDir '.config/omarchy/shell.json'
$defaultsFile = Join-Path ($env:OMARCHY_PATH -replace '^/([A-Za-z]:)', '$1') 'config/omarchy/shell.json'

function Read-Config {
  $file = if ((Test-Path $configFile) -and (Get-Item $configFile).Length -gt 0) { $configFile } else { $defaultsFile }
  return Get-Content -Raw -Encoding utf8 $file | ConvertFrom-Json
}
function Save-Config($config) {
  New-Item -ItemType Directory -Force (Split-Path $configFile) | Out-Null
  $tmp = "$configFile.tmp"
  [IO.File]::WriteAllText($tmp, ($config | ConvertTo-Json -Depth 32), [Text.UTF8Encoding]::new($false))
  Move-Item -Force $tmp $configFile
}
function Fail($message) { [Console]::Error.WriteLine("omarchy-dock: $message"); exit 1 }
function Dock($config) {
  if (-not $config.PSObject.Properties['dock']) { $config | Add-Member -NotePropertyName dock -NotePropertyValue ([pscustomobject]@{}) }
  return $config.dock
}
function Set-Field($object, $name, $value) {
  if ($object.PSObject.Properties[$name]) { $object.$name = $value } else { $object | Add-Member -NotePropertyName $name -NotePropertyValue $value }
}
function Pins($config) {
  if ($config.PSObject.Properties['dock'] -and $config.dock.PSObject.Properties['pinned']) { return @($config.dock.pinned) }
  $defaults = Get-Content -Raw -Encoding utf8 $defaultsFile | ConvertFrom-Json
  return @($defaults.dock.pinned)
}
function Setting($name, $allowed, $default) {
  $config = Read-Config
  if ($rest.Count -eq 0) {
    $value = if ($config.PSObject.Properties['dock'] -and $config.dock.PSObject.Properties[$name]) { $config.dock.$name } else { $default }
    $value; exit 0
  }
  if ($rest.Count -ne 1 -or $allowed -notcontains $rest[0]) { Fail "$name must be one of: $($allowed -join ', ')" }
  Set-Field (Dock $config) $name $rest[0]
  Save-Config $config
}

switch ($command) {
  'position' { Setting 'position' @('top', 'bottom', 'left', 'right') 'bottom' }
  'visibility' { Setting 'visibility' @('always', 'first-app', 'hidden', 'off') 'first-app' }
  'background' { Setting 'background' @('auto', 'glassy', 'none') 'auto' }
  'sync-glass' { exit 0 }
  'pinned' {
    $config = Read-Config
    if ($rest.Count -eq 0) { Pins $config; exit 0 }
    $ids = @(); foreach ($id in $rest) { $id = $id -replace '\.desktop$', ''; if ($id -and $ids -notcontains $id) { $ids += $id } }
    Set-Field (Dock $config) 'pinned' $ids
    Save-Config $config
  }
  'pin' {
    if ($rest.Count -ne 1) { Fail 'pin takes one desktop id' }
    $config = Read-Config; $id = $rest[0] -replace '\.desktop$', ''
    $pins = @(Pins $config); if ($pins -notcontains $id) { $pins += $id }
    Set-Field (Dock $config) 'pinned' $pins; Save-Config $config
  }
  'unpin' {
    if ($rest.Count -ne 1) { Fail 'unpin takes one desktop id' }
    $config = Read-Config; $id = $rest[0] -replace '\.desktop$', ''
    Set-Field (Dock $config) 'pinned' @(Pins $config | Where-Object { $_ -ne $id }); Save-Config $config
  }
  # The dock's settings go; its pins come back from the taskbar on the next start.
  'defaults' { $config = Read-Config; $config.PSObject.Properties.Remove('dock'); Save-Config $config }
  default { [Console]::Error.WriteLine('Usage: omarchy-dock position|visibility|background|pinned|pin|unpin|defaults'); exit 2 }
}
