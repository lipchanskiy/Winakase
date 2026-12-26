# omarchy:summary=Remove a development environment
# omarchy:name=dev-env
# omarchy:args=<ruby|node|bun|deno|go|laravel|php|symfony|python|elixir|phoenix|rust|java|zig|ocaml|dotnet|clojure|scala>
# Your projects stay. What another environment also stands on (PHP under Symfony, Java under
# Scala, Elixir under Phoenix) stays, too.
. (Join-Path $PSScriptRoot 'winakase-dev-envs.ps1')
$dev = Get-DevEnv $args 'omarchy-remove-dev-env'
"Removing $($dev.Title)...`n"
foreach ($step in @($dev.Undo | Where-Object { $_ })) { Invoke-DevStep $step; if ($script:stepFailed) { exit 1 } }
$packages = @(if ($dev.ContainsKey('Own')) { $dev.Own } else { $dev.Packages })
if ($packages.Count) { & (Join-Path $PSScriptRoot 'omarchy-pkg-drop.ps1') @packages; exit $LASTEXITCODE }
exit 0
