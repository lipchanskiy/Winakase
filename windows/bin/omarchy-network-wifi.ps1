# omarchy:summary=Control Wi-Fi radio, networks and connections
# Omarchy's bin/omarchy-network-wifi on Windows, for the network panel: netsh for
# profiles and connections, Windows.Devices.Radios for the radio.
#   connect [--password-stdin] [--identity U] [--interface IF] [--hidden] -- <ssid>
#   disconnect [--] [interface]     forget [--ssid] [--] <ssid>
#   on | off | toggle               band [auto|2.4|5|6]     status
$ErrorActionPreference = 'Stop'
$command = $args[0]
$rest = @($args | Select-Object -Skip 1)

function Get-Positional($list) {
  $seen = $false; $out = @()
  for ($i = 0; $i -lt $list.Count; $i++) {
    if ($seen) { $out += $list[$i]; continue }
    switch ($list[$i]) {
      '--' { $seen = $true }
      { $_ -in '--identity', '--interface', '--password' } { $i++ }
      { $_ -like '--*' } { }
      default { $out += $list[$i] }
    }
  }
  return ,$out
}
function Get-Option($list, $name) {
  for ($i = 0; $i -lt $list.Count - 1; $i++) { if ($list[$i] -eq '--') { break }; if ($list[$i] -eq $name) { return $list[$i + 1] } }
  return $null
}
function Get-InterfaceState {
  $fields = @{}
  foreach ($line in (netsh wlan show interfaces)) {
    if ($line -match '^\s*([^:]+?)\s*:\s*(.*)$' -and -not $fields.ContainsKey($Matches[1])) { $fields[$Matches[1]] = $Matches[2].Trim() }
  }
  return $fields
}
function Test-Profile($ssid) {
  foreach ($line in (netsh wlan show profiles)) { if ($line -match ':\s*(.+?)\s*$' -and $Matches[1] -eq $ssid) { return $true } }
  return $false
}
# The authentication the network announces ("WPA2-Personal", "WPA3-Personal", "Open").
function Get-Authentication($ssid) {
  $current = $null
  foreach ($line in (netsh wlan show networks)) {
    if ($line -match '^SSID \d+ : (.*)$') { $current = $Matches[1].Trim(); continue }
    if ($current -eq $ssid -and $line -match '^\s*Authentication\s*:\s*(.*)$') { return $Matches[1].Trim() }
  }
  return ''
}
function Escape-Xml($text) { return [Security.SecurityElement]::Escape($text) }

function Set-Radio($state) {
  # WinRT from Windows PowerShell: pwsh has no WinRT projection.
  $script = @'
Add-Type -AssemblyName System.Runtime.WindowsRuntime
$await = [System.WindowsRuntimeSystemExtensions].GetMethods() | Where-Object { $_.Name -eq 'AsTask' -and $_.GetParameters().Count -eq 1 -and $_.GetParameters()[0].ParameterType.Name -eq 'IAsyncOperation`1' } | Select-Object -First 1
function Wait($op, [Type]$type) { $t = $await.MakeGenericMethod($type).Invoke($null, @($op)); $t.Wait(-1) | Out-Null; $t.Result }
[Windows.Devices.Radios.Radio, Windows.System.Devices, ContentType = WindowsRuntime] | Out-Null
$radios = Wait ([Windows.Devices.Radios.Radio]::GetRadiosAsync()) ([System.Collections.Generic.IReadOnlyList[Windows.Devices.Radios.Radio]])
$wifi = $radios | Where-Object { $_.Kind -eq 'WiFi' } | Select-Object -First 1
if (-not $wifi) { exit 1 }
$want = '__STATE__'
if ($want -eq 'toggle') { $want = if ($wifi.State -eq 'On') { 'Off' } else { 'On' } }
$result = Wait ($wifi.SetStateAsync($want)) ([Windows.Devices.Radios.RadioAccessStatus])
if ("$result" -ne 'Allowed') { [Console]::Error.WriteLine("Wi-Fi radio: $result"); exit 1 }
'@
  $file = Join-Path ([IO.Path]::GetTempPath()) ("winakase-radio-" + [guid]::NewGuid() + ".ps1")
  try {
    [IO.File]::WriteAllText($file, ($script -replace '__STATE__', $state))
    & powershell.exe -NoProfile -NonInteractive -ExecutionPolicy Bypass -File $file
    $code = $LASTEXITCODE
  } finally { Remove-Item -LiteralPath $file -Force -ErrorAction SilentlyContinue }
  exit $code
}

