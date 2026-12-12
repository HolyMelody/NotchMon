# NotchMon 控制台：status / start / stop / restart / setup / tail
# 入口是根目录那 6 个 .bat，逻辑都放在这里，改一处即可。
param(
    [ValidateSet('status','start','stop','restart','setup','tail')][string]$Action = 'status',
    [switch]$Yes
)

$ErrorActionPreference = 'Continue'
$Root   = Split-Path -Parent $PSScriptRoot
$Exe    = Join-Path $Root 'NotchMon.exe'
$SensExe= Join-Path $Root 'NotchMonSens.exe'
$OptT   = 'NotchMonOptimize'
$SensT  = 'NotchMonSens'
$LogF   = Join-Path $Root 'optimize.log'
$HistF  = Join-Path $Root 'idle_hist.txt'
$ResF   = Join-Path $Root 'optimize_result.txt'
$ProgF  = Join-Path $Root 'optimize_progress.txt'

function W([string]$s, [string]$c = 'Gray') { Write-Host $s -ForegroundColor $c }
function Rule { W ('-' * 66) 'DarkGray' }

function Get-TaskInfo([string]$name) {
    $info = [pscustomobject]@{ Name = $name; Exists = $false; Status = '-'; LastRun = '-'; LastResult = '-' }
    try {
        # 单个任务加 /v 只要 0.2 秒（慢的是不带 /tn 的全量 /v），这里能拿到上次运行与结果码
        $out = & schtasks.exe /query /tn $name /fo LIST /v 2>&1
        if ($LASTEXITCODE -ne 0) { return $info }
        $info.Exists = $true
        foreach ($ln in $out) {
            $s = [string]$ln
            if     ($s -match '^\s*Status\s*:\s*(.*)$')        { $info.Status     = $matches[1].Trim() }
            elseif ($s -match '^\s*Last Run Time\s*:\s*(.*)$') { $info.LastRun    = $matches[1].Trim() }
            elseif ($s -match '^\s*Last Result\s*:\s*(.*)$')   { $info.LastResult = $matches[1].Trim() }
        }
    } catch { }
    return $info
}

function ZH([string]$s) {
    switch ($s) {
        'Running' { '运行中' }
        'Ready'   { '就绪' }
        default   { $s }
    }
}

function ParentName($childPid) {
    # 先读子进程记录里的 ParentProcessId，再查那个 pid —— 直接查自己只会查到自己的名字
    try {
        $c = Get-CimInstance Win32_Process -Filter ("ProcessId=" + [int]$childPid) -ErrorAction Stop
        if (-not $c) { return '父已退出' }
        $father = [int]$c.ParentProcessId
        if ($father -le 0) { return '?' }
        $p = Get-CimInstance Win32_Process -Filter ("ProcessId=" + $father) -ErrorAction Stop
        if ($p) { return [string]$p.Name }
        return '父已退出'
    } catch { return '?' }
}

