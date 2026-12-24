# omarchy:summary=Start the default agent on making something for this desktop
# omarchy:args=[--agent <id> | --provider <id>] <theme|plugin|app|game>
# Omarchy's bin/omarchy-agent-make on Windows: the same requests, with Winakase's own skills.
$rest = @($args); $target = @()
if ($rest.Count -gt 1 -and $rest[0] -in '--agent', '--provider', '--local-model') { $target = $rest[0..1]; $rest = @($rest | Select-Object -Skip 2) }
$prompt = switch ([string]$rest[0]) {
  'theme' { "Make me a new theme for Winakase. Ask me what look or inspiration I have in mind, then build it following the winakase-make-theme skill and switch to it." }
  'plugin' { "Make me a new Winakase shell plugin. Ask me what I'd like it to do, then build it following the winakase-make-plugin skill and enable it." }
  'app' { "Make me a new app for my Winakase desktop. Ask me what it should do, then build it following the winakase-make-app skill, so it shows up in the app launcher." }
  'game' { "Make me a new game for my Winakase desktop. Ask me what kind of game I'd like, then build it following the winakase-make-app skill, so it shows up in the app launcher." }
}
if (-not $prompt) { [Console]::Error.WriteLine('Usage: omarchy-agent-make [--agent <id> | --provider <id>] <theme|plugin|app|game>'); exit 1 }
& (Join-Path $PSScriptRoot 'omarchy-agent.ps1') @target --pick --prompt $prompt
exit $LASTEXITCODE
