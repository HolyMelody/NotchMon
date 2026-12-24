# 一条命令出发布产物（5.10.25 起工具链默认用项目内 MinGW，不再依赖 E:\app\MinGW）：
#   dist\NotchMon-<Ver>-setup.exe            安装包（内嵌 exe + 脚本共 11 项载荷，装任务/快捷方式/卸载项）
#   dist\NotchMon-<Ver>-portable.zip         绿色版（解压即用，双击 setup-ui.bat 装任务）
#   dist\release-manifest-sha256.txt         全部载荷 + 两个成品的 sha256 清单
#
# 用法：
#   pwsh -NoProfile -ExecutionPolicy Bypass -File tools\build-release.ps1
#   pwsh -NoProfile -File tools\build-release.ps1 -BinDir <4 产物所在目录>
#   pwsh -NoProfile -File tools\build-release.ps1 -NoManifest   # 另出不带 requireAdministrator 清单的安装包，
#                                                               # 仅供 /extractonly 隔离测试（不弹 UAC）
#
# 参数：
#   -ToolchainBin  含 g++.exe / windres.exe 的目录。默认项目内 preserved\resp-integration-20261216\toolchain\mingw64\bin。
#   -BinDir        已编好的 4 个 exe 所在目录。默认依次找 build\app、build\app-r4、仓库根。
#   -NoManifest    额外产出 NotchMon-<Ver>-setup-nomanifest.exe（去掉 rc 里 1 24 "installer.manifest" 一行）。
param(
    [string]$ToolchainBin = '',
    [string]$BinDir = '',
    [switch]$NoManifest
)

$ErrorActionPreference = 'Stop'
$Root = Split-Path -Parent $PSScriptRoot
$RepoTop = Split-Path -Parent (Split-Path -Parent (Split-Path -Parent $Root))   # ...\NotchMon

function Find-BinDir {
    param([string]$explicit)
    $cands = @()
    if ($explicit) { $cands += $explicit }
    $cands += (Join-Path $Root 'build\app')
    $cands += (Join-Path $RepoTop 'preserved\opt-release-20261221\build\app')
    $cands += $Root
    foreach ($c in $cands) {
        if ((Test-Path -LiteralPath (Join-Path $c 'NotchMon.exe')) -and
            (Test-Path -LiteralPath (Join-Path $c 'NotchMonSens.exe')) -and
            (Test-Path -LiteralPath (Join-Path $c 'NotchMonGuard.exe'))) {
            return $c
        }
    }
    throw '找不到含 NotchMon.exe/NotchMonSens.exe/NotchMonGuard.exe 的构建目录，请用 -BinDir 指定'
}

function Find-ToolchainBin {
    param([string]$explicit)
    $cands = @()
    if ($explicit) { $cands += $explicit }
    $cands += (Join-Path $RepoTop 'preserved\resp-integration-20261216\toolchain\mingw64\bin')
    $cands += (Join-Path $Root 'toolchain\mingw64\bin')
    foreach ($c in $cands) {
        if ((Test-Path -LiteralPath (Join-Path $c 'g++.exe')) -and
            (Test-Path -LiteralPath (Join-Path $c 'windres.exe'))) { return $c }
    }
    throw '找不到 g++.exe / windres.exe；请用 -ToolchainBin 指定（默认项目内 preserved\resp-integration-20261216\toolchain\mingw64\bin）'
}

$BinDir = Find-BinDir $BinDir
$ToolchainBin = Find-ToolchainBin $ToolchainBin
$gpp     = Join-Path $ToolchainBin 'g++.exe'
$windres = Join-Path $ToolchainBin 'windres.exe'

$statusHeader = Get-Content -LiteralPath (Join-Path $Root 'src\nm_status.h') -Raw
if ($statusHeader -notmatch '#define\s+NM_VER_STR\s+L"([^"]+)"') {
    throw '无法从 src\nm_status.h 读取 NM_VER_STR'
}
$Ver = $Matches[1]
$Dist = Join-Path $Root 'dist'
$Pl   = Join-Path $Dist 'payload'

