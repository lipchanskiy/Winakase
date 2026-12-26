# omarchy:summary=Restart the touchpad
. (Join-Path $PSScriptRoot 'winakase-elevate.ps1')
# Page 0D, usage 05: a touchpad, whatever its maker calls it.
$pads = @(Get-PnpDevice -Class HIDClass -PresentOnly -ErrorAction SilentlyContinue | Where-Object { $_.HardwareID -match 'UP:000D_U:0005' })
if (-not $pads) { 'This computer has no touchpad that Windows knows.'; exit 0 }
"Restarting the touchpad...`n"
Invoke-Elevated (($pads | ForEach-Object { "pnputil /restart-device '$($_.InstanceId -replace "'", "''")' | Out-Null; if (`$LASTEXITCODE -notin 0, 3010) { throw }" }) -join '; ')
'Done.'
