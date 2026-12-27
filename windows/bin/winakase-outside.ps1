# Dot-sourced by what replaces, removes or restarts the installed package: Windows ends the
# package's own programs for that, or waits for them, so a process outside it does the work.

# Runs a line of PowerShell in a process that isn't Winakase's. False when Windows refused.
function Start-Outside([string]$line) {
  $code = [Convert]::ToBase64String([Text.Encoding]::Unicode.GetBytes($line))
  $command = "powershell.exe -NoProfile -ExecutionPolicy Bypass -WindowStyle Hidden -EncodedCommand $code"
  try { (Invoke-CimMethod -ClassName Win32_Process -MethodName Create -Arguments @{ CommandLine = $command }).ReturnValue -eq 0 }
  catch { [Console]::Error.WriteLine($_.Exception.Message); $false }
}

# For such a line: waits until the package's programs are gone, those in open terminals
# aside ($open has them), 20 seconds at most.
function Get-WaitLine([string]$installLocation) {
  @"
`$in = '$($installLocation -replace "'", "''")\*'
for (`$i = 0; `$i -lt 40; `$i++) {
  `$all = @(Get-CimInstance Win32_Process -Filter "Name like 'winakase%'" | Where-Object ExecutablePath -like `$in)
  `$open = @(`$all | Where-Object { `$_.Name -eq 'winakase.exe' -and `$_.CommandLine -match ' --terminal ' })
  if (`$all.Count -eq `$open.Count) { break }
  Start-Sleep -Milliseconds 500
}

"@
}
