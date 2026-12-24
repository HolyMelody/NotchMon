<#
whoeats-capture.ps1 —— 卡顿归因一键采集 / 回看（只读；配套 nm.exe whoeats v3+）
用法：
  .\whoeats-capture.ps1                  采集一次（默认 4000 ms 窗口、Top 10），打印并落盘
  .\whoeats-capture.ps1 -SampleMs 2000   指定采样窗口（200–5000 ms）
  .\whoeats-capture.ps1 -Latest          回看最近一次快照
  .\whoeats-capture.ps1 -Show <文件名>   回看指定快照（json 路径或 whoeats-captures 下的文件名）
  .\whoeats-capture.ps1 -List            列出所有快照
可选：-Top 10  -NmPath <nm.exe>  -OutDir <目录>  -NoSave
说明：nm.exe 本身零写；本脚本只把 JSON / 可读文本写进脚本同级的 whoeats-captures\。
#>
[CmdletBinding()]
param(
    [int]$SampleMs = 4000,
    [int]$Top = 10,
    [string]$NmPath = '',
    [string]$OutDir = '',
    [switch]$Latest,
    [switch]$List,
    [string]$Show = '',
    [switch]$NoSave
)

$ErrorActionPreference = 'Stop'
try { [Console]::OutputEncoding = New-Object System.Text.UTF8Encoding($false) } catch { }

$scriptDir = $PSScriptRoot
if (-not $OutDir) { $OutDir = Join-Path $scriptDir 'whoeats-captures' }
if (-not $NmPath) {
    $cand = Join-Path $scriptDir 'nm.exe'
    if (Test-Path -LiteralPath $cand) { $NmPath = $cand }
    else {
        $cand2 = Join-Path (Split-Path -Parent $scriptDir) 'nm.exe'
        if (Test-Path -LiteralPath $cand2) { $NmPath = $cand2 }
        else { $NmPath = $cand }
    }
}

function Fmt-Num {
    param($v, [string]$fmt = '0.0', [string]$suffix = '')
    if ($null -eq $v) { return 'n/a' }
    try { return (([double]$v).ToString($fmt) + $suffix) } catch { return 'n/a' }
}

function Fmt-Signed {
    param($v)
    if ($null -eq $v) { return 'n/a' }
    try {
        $d = [double]$v
        if ($d -gt 0) { return ('+' + $d.ToString('0.0') + ' MB') }
        return ($d.ToString('0.0') + ' MB')
    } catch { return 'n/a' }
}

