# omarchy:summary=Show or set the default coding agent
# omarchy:args=[--select|--installed] [agent]
# Windows counterpart of Omarchy's bin/omarchy-default-agent: the default lives in
# $HOME/.config/winakase/defaults/agent (the shell's HOME; .config/omarchy links to it), one agent id per line.
# Installing a missing CLI is not done here; an agent must already be on PATH.
$mode = 'set'
$rest = @($args)
if ($rest.Count -and $rest[0] -in '--install', '--installed', '--select') {
  $mode = @{ '--install' = 'set'; '--installed' = 'check'; '--select' = 'set' }[$rest[0]]
  $rest = @($rest | Select-Object -Skip 1)
}

function ConvertTo-NativePath([string]$p) { if ($p -match '^/[A-Za-z]:') { $p.Substring(1) } else { $p } }
$shellHome = if ($env:HOME) { ConvertTo-NativePath $env:HOME } else { $env:USERPROFILE }
$file = Join-Path $shellHome '.config/winakase/defaults/agent'

if ($rest.Count -eq 0) {
  if (Test-Path $file) { (Get-Content $file -TotalCount 1).Trim() }
  exit 0
}

$aliases = @{
  'claude-code' = 'claude'; 'open-code' = 'opencode'; 'oh-my-pi' = 'omp'; 'antigravity' = 'agy'; 'antigravity-cli' = 'agy'
  'gemini' = 'agy'; 'gemini-cli' = 'agy'; 'github-copilot' = 'copilot'; 'cursor' = 'cursor-agent'; 'kimi-code' = 'kimi'
  'qwen-code' = 'qwen'; 'devin-cli' = 'devin'; 'ampcode' = 'amp'
}
$agent = [string]$rest[0]
if ($aliases[$agent]) { $agent = $aliases[$agent] }
$known = 'claude', 'codex', 'copilot', 'agy', 'opencode', 'grok', 'cursor-agent', 'qwen', 'kimi', 'devin', 'amp', 'pi', 'omp'
if ($agent -notin $known) { [Console]::Error.WriteLine("Unsupported agent on Windows: $agent"); exit 1 }

$present = [bool](Get-Command $agent -CommandType Application, ExternalScript -ErrorAction SilentlyContinue)
if ($mode -eq 'check') { if ($present) { exit 0 } else { exit 1 } }
if (-not $present) { [Console]::Error.WriteLine("$agent is not installed"); exit 1 }

New-Item -ItemType Directory -Force (Split-Path $file) | Out-Null
[IO.File]::WriteAllText($file, "$agent`n", [Text.UTF8Encoding]::new($false))
