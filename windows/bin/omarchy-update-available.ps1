# Whether a newer Winakase is out: 0 when there is one. Asks GitHub for its latest release.
$have = [version]'0.0'
if (-not [version]::TryParse(($env:WINAKASE_VERSION -replace '[-+].*$'), [ref]$have) -or $have -le [version]'0.0.0.0') { 'This is a build of its own: no updates.'; exit 1 }
try { $latest = Invoke-RestMethod 'https://api.github.com/repos/lipchanskiy/Winakase/releases/latest' -TimeoutSec 10 -Headers @{ 'User-Agent' = 'Winakase' } }
catch { 'GitHub gives no answer.'; exit 1 }
$new = [version]'0.0'
if ([version]::TryParse(($latest.tag_name -replace '^v|[-+].*$'), [ref]$new) -and [version]::new($new.Major, $new.Minor, [Math]::Max(0, $new.Build)) -gt [version]::new($have.Major, $have.Minor, [Math]::Max(0, $have.Build))) {
  "Winakase $new is out: https://github.com/lipchanskiy/Winakase/releases/latest"
  exit 0
}
'Winakase is up to date'
exit 1
