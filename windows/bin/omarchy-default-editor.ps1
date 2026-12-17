# omarchy:summary=Set the default editor used by omarchy-launch-editor
# omarchy:args=[plain|code|cursor|zed|sublime_text|helix|vim|emacs|nvim]
# Omarchy's bin/omarchy-default-editor on Windows, in the same file. Plain, Omarchy's own
# editor, is Notepad here.
. (Join-Path $PSScriptRoot 'winakase-defaults.ps1')
$choice = $args | Select-Object -First 1
if (-not $choice) {
  $current = Get-OmarchyDefault editor
  if ($current -eq 'sublime_text') { $current = 'subl' }
  if ($current) { $current } else { 'plain' }
  exit 0
}
$editor = switch ($choice) { 'zed' { 'zeditor' } 'sublime_text' { 'subl' } default { $choice } }
if (-not $script:editorExe.Contains($editor)) {
  [Console]::Error.WriteLine('Usage: omarchy-default-editor <plain|code|cursor|zed|sublime_text|helix|vim|emacs|nvim>')
  exit 1
}
if (-not (Find-Program $script:editorExe[$editor])) { [Console]::Error.WriteLine("$choice is not installed."); exit 1 }
Set-OmarchyDefault editor $editor
