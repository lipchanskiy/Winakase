param([string]$title, [int]$minw = 0, [int]$minh = 200, [int]$selfmax = 0, [int]$selfmove = 0)
Add-Type -AssemblyName System.Windows.Forms
$f = New-Object System.Windows.Forms.Form
$f.Text = $title; $f.Width = 600; $f.Height = 400; $f.StartPosition = 'Manual'; $f.Left = 300; $f.Top = 300
if ($minw) { $f.MinimumSize = New-Object System.Drawing.Size($minw, $minh) }
$t = New-Object System.Windows.Forms.Timer; $t.Interval = 1000; $script:n = 0
$t.Add_Tick({ $script:n++; if ($selfmax -and $script:n -eq $selfmax) { $f.WindowState = 'Maximized' }; if ($selfmove -and $script:n -eq $selfmove) { $f.Left = 100; $f.Top = 100; $f.Width = 500 } })
$t.Start()
[System.Windows.Forms.Application]::Run($f)
