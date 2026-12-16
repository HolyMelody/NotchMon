#  IdleScan —— 点一次优化后先“静观”一段时间，再按实测增量决定收工作集还是关进程
#
#  由 Optimize.ps1 dot-source 调用：Invoke-IdleScan -ObserveSec 90 -Apply
#  单独验收：idle-test.ps1（见同目录）
#
#  判据只有一条：这几十秒里它到底动没动。
#    ΔCPU < 0.05 秒  且  ΔIO < 200 KB   → 闲
#  终身均值（CPU累计/运行时长）判不了“此刻闲”，只当趋势看，不参与分级。
#  回收口径一律按“可用物理内存”的实测差，不按进程自己报的内存。

# 根目录按脚本自身位置算：装到 Program Files 或解压到别的盘都能跑。
# （被 Optimize.ps1 dot-source 时 $Root 已经由调用方给好，直接用）
if (-not $Root) { $Root = Split-Path -Parent $PSCommandPath }

$IdleWinSrc = @'
using System;
using System.Collections.Generic;
using System.Runtime.InteropServices;
using System.Text;

public class IdleWin {
    public delegate bool EnumProc(IntPtr h, IntPtr l);
    [StructLayout(LayoutKind.Sequential)]
    public struct IoCounters {
        public ulong ReadOperationCount; public ulong WriteOperationCount; public ulong OtherOperationCount;
        public ulong ReadTransferCount;  public ulong WriteTransferCount;  public ulong OtherTransferCount;
    }
    [DllImport("user32.dll")] public static extern bool EnumWindows(EnumProc cb, IntPtr l);
    [DllImport("user32.dll")] public static extern bool IsWindowVisible(IntPtr h);
    [DllImport("user32.dll")] public static extern bool IsIconic(IntPtr h);
    [DllImport("user32.dll")] public static extern int GetWindowTextLength(IntPtr h);
    [DllImport("user32.dll")] public static extern uint GetWindowThreadProcessId(IntPtr h, out uint pid);
    [DllImport("user32.dll")] public static extern IntPtr GetForegroundWindow();
    [DllImport("user32.dll")] public static extern IntPtr GetShellWindow();
    [DllImport("dwmapi.dll")] public static extern int DwmGetWindowAttribute(IntPtr h, int attr, out int val, int sz);
    [DllImport("psapi.dll", SetLastError=true)] public static extern bool EmptyWorkingSet(IntPtr h);
    [DllImport("kernel32.dll", SetLastError=true)] public static extern IntPtr OpenProcess(int access, bool inherit, int pid);
    [DllImport("kernel32.dll", SetLastError=true)] public static extern bool CloseHandle(IntPtr h);
    [DllImport("kernel32.dll", SetLastError=true)] public static extern bool GetProcessIoCounters(IntPtr h, out IoCounters c);

    // 每个 PID：可见顶层窗口数、其中最小化的个数（clokaked 的 UWP 窗口不算）
    public static Dictionary<uint, int[]> MapWindows(out uint fgPid) {
        var map = new Dictionary<uint, int[]>();
        IntPtr fg = GetForegroundWindow();
        uint fpid = 0;
        if (fg != IntPtr.Zero) GetWindowThreadProcessId(fg, out fpid);
        fgPid = fpid;
        IntPtr shell = GetShellWindow();
        EnumWindows(delegate(IntPtr h, IntPtr l) {
            if (h == shell) return true;
            if (!IsWindowVisible(h)) return true;
            if (GetWindowTextLength(h) == 0) return true;
            int cloak = 0;
            DwmGetWindowAttribute(h, 14, out cloak, 4);
            if (cloak != 0) return true;
            uint pid = 0;
            GetWindowThreadProcessId(h, out pid);
            if (pid == 0) return true;
            int[] v = map.ContainsKey(pid) ? map[pid] : new int[] { 0, 0 };
            v[0] += 1;
            if (IsIconic(h)) v[1] += 1;
            map[pid] = v;
            return true;
        }, IntPtr.Zero);
        return map;
    }

    public static long Io(int pid) {
        IntPtr h = OpenProcess(0x1000, false, pid);   // QUERY_LIMITED_INFORMATION
        if (h == IntPtr.Zero) return -1;
        IoCounters c;
        bool ok = GetProcessIoCounters(h, out c);
        CloseHandle(h);
        if (!ok) return -1;
        return (long)(c.ReadTransferCount + c.WriteTransferCount);
    }

    public static bool Trim(int pid) {
        IntPtr h = OpenProcess(0x0100 | 0x0400 | 0x1000, false, pid);
        if (h == IntPtr.Zero) return false;
        bool ok = EmptyWorkingSet(h);
        CloseHandle(h);
        return ok;
    }

    // 可用物理内存：GlobalMemoryStatusEx 是纯内核调用，0 毫秒；
    // 原来走 Get-CimInstance Win32_OperatingSystem 一次要 3.6 秒，一轮里要问 4 次
    [StructLayout(LayoutKind.Sequential)] public struct MemStatus {
        public uint dwLength; public uint dwMemoryLoad;
        public ulong ullTotalPhys; public ulong ullAvailPhys;
        public ulong ullTotalPageFile; public ulong ullAvailPageFile;
        public ulong ullTotalVirtual; public ulong ullAvailVirtual;
        public ulong ullAvailExtendedVirtual;
    }
    [DllImport("kernel32.dll", SetLastError = true)] public static extern bool GlobalMemoryStatusEx(ref MemStatus m);
    public static long AvailMBs() {
        MemStatus m = new MemStatus(); m.dwLength = (uint)Marshal.SizeOf(typeof(MemStatus));
        if (!GlobalMemoryStatusEx(ref m)) return 0;
        return (long)(m.ullAvailPhys / 1048576UL);
    }
}
'@

