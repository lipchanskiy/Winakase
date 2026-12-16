# Packages through whatever manager the machine has: winget first, then scoop, then
# Chocolatey. Runs in a terminal window of its own, where the manager shows its progress
# and asks what it needs to.
#   winakase-pkg install <winget id> [scoop:<name>] [choco:<name>]
#   winakase-pkg install                 search, pick, install
#   winakase-pkg remove <winget id> [scoop:<name>] [choco:<name>]
#   winakase-pkg remove                  pick from what is installed, remove
#   winakase-pkg upgrade                 upgrade everything each manager knows about
param([Parameter(Position = 0)][string]$Verb, [Parameter(Position = 1, ValueFromRemainingArguments)][string[]]$Rest, [switch]$InTerminal)
$ErrorActionPreference = 'Stop'

if (-not $InTerminal) {
  $wt = Get-Command wt.exe -ErrorAction SilentlyContinue
  $pwsh = (Get-Command pwsh.exe -ErrorAction SilentlyContinue).Source
  if (-not $pwsh) { $pwsh = (Get-Command powershell.exe).Source }
  $title = switch ($Verb) { 'install' { 'Install' } 'remove' { 'Remove' } 'upgrade' { 'Update' } default { 'Packages' } }
  # Package ids and names only ([\w.:+-]): nothing a terminal re-parses.
  $inner = @($pwsh, '-NoLogo', '-NoProfile', '-ExecutionPolicy', 'Bypass', '-File', $PSCommandPath, $Verb) + @($Rest | Where-Object { $_ -match '^[\w.:+-]+$' }) + '-InTerminal'
  if ($wt) {
    Start-Process -FilePath $wt.Source -ArgumentList (@('-w', 'new', 'new-tab', '--title', "`"$title`"", '--') + ($inner | ForEach-Object { "`"$_`"" }))
  } else {
    Start-Process -FilePath $pwsh -ArgumentList ($inner | Select-Object -Skip 1 | ForEach-Object { "`"$_`"" })
  }
  exit 0
}

function Has($name) { [bool](Get-Command $name -ErrorAction SilentlyContinue) }
$ids = @{ winget = $null; scoop = $null; choco = $null }
foreach ($r in $Rest) {
  if ($r -match '^(scoop|choco):(.+)$') { $ids[$Matches[1]] = $Matches[2] } elseif (-not $ids.winget) { $ids.winget = $r }
}
function Finish($code) {
  Write-Host ''
  if ($code -eq 0) { Write-Host 'Done.' -ForegroundColor Green } else { Write-Host "Finished with exit code $code." -ForegroundColor Yellow }
  Read-Host 'Press Enter to close' | Out-Null
  exit $code
}
function Pick($items, $prompt) {
  if (-not $items) { return $null }
  for ($i = 0; $i -lt $items.Count; $i++) { Write-Host ("{0,3}. {1}" -f ($i + 1), $items[$i].Label) }
  $n = Read-Host $prompt
  if ($n -match '^\d+$' -and [int]$n -ge 1 -and [int]$n -le $items.Count) { return $items[[int]$n - 1] }
  return $null
}
# winget's table: the column under "Id" holds each package's id.
function WingetRows($lines) {
  $header = $lines | Where-Object { $_ -match '^Name\s+Id\s+' } | Select-Object -First 1
  if (-not $header) { return @() }
  $at = $header.IndexOf('Id'); $after = $header.IndexOf('Version')
  $rows = @(); $started = $false
  foreach ($l in $lines) {
    if ($l -eq $header) { $started = $true; continue }
    if (-not $started -or $l -match '^-+$' -or $l.Length -le $at) { continue }
    $id = ($l.Substring($at, [Math]::Max(1, [Math]::Min($after, $l.Length) - $at))).Trim().Split(' ')[0]
    if ($id) { $rows += [pscustomobject]@{ Id = $id; Label = $l.Trim() } }
  }
  return $rows
}

$code = 0
switch ($Verb) {
  'install' {
    if (-not $ids.winget -and -not $ids.scoop -and -not $ids.choco) {
      $query = Read-Host 'Search packages'
      if (-not $query) { exit 0 }
      if (Has winget) {
        $found = WingetRows (winget search --accept-source-agreements -- $query)
        $choice = Pick $found 'Install which (number, Enter to cancel)'
        if ($choice) { winget install --accept-source-agreements --accept-package-agreements -e --id $choice.Id; $code = $LASTEXITCODE }
      } elseif (Has scoop) { scoop search $query; $name = Read-Host 'Install which (name)'; if ($name) { scoop install $name; $code = $LASTEXITCODE } }
      elseif (Has choco) { choco search $query; $name = Read-Host 'Install which (name)'; if ($name) { choco install -y $name; $code = $LASTEXITCODE } }
      else { Write-Host 'No package manager: install App Installer (winget) from the Microsoft Store.'; $code = 1 }
      Finish $code
    }
    if ($ids.winget -and (Has winget)) { winget install --accept-source-agreements --accept-package-agreements -e --id $ids.winget; $code = $LASTEXITCODE }
    elseif ($ids.scoop -and (Has scoop)) { scoop install $ids.scoop; $code = $LASTEXITCODE }
    elseif ($ids.choco -and (Has choco)) { choco install -y $ids.choco; $code = $LASTEXITCODE }
    else { Write-Host 'None of the package managers here knows this package.'; $code = 1 }
    Finish $code
  }
  'remove' {
    if (-not $ids.winget -and -not $ids.scoop -and -not $ids.choco) {
      if (-not (Has winget)) { Start-Process 'ms-settings:appsfeatures'; exit 0 }
      $query = Read-Host 'Filter installed packages (Enter for all)'
      $listArgs = @('list', '--accept-source-agreements'); if ($query) { $listArgs += @('--', $query) }
      $choice = Pick (WingetRows (winget @listArgs)) 'Remove which (number, Enter to cancel)'
      if ($choice) { winget uninstall -e --id $choice.Id; $code = $LASTEXITCODE }
      Finish $code
    }
    if ($ids.winget -and (Has winget)) { winget uninstall -e --id $ids.winget; $code = $LASTEXITCODE }
    elseif ($ids.scoop -and (Has scoop)) { scoop uninstall $ids.scoop; $code = $LASTEXITCODE }
    elseif ($ids.choco -and (Has choco)) { choco uninstall -y $ids.choco; $code = $LASTEXITCODE }
    else { Start-Process 'ms-settings:appsfeatures'; exit 0 }
    Finish $code
  }
  'upgrade' {
    if (Has winget) { Write-Host '== winget' -ForegroundColor Cyan; winget upgrade --all --accept-source-agreements --accept-package-agreements; $code = $LASTEXITCODE }
    if (Has scoop) { Write-Host '== scoop' -ForegroundColor Cyan; scoop update; scoop update '*' }
    if (Has choco) { Write-Host '== choco' -ForegroundColor Cyan; choco upgrade all -y }
    Finish $code
  }
  default { Write-Host 'Usage: winakase-pkg install|remove|upgrade [winget id] [scoop:name] [choco:name]'; Finish 2 }
}
