<#
  nm_agentlab.ps1 — Agent 模式的四组实验台（《Agent模式-讨论稿》8.5）

  只测量，不改主程序。默认什么都不动（-Apply 才写 EcoQoS，结束自动清掉）。

  用法：
    # A 组基线：只测前台响应 P95 + MsMpEng 增量，不碰任何进程
    .\tools\nm_agentlab.ps1 -Group A -DurationSec 180

    # 看清它把谁判进 W、谁会被降级（不动手）
    .\tools\nm_agentlab.ps1 -Group C -DryRun

    # C 组：对 W 外的 Electron 客户端上 EcoQoS（会改状态，但结束复原）
    .\tools\nm_agentlab.ps1 -Group C -Apply -DurationSec 180

  结果落在 diag\agentlab_<组>_<时间>.json，字段含义见脚本末尾。
#>
param(
    [ValidateSet('A', 'B', 'C', 'D')]
    [string]$Group = 'A',
    [int]$DurationSec = 180,
    [int]$IntervalMs = 40,
    [int]$ProbeTimeoutMs = 50,
    [int]$IdleSec = 30,
    [switch]$Apply,
    [string[]]$OnlyNames = @('Doubao.exe', 'WorkBuddy-app.exe'),
    [string[]]$OnlyTypes = @('renderer', 'utility', 'gpu'),
    [switch]$DryRun,
    [switch]$WithGpu
)

$ErrorActionPreference = 'Stop'
$Root = Split-Path -Parent $PSScriptRoot
$Diag = Join-Path $Root 'diag'
if (-not (Test-Path -LiteralPath $Diag)) { New-Item -ItemType Directory -Path $Diag -Force | Out-Null }

if (-not ('NmLab' -as [type])) {
    Add-Type -TypeDefinition @'
using System;
using System.Diagnostics;
using System.Runtime.InteropServices;

public static class NmLab
{
    [DllImport("user32.dll", SetLastError = true, CharSet = CharSet.Unicode)]
    public static extern IntPtr SendMessageTimeout(IntPtr hWnd, uint msg, IntPtr wParam, IntPtr lParam,
        uint flags, uint timeout, out IntPtr result);

    [DllImport("user32.dll")]
    public static extern IntPtr GetForegroundWindow();

    [DllImport("user32.dll")]
    public static extern uint GetWindowThreadProcessId(IntPtr hWnd, out uint pid);

    [DllImport("kernel32.dll", SetLastError = true)]
    public static extern IntPtr OpenProcess(uint access, bool inherit, uint pid);

    [DllImport("kernel32.dll")]
    public static extern bool CloseHandle(IntPtr h);

    [StructLayout(LayoutKind.Sequential)]
    public struct Ppt { public uint Version; public uint ControlMask; public uint StateMask; }

    [DllImport("kernel32.dll", SetLastError = true)]
    public static extern bool SetProcessInformation(IntPtr h, int cls, ref Ppt st, uint size);

    const int ProcessPowerThrottling = 4;
    const uint PROCESSPOWER_THROTTLING_CURRENT_VERSION = 1;
    const uint EXECUTION_SPEED = 0x1;

    // 返回 true 表示写入成功；false 附带 win32 错误码
    public static bool EcoQos(uint pid, bool on, out int err)
    {
        err = 0;
        IntPtr h = OpenProcess(0x0200 /* PROCESS_SET_INFORMATION */, false, pid); // 0x0200 = SET_INFORMATION
        if (h == IntPtr.Zero) { err = Marshal.GetLastWin32Error(); return false; }
        try
        {
            Ppt st = new Ppt();
            st.Version = PROCESSPOWER_THROTTLING_CURRENT_VERSION;
            st.ControlMask = EXECUTION_SPEED;
            st.StateMask = on ? EXECUTION_SPEED : 0u;
            bool ok = SetProcessInformation(h, ProcessPowerThrottling, ref st, (uint)Marshal.SizeOf(typeof(Ppt)));
            if (!ok) err = Marshal.GetLastWin32Error();
            return ok;
        }
        finally { CloseHandle(h); }
    }

    // 给前台窗口发 WM_NULL，返回耗时微秒；timeout=true 表示 timeoutMs 内没回
    public static int Probe(IntPtr hWnd, uint timeoutMs, out bool timeout)
    {
        IntPtr res;
        long t0 = Stopwatch.GetTimestamp();
        IntPtr r = SendMessageTimeout(hWnd, 0 /* WM_NULL */, IntPtr.Zero, IntPtr.Zero,
            0x0002 /* SMTO_ABORTIFHUNG */, timeoutMs, out res);
        long t1 = Stopwatch.GetTimestamp();
        timeout = (r == IntPtr.Zero);
        return (int)((t1 - t0) * 1000000L / Stopwatch.Frequency);
    }
}
'@
}

