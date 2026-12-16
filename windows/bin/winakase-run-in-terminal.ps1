# Runs one command, given as a JSON file {"dir": ..., "argv": [...]}, in the terminal this
# script was started in, then deletes the file. Terminals re-parse their command line
# (Windows Terminal splits at ';' and strips quotes), so argv travels as JSON instead.
param([Parameter(Mandatory)][string]$Spec)
$ErrorActionPreference = 'Stop'
$job = Get-Content -Raw -Encoding utf8 $Spec | ConvertFrom-Json
Remove-Item $Spec -ErrorAction SilentlyContinue
Set-Location $job.dir
$argv = @($job.argv)
$PSNativeCommandArgumentPassing = 'Windows'
& $argv[0] @($argv | Select-Object -Skip 1)
