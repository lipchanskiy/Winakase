# omarchy:summary=Install a supported development environment
# omarchy:name=dev-env
# omarchy:args=<ruby|node|bun|deno|go|laravel|php|symfony|python|elixir|phoenix|rust|java|zig|ocaml|dotnet|clojure|scala>
# omarchy:examples=omarchy install dev-env ruby | omarchy install dev-env node
. (Join-Path $PSScriptRoot 'winakase-dev-envs.ps1')
$dev = Get-DevEnv $args 'omarchy-install-dev-env'
"Installing $($dev.Title)...`n"
$packages = @($dev.Packages)
& (Join-Path $PSScriptRoot 'omarchy-pkg-add.ps1') @packages
if ($LASTEXITCODE) { exit $LASTEXITCODE }
Update-Path
foreach ($step in @($dev.Then | Where-Object { $_ })) { Invoke-DevStep $step; if ($script:stepFailed) { exit 1 } }
if ($dev.Try) { "`nIn a new terminal you can now run: $($dev.Try)" }
exit 0