function Get-Procs {
    Get-CimInstance Win32_Process -Property ProcessId, ParentProcessId, Name, CommandLine |
        Select-Object ProcessId, ParentProcessId, Name, CommandLine
}

function Get-ElectronKind([string]$cmd) {
    if ($cmd -match '--type=renderer')  { return 'renderer' }
    if ($cmd -match '--type=gpu-process') { return 'gpu' }
    if ($cmd -match '--type=utility')   { return 'utility' }
    if ($cmd -match '--type=crashpad-handler') { return 'crashpad' }
    if ($cmd -match '--type=')          { return 'other' }
    return 'main'
}

function Get-CpuDelta($procs, [int]$ms) {
    $before = @{}
    foreach ($p in $procs) {
        $o = Get-Process -Id $p.ProcessId -ErrorAction SilentlyContinue
        if ($o) { $before[[int]$p.ProcessId] = $o.TotalProcessorTime.TotalSeconds }
    }
    Start-Sleep -Milliseconds $ms
    $delta = @{}
    foreach ($p in $procs) {
        if (-not $before.ContainsKey([int]$p.ProcessId)) { continue }
        $o = Get-Process -Id $p.ProcessId -ErrorAction SilentlyContinue
        if ($o) {
            $now = $o.TotalProcessorTime.TotalSeconds
            $delta[[int]$p.ProcessId] = [math]::Round($now - $before[[int]$p.ProcessId], 2)
        }
    }
    return $delta
}

# ---------- 1. 快照 + W 集合 ----------
$snap = Get-Procs
$fgHwnd = [NmLab]::GetForegroundWindow()
$fgPid = [uint32]0
if ($fgHwnd -ne [IntPtr]::Zero) { [void][NmLab]::GetWindowThreadProcessId($fgHwnd, [ref]$fgPid) }

$byPid = @{}
foreach ($p in $snap) { $byPid[[int]$p.ProcessId] = $p }

# 前台进程树：往上追父链，再往下收子
$fgTree = New-Object System.Collections.Generic.HashSet[int]
if ($fgPid -gt 0) {
    $cur = [int]$fgPid
    for ($i = 0; $i -lt 8 -and $cur -gt 0 -and $byPid.ContainsKey($cur); $i++) {
        [void]$fgTree.Add($cur)
        $cur = [int]$byPid[$cur].ParentProcessId
    }
    $children = @($snap | Where-Object { [int]$_.ParentProcessId -eq [int]$fgPid })
    # Electron 的壳窗口常归 main 所有，直属子进程就是全部对话；子进程多于 4 个时不展开，只护住自己与祖先
    if ($children.Count -le 4) { foreach ($c in $children) { [void]$fgTree.Add([int]$c.ProcessId) } }
}

# Electron 客户端：命令行里有 --type= 或已知壳名
$clientNames = @('Doubao.exe', 'WorkBuddy-app.exe', 'DoubaoVoice.exe')
$electron = @($snap | Where-Object { $clientNames -contains $_.Name -or ($_.CommandLine -and $_.CommandLine -match '--type=') })
if ($OnlyNames.Count -gt 0) { $electron = @($electron | Where-Object { $OnlyNames -contains $_.Name }) }

# 活跃 renderer：3 秒 CPU 增量前 3
$cpuDelta = Get-CpuDelta $snap 3000
$renderers = @($electron | Where-Object { Get-ElectronKind $_.CommandLine -eq 'renderer' })
$top3 = @($renderers |
    Sort-Object { if ($cpuDelta.ContainsKey([int]$_.ProcessId)) { $cpuDelta[[int]$_.ProcessId] } else { 0 } } -Descending |
    Select-Object -First 3)

$compilers = @($snap | Where-Object { $_.Name -match '^(cargo|rustc|msbuild|cl|ninja|cc1plus|ld)\.exe$' })