# 编译好的程序集缓存成 dll：原来每次 dot-source 都要现编一遍 C#，实测量 11.1 秒，
# 机器一忙（cargo/豆包）还能更久，卡片就一直停在“准备中”。缓存后加载只要几十毫秒。
$IdleDllDir = Join-Path $Root 'bin'
$IdleDll    = Join-Path $IdleDllDir 'IdleWin.dll'
if (-not ('IdleWin' -as [type])) {
    if (-not (Test-Path -LiteralPath $IdleDll)) {
        try {
            New-Item -ItemType Directory -Force -Path $IdleDllDir | Out-Null
            Add-Type -TypeDefinition $IdleWinSrc -OutputAssembly $IdleDll -ErrorAction SilentlyContinue
        } catch {}
    }
    $loaded = $false
    if (Test-Path -LiteralPath $IdleDll) {
        try { Add-Type -Path $IdleDll -ErrorAction Stop; $loaded = $true } catch { $loaded = $false }
    }
    if (-not $loaded -or -not ('IdleWin' -as [type])) {
        Add-Type -TypeDefinition $IdleWinSrc -ErrorAction Stop      # 缓存坏了/目录不可写：退回现编
    }
}

# 白名单：名字命中就排除；系统/服务宿主/安全/代理/输入法/浏览器/工作软件一律不碰
$IdleWhite = @(    'system','registry','memory compression','idle','smss','csrss','wininit','winlogon',
    'services','lsass','svchost','fontdrvhost','dwm','sihost','ctfmon','textinputhost',
    'explorer','searchhost','searchindexer','startmenuexperiencehost','shellexperiencehost',
    'runtimebroker','msmpeng','nissrv','securityhealth','securityhealthsystray',
    'vmmem','vmwp','wslservice','docker','vmmemwsl',
    'audiodg','spoolsv','taskhostw','dllhost','wmiprvse','officeclicktorun','office',
    'mihomo','clash','v2ray','sing-box','nekoray',
    'notchmon','notchmonsens','winshun','winshunlite','devinservice','devin',
    'powershell','pwsh','conhost','windowsterminal',
    'doubao','workbuddy',
    'chrome','msedge','msedgewebview2','firefox','brave','opera','vivaldi','browser',
    'chsime','ime','wechat','weixin',
    # 托盘常驻/同步/通讯/办公：杀掉会丢数据或丢同步状态，宁可少收几 MB
    'onedrive','dropbox','googledrivefs','baidunetdisk','aliyundrive','quark',
    'everything','snipaste','utools','powertoys','listary','nvcontainer',
    'applicationframehost','winword','excel','powerpnt','onenote','outlook','wps','et','wpp',
    'teams','ms-teams','slack','discord','telegram','qq','tim','dingtalk','feishu','lark'
)

# 连“收工作集”都不该碰的：收了立刻原样长回去，或者收了会卡
$IdleTrimBlock = @(
    'system','registry','memory compression','idle',
    'vmmem','vmwp','wslservice','docker',
    'msmpeng','nissrv','audiodg','dwm',
    'doubao','notchmon','notchmonsens','powershell','pwsh','conhost'
)

