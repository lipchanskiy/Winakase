# The theme's colour in Chrome and Brave. They take it only as a policy, which an administrator
# writes. Asking for one on every theme would be a nuisance, so `setup` asks once and leaves a
# scheduled task that Windows runs. All the task can do is copy one checked colour
# (#rrggbb) from the user's key into the user's browser policies, or take it out again and
# remove itself. Its text is in the task, where only an administrator can change it.
#   winakase-browser-theme setup | apply <#rrggbb> | remove
$ErrorActionPreference = 'Stop'
$sid = [Security.Principal.WindowsIdentity]::GetCurrent().User.Value
$task = "Browser theme $sid"
$key = 'HKCU:\Software\Winakase'
$flag = Join-Path $env:USERPROFILE '.local\state\winakase\toggles\follow-chrome-theme-changes'

function ConvertTo-Encoded($text) { [Convert]::ToBase64String([Text.Encoding]::Unicode.GetBytes($text)) }

# What the task does. @SID@ is the user's; nothing else comes from outside but the colour.
$work = @'
$user = 'Registry::HKEY_USERS\@SID@\Software'
$color = [string](Get-ItemProperty "$user\Winakase" -ErrorAction SilentlyContinue).BrowserColor
foreach ($name in 'Google\Chrome', 'BraveSoftware\Brave') {
  $policy = "$user\Policies\$name"
  if ($color -cmatch '\A#[0-9a-fA-F]{6}\z') {
    if (-not (Test-Path "$user\$(if ($name -like 'Brave*') { 'BraveSoftware\Brave-Browser' } else { $name })")) { continue }
    if (-not (Test-Path $policy)) { New-Item $policy -Force | Out-Null }
    Set-ItemProperty $policy BrowserThemeColor $color
  } elseif (Test-Path $policy) {
    Remove-ItemProperty $policy BrowserThemeColor -ErrorAction SilentlyContinue
    $left = Get-Item $policy
    if (-not $left.ValueCount -and -not $left.SubKeyCount) { Remove-Item $policy }
  }
}
if ($color -ceq 'remove') { Unregister-ScheduledTask -TaskPath '\Winakase\' -TaskName 'Browser theme @SID@' -Confirm:$false }
'@.Replace('@SID@', $sid)

# What the administrator is asked for: the task, which the user may start but not change.
$powershell = '%SystemRoot%\System32\WindowsPowerShell\v1.0\powershell.exe'
$install = @'
$ErrorActionPreference = 'Stop'
$action = New-ScheduledTaskAction -Execute '@PS@' -Argument '-NoProfile -NonInteractive -EncodedCommand @WORK@'
$system = New-ScheduledTaskPrincipal -UserId 'S-1-5-18' -LogonType ServiceAccount -RunLevel Highest
$settings = New-ScheduledTaskSettingsSet -AllowStartIfOnBatteries -DontStopIfGoingOnBatteries -ExecutionTimeLimit (New-TimeSpan -Minutes 1)
Register-ScheduledTask -TaskPath '\Winakase\' -TaskName '@TASK@' -Action $action -Principal $system -Settings $settings -Description 'Winakase: the theme colour in Chrome and Brave' -Force | Out-Null
$service = New-Object -ComObject Schedule.Service; $service.Connect()
$service.GetFolder('\Winakase').GetTask('@TASK@').SetSecurityDescriptor('D:P(A;;FA;;;SY)(A;;FA;;;BA)(A;;GRGX;;;@SID@)', 0)
'@.Replace('@PS@', $powershell).Replace('@WORK@', (ConvertTo-Encoded $work)).Replace('@TASK@', $task).Replace('@SID@', $sid)

function Get-Task {
  try { $s = New-Object -ComObject Schedule.Service; $s.Connect(); $s.GetFolder('\Winakase').GetTask($task) } catch { $null }
}

function Set-Color($color) {
  $t = Get-Task
  if (-not $t) { [Console]::Error.WriteLine('Chrome is not set up to follow the theme.'); exit 1 }
  if (-not (Test-Path $key)) { New-Item $key -Force | Out-Null }
  Set-ItemProperty $key BrowserColor $color
  [void]$t.Run($null)
  $until = (Get-Date).AddSeconds(15)
  # Done when the policies say so.
  do {
    Start-Sleep -Milliseconds 200
    $set = @('Google\Chrome', 'BraveSoftware\Brave' | ForEach-Object { (Get-ItemProperty "HKCU:\Software\Policies\$_" -ErrorAction SilentlyContinue).BrowserThemeColor } | Where-Object { $_ })
    $done = if ($color -eq 'remove') { -not $set -and -not (Get-Task) } else { $set -contains $color }
  } while (-not $done -and (Get-Date) -lt $until)
  if (-not $done) { [Console]::Error.WriteLine('The colour did not reach the browser.') }
  # A running browser reads its policies again when it is told to; one that isn't running stays so.
  foreach ($name in 'chrome', 'brave') {
    $exe = (Get-Process $name -ErrorAction SilentlyContinue | Where-Object Path | Select-Object -First 1).Path
    if ($exe) { Start-Process $exe '--refresh-platform-policy', '--no-startup-window' }
  }
}

switch ($args[0]) {
  'setup' {
    if ($env:WINAKASE_DRY_RUN -eq '1') { $install; '----'; $work; exit 0 }
    if (-not (Get-Task)) {
      try { $p = Start-Process ([Environment]::ExpandEnvironmentVariables($powershell)) '-NoProfile', '-NonInteractive', '-EncodedCommand', (ConvertTo-Encoded $install) -Verb RunAs -WindowStyle Hidden -Wait -PassThru }
      catch { [Console]::Error.WriteLine('Not allowed: Chrome keeps its own look.'); exit 1 }
      if ($p.ExitCode -or -not (Get-Task)) { [Console]::Error.WriteLine('The task could not be made: Chrome keeps its own look.'); exit 1 }
    }
    New-Item -ItemType File -Force $flag | Out-Null
    $colors = Get-Content (Join-Path $env:USERPROFILE '.local\state\winakase\current\theme\colors.toml') -Raw
    if ($colors -match '(?m)^\s*background\s*=\s*"(#[0-9a-fA-F]{6})"') { Set-Color $Matches[1] }
  }
  'apply' {
    if ($args[1] -notmatch '\A#[0-9a-fA-F]{6}\z') { [Console]::Error.WriteLine('Usage: winakase-browser-theme apply <#rrggbb>'); exit 1 }
    Set-Color $args[1]
  }
  'remove' {
    Remove-Item $flag -Force -ErrorAction SilentlyContinue
    if (Get-Task) { Set-Color 'remove' }
    Remove-ItemProperty $key BrowserColor -ErrorAction SilentlyContinue
  }
  default { [Console]::Error.WriteLine('Usage: winakase-browser-theme setup | apply <#rrggbb> | remove'); exit 1 }
}