$W = New-Object System.Collections.Generic.HashSet[int]
foreach ($id in $fgTree) { [void]$W.Add($id) }
foreach ($p in $top3) { [void]$W.Add([int]$p.ProcessId) }
foreach ($p in $compilers) { [void]$W.Add([int]$p.ProcessId) }

# ---------- 2. 决策 ----------
# W 外候选：Electron 客户端里不在 W 的（crashpad 不做实事，跳过）
$candidates = @($electron | Where-Object {
        (-not $W.Contains([int]$_.ProcessId)) -and ((Get-ElectronKind $_.CommandLine) -in $OnlyTypes)
    })

# 闲置判据：连续 IdleSec 秒内 CPU 增量 < 0.05 s。只有 C/D 组要看这一步（要 A/B 也看就加 -IdleSec）
$idle = @()
if ($Group -in @('C', 'D') -or $DryRun) {
    if ($IdleSec -gt 3) {
        "等 $IdleSec 秒确认这些进程确实没在算…"
        $idleDelta = Get-CpuDelta $candidates ($IdleSec * 1000)
        $idle = @($candidates | Where-Object {
                $d = if ($idleDelta.ContainsKey([int]$_.ProcessId)) { $idleDelta[[int]$_.ProcessId] } else { 0 }
                $d -lt 0.05
            })
    }
}

$queueLen = 0
try { $queueLen = (Get-Counter '\System\Processor Queue Length' -ErrorAction Stop).CounterSamples[0].CookedValue } catch { $queueLen = -1 }

$cores = [Environment]::ProcessorCount
$concurrent = ($top3.Count -ge 2 -and $queueLen -gt (1.5 * $cores))

"== Agent 实验台 · $Group 组 =="
"前台窗口 pid=$fgPid  前台树 $($fgTree.Count) 个  活跃 renderer $($top3.Count) 个  编译链 $($compilers.Count) 个"
"W 集合 $($W.Count) 个：$(($W | Sort-Object) -join ',')"
"W 外 Electron $($candidates.Count) 个" + $(if ($Group -in @('C', 'D') -or $DryRun) { "（$IdleSec 秒内 CPU 增量 <0.05 s 的 $($idle.Count) 个）" } else { "（A/B 组不判闲置）" })
"队列 $queueLen / $cores 核  并发提示条件=$concurrent"

if ($DryRun) {
    "`n[DryRun] 会被上 EcoQoS 的进程："
    $idle | ForEach-Object { "  {0}({1}) type={2}" -f $_.Name, $_.ProcessId, (Get-ElectronKind $_.CommandLine) }
    "`n[DryRun] 不写任何进程状态，到此为止。"
    return
}

# ---------- 3. 应用（仅 -Apply 且 C/D 组） ----------
$applied = @()
$failed = @()
if ($Apply -and $Group -in @('C', 'D')) {
    foreach ($p in $idle) {
        $err = 0
        $ok = [NmLab]::EcoQos([uint32]$p.ProcessId, $true, [ref]$err)
        if ($ok) { $applied += [pscustomobject]@{ pid = $p.ProcessId; name = $p.Name; kind = (Get-ElectronKind $p.CommandLine) } }
        else { $failed += [pscustomobject]@{ pid = $p.ProcessId; name = $p.Name; win32 = $err } }
    }
    "上 EcoQoS 成功 $($applied.Count) 个，失败 $($failed.Count) 个（失败只计数，不重试）"
}

# ---------- 4. 前台响应 P95 ----------
# MsMpEng 的 TotalProcessorTime 普通权限读不到（Get-Process 返回空），改用性能计数器取平均
function Get-MpPct {
    try {
        $c = Get-Counter '\Process(MsMpEng)\% Processor Time' -SampleInterval 1 -MaxSamples 2 -ErrorAction Stop
        return [math]::Round(($c.CounterSamples | Measure-Object CookedValue -Average).Average, 1)
    } catch { return $null }
}
$mp0 = Get-MpPct
$gpu0 = $null
if ($WithGpu) {
    try { $gpu0 = (Get-Counter '\GPU Engine(*)\Utilization Percentage' -ErrorAction Stop).CounterSamples | Measure-Object CookedValue -Sum | Select-Object -ExpandProperty Sum } catch { $gpu0 = $null }
}

