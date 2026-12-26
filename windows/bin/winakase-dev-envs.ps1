# Dot-sourced: Omarchy's development environments by what Windows has for them. Omarchy
# installs most through mise; here each is its maker's own package (windows/packages.txt).
$script:devEnvs = [ordered]@{
  ruby = @{ Title = 'Ruby on Rails'; Packages = 'ruby'; Then = @(, @('gem', 'install', 'rails', '--no-document')); Try = 'rails new myproject' }
  node = @{ Title = 'Node.js'; Packages = 'nodejs-lts' }
  bun = @{ Title = 'Bun'; Packages = 'bun' }
  deno = @{ Title = 'Deno'; Packages = 'deno' }
  go = @{ Title = 'Go'; Packages = 'go' }
  php = @{ Title = 'PHP'; Packages = 'php' }
  symfony = @{ Title = 'PHP and Symfony'; Packages = 'php', 'symfony-cli'; Own = @(, 'symfony-cli'); Try = 'symfony new --webapp myproject' }
  laravel = @{ Title = 'PHP and Laravel'; Packages = 'laravel'; Try = 'laravel new myproject' }
  clojure = @{ Title = 'Clojure'; Packages = 'jdk-openjdk', 'clojure'; Own = @(, 'clojure'); Try = 'clj' }
  python = @{ Title = 'Python'; Packages = 'python' }
  elixir = @{ Title = 'Elixir'; Packages = 'erlang', 'elixir'; Then = @(, @('mix', 'local.hex', '--force')) }
  phoenix = @{ Title = 'Phoenix Framework'; Packages = 'erlang', 'elixir'; Then = @('mix', 'local.hex', '--force'), @('mix', 'local.rebar', '--force'), @('mix', 'archive.install', 'hex', 'phx_new', '--force')
    Undo = @(, @('mix', 'archive.uninstall', 'phx_new', '--force')); Own = @(); Try = 'mix phx.new my_app' }
  rust = @{ Title = 'Rust'; Packages = 'rustup' }
  java = @{ Title = 'Java'; Packages = 'jdk-openjdk' }
  zig = @{ Title = 'Zig'; Packages = 'zig' }
  ocaml = @{ Title = 'OCaml'; Packages = 'opam'; Then = @('opam', 'init', '--yes'), @('opam', 'install', 'ocaml-lsp-server', 'odoc', 'ocamlformat', 'utop', '--yes') }
  dotnet = @{ Title = '.NET'; Packages = 'dotnet-sdk' }
  scala = @{ Title = 'Scala'; Packages = 'jdk-openjdk', 'scala-cli'; Own = @(, 'scala-cli') }
}
function Get-DevEnv($words, $command) {
  $env = $script:devEnvs[[string]$words[0]]
  if ($words.Count -eq 1 -and $env) { return $env }
  [Console]::Error.WriteLine("Usage: $command <$($script:devEnvs.Keys -join '|')>"); exit 1
}
# Programs installed a moment ago are on the account's PATH, not on this process's.
function Update-Path {
  $have = $env:Path -split ';'
  $new = foreach ($scope in 'Machine', 'User') { [Environment]::GetEnvironmentVariable('Path', $scope) -split ';' | Where-Object { $_ -and $_ -notin $have } }
  $env:Path = (@($have) + $new + (Join-Path $env:LOCALAPPDATA 'Microsoft\WinGet\Links') | Where-Object { $_ }) -join ';'
}
function Invoke-DevStep([string[]]$step) {
  if ($env:WINAKASE_DRY_RUN -eq '1') { $step -join ' '; return $true | Out-Null }
  if (-not (Get-Command $step[0] -ErrorAction SilentlyContinue)) { [Console]::Error.WriteLine("$($step[0]) isn't on PATH yet. Sign out and in, then run: $($step -join ' ')"); $script:stepFailed = $true; return }
  & $step[0] @($step | Select-Object -Skip 1)
  if ($LASTEXITCODE) { $script:stepFailed = $true }
}
