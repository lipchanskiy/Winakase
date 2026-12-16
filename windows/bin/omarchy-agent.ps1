# omarchy:summary=Launch the default coding agent in a terminal
# omarchy:args=[--inline] [--pick] [--agent <id>] [--provider <id>] [--session <id>|--continue] [--prompt <text>]
# Windows counterpart of Omarchy's bin/omarchy-agent: the same agents, started the same
# way (each with its own "don't stop to ask" flag, as Omarchy launches them from the
# panel and keybinding), in a Windows Terminal window instead of omarchy-launch-tui.
$ErrorActionPreference = 'Stop'

$inline = $false; $pick = $false; $checkOnly = $false
$agent = ''; $provider = ''; $session = ''; $continueLast = $false; $prompt = $null
for ($i = 0; $i -lt $args.Count; $i++) {
  $a = [string]$args[$i]
  switch -Regex ($a) {
    '^--inline$' { $inline = $true; continue }
    '^--pick$' { $pick = $true; continue }
    '^--check$' { $checkOnly = $true; continue }
    '^--agent$' { $agent = $args[++$i]; continue }
    '^--provider$' { $provider = $args[++$i]; continue }
    '^--session$' { $session = $args[++$i]; continue }
    '^--continue$' { $continueLast = $true; continue }
    '^--prompt$' { $prompt = $args[++$i]; continue }
    '^--local-model$' { [Console]::Error.WriteLine('Local models are not supported on Windows yet.'); exit 1 }
    '^--(account-home|app-id)=' { continue }
    default { [Console]::Error.WriteLine("Unknown option: $a"); exit 2 }
  }
}
if ($session -and $continueLast) { [Console]::Error.WriteLine('Use either --session or --continue, not both.'); exit 2 }

function ConvertTo-NativePath([string]$p) { if ($p -match '^/[A-Za-z]:') { $p.Substring(1) } else { $p } }
$shellHome = if ($env:HOME) { ConvertTo-NativePath $env:HOME } else { $env:USERPROFILE }

# The default agent, as omarchy-default-agent reads it.
if (-not $agent) {
  $file = Join-Path $shellHome '.config/winakase/defaults/agent'
  if (Test-Path $file) { $agent = (Get-Content $file -TotalCount 1).Trim() }
}
if ($provider) { $agent = 'opencode' }
if (-not $agent) {
  # Omarchy opens the agents panel here to pick one; its star sets the default.
  [Console]::Error.WriteLine('Choose a default agent: star one in the agents panel.')
  exit 1
}

$resume = $false
$cmd = switch ($agent) {
  'claude' { $resume = $true; @('claude', '--permission-mode', 'auto') + $(if ($session) { '--resume', $session } elseif ($continueLast) { '--continue' }) + $(if ($prompt) { '--', $prompt }) }
  'codex' { $resume = $true; if ($session) { @('codex', '--approve-for-me', 'resume', $session) } elseif ($continueLast) { @('codex', '--approve-for-me', 'resume', '--last') } else { @('codex', '--approve-for-me') }; if ($prompt) { '--', $prompt } }
  'copilot' { @('copilot', '--allow-all') + $(if ($prompt) { '--interactive', $prompt }) }
  'agy' { $resume = $true; @('agy', '--dangerously-skip-permissions') + $(if ($session) { '--conversation', $session } elseif ($continueLast) { '--continue' }) + $(if ($prompt) { '--prompt-interactive', $prompt }) }
  'opencode' { $resume = $true; @('opencode', '--auto') + $(if ($session) { '--session', $session } elseif ($continueLast) { '--continue' }) + $(if ($prompt) { '--prompt', $prompt }) }
  'grok' { @('grok', '--permission-mode', 'bypassPermissions') + $(if ($prompt) { '--', $prompt }) }
  'cursor-agent' { @('cursor-agent', '--yolo', '--trust') + $(if ($prompt) { 'agent', '--', $prompt }) }
  'qwen' { @('qwen', '--yolo') + $(if ($prompt) { "--prompt-interactive=$prompt" }) }
  'kimi' { if ($prompt) { @('kimi', '--prompt', $prompt) } else { @('kimi', '--yolo') } }
  'devin' { @('devin', '--permission-mode', 'dangerous', '--respect-workspace-trust', 'false') + $(if ($prompt) { '--', $prompt }) }
  'amp' { @('amp', '--dangerously-allow-all') }
  'pi' { $resume = $true; @('pi') + $(if ($session) { '--session', $session } elseif ($continueLast) { '--continue' }) + $(if ($prompt) { $prompt }) }
  'omp' { @('omp', '--auto-approve') + $(if ($prompt) { '--', $prompt }) }
  default { [Console]::Error.WriteLine("Unsupported default agent: $agent"); exit 1 }
}
$cmd = @($cmd | Where-Object { $null -ne $_ })
if (($session -or $continueLast) -and -not $resume) { [Console]::Error.WriteLine("$agent does not support --session or --continue."); exit 2 }

