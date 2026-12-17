# omarchy:summary=Launch the default editor selected via Omarchy defaults.
# omarchy:args=[file]
# Omarchy's bin/omarchy-launch-editor on Windows: the editor chosen with
# omarchy-default-editor (Setup > Defaults > Editor), Notepad for Plain and when the
# chosen one isn't installed. A terminal editor opens in a terminal.
. (Join-Path $PSScriptRoot 'winakase-defaults.ps1')
$editor = Get-OmarchyDefault editor
if ($editor -eq 'sublime_text') { $editor = 'subl' }
if (-not $editor) { $editor = 'plain' }
$exe = if ($script:editorExe.Contains($editor)) { Find-Program $script:editorExe[$editor] }
if (-not $exe) { $exe = Find-Program 'notepad'; $editor = 'plain' }
. (Join-Path $PSScriptRoot 'winakase-user-env.ps1')
$quoted = @($args | ForEach-Object { "`"$_`"" })
$wt = Get-Command wt.exe -ErrorAction SilentlyContinue
if ($script:terminalEditors -contains $script:editorExe[$editor] -and $wt) {
  Start-Process -FilePath $wt.Source -ArgumentList (@('-w', 'new', '-d', "`"$env:USERPROFILE`"", '--', "`"$exe`"") + $quoted)
} elseif ($quoted) {
  Start-Process -FilePath $exe -ArgumentList $quoted
} else {
  Start-Process -FilePath $exe
}