Write-Host "== build-release $Ver"
Write-Host "   work root : $Root"
Write-Host "   bin dir   : $BinDir"
Write-Host "   toolchain : $ToolchainBin"
Write-Host ("   g++       : " + (& $gpp --version | Select-Object -First 1))

New-Item -ItemType Directory -Path $Dist -Force | Out-Null
Remove-Item -LiteralPath $Pl -Recurse -Force -ErrorAction SilentlyContinue
New-Item -ItemType Directory -Path $Pl -Force | Out-Null
New-Item -ItemType Directory -Path (Join-Path $Pl 'tools') -Force | Out-Null

# --- 安装包载荷 11 项（与 installer\Installer.cpp g_files 101..111、installer.rc 一一对应）---
$payload = @(
    @{ Src = (Join-Path $BinDir 'NotchMon.exe');               Dst = 'NotchMon.exe' },
    @{ Src = (Join-Path $BinDir 'NotchMonSens.exe');           Dst = 'NotchMonSens.exe' },
    @{ Src = (Join-Path $BinDir 'NotchMonGuard.exe');          Dst = 'NotchMonGuard.exe' },
    @{ Src = (Join-Path $Root 'Optimize.ps1');                 Dst = 'Optimize.ps1' },
    @{ Src = (Join-Path $Root 'IdleScan.ps1');                 Dst = 'IdleScan.ps1' },
    @{ Src = (Join-Path $Root 'README.md');                    Dst = 'README.md' },
    @{ Src = (Join-Path $Root 'tools\setup-ui-task.ps1');      Dst = 'tools\setup-ui-task.ps1' },
    @{ Src = (Join-Path $Root 'setup-optimize-task.ps1');      Dst = 'setup-optimize-task.ps1' },
    @{ Src = (Join-Path $Root 'tools\setup-guard-task.ps1');   Dst = 'tools\setup-guard-task.ps1' },
    @{ Src = (Join-Path $Root 'IntelMSR.bin');                 Dst = 'IntelMSR.bin' }
)
foreach ($p in $payload) {
    if (-not (Test-Path -LiteralPath $p.Src)) { throw "缺少安装包载荷：$($p.Src)" }
    Copy-Item -LiteralPath $p.Src -Destination (Join-Path $Pl $p.Dst) -Force
}

# --- nm.exe：用同一工具链现场编（-static，单 g++ 串行）---
$nmOut = Join-Path $Pl 'nm.exe'
$nmArgs = @('-O2','-s','-static','-municode','-Wl,--no-insert-timestamp','-finput-charset=UTF-8','-o',$nmOut,(Join-Path $Root 'src\nm.cpp'))
$p = Start-Process -FilePath $gpp -ArgumentList $nmArgs -NoNewWindow -Wait -PassThru
if ($p.ExitCode -ne 0) { throw "nm.exe 编译失败 rc=$($p.ExitCode)" }

# --- 安装包（正式版：带 requireAdministrator 清单，双击即弹 UAC）---
$res = Join-Path $Dist 'installer_res.o'
Push-Location (Join-Path $Root 'installer')
try {
    & $windres -I. installer.rc -o $res
    if ($LASTEXITCODE -ne 0) { throw 'windres 失败' }
} finally { Pop-Location }

