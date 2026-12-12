<#
  NotchMon 记录器（recorder）：固定口径采样，写 CSV，按天滚动，过期自动清理。
  用法：
    powershell -NoProfile -ExecutionPolicy Bypass -File tools\nm_record.ps1 -IntervalSec 10
    powershell -NoProfile -ExecutionPolicy Bypass -File tools\nm_record.ps1 -Iterations 12 -IntervalSec 1   # 测试用
  产物：<OutDir>\rec_yyyyMMdd.csv
#>
param(
    [int]$IntervalSec = 10,
    [int]$MaxDays = 14,
    [string]$OutDir = (Join-Path $PSScriptRoot '..\data'),
    [int]$Iterations = 0,          # 0 = 一直跑
    [int]$TopN = 10
)

$ErrorActionPreference = 'Stop'
New-Item -ItemType Directory -Force -Path $OutDir | Out-Null
$OutDir = (Resolve-Path -LiteralPath $OutDir).Path

function Val($obj, $name) {
    if ($null -eq $obj) { return $null }
    $p = $obj.PSObject.Properties[$name]
    if ($p) { return $p.Value } else { return $null }
}
function Num($v) { if ($null -eq $v) { return 0 } return [double]$v }
function Mb($v) { [int][math]::Round((Num $v) / 1MB) }

$script:lastCpu = @{}

function Sample {
    $now = Get-Date
    $dt = if ($script:lastTs) { [math]::Max((($now - $script:lastTs).TotalSeconds), 0.5) } else { [double]$IntervalSec }
    $script:lastTs = $now
    $perf = Get-CimInstance Win32_PerfFormattedData_PerfOS_Processor -ErrorAction SilentlyContinue
    $tot  = $perf | Where-Object { $_.Name -eq '_Total' } | Select-Object -First 1
    $sys  = Get-CimInstance Win32_PerfFormattedData_PerfOS_System -ErrorAction SilentlyContinue | Select-Object -First 1
    $mem  = Get-CimInstance Win32_PerfFormattedData_PerfOS_Memory -ErrorAction SilentlyContinue | Select-Object -First 1
    $os   = Get-CimInstance Win32_OperatingSystem -ErrorAction SilentlyContinue
    $cpu  = Get-CimInstance Win32_Processor -ErrorAction SilentlyContinue | Select-Object -First 1

    $commitMb = if ($os) { [int][math]::Round(($os.TotalVirtualMemorySize - $os.FreeVirtualMemory) / 1024) } else { 0 }
    $limitMb  = if ($os) { [int][math]::Round($os.TotalVirtualMemorySize / 1024) } else { 0 }
    $commitPct = if ($limitMb -gt 0) { [math]::Round($commitMb * 100 / $limitMb, 1) } else { 0 }

    # 进程增量：两次采样的 CPU 时间差 / (间隔 x 核数)，单位 %
    $cores = if ($cpu) { [int]$cpu.NumberOfLogicalProcessors } else { 1 }
    $top = @()
    $procs = Get-Process -ErrorAction SilentlyContinue | Sort-Object PrivateMemorySize64 -Descending | Select-Object -First $TopN
    foreach ($p in $procs) {
        $cur = 0.0
        try { $cur = $p.TotalProcessorTime.TotalSeconds } catch { }
        $key = "$($p.Id)"
        $delta = 0.0
        if ($script:lastCpu.ContainsKey($key)) {
            $delta = ($cur - $script:lastCpu[$key]) / ([math]::Max($dt, 0.5) * $cores) * 100
            if ($delta -lt 0) { $delta = 0 }
        }
        $script:lastCpu[$key] = $cur
        $top += [pscustomobject]@{
            name  = $p.ProcessName
            pid   = $p.Id
            cpu   = [math]::Round($delta, 1)
            priv  = [int][math]::Round($p.PrivateMemorySize64 / 1MB)
            front = [bool]($p.MainWindowHandle -ne 0)
        }
    }

    # 用本拍快照替换上一拍，供下次求差
    $newCpu = @{}
    foreach ($p in $procs) { try { $newCpu["$($p.Id)"] = $p.TotalProcessorTime.TotalSeconds } catch { } }
    $script:lastCpu = $newCpu

    $topStr = ($top | Sort-Object cpu -Descending | Select-Object -First 5 |
        ForEach-Object { "$($_.name):$($_.cpu)" }) -join '|'

    [pscustomobject]@{
        ts            = (Get-Date).ToString('s')
        avail_mb      = [int](Val $mem 'AvailableMBytes')
        commit_mb     = $commitMb
        commit_limit  = $limitMb
        commit_pct    = $commitPct
        hardfault_s   = [int](Num (Val $mem 'PagesInputPerSec'))
        pagesout_s    = [int](Num (Val $mem 'PagesOutputPerSec'))
        nonpaged_mb   = (Mb (Val $mem 'PoolNonpagedBytes'))
        pagedpool_mb  = (Mb (Val $mem 'PoolPagedBytes'))
        filecache_mb  = (Mb (Val $mem 'CacheBytes'))
        modified_mb   = (Mb (Val $mem 'ModifiedPageListBytes'))
        standby_mb    = (Mb (Val $mem 'StandbyCacheNormalPriorityBytes'))
        cpu_pct       = [int](Val $tot 'PercentProcessorTime')
        priv_pct      = [int](Val $tot 'PercentPrivilegedTime')
        dpc_pct       = [math]::Round([double](Val $tot 'PercentDPCTime'), 1)
        intr_pct      = [math]::Round([double](Val $tot 'PercentInterruptTime'), 1)
        freq_mhz      = [int](Val $cpu 'CurrentClockSpeed')
        max_mhz       = [int](Val $cpu 'MaxClockSpeed')
        queue_len     = [int](Val $sys 'ProcessorQueueLength')
        top_cpu       = $topStr
        action        = ''
        revoked       = 0
    }
}

$n = 0
Write-Output ("记录器启动：间隔 {0}s，保留 {1} 天，目录 {2}" -f $IntervalSec, $MaxDays, $OutDir)

while ($true) {
    $t0 = Get-Date
    $row = Sample
    $csv = Join-Path $OutDir ("rec_{0}.csv" -f (Get-Date).ToString('yyyyMMdd'))
    $exists = Test-Path -LiteralPath $csv
    if ($exists) {
        $row | Export-Csv -LiteralPath $csv -Append -NoTypeInformation -Encoding utf8
    } else {
        $row | Export-Csv -LiteralPath $csv -NoTypeInformation -Encoding utf8
    }
    $n++
    Write-Output ("[{0}] avail {1}MB commit {2}% cpu {3}% freq {4}MHz queue {5}" -f `
        $row.ts, $row.avail_mb, $row.commit_pct, $row.cpu_pct, $row.freq_mhz, $row.queue_len)

    Get-ChildItem -LiteralPath $OutDir -Filter 'rec_*.csv' |
        Where-Object { $_.LastWriteTime -lt (Get-Date).AddDays(-$MaxDays) } |
        Remove-Item -Force -ErrorAction SilentlyContinue

    if ($Iterations -gt 0 -and $n -ge $Iterations) { break }

    # 定周期：采样本身约 6 秒，必须从间隔里扣掉，否则周期会漂
    $elapsed = ((Get-Date) - $t0).TotalSeconds
    $sleep = [math]::Max(0, $IntervalSec - $elapsed)
    if ($sleep -gt 0) { Start-Sleep -Seconds ([int][math]::Ceiling($sleep)) }
}
Write-Output ("完成：共 {0} 条" -f $n)
