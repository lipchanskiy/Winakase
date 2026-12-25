# omarchy:summary=Show or set what dictation runs
# omarchy:args=[wispr-flow|superwhisper|handy|openwhispr|aqua-voice|typeless|willow|voquill|windows]
# Omarchy's bin/omarchy-default-dictation on Windows: the shell runs the choice when it is
# installed (src/qs/dictation.cpp). One that isn't is installed first through winget; for
# those without a package there, their maker's page opens.
. (Join-Path $PSScriptRoot 'winakase-defaults.ps1')
$apps = [ordered]@{
  'wispr-flow' = 'https://wisprflow.ai/downloads'; superwhisper = 'superwhisper-bin'; handy = 'handy-bin'; openwhispr = 'openwhispr-bin'
  'aqua-voice' = 'https://aquavoice.com/windows'; typeless = 'typeless-bin'; willow = 'https://willowvoice.com/download'; voquill = 'https://voquill.com/download/'; windows = ''
}
$choice = $args | Select-Object -First 1
$found = if ($env:WINAKASE_EXE) { & $env:WINAKASE_EXE --run omarchy-dictation apps }
if (-not $choice) {
  $used = @($found) -match '\sused$'
  if ($used) { ($used[0] -split '\s')[0] } else { Get-OmarchyDefault dictation }
  exit 0
}
if (-not $apps.Contains($choice) -or $args.Count -gt 1) { [Console]::Error.WriteLine("Usage: omarchy default dictation [$($apps.Keys -join '|')]"); exit 1 }
$dry = $env:WINAKASE_DRY_RUN -eq '1'
if (-not $dry) { Set-OmarchyDefault dictation $choice }
if ($choice -eq 'windows') { "Dictation is Windows' own voice typing."; exit 0 }
if (@($found) -match "^$choice\s+installed") { "Dictation runs $choice."; exit 0 }
$from = $apps[$choice]
if ($from -like 'https:*') {
  if ($dry) { "would open $from" } else { Start-Process $from }
  "Install it from the page that opened. Until then dictation runs what is here."; exit 0
}
if ($dry) { "would install $from in a terminal"; exit 0 }
& $env:WINAKASE_EXE --run omarchy-launch-floating-terminal-with-presentation "omarchy-pkg-add $from"
exit $LASTEXITCODE
