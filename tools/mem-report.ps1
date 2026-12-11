<#
  mem-report.ps1 —— 内存账本快照 + 泄漏初筛
  用法：
    mem-report.ps1                 打一份账本，再隔 8 秒采第二次，列出“提交增长最多”的进程
    mem-report.ps1 -Sec 20         采样间隔 20 秒（找慢泄漏用）
    mem-report.ps1 -NoWait         只打账本，不做两次对比（快，1 秒内）
  输出：屏幕 + diag\mem_report.txt（追加，带时间戳）
  判读：
    - 非分页池（PoolNonpaged）持续涨 = 某个驱动在漏，poolmon / RAMMap 才能归到具体 tag
    - 某进程 Private 持续涨 = 它自己漏（本次报告的 Top 表就是干这个）
#>
param(
    [int]$Sec = 8,
    [switch]$NoWait
)

$ErrorActionPreference = 'Continue'
try { [Console]::OutputEncoding = [Text.Encoding]::UTF8 } catch {}

$Root = Split-Path -Parent $PSScriptRoot
$out  = Join-Path $Root 'diag\mem_report.txt'
if (-not (Test-Path -LiteralPath (Split-Path $out))) { New-Item -ItemType Directory -Path (Split-Path $out) -Force | Out-Null }

function Snap {
    $os = Get-CimInstance Win32_OperatingSystem
    $pf = Get-CimInstance Win32_PageFileUsage -ErrorAction SilentlyContinue
    $m  = Get-CimInstance Win32_PerfFormattedData_PerfOS_Memory
    [pscustomobject]@{
        Time       = (Get-Date).ToString('HH:mm:ss')
        TotalMB    = [int]($os.TotalVisibleMemorySize / 1KB)
        FreeMB     = [int]($os.FreePhysicalMemory / 1KB)
        CommitMB   = [int]($m.CommittedBytes / 1MB)
        LimitMB    = [int]($m.CommitLimit / 1MB)
        NonpagedMB = [int]($m.PoolNonpagedBytes / 1MB)
        PagedMB    = [int]($m.PoolPagedBytes / 1MB)
        StandbyMB  = [int](($m.StandbyCacheNormalPriorityBytes + $m.StandbyCacheReserveBytes) / 1MB)
        FreeZeroMB = [int]($m.FreeAndZeroPageListBytes / 1MB)
        PagesIn    = [int]$m.PagesInputPersec
        PfUsedMB   = if ($pf) { [int]($pf.CurrentUsage) } else { -1 }
        PfPeakMB   = if ($pf) { [int]($pf.PeakUsage) } else { -1 }
    }
}

function ProcSnap {
    $h = @{}
    foreach ($p in Get-Process -ErrorAction SilentlyContinue) {
        try { $h[$p.Id] = [pscustomobject]@{ Name = $p.ProcessName; Priv = [int64]$p.PrivateMemorySize64; WS = [int64]$p.WorkingSet64 } } catch {}
    }
    return $h
}

$lines = New-Object System.Collections.Generic.List[string]
$lines.Add("===== $((Get-Date -Format 'yyyy-MM-dd HH:mm:ss'))  mem-report =====")

$s1 = Snap
$lines.Add(('提交 {0:N1} / {1:N1} G   页面文件 已用 {2} M / 峰值 {3} M' -f ($s1.CommitMB/1024), ($s1.LimitMB/1024), $s1.PfUsedMB, $s1.PfPeakMB))
$lines.Add(('可用 {0} M / 共 {1} M   空闲+零页 {2} M   待机 {3} M' -f $s1.FreeMB, $s1.TotalMB, $s1.FreeZeroMB, $s1.StandbyMB))
$lines.Add(('内核池 非分页 {0} M · 分页 {1} M   硬缺页 {2}/s' -f $s1.NonpagedMB, $s1.PagedMB, $s1.PagesIn))

if (-not $NoWait) {
    $a = ProcSnap
    Start-Sleep -Seconds $Sec
    $b = ProcSnap
    $rows = @()
    foreach ($k in $b.Keys) {
        if ($a.ContainsKey($k)) {
            $d = [int64]$b[$k].Priv - [int64]$a[$k].Priv
            if ($d -gt 4MB) {
                $rows += [pscustomobject]@{
                    Pid = $k; Name = $b[$k].Name
                    GrowMB = [math]::Round($d / 1MB, 1)
                    NowMB  = [math]::Round($b[$k].Priv / 1MB, 0)
                    WsMB   = [math]::Round($b[$k].WS / 1MB, 0)
                }
            }
        }
    }
    $lines.Add(('--- {0} 秒内提交增长 Top（>4 MB）---' -f $Sec))
    if ($rows.Count -eq 0) { $lines.Add('   没有明显增长') }
    else {
        foreach ($r in ($rows | Sort-Object GrowMB -Descending | Select-Object -First 12)) {
            $lines.Add(('   +{0,7} M  {1,-24} pid={2,-7} 现在 {3} M / 工作集 {4} M' -f $r.GrowMB, $r.Name, $r.Pid, $r.NowMB, $r.WsMB))
        }
    }
    $s2 = Snap
    $lines.Add(('--- 池变化：非分页 {0} -> {1} M · 分页 {2} -> {3} M · 空闲 {4} -> {5} M' -f $s1.NonpagedMB, $s2.NonpagedMB, $s1.PagedMB, $s2.PagedMB, $s1.FreeZeroMB, $s2.FreeZeroMB))
}

$text = $lines -join "`r`n"
$text
Add-Content -LiteralPath $out -Value $text -Encoding UTF8
