<#
  NotchMon 体检（probe）：采本机事实，按公式生成参数起点，并给出每个值的依据。
  用法：
    powershell -NoProfile -ExecutionPolicy Bypass -File tools\nm_probe.ps1
    powershell -NoProfile -ExecutionPolicy Bypass -File tools\nm_probe.ps1 -LoadTest   # 追加 10 秒全核负载，测稳态频率
  产物：默认写 <OutDir>\params.json 与版本文件；-CandidateOnly 只生成有新阈值的版本候选
#>
param(
    [string]$OutDir = (Join-Path $PSScriptRoot '..\data'),
    [switch]$CandidateOnly,
    [switch]$LoadTest,
    [int]$LoadSeconds = 10
)

$ErrorActionPreference = 'Stop'
function Clamp([double]$v, [double]$lo, [double]$hi) { [math]::Min([math]::Max($v, $lo), $hi) }

New-Item -ItemType Directory -Force -Path $OutDir | Out-Null
$OutDir = (Resolve-Path -LiteralPath $OutDir).Path
$now = Get-Date

$cs  = Get-CimInstance Win32_ComputerSystem
$os  = Get-CimInstance Win32_OperatingSystem
$cpu = Get-CimInstance Win32_Processor | Select-Object -First 1

$ramMB          = [int][math]::Round($cs.TotalPhysicalMemory / 1MB)
$commitLimitMB  = [int][math]::Round($os.TotalVirtualMemorySize / 1KB)
$pagefileMB     = [int][math]::Max(0, $commitLimitMB - $ramMB)
$cores          = [int]$cpu.NumberOfLogicalProcessors
$maxMhz         = [int]$cpu.MaxClockSpeed
$curMhz         = [int]$cpu.CurrentClockSpeed

# 磁盘类型：SSD 才允许考虑清待机，HDD 上清待机的代价是秒级卡顿
$diskType = 'unknown'
try {
    $pd = Get-PhysicalDisk -ErrorAction Stop | Select-Object -First 1
    if ($pd.MediaType) { $diskType = [string]$pd.MediaType }
} catch { }

# 稳态频率：可选阶跃负载。没有它，只能拿"当前频率"当参考，不能当体质常数。
$steadyMhz = 0
if ($LoadTest) {
    $deadline = (Get-Date).AddSeconds($LoadSeconds)
    $jobs = 1..$cores | ForEach-Object {
        Start-Process -FilePath 'powershell.exe' -WindowStyle Hidden -ArgumentList @(
            '-NoProfile', '-Command',
            "`$t=(Get-Date).AddSeconds($LoadSeconds); while((Get-Date) -lt `$t){ `$x=0; 1..2000 | ForEach-Object { `$x += `$_ } }"
        )
    }
    Start-Sleep -Seconds ($LoadSeconds + 1)
    $steadyMhz = [int](Get-CimInstance Win32_Processor | Select-Object -First 1).CurrentClockSpeed
}

$topList = @()
if (-not $CandidateOnly) {
    # 常驻大户：只供完整手动体检参考；周更候选不采进程榜，避免把瞬时负载混进策略档案。
    $procs = Get-Process | Sort-Object PrivateMemorySize64 -Descending | Select-Object -First 8
    foreach ($p in $procs) {
        $topList += [ordered]@{
            name       = $p.ProcessName
            ws_mb      = [int][math]::Round($p.WorkingSet64 / 1MB)
            private_mb = [int][math]::Round($p.PrivateMemorySize64 / 1MB)
            foreground = [bool]($p.MainWindowHandle -ne 0)
        }
    }
}

# 参数起点：公式给形状，钳位给边界，回放给最终值
$availLow       = [int](Clamp (0.04 * $ramMB) 300 1024)
$standbyPct     = 0.08
$freePct        = 0.02
$hardFaultHigh  = 2000
$cooldownNormal = 240
$cooldownDanger = 60
$trimIdleSec    = 600
$trimWsMb       = 200
$trimMaxRound   = 5
$queueFactor    = 3
$freqFloorPct   = 70
$dpcHighPct     = 5

$version = 'p' + $now.ToString('yyyyMMddHHmmss')

