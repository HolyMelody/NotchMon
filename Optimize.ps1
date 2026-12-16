<#
  Optimize.ps1 —— NotchMon 一键优化
  用法：
    Optimize.ps1               当前暂停：只提示未执行动作后退出（参数契约保留）
    Optimize.ps1 -Safe         参数保留；当前暂停清理/进程动作
    Optimize.ps1 -Aggressive   参数保留；当前暂停清理/进程动作
    Optimize.ps1 -Full         参数保留；当前暂停深度扫描与动作

  内部参数 -ServiceStep / -ResultFile 只给"提权重入"用，请不要手工传。
  幂等：重复执行不会重复动手（同一动作 10 分钟内不重做），单步失败不中断后续。
  日志：<程序目录>\optimize.log
#>
param(
    [switch]$Safe,
    [switch]$Aggressive,
    [switch]$Full,
    [switch]$NoElevate,          # 由界面双击调用时加：需要管理员的步骤只记一笔跳过，绝不弹 UAC
    [switch]$Idle,               # 追加一轮空闲扫描（观察→收工作集→只关无窗口的真闲进程）
    [int]$ObserveSec = 90,       # 空闲扫描的观察时长，10–180 秒
    [switch]$NoPurge,            # 不想要“清 standby 待机内存”就加这个（默认在管理员身份下会做）
    [string]$ServiceStep = '',
    [string]$ResultFile  = '',
    [switch]$SelfCheck          # 只做安全自检（扫自己有没有停/重启系统服务的语句），然后退出
)

$ErrorActionPreference = 'Continue'

$Root      = Split-Path -Parent $PSCommandPath
$LogPath   = Join-Path $Root 'optimize.log'
$StatePath = Join-Path $Root '.optstate.json'
$script:AvailExe = Join-Path $Root 'NotchMon.exe'   # --avail 原生取可用内存，见 FreeMB
$COOLDOWN  = 600          # 秒；同一动作 10 分钟内不重复，保证连点两次不折腾

# 排查用：目录里放一个 diag\trace_on 文件，就会把每一步写进 diag\task_trace.txt（平时不写，零负担）
$script:traceOn = (Test-Path -LiteralPath (Join-Path $Root 'diag\trace_on'))
$script:SwAll   = [Diagnostics.Stopwatch]::StartNew()   # 计时器从脚本第一条语句就开始跑，能看清“进脚本之前”又花了多久
function Trace([string]$m) {
    if ($script:traceOn) {
        Add-Content -LiteralPath (Join-Path $Root 'diag\task_trace.txt') -Value ((Get-Date -Format 'HH:mm:ss.fff') + '  ' + $m) -ErrorAction SilentlyContinue
    }
}

# 日志轮转：超过 512 KB 就把上一份改名成 optimize.log.1（只留一份老账，不无限长大）
if ((Test-Path -LiteralPath $LogPath) -and ((Get-Item -LiteralPath $LogPath).Length -gt 512KB)) {
    Move-Item -LiteralPath $LogPath -Destination ($LogPath + '.1') -Force -ErrorAction SilentlyContinue
}

$script:rec   = @()
$script:notes = @()

# ---------------- 基础 ----------------
# 活体信号：界面只看这个文件的写入时间。schtasks /run 回 0 不代表脚本真的跑起来了
# （任务里卡着一个没退出来的旧实例时它照样回 0，界面就只能干等），所以脚本一进门先写它。
function Write-State([string]$phase) {
    try {
        Set-Content -LiteralPath (Join-Path $Root 'optimize_state.txt') `
            -Value ('{0}|{1}|{2}' -f $phase, (Get-Date -Format 'yyyy-MM-dd HH:mm:ss'), $PID) `
            -Encoding UTF8 -ErrorAction Stop
    } catch { }
}
# start 标记在自检分支之后写：-SelfCheck 只是体检，不该留下「跑起来了」的信号

function LogLine([string]$s) {
    # [+Ns] = 从脚本进入算起已经过了多少秒；以后看日志就知道慢在哪一段，不用靠猜
    $el = [int]$script:SwAll.Elapsed.TotalSeconds
    $line = ('{0}  [+{1,4}s] {2}' -f (Get-Date -Format 'yyyy-MM-dd HH:mm:ss'), $el, $s)
    Add-Content -LiteralPath $LogPath -Value $line -Encoding UTF8 -ErrorAction SilentlyContinue
}

# 某一步的耗时：只在 trace 打开时写文件（平时就是一次 Test-Path，忽略不计）
function Trace-Span([string]$name, [scriptblock]$body) {
    if (-not $script:traceOn) { return (& $body) }
    $t = [Diagnostics.Stopwatch]::StartNew()
    Trace ('> ' + $name)
    try { return (& $body) }
    finally { Trace ('< ' + $name + '  ' + [int]$t.Elapsed.TotalMilliseconds + ' ms') }
}

function Say([string]$s) { Write-Host $s }

# ---------------- 安全边界（2026-12-13 音频事故之后加） ----------------
# 5.9.3 的规矩：优化器只碰"自己有把握、失败可恢复"的对象。
# 系统服务（svchost 宿主）、音频引擎、桌面壳、安全进程，一律不碰：连试都不试。
$script:Protected = @(
    'svchost','csrss','winlogon','wininit','smss','services','lsass','dwm','audiodg',
    'doubao','doubaoime','imeinput','notchmon','notchmonsens','notchmonguard',
    'powershell','pwsh','wmiprvse','taskhostw','sihost','ctfmon','searchhost'
)
function Test-Protected([string]$name) {
    $n = ([string]$name).ToLowerInvariant()
    if ($n -like '*doubao*') { return $true }        # 豆包系（含输入法）与音频/语音直接用同一套栈，永远不碰
    if ($n -like '*notchmon*') { return $true }
    return ($script:Protected -contains $n)
}

# 音频服务只观察不动作：每次跑之前记一笔状态，跑完再核对一次
function Get-AudioState {
    try { return (Get-Service -Name Audiosrv -ErrorAction Stop).Status } catch { return 'Unknown' }
}

# ---------------- 自检：脚本里不许再出现停/重启系统服务的语句 ----------------
# 这不是"保险"，是防回归：那条 Stop-Service 已经害整机没声音一次，注释里留着没事，代码里不许再出现。
function Invoke-SelfCheck {
    $bad = @()
    foreach ($f in @($PSCommandPath, (Join-Path $Root 'IdleScan.ps1'))) {
        if (-not (Test-Path -LiteralPath $f)) { continue }
        foreach ($ln in (Get-Content -LiteralPath $f -Encoding UTF8)) {
            $t = $ln.Trim()
            if ($t.StartsWith('#')) { continue }
            if ($t -match '^\s*Stop-Service\b' -or $t -match '^\s*Restart-Service\b' -or
                $t -match '\bsc(\.exe)?\s+stop\b' -or $t -match '\bnet\s+stop\b') {
                $bad += ((Split-Path -Leaf $f) + ' → ' + $t)
            }
        }
    }
    if ($bad.Count -eq 0) {
        Say 'SELF-CHECK PASS：脚本里没有停/重启系统服务的语句'
        LogLine 'SELF-CHECK PASS：没有停/重启系统服务的语句'
        return 0
    }
    foreach ($b in $bad) { Say ('SELF-CHECK FAIL：' + $b); LogLine ('SELF-CHECK FAIL：' + $b) }
    return 1
}

