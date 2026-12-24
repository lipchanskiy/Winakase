# How much the default agent does without asking: "auto", as Omarchy starts it, or "ask", as
# the agent itself does when it is started with nothing more said.
. (Join-Path $PSScriptRoot 'winakase-agents.ps1')
if (-not $args.Count) { if ((Get-AgentDefault agent-permissions) -eq 'ask') { 'ask' } else { 'auto' }; exit 0 }
if ($args[0] -notin 'ask', 'auto') { [Console]::Error.WriteLine('Usage: winakase-agent-permissions [ask|auto]'); exit 1 }
Set-AgentDefault agent-permissions $args[0]
