# omarchy:summary=Remove a coding agent's command line
# omarchy:args=<agent>
# Omarchy's bin/omarchy-remove-ai-cli on Windows. The agent's own folders (sign-in, history,
# settings) stay, so installing it again goes on where it was.
. (Join-Path $PSScriptRoot 'winakase-agents.ps1')
$agent = Resolve-Agent ([string]$args[0])
$package = $script:agentPackages[$agent]
if ($args.Count -ne 1 -or -not $package) { [Console]::Error.WriteLine("Usage: omarchy-remove-ai-cli <$(@($script:agentPackages.Keys | Where-Object { $script:agentPackages[$_] }) -join '|')>"); exit 1 }
"Removing $($script:agentTitles[$agent])..."
& (Join-Path $PSScriptRoot 'omarchy-pkg-drop.ps1') $package
if ($LASTEXITCODE) { exit $LASTEXITCODE }
# The key for the agent would have nothing to open: it asks for another one.
if ($env:WINAKASE_DRY_RUN -ne '1' -and (Get-AgentDefault 'agent') -eq $agent) { Remove-Item (Join-Path $script:agentDefaults 'agent') -ErrorAction SilentlyContinue }
exit 0
