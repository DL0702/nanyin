param([string]$DefaultDir = (Join-Path $env:ProgramFiles 'nysrf'))

# nysrf 拼音输入法 - 图形卸载界面（与安装器同风格）
$ErrorActionPreference = 'Stop'

$isAdmin = ([Security.Principal.WindowsPrincipal][Security.Principal.WindowsIdentity]::GetCurrent()).IsInRole([Security.Principal.WindowsBuiltInRole]::Administrator)
if (-not $isAdmin) {
  Start-Process powershell.exe -Verb RunAs -WindowStyle Hidden -ArgumentList @(
    '-NoProfile', '-WindowStyle', 'Hidden', '-ExecutionPolicy', 'Bypass', '-File', ('"' + $PSCommandPath + '"'),
    '-DefaultDir', ('"' + $DefaultDir + '"')
  )
  exit
}

# 安装目录：stub 通过环境变量传（uninstall.exe 所在目录），否则读注册表，再退默认
$dir = $env:NYSRF_INSTALL_DIR
if ([string]::IsNullOrWhiteSpace($dir)) {
  try {
    $dir = (Get-ItemProperty 'HKLM:\SOFTWARE\Microsoft\Windows\CurrentVersion\Uninstall\nysrf' -Name InstallLocation -ErrorAction Stop).InstallLocation
  } catch { }
}
if ([string]::IsNullOrWhiteSpace($dir)) { $dir = $DefaultDir }
$dir = $dir.Trim().Trim('"').TrimEnd('\', '/')
if ([string]::IsNullOrWhiteSpace($dir)) { $dir = $DefaultDir }

Add-Type -AssemblyName System.Windows.Forms
Add-Type -AssemblyName System.Drawing
[System.Windows.Forms.Application]::EnableVisualStyles()

$brand = [System.Drawing.Color]::FromArgb(255, 106, 0)
$script:proc = $null
$script:done = $false
$script:drag = $false
$script:dx = 0
$script:dy = 0
$script:logo = $null
$logoPath = Join-Path $PSScriptRoot 'nysrf-256.png'
if (Test-Path $logoPath) {
  try { $script:logo = [System.Drawing.Image]::FromFile($logoPath) } catch { }
}

$fontUi = New-Object System.Drawing.Font('Microsoft YaHei UI', 9)
$fontTitle = New-Object System.Drawing.Font('Microsoft YaHei UI', 16, [System.Drawing.FontStyle]::Bold)
$fontSmall = New-Object System.Drawing.Font('Microsoft YaHei UI', 8.5)
$fontBig = New-Object System.Drawing.Font('Microsoft YaHei UI', 12, [System.Drawing.FontStyle]::Bold)
$fontLog = New-Object System.Drawing.Font('Consolas', 8)

$form = New-Object System.Windows.Forms.Form
$form.Text = 'nysrf 拼音输入法 卸载'
$form.ClientSize = New-Object System.Drawing.Size(560, 360)
$form.StartPosition = 'CenterScreen'
$form.FormBorderStyle = 'None'
$form.BackColor = [System.Drawing.Color]::White
$form.Font = $fontUi

$form.Add_Load({
  try {
    $path = New-Object System.Drawing.Drawing2D.GraphicsPath
    $r = 8
    $w = $form.ClientSize.Width
    $h = $form.ClientSize.Height
    $path.AddArc(0, 0, $r * 2, $r * 2, 180, 90)
    $path.AddArc($w - $r * 2 - 1, 0, $r * 2, $r * 2, 270, 90)
    $path.AddArc($w - $r * 2 - 1, $h - $r * 2 - 1, $r * 2, $r * 2, 0, 90)
    $path.AddArc(0, $h - $r * 2 - 1, $r * 2, $r * 2, 90, 90)
    $path.CloseFigure()
    $form.Region = New-Object System.Drawing.Region($path)
  } catch { }
})

# ---------- 标题栏 ----------
$bar = New-Object System.Windows.Forms.Panel
$bar.Location = New-Object System.Drawing.Point(0, 0)
$bar.Size = New-Object System.Drawing.Size(560, 42)
$bar.BackColor = [System.Drawing.Color]::White
$form.Controls.Add($bar)

$barLogo = New-Object System.Windows.Forms.PictureBox
$barLogo.Location = New-Object System.Drawing.Point(16, 8)
$barLogo.Size = New-Object System.Drawing.Size(26, 26)
$barLogo.SizeMode = 'Zoom'
$barLogo.BackColor = [System.Drawing.Color]::Transparent
if ($script:logo) { $barLogo.Image = $script:logo }
$bar.Controls.Add($barLogo)

$barTitle = New-Object System.Windows.Forms.Label
$barTitle.Text = 'nysrf 拼音输入法 卸载'
$barTitle.Location = New-Object System.Drawing.Point(50, 12)
$barTitle.AutoSize = $true
$barTitle.ForeColor = [System.Drawing.Color]::FromArgb(51, 51, 51)
$barTitle.Font = New-Object System.Drawing.Font('Microsoft YaHei UI', 10, [System.Drawing.FontStyle]::Bold)
$bar.Controls.Add($barTitle)

$btnClose = New-Object System.Windows.Forms.Label
$btnClose.Text = '✕'
$btnClose.Location = New-Object System.Drawing.Point(524, 8)
$btnClose.Size = New-Object System.Drawing.Size(26, 26)
$btnClose.TextAlign = 'MiddleCenter'
$btnClose.ForeColor = [System.Drawing.Color]::Gray
$btnClose.Font = New-Object System.Drawing.Font('Microsoft YaHei UI', 11)
$bar.Controls.Add($btnClose)

$dragStart = {
  param($s, $e)
  if ($e.Button -eq [System.Windows.Forms.MouseButtons]::Left) { $script:drag = $true; $script:dx = $e.X; $script:dy = $e.Y }
}
$dragMove = {
  param($s, $e)
  if ($script:drag) { $form.Left = $form.Left + ($e.X - $script:dx); $form.Top = $form.Top + ($e.Y - $script:dy) }
}
$dragEnd = { $script:drag = $false }
$bar.Add_MouseDown($dragStart); $bar.Add_MouseMove($dragMove); $bar.Add_MouseUp($dragEnd)
$barTitle.Add_MouseDown($dragStart); $barTitle.Add_MouseMove($dragMove); $barTitle.Add_MouseUp($dragEnd)
$btnClose.Add_Click({ $form.Close() })
$btnClose.Add_MouseEnter({ $btnClose.ForeColor = [System.Drawing.Color]::FromArgb(232, 17, 35) })
$btnClose.Add_MouseLeave({ $btnClose.ForeColor = [System.Drawing.Color]::Gray })

$line = New-Object System.Windows.Forms.Panel
$line.Location = New-Object System.Drawing.Point(0, 42)
$line.Size = New-Object System.Drawing.Size(560, 1)
$line.BackColor = [System.Drawing.Color]::FromArgb(235, 235, 235)
$form.Controls.Add($line)

# ---------- 第一页：确认卸载 ----------
$page1 = New-Object System.Windows.Forms.Panel
$page1.Location = New-Object System.Drawing.Point(0, 43)
$page1.Size = New-Object System.Drawing.Size(560, 317)
$page1.BackColor = [System.Drawing.Color]::White
$form.Controls.Add($page1)

$hero = New-Object System.Windows.Forms.Panel
$hero.Location = New-Object System.Drawing.Point(0, 0)
$hero.Size = New-Object System.Drawing.Size(560, 110)
$page1.Controls.Add($hero)
$hero.Add_Paint({
  param($s, $e)
  $g = $e.Graphics
  $rect = New-Object System.Drawing.Rectangle(0, 0, 560, 110)
  $brush = New-Object System.Drawing.Drawing2D.LinearGradientBrush($rect, [System.Drawing.Color]::FromArgb(255, 122, 26), [System.Drawing.Color]::FromArgb(255, 90, 0), 15.0)
  $g.FillRectangle($brush, $rect)
  $brush.Dispose()
  if ($script:logo) { $g.DrawImage($script:logo, 34, 18, 72, 72) }
  $white = [System.Drawing.Brushes]::White
  $g.DrawString('卸载 nysrf 拼音输入法', $fontTitle, $white, 124, 28)
  $g.DrawString('保留用户词库与学习记录，需要时可重新安装', $fontSmall, $white, 128, 64)
})

$lblPath = New-Object System.Windows.Forms.Label
$lblPath.Text = '安装位置：' + $dir
$lblPath.Location = New-Object System.Drawing.Point(34, 132)
$lblPath.AutoSize = $true
$lblPath.ForeColor = [System.Drawing.Color]::DimGray
$page1.Controls.Add($lblPath)

$chkData = New-Object System.Windows.Forms.CheckBox
$chkData.Text = '同时删除用户设置与学习记忆（默认保留，便于以后重装）'
$chkData.Location = New-Object System.Drawing.Point(34, 166)
$chkData.AutoSize = $true
$page1.Controls.Add($chkData)

$lblWarn = New-Object System.Windows.Forms.Label
$lblWarn.Text = '卸载会反注册输入法、删除程序目录和开机自启项。'
$lblWarn.Location = New-Object System.Drawing.Point(34, 196)
$lblWarn.AutoSize = $true
$lblWarn.ForeColor = [System.Drawing.Color]::DimGray
$page1.Controls.Add($lblWarn)

$btnUninstall = New-Object System.Windows.Forms.Button
$btnUninstall.Text = '卸载'
$btnUninstall.Font = $fontBig
$btnUninstall.Location = New-Object System.Drawing.Point(376, 262)
$btnUninstall.Size = New-Object System.Drawing.Size(150, 42)
$btnUninstall.BackColor = $brand
$btnUninstall.ForeColor = [System.Drawing.Color]::White
$btnUninstall.FlatStyle = 'Flat'
$btnUninstall.FlatAppearance.BorderSize = 0
$page1.Controls.Add($btnUninstall)

$btnCancel = New-Object System.Windows.Forms.Button
$btnCancel.Text = '取消'
$btnCancel.Location = New-Object System.Drawing.Point(300, 270)
$btnCancel.Size = New-Object System.Drawing.Size(62, 26)
$btnCancel.FlatStyle = 'Flat'
$btnCancel.FlatAppearance.BorderSize = 0
$btnCancel.ForeColor = [System.Drawing.Color]::Gray
$page1.Controls.Add($btnCancel)

# ---------- 第二页：卸载日志 ----------
$page2 = New-Object System.Windows.Forms.Panel
$page2.Location = New-Object System.Drawing.Point(0, 43)
$page2.Size = New-Object System.Drawing.Size(560, 317)
$page2.BackColor = [System.Drawing.Color]::White
$page2.Visible = $false
$form.Controls.Add($page2)

$pgTitle = New-Object System.Windows.Forms.Label
$pgTitle.Text = '正在卸载…'
$pgTitle.Font = New-Object System.Drawing.Font('Microsoft YaHei UI', 15, [System.Drawing.FontStyle]::Bold)
$pgTitle.ForeColor = [System.Drawing.Color]::FromArgb(51, 51, 51)
$pgTitle.Location = New-Object System.Drawing.Point(34, 20)
$pgTitle.AutoSize = $true
$page2.Controls.Add($pgTitle)

$pgDir = New-Object System.Windows.Forms.Label
$pgDir.Text = '安装位置：' + $dir
$pgDir.Location = New-Object System.Drawing.Point(34, 60)
$pgDir.AutoSize = $true
$pgDir.ForeColor = [System.Drawing.Color]::DimGray
$page2.Controls.Add($pgDir)

$logBox = New-Object System.Windows.Forms.TextBox
$logBox.Location = New-Object System.Drawing.Point(34, 88)
$logBox.Size = New-Object System.Drawing.Size(492, 170)
$logBox.Multiline = $true
$logBox.ReadOnly = $true
$logBox.ScrollBars = 'Vertical'
$logBox.Font = $fontLog
$logBox.BackColor = [System.Drawing.Color]::FromArgb(250, 250, 250)
$logBox.Text = '正在准备卸载…'
$page2.Controls.Add($logBox)

$pgProgress = New-Object System.Windows.Forms.ProgressBar
$pgProgress.Location = New-Object System.Drawing.Point(34, 268)
$pgProgress.Size = New-Object System.Drawing.Size(492, 14)
$pgProgress.Style = 'Marquee'
$page2.Controls.Add($pgProgress)

$btnDone = New-Object System.Windows.Forms.Button
$btnDone.Text = '完成'
$btnDone.Font = $fontBig
$btnDone.Location = New-Object System.Drawing.Point(376, 262)
$btnDone.Size = New-Object System.Drawing.Size(150, 42)
$btnDone.BackColor = $brand
$btnDone.ForeColor = [System.Drawing.Color]::White
$btnDone.FlatStyle = 'Flat'
$btnDone.FlatAppearance.BorderSize = 0
$btnDone.Visible = $false
$page2.Controls.Add($btnDone)

$timer = New-Object System.Windows.Forms.Timer
$timer.Interval = 300

$btnCancel.Add_Click({ $form.Close() })
$btnDone.Add_Click({ $form.Close() })

$btnUninstall.Add_Click({
  $page1.Visible = $false
  $page2.Visible = $true
  $page2.BringToFront()
  $pgTitle.Text = '正在卸载…'
  $pgTitle.ForeColor = [System.Drawing.Color]::FromArgb(51, 51, 51)
  $pgProgress.Visible = $true
  $btnDone.Visible = $false
  $form.Refresh()

  $scriptPath = Join-Path $PSScriptRoot 'uninstall.ps1'
  $psi = New-Object System.Diagnostics.ProcessStartInfo
  $psi.FileName = (Get-Command powershell.exe).Source
  $argLine = '-NoProfile -ExecutionPolicy Bypass -File "' + $scriptPath + '" -InstallDir "' + $dir + '" -NoPause'
  if ($chkData.Checked) { $argLine += ' -DeleteUserData' } else { $argLine += ' -KeepUserWords' }
  $psi.Arguments = $argLine
  $psi.UseShellExecute = $false
  $psi.CreateNoWindow = $true
  $psi.EnvironmentVariables['NYSRF_NO_PAUSE'] = '1'
  $script:proc = [System.Diagnostics.Process]::Start($psi)
  $timer.Start()
})

$timer.Add_Tick({
  $lp = Join-Path $env:TEMP 'nysrf-uninstall.log'
  if (Test-Path $lp) {
    try {
      $lt = Get-Content $lp -Raw -Encoding UTF8 -ErrorAction Stop
      if ($lt.Length -gt 12000) { $lt = $lt.Substring($lt.Length - 12000) }
      if ($lt -ne $logBox.Text) {
        $logBox.Text = $lt
        $logBox.SelectionStart = $logBox.Text.Length
        $logBox.ScrollToCaret()
      }
    } catch { }
  }
  if ($script:proc -and $script:proc.HasExited) {
    $timer.Stop()
    $code = $script:proc.ExitCode
    $pgProgress.Visible = $false
    if ($code -eq 0) {
      $script:done = $true
      $pgTitle.Text = '卸载完成'
      $pgTitle.ForeColor = [System.Drawing.Color]::FromArgb(28, 138, 92)
      $btnDone.Text = '完成'
    } else {
      $pgTitle.Text = '卸载未完全成功（退出码 ' + $code + '）'
      $pgTitle.ForeColor = [System.Drawing.Color]::IndianRed
      $btnDone.Text = '关闭'
    }
    $btnDone.Visible = $true
    $form.Refresh()
  }
})

$form.Add_Shown({ $form.Activate() })
[void]$form.ShowDialog()
if ($script:logo) { $script:logo.Dispose() }