# 开跑前的音频状态：只记录，不动作；跑完再核对一次（变了就写红字，绝不自己去"修"）
$script:audioAtStart = Get-AudioState
if ($script:audioAtStart -ne 'Running') {
    LogLine ('安全 | 音频服务开跑前是 ' + $script:audioAtStart + '：本轮不碰任何音频对象，只做内存/进程动作')
    Say ('  ! 音频服务开跑前是 ' + $script:audioAtStart + '（本轮不会碰它）')
}
if ($SelfCheck) { exit (Invoke-SelfCheck) }

# 许可策略唯一落点为 src/nm_safety.h；独立脚本必须镜像其默认拒绝策略。
# 此处独立 fail-closed，不依赖主程序/头文件是否随包存在；任务、直接启动和旧请求都受闸。
$memoryActionsEnabled = $false
if (-not $memoryActionsEnabled) {
    Say '内存清理、进程处理和深度扫描已暂停；不会执行本轮动作。'
    LogLine 'blocked | memory actions paused pending response evidence'
    exit 10
}

Write-State 'start'
function WriteProg([string]$label, [int]$sec = 0) {      # 只换阶段名：起点和总时长沿用卡片已经报出去的那一份
    try {
        $p = Join-Path $Root 'optimize_progress.txt'
        $start = 0; $total = 0
        if (Test-Path -LiteralPath $p) {
            $f = ([IO.File]::ReadAllText($p)) -split '\|'
            if ($f.Count -ge 4) { $total = [int]$f[2]; $start = [long]$f[3] }
        }
        if ($start -le 0) { $start = [long][math]::Floor(([DateTime]::UtcNow - [DateTime]'1970-01-01').TotalSeconds) }
        if ($sec -le 0) { $sec = $total }
        if ($sec -le 0) { $sec = 120 }
        [IO.File]::WriteAllText($p, ('prog|' + $label + '|' + $sec + '|' + $start),
            (New-Object Text.UTF8Encoding($false)))
    } catch {}
}

# ---------------- 整轮时间预算 ----------------
# 计划任务一旦卡住，状态会一直是 Running，之后每次 /run 都被忽略（点一下毫无反应）。
# 所以脚本自己在门口看着：超过预算就写下“停在哪个阶段”的结果卡再退出，任务立刻回到 Ready。
$script:T0 = Get-Date
$script:BudgetSec = 300

function Exit-Budget([string]$stage) {
    $el = [int](((Get-Date) - $script:T0).TotalSeconds)
    if ($el -le $script:BudgetSec) { return }
    $freeMB = FreeMB
    $freeGB2 = [math]::Round(($freeMB * 1MB) / 1GB, 2)
    $card = @(
        ('time|' + (Get-Date).ToString('HH:mm')),
        ('head|{0:0.00} → {0:0.00} GB' -f $freeGB2),
        ('mute|超时退出：停在「' + $stage + '」，已 ' + $el + ' 秒（预算 ' + $script:BudgetSec + ' 秒）'),
        ('mute|这一步没做完，日志里有走到哪一步')
    )
    try {
        $rp = Join-Path $Root 'optimize_result.txt'
        [IO.File]::WriteAllText($rp, ($card -join "`r`n"), (New-Object System.Text.UTF8Encoding($false)))
    } catch {}
    Remove-Item -LiteralPath (Join-Path $Root 'optimize_progress.txt') -Force -ErrorAction SilentlyContinue
    Remove-Item -LiteralPath (Join-Path $Root 'diag\optimize.lock') -Force -ErrorAction SilentlyContinue
    LogLine ('===== 超时退出：停在「' + $stage + '」，已 ' + $el + ' 秒 =====')
    exit 0
}

# ---------------- 管理员相关（一次授权才有意义的那几件事） ----------------
function Test-Admin {
    try {
        $id = [Security.Principal.WindowsIdentity]::GetCurrent()
        (New-Object Security.Principal.WindowsPrincipal($id)).IsInRole([Security.Principal.WindowsBuiltInRole]::Administrator)
    } catch { $false }
}

# 清 standby（待机）内存：Task Manager「清空 standby 列表」同一个系统调用，只能管理员做，一次能放出 GB
function Invoke-PurgeStandby {
    if (-not ('MemPurge' -as [type])) {
        # 这段 C# 以前是每次运行都现场编译（Add-Type -TypeDefinition），实测要十几到三十几秒。
        # 现在编译一次落成 bin\OptWin.dll，之后 Add-Type -Path 只要 0.03 秒；源码变了（哈希对不上）才重编。
        $src = @'
using System;
using System.Runtime.InteropServices;
public class MemPurge {
    [StructLayout(LayoutKind.Sequential, Pack = 1)] public struct LUID { public uint Lo; public uint Hi; }
    [StructLayout(LayoutKind.Sequential, Pack = 1)] public struct TP { public int Count; public LUID Luid; public int Attr; }
    [DllImport("advapi32.dll", SetLastError = true)]
    static extern bool OpenProcessToken(IntPtr h, int acc, out IntPtr tok);
    [DllImport("advapi32.dll", SetLastError = true, CharSet = CharSet.Unicode)]
    static extern bool LookupPrivilegeValueW(string host, string name, out LUID luid);
    [DllImport("advapi32.dll", SetLastError = true)]
    static extern bool AdjustTokenPrivileges(IntPtr tok, bool off, ref TP tp, int len, IntPtr prev, IntPtr ret);
    [DllImport("kernel32.dll")] static extern IntPtr GetCurrentProcess();
    [DllImport("ntdll.dll")] static extern int NtSetSystemInformation(int infoClass, ref int info, int len);

    // SeProfileSingleProcessPrivilege 默认在管理员令牌里是「禁用」的，必须先启用
    public static bool EnablePrivilege(string name) {
        IntPtr tok; if (!OpenProcessToken(GetCurrentProcess(), 0x28, out tok)) return false;
        LUID luid; if (!LookupPrivilegeValueW(null, name, out luid)) return false;
        TP tp = new TP(); tp.Count = 1; tp.Luid = luid; tp.Attr = 2;   // SE_PRIVILEGE_ENABLED
        if (!AdjustTokenPrivileges(tok, false, ref tp, 0, IntPtr.Zero, IntPtr.Zero)) return false;
        return Marshal.GetLastWin32Error() == 0;                        // 1223 = 没这个特权
    }
    public static int Purge() { int v = 4; return NtSetSystemInformation(80, ref v, 4); }  // 80=SystemMemoryListInformation, 4=PurgeStandbyList
    // 5 = 只清“低优先级”待机：热缓存（高优先级，SysMain 预读的那批）留着，掉的只是迟早要丢的冷页
    public static int PurgeLow() { int v = 5; return NtSetSystemInformation(80, ref v, 4); }
}
'@
        $dllDir = Join-Path $Root 'bin'
        $dll    = Join-Path $dllDir 'OptWin.dll'
        $stamp  = Join-Path $dllDir 'OptWin.hash'
        if (-not (Test-Path -LiteralPath $dllDir)) { New-Item -ItemType Directory -Path $dllDir -Force | Out-Null }
        $hash = [BitConverter]::ToString([Security.Cryptography.SHA256]::Create().ComputeHash(
                    [Text.Encoding]::UTF8.GetBytes($src))).Replace('-','')
        $fresh = $false
        if ((Test-Path -LiteralPath $dll) -and (Test-Path -LiteralPath $stamp)) {
            try { $fresh = ((Get-Content -LiteralPath $stamp -Raw).Trim() -eq $hash) } catch { $fresh = $false }
        }
        if (-not $fresh) {
            Remove-Item -LiteralPath $dll -Force -ErrorAction SilentlyContinue
            Add-Type -TypeDefinition $src -OutputAssembly $dll -ErrorAction Stop
            [IO.File]::WriteAllText($stamp, $hash)
        }
        Add-Type -Path $dll -ErrorAction Stop
    }
    [void][MemPurge]::EnablePrivilege('SeProfileSingleProcessPrivilege')
    return [MemPurge]::Purge()
}

