# omarchy:summary=Switch the notebook's touchpad or touch screen off and on
# omarchy:args=<touchpad|touchscreen> [on|off|toggle|cycle]
# Windows switches the device itself, which it asks an administrator for. Which one it was is
# kept: a device that is off can't be found by what it does.
. (Join-Path $PSScriptRoot 'winakase-elevate.ps1')
. (Join-Path $PSScriptRoot 'winakase-defaults.ps1')
$kind = [string]$args[0]; $action = if ($args.Count -gt 1) { [string]$args[1] } else { 'toggle' }
if ($kind -notin 'touchpad', 'touchscreen' -or $action -notin 'on', 'off', 'toggle', 'cycle') { [Console]::Error.WriteLine('Usage: omarchy-toggle-input-device <touchpad|touchscreen> [on|off|toggle|cycle]'); exit 1 }
$file = Join-Path (Split-Path $script:defaultsDir) "toggles/hypr/$kind-disabled-name"
$off = Test-Path $file
if ($action -eq 'toggle') { $action = if ($off) { 'on' } else { 'off' } }
if ($action -eq 'cycle') { if (-not $off) { & (Join-Path $PSScriptRoot 'omarchy-restart-trackpad.ps1') }; exit }
if (($action -eq 'off') -eq $off) { exit 0 }
# Page 0D: usage 05 is a touchpad, 04 a touch screen, whatever their makers call them.
$ids = if ($off) { @(Get-Content $file | Where-Object { $_ }) } else {
  $usage = if ($kind -eq 'touchpad') { 'UP:000D_U:0005' } else { 'UP:000D_U:0004' }
  @(Get-PnpDevice -Class HIDClass -PresentOnly -Status OK -ErrorAction SilentlyContinue | Where-Object { $_.HardwareID -match $usage } | ForEach-Object InstanceId)
}
if (-not $ids) { [Console]::Error.WriteLine("No $kind device found"); exit 1 }
$verb = if ($off) { 'Enable-PnpDevice' } else { 'Disable-PnpDevice' }
Invoke-Elevated (($ids | ForEach-Object { "$verb -InstanceId '$($_ -replace "'", "''")' -Confirm:`$false" }) -join '; ')
if ($env:WINAKASE_DRY_RUN -eq '1') { exit 0 }
if ($off) { Remove-Item $file } else { New-Item -ItemType Directory -Force (Split-Path $file) | Out-Null; [IO.File]::WriteAllLines($file, [string[]]$ids) }
exit 0
