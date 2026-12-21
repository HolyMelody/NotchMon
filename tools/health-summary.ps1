#requires -Version 7
<#
  health-summary.ps1 —— 7 天长跑健康汇总（只读生产文件）

  读取：
    <Root>\diag\ui.log          界面 / 采样线程 / 看门狗记录
    <Root>\data\samples.csv      样本账本（t,avail,standby,free,hardfault,commit,cpu,queue,scen）
    <Root>\diag\guard.log        守护 / 情境 / 配置记录
    <Root>\nm.exe status --json  当次状态（温度、守护、快照年龄）

  参数：
    -Root         安装根目录，默认 D:\Wu\NotchMon
    -UiLog        覆盖 ui.log 路径
    -SamplesCsv   覆盖 samples.csv 路径
    -OutFile      汇总落盘路径；缺省只写 stdout，不写生产目录

  口径说明：
    samples.csv 与 ui.log 均无温度列 / 温度记录，历史温度序列无法从这两份归档计算；
    快照年龄与进程自耗 CPU 同样不在归档字段内，相关项按 n/a 注明依据。
#>
[CmdletBinding()]
param(
    [string]$Root = 'D:\Wu\NotchMon',
    [string]$UiLog,
    [string]$SamplesCsv,
    [string]$OutFile
)

$ErrorActionPreference = 'Continue'

if (-not $UiLog)     { $UiLog = Join-Path $Root 'diag\ui.log' }
if (-not $SamplesCsv) { $SamplesCsv = Join-Path $Root 'data\samples.csv' }
$GuardLog = Join-Path $Root 'diag\guard.log'
$NmExe    = Join-Path $Root 'nm.exe'

# ---------- 读取 ----------
$uiLines = @()
if (Test-Path -LiteralPath $UiLog) {
    $uiLines = @(Get-Content -LiteralPath $UiLog -Encoding UTF8)
}

$samples = @()
if (Test-Path -LiteralPath $SamplesCsv) {
    $samples = @(Import-Csv -LiteralPath $SamplesCsv)
}

$guardLines = @()
if (Test-Path -LiteralPath $GuardLog) {
    $guardLines = @(Get-Content -LiteralPath $GuardLog -Encoding UTF8)
}

# ---------- 正则取数 ----------
function Get-MatchesMs {
    param([string[]]$Lines, [string]$Pattern)
    $vals = New-Object System.Collections.Generic.List[double]
    foreach ($l in $Lines) {
        foreach ($m in [regex]::Matches($l, $Pattern)) {
            $vals.Add([double]$m.Groups[1].Value)
        }
    }
    return ,$vals
}

$stallMs      = Get-MatchesMs -Lines $uiLines -Pattern 'ui stall: (\d+) ms'
$recoveredMs  = Get-MatchesMs -Lines $uiLines -Pattern 'ui: recovered after (\d+) ms'
$samplerMs    = Get-MatchesMs -Lines $uiLines -Pattern 'slow sampler (\d+) ms'
$sampleMs      = Get-MatchesMs -Lines $uiLines -Pattern 'slow sample (\d+) ms（量机器 (\d+) · 落盘 (\d+)'
$tickbreakMs  = Get-MatchesMs -Lines $uiLines -Pattern 'slow tickbreak (\d+) ms'
$timer12Ms     = Get-MatchesMs -Lines $uiLines -Pattern 'slow timer12 (\d+) ms'
$watchdogMs   = Get-MatchesMs -Lines $uiLines -Pattern 'watchdog delayed (\d+) ms'

$slowMsgLines = @()
foreach ($l in $uiLines) {
    if ($l -match 'slow msg (0x[0-9A-Fa-f]+) (\d+) ms') {
        $slowMsgLines += [pscustomobject]@{ Msg = $Matches[1]; Ms = [double]$Matches[2] }
    }
}

function Max-Of {
    param([System.Collections.Generic.List[double]]$Vals)
    if (-not $Vals -or $Vals.Count -eq 0) { return $null }
    return ($Vals | Measure-Object -Maximum).Maximum
}

# ---------- 样本时间范围与缺口 ----------
$tValues = @()
foreach ($s in $samples) {
    $tv = 0.0
    if ([double]::TryParse($s.t, [ref]$tv)) { $tValues += $tv }
}
$tValues = @($tValues | Sort-Object)

$gapCount = 0
$maxGap = 0.0
if ($tValues.Count -ge 2) {
    for ($i = 1; $i -lt $tValues.Count; $i++) {
        $gap = $tValues[$i] - $tValues[$i - 1]
        if ($gap -gt 60) { $gapCount++ }
        if ($gap -gt $maxGap) { $maxGap = $gap }
    }
}