# 守护专用：只清低优先级待机（命令 5），不动热缓存，也不做任何进程动作 —— 全程 0.2 秒量级
function Invoke-PurgeLow {
    if (-not ('MemPurge' -as [type])) {
        $dll = Join-Path $Root 'bin\OptWin.dll'
        if (Test-Path -LiteralPath $dll) { Add-Type -Path $dll -ErrorAction Stop }
        else { return -1 }
    }
    [void][MemPurge]::EnablePrivilege('SeProfileSingleProcessPrivilege')
    return [MemPurge]::PurgeLow()
}


function MBOf($bytes) {    if (-not $bytes) { return 0.0 }
    return [math]::Round(([double]$bytes / 1MB), 1)
}

function PMOf([string]$name) {      # 同名多进程私有内存合计（字节）
    $list = @(Get-Process -Name $name -ErrorAction SilentlyContinue)
    if ($list.Count -eq 0) { return 0 }
    $sum = 0
    foreach ($p in $list) { $sum += $p.PM }
    return $sum
}

function WSOf([string]$name) {      # 同名多进程工作集（真正占着的物理内存）合计
    $list = @(Get-Process -Name $name -ErrorAction SilentlyContinue)
    if ($list.Count -eq 0) { return 0 }
    $sum = 0
    foreach ($p in $list) { $sum += $p.WS }
    return $sum
}

function FreeMB {
    # 只用 .NET 直读（第一次加载程序集约 7 秒，之后 0.03 秒）。
    # 试过 NotchMon.exe --avail：手工跑 1.5 秒，但在计划任务里冷启动那个 exe 实测 33 秒（Defender 每次扫一遍），
    # 一次就把 33 秒搭进去了，比 7 秒还亏，所以这里不再 spawn。
    try {
        if (-not ('Microsoft.VisualBasic.Devices.ComputerInfo' -as [type])) {
            Add-Type -AssemblyName Microsoft.VisualBasic -ErrorAction Stop
        }
        $ci = New-Object Microsoft.VisualBasic.Devices.ComputerInfo
        return [double]($ci.AvailablePhysicalMemory / 1MB)
    } catch {
        try {
            $os = Get-CimInstance Win32_OperatingSystem -ErrorAction Stop
            if ($os) { return [double]($os.FreePhysicalMemory / 1024) }
        } catch {}
        return 0
    }
}

function FreeGB {
    return [math]::Round(((FreeMB) * 1MB) / 1GB, 2)
}

# 空闲 + 零页（MB）：清待机真正"腾出来"的那部分。
# 为什么不用 FreeMB 记清待机的功：Available = standby + free + zero（微软计数器定义，实测吻合），
# 把待机页搬进空闲页，Available 几乎不动。用 Available 差记功 = 拿一把对动作不敏感的尺子量收益。
# 读不到就返回 -1，调用方据此退回旧口径并明说，不估算。
function FzMB {
    try {
        $m = Get-CimInstance Win32_PerfRawData_PerfOS_Memory -ErrorAction Stop
        if ($m -and $null -ne $m.FreeAndZeroPageListBytes) {
            return [double]($m.FreeAndZeroPageListBytes / 1MB)
        }
    } catch {}
    return -1
}

function Add-Rec([string]$step, [string]$target, $beforeBytes, $afterBytes, [string]$note) {
    $b = MBOf $beforeBytes
    $a = MBOf $afterBytes
    $script:rec += [pscustomobject]@{ Step = $step; Target = $target; BeforeMB = $b; AfterMB = $a; Note = $note }
    Say ('  {0,-9} {1,-12} {2,7} MB -> {3,7} MB   {4}' -f $step, $target, $b, $a, $note)
    LogLine ('{0} | {1} | {2} MB -> {3} MB | {4}' -f $step, $target, $b, $a, $note)
}

function Add-Note([string]$step, [string]$note) {
    $script:notes += $note
    Say ('  {0,-9} {1}' -f $step, $note)
    LogLine ('{0} | 跳过/提示 | {1}' -f $step, $note)
}

# ---------------- 冷却状态 ----------------
function Get-State {
    if (Test-Path -LiteralPath $StatePath) {
        try { return (Get-Content -LiteralPath $StatePath -Raw | ConvertFrom-Json) } catch { return $null }
    }
    return $null
}

function Test-Cooldown([string]$key) {
    $st = Get-State
    if (-not $st) { return $false }
    $v = $st.$key
    if (-not $v) { return $false }
    $now = [DateTimeOffset]::UtcNow.ToUnixTimeSeconds()
    return (($now - [int64]$v) -lt $COOLDOWN)
}

function Set-State([string]$key, $val = $null) {
    $st = Get-State
    $o = @{}
    if ($st) { foreach ($pp in $st.PSObject.Properties) { $o[$pp.Name] = $pp.Value } }
    if ($null -eq $val) { $o[$key] = [DateTimeOffset]::UtcNow.ToUnixTimeSeconds() } else { $o[$key] = $val }
    ($o | ConvertTo-Json -Compress) | Set-Content -LiteralPath $StatePath -Encoding UTF8
}

# ---------------- 提权重入（5.9.3 已删除：AudioSrv 不再重启，不再需要 UAC） ----------------

function Do-ServiceStep([string]$step) {
    $res = [ordered]@{ step = $step; ok = $false; before = 0; after = 0; message = '' }
    # 5.9.3 起这里只留一个拒绝：AudioSrv 的重启已经永久停用（见 Step-Audio 里的现场记录）。
    $res.message = '已停用：不再停止/重启 AudioSrv'
    ($res | ConvertTo-Json -Compress) | Set-Content -LiteralPath $ResultFile -Encoding UTF8
}

# ---------------- 判断豆包是否正在生成回复 ----------------
function Test-DoubaoBusy {
    $d = @(Get-Process -Name Doubao -ErrorAction SilentlyContinue)
    if ($d.Count -eq 0) { return $false }
    $t1 = 0.0
    foreach ($p in $d) { $t1 += [double]$p.CPU }
    Start-Sleep -Seconds 5
    $t2 = 0.0
    foreach ($p in @(Get-Process -Name Doubao -ErrorAction SilentlyContinue)) { $t2 += [double]$p.CPU }
    $delta = $t2 - $t1
    $pct   = ($delta / (5.0 * [Environment]::ProcessorCount)) * 100.0
    Say ('  采样     豆包 5 秒 CPU Δ={0:N2}s，占整机 {1:N1}%' -f $delta, $pct)
    LogLine ('豆包 5 秒 CPU 采样 Δ={0:N2}s 占整机 {1:N1}%' -f $delta, $pct)
    return ($pct -gt 5.0)
}

