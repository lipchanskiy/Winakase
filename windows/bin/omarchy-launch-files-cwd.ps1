# omarchy:summary=Open the file manager
# Omarchy's bin/omarchy-launch-files-cwd on Windows: where the focused terminal is isn't
# known here, so Explorer in the user's home folder, as omarchy-launch-files.
& (Join-Path $PSScriptRoot 'omarchy-launch-files.ps1')
