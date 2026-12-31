# crop-bottom.ps1: crop the bottom strip of desktop.png
Add-Type -AssemblyName System.Drawing
$src = [System.Drawing.Image]::FromFile("$env:TEMP\desktop.png")
$h = 320
$bmp = New-Object System.Drawing.Bitmap $src.Width, $h
$g = [System.Drawing.Graphics]::FromImage($bmp)
$g.DrawImage($src, (New-Object System.Drawing.Rectangle 0, 0, $src.Width, $h), (New-Object System.Drawing.Rectangle 0, ($src.Height - $h), $src.Width, $h), [System.Drawing.GraphicsUnit]::Pixel)
$bmp.Save("$env:TEMP\desktop_bottom.png")
$g.Dispose(); $bmp.Dispose(); $src.Dispose()
Write-Host "saved"