# ---------------- 各档动作 ----------------
function Step-IdleNode {
    # 先把“有没有 node”用 Get-Process 问（0.5 秒内），没有就直接返回，不去碰那两秒起步的 CIM 查询
    $node = @(Get-Process -Name node -ErrorAction SilentlyContinue)
    if ($node.Count -eq 0) { Add-Note 'node' '当前没有 node 进程'; return }
    if (Test-DoubaoBusy) {
        Add-Note 'node' '豆包最近 5 秒 CPU 超过 5%，判为正在生成回复 —— 跳过所有 node 动作'
        return
    }
    $cps = @(Get-CimInstance Win32_Process -Filter "Name='node.exe'" -ErrorAction SilentlyContinue)
    if ($cps.Count -eq 0) { Add-Note 'node' '当前没有 node 进程'; return }

    foreach ($c in $cps) {
        $cmd = [string]$c.CommandLine
        if ($cmd -match '(?i)doubao|agent|task') { continue }      # 正在跑的 agent/豆包任务，一律不碰
        $p = Get-Process -Id $c.ProcessId -ErrorAction SilentlyContinue
        if (-not $p) { continue }
        $cpuSec = [double]$p.CPU
        $ageMin = ((Get-Date) - $p.StartTime).TotalMinutes
        if ($cpuSec -ge 20) { continue }
        if ($ageMin -lt 30)  { continue }
        if (Test-Protected $p.ProcessName) { Add-Note 'node' ('PID ' + $p.Id + ' 属于保护名单，跳过'); continue }
        $before = $p.PM
        try {
            Stop-Process -Id $p.Id -Force -ErrorAction Stop
            Start-Sleep -Milliseconds 400
            Add-Rec 'node' ('PID ' + $p.Id) $before 0 ('空闲 node 已结束（CPU 累计 ' + [math]::Round($cpuSec,1) + 's，已运行 ' + [math]::Round($ageMin,0) + ' 分钟）')
        } catch {
            Add-Rec 'node' ('PID ' + $p.Id) $before $before ('结束失败：' + $_.Exception.Message)
        }
    }
}

function Wait-Audiodg {          # 等 audiodg 被音频流重建后再读数，避免"进程不在 = 0MB"的假回收
    for ($i = 0; $i -lt 25; $i++) {
        if ((PMOf 'audiodg') -gt 0) { break }
        Start-Sleep -Milliseconds 1000
    }
    Start-Sleep -Seconds 3
    return (PMOf 'audiodg')
}

function Step-Audio {
    Trace 'audio: 取 PM 开始'
    $pm = PMOf 'audiodg'
    Trace ('audio: PM=' + $pm)
    if ($pm -le 0) { Add-Note 'audio' 'audiodg 未运行，跳过'; return }
    $mb = MBOf $pm
    if ($mb -le 150) { Add-Note 'audio' ('audiodg 私有内存 ' + $mb + ' MB，未超 150MB，跳过'); return }
    Trace 'audio: 读状态'
    $st = Get-State
    Trace 'audio: 状态读完'
    if ($st -and $st.audio_futile) {
        Add-Note 'audio' ('audiodg 占 ' + $mb + ' MB；上次重启 AudioSrv 后并没有下降（' + $st.audio_futile + ' MB），说明这是音频流的正常占用，不再尝试（想再试一次就删掉 .optstate.json 里的 audio_futile）')
        return
    }
    if (Test-Cooldown 'audio') { Add-Note 'audio' '10 分钟内已检查过 AudioSrv，跳过'; return }

    # 5.9.3 起：不再停止/重启 AudioSrv。
    # 事实（2026-12-13 10:53 现场）：`Stop-Service Audiosrv -Force` 没有超时，
    # 音频引擎被一个独占流（BASS 播放器）占着时会停在 STOP_PENDING 不出来，
    # 结果是整个音频服务挂死（"一个或多个音频服务未运行"），脚本自己也卡在里面。
    # 用整个系统的声音去换那几十 MB，风险和收益完全不对等，这条永久停用。
    Add-Note 'audio' ('audiodg 占 ' + $mb + ' MB；音频引擎不归优化器管——重启 AudioSrv 会断音、还有挂死的先例（5.9.3 已停用该动作）')
    return
}

function Step-WinShun {
    $pm = PMOf 'WinShun'
    if ($pm -le 0) { Add-Note 'winshun' 'WinShun 未运行，跳过'; return }
    $mb = MBOf $pm
    $wm = MBOf (WSOf 'WinShun')      # 真实驻留，PM 是“提交”不是“占着”
    if ($mb -le 300) { Add-Note 'winshun' ('WinShun 私有内存(提交) ' + $mb + ' MB / 驻留 ' + $wm + ' MB，未超 300MB，跳过'); return }
    $st = Get-State
    if ($st -and $st.winshun_bad) {
        Add-Note 'winshun' ('WinShun 私有内存(提交) ' + $mb + ' MB，真实驻留只有 ' + $wm + ' MB；上次重启后提交反而涨到 ' + $st.winshun_bad + ' MB，本次只提示不执行（想强来就删掉 .optstate.json 里的 winshun_bad）')
        return
    }
    if (Test-Cooldown 'winshun') { Add-Note 'winshun' '10 分钟内已重启过，跳过'; return }

    try {
        Get-Process -Name WinShun -ErrorAction SilentlyContinue | Stop-Process -Force -ErrorAction SilentlyContinue
        Start-Sleep -Seconds 1
        & schtasks.exe /run /tn WinShun 2>&1 | Out-Null
        # 任务拉起有延迟，轮询 15 秒；仍不见就直连 exe 兜底，避免把人家的工具杀没了不还
        for ($i = 0; $i -lt 15; $i++) {
            if ((PMOf 'WinShun') -gt 0) { break }
            Start-Sleep -Milliseconds 1000
        }
        $fallback = $false
        if ((PMOf 'WinShun') -le 0) {
            $fallback = $true
            Start-Process 'E:\app\WinShun\WinShun.exe' -ArgumentList '--background' -ErrorAction SilentlyContinue
            Start-Sleep -Seconds 5
        }
        $after = PMOf 'WinShun'
        Set-State 'winshun'
        if ($fallback) {
            Add-Rec 'winshun' 'WinShun' $pm $after '计划任务没起来，已直接启动 exe 兜底（索引在 AppData\Local\WinShun\index.bin，不重建）；索引加载后内存会回涨'
        } else {
            Add-Rec 'winshun' 'WinShun' $pm $after '结束后按任务重启（索引在 AppData\Local\WinShun\index.bin，不重建）；索引加载后内存会回涨到 300MB 上下'
        }
    } catch {
        Add-Rec 'winshun' 'WinShun' $pm $pm ('失败：' + $_.Exception.Message)
    }
}

function Step-Altair {
    $pm = PMOf 'altair'
    if ($pm -le 0) { Add-Note 'altair' 'Altair App Store 未运行，跳过'; return }
    $before = $pm
    try {
        Get-Process -Name altair -ErrorAction Stop | Stop-Process -Force -ErrorAction Stop
        Start-Sleep -Milliseconds 500
        Add-Rec 'altair' 'altair' $before 0 '常驻应用已退出（需要时从 E:\app\Altair App Store\altair.exe 重开）'
    } catch {
        Add-Rec 'altair' 'altair' $before $before ('结束失败：' + $_.Exception.Message)
    }
}

function Step-Explorer {
    $pm = PMOf 'explorer'
    if ($pm -le 0) { Add-Note 'explorer' 'explorer 未运行，跳过'; return }
    if (Test-Cooldown 'explorer') { Add-Note 'explorer' '10 分钟内已重启过，跳过'; return }
    $before = $pm
    try {
        Stop-Process -Name explorer -Force -ErrorAction Stop
        Start-Sleep -Seconds 5
        if ((PMOf 'explorer') -le 0) { Start-Process 'explorer.exe' -ErrorAction SilentlyContinue; Start-Sleep -Seconds 3 }
        $after = PMOf 'explorer'
        Set-State 'explorer'
        Add-Rec 'explorer' 'explorer.exe' $before $after '资源管理器已重启（所有文件夹窗口被关掉，复制/移动中的文件会中断）'
    } catch {
        Add-Rec 'explorer' 'explorer.exe' $before $before ('重启失败：' + $_.Exception.Message)
        if ((PMOf 'explorer') -le 0) { Start-Process 'explorer.exe' -ErrorAction SilentlyContinue }
    }
}