$exe = Get-Command $cmd[0] -CommandType Application, ExternalScript -ErrorAction SilentlyContinue | Select-Object -First 1
if (-not $exe) { [Console]::Error.WriteLine("$agent is not installed. Choose an installed agent in the agents panel."); exit 1 }
if ($checkOnly) { exit 0 }

# The agent is the user's program, not the shell's: give it the user's own environment
# back (their HOME, if any; no sandbox or Omarchy plumbing), or git and the CLIs would
# look for their config in the shell's sandbox.
if ($env:WINAKASE_USER_HOME) { $env:HOME = $env:WINAKASE_USER_HOME } else { Remove-Item Env:HOME -ErrorAction SilentlyContinue }
foreach ($name in 'WINAKASE_USER_HOME', 'XDG_RUNTIME_DIR', 'XDG_STATE_HOME', 'XDG_CONFIG_HOME', 'XDG_CACHE_HOME', 'XDG_DATA_HOME',
  'OMARCHY_PATH', 'OMARCHY_SESSION_ID', 'OMARCHY_STARTUP_NO_INTRO', 'QT_QUICK_CONTROLS_STYLE', 'WINAKASE_WM_FILTER', 'WINAKASE_SELFTEST') {
  Remove-Item "Env:$name" -ErrorAction SilentlyContinue
}

# Agents won't remember trust for the profile folder itself, so start in ~/Work when there is one.
$dir = if (Test-Path (Join-Path $env:USERPROFILE 'Work')) { Join-Path $env:USERPROFILE 'Work' } else { $env:USERPROFILE }

if ($inline) {
  Set-Location $dir
  & $exe.Source @($cmd | Select-Object -Skip 1)
  exit $LASTEXITCODE
}

$titles = @{ claude = 'Claude Code'; codex = 'Codex'; copilot = 'GitHub Copilot'; agy = '◆ Antigravity'; opencode = 'OpenCode' }
$title = if ($titles[$agent]) { $titles[$agent] } else { $agent }

$wt = Get-Command wt.exe -ErrorAction SilentlyContinue
if ($env:WINAKASE_AGENT_DRYRUN) {
  # Testing aid: say what would open instead of opening it.
  "dir=$dir title=$title"; "command=" + ($cmd -join ' | ')
  exit 0
}
$spec = Join-Path ([IO.Path]::GetTempPath()) ("winakase-agent-" + [guid]::NewGuid() + ".json")
[IO.File]::WriteAllText($spec, (@{ dir = $dir; argv = @($exe.Source) + @($cmd | Select-Object -Skip 1) } | ConvertTo-Json -Compress), [Text.UTF8Encoding]::new($false))
$runner = Join-Path $PSScriptRoot 'winakase-run-in-terminal.ps1'
$pwsh = (Get-Command pwsh.exe -ErrorAction SilentlyContinue).Source
if (-not $pwsh) { $pwsh = (Get-Command powershell.exe).Source }
$inner = @($pwsh, '-NoLogo', '-NoProfile', '-ExecutionPolicy', 'Bypass', '-File', $runner, $spec)
if ($wt) {
  # Only paths here, none with ';' or quotes; the agent's own arguments are in $spec.
  $wtArgs = @('-w', 'new', 'new-tab', '--title', "`"$title`"", '--suppressApplicationTitle', '-d', "`"$dir`"", '--') + ($inner | ForEach-Object { "`"$_`"" })
  Start-Process -FilePath $wt.Source -ArgumentList $wtArgs
} else {
  Start-Process -FilePath $pwsh -ArgumentList ($inner | Select-Object -Skip 1 | ForEach-Object { "`"$_`"" }) -WorkingDirectory $dir
}
