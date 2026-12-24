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

. (Join-Path $PSScriptRoot 'winakase-agents.ps1')
if (-not $agent) { $agent = Get-AgentDefault agent }
if ($provider) { $agent = 'opencode' }
if (-not $agent) {
  if (-not $pick) { [Console]::Error.WriteLine('Choose default agent with: omarchy default agent <name>'); exit 1 }
  # Omarchy's agents panel: its star sets the default. It lists agents that are there; the
  # menu installs one too.
  if ($null -ne $prompt) { Set-Clipboard $prompt }
  if ($script:agentPackages.Keys | Where-Object { Find-Agent $_ } | Select-Object -First 1) { & $script:winakase --in-shell omarchy-shell omarchy.agents open | Out-Null }
  else { & $script:winakase --in-shell omarchy-shell shell summon omarchy.menu '{"menu":"setup.default.agent"}' | Out-Null }
  exit 0
}
$agent = Resolve-Agent $agent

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

# "Ask first": the agent as it is, without the words that let it work alone.
if ($env:WINAKASE_AGENT_ASK -or (Get-AgentDefault agent-permissions) -eq 'ask') {
  $alone = '--approve-for-me', '--allow-all', '--dangerously-skip-permissions', '--auto', '--yolo', '--trust', '--dangerously-allow-all', '--auto-approve'
  $words = foreach ($i in 0..($cmd.Count - 1)) {
    if ($cmd[$i] -eq '--') { $cmd[$i..($cmd.Count - 1)]; break } # the prompt's own words
    if ($cmd[$i] -in $alone -or $cmd[$i] -eq '--permission-mode' -or ($i -and $cmd[$i - 1] -eq '--permission-mode')) { continue }
    $cmd[$i]
  }
  $cmd = @($words)
}

$exe = Find-Agent $cmd[0]
if (-not $exe) {
  if ($checkOnly -or -not $script:agentPackages[$agent]) { [Console]::Error.WriteLine("$agent is not installed. Choose an installed agent with: omarchy default agent <name>"); exit 1 }
  if ($inline) {
    & (Join-Path $PSScriptRoot 'omarchy-install-ai-cli.ps1') $agent
    $exe = Find-Agent $cmd[0]
    if (-not $exe) { exit 1 }
  } else {
    # Installed in a terminal, where it then starts, with the same words.
    $again = ($args | ForEach-Object { "'" + ([string]$_ -replace "'", "'\''") + "'" }) -join ' '
    & $script:winakase --run omarchy-launch-floating-terminal-with-presentation "exec omarchy-agent --inline $again"
    exit $LASTEXITCODE
  }
}
if ($checkOnly) { exit 0 }

# The agent is the user's program, not the shell's: the user's own environment back.
. (Join-Path $PSScriptRoot 'winakase-user-env.ps1')

# Agents won't remember trust for the profile folder itself, so start in ~/Work when there is one.
$dir = if (Test-Path (Join-Path $env:USERPROFILE 'Work')) { Join-Path $env:USERPROFILE 'Work' } else { $env:USERPROFILE }
if ($env:WINAKASE_AGENT_DIR) { $dir = $env:WINAKASE_AGENT_DIR }

if ($inline) {
  Set-Location $dir
  & $exe.Source @($cmd | Select-Object -Skip 1)
  exit $LASTEXITCODE
}

$title = if ($script:agentTitles[$agent]) { $script:agentTitles[$agent] } else { $agent }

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