$samples = New-Object System.Collections.Generic.List[int]
$timeouts = 0
$sw = [System.Diagnostics.Stopwatch]::StartNew()
while ($sw.Elapsed.TotalSeconds -lt $DurationSec) {
    $h = [NmLab]::GetForegroundWindow()
    if ($h -ne [IntPtr]::Zero) {
        $to = $false
        $v = [NmLab]::Probe($h, [uint32]$ProbeTimeoutMs, [ref]$to)
        $samples.Add($v)
        if ($to) { $timeouts++ }
    }
    Start-Sleep -Milliseconds $IntervalMs
}
$sw.Stop()

$sorted = @($samples | Sort-Object)
$n = $sorted.Count
$p95us = if ($n -gt 0) { $sorted[[math]::Min($n - 1, [int][math]::Ceiling(0.95 * $n) - 1)] } else { -1 }
$p50us = if ($n -gt 0) { $sorted[[math]::Min($n - 1, [int][math]::Floor(0.50 * $n))] } else { -1 }
$maxus = if ($n -gt 0) { $sorted[$n - 1] } else { -1 }

$mp1 = Get-MpPct
$mpDelta = if ($mp0 -ne $null -and $mp1 -ne $null) { [math]::Round($mp1 - $mp0, 1) } else { $null }
$mpCoreSec = if ($mp0 -ne $null -and $mp1 -ne $null) { [math]::Round((($mp0 + $mp1) / 2) / 100 * $DurationSec, 1) } else { $null }
$gpu1 = $null
if ($WithGpu -and $gpu0 -ne $null) {
    try { $gpu1 = [math]::Round(((Get-Counter '\GPU Engine(*)\Utilization Percentage' -ErrorAction Stop).CounterSamples | Measure-Object CookedValue -Sum).Sum - $gpu0, 1) } catch { }
}

# ---------- 5. 复原 ----------
$restored = 0
foreach ($p in $applied) {
    $err = 0
    if ([NmLab]::EcoQos([uint32]$p.pid, $false, [ref]$err)) { $restored++ }
}

# ---------- 6. 落盘 ----------
$stamp = Get-Date -Format 'yyyyMMdd_HHmmss'
$timeoutRate = if ($n -gt 0) { [math]::Round($timeouts / $n, 3) } else { 0 }
$out = Join-Path $Diag ("agentlab_{0}_{1}.json" -f $Group, $stamp)
$result = [ordered]@{
    group         = $Group
    started       = $stamp
    duration_sec  = $DurationSec
    interval_ms   = $IntervalMs
    probe_timeout = $ProbeTimeoutMs
    samples       = $n
    timeouts      = $timeouts
    p50_us        = $p50us
    p95_us        = $p95us
    max_us        = $maxus
    p50_ms        = if ($p50us -ge 0) { [math]::Round($p50us / 1000, 2) } else { -1 }
    p95_ms        = if ($p95us -ge 0) { [math]::Round($p95us / 1000, 2) } else { -1 }
    timeout_rate  = $timeoutRate
    mspeng_avg_pct_start = $mp0
    mspeng_avg_pct_end   = $mp1
    mspeng_delta_pct     = $mpDelta
    mspeng_core_s_est    = $mpCoreSec
    gpu_delta_pct = $gpu1
    queue_len     = $queueLen
    cores         = $cores
    concurrent    = $concurrent
    w_count       = $W.Count
    w_pids        = @($W | Sort-Object)
    candidates    = $candidates.Count
    idle_count    = $idle.Count
    applied       = @($applied)
    apply_failed  = @($failed)
    restored      = $restored
    note          = 'A 组什么都不动；B 组需管理员写 Defender 排除（本脚本不写）；C/D 需 -Apply'
    only_names    = @($OnlyNames)
    only_types    = @($OnlyTypes)
    targets       = @($applied | ForEach-Object { "{0}({1}) {2}" -f $_.name, $_.pid, $_.kind })
}
$result | ConvertTo-Json -Depth 4 | Set-Content -LiteralPath $out -Encoding UTF8

""
"采样 $n 个  超时 $timeouts 个（$($timeoutRate * 100)%）"
"前台响应  P50 $($result.p50_ms) ms / P95 $($result.p95_ms) ms / 最大 $([math]::Round($maxus/1000,2)) ms"
"MsMpEng  起 $mp0% -> 终 $mp1%（Δ $mpDelta 个百分点，约 $mpCoreSec 核·秒）" + $(if ($WithGpu) { "  GPU 增量 $gpu1 %" } else { '' })
"EcoQoS 已复原 $restored 个"
"结果 -> $out"