# ---------- 守护状态 ----------
$guardOnLines = @($uiLines | Where-Object { $_ -match 'guard: on=' })
$guardOnValues = @()
foreach ($l in $guardOnLines) {
    if ($l -match 'guard: on=(\d+)') { $guardOnValues += $Matches[1] }
}
$pauseCount = @($guardLines | Where-Object { $_ -match '守护暂停' }).Count
$configLines    = @($guardLines | Where-Object { $_ -match '配置 \|' })
$configIniLines = @($guardLines | Where-Object { $_ -match '配置 \| ini \|' })

# ---------- 当次状态（nm.exe status --json） ----------
$status = $null
$statusErr = $null
if (Test-Path -LiteralPath $NmExe) {
    try {
        $raw = & $NmExe status --json 2>$null
        $status = $raw | ConvertFrom-Json
    } catch {
        $statusErr = $_.Exception.Message
    }
} else {
    $statusErr = "未找到 $NmExe"
}

# ---------- 汇总文本 ----------
$out = New-Object System.Collections.Generic.List[string]

function Add-Line([string]$Line) { $out.Add($Line) }

Add-Line '==== NotchMon 长跑健康汇总 ===='
Add-Line ("生成时间 : " + (Get-Date -Format 'yyyy-MM-dd HH:mm:ss'))
Add-Line ("ui.log   : " + $uiLines.Count + " 行  (" + $UiLog + ")")
Add-Line ("samples  : " + $samples.Count + " 行  (" + $SamplesCsv + ")")
Add-Line ("guard.log: " + $guardLines.Count + " 行  (" + $GuardLog + ")")
Add-Line ''

# 1. 时间范围
Add-Line '## 1. 样本时间范围'
if ($tValues.Count -ge 2) {
    $first = [DateTimeOffset]::FromUnixTimeSeconds($tValues[0]).LocalDateTime
    $last  = [DateTimeOffset]::FromUnixTimeSeconds($tValues[-1]).LocalDateTime
    $span  = [TimeSpan]::FromSeconds($tValues[-1] - $tValues[0])
    Add-Line ("  起始 : " + $first.ToString('yyyy-MM-dd HH:mm:ss'))
    Add-Line ("  结束 : " + $last.ToString('yyyy-MM-dd HH:mm:ss'))
    Add-Line ("  跨度 : " + $span.ToString('d\.hh\:mm\:ss'))
} else {
    Add-Line '  样本不足，无法计算时间范围。'
}
Add-Line '  依据：samples.csv 列 t（Unix 秒），排序后取首末值。'
Add-Line ''

# 2. UI 卡顿
Add-Line '## 2. UI 卡顿（ui.log）'
Add-Line ("  ui stall 次数 : " + $stallMs.Count + "    最大: " + (Max-Of $stallMs) + " ms")
Add-Line ("  恢复耗时次数 : " + $recoveredMs.Count + "    最大: " + (Max-Of $recoveredMs) + " ms")
Add-Line '  依据：关键字 `ui stall: (\d+) ms`、`ui: recovered after (\d+) ms`；stall 即界面线程被阻塞时长。'
Add-Line ''

# 3. 慢采样与节拍
Add-Line '## 3. 慢采样与节拍（ui.log）'
$bLow  = @($samplerMs | Where-Object { $_ -lt 1000 }).Count
$bMid  = @($samplerMs | Where-Object { $_ -ge 1000 -and $_ -lt 3000 }).Count
$bHigh = @($samplerMs | Where-Object { $_ -ge 3000 }).Count
Add-Line ("  slow sampler 分桶 : <1 s = " + $bLow + "  ·  1–3 s = " + $bMid + "  ·  ≥3 s = " + $bHigh)
Add-Line ("  slow sampler 最大 : " + (Max-Of $samplerMs) + " ms")
Add-Line ("  slow sample  最大 : " + (Max-Of $sampleMs) + " ms")
Add-Line ("  slow tickbreak 最大: " + (Max-Of $tickbreakMs) + " ms")
Add-Line ("  slow timer12  最大: " + (Max-Of $timer12Ms) + " ms")
Add-Line ("  watchdog delayed 次数: " + $watchdogMs.Count + "    最大: " + (Max-Of $watchdogMs) + " ms")
Add-Line ("  slow msg 次数       : " + $slowMsgLines.Count)
if ($slowMsgLines.Count -gt 0) {
    $top = $slowMsgLines | Sort-Object Ms -Descending | Select-Object -First 3
    foreach ($m in $top) { Add-Line ("    - " + $m.Msg + "  " + $m.Ms + " ms") }
}
Add-Line '  依据：`slow sampler (\d+) ms`、`slow sample (\d+) ms（量机器 … · 落盘 …）`、`slow tickbreak (\d+) ms`、'
Add-Line '        `slow timer12 (\d+) ms`、`watchdog delayed (\d+) ms`、`slow msg (0x…) (\d+) ms`。'
Add-Line ''

