# Dot-sourced by omarchy-agent, omarchy-default-agent and omarchy-install-ai-cli: the coding
# agents Winakase starts, what installs them (windows/packages.txt), and where the choice is
# kept: $HOME/.config/omarchy/defaults, the shell's HOME, as in Omarchy.
function ConvertTo-NativePath([string]$p) { if ($p -match '^/([A-Za-z])/(.*)') { $Matches[1] + ':/' + $Matches[2] } elseif ($p -match '^/[A-Za-z]:') { $p.Substring(1) } else { $p } }
$script:agentDefaults = Join-Path $(if ($env:HOME) { ConvertTo-NativePath $env:HOME } else { $env:USERPROFILE }) '.config/winakase/defaults'
$script:winakase = ConvertTo-NativePath $(if ($env:WINAKASE_EXE) { $env:WINAKASE_EXE } else { $env:WINAKASE_CLI })

$script:agentAliases = @{
  'claude-code' = 'claude'; 'open-code' = 'opencode'; 'oh-my-pi' = 'omp'; 'antigravity' = 'agy'; 'antigravity-cli' = 'agy'
  'gemini' = 'agy'; 'gemini-cli' = 'agy'; 'github-copilot' = 'copilot'; 'cursor' = 'cursor-agent'; 'kimi-code' = 'kimi'
  'qwen-code' = 'qwen'; 'devin-cli' = 'devin'; 'ampcode' = 'amp'
}
# '' : no package for Windows that Winakase knows; one already installed still works.
$script:agentPackages = [ordered]@{
  claude = 'claude-code'; codex = 'openai-codex'; copilot = 'github-copilot-cli'; opencode = 'opencode'; grok = 'grok-cli'
  devin = 'devin-cli'; kimi = 'kimi-code'; agy = 'antigravity-cli'; 'cursor-agent' = 'cursor-cli'; qwen = 'qwen-code'; amp = 'amp-cli'; pi = 'pi-coding-agent'; omp = 'oh-my-pi'
  crush = 'crush-bin'; kilo = 'kilocode-cli'; mcode = 'minimax-code'; dsh = 'deepseek-dsh'; freebuff = 'freebuff'; muse = 'muse-code'; ori = 'openrouter-ori'
}
$script:agentTitles = @{ claude = 'Claude Code'; codex = 'Codex'; copilot = 'GitHub Copilot'; agy = 'Antigravity'; opencode = 'OpenCode'
  grok = 'Grok'; devin = 'Devin'; kimi = 'Kimi'; 'cursor-agent' = 'Cursor CLI'; qwen = 'Qwen Code'; amp = 'Amp'; pi = 'Pi'; omp = 'Oh My Pi'; crush = 'Crush'; kilo = 'Kilo Code'
  mcode = 'MiniMax Code'; dsh = 'DeepSeek Harness'; freebuff = 'Freebuff'; muse = 'Muse Code'; ori = 'Ori' }

function Resolve-Agent([string]$name) { if ($script:agentAliases[$name]) { $script:agentAliases[$name] } else { $name } }

function Get-AgentDefault([string]$kind) {
  $file = Join-Path $script:agentDefaults $kind
  if (Test-Path $file) { ((Get-Content $file -TotalCount 1) -as [string]).Trim() } else { '' }
}

function Set-AgentDefault([string]$kind, [string]$value) {
  New-Item -ItemType Directory -Force $script:agentDefaults | Out-Null
  [IO.File]::WriteAllText((Join-Path $script:agentDefaults $kind), "$value`n", [Text.UTF8Encoding]::new($false))
}

# The agent's program. One installed a moment ago is on the PATH of the user's account, not
# yet on the one the shell started with.
function Find-Agent([string]$agent) {
  $find = { Get-Command $agent -CommandType Application, ExternalScript -ErrorAction SilentlyContinue | Select-Object -First 1 }
  $found = & $find
  if (-not $found) {
    $have = $env:Path -split ';'
    $new = foreach ($scope in 'User', 'Machine') { [Environment]::GetEnvironmentVariable('Path', $scope) -split ';' | Where-Object { $_ -and $_ -notin $have } }
    $new = @($new) + (Join-Path $env:LOCALAPPDATA 'Microsoft\WinGet\Links') + (Join-Path $env:USERPROFILE '.local\bin') + (Join-Path $env:APPDATA 'npm')
    $env:Path = (@($env:Path) + $new) -join ';'
    $found = & $find
  }
  $found
}

# Asks which agent to start from now on, those that are here first. Nothing when it is left.
function Select-Agent {
  $here = @(); $others = @(); $byLabel = @{}
  foreach ($id in $script:agentPackages.Keys) {
    $title = if ($script:agentTitles[$id]) { $script:agentTitles[$id] } else { $id }
    if (Find-Agent $id) { $here += $title } else { $title += '  (will be installed)'; $others += $title }
    $byLabel[$title] = $id
  }
  $labels = $here + $others
  $header = 'Which agent should start here? Setup > Defaults > Agent changes it later.'
  $gum = Get-Command gum -CommandType Application -ErrorAction SilentlyContinue | Select-Object -First 1
  if ($gum) {
    $said = & $gum.Source choose --height 14 --header $header @labels
  } else {
    Write-Host $header
    for ($i = 0; $i -lt $labels.Count; $i++) { Write-Host ('{0,3}  {1}' -f ($i + 1), $labels[$i]) }
    $n = 0
    if ([int]::TryParse((Read-Host 'Number'), [ref]$n) -and $n -ge 1 -and $n -le $labels.Count) { $said = $labels[$n - 1] }
  }
  if ($said) { $byLabel[([string]$said).TrimEnd()] }
}
