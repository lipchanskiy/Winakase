# omarchy:summary=Open the editor
# omarchy:args=[file]
# Omarchy's bin/omarchy-launch-editor on Windows: $EDITOR when it names a program here
# (a terminal editor opens in a terminal), else VS Code, else Notepad.
. (Join-Path $PSScriptRoot 'winakase-user-env.ps1')
$guiEditors = 'code', 'code-insiders', 'cursor', 'zed', 'subl', 'notepad', 'notepad++'
$editor = $null
if ($env:EDITOR) { $editor = Get-Command ($env:EDITOR -split '\s+')[0] -ErrorAction SilentlyContinue | Select-Object -First 1 }
if (-not $editor) {
  foreach ($candidate in 'code', 'notepad') {
    $editor = Get-Command $candidate -ErrorAction SilentlyContinue | Select-Object -First 1
    if ($editor) { break }
  }
}
$name = [IO.Path]::GetFileNameWithoutExtension($editor.Source).ToLowerInvariant()
$quoted = @($args | ForEach-Object { "`"$_`"" })
if ($guiEditors -contains $name) {
  if ($quoted) { Start-Process -FilePath $editor.Source -ArgumentList $quoted } else { Start-Process -FilePath $editor.Source }
  exit 0
}
$wt = Get-Command wt.exe -ErrorAction SilentlyContinue
if ($wt) {
  Start-Process -FilePath $wt.Source -ArgumentList (@('-w', 'new', '-d', "`"$env:USERPROFILE`"", '--', "`"$($editor.Source)`"") + $quoted)
} else {
  Start-Process -FilePath $editor.Source -ArgumentList $quoted -WorkingDirectory $env:USERPROFILE
}
