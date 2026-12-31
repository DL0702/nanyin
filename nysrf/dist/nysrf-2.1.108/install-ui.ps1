param([string]$DefaultDir = (Join-Path $env:ProgramFiles 'nysrf'))

# nysrf 拼音输入法 - 图形安装界面（仿搜狗：无边框窗口 + 一键安装 + 安装日志页）
$ErrorActionPreference = 'Stop'

$isAdmin = ([Security.Principal.WindowsPrincipal][Security.Principal.WindowsIdentity]::GetCurrent()).IsInRole([Security.Principal.WindowsBuiltInRole]::Administrator)
if (-not $isAdmin) {
  Start-Process powershell.exe -Verb RunAs -WindowStyle Hidden -ArgumentList @(
    '-NoProfile', '-WindowStyle', 'Hidden', '-ExecutionPolicy', 'Bypass', '-File', ('"' + $PSCommandPath + '"'),
    '-DefaultDir', ('"' + $DefaultDir + '"')
  )
  exit
}

Add-Type -AssemblyName System.Windows.Forms
Add-Type -AssemblyName System.Drawing
[System.Windows.Forms.Application]::EnableVisualStyles()

$brand = [System.Drawing.Color]::FromArgb(255, 106, 0)

$script:proc = $null
$script:installed = $false
$script:drag = $false
$script:dx = 0
$script:dy = 0
$script:dir = $DefaultDir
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
$form.Text = 'nysrf 拼音输入法 安装'
$form.ClientSize = New-Object System.Drawing.Size(560, 380)
$form.StartPosition = 'CenterScreen'
$form.FormBorderStyle = 'None'
$form.BackColor = [System.Drawing.Color]::White
$form.Font = $fontUi

# 圆角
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

