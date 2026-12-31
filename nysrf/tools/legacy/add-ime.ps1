# add-ime.ps1: add nysrf profile to zh-Hans-CN InputMethodTips via official cmdlet
$clsid = '{B205A6C1-3E7A-4F3B-9C2D-6A81E0F1A001}'
$prof = '{B205A6C1-3E7A-4F3B-9C2D-6A81E0F1A002}'
$tip = '0804:' + $clsid + $prof

$l = Get-WinUserLanguageList
$zh = $l | Where-Object { $_.LanguageTag -like 'zh-Hans*' } | Select-Object -First 1
if (-not $zh) { Write-Host 'no zh-Hans list'; exit 1 }
Write-Host 'before:' $zh.InputMethodTips
if ($zh.InputMethodTips -notcontains $tip) {
  $zh.InputMethodTips.Add($tip)
  Set-WinUserLanguageList $l -Force
  Write-Host 'added:' $tip
} else {
  Write-Host 'already present'
}
$l2 = Get-WinUserLanguageList
$zh2 = $l2 | Where-Object { $_.LanguageTag -like 'zh-Hans*' } | Select-Object -First 1
Write-Host 'after:' $zh2.InputMethodTips
