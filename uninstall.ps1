#  NotchMon 卸载 / 复原
#
#  用法：
#    uninstall.ps1            移除自启、移除两个计划任务、停掉两个进程（保留全部文件与日志）
#    uninstall.ps1 -Purge     在上面基础上再删掉可再生成的东西（exe / 日志 / 状态 / diag）
#    uninstall.ps1 -DryRun    只打印将要做什么，不真动手
#
#  故意不动的东西：src\（源码与旧版备份）、Optimize.ps1、setup-optimize-task.ps1、桌面「一键优化.bat」。
#  想彻底删干净，卸载完把 D:\Wu\NotchMon 整个目录删掉即可，那一步留给人手里做。
#
#  卸载后想装回来：
#    1) 双击 NotchMon.exe（或把自启键重新加上，见脚本最后打印的命令）
#    2) schtasks /create 那条命令同样在最后打印（reader 的 NotchMonSens）
#    3) 想让「优化」不再弹 UAC，再跑一次 setup-optimize-task.ps1

param(
    [switch]$Purge,
    [switch]$DryRun
)

$ErrorActionPreference = 'Continue'
$Root     = Split-Path -Parent $PSCommandPath
$ExeUI    = Join-Path $Root 'NotchMon.exe'
$ExeSens  = Join-Path $Root 'NotchMonSens.exe'
$RunKey   = 'HKCU:\Software\Microsoft\Windows\CurrentVersion\Run'
$TaskName = 'NotchMonSens'
$TaskOpt  = 'NotchMonOptimize'

function Step([string]$s) { Write-Host ('  ' + $s) }
function Would([string]$s) { Write-Host ('  [dry] ' + $s) }

Write-Host '== NotchMon 卸载 =='
if ($DryRun) { Write-Host '  （DryRun：只打印，不动手）' }

# 1) 自启项
$cur = (Get-ItemProperty -Path $RunKey -Name 'NotchMon' -ErrorAction SilentlyContinue).NotchMon
if ($cur) {
    if ($DryRun) { Would ("删除自启项 HKCU\...\Run\NotchMon = " + $cur) }
    else {
        Remove-ItemProperty -Path $RunKey -Name 'NotchMon' -ErrorAction SilentlyContinue
        $after = (Get-ItemProperty -Path $RunKey -Name 'NotchMon' -ErrorAction SilentlyContinue).NotchMon
        Step ('自启项已删除: ' + (-not [bool]$after))
    }
} else { Step '自启项本来就不存在' }

# 2) 计划任务（reader）
$t = & schtasks.exe /query /tn $TaskName /fo LIST 2>&1
if ($LASTEXITCODE -eq 0) {
    if ($DryRun) { Would ('删除计划任务 ' + $TaskName) }
    else {
        & schtasks.exe /end /tn $TaskName 2>&1 | Out-Null
        & schtasks.exe /delete /tn $TaskName /f 2>&1 | Out-Null
        $t2 = & schtasks.exe /query /tn $TaskName /fo LIST 2>&1
        Step ('计划任务已删除: ' + ($LASTEXITCODE -ne 0))
    }
} else { Step '计划任务本来就不存在' }

# 2a) 计划任务（守护清理 NotchMonPurge：之前卸载漏删，留在这里会继续跑提权清理）
$t = & schtasks.exe /query /tn 'NotchMonPurge' /fo LIST 2>&1
if ($LASTEXITCODE -eq 0) {
    if ($DryRun) { Would '删除计划任务 NotchMonPurge' }
    else {
        & schtasks.exe /end    /tn 'NotchMonPurge' 2>&1 | Out-Null
        & schtasks.exe /delete /tn 'NotchMonPurge' /f 2>&1 | Out-Null
        $t2 = & schtasks.exe /query /tn 'NotchMonPurge' /fo LIST 2>&1
        Step ('守护任务已删除: ' + ($LASTEXITCODE -ne 0))
    }
} else { Step '守护任务本来就不存在' }