function Render-Snap {
    param($j)
    $L = New-Object System.Collections.Generic.List[string]
    $L.Add(("=== nm whoeats 快照 {0}  v{1}（只读诊断，采样 {2} ms，{3} 核，进程 {4}）===" -f $j.t, $j.version, $j.sample_ms, $j.cores, $j.procs))
    $L.Add("[一句话] " + $j.verdict.gist)
    $L.Add(("[系统] 总 {0:N2} GB · 可用 {1} MB · 待机（Normal+Reserve，优先级 0–5）{2} MB · 待机 prio0 直读 {3} MB · 空闲零页 {4} MB · 提交 {5}/{6} MB ({7}%) · 硬缺页 {8}/s · 系统 IO {9} MB/s" -f `
            ([double]$j.mem.total_mb / 1024.0), $j.mem.avail_mb, (Fmt-Num $j.mem.standby_normal_reserve_mb '0'), (Fmt-Num $j.mem.standby_prio0_mb '0.0'), (Fmt-Num $j.mem.free_zero_mb '0'), `
            $j.mem.commit_mb, $j.mem.commit_limit_mb, $j.mem.commit_pct, (Fmt-Num $j.hard_faults_per_sec '0'), (Fmt-Num $j.sys_io_mbps '0.0')))
    $L.Add(("[判据] 内存紧={0} · CPU 忙={1} · 硬缺页高={2} · 结论={3}/{4} · 元凶={5}（pid {6}，{7}={8}）" -f `
            $j.verdict.mem_tight, $j.verdict.cpu_busy, $j.verdict.hf_high, $j.verdict.code, $j.verdict.level, `
            $j.verdict.culprit.name, $j.verdict.culprit.pid, $j.verdict.culprit.metric, (Fmt-Num $j.verdict.culprit.value '0.00')))
    $L.Add("[建议] " + $j.verdict.advice)
    $L.Add("")

    $L.Add("按工作集（WS）—— 谁真占着物理内存（含近窗私有提交变化）")
    $L.Add("   #  进程                                    pid      工作集      私有提交     近窗提交Δ")
    foreach ($r in @($j.by_ws)) {
        $L.Add(("  {0,2}  {1,-36} {2,7} {3,8:N1} MB  {4,8:N1} MB  {5,12}" -f [int]$r.rank, [string]$r.name, [long]$r.pid, [double]$r.ws_mb, [double]$r.priv_mb, (Fmt-Signed $r.commit_delta_mb)))
    }
    $L.Add("")

    $L.Add("按 CPU% —— 谁在占处理器（单核归一：1 核满载=100%）")
    $L.Add("   #  进程                                    pid        CPU%    整机占比")
    foreach ($r in @($j.by_cpu)) {
        $m = 'n/a'
        if ($null -ne $r.cpu_pct) { try { $m = ([double]$r.cpu_pct / [double]$j.cores).ToString('0.0') + '%' } catch { } }
        $L.Add(("  {0,2}  {1,-36} {2,7} {3,9} {4,9}" -f [int]$r.rank, [string]$r.name, [long]$r.pid, (Fmt-Num $r.cpu_pct '0.0"%"'), $m))
    }
    $L.Add("")

    $L.Add("按 IO —— 谁在读写磁盘（采样窗口内平均，MB/s）")
    $L.Add("   #  进程                                    pid     合计MB/s        读        写   硬缺页/s")
    foreach ($r in @($j.by_io)) {
        $L.Add(("  {0,2}  {1,-36} {2,7} {3,10} {4,10} {5,10} {6,8}" -f [int]$r.rank, [string]$r.name, [long]$r.pid, (Fmt-Num $r.io_mbps '0.00'), (Fmt-Num $r.io_read_mbps '0.00'), (Fmt-Num $r.io_write_mbps '0.00'), (Fmt-Num $r.hfps '0')))
    }
    $L.Add("")

    $L.Add("按硬缺页 —— 谁在把页从磁盘往回读（HardFaultCount 增量/秒）")
    $L.Add("   #  进程                                    pid    硬缺页/s      工作集")
    foreach ($r in @($j.by_hf)) {
        $L.Add(("  {0,2}  {1,-36} {2,7} {3,9} {4,8:N1} MB" -f [int]$r.rank, [string]$r.name, [long]$r.pid, (Fmt-Num $r.hfps '0'), [double]$r.ws_mb))
    }
    $L.Add("")
    $L.Add("[口径] 只读；数据来自 NtQuerySystemInformation + GlobalMemoryStatusEx，不清内存、不裁工作集、不开句柄、不写文件、不改设置。")
    return $L
}

# ---- 列表 ----
if ($List) {
    if (-not (Test-Path -LiteralPath $OutDir)) { Write-Host ("还没有快照目录：" + $OutDir); exit 0 }
    $files = @(Get-ChildItem -LiteralPath $OutDir -Filter 'snap-*.json' | Sort-Object Name)
    if ($files.Count -eq 0) { Write-Host ("还没有快照：" + $OutDir); exit 0 }
    foreach ($f in $files) {
        try {
            $j = Get-Content -LiteralPath $f.FullName -Raw -Encoding UTF8 | ConvertFrom-Json
            Write-Host ("{0}  {1,-14} {2}" -f $j.t, $j.verdict.code, $j.verdict.gist)
        } catch { Write-Host ("{0}  (解析失败)" -f $f.Name) }
    }
    exit 0
}

