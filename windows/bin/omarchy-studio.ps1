# omarchy:summary=Start the default agent on making something for this desktop
# omarchy:args=[--agent <id> | --provider <id>] [--new] <theme|plugin|app|game>
# Omarchy's studios are a page of their own beside the chat; here the agent is asked in a
# terminal, with Winakase's own skills.
$rest = @($args | Where-Object { $_ -ne '--new' })
& (Join-Path $PSScriptRoot 'omarchy-agent-make.ps1') @rest
exit $LASTEXITCODE
