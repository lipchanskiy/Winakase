# Quits Winakase and starts it again, in its new version if one is waiting.
$ErrorActionPreference = 'Stop'
. (Join-Path $PSScriptRoot 'winakase-outside.ps1')
$dry = $env:WINAKASE_DRY_RUN -eq '1'
$folder = Split-Path $env:WINAKASE_EXE
$package = Get-AppxPackage -Name Winakase | Where-Object { $folder.StartsWith($_.InstallLocation, 'OrdinalIgnoreCase') } | Select-Object -First 1
if ($dry) { "would restart $(if ($package) { $package.PackageFullName } else { $folder })"; exit 0 }
& $env:WINAKASE_EXE quit
if ($LASTEXITCODE) { exit 1 }
if (-not $package) { & $env:WINAKASE_EXE start; exit $LASTEXITCODE }

# A new version that waits is taken by Windows once nothing of the old one runs, and this
# command is of the old one. A terminal opened from Winakase is, too, and stays open: the
# old version starts then, and says why.
$app = "shell:AppsFolder\$($package.PackageFamilyName)!Winakase"
$line = (Get-WaitLine $package.InstallLocation) + @"
if (-not `$open) { try { Add-AppxPackage -RegisterByFamilyName -MainPackage '$($package.PackageFamilyName)' -ErrorAction Stop } catch {} }
explorer.exe '$app'
`$new = Get-Content "`$env:LOCALAPPDATA\Winakase\updates\ready" -ErrorAction SilentlyContinue
if (`$open -and `$new -and `$new -ne '$env:WINAKASE_VERSION') {
  Start-Sleep 20
  & "`$env:LOCALAPPDATA\Microsoft\WindowsApps\winakase.exe" --run omarchy-notification-send "Winakase `$new still waits" 'Close the terminals opened from Winakase, then restart it.'
}
"@
if (-not (Start-Outside $line)) { explorer.exe $app }
exit 0
