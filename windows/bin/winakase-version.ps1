# Dot-sourced: the number Windows knows a version of Winakase by. A package has numbers only,
# and goes over an older one only, so a test version, 0.9.0-dev2, sits just under its release:
#   0.9.0 -> 0.9.0.0    0.9.0-dev2 -> 0.8.9002.0    0.9.1-dev2 -> 0.9.0.2    1.0.0-dev2 -> 0.9999.2.0
function Get-PackageVersion([string]$text) {
  if ($text -notmatch '^v?(\d+)\.(\d+)(?:\.(\d+))?(?:-dev(\d+))?$') { return $null }
  $major = [int]$Matches[1]; $minor = [int]$Matches[2]; $patch = [int]$Matches[3]
  if (-not $Matches[4]) { return [version]::new($major, $minor, $patch, 0) }
  $n = [int]$Matches[4]
  if ($patch) { [version]::new($major, $minor, $patch - 1, $n) }
  elseif ($minor) { [version]::new($major, $minor - 1, 9000 + $n, 0) }
  elseif ($major) { [version]::new($major - 1, 9999, $n, 0) }
}