function Step-Ime {
    $pm = PMOf 'ImeService'
    if ($pm -le 0) { Add-Note 'ime' 'ImeService 未运行，跳过'; return }
    $mb = MBOf $pm
    if ($mb -le 100) { Add-Note 'ime' ('ImeService 私有内存 ' + $mb + ' MB，未超 100MB，跳过'); return }
    if (Test-Cooldown 'ime') { Add-Note 'ime' '10 分钟内已结束过，跳过'; return }
    $before = $pm
    try {
        Stop-Process -Name ImeService -Force -ErrorAction Stop
        Start-Sleep -Seconds 6
        $after = PMOf 'ImeService'
        Set-State 'ime'
        if ($after -le 0) {
            Add-Rec 'ime' 'ImeService' $before 0 '已结束，但 6 秒内没被 ImeWatchdog 拉回 —— 输入法可能要到注销后才恢复'
        } else {
            Add-Rec 'ime' 'ImeService' $before $after '结束并由 ImeWatchdog 自动重启（本机实测可自恢复）'
        }
    } catch {
        Add-Rec 'ime' 'ImeService' $before $before ('结束失败：' + $_.Exception.Message)
    }
}

function Step-ReportOnly {
    $d = @(Get-Process -Name Doubao -ErrorAction SilentlyContinue)
    if ($d.Count -gt 0) {
        $sum = 0
        foreach ($p in $d) { $sum += $p.PM }
        $big = ($d | Sort-Object PM -Descending | Select-Object -First 1)
        Add-Note 'report' ('豆包：' + $d.Count + ' 个进程，私有内存合计 ' + (MBOf $sum) + ' MB（最大单个 ' + (MBOf $big.PM) + ' MB）—— 不自动关闭，关掉可回收约 ' + [math]::Round((MBOf $sum),0) + ' MB')
    } else {
        Add-Note 'report' '豆包未运行（0 进程）'
    }

    $wb = @(Get-Process -ErrorAction SilentlyContinue | Where-Object { $_.ProcessName -match '(?i)workbuddy' })
    if ($wb.Count -gt 0) {
        $sum = 0
        foreach ($p in $wb) { $sum += $p.PM }
        Add-Note 'report' ('WorkBuddy：' + $wb.Count + ' 个进程，私有内存合计 ' + (MBOf $sum) + ' MB —— 不自动关闭，关掉可回收约 ' + [math]::Round((MBOf $sum),0) + ' MB')
    } else {
        Add-Note 'report' 'WorkBuddy 未运行（0 进程）'
    }
}

# ---------------- 收尾：重启类动作的稳态读数 ----------------
function Step-Resettle {
    # 重启后头几秒的读数不可信（进程可能还没重建，或正在重新加载索引），收尾再测一次当稳态
    $map = @{ 'audio' = 'audiodg'; 'winshun' = 'WinShun'; 'explorer' = 'explorer'; 'ime' = 'ImeService' }
    foreach ($r in $script:rec) {
        if ($map.ContainsKey($r.Step)) {
            $now = MBOf (PMOf $map[$r.Step])
            $r | Add-Member -NotePropertyName SettledMB -NotePropertyValue $now -Force
            # 重启反而变胖的，记到状态里，下次就不再对着同一个坑跳
            if ($r.Step -eq 'winshun' -and $now -gt ($r.BeforeMB * 1.2)) { Set-State 'winshun_bad' ([string]$now) }
        }
    }
}

# ---------------- 入口 ----------------
Trace 'entry: 参数读完'
$isAdmin = ([Security.Principal.WindowsPrincipal][Security.Principal.WindowsIdentity]::GetCurrent()).IsInRole([Security.Principal.WindowsBuiltInRole]::Administrator)
Trace ('entry: isAdmin=' + $isAdmin)

# 提权重入分支：只做一件事，写完结果就退出
if ($ServiceStep -ne '') {
    if (-not $ResultFile) { exit 3 }
    Do-ServiceStep $ServiceStep
    exit 0
}

$Mode = 'Safe'
if ($Full) { $Mode = 'Full' } elseif ($Aggressive) { $Mode = 'Aggressive' }

# ---------------- 守护快速通道（必须排在单实例闸门之前） ----------------
# 界面进程没有管理员令牌，清不了待机；它只写一个请求文件再触发本任务。
# 这里看到请求就只做“清低优先级待机”一件事，0.2 秒收工，绝不跑后面的审计/闲扫。
# 也不受 optimize.lock 影响：上一轮优化还在跑时，守护照样能干活（两者动作不冲突）。
$guardReq = Join-Path $Root 'diag\guard_request.flag'
if ((Test-Path -LiteralPath $guardReq) -and $ServiceStep -eq '') {
    $reqAge = ((Get-Date) - (Get-Item -LiteralPath $guardReq).LastWriteTime).TotalSeconds
    if ($reqAge -le 120) {
        # 请求文件第一行是 cmd=4 或 cmd=5：4 = 清全部待机（空闲页见底时的救急档），5 = 只清低优先级
        $reqCmd = 4
        try {
            $head = (Get-Content -LiteralPath $guardReq -TotalCount 1 -ErrorAction Stop)
            if ($head -match 'cmd=([45])') { $reqCmd = [int]$Matches[1] }
        } catch { }
        if ($reqCmd -eq 4) { $st = Invoke-PurgeStandby } else { $st = Invoke-PurgeLow }
        $ackPath = Join-Path $Root 'diag\guard_ack.log'
        $line = ((Get-Date -Format 'HH:mm:ss') + '  cmd' + $reqCmd + ' status=0x' + ('{0:X8}' -f [int]$st) + '  free=' + [math]::Round(([double](FreeMB)), 0) + 'MB  reqAge=' + [int]$reqAge + 's')
        Add-Content -LiteralPath $ackPath -Value $line -Encoding UTF8 -ErrorAction SilentlyContinue
        LogLine ('guard | 待机清理：' + $line)
        Remove-Item -LiteralPath $guardReq -Force -ErrorAction SilentlyContinue
        exit 0
    }
    # 过期请求（比如当时正有一轮优化在跑没接上）：直接丢掉，别让下一次真实优化误走快速通道
    Remove-Item -LiteralPath $guardReq -Force -ErrorAction SilentlyContinue
}

# ---------------- 单实例闸门 ----------------
# 以前连点两次 / 前一轮还没退就再点，会叠出多个实例：卡片被几个倒计时抢着写，日志也互相穿插。
# 这里在门口拦住：锁文件里记着 pid 和启动时间，那个 pid 还活着就直接退出，一次也不动手。
$lockPath = Join-Path $Root 'diag\optimize.lock'
$lockPid  = 0
if (Test-Path -LiteralPath $lockPath) {
    try {
        $lk = (Get-Content -LiteralPath $lockPath -Raw).Trim() -split '\|'
        if ($lk.Count -ge 1) { $lockPid = [int]$lk[0] }
    } catch {}
}
if ($lockPid -gt 0 -and $lockPid -ne $PID) {
    # 只有“锁里的 pid 是活着的 powershell”才算真的上一轮在跑；被杀掉的残留锁自动清掉，
    # 否则一次强杀就会让后面每次都被“上一轮还在跑”挡住（实测踩过）。
    $lp = Get-Process -Id $lockPid -ErrorAction SilentlyContinue
    $alive = ($null -ne $lp) -and ($lp.ProcessName -match 'powershell|pwsh')
    if ($alive) {
        LogLine ('===== 跳过：上一轮还在跑（pid=' + $lockPid + '），本次不重复动手 =====')
        exit 9
    }
    LogLine ('===== 清掉残留锁（pid=' + $lockPid + ' 已经不在了）=====')
    Remove-Item -LiteralPath $lockPath -Force -ErrorAction SilentlyContinue
}
try {
    if (-not (Test-Path -LiteralPath (Split-Path $lockPath))) { New-Item -ItemType Directory -Path (Split-Path $lockPath) -Force | Out-Null }
    [IO.File]::WriteAllText($lockPath, ([string]$PID + '|' + (Get-Date).ToString('s')))
} catch {}