switch ($command) {
  'connect' {
    $ssid = (Get-Positional $rest) | Select-Object -Last 1
    if (-not $ssid) { [Console]::Error.WriteLine('connect: no SSID'); exit 2 }
    $iface = Get-Option $rest '--interface'
    $password = if ($rest -contains '--password-stdin') { [Console]::In.ReadLine() } else { Get-Option $rest '--password' }
    if (Get-Option $rest '--identity') { [Console]::Error.WriteLine('connect: WPA-Enterprise is not supported here yet'); exit 1 }
    if ($password -or -not (Test-Profile $ssid)) {
      $auth = Get-Authentication $ssid
      if ($auth -match 'Open' -and -not $password) { $authentication = 'open'; $encryption = 'none' }
      elseif (-not $password) { [Console]::Error.WriteLine('Secrets were required, but not provided'); exit 1 }
      elseif ($auth -match 'WPA3') { $authentication = 'WPA3SAE'; $encryption = 'AES' }
      else { $authentication = 'WPA2PSK'; $encryption = 'AES' }
      $name = Escape-Xml $ssid
      $key = if ($password) { "<sharedKey><keyType>passPhrase</keyType><protected>false</protected><keyMaterial>$(Escape-Xml $password)</keyMaterial></sharedKey>" } else { '' }
      $xml = "<?xml version=`"1.0`"?><WLANProfile xmlns=`"http://www.microsoft.com/networking/WLAN/profile/v1`"><name>$name</name><SSIDConfig><SSID><name>$name</name></SSID><nonBroadcast>$(if ($rest -contains '--hidden') { 'true' } else { 'false' })</nonBroadcast></SSIDConfig><connectionType>ESS</connectionType><connectionMode>auto</connectionMode><MSM><security><authEncryption><authentication>$authentication</authentication><encryption>$encryption</encryption><useOneX>false</useOneX></authEncryption>$key</security></MSM></WLANProfile>"
      # The passphrase only passes through a file of the user's own, gone right after.
      $file = Join-Path ([IO.Path]::GetTempPath()) ("winakase-wlan-" + [guid]::NewGuid() + ".xml")
      try {
        [IO.File]::WriteAllText($file, $xml)
        $added = netsh wlan add profile filename="$file" user=current
        if ($LASTEXITCODE -ne 0) { [Console]::Error.WriteLine("$added"); exit 1 }
      } finally { Remove-Item -LiteralPath $file -Force -ErrorAction SilentlyContinue }
    }
    $connectArgs = @('wlan', 'connect', "name=$ssid", "ssid=$ssid")
    if ($iface) { $connectArgs += "interface=$iface" }
    $out = netsh @connectArgs
    if ($LASTEXITCODE -ne 0) { [Console]::Error.WriteLine("$out"); exit 1 }
    # Wait for the link, as nmcli does.
    for ($i = 0; $i -lt 40; $i++) {
      Start-Sleep -Milliseconds 500
      $state = Get-InterfaceState
      if ($state['SSID'] -eq $ssid -and $state['State'] -match '^connected') { exit 0 }
    }
    if ($password) { [Console]::Error.WriteLine('Secrets were required, but not provided') }
    else { [Console]::Error.WriteLine("Could not connect to $ssid") }
    exit 1
  }
  'disconnect' {
    $iface = (Get-Positional $rest) | Select-Object -First 1
    if ($iface) { netsh wlan disconnect interface="$iface" | Out-Null } else { netsh wlan disconnect | Out-Null }
    exit $LASTEXITCODE
  }
  'forget' {
    $ssid = (Get-Positional $rest) | Select-Object -Last 1
    if (-not $ssid) { [Console]::Error.WriteLine('forget: no SSID'); exit 2 }
    netsh wlan delete profile name="$ssid" | Out-Null
    exit $LASTEXITCODE
  }
  { $_ -in 'on', 'off', 'toggle' } { Set-Radio $(if ($_ -eq 'on') { 'On' } elseif ($_ -eq 'off') { 'Off' } else { 'toggle' }) }
  'band' { exit 0 } # Windows picks the band; nothing to pin
  'status' { $s = Get-InterfaceState; "$($s['State'])`t$($s['SSID'])`t$($s['Signal'])"; exit 0 }
  default { [Console]::Error.WriteLine('Usage: omarchy-network-wifi connect|disconnect|forget|on|off|toggle|band|status'); exit 2 }
}
