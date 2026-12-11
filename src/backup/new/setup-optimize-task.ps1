#  一次性把「一键优化」注册成最高权限计划任务，以后双击药丸不再弹 UAC
#
#  用法（双击 or 右键"使用 PowerShell 运行"）：
#    setup-optimize-task.ps1             注册任务 NotchMonOptimize（会弹一次 UAC，只这一次）
#    setup-optimize-task.ps1 -Remove     撤销这个任务（也要一次 UAC）
#    setup-optimize-task.ps1 -Check      只看现状，不提权、不改任何东西
#
#  为什么需要它：
#    界面进程是普通权限跑起来的（自启键在 HKCU，不弹 UAC）。脚本里唯一需要管理员的是
#    「重启 AudioSrv 收 audiodg 内存」那一步，原来每次都靠 Start-Process -Verb RunAs 重入，
#    所以每点一次优化就弹一次 UAC。改成计划任务后，任务本身以最高权限运行，
#    脚本里的 $isAdmin 直接为真，从此不再提权。
#
#  没装这个任务也不会弹 UAC：界面会退回 -NoElevate 模式（需要管理员的那一步只记日志、跳过）。

param(
    [switch]$Remove,
    [switch]$Check
)

$ErrorActionPreference = 'Continue'
$TaskName = 'NotchMonOptimize'
$Root     = Split-Path -Parent $PSCommandPath
$Script   = Join-Path $Root 'Optimize.ps1'

function AmAdmin {
    ([Security.Principal.WindowsPrincipal][Security.Principal.WindowsIdentity]::GetCurrent()).IsInRole(
        [Security.Principal.WindowsBuiltInRole]::Administrator)
}

function ShowState {
    $t = Get-ScheduledTask -TaskName $TaskName -ErrorAction SilentlyContinue
    if (-not $t) { Write-Host ('  任务 ' + $TaskName + '：不存在'); return }
    $i = Get-ScheduledTaskInfo -TaskName $TaskName -ErrorAction SilentlyContinue
    Write-Host ('  任务 ' + $TaskName + '：存在')
    Write-Host ('    运行级别: ' + $t.Principal.RunLevel + '   登录方式: ' + $t.Principal.LogonType)
    Write-Host ('    动作: ' + $t.Actions[0].Execute + ' ' + $t.Actions[0].Arguments)
    if ($i) { Write-Host ('    上次运行: ' + $i.LastRunTime + '   结果: 0x' + ('{0:X}' -f $i.LastTaskResult)) }
}

if ($Check) {
    Write-Host '== NotchMonOptimize 现状 =='
    ShowState
    exit 0
}

if (-not (AmAdmin)) {
    Write-Host '需要一次管理员授权来注册计划任务（只这一次，以后不再弹）。'
    $arg = @('-NoProfile', '-ExecutionPolicy', 'Bypass', '-File', $PSCommandPath)
    if ($Remove) { $arg += '-Remove' }
    try {
        Start-Process -FilePath 'powershell.exe' -ArgumentList $arg -Verb RunAs -Wait -ErrorAction Stop
    } catch {
        Write-Host ('  提权被取消：' + $_.Exception.Message)
        Write-Host '  没有装成任务也没关系——界面会退回 -NoElevate，绝不弹 UAC。'
    }
    exit 0
}

if ($Remove) {
    Write-Host '== 撤销 NotchMonOptimize =='
    if (Get-ScheduledTask -TaskName $TaskName -ErrorAction SilentlyContinue) {
        Unregister-ScheduledTask -TaskName $TaskName -Confirm:$false -ErrorAction SilentlyContinue
        Write-Host '  已删除'
    } else { Write-Host '  本来就没有' }
    exit 0
}

Write-Host '== 注册 NotchMonOptimize（最高权限、仅手动触发）=='
if (-not (Test-Path -LiteralPath $Script)) {
    Write-Host ('  找不到 ' + $Script + '，先确认目录再装。')
    exit 1
}

$action = New-ScheduledTaskAction -Execute 'powershell.exe' `
    -Argument ('-NoProfile -ExecutionPolicy Bypass -WindowStyle Hidden -File "' + $Script + '" -Safe -Idle -NoElevate')
$principal = New-ScheduledTaskPrincipal -UserId ($env:USERDOMAIN + '\' + $env:USERNAME) `
    -LogonType Interactive -RunLevel Highest
$settings = New-ScheduledTaskSettingsSet -AllowStartIfOnBatteries -DontStopIfGoingOnBatteries `
    -MultipleInstances IgnoreNew -ExecutionTimeLimit (New-TimeSpan -Minutes 30) `
    -StartWhenAvailable

Register-ScheduledTask -TaskName $TaskName -Action $action -Principal $principal `
    -Settings $settings -Force `
    -Description 'NotchMon 一键优化（界面双击药丸触发，最高权限运行，免 UAC）' | Out-Null

ShowState
Write-Host ''
Write-Host '以后双击药丸就走这个任务，不再出现 UAC。'
Write-Host '想撤掉：setup-optimize-task.ps1 -Remove'