$setup = Join-Path $Dist "NotchMon-$Ver-setup.exe"
# 版本宏走临时头文件（PowerShell 7 传 -DAPPVERSION=L"..." 的引号会被原样当字符，导致 'L' 未声明）
$verHdr = Join-Path $Root 'installer\_appversion.h'
Set-Content -LiteralPath $verHdr -Value ("#define APPVERSION L`"$Ver`"") -Encoding ASCII
try {
    $setupArgs = @('-O2','-s','-mwindows','-municode','-UUNICODE','-U_UNICODE','-Wl,--no-insert-timestamp','-finput-charset=UTF-8','-include',$verHdr,'-o',$setup,
        (Join-Path $Root 'installer\Installer.cpp'),$res,'-lole32','-loleaut32','-luuid','-lshlwapi','-lshell32','-lgdi32')
    $p = Start-Process -FilePath $gpp -ArgumentList $setupArgs -NoNewWindow -Wait -PassThru
    if ($p.ExitCode -ne 0) { throw "g++ 失败（setup）rc=$($p.ExitCode)" }
} finally { Remove-Item -LiteralPath $verHdr -Force -ErrorAction SilentlyContinue }

# --- 可选：无清单版（去 1 24 "installer.manifest"），仅供 /extractonly 隔离测试，不弹 UAC ---
$setupNoMan = ''
if ($NoManifest) {
    $rcAll = Get-Content -LiteralPath (Join-Path $Root 'installer\installer.rc') -Raw
    $rcNoMan = ($rcAll -split "`r?`n" | Where-Object { $_ -notmatch '^\s*1\s+24\s+"installer\.manifest"' }) -join "`r`n"
    Set-Content -LiteralPath (Join-Path $Root 'installer\installer_nomanifest.rc') -Value $rcNoMan -Encoding ASCII
    Push-Location (Join-Path $Root 'installer')
    try {
        & $windres -I. installer_nomanifest.rc -o $res
        if ($LASTEXITCODE -ne 0) { throw 'windres 失败（NoManifest）' }
    } finally { Pop-Location; Remove-Item -LiteralPath (Join-Path $Root 'installer\installer_nomanifest.rc') -Force -ErrorAction SilentlyContinue }
    $setupNoMan = Join-Path $Dist "NotchMon-$Ver-setup-nomanifest.exe"
    Set-Content -LiteralPath $verHdr -Value ("#define APPVERSION L`"$Ver`"") -Encoding ASCII
    try {
        $setupArgs2 = @('-O2','-s','-mwindows','-municode','-UUNICODE','-U_UNICODE','-Wl,--no-insert-timestamp','-finput-charset=UTF-8','-include',$verHdr,'-o',$setupNoMan,
            (Join-Path $Root 'installer\Installer.cpp'),$res,'-lole32','-loleaut32','-luuid','-lshlwapi','-lshell32','-lgdi32')
        $p = Start-Process -FilePath $gpp -ArgumentList $setupArgs2 -NoNewWindow -Wait -PassThru
        if ($p.ExitCode -ne 0) { throw "g++ 失败（setup NoManifest）rc=$($p.ExitCode)" }
    } finally { Remove-Item -LiteralPath $verHdr -Force -ErrorAction SilentlyContinue }
}

# --- 绿色版 ---
$st = Join-Path $Dist "portable\NotchMon-$Ver"
Remove-Item -LiteralPath (Join-Path $Dist 'portable') -Recurse -Force -ErrorAction SilentlyContinue
New-Item -ItemType Directory -Path (Join-Path $st 'tools') -Force | Out-Null
New-Item -ItemType Directory -Path (Join-Path $st 'diag')  -Force | Out-Null
New-Item -ItemType Directory -Path (Join-Path $st 'bin')   -Force | Out-Null

foreach ($f in 'NotchMon.exe','NotchMonSens.exe','NotchMonGuard.exe','Optimize.ps1','IdleScan.ps1','README.md','setup-optimize-task.ps1','setup-ui.bat','uninstall.ps1','idle-test.ps1','NotchMon.ini','IntelMSR.bin') {
    $src = if ($f -in 'NotchMon.exe','NotchMonSens.exe','NotchMonGuard.exe') { Join-Path $BinDir $f } else { Join-Path $Root $f }
    if (Test-Path -LiteralPath $src) { Copy-Item -LiteralPath $src -Destination (Join-Path $st $f) -Force }
}
Copy-Item -LiteralPath $nmOut -Destination (Join-Path $st 'nm.exe') -Force
Copy-Item -LiteralPath (Join-Path $Root 'tools\setup-ui-task.ps1') -Destination (Join-Path $st 'tools\setup-ui-task.ps1') -Force
Copy-Item -LiteralPath (Join-Path $Root 'tools\nm.ps1')           -Destination (Join-Path $st 'tools\nm.ps1')           -Force
foreach ($b in 'status.bat','start.bat','stop.bat','restart.bat','setup-task.bat','guard-setup.bat','tail-log.bat') {
    $src = Join-Path $Root $b
    if (Test-Path -LiteralPath $src) { Copy-Item -LiteralPath $src -Destination (Join-Path $st $b) -Force }
}