Say ''
Say ('== NotchMon 一键优化 == 档位：' + $Mode + '   管理员：' + $isAdmin)
Say ('   可用内存（前）：' + (FreeGB) + ' GB')
LogLine ('===== 开始 mode=' + $Mode + ' admin=' + $isAdmin + ' =====')
WriteProg '准备中'


$freeBefore = Trace-Span 'avail-before' { FreeGB }
if ($Mode -eq 'Aggressive' -or $Mode -eq 'Full') {
    $wsh = New-Object -ComObject WScript.Shell
    $ask = $wsh.Popup("将执行会打断手头动作的步骤：`r`n`r`n1) 重启 explorer.exe —— 关闭所有资源管理器窗口，正在复制/移动的文件会中断`r`n2) 结束 ImeService —— 输入法闪一下，正在打但没上屏的字会丢`r`n`r`n继续吗？", 0, '确认（' + $Mode + '）', 4 + 48)
    if ($ask -ne 6) { Say '   已取消（未做任何改动）'; LogLine '用户取消于确认框'; exit 4 }
}

# ---------------- 先救急：内存一紧，第一件事就是清待机列表 ----------------
# 原来这个动作排在“逐进程审计”后面：可用只剩 0.1 GB 时，光是审一遍进程就要一两分钟，
# 机器在疯狂换页，人等到超时。现在把它提到最前面，并且清完只要够用就收工。
$purgeRes = $null
$skipAudit = $false
$isAdmin = Test-Admin

# 顺手把“守护清理”任务建出来（本进程是提权跑的，不需要再弹 UAC）。
# 它指向原生的 NotchMonGuard.exe：内存极紧时 PowerShell 自己都起不来，只有原生程序还能救场。
function Ensure-GuardTask {
    $g = Join-Path $Root 'NotchMonGuard.exe'
    if (-not (Test-Path -LiteralPath $g)) { return }
    $q = schtasks /query /tn NotchMonPurge 2>$null
    if ($LASTEXITCODE -eq 0) { return }
    $who = "$env:USERDOMAIN\$env:USERNAME"
    schtasks /create /tn NotchMonPurge /tr ('"' + $g + '"') /sc ONCE /st 00:00 /ru $who /rl HIGHEST /f 2>$null | Out-Null
    if ($LASTEXITCODE -eq 0) { LogLine 'guard | 已注册计划任务 NotchMonPurge（原生清理器）' }
}
if ($isAdmin) { try { Ensure-GuardTask } catch {} }
$free0MB = [double](FreeMB)
if ($isAdmin -and -not $NoPurge -and $free0MB -lt 1536) {
    try {
        WriteProg '清待机'
        $pb = [double](FreeMB)
        $f0 = FzMB
        Trace 'standby(救急): 开始调用'
        $st = Invoke-PurgeStandby
        Trace ('standby(救急): 返回 0x' + ('{0:X8}' -f $st))
        Start-Sleep -Milliseconds 900
        $pa = [double](FreeMB)
        $f1 = FzMB
        if ($st -eq 0) {
            # 记功口径：优先用"空闲+零页"差（清待机的真值）；读不到才退回可用差并写成 av
            $gain = if ($f0 -ge 0 -and $f1 -ge 0) { [int]($f1 - $f0) } else { [int]($pa - $pb) }
            $purgeRes = [pscustomobject]@{ BeforeMB = $pb; AfterMB = $pa; FzBefore = $f0; FzAfter = $f1; GainMB = $gain; Status = 0 }
            LogLine ('standby | 救急清空待机列表：空闲+零页 ' + [math]::Round($f0,0) + ' -> ' + [math]::Round($f1,0) + ' MB（腾出 ' + ('{0:+0;-0;0}' -f $gain) + ' MB；可用 ' + [math]::Round($pb/1024,2) + ' -> ' + [math]::Round($pa/1024,2) + ' GB）')
            if ($pa -ge 2560) {
                $skipAudit = $true
                LogLine ('===== 已经够用（可用 ' + [math]::Round($pa/1024,2) + ' GB），跳过逐进程审计，收工 =====')
            }
        } else {
            LogLine ('standby | 调用失败 0x' + ('{0:X8}' -f $st) + '（令牌里没有 SeProfileSingleProcessPrivilege，或系统拒绝）')
        }
    } catch {
        LogLine ('standby | 出错 ' + $_.Exception.Message + '（不影响后面的步骤）')
    }
} elseif (-not $isAdmin) {
    LogLine 'standby | 当前不是管理员，跳过清待机列表（跑一次 setup-optimize-task.ps1 装任务后，每次点击都是最高权限）'
}

# 第一档（每一步都计时，日志里能直接看到哪一步在吃时间）
if (-not $skipAudit) {
    Trace-Span 'step-idle-node' { Step-IdleNode }
    Trace-Span 'step-audio'     { Step-Audio }
    Trace-Span 'step-winshun'   { Step-WinShun }
    Trace-Span 'step-altair'    { Step-Altair }

    # 第二档
    if ($Mode -eq 'Aggressive' -or $Mode -eq 'Full') {
        Trace-Span 'step-explorer' { Step-Explorer }
        Trace-Span 'step-ime'      { Step-Ime }
    }

    # 第三档：只统计
    if ($Mode -eq 'Full') { Trace-Span 'step-report' { Step-ReportOnly } }

    Trace-Span 'step-resettle' { Step-Resettle }
    Exit-Budget '常规步骤'
}

# ---------------- 清 standby（待机列表） ----------------
# 上面“先救急”那一段已经做过；这里是给“内存不紧、没走救急”的情况补一次（阈值不同：这里不带条件）。
$isAdmin = Test-Admin
if (-not $purgeRes -and $isAdmin -and -not $NoPurge -and -not $skipAudit) {
    try {
        $pb = [double](FreeMB)
        $f0 = FzMB
        Trace 'standby: 开始调用'
        $st = Invoke-PurgeStandby
        Trace ('standby: 返回 0x' + ('{0:X8}' -f $st))
        Start-Sleep -Milliseconds 900
        $pa = [double](FreeMB)
        $f1 = FzMB
        if ($st -eq 0) {
            $gain = if ($f0 -ge 0 -and $f1 -ge 0) { [int]($f1 - $f0) } else { [int]($pa - $pb) }
            $purgeRes = [pscustomobject]@{ BeforeMB = $pb; AfterMB = $pa; FzBefore = $f0; FzAfter = $f1; GainMB = $gain; Status = 0 }
            LogLine ('standby | 已清空待机列表：空闲+零页 ' + [math]::Round($f0,0) + ' -> ' + [math]::Round($f1,0) + ' MB（腾出 ' + ('{0:+0;-0;0}' -f $gain) + ' MB；可用 ' + [math]::Round($pb/1024,2) + ' -> ' + [math]::Round($pa/1024,2) + ' GB）')
        } else {
            LogLine ('standby | 调用失败 0x' + ('{0:X8}' -f $st) + '（令牌里没有 SeProfileSingleProcessPrivilege，或系统拒绝）')
        }
    } catch {
        LogLine ('standby | 出错 ' + $_.Exception.Message + '（不影响后面的空闲扫描）')
    }
}

