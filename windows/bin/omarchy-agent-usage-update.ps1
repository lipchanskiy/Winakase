# omarchy:summary=Regenerate the AI agent usage data files
# omarchy:args=[--force] [--limits-only] [--except <agent>] [agent...]
# Windows counterpart of Omarchy's bin/omarchy-agent-usage-update: runs Omarchy's own
# Python collectors (bin/omarchy-agent-usage-<agent>) unmodified and writes each record
# to $XDG_STATE_HOME/omarchy/agents/usage/<agent>.json, where the agents panel watches.
$ErrorActionPreference = 'Stop'

$flags = @(); $only = @(); $excluded = @{}
for ($i = 0; $i -lt $args.Count; $i++) {
  switch ($args[$i]) {
    { $_ -in '--force', '--limits-only' } { $flags += $_; continue }
    '--except' { $excluded[$args[++$i]] = $true; continue }
    default { $only += $args[$i] }
  }
}

function ConvertTo-NativePath([string]$p) { if ($p -match '^/[A-Za-z]:') { $p.Substring(1) } else { $p } }

$omarchy = ConvertTo-NativePath $env:OMARCHY_PATH
$stateHome = if ($env:XDG_STATE_HOME) { ConvertTo-NativePath $env:XDG_STATE_HOME } else { Join-Path (ConvertTo-NativePath $env:HOME) '.local/state' }
$usageDir = Join-Path $stateHome 'omarchy/agents/usage'
New-Item -ItemType Directory -Force $usageDir | Out-Null

# A real Python, not the Microsoft Store alias.
$python = Get-Command python.exe -All -ErrorAction SilentlyContinue | Where-Object { $_.Source -notmatch 'WindowsApps' } | Select-Object -First 1 -ExpandProperty Source
if (-not $python) { $python = Join-Path $env:LOCALAPPDATA 'Programs/Python/Python313/python.exe' }
if (-not (Test-Path $python)) { [Console]::Error.WriteLine('omarchy-agent-usage-update: no Python 3 found'); exit 1 }

# Collectors see the real Windows profile (Path.home() is USERPROFILE: ~/.claude, ~/.codex,
# ...) and write into the shell's state; native paths, since Python doesn't know /C:/.
$shims = Join-Path $PSScriptRoot '../python'
$env:OMARCHY_PATH = $omarchy
$env:XDG_STATE_HOME = $stateHome
foreach ($name in 'XDG_CACHE_HOME', 'XDG_CONFIG_HOME', 'XDG_DATA_HOME', 'XDG_RUNTIME_DIR') {
  $value = [Environment]::GetEnvironmentVariable($name)
  if ($value) { [Environment]::SetEnvironmentVariable($name, (ConvertTo-NativePath $value)) }
}
$env:PYTHONPATH = (Resolve-Path $shims).Path
$env:PYTHONUTF8 = '1'
$env:PYTHONDONTWRITEBYTECODE = '1'
$env:OMARCHY_AGENT_USAGE_REFRESH_AT = [string]([DateTimeOffset]::UtcNow.ToUnixTimeMilliseconds() / 1000.0)

$collectors = Get-ChildItem (Join-Path $omarchy 'bin') -Filter 'omarchy-agent-usage-*' |
  Where-Object { $_.Name -ne 'omarchy-agent-usage-update' } |
  Where-Object { $agent = $_.Name.Substring('omarchy-agent-usage-'.Length); -not $excluded[$agent] -and ($only.Count -eq 0 -or $only -contains $agent) }

# Two at a time, as upstream: every collector scans local session stores.
$jobs = $collectors | ForEach-Object -ThrottleLimit 2 -Parallel {
  $agent = $_.Name.Substring('omarchy-agent-usage-'.Length)
  $first = Get-Content $_.FullName -TotalCount 1
  if ($first -notmatch 'python') { return [pscustomobject]@{ Agent = $agent; Ok = $false; Why = 'not a Python collector' } }
  $record = & $using:python $_.FullName @using:flags 2>$null
  $text = ($record -join "`n").Trim()
  try { $null = $text | ConvertFrom-Json -ErrorAction Stop } catch { return [pscustomobject]@{ Agent = $agent; Ok = $false; Why = "exit $LASTEXITCODE" } }
  if (-not $text) { return [pscustomobject]@{ Agent = $agent; Ok = $false; Why = 'empty' } }
  $tmp = Join-Path $using:usageDir ".$agent.$PID.tmp"
  [IO.File]::WriteAllText($tmp, $text + "`n", [Text.UTF8Encoding]::new($false))
  # File.Move with overwrite is MoveFileEx(REPLACE_EXISTING): the record is replaced in one
  # step. Move-Item -Force deletes it first, and the panel blanks the agent in between.
  # A reader holding the old record open (the panel, an antivirus scan) refuses the
  # replace for a moment: try again shortly rather than fail the agent.
  $dest = Join-Path $using:usageDir "$agent.json"
  for ($try = 1; ; $try++) {
    try { [IO.File]::Move($tmp, $dest, $true); break }
    catch [UnauthorizedAccessException], [IO.IOException] {
      if ($try -ge 20) { Remove-Item $tmp -ErrorAction SilentlyContinue; return [pscustomobject]@{ Agent = $agent; Ok = $false; Why = 'record busy' } }
      Start-Sleep -Milliseconds 50
    }
  }
  [pscustomobject]@{ Agent = $agent; Ok = $true; Why = '' }
}

$failed = @($jobs | Where-Object { -not $_.Ok })
foreach ($f in $failed) { [Console]::Error.WriteLine("omarchy-agent-usage-update: $($f.Agent) collector failed ($($f.Why))") }
if ($failed.Count) { exit 1 } else { exit 0 }
