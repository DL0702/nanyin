$target = 'G:\nysrf\install\install.ps1'
$tokens = $null
$errors = $null
$ast = [System.Management.Automation.Language.Parser]::ParseFile($target, [ref]$tokens, [ref]$errors)
if ($errors -and $errors.Count -gt 0) {
    Write-Output ("SYNTAX ERRORS: " + $errors.Count)
    $errors | Select-Object -First 5 | ForEach-Object {
        Write-Output ("  line " + $_.Extent.StartLineNumber + ": " + $_.Message)
    }
    exit 1
} else {
    Write-Output "SYNTAX OK"
}

# 再看关键段落是否都在
$src = Get-Content -LiteralPath $target -Raw
foreach ($needle in @('$verName = ', '版本化路径 = ', 'InprocServer32', 'regsvr32')) {
    $n = ([regex]::Matches($src, [regex]::Escape($needle))).Count
    Write-Output ("  contains '" + $needle + "' x" + $n)
}