Exit-Budget '清 standby'

# ---------------- 空闲扫描（只在 -Idle 时跑） ----------------
# 逻辑：先静观 ObserveSec 秒（默认 90，可 10–180），按“这几十秒里动没动”分级，
# 然后对真闲的收工作集（便宜、可逆），对“完全没有窗口”的真闲者才关进程。
$idleRes = $null
if ($Idle -and -not $skipAudit) {
    WriteProg '加载模块'
    Exit-Budget '加载模块'
    $idleMod = Join-Path $Root 'IdleScan.ps1'
    if (Test-Path -LiteralPath $idleMod) {
        Say ''
        Say ('== 空闲扫描：观察 ' + $ObserveSec + ' 秒 ==')
        try {
            . $idleMod
            $idleRes = Invoke-IdleScan -ObserveSec $ObserveSec -Apply -Quiet -Log { param($s) LogLine ('idle | ' + $s) }
        } catch {
            Say ('   空闲扫描出错：' + $_.Exception.Message)
            LogLine ('idle | 出错 ' + $_.Exception.Message)
        }
    } else {
        Say '   找不到 IdleScan.ps1，跳过空闲扫描'
    }
}
Exit-Budget '空闲扫描'

# ---------------- 汇总 ----------------
$reclaimed = 0.0
foreach ($r in $script:rec) {
    $sv = $r.SettledMB
    if ($null -eq $sv) { $sv = $r.AfterMB }
    if ($sv -lt $r.BeforeMB) { $reclaimed += ($r.BeforeMB - $sv) }
}
$freeNow = FreeGB

if ($purgeRes) {
    $msg += "`r`n清 standby：空闲+零页 " + [math]::Round($purgeRes.FzBefore,0) + ' → ' + [math]::Round($purgeRes.FzAfter,0) + ' MB（腾出 ' + ('{0:+0;-0;0}' -f $purgeRes.GainMB) + ' MB；可用 ' + [math]::Round($purgeRes.BeforeMB/1024,2) + ' GB → ' + [math]::Round($purgeRes.AfterMB/1024,2) + ' GB）' + "`r`n"
}
if ($idleRes) {
    # 以“空闲扫描”这条主线开口径：可用内存从观察起点一路算到此刻，别再用“共回收 0 MB”误导
    $msg = '当前可用 ' + $freeNow + ' GB（空闲扫描起点 ' + [math]::Round($idleRes.BeforeMB/1024,2) + ' GB）'
    if ($reclaimed -gt 0) { $msg += '（常规步骤另回收 ' + [math]::Round($reclaimed, 0) + ' MB）' }
    $msg += "`r`n"
} elseif ($skipAudit) {
    $msg = '内存已经够用：当前可用 ' + $freeNow + ' GB'
    if ($purgeRes) { $msg += '（腾出 ' + ('{0:+0;-0;0}' -f $purgeRes.GainMB) + ' MB）' }
    $msg += "`r`n这轮只做救急，没再去逐个审进程（省下那一两分钟）。`r`n"
} else {
    $msg = '共回收 ' + [math]::Round($reclaimed, 0) + ' MB，当前可用 ' + $freeNow + ' GB' + "`r`n"
}
if ($script:rec.Count -eq 0 -and -not $idleRes) { $msg += "`r`n本次没有需要处理的项目（都未触发阈值或已处理过）。" }
elseif ($script:rec.Count -eq 0) { $msg += "`r`n常规步骤没有命中（都未触发阈值或已处理过），下面只有空闲扫描。`r`n" }
else {
    foreach ($r in $script:rec) {
        $sv = $r.SettledMB
        if ($null -eq $sv) {
            $msg += ('{0} {1}：{2} MB -> {3} MB' -f $r.Step, $r.Target, $r.BeforeMB, $r.AfterMB) + "`r`n"
        } else {
            $msg += ('{0} {1}：{2} MB -> {3} MB（收尾实测 {4} MB）' -f $r.Step, $r.Target, $r.BeforeMB, $r.AfterMB, $sv) + "`r`n"
        }
    }
}
if ($script:notes.Count -gt 0) {
    $msg += "`r`n提示：`r`n"
    foreach ($n in $script:notes) { $msg += ('· ' + $n) + "`r`n" }
}
if ($idleRes) {
    $msg += "`r`n空闲扫描（观察 $ObserveSec 秒）：收工作集 " + $idleRes.Trimmed + ' 个'
    if ($idleRes.TrimTry -gt $idleRes.Trimmed) { $msg += '（尝试 ' + $idleRes.TrimTry + ' 个，有 ' + ($idleRes.TrimTry - $idleRes.Trimmed) + ' 个被系统保护、没收动）' }
    $msg += '、关进程 ' + $idleRes.Closed + ' 个'
    if ($idleRes.CloseFail -gt 0) { $msg += '（另有 ' + $idleRes.CloseFail + ' 个有窗口的发了关闭请求但没退，弹框的没强杀）' }
    $msg += '；'
    $msg += '可用 ' + [math]::Round($idleRes.BeforeMB/1024,2) + ' GB → ' + [math]::Round($idleRes.AfterMB/1024,2) + ' GB（差 ' + ('{0:+0;-0;0}' -f $idleRes.GainMB) + ' MB）' + "`r`n"
    if ($idleRes.B.Count -gt 0) {
        $msg += '有窗口但闲着（只收了内存页，没关）：'
        foreach ($b in ($idleRes.B | Sort-Object WS -Descending | Select-Object -First 6)) {
            $msg += $b.Name + '(' + $b.WS + 'MB, ' + $b.Why + ') '
        }
        $msg += "`r`n"
    }
}
$msg += "`r`n日志：" + $LogPath

# ---------------- 结果卡片（给 NotchMon 自绘用的结构化结论） ----------------
# 一行一项，竖线分隔：结论在前，收益按真实回收大小排序，名义收页单独用 ≈ 标出来，
# 回落不藏起来。界面进程 1 秒内发现文件变化就把卡片弹出来；界面没开才退回去用文本框。
$card = New-Object System.Collections.Generic.List[string]
$card.Add('time|' + (Get-Date).ToString('HH:mm'))

if ($purgeRes) { $fromMB = [double]$purgeRes.BeforeMB }   # 起点用“点下去那一刻”的可用，别把清 standby 的收益藏在起点里
elseif ($idleRes) { $fromMB = [double]($idleRes.ActMB) }
else { $fromMB = [double]$freeNow * 1024 + [double]$reclaimed }
$toMB = [double]$freeNow * 1024
$deltaMB = [int]($toMB - $fromMB)
$dstyle = if ($deltaMB -ge 60) { 'g' } elseif ($deltaMB -le -60) { 'd' } else { 'n' }
$card.Add(('head|{0:0.00} → {1:0.00} GB' -f ($fromMB / 1024), ($toMB / 1024)))
$card.Add(('delta|{0}{1} MB|{2}' -f $(if ($deltaMB -ge 0) { '+' } else { '-' }), [math]::Abs($deltaMB), $dstyle))
$subParts = @()
if ($purgeRes -and $purgeRes.FzBefore -ge 0 -and $purgeRes.FzAfter -ge 0) {
    # 双指标：可用里含待机，清待机不会让它涨；真正"腾出来"的是空闲+零页
    $fzD = [int]($purgeRes.FzAfter - $purgeRes.FzBefore)
    $subParts += ('腾出空闲页 ' + ('{0:+0;-0;0}' -f $fzD) + ' MB（可用不含待机）')
}
if ($idleRes) {
    $obsUsed = $ObserveSec
    if ($idleRes.PSObject.Properties['ObservedSec'] -and [int]$idleRes.ObservedSec -gt 0) { $obsUsed = [int]$idleRes.ObservedSec }
    $subParts += ('观察 ' + $obsUsed + ' 秒后实测')
}
if ($subParts.Count -gt 0) { $card.Add('sub|' + ($subParts -join ' · ')) }

