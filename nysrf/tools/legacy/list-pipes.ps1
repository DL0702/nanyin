[System.IO.Directory]::GetFiles('\\.\pipe\') | Where-Object { $_ -match 'nysrf' } | ForEach-Object { Write-Output "FOUND: $_" }
Write-Output '---all-ctf-or-test-pipes-sample---'
[System.IO.Directory]::GetFiles('\\.\pipe\') | Select-Object -First 5
