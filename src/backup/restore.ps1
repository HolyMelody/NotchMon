<#
  restore.ps1 —— NotchMon 版本回滚 / 重放
  用法：
    restore.ps1            恢复旧版（2026-12-10 改造前：四行竖排卡片 393x196，带拖动和右键菜单）
    restore.ps1 -To new    切回新版（700x48 单行三项 CPU/MEM/TEMP、鼠标穿透、托盘+热键）

  为什么必须成对替换：
    新版 SensData 删了 stagnant、加了 freqMHz 和 magic，结构变了。
    旧 UI 配新 reader（或反过来）会字段错位，读到错误的温度和频率。
    本脚本只允许成对替换，不做混搭。
#>
param(
    [ValidateSet('old', 'new')]
    [string]$To = 'old'
)

$ErrorActionPreference = 'Stop'
$Root = 'D:\Wu\NotchMon'
$Bak  = Join-Path $Root 'src\backup'
$NewD = Join-Path $Bak 'new'

$files = @()
if ($To -eq 'old') {
    $files += @{ src = Join-Path $Bak 'NotchMon.exe.20261210.bak';     dst = Join-Path $Root 'NotchMon.exe';     size = 24064; sha = 'D25F337FA8D66AF7366BD42A1C0DBA1B27288896C7E02EF28A209F562ED601E4' }
    $files += @{ src = Join-Path $Bak 'NotchMonSens.exe.20261210.bak'; dst = Join-Path $Root 'NotchMonSens.exe'; size = 17920; sha = 'DBDBF250DE9520DF2C97D58DD0BF8A4D9B8C7A5D324A37FA0CDAC96BF741A383' }
} else {
    $files += @{ src = Join-Path $NewD 'NotchMon.exe';     dst = Join-Path $Root 'NotchMon.exe';     size = 112128; sha = 'A6C519F14A36EFEA71E7A4D72CD913A64F577A98E081574A67379FE1BAFFFBC5' }
    $files += @{ src = Join-Path $NewD 'NotchMonSens.exe'; dst = Join-Path $Root 'NotchMonSens.exe'; size = 43008; sha = 'AE5FBBDAB9EE988822D0A48161B2036005B6F3708C664D06D112D7B84F2FAA91' }
    $files += @{ src = Join-Path $NewD 'Optimize.ps1'; dst = Join-Path $Root 'Optimize.ps1'; size = 32875; sha = '749EE93BE24106174D40248D4EFA64974D67313B26C8D9447ACDB15255C0F4D7' }
    $files += @{ src = Join-Path $NewD 'IdleScan.ps1'; dst = Join-Path $Root 'IdleScan.ps1'; size = 19536; sha = '3A4DB209290B0DAAF849D587BB7EE48DD65F0C4C4E29E6B939272E826E0A6FC4' }
}

Write-Host ("== NotchMon 回滚到 " + $To + " 版 ==")

foreach ($f in $files) {
    if (-not (Test-Path -LiteralPath $f.src)) { throw ("缺少备份文件: " + $f.src) }
    $h = (Get-FileHash -LiteralPath $f.src -Algorithm SHA256).Hash
    if ($f.sha -ne '' -and $h -ne $f.sha) { throw ("备份哈希不符: " + $f.src + " 实际 " + $h) }
    Write-Host ("  源文件 OK: " + (Split-Path $f.src -Leaf) + "  " + (Get-Item $f.src).Length + " 字节")
}

# 1) 停 UI（占用 exe 时无法覆盖）
Get-Process -Name NotchMon -ErrorAction SilentlyContinue | Stop-Process -Force
for ($i = 0; $i -lt 20; $i++) { if (-not (Get-Process -Name NotchMon -ErrorAction SilentlyContinue)) { break }; Start-Sleep -Milliseconds 250 }
Write-Host ("  UI 已停止: " + (-not [bool](Get-Process -Name NotchMon -ErrorAction SilentlyContinue)))

# 2) 停 reader（计划任务里跑的，必须 end 掉并等进程真消失）
& schtasks.exe /end /tn NotchMonSens 2>&1 | Out-Null
for ($i = 0; $i -lt 20; $i++) { if (-not (Get-Process -Name NotchMonSens -ErrorAction SilentlyContinue)) { break }; Start-Sleep -Milliseconds 250 }
Write-Host ("  reader 已停止: " + (-not [bool](Get-Process -Name NotchMonSens -ErrorAction SilentlyContinue)))

# 3) 成对覆盖
foreach ($f in $files) { Copy-Item -LiteralPath $f.src -Destination $f.dst -Force }
foreach ($f in $files) {
    $len = (Get-Item -LiteralPath $f.dst).Length
    if ($len -ne $f.size) { throw ("覆盖后大小不对: " + $f.dst + " = " + $len) }
    Write-Host ("  已替换: " + (Split-Path $f.dst -Leaf) + "  " + $len + " 字节")
}

# 4) 重新拉起（链路名一律不改：自启键 NotchMon、计划任务 NotchMonSens）
Start-Process -FilePath (Join-Path $Root 'NotchMon.exe')
Start-Sleep -Seconds 2
& schtasks.exe /run /tn NotchMonSens 2>&1 | Out-Null
Start-Sleep -Seconds 2

$ui   = @(Get-Process -Name NotchMon -ErrorAction SilentlyContinue)
$sens = @(Get-Process -Name NotchMonSens -ErrorAction SilentlyContinue)
Write-Host ("  完成：UI " + $ui.Count + " 个进程 (PM " + [math]::Round(($ui | ForEach-Object { $_.PM } | Measure-Object -Sum).Sum / 1MB, 2) + " MB)，reader " + $sens.Count + " 个进程 (PM " + [math]::Round(($sens | ForEach-Object { $_.PM } | Measure-Object -Sum).Sum / 1MB, 2) + " MB)")
Write-Host ("  当前版本：" + $(if ($To -eq 'old') { '旧版（四行卡片 393x196，可拖动，右键菜单）' } else { '新版（700x48 单行三项 CPU/MEM/TEMP，鼠标穿透，托盘+热键）' }))
