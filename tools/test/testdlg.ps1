# Test app: a main window, then (after 9 s) a resizable settings window of the same
# process that has no minimize button and isn't owned: should float, not re-tile.
Add-Type -AssemblyName System.Windows.Forms
$f = New-Object System.Windows.Forms.Form
$f.Text = 'winakase-tile-test-main'; $f.Width = 600; $f.Height = 400; $f.StartPosition = 'Manual'; $f.Left = 300; $f.Top = 300
$t = New-Object System.Windows.Forms.Timer; $t.Interval = 9000
$t.Add_Tick({ $t.Stop(); $d = New-Object System.Windows.Forms.Form; $d.Text = 'winakase-tile-test-settings'; $d.MinimizeBox = $false; $d.Width = 500; $d.Height = 350; $d.StartPosition = 'Manual'; $d.Left = 700; $d.Top = 400; $d.Show() })
$t.Start()
[System.Windows.Forms.Application]::Run($f)
