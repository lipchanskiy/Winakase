# Windows' own window to pick a file or a folder, for omarchy-file-select.
$title = 'Select file'; $multiple = $false; $directory = $false; $extensions = ''
for ($i = 0; $i -lt $args.Count; $i++) {
  switch -Regex ([string]$args[$i]) {
    '^--title$' { $title = [string]$args[++$i]; continue }
    '^--multiple$' { $multiple = $true; continue }
    '^--directory$' { $directory = $true; continue }
    '^--extensions$' { $extensions = [string]$args[++$i]; continue }
    default { [Console]::Error.WriteLine("omarchy-file-select: unknown option $_"); exit 2 }
  }
}
Add-Type -AssemblyName System.Windows.Forms
if ($directory) {
  $dialog = [Windows.Forms.FolderBrowserDialog]::new()
  $dialog.Description = $title
  if ($dialog.PSObject.Properties['UseDescriptionForTitle']) { $dialog.UseDescriptionForTitle = $true }
} else {
  $dialog = [Windows.Forms.OpenFileDialog]::new()
  $dialog.Title = $title; $dialog.Multiselect = $multiple
  $masks = @($extensions -split '[,\s]+' | Where-Object { $_ } | ForEach-Object { '*.' + $_.TrimStart('*', '.') }) -join ';'
  if ($masks) { $dialog.Filter = "$masks|$masks" }
}
if ($env:WINAKASE_DRY_RUN) { "$title|$multiple|$directory|$($dialog.Filter)"; exit 0 }
# Above the other windows: the one who asked has none of its own.
$owner = [Windows.Forms.Form]@{ TopMost = $true; ShowInTaskbar = $false; Opacity = 0; StartPosition = 'CenterScreen' }
$owner.Show(); $owner.Activate()
$answer = $dialog.ShowDialog($owner); $owner.Dispose()
if ($answer -ne 'OK') { exit 1 }
[Console]::OutputEncoding = [Text.UTF8Encoding]::new($false)
if ($directory) { $dialog.SelectedPath } else { $dialog.FileNames }
