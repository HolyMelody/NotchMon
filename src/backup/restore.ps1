<#
  restore.ps1 —— NotchMon 版本回滚 / 重放
  用法：
    restore.ps1 -Check      只核对：两套备份是否齐全、哈希是否对得上、当前装的是哪一套（不改任何文件）
    restore.ps1 -To old     恢复旧版（2026-12-10 改造前：四行竖排卡片 393x196，带拖动和右键菜单）
    restore.ps1 -To new     切回新版（700x48 单行三项 CPU/MEM/TEMP、鼠标穿透、托盘+热键）

  注意：不带参数只打印用法，不会动手（早先默认 -To old，敲错的代价太大）。

  为什么必须成对替换：
    新版 SensData 删了 stagnant、加了 freqMHz 和 magic，结构变了。
    旧 UI 配新 reader（或反过来）会字段错位，读到错误的温度和频率。
    本脚本只允许成对替换，不做混搭。
#>
param(
    [ValidateSet('old', 'new')]
    [string]$To,
    [switch]$Check
)

$ErrorActionPreference = 'Stop'
$Root = Split-Path -Parent (Split-Path -Parent $PSScriptRoot)
$Bak  = Join-Path $Root 'src\backup'
$NewD = Join-Path $Bak 'new'

$oldFiles = @(
    @{ src = Join-Path $Bak 'NotchMon.exe.20261210.bak';     dst = Join-Path $Root 'NotchMon.exe';     size = 24064; sha = 'D25F337FA8D66AF7366BD42A1C0DBA1B27288896C7E02EF28A209F562ED601E4' }
    @{ src = Join-Path $Bak 'NotchMonSens.exe.20261210.bak'; dst = Join-Path $Root 'NotchMonSens.exe'; size = 17920; sha = 'DBDBF250DE9520DF2C97D58DD0BF8A4D9B8C7A5D324A37FA0CDAC96BF741A383' }
)
$newFiles = @(
    @{ src = Join-Path $NewD 'NotchMon.exe';     dst = Join-Path $Root 'NotchMon.exe';     size = 652800; sha = 'CB860D605E6AEAD871B654C3DECB17123F3E01BFFE7C392472B9BE4CFFC655EE' }
    @{ src = Join-Path $NewD 'NotchMonSens.exe'; dst = Join-Path $Root 'NotchMonSens.exe'; size = 43008; sha = '6F50692A6271FD25238256CC8603B23B82297929E2734095182DF78329146C80' }
    @{ src = Join-Path $NewD 'Optimize.ps1'; dst = Join-Path $Root 'Optimize.ps1'; size = 50055; sha = 'A8065407F867FB852B0807FF07E4CAF722082289192A0864F3A5525AE5756929' }
    @{ src = Join-Path $NewD 'IdleScan.ps1'; dst = Join-Path $Root 'IdleScan.ps1'; size = 35215; sha = '6E1587D507E8DCBEA7517A8EB9C8A1366B5EA17E3F9DE0BBDD3415B2BF297221' }
    @{ src = Join-Path $NewD 'NotchMonGuard.exe'; dst = Join-Path $Root 'NotchMonGuard.exe'; size = 40960; sha = '5CFE8248AC1E1B32B5500947963CC80A92BB413CB5AAFB1F0CCC42A6722AFC32' }
    @{ src = Join-Path $NewD 'nm.exe';           dst = Join-Path $Root 'nm.exe';           size = 31232; sha = 'DE8CD99967105C9E7B8D0997806DD892DF36F7C10BABCBD4D55AD1573022838D' }
)

function Show-Set($title, $list) {
    Write-Host ("  [" + $title + "]")
    foreach ($f in $list) {
        $srcOK = Test-Path -LiteralPath $f.src
        $srcLen = if ($srcOK) { (Get-Item -LiteralPath $f.src).Length } else { 0 }
        $srcHash = if ($srcOK) { (Get-FileHash -LiteralPath $f.src -Algorithm SHA256).Hash } else { '' }
        $dstOK = Test-Path -LiteralPath $f.dst
        $dstLen = if ($dstOK) { (Get-Item -LiteralPath $f.dst).Length } else { 0 }
        $newOK = ($srcOK -and $srcLen -eq $f.size -and $srcHash -eq $f.sha)
        $dstHash = if ($dstOK) { (Get-FileHash -LiteralPath $f.dst -Algorithm SHA256).Hash } else { '' }
        $installed = ($dstOK -and $dstLen -eq $f.size -and $dstHash -eq $f.sha)
        Write-Host ("    " + (Split-Path $f.dst -Leaf).PadRight(16) + " 备份 " + $(if ($newOK) { 'OK' } else { '坏/缺' }) + " (" + $srcLen + ")   盘上 " + $(if ($installed) { '是这一套' } else { '不是' }) + " (" + $dstLen + ")")
    }
}

if ($Check) {
    Write-Host '== NotchMon 备份与当前版本核对 =='
    Show-Set 'old' $oldFiles
    Show-Set 'new' $newFiles
    $ui = @(Get-Process -Name NotchMon -ErrorAction SilentlyContinue)
    $sens = @(Get-Process -Name NotchMonSens -ErrorAction SilentlyContinue)
    Write-Host ("  进程：UI " + $ui.Count + " 个，reader " + $sens.Count + " 个")
    return
}

if (-not $To) {
    Write-Host '用法：restore.ps1 -Check | restore.ps1 -To old | restore.ps1 -To new'
    Write-Host '（不带参数不动手）'
    return
}

$files = if ($To -eq 'old') { $oldFiles } else { $newFiles }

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


