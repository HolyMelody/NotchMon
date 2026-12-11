# deploy.ps1 - run through the HIGHEST scheduled task so no UAC click is needed.
# kills the running UI, swaps in the freshly built exe, relaunches, logs everything.
$log = 'D:\Wu\NotchMon\diag\deploy.log'
function W($s) { $s | Out-File -LiteralPath $log -Append -Encoding UTF8 }

W ("=== " + (Get-Date -Format 'HH:mm:ss') + " deploy ===")

& taskkill /f /im NotchMon.exe 2>&1 | ForEach-Object { W ("kill: " + $_) }
Start-Sleep -Seconds 1

$src = 'D:\Wu\NotchMon\NotchMon_new.exe'
$dst = 'D:\Wu\NotchMon\NotchMon.exe'
for ($i = 0; $i -lt 5; $i++) {
    try { Copy-Item -LiteralPath $src -Destination $dst -Force; break }
    catch { W ("copy retry $i : " + $_.Exception.Message); Start-Sleep -Seconds 1 }
}
W ("copied: " + (Get-Item -LiteralPath $dst).Length + " bytes " + (Get-FileHash -LiteralPath $dst -Algorithm SHA256).Hash.Substring(0,8))

Start-Process -FilePath $dst
Start-Sleep -Seconds 2
$p = Get-Process NotchMon -ErrorAction SilentlyContinue
if ($p) { W ("running pid=" + $p.Id + " mem=" + [int]($p.WorkingSet64/1MB) + " MB") }
else { W "NOT running after start" }
W "=== done ==="
