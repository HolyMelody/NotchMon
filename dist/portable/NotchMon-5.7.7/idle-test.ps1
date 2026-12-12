#  单独跑 IdleScan（验收 / 调试用），不动 Optimize.ps1 主流程
#    idle-test.ps1                       观察 20 秒，只报告
#    idle-test.ps1 -ObserveSec 90        观察 90 秒，只报告
#    idle-test.ps1 -ObserveSec 90 -Apply 观察 90 秒并真动手
#    idle-test.ps1 -ObserveSec 20 -Apply -MinAgeMin 0   短命测试进程也参与分级

param(
    [int]$ObserveSec = 20,
    [switch]$Apply,
    [int]$MinAgeMin = 10
)

$ErrorActionPreference = 'Continue'
$here = Split-Path -Parent $MyInvocation.MyCommand.Path
. (Join-Path $here 'IdleScan.ps1')

$r = Invoke-IdleScan -ObserveSec $ObserveSec -MinAgeMin $MinAgeMin -Apply:$Apply
Write-Host ''
Write-Host ('A1 强关 ' + $r.A1.Count + ' · A1g 请求关闭 ' + $r.A1g.Count + ' · A2 可收 ' + $r.A2.Count + ' · B 待定 ' + $r.B.Count + ' · 白名单/活跃 ' + $r.White)
Write-Host ('可用 ' + [math]::Round($r.BeforeMB/1024,2) + ' GB → ' + [math]::Round($r.AfterMB/1024,2) + ' GB')
if ($Apply) { Write-Host ('收工作集 ' + $r.Trimmed + ' 个 · 关进程 ' + $r.Closed + ' 个（请求未退 ' + $r.CloseFail + ' 个）· 净增 ' + $r.GainMB + ' MB') }
