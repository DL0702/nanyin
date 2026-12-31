# shot.ps1: full virtual screen capture to %TEMP%\desktop.png
Add-Type -AssemblyName System.Windows.Forms
Add-Type -AssemblyName System.Drawing
$b = [System.Windows.Forms.SystemInformation]::VirtualScreen
$bmp = New-Object System.Drawing.Bitmap $b.Width, $b.Height
$g = [System.Drawing.Graphics]::FromImage($bmp)
$g.CopyFromScreen($b.X, $b.Y, 0, 0, $bmp.Size)
$bmp.Save("$env:TEMP\desktop.png")
$g.Dispose()
$bmp.Dispose()
Write-Host "saved $env:TEMP\desktop.png"