function Show-Status {
    W ''
    W ('== NotchMon 状态  ' + (Get-Date).ToString('yyyy-MM-dd HH:mm:ss') + ' ==') 'Cyan'
    Rule

    $ui   = @(Get-Process -Name NotchMon     -ErrorAction SilentlyContinue)
    $sens = @(Get-Process -Name NotchMonSens -ErrorAction SilentlyContinue | Sort-Object StartTime)

    W '[进程]' 'White'
    if ($ui.Count -eq 1) {
        W ('  界面   正常   1 个 · PID ' + $ui[0].Id + ' · ' + [int]($ui[0].WorkingSet64 / 1MB) + ' MB · ' + $ui[0].Threads.Count + ' 线程 · ' + $ui[0].StartTime.ToString('HH:mm:ss') + ' 起') 'Green'
    } elseif ($ui.Count -eq 0) {
        W '  界面   没在跑   （点 start.bat 启动）' 'Yellow'
    } else {
        W ('  界面   多个   共 ' + $ui.Count + ' 个：PID ' + (($ui | ForEach-Object { $_.Id }) -join ', ')) 'Red'
    }

    if ($sens.Count -eq 1) {
        W ('  传感器 正常   1 个 · PID ' + $sens[0].Id + ' · ' + [int]($sens[0].WorkingSet64 / 1MB) + ' MB · 父 ' + (ParentName $sens[0].Id)) 'Green'
    } elseif ($sens.Count -eq 0) {
        W '  传感器 没在跑   （点 start.bat 会拉起计划任务）' 'Yellow'
    } else {
        W ('  传感器 异常   共 ' + $sens.Count + ' 个（只应该有 1 个，点 start.bat 会收敛成一个）') 'Red'
        foreach ($p in $sens) {
            W ('           · PID ' + $p.Id + '   父 ' + (ParentName $p.Id) + '   ' + $p.StartTime.ToString('MM-dd HH:mm'))
        }
    }

    $opt = Get-TaskInfo $OptT
    $sn  = Get-TaskInfo $SensT
    W '[计划任务]' 'White'
    if ($opt.Exists) {
        $c = if ($opt.Status -eq 'Running') { 'Yellow' } else { 'Green' }
        $rc = $opt.LastResult
        if ($rc -eq '267009') { $rc = '267009（实例还没退出）' }
        elseif ($rc -eq '0')  { $rc = '0（正常）' }
        W ('  ' + $OptT + '  ' + (ZH $opt.Status).PadRight(6) + ' 上次 ' + $opt.LastRun + '   结果 ' + $rc) $c
        if ($opt.Status -eq 'Running') { W '            （实例还挂着的话，下次点击会被忽略；stop.bat 或点“复位”可清）' 'Yellow' }
    } else {
        W ('  ' + $OptT + '  不存在   （跑一次 setup-task.bat 装任务，装完点优化不再弹 UAC）') 'Red'
    }
    if ($sn.Exists) {
        W ('  ' + $SensT.PadRight(20) + (ZH $sn.Status) + '   上次 ' + $sn.LastRun) 'Green'
    } else {
        W ('  ' + $SensT.PadRight(20) + '不存在   （setup-task.bat 可补装）') 'Red'
    }

    W '[状态文件]' 'White'
    if (Test-Path -LiteralPath $HistF) {
        $age = [int]((Get-Date) - (Get-Item -LiteralPath $HistF).LastWriteTime).TotalSeconds
        $ticks = 0
        try { $head = Get-Content -LiteralPath $HistF -TotalCount 1 -Encoding UTF8; if ($head -match 'ticks=(\d+)') { $ticks = [int]$matches[1] } } catch { }
        $c = if ($age -le 30 -and $ticks -gt 0) { 'Green' } else { 'Yellow' }
        W ('  idle_hist.txt   ' + $ticks + ' 档采样 · ' + $age + ' 秒前更新') $c
    } else {
        W '  idle_hist.txt   不存在（界面没跑，就没有 10 秒常驻采样）' 'Yellow'
    }
    if (Test-Path -LiteralPath $ProgF) {
        W ('  进度文件        有：' + ((Get-Content -LiteralPath $ProgF -Raw -Encoding UTF8) -replace "`r?`n", '')) 'Yellow'
    } else {
        W '  进度文件        无（说明当前没有正在跑的优化）' 'Gray'
    }
    if (Test-Path -LiteralPath $ResF) {
        $rt = (Get-Item -LiteralPath $ResF).LastWriteTime.ToString('HH:mm:ss')
        $head2 = ''
        try {
            foreach ($ln in (Get-Content -LiteralPath $ResF -Encoding UTF8)) {
                if ($ln -like 'head|*')  { $head2 = $ln.Substring(5) }
                if ($ln -like 'delta|*') { $head2 = $head2 + '（' + $ln.Substring(6).Split('|')[0] + '）' }
            }
        } catch { }
        W ('  结果卡          有 · ' + $rt + '   ' + $head2) 'Gray'
    } else {
        W '  结果卡          无' 'Gray'
    }

    W '[最近一轮优化]' 'White'
    try {
        $tail = Get-Content -LiteralPath $LogF -Tail 80 -Encoding UTF8 -ErrorAction Stop
        $si = -1
        for ($i = $tail.Count - 1; $i -ge 0; $i--) { if ($tail[$i] -match '===== 开始') { $si = $i; break } }
        if ($si -ge 0) {
            $startLine = $tail[$si]
            $st = $null
            if ($startLine -match '^(\d{4}-\d{2}-\d{2} \d{2}:\d{2}:\d{2})') { $st = [datetime]::Parse($matches[1]) }
            $ei = -1
            for ($i = $si; $i -lt $tail.Count; $i++) { if ($tail[$i] -match '===== 结束|超时退出') { $ei = $i; break } }
            if ($ei -ge 0 -and $st) {
                $et = $null
                if ($tail[$ei] -match '^(\d{4}-\d{2}-\d{2} \d{2}:\d{2}:\d{2})') { $et = [datetime]::Parse($matches[1]) }
                $dur = if ($et) { [int](($et - $st).TotalSeconds) } else { 0 }
                $c = if ($dur -le 180) { 'Green' } elseif ($dur -le 300) { 'Yellow' } else { 'Red' }
                W ('  ' + $st.ToString('MM-dd HH:mm:ss') + ' 起 · 用时 ' + $dur + ' 秒 · ' + $(if ($tail[$ei] -match '超时退出') { '超时退出' } else { '正常结束' })) $c
            } elseif ($st) {
                W ('  ' + $st.ToString('MM-dd HH:mm:ss') + ' 起 · 没看到结束行（可能还在跑，或中途被打断）') 'Yellow'
            }
        } else {
            W '  日志里还没有一轮完整记录' 'Gray'
        }
        W '[日志尾 6 行]' 'White'
        foreach ($ln in ($tail | Select-Object -Last 6)) { W ('  ' + $ln) 'DarkGray' }
    } catch {
        W ('  读不到 optimize.log：' + $_.Exception.Message) 'Red'
    }

    Rule
    if ($ui.Count -eq 0) { W '建议：点 start.bat 启动界面' 'Yellow' }
    if ($sens.Count -gt 1) { W '建议：点 start.bat，会把多余的传感器收成一个' 'Yellow' }
    if (-not $opt.Exists) { W '建议：点 setup-task.bat 装计划任务（免 UAC 的关键）' 'Yellow' }
    W ''
}