# ---- 回看 ----
if ($Latest -or $Show) {
    $file = $null
    if ($Show) {
        if (Test-Path -LiteralPath $Show) { $file = (Resolve-Path -LiteralPath $Show).Path }
        elseif (Test-Path -LiteralPath (Join-Path $OutDir $Show)) { $file = (Resolve-Path -LiteralPath (Join-Path $OutDir $Show)).Path }
    }
    else {
        if (Test-Path -LiteralPath $OutDir) {
            $last = Get-ChildItem -LiteralPath $OutDir -Filter 'snap-*.json' | Sort-Object Name | Select-Object -Last 1
            if ($last) { $file = $last.FullName }
        }
    }
    if (-not $file) { Write-Host ("没有可回看的快照（目录：" + $OutDir + "）"); exit 1 }
    $j = Get-Content -LiteralPath $file -Raw -Encoding UTF8 | ConvertFrom-Json
    $lines = Render-Snap $j
    foreach ($ln in $lines) { Write-Host $ln }
    Write-Host ("[文件] " + $file)
    exit 0
}

# ---- 采集 ----
if (-not (Test-Path -LiteralPath $NmPath)) {
    Write-Host ("找不到 nm.exe：" + $NmPath + "（用 -NmPath 指定 nm.exe 路径）")
    exit 2
}
if ($SampleMs -lt 200) { $SampleMs = 200 }
if ($SampleMs -gt 5000) { $SampleMs = 5000 }
if ($Top -lt 1) { $Top = 1 }
if ($Top -gt 20) { $Top = 20 }

Write-Host ("采集卡顿归因（{0} ms 窗口，Top {1}）…… 现在可以正常用电脑，别关窗口" -f $SampleMs, $Top)
$nmArgs = @('whoeats', '--json', '--top', [string]$Top, '--sample-ms', [string]$SampleMs)
$rawLines = & $NmPath @nmArgs
$code = $LASTEXITCODE
if ($code -ne 0) { Write-Host ("nm.exe 退出码 " + $code); exit $code }
$raw = ($rawLines -join "`n")
$j = $null
try { $j = $raw | ConvertFrom-Json } catch { Write-Host "nm.exe 输出不是合法 JSON："; Write-Host $raw; exit 3 }

$lines = Render-Snap $j
foreach ($ln in $lines) { Write-Host $ln }

if (-not $NoSave) {
    if (-not (Test-Path -LiteralPath $OutDir)) { New-Item -ItemType Directory -Path $OutDir -Force | Out-Null }
    $stamp = Get-Date -Format 'yyyyMMdd-HHmmss'
    $jp = Join-Path $OutDir ("snap-" + $stamp + ".json")
    $tp = Join-Path $OutDir ("snap-" + $stamp + ".txt")
    [System.IO.File]::WriteAllText($jp, $raw, (New-Object System.Text.UTF8Encoding($false)))
    [System.IO.File]::WriteAllLines($tp, [string[]]$lines, (New-Object System.Text.UTF8Encoding($true)))
    $idx = Join-Path $OutDir 'index.tsv'
    if (-not (Test-Path -LiteralPath $idx)) {
        [System.IO.File]::WriteAllText($idx, "time`tverdict`tgist`tfile`r`n", (New-Object System.Text.UTF8Encoding($true)))
    }
    $g = ([string]$j.verdict.gist) -replace "`r|`n", ' '
    $row = "{0}`t{1}`t{2}`t{3}" -f $stamp, $j.verdict.code, $g, ("snap-" + $stamp + ".json")
    [System.IO.File]::AppendAllText($idx, $row + "`r`n", (New-Object System.Text.UTF8Encoding($true)))
    Write-Host ("[已保存] " + $jp)
    Write-Host ("[已保存] " + $tp)
    Write-Host ("[回看]   " + (Join-Path $scriptDir 'whoeats-capture.bat') + " -Latest")
}