$params = [ordered]@{
    param_version  = $version
    generated_at   = $now.ToString('s')
    source         = if ($LoadTest) { 'probe+loadtest' } else { 'probe' }
    locked         = @()
    machine        = [ordered]@{
        ram_mb            = $ramMB
        commit_limit_mb   = $commitLimitMB
        pagefile_mb       = $pagefileMB
        disk_type         = $diskType
        logical_cores     = $cores
        cpu_name          = [string]$cpu.Name
        max_mhz           = $maxMhz
        steady_mhz        = $steadyMhz
    }
    mem            = [ordered]@{
        avail_low_mb        = $availLow
        commit_warn_pct     = 90
        commit_danger_pct   = 95
        hardfault_high_s    = $hardFaultHigh
        standby_purge_pct   = $standbyPct
        standby_purge_mb    = [int][math]::Round($standbyPct * $ramMB)
        free_low_pct        = $freePct
        cooldown_normal_s   = $cooldownNormal
        cooldown_danger_s   = $cooldownDanger
        trim_idle_s         = $trimIdleSec
        trim_ws_mb          = $trimWsMb
        trim_max_per_round  = $trimMaxRound
    }
    cpu            = [ordered]@{
        queue_factor        = $queueFactor
        freq_floor_pct      = $freqFloorPct
        dpc_high_pct        = $dpcHighPct
        qos_candidates      = @()
        qos_never           = @('audiodg', 'csrss', 'winlogon', 'lsass', 'services', 'System', 'Memory Compression')
    }
    why            = [ordered]@{
        avail_low_mb       = 'clamp(4% RAM, 300MB, 1024MB)：低于此值新分配开始等回收'
        commit_warn_pct    = '官方文档：commit 到 90% 系统才自动扩页面文件'
        commit_danger_pct  = '留 5% 给页面文件增长与突发分配'
        hardfault_high_s   = '高于此值说明已在读盘换页，用户可感知'
        standby_purge_pct  = '待机 >= 8% RAM 且 空闲 < 2% RAM，双条件与门'
        standby_purge_mb   = '把上面的比例换算成 MB，供 NotchMon.ini [guard] 直接取整渲染（避免浮点解析）'
        cooldown_normal_s  = '>= 4 倍回弹窗（30s），相位补偿，防振荡'
        cooldown_danger_s  = '危险区允许更快响应，但仍留一个回弹观察窗'
        trim_idle_s        = '低于 10 分钟空闲的进程很可能马上被切回'
        trim_ws_mb         = '低于 200MB 的进程裁了也腾不出量'
        queue_factor       = '队列 > 3 倍逻辑核数即过度订阅，调度无解'
        freq_floor_pct     = '占用高且频率 < 70% 标称，判为功耗墙/温度墙'
        dpc_high_pct       = 'DPC+中断 > 5% 优先怀疑驱动'
    }
    top_private_mb = $topList
}

$json = $params | ConvertTo-Json -Depth 8
if (-not $CandidateOnly) {
    Set-Content -LiteralPath (Join-Path $OutDir 'params.json') -Value $json -Encoding utf8
}
$candidatePath = Join-Path $OutDir "params_$version.json"
$createdCandidate = $true
if ($CandidateOnly) {
    $keys = @('avail_low_mb', 'standby_purge_mb', 'cooldown_normal_s', 'hardfault_high_s')
    Get-ChildItem -LiteralPath $OutDir -Filter 'params_*.json' -File | ForEach-Object {
        try {
            $old = Get-Content -LiteralPath $_.FullName -Raw | ConvertFrom-Json
            $same = $true
            foreach ($key in $keys) {
                if ([int]$old.mem.$key -ne [int]$params.mem.$key) { $same = $false; break }
            }
            if ($same) { $createdCandidate = $false }
        } catch { }
    }
}
if ($createdCandidate) {
    Set-Content -LiteralPath $candidatePath -Value $json -Encoding utf8
}
Set-Content -LiteralPath (Join-Path $OutDir 'probe_last_check.txt') -Value $now.ToString('o') -Encoding ascii

# 人读输出
Write-Output ''
Write-Output '=== 体检结果 ==='
Write-Output ("CPU          : {0} / {1} 线程 / 标称 {2} MHz / 当前 {3} MHz" -f $cpu.Name, $cores, $maxMhz, $curMhz)
Write-Output ("稳态频率     : {0}" -f $(if ($steadyMhz -gt 0) { "$steadyMhz MHz（负载测试）" } else { '未测（加 -LoadTest）' }))
Write-Output ("内存         : {0} MB / commit 上限 {1} MB / 页面文件 {2} MB" -f $ramMB, $commitLimitMB, $pagefileMB)
Write-Output ("磁盘         : {0}" -f $diskType)
Write-Output ("avail_low    : {0} MB  <- clamp(4% x {1}, 300, 1024)" -f $availLow, $ramMB)
Write-Output ("commit 判据  : warn 90% / danger 95%")
Write-Output ("队列判据     : > {0} x {1} = {2}" -f $queueFactor, $cores, ($queueFactor * $cores))
Write-Output ("频率判据     : < {0}% x {1} = {2} MHz" -f $freqFloorPct, $maxMhz, [int]($maxMhz * $freqFloorPct / 100))
Write-Output ''
if (-not $CandidateOnly) {
    Write-Output '常驻大户（按私有工作集）：'
    foreach ($t in $topList) {
        Write-Output ("  {0,-16} private {1,6} MB  ws {2,6} MB  {3}" -f $t.name, $t.private_mb, $t.ws_mb, $(if ($t.foreground) { '前台' } else { '' }))
    }
} else {
    Write-Output '候选模式：未采集瞬时进程榜。'
}
Write-Output ''
if ($CandidateOnly) {
    if ($createdCandidate) {
        Write-Output ("候选参数已写入：{0}" -f $candidatePath)
    } else {
        Write-Output '本次硬件检查没有发现不同的策略阈值；未添加重复候选。'
    }
    Write-Output '当前生效 params.json 未修改；候选不会自动应用。'
} else {
    Write-Output ("参数已写入：{0}" -f (Join-Path $OutDir 'params.json'))
}
