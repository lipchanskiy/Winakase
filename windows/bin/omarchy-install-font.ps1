# omarchy:summary=Install a font and use it in the shell and Windows Terminal
# omarchy:args=<display-name> <package> <family>
# Omarchy's bin/omarchy-install-font on Windows. winget has one of these fonts; the others
# come from where Omarchy's packages take them, their makers' releases on GitHub, and go to
# the user's own fonts: no administrator is asked.
$name, $package, $family = $args
if ($args.Count -ne 3) { [Console]::Error.WriteLine('Usage: omarchy-install-font <display-name> <package> <family>'); exit 1 }
$ErrorActionPreference = 'Stop'
$sources = @{
  'ttf-cascadia-mono-nerd' = 'ryanoasis/nerd-fonts', 'CascadiaMono.zip'
  'ttf-meslo-nerd' = 'ryanoasis/nerd-fonts', 'Meslo.zip'
  'ttf-firacode-nerd' = 'ryanoasis/nerd-fonts', 'FiraCode.zip'
  'ttf-victor-mono-nerd' = 'ryanoasis/nerd-fonts', 'VictorMono.zip'
  'ttf-bitstream-vera-mono-nerd' = 'ryanoasis/nerd-fonts', 'BitstreamVeraSansMono.zip'
  'ttf-iosevka-nerd' = 'ryanoasis/nerd-fonts', 'Iosevka.zip'
  'ttf-jetbrains-mono-nerd' = 'ryanoasis/nerd-fonts', 'JetBrainsMono.zip'
  'maplemono-nf-cn-basic' = 'subframe7536/maple-font', 'MapleMono-NF-CN.zip'
}
if (-not $sources.ContainsKey($package)) { [Console]::Error.WriteLine("Winakase knows no Windows source for $package."); exit 1 }
$winakase = Join-Path (Split-Path $(if ($env:WINAKASE_EXE) { $env:WINAKASE_EXE } else { $env:WINAKASE_CLI })) 'winakase.exe'
if ($winakase -match '^/([a-z])/') { $winakase = $winakase -replace '^/([a-z])/', '$1:/' }

# Already here, or in the shell: only choose it.
& $winakase --in-shell omarchy-font-set $family 2>$null
if (-not $LASTEXITCODE) { "$name is already installed. It is the shell's font now."; exit 0 }

$repo, $file = $sources[$package]
$work = Join-Path ([IO.Path]::GetTempPath()) "winakase-font-$PID"
New-Item -ItemType Directory $work | Out-Null
try {
  if ($env:WINAKASE_FONT_ZIP) { Copy-Item $env:WINAKASE_FONT_ZIP "$work\font.zip" } # for tests, without the network
  else {
    "Downloading $name from github.com/$repo..."
    $ProgressPreference = 'SilentlyContinue'
    Invoke-WebRequest "https://github.com/$repo/releases/latest/download/$file" -OutFile "$work\font.zip" -UseBasicParsing
  }
  Expand-Archive "$work\font.zip" "$work\font"
  Add-Type -AssemblyName PresentationCore
  Add-Type -Namespace Winakase -Name Fonts -MemberDefinition @'
[DllImport("gdi32.dll", CharSet = CharSet.Unicode)] public static extern int AddFontResourceW(string file);
[DllImport("user32.dll", CharSet = CharSet.Unicode)] public static extern IntPtr SendMessageTimeoutW(IntPtr window, uint message, IntPtr w, IntPtr l, uint flags, uint timeout, out IntPtr result);
'@
  $folder = Join-Path $env:LOCALAPPDATA 'Microsoft\Windows\Fonts'
  $key = 'HKCU:\Software\Microsoft\Windows NT\CurrentVersion\Fonts'
  New-Item -ItemType Directory -Force $folder | Out-Null
  if (-not (Test-Path $key)) { New-Item -Force $key | Out-Null }
  $count = 0
  foreach ($font in Get-ChildItem "$work\font" -Recurse -Include *.ttf, *.otf) {
    $target = Join-Path $folder $font.Name
    if (-not (Test-Path $target)) { Copy-Item $font.FullName $target }
    New-ItemProperty $key -Name "$($font.BaseName) (TrueType)" -Value $target -PropertyType String -Force | Out-Null
    if ([Winakase.Fonts]::AddFontResourceW($target)) { $count++ }
  }
  $r = [IntPtr]::Zero
  [Winakase.Fonts]::SendMessageTimeoutW([IntPtr]0xffff, 0x1D, [IntPtr]::Zero, [IntPtr]::Zero, 2, 1000, [ref]$r) | Out-Null # WM_FONTCHANGE
  "Installed $count font files for you."
} catch {
  [Console]::Error.WriteLine("Could not install ${name}: $($_.Exception.Message)"); exit 1
} finally { Remove-Item -Recurse -Force $work -ErrorAction SilentlyContinue }
Start-Sleep 2
& $winakase --in-shell omarchy-font-set $family
if ($LASTEXITCODE) { [Console]::Error.WriteLine("$name is installed. Choose it in the menu, Appearance > Font, after Winakase starts again."); exit 1 }
"It is the shell's font now."