# 2b) 计划任务（免 UAC 的一键优化；删它不需要管理员，它只是自己用户的普通任务）
$t = & schtasks.exe /query /tn $TaskOpt /fo LIST 2>&1
if ($LASTEXITCODE -eq 0) {
    if ($DryRun) { Would ('删除计划任务 ' + $TaskOpt) }
    else {
        & schtasks.exe /end    /tn $TaskOpt 2>&1 | Out-Null
        & schtasks.exe /delete /tn $TaskOpt /f 2>&1 | Out-Null
        $t2 = & schtasks.exe /query /tn $TaskOpt /fo LIST 2>&1
        Step ('优化任务已删除: ' + ($LASTEXITCODE -ne 0) + '（删除后双击药丸仍可用，只是回到不弹 UAC 的静默模式）')
    }
} else { Step ('优化任务 ' + $TaskOpt + ' 本来就不存在（双击药丸走静默模式，不会弹 UAC）') }

# 2c) 计划任务（界面登录自启 NotchMonUI；由 tools\setup-ui-task.ps1 注册）
$t = & schtasks.exe /query /tn 'NotchMonUI' /fo LIST 2>&1
if ($LASTEXITCODE -eq 0) {
    if ($DryRun) { Would '删除计划任务 NotchMonUI' }
    else {
        & schtasks.exe /delete /tn 'NotchMonUI' /f 2>&1 | Out-Null
        $t2 = & schtasks.exe /query /tn 'NotchMonUI' /fo LIST 2>&1
        Step ('界面自启任务已删除: ' + ($LASTEXITCODE -ne 0))
    }
} else { Step '界面自启任务本来就不存在' }

# 3) 进程
foreach ($n in 'NotchMon', 'NotchMonSens') {
    $p = @(Get-Process -Name $n -ErrorAction SilentlyContinue)
    if ($p.Count -eq 0) { Step ("进程 " + $n + " 没在跑") ; continue }
    if ($DryRun) { Would ("结束 " + $n + " 共 " + $p.Count + " 个进程") ; continue }
    $p | Stop-Process -Force -ErrorAction SilentlyContinue
    Start-Sleep -Milliseconds 600
    Step ("进程 " + $n + " 已结束: " + (-not [bool](Get-Process -Name $n -ErrorAction SilentlyContinue)))
}

# 4) 可再生成的产物
$targets = @(
    (Join-Path $Root 'optimize.log'),
    (Join-Path $Root 'optimize.log.1'),
    (Join-Path $Root 'idlescan.log'),
    (Join-Path $Root 'idlescan.log.1'),
    (Join-Path $Root '.optstate.json'),
    (Join-Path $Root 'diag')
)
if ($Purge) {
    foreach ($f in $targets) {
        if (Test-Path -LiteralPath $f) {
            if ($DryRun) { Would ('删除 ' + $f) }
            else { Remove-Item -LiteralPath $f -Recurse -Force -ErrorAction SilentlyContinue; Step ('已删除 ' + $f) }
        }
    }
    foreach ($x in $ExeUI, $ExeSens) {
        if (Test-Path -LiteralPath $x) {
            if ($DryRun) { Would ('删除 ' + $x) }
            else { Remove-Item -LiteralPath $x -Force -ErrorAction SilentlyContinue; Step ('已删除 ' + $x) }
        }
    }
} else {
    Step '文件与日志保留（加 -Purge 才删）'
}

# 5) 现状
if (-not $DryRun) {
    $left = @(Get-Process -Name NotchMon, NotchMonSens -ErrorAction SilentlyContinue)
    Step ('残留进程数: ' + $left.Count)
    Step ('自启项: ' + $(if ((Get-ItemProperty -Path $RunKey -Name 'NotchMon' -ErrorAction SilentlyContinue).NotchMon) { '仍在' } else { '已清' }))
}

Write-Host ''
Write-Host '装回去的命令（需要时复制执行）：'
Write-Host ('  reg add "HKCU\Software\Microsoft\Windows\CurrentVersion\Run" /v NotchMon /t REG_SZ /d ' + $ExeUI + ' /f')
Write-Host ('  powershell -NoProfile -ExecutionPolicy Bypass -File "' + (Join-Path $Root 'tools\setup-ui-task.ps1') + '"   ← 重新注册 NotchMonUI 登录自启（一次 UAC）')
Write-Host ('  schtasks /create /tn NotchMonSens /tr "' + $ExeSens + '" /sc onlogon /rl highest /ru ' + $env:USERNAME + ' /f')
Write-Host '  powershell -NoProfile -ExecutionPolicy Bypass -File "D:\Wu\NotchMon\setup-optimize-task.ps1"   ← 一次 UAC，之后优化不再弹框'
Write-Host '  或直接跑 src\backup\restore.ps1 -To new 让它把两个 exe 摆回去再自己拉起'
