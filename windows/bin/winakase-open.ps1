# Opens what a menu row points at, the way Windows opens it:
#   winakase-open ms-settings:display      a Settings page (any URI: ms-*, https:, shell:)
#   winakase-open devmgmt.msc | ncpa.cpl   a console or Control Panel applet
#   winakase-open config                   the shell's config folder in Explorer
#   winakase-open app <AppUserModelID>     a Store app by its id
#   winakase-open edit <picture>           a picture in Paint
$ErrorActionPreference = 'Stop'
$target = $args[0]
if (-not $target) { [Console]::Error.WriteLine('Usage: winakase-open <uri|file|config|app id>'); exit 2 }
switch ($target) {
  'config' {
    $home_ = if ($env:HOME) { $env:HOME } else { $env:USERPROFILE }
    $dir = Join-Path $home_ '.config/omarchy'
    Start-Process explorer.exe -ArgumentList "`"$([IO.Path]::GetFullPath($dir))`""
  }
  'edit' { Start-Process mspaint.exe -ArgumentList "`"$($args[1])`"" }
  'app' { Start-Process explorer.exe -ArgumentList "shell:AppsFolder\$($args[1])" }
  { $_ -like 'shell:*' } { Start-Process explorer.exe -ArgumentList $target }
  default { Start-Process $target }
}
