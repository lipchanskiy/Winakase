# Dot-sourced by omarchy-default-browser, -editor and the launchers: where Omarchy keeps
# the default browser and editor ($HOME/.local/state/omarchy/defaults/<kind>, the shell's
# HOME), and how to find each choice's program on Windows.
function ConvertTo-NativePath([string]$p) { if ($p -match '^/[A-Za-z]:') { $p.Substring(1) } else { $p } }
$script:defaultsDir = Join-Path $(if ($env:HOME) { ConvertTo-NativePath $env:HOME } else { $env:USERPROFILE }) '.local/state/omarchy/defaults'

function Get-OmarchyDefault([string]$kind) {
  $file = Join-Path $script:defaultsDir $kind
  if (Test-Path $file) { ((Get-Content -TotalCount 1 $file) -as [string]).Trim() } else { '' }
}

function Set-OmarchyDefault([string]$kind, [string]$value) {
  New-Item -ItemType Directory -Force $script:defaultsDir | Out-Null
  [IO.File]::WriteAllText((Join-Path $script:defaultsDir $kind), "$value`n")
}

# A program by its exe name: on PATH, else registered in App Paths (where browsers are).
function Find-Program([string]$exe) {
  $found = Get-Command $exe -CommandType Application -ErrorAction SilentlyContinue | Select-Object -First 1
  if ($found) { return $found.Source }
  foreach ($root in 'HKCU:', 'HKLM:') {
    $path = (Get-ItemProperty "$root\SOFTWARE\Microsoft\Windows\CurrentVersion\App Paths\$exe.exe" -ErrorAction SilentlyContinue).'(default)'
    if ($path) { $path = $path.Trim('"'); if (Test-Path $path) { return $path } }
  }
  $null
}

# Omarchy's browser names and their programs here.
$script:browserExe = [ordered]@{ chrome = 'chrome'; edge = 'msedge'; firefox = 'firefox'; brave = 'brave'; zen = 'zen'; chromium = 'chromium' }

# The browser Windows opens web links with, by Omarchy's name for it.
function Get-WindowsBrowser {
  # Where each Windows keeps the choice: recent Windows 11 builds in UserChoiceLatest (and
  # UserChoice may hold an old one), Windows 10 and older 11 builds in UserChoice only.
  # Read here rather than asked of AssocQueryString, whose Add-Type costs a second a key.
  $key = 'HKCU:\Software\Microsoft\Windows\Shell\Associations\UrlAssociations\https'
  $progId = (Get-ItemProperty "$key\UserChoiceLatest\ProgId" -ErrorAction SilentlyContinue).ProgId
  if (-not $progId) { $progId = (Get-ItemProperty "$key\UserChoice" -ErrorAction SilentlyContinue).ProgId }
  switch -Wildcard ($progId) {
    'ChromeHTML*' { 'chrome' } 'MSEdge*' { 'edge' } 'Firefox*' { 'firefox' } 'Brave*' { 'brave' }
    'Zen*' { 'zen' } 'Chromium*' { 'chromium' } default { '' }
  }
}

# Omarchy's editor commands and their programs here; plain, Omarchy's own, is Notepad.
$script:editorExe = [ordered]@{ plain = 'notepad'; code = 'code'; cursor = 'cursor'; zeditor = 'zed'; subl = 'subl'; helix = 'hx'; vim = 'vim'; emacs = 'emacs'; nvim = 'nvim' }
$script:terminalEditors = 'nvim', 'vim', 'vi', 'nano', 'micro', 'hx', 'helix'
