<#
  NotchMon 回放器（replay）：在历史样本上跑候选参数，输出触发/回弹/真救（内存）与触发/改善/撤销（CPU）。
  它等价于离线仿真：不改现场，只算"如果当时用这套参数，会发生什么"。
  用法：
    powershell -NoProfile -ExecutionPolicy Bypass -File tools\nm_replay.ps1
    powershell -NoProfile -ExecutionPolicy Bypass -File tools\nm_replay.ps1 -Csv data\rec_20261212.csv -WindowSec 30
  产物：<OutDir>\replay_suggest.json（带 source=replay 的新参数版本）
#>
param(
    [string]$Csv = '',
    [string]$ParamsFile = (Join-Path $PSScriptRoot '..\data\params.json'),
    [string]$OutDir = (Join-Path $PSScriptRoot '..\data'),
    [int]$WindowSec = 30,
    [double]$ReboundTol = 0.10,
    [int]$CooldownSec = 240
)

$ErrorActionPreference = 'Stop'
New-Item -ItemType Directory -Force -Path $OutDir | Out-Null
$OutDir = (Resolve-Path -LiteralPath $OutDir).Path

if (-not $Csv) {
    $Csv = (Get-ChildItem -LiteralPath $OutDir -Filter 'rec_*.csv' |
        Sort-Object LastWriteTime -Descending | Select-Object -First 1).FullName
}
if (-not (Test-Path -LiteralPath $Csv)) { throw "找不到记录文件：$Csv" }
if (-not (Test-Path -LiteralPath $ParamsFile)) { throw "找不到参数文件：$ParamsFile" }

$P = Get-Content -LiteralPath $ParamsFile -Raw | ConvertFrom-Json
$rows = Import-Csv -LiteralPath $Csv
if ($rows.Count -lt 5) { Write-Output "样本太少（$($rows.Count) 条），回放无意义。先跑记录器。"; exit 0 }

# 时间轴
$t = @()
foreach ($r in $rows) { $t += [datetime]$r.ts }

function RowAt([int]$i, [int]$sec) {
    $target = $t[$i].AddSeconds($sec)
    for ($j = $i + 1; $j -lt $rows.Count; $j++) {
        if ($t[$j] -ge $target) { return $j }
    }
    return -1
}

$cores   = [double]$P.machine.logical_cores
$availLow = [double]$P.mem.avail_low_mb
$hardHigh = [double]$P.mem.hardfault_high_s
$cWarn    = [double]$P.mem.commit_warn_pct
$cDanger  = [double]$P.mem.commit_danger_pct
$qFactor  = [double]$P.cpu.queue_factor
$freqFloor= [double]$P.cpu.freq_floor_pct / 100

# ---------- 内存环 ----------
$memTrig = 0; $memRebound = 0; $memSave = 0
$lastAction = [datetime]::MinValue
$streak = 0

for ($i = 0; $i -lt $rows.Count; $i++) {
    $r = $rows[$i]
    $avail = [double]$r.avail_mb
    $hf    = [double]$r.hardfault_s
    $cpct  = [double]$r.commit_pct

    if ($hf -ge $hardHigh) { $streak++ } else { $streak = 0 }

    $danger = ($cpct -ge $cDanger)
    $normal = (($avail -lt $availLow) -and ($streak -ge 3) -and ($cpct -ge $cWarn))
    $cool   = if ($danger) { 60 } else { $CooldownSec }

    if (-not ($danger -or $normal)) { continue }
    if (($t[$i] - $lastAction).TotalSeconds -lt $cool) { continue }

    $j = RowAt $i $WindowSec
    if ($j -lt 0) { continue }

    $after = [double]$rows[$j].avail_mb
    $memTrig++
    $lastAction = $t[$i]

    # 24.3 的互斥规则：先判"是否越过阈值"，越过的只算真救；未越过的才可能算回弹。
    # 不加这一步，"600 -> 660"（正好 +10% 且正好 >= 647）会同时落进两个类，回弹率虚高。
    $crossed = ($after -ge $availLow)
    $improve = (($after - $avail) -ge (0.10 * [math]::Max($avail, 1)))
    $band    = ([math]::Abs($after - $avail) -le ($ReboundTol * [math]::Max($avail, 1)))
    if ($crossed) { if ($improve) { $memSave++ } }
    elseif ($band) { $memRebound++ }
}

