# omarchy:summary=Show or set the default coding agent
# omarchy:args=[--select|--installed] [agent]
# Omarchy's bin/omarchy-default-agent on Windows: one agent id in the same file. An agent
# that isn't there is installed first, in a terminal, and starts when that is done.
. (Join-Path $PSScriptRoot 'winakase-agents.ps1')
$mode = 'set'
$rest = @($args)
if ($rest.Count -and $rest[0] -in '--install', '--installed', '--select') { $mode = $rest[0]; $rest = @($rest | Select-Object -Skip 1) }
if ($rest.Count -eq 0) {
  $current = Get-AgentDefault agent
  if ($current) { $current }
  exit 0
}
$agent = Resolve-Agent ([string]$rest[0])
if (-not $script:agentPackages.Contains($agent)) { [Console]::Error.WriteLine("Unsupported agent on Windows: $agent"); exit 1 }
$present = [bool](Find-Agent $agent)
if ($mode -eq '--installed') { exit $(if ($present) { 0 } else { 1 }) }
if (-not $present) {
  if ($mode -eq '--install') {
    & (Join-Path $PSScriptRoot 'omarchy-install-ai-cli.ps1') $agent
    if ($LASTEXITCODE) { exit $LASTEXITCODE }
  } elseif (-not $script:agentPackages[$agent]) {
    & (Join-Path $PSScriptRoot 'omarchy-install-ai-cli.ps1') $agent # says why not
    exit 1
  } else {
    & $script:winakase --run omarchy-launch-floating-terminal-with-presentation "omarchy-default-agent --install $agent && exec omarchy-agent --inline"
    exit $LASTEXITCODE
  }
}
Set-AgentDefault agent $agent
# Chosen for a console that waits for it, open and empty.
if ($mode -eq '--select' -and $script:winakase) { & $script:winakase --in-shell winakase-console-agent 2>$null | Out-Null }
exit 0