function Start-All {
    W ''
    W '== 启动 ==' 'Cyan'
    $ui = @(Get-Process -Name NotchMon -ErrorAction SilentlyContinue)
    if ($ui.Count -eq 0) {
        # 交给 explorer 起，进程不挂在控制台上，关掉这个窗口也不影响它
        Start-Process -FilePath 'explorer.exe' -ArgumentList ('"' + $Exe + '"') -ErrorAction SilentlyContinue
        Start-Sleep -Milliseconds 1500
        $ui2 = @(Get-Process -Name NotchMon -ErrorAction SilentlyContinue)
        if ($ui2.Count -gt 0) { W ('  界面：已启动 · PID ' + $ui2[0].Id) 'Green' }
        else { W '  界面：没起来，看 diag\ui.log' 'Red' }
    } else {
        W ('  界面：已经在跑（PID ' + (($ui | ForEach-Object { $_.Id }) -join ', ') + '），不重复启动') 'Yellow'
    }

    $sens = @(Get-Process -Name NotchMonSens -ErrorAction SilentlyContinue | Sort-Object StartTime)
    if ($sens.Count -eq 0) {
        & schtasks.exe /run /tn $SensT 2>&1 | Out-Null
        Start-Sleep -Milliseconds 1500
        $sens2 = @(Get-Process -Name NotchMonSens -ErrorAction SilentlyContinue)
        if ($sens2.Count -gt 0) { W ('  传感器：已拉起 · PID ' + (($sens2 | ForEach-Object { $_.Id }) -join ', ')) 'Green' }
        else { W '  传感器：任务没拉起来，检查 NotchMonSens 任务是否存在（setup-task.bat）' 'Red' }
    } elseif ($sens.Count -gt 1) {
        W ('  传感器：现有 ' + $sens.Count + ' 个，保留最早的 PID ' + $sens[0].Id + '，收掉其余 ' + ($sens.Count - 1) + ' 个') 'Yellow'
        $sens | Select-Object -Skip 1 | ForEach-Object { Stop-Process -Id $_.Id -Force -ErrorAction SilentlyContinue }
        Start-Sleep -Milliseconds 600
        $left = @(Get-Process -Name NotchMonSens -ErrorAction SilentlyContinue)
        W ('  传感器：现在 ' + $left.Count + ' 个') $(if ($left.Count -eq 1) { 'Green' } else { 'Red' })
    } else {
        W ('  传感器：正常（PID ' + $sens[0].Id + '）') 'Green'
    }
}

function Stop-All([bool]$Ask) {
    W ''
    W '== 关闭 ==' 'Cyan'
    $ui   = @(Get-Process -Name NotchMon     -ErrorAction SilentlyContinue)
    $sens = @(Get-Process -Name NotchMonSens -ErrorAction SilentlyContinue)
    $opt  = Get-TaskInfo $OptT

    W '将要执行：'
    if ($ui.Count -gt 0)   { W ('  · 结束界面进程 ' + (($ui | ForEach-Object { 'PID ' + $_.Id }) -join ', ')) } else { W '  · 界面：本来就没在跑' }
    if ($sens.Count -gt 0) { W ('  · 结束传感器 ' + (($sens | ForEach-Object { 'PID ' + $_.Id }) -join ', ')) } else { W '  · 传感器：本来就没在跑' }
    W '  · schtasks /end NotchMonOptimize（把可能卡在 Running 的优化实例复位）'
    W '  · schtasks /end NotchMonSens（停掉传感器任务；下次 start.bat 会重新拉起）'
    W '  · 托盘图标可能留个影，鼠标划过去就消失'
    if ($Ask -and -not $Yes) {
        $a = Read-Host '确认关闭？输入 Y 继续，直接回车取消'
        if ($a -notmatch '^(y|Y|yes|YES|是|确认)$') { W '已取消，什么都没动' 'Yellow'; return $false }
    }
    W ''

    foreach ($p in $ui)   { Stop-Process -Id $p.Id -Force -ErrorAction SilentlyContinue }
    foreach ($p in $sens) { Stop-Process -Id $p.Id -Force -ErrorAction SilentlyContinue }
    & schtasks.exe /end /tn $OptT  2>&1 | Out-Null
    & schtasks.exe /end /tn $SensT 2>&1 | Out-Null
    Start-Sleep -Milliseconds 1200

    $ui2   = @(Get-Process -Name NotchMon     -ErrorAction SilentlyContinue)
    $sens2 = @(Get-Process -Name NotchMonSens -ErrorAction SilentlyContinue)
    W ('  界面：'   + $(if ($ui2.Count -eq 0) { '已停' } else { '还在（' + $ui2.Count + ' 个）' }))  $(if ($ui2.Count -eq 0) { 'Green' } else { 'Red' })
    W ('  传感器：' + $(if ($sens2.Count -eq 0) { '已停' } else { '还在（' + $sens2.Count + ' 个）' })) $(if ($sens2.Count -eq 0) { 'Green' } else { 'Red' })
    W ('  优化任务：' + (ZH (Get-TaskInfo $OptT).Status)) 'Gray'
    return $true
}

