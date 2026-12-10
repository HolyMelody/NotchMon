# push.ps1 —— 一次推到两个远端（令牌从环境变量 GH_TOKEN / GITEE_TOKEN 读，不落盘）
# 用法：powershell -File push.ps1            # 推 master + 所有 tag
#       powershell -File push.ps1 -TagOnly  # 只推 tag
param(
    [switch]$TagOnly
)

$ErrorActionPreference = 'Stop'
$Root = Split-Path -Parent $MyInvocation.MyCommand.Path
Set-Location $Root

$gh = $env:GH_TOKEN
if (-not $gh) { $gh = $env:GITHUB_TOKEN }
$tk = $env:GITEE_TOKEN
if (-not $gh) { throw '缺少 GH_TOKEN / GITHUB_TOKEN' }
if (-not $tk) { throw '缺少 GITEE_TOKEN' }

$targets = @(
    @{ name = 'GitHub'; url = 'https://x-access-token:' + $gh + '@github.com/HolyMelody/NotchMon.git' }
    @{ name = 'Gitee';  url = 'https://xyh0817:' + $tk + '@gitee.com/xyh0817/NotchMon.git' }
)

foreach ($t in $targets) {
    $gitArgs = if ($TagOnly) { @('push', '-q', $t.url, '--tags') } else { @('push', '-q', $t.url, 'master', '--tags') }
    & git -c credential.helper= @gitArgs
    if ($LASTEXITCODE -ne 0) { throw ($t.name + ' 推送失败，退出码 ' + $LASTEXITCODE) }
    Write-Host ('  ' + $t.name + ' ok  ' + (& git rev-parse --short HEAD))
}

Write-Host '  两端都已是最新（master + tags）'
