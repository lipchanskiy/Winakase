# omarchy:summary=Install a coding agent's command line
# omarchy:args=[--check|--package] <agent>
# Omarchy's bin/omarchy-install-ai-cli on Windows, for the agents that have a package here.
. (Join-Path $PSScriptRoot 'winakase-agents.ps1')
$rest = @($args); $mode = 'install'
if ($rest.Count -and $rest[0] -in '--check', '--package') { $mode = $rest[0]; $rest = @($rest | Select-Object -Skip 1) }
$agent = Resolve-Agent ([string]$rest[0])
if ($rest.Count -ne 1 -or -not $script:agentPackages.Contains($agent)) {
  [Console]::Error.WriteLine("Usage: omarchy-install-ai-cli [--check|--package] <$($script:agentPackages.Keys -join '|')>"); exit 1
}
$package = $script:agentPackages[$agent]
if ($mode -eq '--package') { if ($package) { $package; exit 0 } else { exit 1 } }
if ($found = Find-Agent $agent) {
  if ($mode -eq 'install') { "$agent is already installed at $($found.Source)" }
  exit 0
}
if ($mode -eq '--check') { exit 1 }
if (-not $package) { [Console]::Error.WriteLine("$($script:agentTitles[$agent]) has no Windows package that Winakase knows. Install it the way its maker says, then choose it again."); exit 1 }
& (Join-Path $PSScriptRoot 'omarchy-pkg-add.ps1') $package
if ($LASTEXITCODE) { exit $LASTEXITCODE }
if ($env:WINAKASE_DRY_RUN -eq '1' -or (Find-Agent $agent)) { exit 0 }
[Console]::Error.WriteLine("$package is installed, but there is no $agent on PATH yet. Sign out and in, then try again."); exit 1
