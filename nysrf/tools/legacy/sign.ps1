# sign.ps1 (elevated): self-signed code-signing cert + sign nysrf binaries + trust chain
$ErrorActionPreference = 'Stop'
$subj = 'CN=nysrf Dev Code Signing'
$cert = Get-ChildItem Cert:\CurrentUser\My | Where-Object { $_.Subject -eq $subj -and $_.HasPrivateKey } | Select-Object -First 1
if (-not $cert) { $cert = New-SelfSignedCertificate -Type CodeSigningCert -Subject $subj -KeyUsage DigitalSignature -FriendlyName 'nysrf dev signing' -CertStoreLocation Cert:\CurrentUser\My -NotAfter (Get-Date).AddYears(5) }
Write-Host ("cert: " + $cert.Thumbprint)
foreach ($store in @('Root', 'TrustedPublisher', 'CA')) {
  $s = New-Object System.Security.Cryptography.X509Certificates.X509Store($store, 'LocalMachine')
  $s.Open('ReadWrite')
  $s.Add($cert)
  $s.Close()
  Write-Host ("added to " + $store)
}
$files = @('G:\nysrf\build\Release\nysrf.dll', 'G:\nysrf\build\Release\nysrf_server.exe', 'G:\nysrf\build\Release\nysrf.ime')
foreach ($f in $files) {
  if (Test-Path $f) {
    $r = Set-AuthenticodeSignature -FilePath $f -Certificate $cert -HashAlgorithm SHA256
    Write-Host ("signed: " + $f + " status=" + $r.Status)
  }
}
