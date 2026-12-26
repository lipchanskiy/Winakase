# Dot-sourced by the omarchy-pkg-* scripts: Omarchy's package names on Windows
# (windows/packages.txt) and what of them is installed, from the registry and the
# managers' folders: winget list takes seconds.
$script:wingetKey = '_Microsoft.Winget.Source_8wekyb3d8bbwe'

function Read-PackageMap {
  $map = New-Object 'System.Collections.Generic.Dictionary[string,object]'
  foreach ($line in [IO.File]::ReadAllLines((Join-Path $PSScriptRoot '..\packages.txt'))) {
    if ($line -notmatch '^([^\s#]\S*)\s+(\S+)((?:\s+(?:appx|scoop|choco|own):\S+)*)(?:\s+(\^.*?))?\s*$') { continue }
    $package = @{ Name = $Matches[1]; Winget = $Matches[2]; Pattern = $Matches[4]; Appx = @(); Scoop = $null; Choco = $null; Own = @() }
    foreach ($word in $Matches[3].Trim() -split '\s+') {
      $kind, $value = $word -split ':', 2
      if ($kind -eq 'appx') { $package.Appx += $value } elseif ($kind -eq 'own') { $package.Own += [Environment]::ExpandEnvironmentVariables($value.Replace('~', ' ')) } elseif ($kind) { $package[$kind] = $value }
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

# npm's own packages live beside its commands, in %APPDATA%\npm unless the user moved them.
function Get-NpmFolder($package) {
  $root = if ($env:npm_config_prefix) { $env:npm_config_prefix } else { "$env:APPDATA\npm" }
  $settings = "$env:USERPROFILE\.npmrc"
  if (Test-Path -LiteralPath $settings) {
    foreach ($line in [IO.File]::ReadAllLines($settings)) { if ($line -match '^\s*prefix\s*=\s*"?(.+?)"?\s*$') { $root = [Environment]::ExpandEnvironmentVariables($Matches[1]).Replace('${APPDATA}', $env:APPDATA) } }
  }
  "$root\node_modules\$($package.Winget.Substring(4).Replace('/', '\'))"
}

function Test-Package($package) {
  if (-not $package) { return $false }
  if ($package.Winget -like 'npm:*') { return (Test-Path -LiteralPath (Get-NpmFolder $package)) }
  if ($package.Own) { return [bool]($package.Own | Where-Object { $_ -notlike '*.lnk' -and (Test-Path -LiteralPath $_) }) }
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

# What installs a package: winget, else scoop, else Chocolatey; npm's with npm; and for
# those that are in none of them, their maker's own installer, as its site says to run it.
function Get-InstallCommand($package) {
  $from = $package.Winget
  if ($from -like 'npm:*') { return 'npm', 'install', '-g', $from.Substring(4) }
  if ($from -like 'maker:*') { return 'maker', $from.Substring(6) }
  if (Get-Command winget -ErrorAction SilentlyContinue) {
    $id, $source = if ($from -like 'store:*') { $from.Substring(6), 'msstore' } else { $from, 'winget' }
    return 'winget', 'install', '-e', '--id', $id, '--source', $source, '--accept-source-agreements', '--accept-package-agreements'
  }
  if ($package.Scoop -and (Get-Command scoop -ErrorAction SilentlyContinue)) { return 'scoop', 'install', $package.Scoop }
  if ($package.Choco -and (Get-Command choco -ErrorAction SilentlyContinue)) { return 'choco', 'install', '-y', $package.Choco }
}

# npm comes with Node.js, which may have been installed a moment ago.
function Install-Npm {
  if (Get-Command npm -ErrorAction SilentlyContinue) { return }
  'This one comes through npm, so Node.js first.'
  Invoke-Manager @('winget', 'install', '-e', '--id', 'OpenJS.NodeJS.LTS', '--source', 'winget', '--accept-source-agreements', '--accept-package-agreements')
  $env:Path = @($env:Path, [Environment]::GetEnvironmentVariable('Path', 'Machine'), [Environment]::GetEnvironmentVariable('Path', 'User'), "$env:APPDATA\npm") -join ';'
}

# The maker's installer, downloaded whole before it runs: a PowerShell script in a process
# of its own, an app package with its updates (.appinstaller), or an .msi. {version} in an
# address is that of the newest release on GitHub.
function Invoke-Maker([string]$url) {
  $script:worked = $true
  if ($env:WINAKASE_DRY_RUN -eq '1') { [Console]::Out.WriteLine("installer $url"); return }
  $script:worked = $false
  if ($url -like '*{version}*') {
    $latest = $url.Substring(0, $url.IndexOf('/releases/latest')) + '/releases/latest'
    $request = [Net.HttpWebRequest]::Create($latest); $request.AllowAutoRedirect = $false; $request.UserAgent = 'Mozilla/5.0'
    try { $answer = $request.GetResponse(); $tag = $answer.Headers['Location'].Split('/')[-1]; $answer.Dispose() } catch { [Console]::Error.WriteLine("$latest did not answer."); return }
    $url = $url.Replace('/latest/download/', "/download/$tag/").Replace('{version}', $tag.TrimStart('v'))
  }
  # What follows '#' are the script's own arguments.
  $url, $words = $url -split '#', 2
  $words = @("$words" -split ' ' | Where-Object { $_ })
  "Downloading $url"
  if ($url -like '*.appinstaller') {
    try { Add-AppxPackage -AppInstallerFile $url -ErrorAction Stop; $script:worked = $true } catch { [Console]::Error.WriteLine($_.Exception.Message) }
    return
  }
  $folder = New-Item -ItemType Directory (Join-Path ([IO.Path]::GetTempPath()) ('winakase-' + [Guid]::NewGuid().ToString('N')))
  try {
    $file = Join-Path $folder $(if ($url -like '*.msi') { 'setup.msi' } else { 'install.ps1' })
    try { Invoke-WebRequest -UseBasicParsing $url -OutFile $file } catch { [Console]::Error.WriteLine($_.Exception.Message); return }
    if ($file -like '*.msi') {
      $script:worked = (Start-Process msiexec.exe -ArgumentList '/i', "`"$file`"", '/passive' -Wait -PassThru).ExitCode -in 0, 3010, 1641
    } else {
      # Windows PowerShell reads a file without a byte order mark in the old code page.
      [IO.File]::WriteAllText($file, [IO.File]::ReadAllText($file), [Text.UTF8Encoding]::new($true))
      $global:LASTEXITCODE = 0
      & powershell.exe -NoProfile -ExecutionPolicy Bypass -File $file @words
      $script:worked = $LASTEXITCODE -eq 0
    }
  } finally { Remove-Item -LiteralPath $folder -Recurse -Force -ErrorAction SilentlyContinue }
}

# Takes away what a maker's installer put there (own: in packages.txt, only below the
# user's own folder), or the .msi by its entry in Apps & features.
function Remove-Own($package) {
  $script:worked = $true
  $dry = $env:WINAKASE_DRY_RUN -eq '1'
  foreach ($path in $package.Own) {
    if (-not (Test-Path -LiteralPath $path)) { continue }
    if (-not [IO.Path]::GetFullPath($path).StartsWith("$env:USERPROFILE\", [StringComparison]::OrdinalIgnoreCase)) { $script:worked = $false; continue }
    if ($dry) { [Console]::Out.WriteLine("delete $path"); continue }
    try { Remove-Item -LiteralPath $path -Recurse -Force -ErrorAction Stop } catch { [Console]::Error.WriteLine("$path is in use. Close it and try again."); $script:worked = $false }
  }
  if ($package.Own) { return }
  if ($package.Appx) {
    foreach ($app in Get-AppxPackage | Where-Object { $_.PackageFamilyName -in $package.Appx }) {
      if ($dry) { [Console]::Out.WriteLine("remove $($app.PackageFamilyName)") } else { try { Remove-AppxPackage $app -ErrorAction Stop } catch { $script:worked = $false } }
    }
    return
  }
  $keys = 'HKLM:\SOFTWARE\Microsoft\Windows\CurrentVersion\Uninstall\*', 'HKLM:\SOFTWARE\WOW6432Node\Microsoft\Windows\CurrentVersion\Uninstall\*', 'HKCU:\SOFTWARE\Microsoft\Windows\CurrentVersion\Uninstall\*'
  $entry = Get-ItemProperty $keys -ErrorAction SilentlyContinue | Where-Object { $_.DisplayName -match $package.Pattern -and $_.PSChildName -match '^\{[0-9A-F-]{36}\}$' } | Select-Object -First 1
  if (-not $entry) { $script:worked = $false; return }
  if ($dry) { [Console]::Out.WriteLine("msiexec /x $($entry.PSChildName)"); return }
  $script:worked = (Start-Process msiexec.exe -ArgumentList '/x', $entry.PSChildName, '/passive' -Wait -PassThru).ExitCode -in 0, 3010, 1641
}
