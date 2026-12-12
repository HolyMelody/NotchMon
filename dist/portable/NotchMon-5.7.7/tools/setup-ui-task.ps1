# 装一个「登录就起来、带管理员权限」的界面任务。
#
# 为什么界面要提权：一键优化里最见效的一步是「清待机列表」，那个系统调用要管理员权限。
# 界面提权之后，点一下就是在它自己的进程里直接清，几百毫秒到两三秒出结果，
# 不再靠计划任务去拉起一个 PowerShell 脚本（那条路从点击到脚本第一行要 28–109 秒，
# 是未签名脚本被扫 + 内存被打空时整机换页造成的，跟脚本写得好不好无关）。
#
# 只在装的时候弹一次 UAC；之后每次登录由系统静默拉起，不再弹。

param(
    [switch]$Remove,
    [switch]$Check
)

$ErrorActionPreference = 'Stop'
$taskName = 'NotchMonUI'
$exe      = Join-Path (Split-Path -Parent $PSScriptRoot) 'NotchMon.exe'

# 不是管理员就自己提权重来一遍（双击 bat 也能装）
$admin = ([Security.Principal.WindowsPrincipal][Security.Principal.WindowsIdentity]::GetCurrent()).IsInRole(
    [Security.Principal.WindowsBuiltInRole]::Administrator)
if (-not $admin -and -not $Check) {
    Write-Host "需要管理员权限，正在申请提权…" -ForegroundColor Yellow
    Start-Process powershell -Verb RunAs -ArgumentList @('-NoProfile', '-ExecutionPolicy', 'Bypass', '-File', $PSCommandPath)
    return
}

if ($Check) {
    schtasks /query /tn $taskName /fo list 2>$null | Select-String -Pattern '任务名|状态|Task To Run|要运行的任务'
    return
}

if ($Remove) {
    schtasks /delete /tn $taskName /f | Out-Null
    Write-Host "已删除 $taskName（下次登录不会再自动起界面）" -ForegroundColor Yellow
    return
}

if (-not (Test-Path $exe)) { Write-Host "找不到 $exe" -ForegroundColor Red; exit 1 }

# 1) 先建一个最简的（登录触发 + 最高权限）
schtasks /create /tn $taskName /tr "`"$exe`"" /sc onlogon /rl HIGHEST /f | Out-Null
if ($LASTEXITCODE -ne 0) { Write-Host "创建失败：$LASTEXITCODE" -ForegroundColor Red; exit $LASTEXITCODE }

# 2) 再把「电池也启动 / 无运行时限 / 并发放开」补进去（这几项只能改 XML）
$xml = schtasks /query /tn $taskName /xml | Out-String
$xml = $xml -replace '<DisallowStartIfOnBatteries>true</DisallowStartIfOnBatteries>', '<DisallowStartIfOnBatteries>false</DisallowStartIfOnBatteries>'
$xml = $xml -replace '<StopIfGoingOnBatteries>true</StopIfGoingOnBatteries>', '<StopIfGoingOnBatteries>false</StopIfGoingOnBatteries>'
if ($xml -notmatch '<ExecutionTimeLimit>PT0S</ExecutionTimeLimit>') {
    $xml = $xml -replace '<ExecutionTimeLimit>[^<]*</ExecutionTimeLimit>', '<ExecutionTimeLimit>PT0S</ExecutionTimeLimit>'
}
$xml = $xml -replace '<MultipleInstancesPolicy>IgnoreNew</MultipleInstancesPolicy>', '<MultipleInstancesPolicy>Parallel</MultipleInstancesPolicy>'

$tmp = Join-Path $env:TEMP 'notchmon_ui_task.xml'
[IO.File]::WriteAllText($tmp, $xml, [Text.Encoding]::Unicode)
schtasks /create /tn $taskName /xml $tmp /f | Out-Null
Remove-Item $tmp -ErrorAction SilentlyContinue

Write-Host "已装好 $taskName（登录触发 / 最高权限 / 无时限）" -ForegroundColor Green
Write-Host "现在起一次提权版的界面：" -ForegroundColor Green
Get-Process NotchMon -ErrorAction SilentlyContinue | Stop-Process -Force
Start-Sleep -Milliseconds 800
schtasks /run /tn $taskName | Out-Null
