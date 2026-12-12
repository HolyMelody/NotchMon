# nm_exclude.ps1 —— agent 模式四项里的「排除清单」
#
# 只解决一件事：Defender 实时扫描把编译目录、临时目录、采样输出目录反复翻一遍，
# MsMpEng 常驻 200~315%（见《内存优化分析》§8.5 实测），这才是 P95 尖峰的主因。
#
# 默认只"列"：把候选目录收成 diag\exclude_list.txt，打印现成命令，不动系统。
# -Apply 才真写 Add-MpPreference，需要 UAC（自己弹一次，不静默提权）。
#
param(
    [string[]]$Extra = @(),
    [switch]$Apply,
    [switch]$Elevated,
    [string]$Out = ''
)

$ErrorActionPreference = 'Stop'
$Root = Split-Path -Parent $PSScriptRoot
if (-not $Out) { $Out = Join-Path $Root 'diag\exclude_list.txt' }

# 候选：都是"内容天天变、扫了也判不出毒"的目录。存在才收，不编造。
$cand = @(
    (Join-Path $Root 'diag'),
    (Join-Path $Root 'tools'),
    (Join-Path $Root 'dist'),
    (Join-Path $Root 'build'),
    $env:TEMP,
    (Join-Path $env:LOCALAPPDATA 'pip\Cache'),
    (Join-Path $env:LOCALAPPDATA 'npm-cache'),
    (Join-Path $env:USERPROFILE '.cargo\registry')
) + $Extra

$list = @()
foreach ($p in $cand) {
    if (-not $p) { continue }
    $full = [IO.Path]::GetFullPath($p)
    if (Test-Path -LiteralPath $full) {
        if ($list -notcontains $full) { $list += $full }
    }
}

if (-not $Apply) {
    $dir = Split-Path -Parent $Out
    if (-not (Test-Path -LiteralPath $dir)) { New-Item -ItemType Directory -Path $dir -Force | Out-Null }
    $head = "# NotchMon 排除清单（%s）`r`n# 用法：以管理员运行 tools\nm_exclude.ps1 -Apply`r`n" -f (Get-Date -Format 'yyyy-MM-dd HH:mm')
    [IO.File]::WriteAllText($Out, $head + ($list -join "`r`n") + "`r`n", [Text.UTF8Encoding]::new($false))
    "清单已写：$Out（$($list.Count) 条）"
    $list | ForEach-Object { "  $_" }
    ""
    "现成命令（管理员 PowerShell 里粘一条就行，也可以直接 -Apply）："
    'Add-MpPreference -ExclusionPath ' + (($list | ForEach-Object { "'" + $_ + "'" }) -join ',')
    "注意：篡改防护（Tamper Protection）开着时这条会被拒；那时只能到「Windows 安全中心 → 病毒和威胁防护 → 管理设置 → 排除项」里手点。"
    exit 0
}

# -Apply：没管理员就用 UAC 抬一次，抬完带 -Elevated 回来，避免无限弹
$id = [Security.Principal.WindowsIdentity]::GetCurrent()
$adm = ([Security.Principal.WindowsPrincipal]$id).IsInRole([Security.Principal.WindowsBuiltInRole]::Administrator)
if (-not $adm) {
    if ($Elevated) { throw "抬权后仍不是管理员，放弃（不重试）" }
    $arg = "-NoProfile -ExecutionPolicy Bypass -File `"$PSCommandPath`" -Apply -Elevated"
    if ($Extra.Count -gt 0) { $arg += ' -Extra ' + (($Extra | ForEach-Object { "'" + $_ + "'" }) -join ',') }
    Start-Process -FilePath 'powershell.exe' -ArgumentList $arg -Verb RunAs | Out-Null
    "已弹 UAC，确认后在另一个窗口看结果。"
    exit 0
}

$before = @(Get-MpPreference).ExclusionPath
foreach ($p in $list) {
    if ($before -contains $p) { "已存在：$p"; continue }
    try { Add-MpPreference -ExclusionPath $p -ErrorAction Stop; "已加：$p" }
    catch { "失败：$p → $($_.Exception.Message)" }
}
""
"当前 ExclusionPath 共 $((@(Get-MpPreference).ExclusionPath).Count) 条。撤销：Remove-MpPreference -ExclusionPath '<path>'"