# 真回收：常规步骤实测差 + 关掉的进程（驻留大小按关那一刻算，写明是驻留，不冒充“实测差”）
$gainRows = @()
if ($purgeRes -and [int]$purgeRes.GainMB -gt 40) {
    $gainRows += [pscustomobject]@{ MB = [int]$purgeRes.GainMB; Text = '腾出空闲页（待机→空闲）' }
}
foreach ($r in $script:rec) {
    $sv = $r.SettledMB
    if ($null -eq $sv) { $sv = $r.AfterMB }
    $d = [int]($r.BeforeMB - $sv)
    if ($d -gt 0) { $gainRows += [pscustomobject]@{ MB = $d; Text = ($r.Step + ' ' + [string](Split-Path -Leaf ([string]$r.Target))) } }
}
if ($idleRes -and $idleRes.ClosedList) {
    foreach ($c in @($idleRes.ClosedList)) {
        if ($c) { $gainRows += [pscustomobject]@{ MB = [int]$c.WS; Text = ($c.Name + ' · ' + $c.How + '（驻留）'); Path = [string]$c.Path } }
    }
}
foreach ($g in ($gainRows | Sort-Object MB -Descending | Select-Object -First 5)) {
    if ($g.Path) { $card.Add('gain|' + $g.MB + '|' + $g.Text + '|' + $g.Path) }   # 第 4 段给「放行名单」窗指认用
    else { $card.Add('gain|' + $g.MB + '|' + $g.Text) }
}

# 名义收页：EmptyWorkingSet 只是把页让出去，活进程过两三分钟就摸回来，所以标 ≈
if ($idleRes -and [int]$idleRes.Trimmed -gt 0) {
    $card.Add('nom|≈' + [int]$idleRes.TrimMB + '|' + [int]$idleRes.Trimmed + ' 个进程收页（名义上限）')
}

# 回落：收了又长回来的，单列一段，不光报好消息
$dropRows = @()
foreach ($r in $script:rec) {
    $sv = $r.SettledMB
    if ($null -eq $sv) { $sv = $r.AfterMB }
    $d = [int]($sv - $r.BeforeMB)
    if ($d -gt 0) { $dropRows += [pscustomobject]@{ MB = $d; Text = ($r.Step + ' ' + [string]$r.Target + ' 收了又长回') } }
}
if ($idleRes -and [int]$idleRes.GainMB -lt -40) {
    $dropRows += [pscustomobject]@{ MB = [math]::Abs([int]$idleRes.GainMB); Text = '整体 · 收页后回落' }
}
foreach ($d in ($dropRows | Sort-Object MB -Descending | Select-Object -First 3)) {
    $card.Add('drop|-' + $d.MB + '|' + $d.Text)
}

$muteParts = @()
# 一行收益都没有的时候，先说清“为什么空”，否则卡片像出错
$hasGain = ($gainRows.Count -gt 0) -or ($idleRes -and [int]$idleRes.Trimmed -gt 0) -or ($purgeRes -and [int]$purgeRes.GainMB -gt 0)
if (-not $hasGain) { $muteParts += '没有可回收的闲置进程' }
if ($idleRes) {
    $muteParts += ('没碰 ' + [int]$idleRes.White + ' 个：在动 ' + [int]$idleRes.Active + ' · 太小或刚启动 ' + [int]$idleRes.Skip)
    if ([int]$idleRes.CloseFail -gt 0) { $muteParts += ('请求了没退 ' + [int]$idleRes.CloseFail + ' 个') }
}
if ($script:notes.Count -gt 0) { $muteParts += ('提示 ' + $script:notes.Count + ' 条') }
if ($muteParts.Count -gt 0) { $card.Add('mute|' + ($muteParts -join ' · ')) }

$resPath = Join-Path $Root 'optimize_result.txt'
$ackPath = Join-Path $Root 'optimize_result.ack'
$ackSeen = $null
if (Test-Path -LiteralPath $ackPath) { $ackSeen = (Get-Item -LiteralPath $ackPath).LastWriteTime }
$uiOn = @(Get-Process -Name NotchMon -ErrorAction SilentlyContinue).Count -gt 0

Say ''
Say $msg
# 跑完核对一次音频状态：变了就写红字，绝不自己动手修（"修"会把小事变成大事，见 5.9.3）
$audioNow = Get-AudioState
if ($audioNow -ne 'Running' -and $script:audioAtStart -eq 'Running') {
    LogLine ('!! 安全 | 音频服务从 Running 变成 ' + $audioNow + ' —— 本轮没有音频动作，请立刻 sc queryex Audiosrv 取证')
    Say ('  !! 音频服务状态异常（本轮未触碰它）：' + $audioNow)
}
LogLine ('===== 结束 reclaimed=' + [math]::Round($reclaimed, 0) + 'MB free=' + $freeNow + 'GB =====')

$cardShown = $false
if ($uiOn) {
    try {
        [IO.File]::WriteAllText($resPath, ($card -join "`r`n"), (New-Object System.Text.UTF8Encoding($false)))
        # 等界面回执，最多两轮 6 秒；第二轮先把文件重写一遍（新时间戳），
        # 免得界面那边刚好错过了第一次时间戳变化就彻底没反应
        for ($round = 0; $round -lt 2 -and -not $cardShown; $round++) {
            if ($round -eq 1) {
                Start-Sleep -Milliseconds 300
                [IO.File]::WriteAllText($resPath, ($card -join "`r`n"), (New-Object System.Text.UTF8Encoding($false)))
            }
            for ($i = 0; $i -lt 60; $i++) {
                Start-Sleep -Milliseconds 100
                if (Test-Path -LiteralPath $ackPath) {
                    $ai = (Get-Item -LiteralPath $ackPath).LastWriteTime
                    if ($null -eq $ackSeen -or $ai -gt $ackSeen) { $cardShown = $true; break }
                }
            }
        }
        LogLine ('card | 写入 ' + $resPath + '，界面回执=' + $cardShown)
    } catch {
        LogLine ('card | 写结果文件失败 ' + $_.Exception.Message + '，退回文本框')
    }
} else {
    LogLine 'card | 界面没在跑，直接弹文本框'
}

Remove-Item -LiteralPath (Join-Path $Root 'optimize_progress.txt') -Force -ErrorAction SilentlyContinue
Remove-Item -LiteralPath (Join-Path $Root 'diag\optimize.lock') -Force -ErrorAction SilentlyContinue
Write-State 'done'

if (-not $cardShown) {
    $wsh2 = New-Object -ComObject WScript.Shell
    # 卡片没出来才兜底。8 秒自动关：早先设成 0（永不关）会把计划任务卡在 Running，
    # 之后每次 /run 都被系统忽略，界面点一下毫无反应。8 秒够看清结论，又不堵通道。
    [void]$wsh2.Popup($msg, 8, '一键优化汇总', 64)
}
exit 0