function Setup-All {
    W ''
    W '== 安装/修复计划任务 ==' 'Cyan'
    $opt = Get-TaskInfo $OptT
    $sn  = Get-TaskInfo $SensT
    W ('  NotchMonOptimize ：' + $(if ($opt.Exists) { '已存在（' + (ZH $opt.Status) + '）' } else { '不存在' })) $(if ($opt.Exists) { 'Green' } else { 'Red' })
    W ('  NotchMonSens     ：' + $(if ($sn.Exists)  { '已存在（' + (ZH $sn.Status)  + '）' } else { '不存在' })) $(if ($sn.Exists)  { 'Green' } else { 'Red' })

    if (-not $opt.Exists) {
        W ''
        W '  优化任务缺失，调 setup-optimize-task.ps1 注册（会弹一次 UAC，只这一次）' 'Yellow'
        try {
            Start-Process -FilePath 'powershell.exe' -Verb RunAs -ArgumentList @('-NoProfile','-ExecutionPolicy','Bypass','-File',(Join-Path $Root 'setup-optimize-task.ps1')) -ErrorAction Stop | Out-Null
        } catch {
            W ('  提权被取消：' + $_.Exception.Message) 'Red'
        }
    }
    if (-not $sn.Exists) {
        W ''
        W '  传感器任务缺失，注册一个登录时启动的最高权限任务（会弹一次 UAC）' 'Yellow'
        $cmd = 'schtasks.exe /create /tn "' + $SensT + '" /tr "' + $SensExe + '" /sc ONLOGON /rl HIGHEST /f'
        try {
            Start-Process -FilePath 'powershell.exe' -Verb RunAs -ArgumentList @('-NoProfile','-Command', $cmd) -ErrorAction Stop | Out-Null
        } catch {
            W ('  提权被取消：' + $_.Exception.Message) 'Red'
        }
    }

    $desk = [Environment]::GetFolderPath('Desktop')
    if ($desk) {
        $lnkPath = Join-Path $desk '刘海监控.lnk'
        try {
            $sh = New-Object -ComObject WScript.Shell
            $sc = $sh.CreateShortcut($lnkPath)
            $sc.TargetPath = $Exe
            $sc.WorkingDirectory = $Root
            $sc.Description = 'NotchMon 刘海监控'
            $sc.Save()
            W ('  桌面快捷方式：' + $lnkPath) 'Green'
        } catch {
            W ('  快捷方式没建成：' + $_.Exception.Message) 'Yellow'
        }
    }

    Start-Sleep -Milliseconds 1500
    $opt2 = Get-TaskInfo $OptT
    $sn2  = Get-TaskInfo $SensT
    W ''
    W ('  复核：Optimize=' + $(if ($opt2.Exists) { ZH $opt2.Status } else { '缺' }) + '   Sens=' + $(if ($sn2.Exists) { ZH $sn2.Status } else { '缺' })) 'Gray'
}

function Tail-Log {
    W '实时跟随 optimize.log（Ctrl+C 退出）' 'Cyan'
    if (-not (Test-Path -LiteralPath $LogF)) { W '日志还不存在，先跑一轮优化吧' 'Yellow'; return }
    Get-Content -LiteralPath $LogF -Tail 25 -Wait -Encoding UTF8
}

switch ($Action) {
    'status'  { Show-Status }
    'start'   { Start-All }
    'stop'    { [void](Stop-All $true) }
    'restart' { $ok = Stop-All $true; if ($ok) { Start-All } }
    'setup'   { Setup-All }
    'tail'    { Tail-Log }
}