# ---------- 顶部标题栏（可拖动） ----------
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
$barTitle.Text = 'nysrf 拼音输入法'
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
  if ($e.Button -eq [System.Windows.Forms.MouseButtons]::Left) {
    $script:drag = $true
    $script:dx = $e.X
    $script:dy = $e.Y
  }
}
$dragMove = {
  param($s, $e)
  if ($script:drag) {
    $form.Left = $form.Left + ($e.X - $script:dx)
    $form.Top = $form.Top + ($e.Y - $script:dy)
  }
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

# ---------- 第一页：品牌 + 安装选项 ----------
$page1 = New-Object System.Windows.Forms.Panel
$page1.Location = New-Object System.Drawing.Point(0, 43)
$page1.Size = New-Object System.Drawing.Size(560, 337)
$page1.BackColor = [System.Drawing.Color]::White
$form.Controls.Add($page1)

$hero = New-Object System.Windows.Forms.Panel
$hero.Location = New-Object System.Drawing.Point(0, 0)
$hero.Size = New-Object System.Drawing.Size(560, 128)
$page1.Controls.Add($hero)
$hero.Add_Paint({
  param($s, $e)
  $g = $e.Graphics
  $rect = New-Object System.Drawing.Rectangle(0, 0, 560, 128)
  $brush = New-Object System.Drawing.Drawing2D.LinearGradientBrush(
    $rect,
    [System.Drawing.Color]::FromArgb(255, 122, 26),
    [System.Drawing.Color]::FromArgb(255, 90, 0),
    15.0)
  $g.FillRectangle($brush, $rect)
  $brush.Dispose()
  if ($script:logo) { $g.DrawImage($script:logo, 34, 24, 80, 80) }
  $white = [System.Drawing.Brushes]::White
  $g.DrawString('nysrf 拼音输入法', $fontTitle, $white, 132, 26)
  $g.DrawString('简洁 · 流畅 · 无广告 · 完全本地运行', $fontSmall, $white, 136, 68)
  $g.DrawString('版本 1.0.1', $fontSmall, $white, 136, 88)
})

$chkAgree = New-Object System.Windows.Forms.CheckBox
$chkAgree.Text = '我已阅读并同意《许可协议》'
$chkAgree.Location = New-Object System.Drawing.Point(34, 143)
$chkAgree.AutoSize = $true
$page1.Controls.Add($chkAgree)

$lnkLicense = New-Object System.Windows.Forms.LinkLabel
$lnkLicense.Text = '查看协议'
$lnkLicense.Location = New-Object System.Drawing.Point(252, 143)
$lnkLicense.AutoSize = $true
$lnkLicense.LinkColor = $brand
$page1.Controls.Add($lnkLicense)

$lnkCustom = New-Object System.Windows.Forms.LinkLabel
$lnkCustom.Text = '自定义安装'
$lnkCustom.Location = New-Object System.Drawing.Point(34, 171)
$lnkCustom.AutoSize = $true
$lnkCustom.LinkColor = $brand
$page1.Controls.Add($lnkCustom)

$pathPanel = New-Object System.Windows.Forms.Panel
$pathPanel.Location = New-Object System.Drawing.Point(34, 199)
$pathPanel.Size = New-Object System.Drawing.Size(500, 30)
$pathPanel.Visible = $false
$page1.Controls.Add($pathPanel)

$lblDir = New-Object System.Windows.Forms.Label
$lblDir.Text = '安装到：'
$lblDir.Location = New-Object System.Drawing.Point(0, 6)
$lblDir.AutoSize = $true
$pathPanel.Controls.Add($lblDir)

$txtDir = New-Object System.Windows.Forms.TextBox
$txtDir.Location = New-Object System.Drawing.Point(64, 2)
$txtDir.Size = New-Object System.Drawing.Size(336, 25)
$txtDir.Text = $DefaultDir
$pathPanel.Controls.Add($txtDir)

$btnBrowse = New-Object System.Windows.Forms.Button
$btnBrowse.Text = '浏览...'
$btnBrowse.Location = New-Object System.Drawing.Point(408, 1)
$btnBrowse.Size = New-Object System.Drawing.Size(86, 27)
$pathPanel.Controls.Add($btnBrowse)

$btnInstall = New-Object System.Windows.Forms.Button
$btnInstall.Text = '安装'
$btnInstall.Font = $fontBig
$btnInstall.Location = New-Object System.Drawing.Point(376, 279)
$btnInstall.Size = New-Object System.Drawing.Size(150, 44)
$btnInstall.BackColor = $brand
$btnInstall.ForeColor = [System.Drawing.Color]::White
$btnInstall.FlatStyle = 'Flat'
$btnInstall.FlatAppearance.BorderSize = 0
$page1.Controls.Add($btnInstall)

$btnCancel = New-Object System.Windows.Forms.Button
$btnCancel.Text = '取消'
$btnCancel.Location = New-Object System.Drawing.Point(300, 289)
$btnCancel.Size = New-Object System.Drawing.Size(62, 26)
$btnCancel.FlatStyle = 'Flat'
$btnCancel.FlatAppearance.BorderSize = 0
$btnCancel.ForeColor = [System.Drawing.Color]::Gray
$page1.Controls.Add($btnCancel)

# ---------- 第二页：安装日志 ----------
$page2 = New-Object System.Windows.Forms.Panel
$page2.Location = New-Object System.Drawing.Point(0, 43)
$page2.Size = New-Object System.Drawing.Size(560, 337)
$page2.BackColor = [System.Drawing.Color]::White
$page2.Visible = $false
$form.Controls.Add($page2)

$pgTitle = New-Object System.Windows.Forms.Label
$pgTitle.Text = '正在安装…'
$pgTitle.Font = New-Object System.Drawing.Font('Microsoft YaHei UI', 15, [System.Drawing.FontStyle]::Bold)
$pgTitle.ForeColor = [System.Drawing.Color]::FromArgb(51, 51, 51)
$pgTitle.Location = New-Object System.Drawing.Point(34, 20)
$pgTitle.AutoSize = $true
$page2.Controls.Add($pgTitle)

$pgDir = New-Object System.Windows.Forms.Label
$pgDir.Text = '安装位置：'
$pgDir.Location = New-Object System.Drawing.Point(34, 60)
$pgDir.AutoSize = $true
$pgDir.ForeColor = [System.Drawing.Color]::DimGray
$page2.Controls.Add($pgDir)

$logBox = New-Object System.Windows.Forms.TextBox
$logBox.Location = New-Object System.Drawing.Point(34, 88)
$logBox.Size = New-Object System.Drawing.Size(492, 180)
$logBox.Multiline = $true
$logBox.ReadOnly = $true
$logBox.ScrollBars = 'Vertical'
$logBox.Font = $fontLog
$logBox.BackColor = [System.Drawing.Color]::FromArgb(250, 250, 250)
$logBox.Text = '正在准备安装…'
$page2.Controls.Add($logBox)

$pgProgress = New-Object System.Windows.Forms.ProgressBar
$pgProgress.Location = New-Object System.Drawing.Point(34, 278)
$pgProgress.Size = New-Object System.Drawing.Size(492, 14)
$pgProgress.Style = 'Marquee'
$page2.Controls.Add($pgProgress)

$btnDone = New-Object System.Windows.Forms.Button
$btnDone.Text = '完成'
$btnDone.Font = $fontBig
$btnDone.Location = New-Object System.Drawing.Point(376, 296)
$btnDone.Size = New-Object System.Drawing.Size(150, 38)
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

$lnkCustom.Add_LinkClicked({
  $pathPanel.Visible = -not $pathPanel.Visible
  if ($pathPanel.Visible) { $lnkCustom.Text = '收起自定义安装' } else { $lnkCustom.Text = '自定义安装' }
})

$lnkLicense.Add_LinkClicked({
  [System.Windows.Forms.MessageBox]::Show(
    "nysrf 拼音输入法`r`n`r`n本软件为个人自用输入法，按现状提供；使用本软件产生的风险由使用者自行承担。`r`n安装会在系统中注册输入法；卸载请运行安装目录下的 uninstall.ps1。",
    '许可协议', 'OK', 'Information') | Out-Null
})

$btnBrowse.Add_Click({
  $dlg = New-Object System.Windows.Forms.FolderBrowserDialog
  $dlg.Description = '选择 nysrf 的安装目录'
  $dlg.SelectedPath = $txtDir.Text
  if ($dlg.ShowDialog() -eq [System.Windows.Forms.DialogResult]::OK) {
    $txtDir.Text = $dlg.SelectedPath
  }
})

$btnInstall.Add_Click({
  if (-not $chkAgree.Checked) {
    [System.Windows.Forms.MessageBox]::Show('请先阅读并勾选《许可协议》。', 'nysrf', 'OK', 'Warning') | Out-Null
    return
  }
  $dir = $txtDir.Text.Trim().Trim('"')
  if ([string]::IsNullOrWhiteSpace($dir)) { $dir = $DefaultDir }
  # 盘符根（D:\ 或 D:）自动落到 D:\nysrf，避免把词库/皮肤倒进分区根
  if ($dir -match '^[A-Za-z]:[\\/]?$') { $dir = $dir.TrimEnd('\', '/') + '\nysrf' }
  $dir = $dir.TrimEnd('\', '/')
  $script:dir = $dir

  $page1.Visible = $false
  $page2.Visible = $true
  $page2.BringToFront()
  $pgTitle.Text = '正在安装…'
  $pgTitle.ForeColor = [System.Drawing.Color]::FromArgb(51, 51, 51)
  $pgDir.Text = '安装位置：' + $dir
  $logBox.Text = '正在启动安装程序…'
  $pgProgress.Visible = $true
  $btnDone.Visible = $false
  $form.Refresh()

  $scriptPath = Join-Path $PSScriptRoot 'install.ps1'
  $psi = New-Object System.Diagnostics.ProcessStartInfo
  $psi.FileName = (Get-Command powershell.exe).Source
  $psi.Arguments = '-NoProfile -ExecutionPolicy Bypass -File "' + $scriptPath + '" -InstallDir "' + $dir + '"'
  $psi.UseShellExecute = $false
  $psi.CreateNoWindow = $true
  $psi.EnvironmentVariables['NYSRF_NO_PAUSE'] = '1'
  $script:proc = [System.Diagnostics.Process]::Start($psi)
  $timer.Start()
})

$timer.Add_Tick({
  # 从安装器的事务日志里读最新进度
  $lp = Join-Path $env:TEMP 'nysrf-install.log'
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
      $script:installed = $true
      $pgTitle.Text = '安装完成'
      $pgTitle.ForeColor = [System.Drawing.Color]::FromArgb(28, 138, 92)
      $btnDone.Text = '完成'
    } else {
      $pgTitle.Text = '安装失败（退出码 ' + $code + '）'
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
