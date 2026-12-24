# One update for everything on this computer: winget with the Store, scoop, Chocolatey, mise,
# extra themes, Windows itself, and Winakase.
#   omarchy-update [-y | --check]
# `--check` only says what there is.
$bad = @($args | Where-Object { $_ -notin '-y', '--yes', '--check' })
if ($bad) { [Console]::Error.WriteLine('Usage: omarchy update [-y | --check]'); exit 2 }
$check = '--check' -in $args
$yes = '-y' -in $args -or '--yes' -in $args
$failed = [Collections.Generic.List[string]]::new()
[Console]::OutputEncoding = [Text.Encoding]::UTF8

function Test-Program($name) { [bool](Get-Command $name -CommandType Application, ExternalScript -ErrorAction SilentlyContinue) }
function Write-Step($text) { Write-Host "`n$text" -ForegroundColor Green }
function Invoke-Step($name, [scriptblock]$run) {
  Write-Step $name
  $global:LASTEXITCODE = 0
  try { & $run | Out-Host } catch { Write-Host $_.Exception.Message -ForegroundColor Yellow; $global:LASTEXITCODE = 1 }
  if ($LASTEXITCODE) { $failed.Add($name) }
}

# Anyone may ask what Windows Update has; installing is an administrator's.
function Get-WindowsUpdates {
  $searcher = (New-Object -ComObject Microsoft.Update.Session).CreateUpdateSearcher()
  @($searcher.Search('IsInstalled=0 and IsHidden=0').Updates | ForEach-Object Title)
}
$installWindows = @'
$session = New-Object -ComObject Microsoft.Update.Session
$found = $session.CreateUpdateSearcher().Search('IsInstalled=0 and IsHidden=0').Updates
$wanted = New-Object -ComObject Microsoft.Update.UpdateColl
foreach ($u in $found) { if (-not $u.InstallationBehavior.CanRequestUserInput) { if (-not $u.EulaAccepted) { continue }; [void]$wanted.Add($u) } }
if (-not $wanted.Count) { exit 0 }
$get = $session.CreateUpdateDownloader(); $get.Updates = $wanted; [void]$get.Download()
$put = $session.CreateUpdateInstaller(); $put.Updates = $wanted; $done = $put.Install()
if ($done.ResultCode -notin 2, 3) { exit 1 }
if ($done.RebootRequired) { exit 3 }
exit 0
'@

if ($check) {
  if (Test-Program winget) { Write-Step 'winget and the Store'; winget upgrade --accept-source-agreements --disable-interactivity | Where-Object { $_ -match '\S' -and $_ -notmatch '[█▒]|^\s*[-\\|/]\s*$' } }
  if (Test-Program scoop) { Write-Step 'scoop'; scoop status }
  if (Test-Program choco) { Write-Step 'Chocolatey'; choco outdated --limit-output }
  Write-Step 'Windows'
  try { $list = Get-WindowsUpdates; if ($list) { $list } else { 'Up to date' } } catch { 'Windows Update gives no answer' }
  Write-Step 'Winakase'
  & (Join-Path $PSScriptRoot 'omarchy-update-available.ps1')
  exit 0
}

if (-not $yes) {
  if ([Console]::IsInputRedirected) { [Console]::Error.WriteLine('Nobody to ask: add -y.'); exit 2 }
  'This updates your apps, themes and Windows. Apps that are open may close, so save your work first.'
  if ((Read-Host 'Update now? [Y/n]') -match '^\s*n') { 'Nothing was updated.'; exit 1 }
}

if (Test-Program winget) {
  Invoke-Step 'winget and the Store' {
    winget upgrade --all --accept-source-agreements --accept-package-agreements
    if ($LASTEXITCODE -eq -1978335189) { $global:LASTEXITCODE = 0 } # nothing to update
  }
}
if (Test-Program scoop) { Invoke-Step 'scoop' { scoop update; scoop update '*' } }
if (Test-Program choco) { Invoke-Step 'Chocolatey' { choco upgrade all -y } }
if (Test-Program mise) { Invoke-Step 'mise' { mise up } }
if ($env:WINAKASE_EXE) {
  & $env:WINAKASE_EXE --run omarchy-theme-extras *> $null
  if (-not $LASTEXITCODE) { Invoke-Step 'Extra themes' { & $env:WINAKASE_EXE --run omarchy-theme-update } }
}

$wallpapers = Join-Path $PSScriptRoot 'winakase-wallpapers.ps1'
if ($env:WINAKASE_WALLPAPERS -and (Test-Path "$env:WINAKASE_WALLPAPERS\version")) { Invoke-Step "Omarchy's wallpapers" { & $wallpapers update } }

Write-Step 'Windows'
$restart = $false
try {
  $list = Get-WindowsUpdates
  if (-not $list) { 'Up to date' }
  else {
    $list
    'Windows asks for an administrator to install these.'
    $encoded = [Convert]::ToBase64String([Text.Encoding]::Unicode.GetBytes($installWindows))
    try {
      $p = Start-Process "$env:SystemRoot\System32\WindowsPowerShell\v1.0\powershell.exe" '-NoProfile', '-NonInteractive', '-EncodedCommand', $encoded -Verb RunAs -WindowStyle Hidden -Wait -PassThru
      $restart = $p.ExitCode -eq 3
      if ($p.ExitCode -notin 0, 3) { $failed.Add('Windows') }
    } catch { 'Not allowed: they wait in Settings > Windows Update.' }
  }
} catch { Write-Host 'Windows Update gives no answer' -ForegroundColor Yellow; $failed.Add('Windows') }

Write-Step 'Winakase'
& (Join-Path $PSScriptRoot 'winakase-release.ps1') check
if (-not $LASTEXITCODE) { Invoke-Step 'Its new version' { & (Join-Path $PSScriptRoot 'winakase-release.ps1') install } }

''
if ($failed.Count) { Write-Host "Not everything was updated: $($failed -join ', '). See above." -ForegroundColor Yellow }
else { Write-Host 'Everything is up to date.' -ForegroundColor Green }
if ($restart) { 'Restart Windows to finish.' }
exit [int]($failed.Count -gt 0)