$zip = Join-Path $Dist "NotchMon-$Ver-portable.zip"
Remove-Item -LiteralPath $zip -Force -ErrorAction SilentlyContinue
# 5.10.27：确定性 zip。7z 21.03 的 zip 会把文件时间写进 extra field 且不接受 -mtc/-mta 开关，
# 两次构建字节不同；改由 tools\mkzip-deterministic.py（stdlib zipfile）固定条目顺序（字典序）、
# 时间戳（2026-12-21 00:00:00）、权限位、压缩参数（deflate 9），不写额外字段。
$mkzip = Join-Path $Root 'tools\mkzip-deterministic.py'
$pyExe = $null
$pyCmd = Get-Command python -ErrorAction SilentlyContinue
if ($pyCmd) { $pyExe = $pyCmd.Source }
if (-not $pyExe) { $pyCmd = Get-Command py -ErrorAction SilentlyContinue; if ($pyCmd) { $pyExe = $pyCmd.Source } }
if (-not $pyExe) { throw '找不到 python；portable.zip 需要 tools\mkzip-deterministic.py' }
& $pyExe @($mkzip, (Join-Path $Dist "portable\NotchMon-$Ver"), "NotchMon-$Ver", $zip) | Out-Null
if ($LASTEXITCODE -ne 0 -or -not (Test-Path -LiteralPath $zip)) { throw 'portable.zip 打包失败' }

# 只出一套：真嵌任务栏（bar=embed）实测在 Win10 上不渲染，已并入贴窗方案（详见 README v5.7.4）

# --- 清单：载荷 11 项 + 成品 sha256 ---
$mani = Join-Path $Dist 'release-manifest-sha256.txt'
$lines = @("# NotchMon $Ver release manifest  $(Get-Date -Format 'yyyy-MM-dd HH:mm:ss zzz')")
$lines += "# bin dir   : $BinDir"
$lines += "# toolchain : $ToolchainBin"
$lines += ''
$lines += '[payload 11]'
$names = @('NotchMon.exe','NotchMonSens.exe','NotchMonGuard.exe','Optimize.ps1','IdleScan.ps1','README.md','tools\setup-ui-task.ps1','setup-optimize-task.ps1','tools\setup-guard-task.ps1','IntelMSR.bin','nm.exe')
foreach ($n in $names) {
    $fp = Join-Path $Pl $n
    if (-not (Test-Path -LiteralPath $fp)) { throw "payload 缺项：$n" }
    $h = (Get-FileHash -LiteralPath $fp -Algorithm SHA256).Hash.ToLower()
    $len = (Get-Item -LiteralPath $fp).Length
    $lines += ("{0}  {1,10}  {2}" -f $h, $len, $n)
}
$lines += ''
$lines += '[artifacts]'
foreach ($a in @($setup, $setupNoMan, $zip)) {
    if ($a -and (Test-Path -LiteralPath $a)) {
        $h = (Get-FileHash -LiteralPath $a -Algorithm SHA256).Hash.ToLower()
        $len = (Get-Item -LiteralPath $a).Length
        $lines += ("{0}  {1,10}  {2}" -f $h, $len, (Split-Path -Leaf $a))
    }
}
Set-Content -LiteralPath $mani -Value ($lines -join "`r`n") -Encoding UTF8
$lines | Write-Host
$outs = @($setup, $zip)
if ($setupNoMan -and (Test-Path -LiteralPath $setupNoMan)) { $outs += $setupNoMan }
Get-Item -LiteralPath $outs -ErrorAction SilentlyContinue |
    Where-Object { $_ } | Select-Object Name, Length, LastWriteTime | Format-Table -AutoSize