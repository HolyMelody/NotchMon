<#
  setup-guard-task.ps1 —— 注册“守护清理”计划任务（需要管理员）
  任务名：NotchMonPurge
  动作：<程序目录>\NotchMonGuard.exe     （原生小程序，只清低优先级待机）
  触发：无（只由界面进程 schtasks /run 调起）
  身份：当前用户，HighestAvailable（跑起来带管理员令牌）
  为什么单开一条任务：主任务 NotchMonOptimize 在跑完整优化时是 IgnoreNew，
  守护的 /run 会被拒收；而且内存极紧时 PowerShell 自身起不来，必须用原生 exe。
#>
$ErrorActionPreference = 'Stop'
$Root = Split-Path -Parent $PSScriptRoot
$exe  = Join-Path $Root 'NotchMonGuard.exe'
if (-not (Test-Path -LiteralPath $exe)) { throw "缺少 $exe（先跑 build）" }

$who = "$env:USERDOMAIN\$env:USERNAME"
schtasks /delete /tn NotchMonPurge /f 2>$null | Out-Null
$args = @('/create', '/tn', 'NotchMonPurge', '/tr', ('"' + $exe + '"'),
          '/sc', 'ONCE', '/st', '00:00', '/ru', $who, '/rl', 'HIGHEST', '/f')
$p = Start-Process -FilePath schtasks.exe -ArgumentList $args -Wait -PassThru -WindowStyle Hidden
if ($p.ExitCode -ne 0) { throw "schtasks /create 失败，退出码 $($p.ExitCode)（需要管理员）" }
Write-Output "created NotchMonPurge -> $exe"
schtasks /query /tn NotchMonPurge /v /fo LIST | Select-String 'Task To Run|Run As User|Schedule Type|Status'
