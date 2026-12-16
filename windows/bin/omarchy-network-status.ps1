# omarchy:summary=Print active network status for the shell
# omarchy:args=[--verbose]
# Same contract as Omarchy's bin/omarchy-network-status:
#   line 1: <wifi|ethernet|disconnected>\t<name>\t<signal 0-100>\t<freq MHz>
#   --verbose adds key\tvalue lines (iface, ip, prefix, gateway, ...).
param([switch]$Verbose)
$ErrorActionPreference = 'SilentlyContinue'

$route = Get-NetRoute -DestinationPrefix '0.0.0.0/0' | Sort-Object RouteMetric, InterfaceMetric | Select-Object -First 1
if (-not $route) { "disconnected`t`t`t"; exit 0 }
$adapter = Get-NetAdapter -InterfaceIndex $route.InterfaceIndex

$wifi = $null
if ($adapter.PhysicalMediaType -match '802\.11' -or $adapter.InterfaceDescription -match 'Wi-?Fi|Wireless') {
  $fields = @{}
  foreach ($line in (netsh wlan show interfaces)) {
    if ($line -match '^\s*([^:]+?)\s*:\s*(.*)$') { if (-not $fields.ContainsKey($Matches[1])) { $fields[$Matches[1]] = $Matches[2].Trim() } }
  }
  $wifi = $fields
}

if ($wifi -and $wifi['SSID']) {
  $signal = ($wifi['Signal'] -replace '[^0-9]', '')
  $channel = [int]($wifi['Channel'] -replace '[^0-9]', '')
  $freq = if ($channel -ge 1 -and $channel -le 14) { 2407 + 5 * $channel } elseif ($channel -gt 14) { 5000 + 5 * $channel } else { '' }
  "wifi`t$($wifi['SSID'])`t$signal`t$freq"
} else {
  "ethernet`t$($adapter.Name)`t`t"
}

if ($Verbose) {
  $ip = Get-NetIPAddress -InterfaceIndex $route.InterfaceIndex -AddressFamily IPv4 | Select-Object -First 1
  $stats = Get-NetAdapterStatistics -Name $adapter.Name
  "iface`t$($adapter.Name)"
  "ip`t$($ip.IPAddress)"
  "prefix`t$($ip.PrefixLength)"
  "gateway`t$($route.NextHop)"
  # Round trips to the router and to the internet, one ping each, side by side; an empty
  # value is a lost packet (the panel counts those).
  $probe = '1.1.1.1'
  $router = if ($route.NextHop -and $route.NextHop -ne '0.0.0.0') { (New-Object Net.NetworkInformation.Ping).SendPingAsync($route.NextHop, 1000) }
  $internet = (New-Object Net.NetworkInformation.Ping).SendPingAsync($probe, 1000)
  $ms = { param($task) try { $r = $task.GetAwaiter().GetResult(); if ($r.Status -eq 'Success') { $r.RoundtripTime } else { '' } } catch { '' } }
  if ($router) { "router_ping_ms`t$(& $ms $router)" }
  "internet_ping_ms`t$(& $ms $internet)"
  "rx_bytes`t$($stats.ReceivedBytes)"
  "tx_bytes`t$($stats.SentBytes)"
  if ($wifi -and $wifi['SSID']) {
    "type`twifi"
    "ssid`t$($wifi['SSID'])"
    "bitrate`t$($wifi['Receive rate (Mbps)']) Mbit/s"
  } else {
    "type`tethernet"
    "speed`t$([int64]$adapter.Speed / 1000000)"
  }
}