# ---------- CPU 环 ----------
$cpuTrig = 0; $cpuImprove = 0; $cpuRevoked = 0
$lastCpuAction = [datetime]::MinValue
$qStreak = 0; $fStreak = 0

for ($i = 0; $i -lt $rows.Count; $i++) {
    $r = $rows[$i]
    $q  = [double]$r.queue_len
    $cp = [double]$r.cpu_pct
    $f  = [double]$r.freq_mhz
    $mx = [double]$r.max_mhz

    if ($q -gt ($qFactor * $cores)) { $qStreak++ } else { $qStreak = 0 }
    if (($cp -ge 85) -and ($mx -gt 0) -and (($f / $mx) -lt $freqFloor)) { $fStreak++ } else { $fStreak = 0 }

    if (-not (($qStreak -ge 3) -or ($fStreak -ge 3))) { continue }
    if (($t[$i] - $lastCpuAction).TotalSeconds -lt $CooldownSec) { continue }

    $j = RowAt $i $WindowSec
    if ($j -lt 0) { continue }

    $cpuTrig++
    $lastCpuAction = $t[$i]
    $afterQ = [double]$rows[$j].queue_len
    if ($afterQ -le ($qFactor * $cores)) { $cpuImprove++ }
    for ($k = $i; $k -le $j; $k++) { $cpuRevoked += [int]$rows[$k].revoked }
}

# ---------- 汇总 ----------
$memReboundRate = if ($memTrig -gt 0) { [math]::Round($memRebound / $memTrig, 3) } else { 0 }
$memSaveRate    = if ($memTrig -gt 0) { [math]::Round($memSave / $memTrig, 3) } else { 0 }
$cpuImproveRate = if ($cpuTrig -gt 0) { [math]::Round($cpuImprove / $cpuTrig, 3) } else { 0 }

Write-Output ''
Write-Output '=== 回放结果 ==='
Write-Output ("样本        : {0} 条，{1} -> {2}" -f $rows.Count, $t[0], $t[-1])
Write-Output ("内存环      : 触发 {0} / 回弹 {1} ({2}) / 真救 {3} ({4})" -f $memTrig, $memRebound, $memReboundRate, $memSave, $memSaveRate)
Write-Output ("CPU 环      : 触发 {0} / 改善 {1} ({2}) / 撤销 {3}" -f $cpuTrig, $cpuImprove, $cpuImproveRate, $cpuRevoked)

# 调参：幅度 <= 15%，方向由指标决定
$why = @()
$newAvail = $availLow
if ($memTrig -gt 0 -and $memReboundRate -gt 0.6) {
    $newAvail = [math]::Round($availLow * 0.9)
    $why += "回弹率 $memReboundRate 偏高：动作多为白做，avail_low 下调 10% 以少触发"
} elseif ($memTrig -gt 0 -and $memSaveRate -gt 0.8 -and $memTrig -lt 3) {
    $newAvail = [math]::Round($availLow * 1.05)
    $why += "真救率 $memSaveRate 高且触发偏少：avail_low 上调 5% 以早介入"
} else {
    $why += '样本不足以支持调参，参数保持不变'
}
if ($memTrig -gt 12) { $why += "触发 $memTrig 次偏密，建议冷却从 $CooldownSec 提到 360s" }

$suggest = [ordered]@{
    param_version = 'p' + (Get-Date).ToString('yyyyMMddHHmmss')
    generated_at  = (Get-Date).ToString('s')
    source        = 'replay'
    based_on      = (Split-Path $Csv -Leaf)
    samples       = $rows.Count
    metrics       = [ordered]@{
        mem_trigger  = $memTrig
        mem_rebound  = $memRebound
        mem_rebound_rate = $memReboundRate
        mem_true_save = $memSave
        mem_true_save_rate = $memSaveRate
        cpu_trigger  = $cpuTrig
        cpu_improve  = $cpuImprove
        cpu_improve_rate = $cpuImproveRate
        cpu_revoked  = $cpuRevoked
    }
    change        = [ordered]@{ avail_low_mb = $newAvail; cooldown_normal_s = $(if ($memTrig -gt 12) { 360 } else { $CooldownSec }) }
    why           = $why
}
$out = Join-Path $OutDir 'replay_suggest.json'
($suggest | ConvertTo-Json -Depth 6) | Set-Content -LiteralPath $out -Encoding utf8
Write-Output ''
Write-Output ("建议已写入：{0}" -f $out)
foreach ($w in $why) { Write-Output ("  - {0}" -f $w) }