# 放行名单（policy.jsonl，由界面「放行名单…」窗和卡片按钮维护）：命中的进程一律不动，连收页都不碰
$script:PolNames = @()    # 精确进程名（小写、不含 .exe）
$script:PolPaths = @()    # 全路径（小写、反斜杠）
$script:PolCount = 0
$script:PolExpired = 0    # 过了有效期、这次不生效的条数（只在日志里报一句）
$PolFile = Join-Path (Split-Path -Parent $MyInvocation.MyCommand.Path) 'policy.jsonl'
if (-not (Test-Path -LiteralPath $PolFile)) { $PolFile = Join-Path (Split-Path -Parent $PSCommandPath) 'policy.jsonl' }
if (Test-Path -LiteralPath $PolFile) {
    foreach ($ln in @(Get-Content -LiteralPath $PolFile -Encoding UTF8 -ErrorAction SilentlyContinue)) {
        $t = ([string]$ln).Trim()
        if (-not $t -or -not $t.StartsWith('{')) { continue }
        try { $o = $t | ConvertFrom-Json } catch { continue }
        if (-not $o) { continue }
        if ($null -ne $o.on -and -not [bool]$o.on) { continue }        # 停用的条目留着但不生效
        # 有效期：exp 是“最后有效日”，过了这一天的条目不生效（界面上点「启用」就续 30 天）
        if ($o.exp) {
            $exp = $null
            try { $exp = [datetime]::ParseExact(([string]$o.exp), 'yyyy-MM-dd', $null) } catch { $exp = $null }
            if ($exp -and $exp.Date -lt (Get-Date).Date) { $script:PolExpired++; continue }
        }
        if ($o.name) { $script:PolNames += ([string]$o.name).ToLower() }
        if ($o.exe)  { $script:PolPaths += ([string]$o.exe).ToLower().Replace('/', '\') }
    }
    $script:PolCount = $script:PolNames.Count + $script:PolPaths.Count
}

# 安全边界（2026-12-13 音频事故之后加）：系统服务宿主、音频引擎、桌面壳、豆包系一律不动。
# 读不到进程名也当"受保护"处理 —— 宁可少关一个，不要误关一个。
function Idle-Protected($proc) {
    $n = ''
    try { $n = ([string]$proc.ProcessName).ToLowerInvariant() } catch { return $true }
    if ($n -like '*doubao*' -or $n -like '*notchmon*') { return $true }
    $deny = @('svchost','csrss','winlogon','wininit','smss','services','lsass','dwm','audiodg',
              'ctfmon','sihost','taskhostw','wmiprvse','powershell','pwsh','explorer')
    return ($deny -contains $n)
}

function Idle-PolicyHit([string]$name, [string]$path) {
    if ($script:PolNames.Count -gt 0) {
        $n = ([string]$name).ToLower()
        if ($n.EndsWith('.exe')) { $n = $n.Substring(0, $n.Length - 4) }
        foreach ($w in $script:PolNames) { if ($n -eq $w) { return $true } }
    }
    if ($path -and $script:PolPaths.Count -gt 0) {
        $xp = ([string]$path).ToLower().Replace('/', '\')
        foreach ($w in $script:PolPaths) { if ($xp -eq $w) { return $true } }
    }
    return $false
}

function Idle-IsWhite([string]$name, [string]$cmd) {
    if (-not $name) { return $true }
    # 原生快照给的名字带 .exe（Doubao.exe），这里必须剥掉再比对 ——
    # 不然整张白名单形同虚设，上一轮就是这么把 Doubao 自己当成“无窗口真闲”给关掉的。
    $n = $name.ToLower()
    if ($n.EndsWith('.exe')) { $n = $n.Substring(0, $n.Length - 4) }
    foreach ($w in $IdleWhite) { if ($n -eq $w) { return $true } }   # 只认全名，别用子串：'idle' 会误伤 idleblob 这类
    if ($cmd -and $cmd -match '(?i)(\bsetup\b|install|msiexec|uninstall|update|/patch)') { return $true }
    return $false
}

function Idle-AvailMB {
    # GlobalMemoryStatusEx（C# 里 0 毫秒）；原来 Get-CimInstance Win32_OperatingSystem 一次 3.6 秒
    try { return [int][IdleWin]::AvailMBs() } catch { return 0 }
}

$SnapExe = Join-Path $Root 'NotchMon.exe'
$SnapOut = Join-Path $Root 'diag\snap_run.txt'

# 原生一次性快照：NotchMon.exe --snap <文件>。337 个进程 0.1 秒出全表（PowerShell 逐进程
# 开句柄要 9 秒，机器一忙就是几十秒，这才是“说 6 秒实际 3 分钟”的主因）
function Idle-Snapshot {
    if (Test-Path -LiteralPath $SnapExe) {
        try {
            Remove-Item -LiteralPath $SnapOut -Force -ErrorAction SilentlyContinue
            & $SnapExe --snap $SnapOut | Out-Null
            if (Test-Path -LiteralPath $SnapOut) {
                $fgv = 0
                $win = @{}
                $rows = @()
                foreach ($ln in [IO.File]::ReadAllLines($SnapOut, [Text.Encoding]::UTF8)) {
                    if ($ln.StartsWith('#')) {
                        if ($ln -match 'fg=(\d+)') { $fgv = [int]$matches[1] }
                        continue
                    }
                    if ($ln.StartsWith('w|')) {
                        $wf = $ln.Split('|')
                        if ($wf.Count -ge 4) { $win[[int]$wf[1]] = @([int]$wf[2], [int]$wf[3]) }
                        continue
                    }
                    $rows += $ln
                }
                $d = @{}
                foreach ($ln in $rows) {
                    $f = $ln.Split('|')
                    if ($f.Count -lt 8) { continue }
                    $k = [int]$f[0]
                    if ($k -le 0) { continue }
                    $w = 0; $m = 0
                    if ($win.ContainsKey($k)) { $w = $win[$k][0]; $m = $win[$k][1] }
                    $age = [int]$f[3]
                    if ($age -lt 0) { $age = 0 }
                    $d[$k] = [pscustomobject]@{
                        Pid = $k; Name = $f[1]
                        WS = [int64]([int64]$f[2] * 1048576); PM = [int64]0
                        CPU = ([double]$f[4]) / 1000.0
                        IO = [int64]([int64]$f[5] * 1024)
                        Start = (Get-Date).AddSeconds(-$age); Wins = $w; Minim = $m
                    }
                }
                if ($d.Count -gt 0) { return @{ Procs = $d; FgPid = $fgv; Fast = $true } }
            }
        } catch { }
    }
    return (Idle-SnapshotLegacy)
}

function Idle-SnapshotLegacy {
    $fg = [uint32]0
    $maps = $null
    try { $maps = [IdleWin]::MapWindows([ref]$fg) } catch {}
    $d = @{}
    foreach ($p in (Get-Process -ErrorAction SilentlyContinue)) {
        try {                                  # 采样的一瞬间进程可能已经退出，单条失败不能拖垮整张表
            $st = $null
            try { $st = $p.StartTime } catch {}
            $wins = 0; $minim = 0
            if ($maps -and $maps.ContainsKey([uint32]$p.Id)) { $wins = $maps[[uint32]$p.Id][0]; $minim = $maps[[uint32]$p.Id][1] }
            $d[$p.Id] = [pscustomobject]@{
                Pid = $p.Id; Name = $p.ProcessName
                WS = [int64]$p.WorkingSet64; PM = [int64]$p.PrivateMemorySize64
                CPU = $p.TotalProcessorTime.TotalSeconds
                IO = [IdleWin]::Io($p.Id)
                Start = $st; Wins = $wins; Minim = $minim
            }
        } catch { }
    }
    return @{ Procs = $d; FgPid = [int]$fg; Fast = $false }
}

function Invoke-IdleScan {
    param(
        [int]$ObserveSec = 90,
        [int]$MinAgeMin = 10,      # 只动“至少跑了这么多分钟”的进程，防止刚启动的还在初始化就被碰
        [switch]$Apply,
        [scriptblock]$Log = $null,
        [switch]$Quiet
    )
    # 许可策略唯一落点为 src/nm_safety.h；独立脚本必须镜像其默认拒绝策略。
    # 此处独立 fail-closed，不依赖主程序/头文件是否随包存在；不扫描、不裁工作集、不关闭进程。
    $memoryActionsEnabled = $false
    if (-not $memoryActionsEnabled) {
        if ($Log) { & $Log '扫描/收页/进程处理已暂停；本轮未执行' }
        elseif (-not $Quiet) { Write-Host '扫描/收页/进程处理已暂停；本轮未执行' }
        return [pscustomobject]@{ Blocked = $true; Reason = 'memory actions paused'; A1 = @(); A1g = @(); A2 = @(); B = @(); White = 0; BeforeMB = -1; AfterMB = -1; Trimmed = 0; Closed = 0; TrimTry = 0; CloseFail = 0; GainMB = $null; TrimMB = 0; ClosedList = @(); ActMB = -1; Active = 0; Skip = 0; Policy = 0; HistTicks = 0; ObservedSec = 0 }
    }
    if ($ObserveSec -lt 4)  { $ObserveSec = 4 }
    if ($ObserveSec -gt 180) { $ObserveSec = 180 }

    $logFile = Join-Path $Root 'idlescan.log'
    $logf = {
        param([string]$s)
        if ($Log) { & $Log $s }
        else {
            try {
                if ((Test-Path -LiteralPath $logFile) -and (Get-Item -LiteralPath $logFile).Length -gt 512KB) {
                    Move-Item -LiteralPath $logFile -Destination ($logFile + '.1') -Force -ErrorAction SilentlyContinue
                }
            } catch {}
            Add-Content -LiteralPath $logFile -Value ((Get-Date -Format 'yyyy-MM-dd HH:mm:ss') + '  ' + $s) -Encoding UTF8
        }
    }
    $say = { param([string]$s) if (-not $Quiet) { Write-Host $s } }

    # 进度写盘：只换阶段名，起点/总时长沿用卡片已经报出去的那一份（不然倒计时会一次次重开、一次比一次长）
    function Idle-Prog([string]$label) {
        try {
            $p = Join-Path $Root 'optimize_progress.txt'
            $start = 0; $total = 0
            if (Test-Path -LiteralPath $p) {
                $f = ([IO.File]::ReadAllText($p)) -split '\|'
                if ($f.Count -ge 4) { $total = [int]$f[2]; $start = [long]$f[3] }
            }
            if ($start -le 0) { $start = [long][math]::Floor(([DateTime]::UtcNow - [DateTime]'1970-01-01').TotalSeconds) }
            if ($total -le 0) { $total = 120 }
            [IO.File]::WriteAllText($p, ('prog|' + $label + '|' + $total + '|' + $start),
                (New-Object Text.UTF8Encoding($false)))
        } catch {}
    }

    # ---------------- 常驻采样历史（NotchMon.exe 每 10 秒写一次 idle_hist.txt） ----------------
    # 有 ≥6 档（≈60 秒）历史：观察窗口缩到 6 秒，只做“现在确实没动”的确认；
    # 没有历史（刚开机 / 界面没起）：退回 90 秒现场观察，行为与以前一致。
    $histPath = Join-Path $Root 'idle_hist.txt'
    $hist = @{}
    $histTicks = 0
    $histAge = 9999
    if (Test-Path -LiteralPath $histPath) {
        try {
            $histAge = [int]((Get-Date) - (Get-Item -LiteralPath $histPath).LastWriteTime).TotalSeconds
            if ($histAge -lt 30) {
                foreach ($ln in [IO.File]::ReadAllLines($histPath, [Text.Encoding]::UTF8)) {
                    if ($ln.StartsWith('#')) {
                        if ($ln -match 'ticks=(\d+)') { $histTicks = [int]$matches[1] }
                        continue
                    }
                    $f = $ln.Split('|')
                    if ($f.Count -lt 10) { continue }
                    $hist[[int]$f[0]] = [pscustomobject]@{
                        Name = $f[1]; WS = [int]$f[2]; Age = [int]$f[3]; Cov = [int]$f[4]; Act = [int]$f[5]
                        DCpu = [double]$f[6]; DIoKB = [int]$f[7]; Wins = [int]$f[8]; Minim = [int]$f[9]
                    }
                }
            }
        } catch { $hist = @{}; $histTicks = 0 }
    }
    $quick = ($histTicks -ge 6 -and $hist.Count -gt 0)
    # 只要有 1 档历史（≈10 秒前的现场），就值得用 20 秒补证；一档都没有才走现场观察，而且最多 30 秒。
    # 以前这里会退回 90 秒甚至 180 秒，是“点一下要等三五分钟”的主要来源之一。
    $half = ($histTicks -ge 1 -and $hist.Count -gt 0)
    if ($ObserveSec -lt 4) { $ObserveSec = 4 }
    if ($quick -and $ObserveSec -gt 6) { $ObserveSec = 6 }
    elseif ($half -and $ObserveSec -gt 20) { $ObserveSec = 20; $quick = $true }
    elseif ($ObserveSec -gt 30) { $ObserveSec = 30 }
    if ($quick -and $histTicks -lt 6) {
        & $logf ('证据：常驻采样 ' + $histTicks + ' 档（≈' + ($histTicks * 10) + ' 秒，' + $histAge + ' 秒前刚更新，' + $hist.Count + ' 个进程）→ 现场补 ' + $ObserveSec + ' 秒确认')
    }
    elseif ($quick) {
        & $logf ('证据：常驻采样 ' + $histTicks + ' 档（≈' + ($histTicks * 10) + ' 秒，' + $histAge + ' 秒前刚更新，' + $hist.Count + ' 个进程）→ 现场只补 ' + $ObserveSec + ' 秒确认')
    }
    else {
        & $logf ('证据不足（历史 ' + $histTicks + ' 档、' + $histAge + ' 秒前）→ 退回 ' + $ObserveSec + ' 秒现场观察')
    }

    # ---------------- 历史直判（首选路径） ----------------
    # 界面每 10 秒已把 138 个进程的驻留/年龄/CPU/IO/窗口数写进 idle_hist.txt。
    # 直接拿这 120 秒的实测当证据：不 spawn 快照、不查 CIM、不空等 —— 整段从几分钟压到 0.1 秒。
    # 只有界面没跑 / 文件太旧（>30 秒）才退回下面的现场观察。
    $histDirect = ($histTicks -ge 3 -and $hist.Count -gt 0)
    $obsReal = 0
    $swPhase = [Diagnostics.Stopwatch]::StartNew()
    $cmdMap = @{}
    if ($histDirect) {
        & $logf ('证据：常驻采样 ' + $histTicks + ' 档（≈' + ($histTicks * 10) + ' 秒，' + $histAge + ' 秒前刚更新，' + $hist.Count + ' 个进程）→ 直接判定，不再现场观察')
        $avail0 = Idle-AvailMB
        Idle-Prog '判定中'
        $base = @{ Procs = @{}; FgPid = 0 }
        $agg = @{}
        foreach ($k in @($hist.Keys)) {
            $h = $hist[$k]
            $tk = 1
            if ($h.Cov -gt 0) { $tk = $h.Cov }
            $base.Procs[[int]$k] = [pscustomobject]@{
                Pid = [int]$k; Name = $h.Name
                WS = [int64]($h.WS * 1MB); PM = [int64]($h.WS * 1MB); CPU = 0.0; IO = [int64](-1)
                Start = (Get-Date).AddSeconds(-$h.Age); Wins = [int]$h.Wins; Minim = [int]$h.Minim
            }
            # 折算成和“现场观察”同口径的增量：zeros = 一个档都没动，dC/dI = 整段累计
            $agg[[int]$k] = [pscustomobject]@{
                n = $tk; zeros = ($tk - [int]$h.Act)
                dC = ([double]$h.DCpu * $tk / 1000.0); dI = [int64]($h.DIoKB * $tk * 1024)
            }
        }
        $hist = @{}          # 活动性已经折进 agg，别再拿旧表二次否决
        $obsReal = $histTicks * 10
    }

    if (-not $histDirect) {
    $avail0 = Idle-AvailMB
    & $logf ('观察 ' + $ObserveSec + ' 秒…（起点可用 ' + [math]::Round($avail0/1024,2) + ' GB）')
    Idle-Prog '静观中'

    $base = Idle-Snapshot
    # 命令行一次问全表：原来在分类循环里按进程逐条 Get-CimInstance，一百来个候选就是一两分钟，
    # 这才是“说 6 秒、实际扫了 5 分钟”的主因（日志时间戳能对上）
    $cmdMap = @{}
    try {
        foreach ($c in (Get-CimInstance Win32_Process -ErrorAction SilentlyContinue | Select-Object ProcessId, CommandLine)) {
            if ($c.ProcessId) { $cmdMap[[int]$c.ProcessId] = [string]$c.CommandLine }
        }
    } catch {}
    $agg = @{}
    $swPhase = [Diagnostics.Stopwatch]::StartNew()
    $deadline = (Get-Date).AddSeconds($ObserveSec)   # 按墙钟算：说 90 秒就 90 秒，不被采样开销拖长
    $iter = 0
    $iterMax = [int]([math]::Max(1, [math]::Floor($ObserveSec / 5)))
    if ($ObserveSec -le 10) { $iterMax = 1 }         # 短观察只要“前后两次快照”，多跑一轮就是白等一次快照的时间
    while ((Get-Date) -lt $deadline -and $iter -lt $iterMax) {
        $iter++
        Idle-Prog '静观中'          # 观察期间每轮摸一次进度文件：卡片就不会把“正在等”误判成“卡住了”
        $left = [math]::Min(5, [math]::Max(1, ($deadline - (Get-Date)).TotalSeconds))
        Start-Sleep -Milliseconds ([int]([math]::Min(5, $left) * 1000))
        $cur = Idle-Snapshot
        foreach ($b in $base.Procs.Values) {
            if (-not $cur.Procs.ContainsKey($b.Pid)) { continue }
            $c = $cur.Procs[$b.Pid]
            $dc = $c.CPU - $b.CPU
            $di = 0
            if ($b.IO -ge 0 -and $c.IO -ge 0) { $di = $c.IO - $b.IO }
            if (-not $agg.ContainsKey($b.Pid)) { $agg[$b.Pid] = [pscustomobject]@{ n = 0; zeros = 0; dC = 0.0; dI = [int64]0 } }
            $a = $agg[$b.Pid]
            $a.n += 1
            $a.dC += $dc
            $a.dI += $di
            if ($dc -lt 0.02 -and $di -lt 200KB) { $a.zeros += 1 }
        }
        $base = $cur
    }
    }

    # 用最后一次快照的现状（内存/窗口/名字）来出清单
    if (-not $histDirect) { $obsReal = [int]$swPhase.Elapsed.TotalSeconds }   # “说 6 秒、实际多久”直接写进日志，不用再猜
    $swPhase.Restart()
    $fgPid = $base.FgPid
    $A1 = @(); $A1g = @(); $A2 = @(); $B = @(); $C = 0; $CAct = 0; $CSkip = 0; $CPol = 0
    foreach ($p in $base.Procs.Values) {
        if (-not $agg.ContainsKey($p.Pid)) { $C++; continue }
        # 放行名单：先按名字对（零成本）；路径要等“确实闲着、又够大”才去问，
        # 不然 337 个进程逐个取 Path 就要 6 秒（还不含权限被拒的异常开销）
        if (Idle-PolicyHit $p.Name '') { $CPol++; $C++; continue }
        $a = $agg[$p.Pid]
        # 历史否决：过去两分钟里动过一次（哪怕这 6 秒刚好安静），也不当闲置 —— 主要是防周期醒来的进程被误杀
        $h = if ($hist.Count -gt 0) { $hist[$p.Pid] } else { $null }
        if ($h -and $h.Cov -ge 6 -and $h.Act -gt 0) { $CAct++; $C++; continue }
        $wsMB = [int]($p.WS / 1MB)
        $idle = ($a.n -gt 0 -and $a.zeros -eq $a.n -and $a.dC -lt 0.05 -and $a.dI -lt 200KB)
        if (-not $idle) { $CAct++; $C++; continue }
        if ($wsMB -lt 50) { $CSkip++; $C++; continue }
        if ($p.Pid -eq $fgPid) { $CSkip++; $C++; continue }
        $ageMin = 999
        if ($p.Start) { try { $ageMin = ((Get-Date) - $p.Start).TotalMinutes } catch {} }
        if ($ageMin -lt $MinAgeMin) { $CSkip++; $C++; continue }   # 刚起来的别碰
        # 走到这里说明它“真闲、够大、跑得够久”，才值得花一次句柄去取路径对名单
        if ($script:PolPaths.Count -gt 0) {
            $polPath = ''
            try { $polPath = [string](Get-Process -Id $p.Pid -ErrorAction Stop).Path } catch {}
            if ($polPath -and (Idle-PolicyHit $p.Name $polPath)) { $CPol++; $C++; continue }
        }
        $cmd = ''
        try { $cmd = [string]$cmdMap[[int]$p.Pid] } catch {}

        # 连“收工作集”都不该碰的：收了立刻长回去，或收了会卡（WSL 换页/杀毒重扫/豆包正在说话）
        $trimBlock = $false
        $nm = $p.Name.ToLower()
        if ($nm.EndsWith('.exe')) { $nm = $nm.Substring(0, $nm.Length - 4) }
        foreach ($w in $IdleTrimBlock) { if ($nm -eq $w) { $trimBlock = $true; break } }
        if ($trimBlock) { $CSkip++; $C++; continue }

        $rec = [pscustomobject]@{
            Pid = $p.Pid; Name = $p.Name; WS = $wsMB; PM = [int]($p.PM/1MB)
            DCpu = [math]::Round($a.dC,3); DIoKB = [int]($a.dI/1KB)
            Wins = $p.Wins; Minim = $p.Minim; AgeMin = [int]$ageMin
        }
        $whiteIt = Idle-IsWhite $p.Name $cmd
        # 有窗口但真闲、又不是白名单里的“数据持有者”：发 WM_CLOSE 让它自己退
        # （有未保存内容它会自己弹框问，这时就不再强来，只收页 —— 决定权还在你手上）
        if (($p.Minim -gt 0 -or $p.Wins -gt 0) -and -not $whiteIt -and $wsMB -ge 30) {
            $rec | Add-Member Why '有窗口但真闲（请求正常关闭）'; $A1g += $rec; $A2 += $rec
        }
        elseif ($p.Minim -gt 0) { $rec | Add-Member Why '最小化挂着（只收页，不关）'; $A2 += $rec; $B += $rec }
        elseif ($p.Wins -gt 0) { $rec | Add-Member Why '有窗口但没在动（只收页，不关）'; $A2 += $rec; $B += $rec }
        elseif ($whiteIt -and $wsMB -ge 50) { $rec | Add-Member Why '白名单但无窗口（只收页，不关）'; $A2 += $rec }
        elseif ($wsMB -ge 100) { $rec | Add-Member Why '无窗口、真闲、够大（收页 + 关掉）'; $A1 += $rec }
        else { $rec | Add-Member Why '无窗口、小（只收页）'; $A2 += $rec }
    }

    $sum1 = [int](($A1 | Measure-Object WS -Sum).Sum)
    # A1g 的项同时也在 A2 里（先收页再请求关闭），汇总时要去重，别把同一块内存算两遍
    $A2rep = @($A2 | Where-Object { $_.Why -ne '有窗口但真闲（请求正常关闭）' })
    $sum2 = [int](($A2 | Measure-Object WS -Sum).Sum)
    $sum2r = [int](($A2rep | Measure-Object WS -Sum).Sum)
    $expNote = ''
    if ($script:PolExpired -gt 0) { $expNote = '（另有过期失效 ' + $script:PolExpired + ' 条）' }
    & $logf ('评估完成：A1 强关 ' + $A1.Count + ' 个（驻留 ' + $sum1 + ' MB）· A1g 请求关闭 ' + $A1g.Count + ' 个（驻留 ' + [int](($A1g | Measure-Object WS -Sum).Sum) + ' MB）· A2 收页 ' + $A2rep.Count + ' 个（驻留 ' + $sum2r + ' MB）· B 待定 ' + $B.Count + ' 个 · 放行名单跳过 ' + $CPol + ' 个' + $expNote + ' · 其余 ' + $C + '（观察 ' + $obsReal + ' 秒 / 评估 ' + [int]$swPhase.Elapsed.TotalSeconds + ' 秒）')
    foreach ($x in ($A1 | Sort-Object WS -Descending | Select-Object -First 8)) {
        & $logf ('  [A1] ' + $x.Name + ' pid=' + $x.Pid + ' 驻留 ' + $x.WS + ' MB ΔCPU ' + $x.DCpu + 's ΔIO ' + $x.DIoKB + ' KB 跑了 ' + $x.AgeMin + ' 分')
    }
    foreach ($x in ($A1g | Sort-Object WS -Descending | Select-Object -First 8)) {
        & $logf ('  [A1g] ' + $x.Name + ' pid=' + $x.Pid + ' 驻留 ' + $x.WS + ' MB ΔCPU ' + $x.DCpu + 's 跑了 ' + $x.AgeMin + ' 分（有窗口，请求关闭）')
    }
    foreach ($x in ($A2rep | Sort-Object WS -Descending | Select-Object -First 8)) {
        & $logf ('  [A2] ' + $x.Name + ' pid=' + $x.Pid + ' 驻留 ' + $x.WS + ' MB ΔCPU ' + $x.DCpu + 's ΔIO ' + $x.DIoKB + ' KB')
    }
    foreach ($x in ($B | Sort-Object WS -Descending | Select-Object -First 8)) {
        & $logf ('  [B ] ' + $x.Name + ' pid=' + $x.Pid + ' 驻留 ' + $x.WS + ' MB（' + $x.Why + '）')
    }

    if (-not $Apply) {
        & $say ('只报告：A1 ' + $A1.Count + ' · A2 ' + $A2rep.Count + ' · B ' + $B.Count + '，名义上限 ' + ($sum1 + $sum2r) + ' MB')
        return [pscustomobject]@{ A1 = $A1; A1g = $A1g; A2 = $A2; B = $B; White = $C; BeforeMB = $avail0; AfterMB = $avail0; Trimmed = 0; Closed = 0; TrimTry = 0; CloseFail = 0; GainMB = 0; TrimMB = 0; ClosedList = @(); ActMB = $avail0; Active = $CAct; Skip = $CSkip; Policy = $CPol; HistTicks = $histTicks; ObservedSec = $ObserveSec }
    }

    # 先收工作集（便宜、可逆、不丢状态），但要限速：
    # 十来个进程在同一瞬间 EmptyWorkingSet 会把页错误打满，机器看着像卡死（上一轮 -1130 MB 冒烟就是这么来的）
    $availAct = Idle-AvailMB          # 动手前这一刻的可用内存：卡片拿它当“起点”，不含前面 90 秒的自然波动
    $trimmed = 0
    $trimTry = 0
    $trimMB = 0
    if ($availAct -lt 3072) {
        & $logf ('可用只有 ' + [math]::Round($availAct/1024,2) + ' GB：这轮只关进程、不收工作集（内存越紧，收页越容易反噬）')
    }
    else {
        Idle-Prog '收页中'
        $n = 0
        foreach ($x in @($A2) + @($A1)) {
            $n++
            if ($n -gt 3) { Start-Sleep -Milliseconds 600; $n = 1 }   # 每批最多 3 个，批间 0.6 秒
            $trimTry++
            if ([IdleWin]::Trim($x.Pid)) { $trimmed++; $trimMB += [int]$x.WS }
            Start-Sleep -Milliseconds 300
        }
    }
    # 历史直判时，pid 可能已经被系统复用给别的程序（10–70 秒的空档里不是没可能）。
    # 动手前逐个核对“这个名字还在不在”，名字不对就整条丢掉，绝不错杀。
    $guard = {
        param($x)
        $p = Get-Process -Id $x.Pid -ErrorAction SilentlyContinue
        if (-not $p) { return $null }
        $a = $p.ProcessName.ToLower(); $b = ([string]$x.Name).ToLower()
        if ($b.EndsWith('.exe')) { $b = $b.Substring(0, $b.Length - 4) }
        if ($a -ne $b) { return $null }
        return $p
    }

    # 1) 有窗口但真闲的：只发 WM_CLOSE 请它自己退，等 3 秒；弹了保存/确认框就不强来
    $closed = 0; $closeFail = 0
    $closedList = @()
    foreach ($x in $A1g) {
        $p = & $guard $x
        if (-not $p) { continue }
        if (Idle-Protected $p) { continue }
        $xp2 = ''; try { $xp2 = [string]$p.Path } catch {}      # 路径要在关之前记，关完对象就失效了
        try {
            if (-not $p.CloseMainWindow()) { $closeFail++; & $logf ('  没关：' + $x.Name + ' pid=' + $x.Pid + '（不接受 WM_CLOSE），只收了页'); continue }
            $gone = $false
            for ($i = 0; $i -lt 12; $i++) {
                Start-Sleep -Milliseconds 250
                if (-not (Get-Process -Id $x.Pid -ErrorAction SilentlyContinue)) { $gone = $true; break }
            }
            if ($gone) {
                $closed++
                $closedList += [pscustomobject]@{ Name = $x.Name; WS = [int]$x.WS; How = '关闭窗口'; Path = $xp2 }
                & $logf ('  已关（正常退出）：' + $x.Name + ' pid=' + $x.Pid + '（驻留 ' + $x.WS + ' MB）')
            }
            else { $closeFail++; & $logf ('  没关：' + $x.Name + ' pid=' + $x.Pid + '（弹了保存/确认框或在忙，已放弃，不强杀）') }
        } catch { $closeFail++ }
    }
    # 2) 完全没有窗口的：直接关（没有未保存状态可丢）
    foreach ($x in $A1) {
        $p = & $guard $x
        if (-not $p) { continue }
        if (Idle-Protected $p) { continue }
        $xp2 = ''; try { $xp2 = [string]$p.Path } catch {}
        try {
            if ($p.MainWindowHandle -ne 0) { $p.CloseMainWindow() | Out-Null }
            else { Stop-Process -Id $x.Pid -Force -ErrorAction SilentlyContinue }
            Start-Sleep -Milliseconds 400
            if (-not (Get-Process -Id $x.Pid -ErrorAction SilentlyContinue)) {
                $closed++
                $closedList += [pscustomobject]@{ Name = $x.Name; WS = [int]$x.WS; How = '结束进程'; Path = $xp2 }
                & $logf ('  已关：' + $x.Name + ' pid=' + $x.Pid + '（驻留 ' + $x.WS + ' MB）')
            }
        } catch {}
    }

    $avail1 = Idle-AvailMB
    Idle-Prog '复核中'
    # 什么都没动的时候没必要再等 15 秒；动过才等它回稳
    $recheck = 3
    if (($trimmed + $closed) -gt 0) { $recheck = 15 }
    Start-Sleep -Seconds $recheck
    $avail2 = Idle-AvailMB
    & $logf ('动手：收工作集 ' + $trimmed + ' 个（尝试 ' + $trimTry + ' 个）· 关进程 ' + $closed + ' 个 · 请求了没退 ' + $closeFail + ' 个')
    & $logf ('可用：' + [math]::Round($avail0/1024,2) + ' GB → ' + [math]::Round($avail1/1024,2) + ' GB（+' + $recheck + ' 秒复核 ' + [math]::Round($avail2/1024,2) + ' GB）')
    & $say ('收工作集 ' + $trimmed + ' 个、关 ' + $closed + ' 个（请求未退 ' + $closeFail + ' 个）；可用 ' + [math]::Round($avail0/1024,2) + ' → ' + [math]::Round($avail2/1024,2) + ' GB')

    return [pscustomobject]@{
        A1 = $A1; A1g = $A1g; A2 = $A2; B = $B; White = $C
        BeforeMB = $avail0; AfterMB = $avail2
        Trimmed = $trimmed; Closed = $closed; TrimTry = $trimTry; CloseFail = $closeFail
        TrimMB = $trimMB; ClosedList = $closedList; ActMB = $availAct; Active = $CAct; Skip = $CSkip; Policy = $CPol; HistTicks = $histTicks; ObservedSec = $ObserveSec
        GainMB = [int]($avail2 - $avail0)
    }
}
