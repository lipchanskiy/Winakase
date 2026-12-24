# Dot-sourced by the omarchy-pkg-* scripts: Omarchy's package names on Windows
# (windows/packages.txt) and what of them is installed, from the registry and the
# managers' folders: winget list takes seconds.
$script:wingetKey = '_Microsoft.Winget.Source_8wekyb3d8bbwe'

function Read-PackageMap {
  $map = New-Object 'System.Collections.Generic.Dictionary[string,object]'
  foreach ($line in [IO.File]::ReadAllLines((Join-Path $PSScriptRoot '..\packages.txt'))) {
    if ($line -notmatch '^([^\s#]\S*)\s+([\w.+-]+)((?:\s+(?:appx|scoop|choco):\S+)*)(?:\s+(\^.*?))?\s*$') { continue }
    $package = @{ Name = $Matches[1]; Winget = $Matches[2]; Pattern = $Matches[4]; Appx = @(); Scoop = $null; Choco = $null }
    foreach ($word in $Matches[3].Trim() -split '\s+') {
      $kind, $value = $word -split ':', 2
      if ($kind -eq 'appx') { $package.Appx += $value } elseif ($kind) { $package[$kind] = $value }
    }
    $map[$package.Name] = $package
  }
  return , $map
}

function Test-Scoop($name) {
  if (-not $name) { return $false }
  $roots = @($env:SCOOP, "$env:USERPROFILE\scoop", $env:SCOOP_GLOBAL, "$env:ProgramData\scoop") | Where-Object { $_ }
  return [bool]($roots | Where-Object { Test-Path -LiteralPath "$_\apps\$name\current" })
}

function Test-Choco($name) {
  $root = if ($env:ChocolateyInstall) { $env:ChocolateyInstall } else { "$env:ProgramData\chocolatey" }
  return [bool]($name -and (Test-Path -LiteralPath "$root\lib\$name"))
}

# Apps & features: the keys winget made, and the names of the rest.
function Read-InstalledPrograms {
  $script:wingetIds = New-Object 'System.Collections.Generic.HashSet[string]' ([StringComparer]::OrdinalIgnoreCase)
  $script:programNames = New-Object 'System.Collections.Generic.List[string]'
  foreach ($hive in @('LocalMachine', 'Registry64'), @('LocalMachine', 'Registry32'), @('CurrentUser', 'Registry64')) {
    $base = [Microsoft.Win32.RegistryKey]::OpenBaseKey($hive[0], $hive[1])
    $root = $base.OpenSubKey('SOFTWARE\Microsoft\Windows\CurrentVersion\Uninstall')
    if (-not $root) { continue }
    foreach ($name in $root.GetSubKeyNames()) {
      if ($name.EndsWith($script:wingetKey, [StringComparison]::OrdinalIgnoreCase)) {
        [void]$script:wingetIds.Add($name.Substring(0, $name.Length - $script:wingetKey.Length))
        continue
      }
      try { $key = $root.OpenSubKey($name) } catch { continue }
      if (-not $key) { continue }
      $title = [string]$key.GetValue('DisplayName')
      if ($title) { $script:programNames.Add($title) }
      $key.Dispose()
    }
  }
}

# The family names (<name>_<publisher>) of the user's app packages.
function Read-AppPackages {
  $script:families = New-Object 'System.Collections.Generic.HashSet[string]' ([StringComparer]::OrdinalIgnoreCase)
  $root = [Microsoft.Win32.Registry]::CurrentUser.OpenSubKey('Software\Classes\Local Settings\Software\Microsoft\Windows\CurrentVersion\AppModel\Repository\Packages')
  if (-not $root) { return }
  foreach ($name in $root.GetSubKeyNames()) {
    $parts = $name.Split('_')
    [void]$script:families.Add($parts[0] + '_' + $parts[-1])
  }
}

function Test-Package($package) {
  if (-not $package) { return $false }
  if ($null -eq $script:wingetIds) { Read-InstalledPrograms }
  if ($script:wingetIds.Contains($package.Winget)) { return $true }
  if ($package.Pattern) { foreach ($title in $script:programNames) { if ($title -match $package.Pattern) { return $true } } }
  if ($package.Appx) {
    if ($null -eq $script:families) { Read-AppPackages }
    foreach ($family in $package.Appx) { if ($script:families.Contains($family)) { return $true } }
  }
  return (Test-Scoop $package.Scoop) -or (Test-Choco $package.Choco)
}

function Test-PackageName($map, $name) {
  return $map.ContainsKey($name) -and (Test-Package $map[$name])
}

# The named packages, each program once. Ends the script when Windows has nothing for one
# of them, before anything is touched.
function Resolve-Packages($map, $names) {
  $unknown = @($names | Where-Object { -not $map.ContainsKey($_) })
  if ($unknown) {
    [Console]::Error.WriteLine("No Windows package is known for: $($unknown -join ', '). Nothing was changed.")
    [Console]::Error.WriteLine('Search with winget search <name>, or pick one with winakase pkg install or winakase pkg remove.')
    exit 1
  }
  $seen = @{}
  foreach ($name in $names) {
    $package = $map[$name]
    if ($seen[$package.Winget]) { continue }
    $seen[$package.Winget] = $true
    $package
  }
}

# Runs a manager, or with WINAKASE_DRY_RUN=1 prints the command line. $script:worked says
# how it went: the manager's own output goes straight to the terminal.
function Invoke-Manager([string[]]$command) {
  $script:worked = $true
  if ($env:WINAKASE_DRY_RUN -eq '1') { [Console]::Out.WriteLine($command -join ' '); return }
  $rest = $command[1..($command.Length - 1)]
  $global:LASTEXITCODE = 0
  & $command[0] @rest
  # Also fine: 3010 and 1641, a restart is needed; -1978335189, winget finds it installed.
  $fine = @(0, 3010, 1641) + $(if ($command[1] -eq 'install') { -1978335189 })
  $script:worked = $fine -contains $LASTEXITCODE
}