# 4. 快照年龄
Add-Line '## 4. 快照年龄'
if ($status -and $status.snapshot_age_ms -ne $null) {
    Add-Line ("  当次快照年龄: " + $status.snapshot_age_ms + " ms（nm status --json 字段 snapshot_age_ms）")
} else {
    Add-Line '  当次快照年龄: n/a（未取到 nm status --json）'
}
Add-Line '  归档口径：samples.csv 无 age 列；ui.log 不记录账本快照年龄（仅有 idle hist 的 age=Ns 一类，与账本快照无关）。'
Add-Line '  因此历史快照年龄序列无法从这两份归档计算，此处只保留当次值。'
Add-Line ''

# 5. 自耗 CPU
Add-Line '## 5. 进程自耗 CPU'
Add-Line '  n/a。samples.csv 表头为 t,avail,standby,free,hardfault,commit,cpu,queue,scen，其中 cpu 是宿主 CPU 百分比，'
Add-Line '  没有进程自耗 CPU 列；ui.log 也不记录自耗 CPU。归档口径内无法计算界面 / 传感器进程的自占用。'
Add-Line ''

# 6. 温度
Add-Line '## 6. 温度（历史序列 + 当次状态）'
Add-Line '  历史温度序列: n/a。samples.csv 无温度列，ui.log 无温度记录，无法计算温度缺失分钟数或历史曲线；'
Add-Line '  不依据归档外的信息补造温度历史。'
if ($status) {
    $tempOk = $status.temp_ok
    $tempC  = $status.temp_c
    $src    = $status.temp_source
    $errCode = $status.temp_err_code
    $errReason = $status.temp_err_reason
    Add-Line ("  当次 temp_ok       : " + $tempOk)
    Add-Line ("  当次 temp_c        : " + $tempC)
    Add-Line ("  当次 temp_source   : " + $src)
    Add-Line ("  当次 temp_err_code : " + $errCode)
    Add-Line ("  当次 temp_err_reason: " + $errReason)
} else {
    Add-Line ("  当次状态未取到: " + $statusErr)
}
Add-Line ''

# 7. 样本缺口
Add-Line '## 7. samples.csv 缺口'
Add-Line ("  样本行数       : " + $samples.Count)
Add-Line ("  相邻 t 差 >60 s: " + $gapCount + " 次")
Add-Line ("  最大空档       : " + $maxGap + " 秒")
Add-Line '  依据：t 排序后逐对求差；缺口 >60 s 视为采样中断或停机。'
Add-Line ''

# 8. 守护状态
Add-Line '## 8. 守护状态'
Add-Line ("  ui.log `guard: on=` 出现次数: " + $guardOnLines.Count + "    取值: " + ($guardOnValues -join ', '))
Add-Line ("  guard.log `守护暂停` 出现次数: " + $pauseCount)
if ($configIniLines.Count -gt 0) {
    Add-Line ("  配置行样例: " + $configIniLines[0])
} elseif ($configLines.Count -gt 0) {
    Add-Line ("  配置行样例: " + $configLines[0])
}
if ($status -and $status.guard) {
    Add-Line ("  当次 guard.on   : " + $status.guard.on)
    Add-Line ("  当次 guard.state: " + $status.guard.state)
    Add-Line ("  阈值: 可用<" + $status.guard.avail_below_mb + "M 且 硬缺页>" + $status.guard.pages_in_above +
             "/s 连续 3 拍，待机>" + $status.guard.standby_above_mb + "M，冷却 " + $status.guard.cooldown_s + " 秒")
}
Add-Line ''

# 9. 判读提示
Add-Line '## 9. 判读提示'
Add-Line '  - ui stall 出现 ≥3000 ms：记一次明显卡顿，结合慢采样条目看是否整机换页。'
Add-Line '  - slow sampler ≥3 s：关注条目；结合 samples.csv 的 hardfault、queue 判断压力来源。'
Add-Line '  - watchdog delayed / slow msg 反复出现：看门狗节拍与消息处理变慢，记录情境与占用最高进程。'
Add-Line '  - 守护暂停（state=paused）为安全闸关闭的设计状态：只观测、只读，不做内存动作；面板与账本照常。'
Add-Line '  - 温度当次值异常：对照 troubleshooting.md 第 1 节错误码表定位。'

# ---------- 输出 ----------
$text = $out -join [Environment]::NewLine
if ($OutFile) {
    [IO.File]::WriteAllText($OutFile, $text, (New-Object System.Text.UTF8Encoding($false)))
}
Write-Output $text
