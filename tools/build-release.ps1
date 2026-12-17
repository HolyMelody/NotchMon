# 一条命令出两个产物：
#   dist\NotchMon-5.7.0-setup.exe        薄安装包（内嵌 exe+脚本，装任务/快捷方式/卸载项）
#   dist\NotchMon-5.7.0-portable.zip     绿色版（解压即用，双击 setup-ui.bat 装任务）
#
# 用法：powershell -NoProfile -ExecutionPolicy Bypass -File tools\build-release.ps1

$ErrorActionPreference = 'Stop'
$Root = Split-Path -Parent $PSScriptRoot
$statusHeader = Get-Content -LiteralPath (Join-Path $Root 'src\nm_status.h') -Raw
if ($statusHeader -notmatch '#define\s+NM_VER_STR\s+L"([^"]+)"') {
    throw '无法从 src\nm_status.h 读取 NM_VER_STR'
}
$Ver = $Matches[1]
$Dist = Join-Path $Root 'dist'
$Pl   = Join-Path $Dist 'payload'

New-Item -ItemType Directory -Path $Dist -Force | Out-Null
Remove-Item -LiteralPath $Pl -Recurse -Force -ErrorAction SilentlyContinue
New-Item -ItemType Directory -Path $Pl -Force | Out-Null
New-Item -ItemType Directory -Path (Join-Path $Pl 'tools') -Force | Out-Null

Copy-Item (Join-Path $Root 'NotchMon.exe')      (Join-Path $Pl 'NotchMon.exe')      -Force
Copy-Item (Join-Path $Root 'NotchMonSens.exe')  (Join-Path $Pl 'NotchMonSens.exe')  -Force
Copy-Item (Join-Path $Root 'NotchMonGuard.exe') (Join-Path $Pl 'NotchMonGuard.exe') -Force
Copy-Item (Join-Path $Root 'tools\setup-guard-task.ps1') (Join-Path $Pl 'tools\setup-guard-task.ps1') -Force
Copy-Item (Join-Path $Root 'Optimize.ps1')      (Join-Path $Pl 'Optimize.ps1')      -Force
Copy-Item (Join-Path $Root 'IdleScan.ps1')      (Join-Path $Pl 'IdleScan.ps1')      -Force
Copy-Item (Join-Path $Root 'README.md')         (Join-Path $Pl 'README.md')         -Force
Copy-Item (Join-Path $Root 'tools\setup-ui-task.ps1') (Join-Path $Pl 'tools\setup-ui-task.ps1') -Force
Copy-Item (Join-Path $Root 'setup-optimize-task.ps1') (Join-Path $Pl 'setup-optimize-task.ps1') -Force
Copy-Item (Join-Path $Root 'IntelMSR.bin') (Join-Path $Pl 'IntelMSR.bin') -Force

# --- 安装包 ---
$windres = 'E:\app\MinGW\bin\windres.exe'
$gpp     = 'E:\app\MinGW\bin\g++.exe'
$nmOut  = Join-Path $Pl 'nm.exe'
& $gpp -O2 -s -municode -finput-charset=UTF-8 -o $nmOut (Join-Path $Root 'src\nm.cpp')
if ($LASTEXITCODE -ne 0) { throw 'nm.exe 编译失败' }
$res     = Join-Path $Dist 'installer_res.o'
Push-Location (Join-Path $Root 'installer')
& $windres -I. installer.rc -o $res
if ($LASTEXITCODE -ne 0) { Pop-Location; throw 'windres 失败' }
Pop-Location

$setup = Join-Path $Dist "NotchMon-$Ver-setup.exe"
$appVersionDefine = '-DAPPVERSION=L\"' + $Ver + '\"'
& $gpp -O2 -s -mwindows -municode -finput-charset=UTF-8 $appVersionDefine -o $setup `
    (Join-Path $Root 'installer\Installer.cpp') $res `
    -lole32 -loleaut32 -luuid -lshlwapi -lshell32 -lgdi32
if ($LASTEXITCODE -ne 0) { throw 'g++ 失败' }

# --- 绿色版 ---
$st = Join-Path $Dist "portable\NotchMon-$Ver"
Remove-Item -LiteralPath (Join-Path $Dist 'portable') -Recurse -Force -ErrorAction SilentlyContinue
New-Item -ItemType Directory -Path (Join-Path $st 'tools') -Force | Out-Null
New-Item -ItemType Directory -Path (Join-Path $st 'diag')  -Force | Out-Null
New-Item -ItemType Directory -Path (Join-Path $st 'bin')   -Force | Out-Null

foreach ($f in 'NotchMon.exe','NotchMonSens.exe','NotchMonGuard.exe','Optimize.ps1','IdleScan.ps1','README.md','setup-optimize-task.ps1','setup-ui.bat','uninstall.ps1','idle-test.ps1','NotchMon.ini','IntelMSR.bin') {
    $src = Join-Path $Root $f
    if (Test-Path -LiteralPath $src) { Copy-Item $src (Join-Path $st $f) -Force }
}
Copy-Item $nmOut (Join-Path $st 'nm.exe') -Force
Copy-Item (Join-Path $Root 'tools\setup-ui-task.ps1') (Join-Path $st 'tools\setup-ui-task.ps1') -Force
Copy-Item (Join-Path $Root 'tools\nm.ps1')           (Join-Path $st 'tools\nm.ps1')           -Force
foreach ($b in 'status.bat','start.bat','stop.bat','restart.bat','setup-task.bat','guard-setup.bat','tail-log.bat') {
    $src = Join-Path $Root $b
    if (Test-Path -LiteralPath $src) { Copy-Item $src (Join-Path $st $b) -Force }
}

$zip = Join-Path $Dist "NotchMon-$Ver-portable.zip"
Remove-Item -LiteralPath $zip -Force -ErrorAction SilentlyContinue
& 'C:\Program Files\7-Zip\7z.exe' a -tzip -mx=9 $zip (Join-Path $Dist 'portable\*') | Out-Null
if ($LASTEXITCODE -ne 0) { throw '7z 打包失败' }

# 只出一套：真嵌任务栏（bar=embed）实测在 Win10 上不渲染，已并入贴窗方案（详见 README v5.7.4）

Get-Item $setup, $zip | Select-Object Name, Length, LastWriteTime | Format-Table -AutoSize
"sha256 setup  : " + (Get-FileHash $setup -Algorithm SHA256).Hash
"sha256 zip    : " + (Get-FileHash $zip   -Algorithm SHA256).Hash



