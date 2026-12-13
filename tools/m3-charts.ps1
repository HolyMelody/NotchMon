# M3 出图器：只读 data\actions.csv 与 data\samples.csv，按 docs\UI-最终方案.md §10.7 出图
#
# 规矩（替口不替眼睛，都来自真源）：
#   1. n<30 只画点、不画拟合线；每张图必须带 n= 与日期。
#   2. 不满足门槛就写"样本不足"，不用示意曲线冒充结论。
#   3. 三张图的坐标：①情境×前后窗（横轴相对 t0，纵轴可用内存与硬缺页）②帕累托（横轴 CPU 增量，
#      纵轴 FZ 净留存 fz1-fz0，hf 下降=绿/未降=红）③参数热力图（三档倍率×六种负载特征触发率）。
#      第三张的六特征已在卷二 §10.7 定义；旧 samples 无 scen，每格不足 30 档前仍拒绝出图。
#
# 用法：
#   powershell -NoProfile -ExecutionPolicy Bypass -File tools\m3-charts.ps1
#   powershell -NoProfile -ExecutionPolicy Bypass -File tools\m3-charts.ps1 -OutDir D:\Wu\NotchMon\data\m3 -MinN 30

param(
    [string]$OutDir = '',
    [int]$MinN = 30
)

$ErrorActionPreference = 'Stop'
Add-Type -AssemblyName System.Drawing

$Root = Split-Path -Parent $PSScriptRoot
$Data = Join-Path $Root 'data'
if (-not $OutDir) { $OutDir = Join-Path $Data 'm3' }
New-Item -ItemType Directory -Path $OutDir -Force | Out-Null

function Num([string]$s, $dflt = -1) {
    if ([string]::IsNullOrWhiteSpace($s)) { return $dflt }
    $v = 0L
    if ([int64]::TryParse($s.Trim(), [ref]$v)) { return $v }
    return $dflt
}
function Ts([int64]$t) {
    return [datetimeoffset]::FromUnixTimeSeconds($t).ToLocalTime().ToString('MM-dd HH:mm:ss')
}
function TsShort([int64]$t) {
    return [datetimeoffset]::FromUnixTimeSeconds($t).ToLocalTime().ToString('HH:mm')
}
function Txt($g, [string]$s, [single]$x, [single]$y, $font, $brush) {
    $g.DrawString($s, $font, $brush, (New-Object System.Drawing.PointF($x, $y)))
}

# ---------------- 动作账 ----------------
$actsPath = Join-Path $Data 'actions.csv'
$smpPath = Join-Path $Data 'samples.csv'
if (-not (Test-Path -LiteralPath $actsPath)) { throw "缺 $actsPath" }
if (-not (Test-Path -LiteralPath $smpPath)) { throw "缺 $smpPath" }

$raw = @(Import-Csv -Path $actsPath)
$acts = @()
for ($i = 0; $i -lt $raw.Count; $i++) {
    $r = $raw[$i]
    $acts += [pscustomobject]@{
        idx   = $i + 1
        t0    = (Num $r.t0 0);   t1 = (Num $r.t1 0)
        ver   = "$($r.ver)"
        avail0 = (Num $r.avail0); sb0 = (Num $r.sb0)
        avail1 = (Num $r.avail1); sb1 = (Num $r.sb1)
        cpuB  = (Num $r.cpu_b);  cpuA = (Num $r.cpu_a)
        ok    = (Num $r.ok 0)
        mb    = (Num $r.mb 0)
        scen  = "$($r.scen)"
        fz0   = (Num $r.fz0); fz1 = (Num $r.fz1)
        hfB   = (Num $r.hf_b); hfA = (Num $r.hf_a)
    }
}

# 完整行：fz 与 hf 前后值都真回填过（-1 是迁移补列的占位）
$full  = @($acts | Where-Object { $_.fz0 -ge 0 -and $_.fz1 -ge 0 -and $_.hfB -ge 0 -and $_.hfA -ge 0 })
# 压力窗：与代码里的压力闸同一判据（CPU >= 85 且清完可用 < 1200）
$press = @($acts | Where-Object { $_.cpuB -ge 85 -and $_.avail0 -ge 0 -and $_.avail0 -lt 1200 })
$pressFull = @($press | Where-Object { $_.fz0 -ge 0 -and $_.fz1 -ge 0 -and $_.hfB -ge 0 -and $_.hfA -ge 0 })
# 图2：被控量必须完整；可用内存不再替代 FZ 净留存
$prows = @($acts | Where-Object { $_.fz0 -ge 0 -and $_.fz1 -ge 0 -and $_.hfB -ge 0 -and $_.hfA -ge 0 -and $_.cpuB -ge 0 -and $_.cpuA -ge 0 })

# ---------------- 采样 ----------------
$rawS = @(Import-Csv -Path $smpPath)
$samp = @()
foreach ($r in $rawS) {
    $samp += [pscustomobject]@{
        t = (Num $r.t 0); avail = (Num $r.avail 0); sb = (Num $r.standby 0)
        free = (Num $r.free 0); hf = (Num $r.hardfault 0); cpu = (Num $r.cpu 0)
        queue = (Num $r.queue 0); scen = "$($r.scen)"
    }
}

# 压力窗 episode：cpu>=85 且 avail<1200 的连续段，段内允许 <=60 s 断档
$epi = @()
$cur = $null
foreach ($s in $samp) {
    $isP = ($s.cpu -ge 85 -and $s.avail -lt 1200)
    if ($isP) {
        if ($null -eq $cur) {
            $cur = [pscustomobject]@{ start = $s.t; end = $s.t; n = 1 }
        } elseif (($s.t - $cur.end) -le 60) {
            $cur.end = $s.t
            $cur.n = $cur.n + 1
        } else {
            $epi += $cur
            $cur = [pscustomobject]@{ start = $s.t; end = $s.t; n = 1 }
        }
    } elseif ($null -ne $cur) {
        $epi += $cur
        $cur = $null
    }
}
if ($null -ne $cur) { $epi += $cur }

$tFirst = if ($samp.Count) { $samp[0].t } else { 0 }
$tLast  = if ($samp.Count) { $samp[$samp.Count - 1].t } else { 0 }
$spanH  = if ($tLast -gt $tFirst) { [math]::Round(($tLast - $tFirst) / 3600.0, 2) } else { 0 }
$dtAll  = @()
for ($i = 1; $i -lt $samp.Count; $i++) { $dtAll += ($samp[$i].t - $samp[$i - 1].t) }
$avgDt  = if ($dtAll.Count) { [math]::Round(($dtAll | Measure-Object -Average).Average, 1) } else { 0 }

$pressureSamples = @($samp | Where-Object { $_.cpu -ge 85 -and $_.avail -lt 1200 }).Count
$epiMin = [math]::Round((($epi | Measure-Object -Property n -Sum).Sum * $avgDt) / 60.0, 1)

$scenCount = [ordered]@{}
foreach ($k in @('idle', 'office', 'heavy', '-1')) {
    $scenCount[$k] = @($acts | Where-Object { $_.scen -eq $k }).Count
}

# ---------------- 就绪表 ----------------
$now = (Get-Date).ToString('yyyy-MM-dd HH:mm')
$lines = @()
$lines += "M3 就绪表  $now"
$lines += "数据源：data\actions.csv（{0} 行）、data\samples.csv（{1} 行）" -f $acts.Count, $samp.Count
$lines += ""
$lines += "1) 门槛（纲领 §5.4 / 卷二 §10.5）：每情境 >= $MinN 行动作账才允许出结论，不足只画点。"
$lines += "   完整账本行（fz/hf 真回填）= {0} / {1}" -f $full.Count, $MinN
$lines += "   压力窗动作（cpu_b>=85 且 avail0<1200）= {0}" -f $press.Count
$lines += "   压力窗 + 完整回填 = {0}" -f $pressFull.Count
$lines += "   各情境行数：idle={0} office={1} heavy={2} 未标(-1)={3}" -f $scenCount['idle'], $scenCount['office'], $scenCount['heavy'], $scenCount['-1']
$lines += ""
$lines += "2) 采样侧：跨度 {0} 小时，平均 {1} s/档；压力窗样本 {2} / {3}（{4:P1}）" -f $spanH, $avgDt, $pressureSamples, $samp.Count, ($(if ($samp.Count) { $pressureSamples / $samp.Count } else { 0 }))
$lines += "   压力窗 episode = {0} 段，累计约 {1} 分钟（机器确实进过压力，不是没机会）" -f $epi.Count, $epiMin
$lines += ""
$lines += "3) 三张图的可画性（卷二 §10.7）："
$lines += "   图1 情境×前后窗：可画（每情境只用完整行，现 idle={0} office={1} heavy={2}）" -f @($full | Where-Object { $_.scen -eq 'idle' }).Count, @($full | Where-Object { $_.scen -eq 'office' }).Count, @($full | Where-Object { $_.scen -eq 'heavy' }).Count
$lines += "   图2 帕累托：可画（FZ 净留存 × CPU 增量，hf 着色，完整点 n={0}）" -f $prows.Count
$lines += "   图3 参数热力图：NOT DRAWN —— 六特征规格已在卷二 §10.7 钉死；旧采样无 scen，新列自满 30 档/格前写样本不足。"
$lines += ""
$lines += "4) 结论：图1按各情境 n、图2按完整点 n={0} 标注；n<{1} 只画点，不画拟合线。图2当前{2}。" -f $prows.Count, $MinN, $(if ($prows.Count -lt $MinN) { '样本不足' } else { '仍只画点，未做拟合' })
$readinessPath = Join-Path $OutDir 'm3-readiness.txt'
[IO.File]::WriteAllText($readinessPath, ($lines -join "`r`n") + "`r`n", (New-Object System.Text.UTF8Encoding($true)))
$lines | ForEach-Object { Write-Output $_ }

# ---------------- 画笔 ----------------
$cInk    = New-Object System.Drawing.SolidBrush ([System.Drawing.Color]::FromArgb(35, 38, 42))
$cSub    = New-Object System.Drawing.SolidBrush ([System.Drawing.Color]::FromArgb(110, 116, 124))
$cAxis   = New-Object System.Drawing.Pen ([System.Drawing.Color]::FromArgb(200, 204, 210)), 1
$cGrid   = New-Object System.Drawing.Pen ([System.Drawing.Color]::FromArgb(232, 234, 238)), 1
$cAvail  = New-Object System.Drawing.Pen ([System.Drawing.Color]::FromArgb(31, 111, 178)), 2
$cFree   = New-Object System.Drawing.Pen ([System.Drawing.Color]::FromArgb(140, 140, 140)), 1.4
$cFree.DashStyle = [System.Drawing.Drawing2D.DashStyle]::Dash
$cHf     = New-Object System.Drawing.Pen ([System.Drawing.Color]::FromArgb(192, 57, 43)), 1.8
$cT0     = New-Object System.Drawing.Pen ([System.Drawing.Color]::FromArgb(90, 90, 90)), 1
$cT0.DashStyle = [System.Drawing.Drawing2D.DashStyle]::Dot
$cPt     = New-Object System.Drawing.SolidBrush ([System.Drawing.Color]::FromArgb(31, 111, 178))

$fTitle = New-Object System.Drawing.Font 'Microsoft YaHei UI', 15, ([System.Drawing.FontStyle]::Bold)
$fPanel = New-Object System.Drawing.Font 'Microsoft YaHei UI', 11
$fBody  = New-Object System.Drawing.Font 'Microsoft YaHei UI', 9.5
$fAxis  = New-Object System.Drawing.Font 'Microsoft YaHei UI', 8.5
$fSmall = New-Object System.Drawing.Font 'Microsoft YaHei UI', 8

# ---------------- 图1：情境 × 前后窗 ----------------
$W1 = 1400; $H1 = 80 + 3 * 300 + 30
$img1 = New-Object System.Drawing.Bitmap $W1, $H1
$g1 = [System.Drawing.Graphics]::FromImage($img1)
$g1.SmoothingMode = [System.Drawing.Drawing2D.SmoothingMode]::AntiAlias
$g1.TextRenderingHint = [System.Drawing.Text.TextRenderingHint]::ClearTypeGridFit
$g1.Clear([System.Drawing.Color]::White)

Txt $g1 '图1 · 情境 × 前后窗（横轴相对 t0，纵轴可用与硬缺页）' 24 16 $fTitle $cInk
Txt $g1 ("数据 data\samples.csv + data\actions.csv · 生成于 $now · 只画点，不画拟合线（n<$MinN）") 24 46 $fBody $cSub

$scens = @('idle', 'office', 'heavy')
$scenName = @{ 'idle' = '静置'; 'office' = '办公'; 'heavy' = '重载' }
$panelH = 300
$k = 0
foreach ($sc in $scens) {
    $top = 80 + $k * $panelH
    $bx1 = 96; $bx2 = 1340; $by1 = $top + 46; $by2 = $top + 216

    $srows = @($acts | Where-Object { $_.scen -eq $sc -and $_.fz0 -ge 0 -and $_.hfB -ge 0 })
    $panelTitle = "情境 {0}（{1}） · 完整账本行 n={2}" -f $sc, $scenName[$sc], $srows.Count
    if ($srows.Count -gt 0) {
        $panelTitle += " · " + (($srows | ForEach-Object { "#{0} {1} {2}MB→{3}MB hf {4}→{5}/s" -f $_.idx, (TsShort $_.t0), $_.fz0, $_.fz1, $_.hfB, $_.hfA }) -join ' | ')
    } else {
        $panelTitle += " · 样本不足：该情境没有完整行（n=0），不出曲线"
    }
    Txt $g1 $panelTitle 24 ($top + 14) $fPanel $cInk

    # 坐标轴
    $g1.DrawRectangle($cAxis, $bx1, $by1, ($bx2 - $bx1), ($by2 - $by1))
    for ($i = 1; $i -lt 4; $i++) {
        $yy = $by1 + ($by2 - $by1) * $i / 4
        $g1.DrawLine($cGrid, $bx1, $yy, $bx2, $yy)
    }
    Txt $g1 '可用 / 空闲+零页（MB，左轴）' $bx1 ($by2 + 20) $fAxis $cSub
    $rt = '硬缺页/s（右轴）'
    $sz = $g1.MeasureString($rt, $fAxis)
    Txt $g1 $rt ($bx2 - $sz.Width) ($by2 + 20) $fAxis $cSub

    if ($srows.Count -eq 0) { $k++; continue }

    # 该面板所有行共用一个纵轴量程，避免逐行缩放造成误读
    $winAll = @()
    $maxMB = 1; $maxHF = 1; $minMB = [int64]::MaxValue
    foreach ($row in $srows) {
        $w = @($samp | Where-Object { $_.t -ge ($row.t0 - 60) -and $_.t -le ($row.t0 + 120) })
        $winAll += , @($w)
        foreach ($s in $w) {
            foreach ($v in @($s.avail, $s.free)) { if ($v -gt $maxMB) { $maxMB = $v } ; if ($v -lt $minMB) { $minMB = $v } }
            if ($s.hf -gt $maxHF) { $maxHF = $s.hf }
        }
    }
    if ($minMB -eq [int64]::MaxValue) { $minMB = 0 }
    $yBase = [math]::Floor($minMB / 500.0) * 500
    if ($yBase -lt 0) { $yBase = 0 }
    $yTop = [math]::Ceiling(($maxMB + 100) / 500.0) * 500
    $hfTop = [math]::Ceiling(($maxHF + 1) / 10.0) * 10

    $xOf = { param($rel) return [single]($bx1 + (($rel + 60) / 180.0) * ($bx2 - $bx1)) }
    $yOf = { param($mb) return [single]($by2 - (($mb - $yBase) / ($yTop - $yBase)) * ($by2 - $by1)) }
    $yhfOf = { param($hf) return [single]($by2 - ($hf / $hfTop) * ($by2 - $by1)) }

    foreach ($rel in @(-60, -30, 0, 30, 60, 90, 120)) {
        $xx = & $xOf $rel
        $pen = if ($rel -eq 0) { $cT0 } else { $cGrid }
        $g1.DrawLine($pen, $xx, $by1, $xx, $by2)
        $lab = "$rel"
        $sz2 = $g1.MeasureString($lab, $fAxis)
        Txt $g1 $lab ($xx - $sz2.Width / 2) ($by2 + 4) $fAxis $cSub
    }
    $rangeTxt = "左轴 {0}–{1} MB　右轴 0–{2}/s" -f $yBase, $yTop, $hfTop
    $szr = $g1.MeasureString($rangeTxt, $fAxis)
    Txt $g1 $rangeTxt ($bx2 - $szr.Width) ($by1 - 14) $fAxis $cSub
    if ($srows.Count -eq 1) {
        Txt $g1 '粗线＝可用　灰虚＝空闲+零页（应清的那根杆）　红线＝硬缺页（右轴）' $bx1 ($by1 - 14) $fAxis $cSub
    } else {
        Txt $g1 '每行一组同色：粗线＝可用，细线＝硬缺页（右轴）；多行不叠同一根杆，故不画灰虚' $bx1 ($by1 - 14) $fAxis $cSub
    }

    # 每行一条时间序列（点与点之间连线＝原始采样，不是拟合）。同一情境多行时用不同颜色区分，
    # 否则两条曲线叠在一个坐标系里谁也认不出谁。
    $pal = @(
        [System.Drawing.Color]::FromArgb(31, 111, 178),
        [System.Drawing.Color]::FromArgb(46, 139, 139),
        [System.Drawing.Color]::FromArgb(120, 100, 200),
        [System.Drawing.Color]::FromArgb(190, 120, 40)
    )
    $ci = 0
    foreach ($row in $srows) {
        $col = $pal[$ci % $pal.Count]
        $penA = New-Object System.Drawing.Pen $col, 2
        $penH = New-Object System.Drawing.Pen ([System.Drawing.Color]::FromArgb(200, $col.R, $col.G, $col.B)), 1.7
        $brushA = New-Object System.Drawing.SolidBrush $col
        $w = $winAll[$ci]
        $swY = $by1 + 6 + $ci * 14
        Txt $g1 ("#{0} {1}　fz {2}→{3} MB　hf {4}→{5}/s" -f $row.idx, (TsShort $row.t0), $row.fz0, $row.fz1, $row.hfB, $row.hfA) ($bx1 + 6) $swY $fSmall $brushA
        $ci++
        if ($w.Count -lt 2) { $penA.Dispose(); $penH.Dispose(); $brushA.Dispose(); continue }
        for ($j = 1; $j -lt $w.Count; $j++) {
            $a = $w[$j - 1]; $b = $w[$j]
            $xa = & $xOf ($a.t - $row.t0); $xb = & $xOf ($b.t - $row.t0)
            $g1.DrawLine($penA, $xa, (& $yOf $a.avail), $xb, (& $yOf $b.avail))
            if ($srows.Count -eq 1) { $g1.DrawLine($cFree, $xa, (& $yOf $a.free), $xb, (& $yOf $b.free)) }
            $g1.DrawLine($penH, $xa, (& $yhfOf $a.hf), $xb, (& $yhfOf $b.hf))
        }
        foreach ($s in $w) {
            $g1.FillEllipse($brushA, ((& $xOf ($s.t - $row.t0)) - 1.8), ((& $yOf $s.avail) - 1.8), 3.6, 3.6)
        }
        $penA.Dispose(); $penH.Dispose(); $brushA.Dispose()
    }
    $k++
}

$g1.Dispose()
$p1 = Join-Path $OutDir 'fig1-scen-window.png'
$img1.Save($p1, [System.Drawing.Imaging.ImageFormat]::Png)
$img1.Dispose()

# ---------------- 图2：CPU 增量 × FZ 净留存，硬缺页变化着色 ----------------
$W2 = 1400; $H2 = 880
$img2 = New-Object System.Drawing.Bitmap $W2, $H2
$g2 = [System.Drawing.Graphics]::FromImage($img2)
$g2.SmoothingMode = [System.Drawing.Drawing2D.SmoothingMode]::AntiAlias
$g2.TextRenderingHint = [System.Drawing.Text.TextRenderingHint]::ClearTypeGridFit
$g2.Clear([System.Drawing.Color]::White)

Txt $g2 '图2 · 帕累托前沿（CPU 增量 × FZ 净留存；硬缺页下降=绿，未降=红）' 24 16 $fTitle $cInk
$fig2Note = if ($prows.Count -lt $MinN) { "样本不足（n<$MinN），只画点" } else { "n>=$MinN；本轮仍只画点，未做拟合" }
Txt $g2 ("数据 data\actions.csv n={0} · 生成于 {1} · {2}；fz/hf/CPU 任一缺失均不入图" -f $prows.Count, $now, $fig2Note) 24 46 $fBody $cSub

$bx1 = 130; $bx2 = 1330; $by1 = 110; $by2 = 760
$g2.DrawRectangle($cAxis, $bx1, $by1, ($bx2 - $bx1), ($by2 - $by1))
for ($i = 1; $i -lt 4; $i++) {
    $yy = $by1 + ($by2 - $by1) * $i / 4
    $g2.DrawLine($cGrid, $bx1, $yy, $bx2, $yy)
}
for ($i = 1; $i -lt 6; $i++) {
    $xx = $bx1 + ($bx2 - $bx1) * $i / 6
    $g2.DrawLine($cGrid, $xx, $by1, $xx, $by2)
}

$xAbs = 20
foreach ($r in $prows) { $d = [math]::Abs($r.cpuA - $r.cpuB); if ($d -gt $xAbs) { $xAbs = $d } }
$xAbs = $xAbs + 4
$yLo = 0; $yHi = 0
foreach ($r in $prows) { $v = $r.fz1 - $r.fz0; if ($v -lt $yLo) { $yLo = $v }; if ($v -gt $yHi) { $yHi = $v } }
$yLo = $yLo - 60; $yHi = $yHi + 120

$xOf2 = { param($d) return [single]($bx1 + (($d + $xAbs) / (2 * $xAbs)) * ($bx2 - $bx1)) }
$yOf2 = { param($v) return [single]($by2 - (($v - $yLo) / ($yHi - $yLo)) * ($by2 - $by1)) }

# 0 线（两维的分解线）
$g2.DrawLine($cT0, $bx1, (& $yOf2 0), $bx2, (& $yOf2 0))
$g2.DrawLine($cT0, (& $xOf2 0), $by1, (& $xOf2 0), $by2)
Txt $g2 'CPU 降 ←' ($bx1 + 4) ($by2 + 6) $fAxis $cSub
$t2 = '→ CPU 升'
$sz3 = $g2.MeasureString($t2, $fAxis)
Txt $g2 $t2 ($bx2 - $sz3.Width) ($by2 + 6) $fAxis $cSub
Txt $g2 ("纵轴 FZ 净留存 {0}…{1} MB　0 线处＝没留存" -f $yLo, $yHi) $bx1 ($by1 - 16) $fAxis $cSub
Txt $g2 '位置只看 CPU×FZ；颜色另看 hf，红点即使位于左上也不算改善' ($bx1 + 8) ($by1 + 8) $fSmall $cSub

foreach ($r in $prows) {
    $dx = $r.cpuA - $r.cpuB
    $dyv = $r.fz1 - $r.fz0
    $dhf = $r.hfA - $r.hfB
    $px = & $xOf2 $dx
    $py = & $yOf2 $dyv
    $br = if ($dhf -lt 0) { New-Object System.Drawing.SolidBrush ([System.Drawing.Color]::FromArgb(46, 134, 87)) } else { New-Object System.Drawing.SolidBrush ([System.Drawing.Color]::FromArgb(192, 57, 43)) }
    $g2.FillEllipse($br, ($px - 5), ($py - 5), 10, 10)
    $br.Dispose()
    $lab = "#{0} {1} ΔCPU{2}{3} FZ{4}{5} Δhf{6}{7}" -f $r.idx, (TsShort $r.t0), $(if ($dx -ge 0) { '+' } else { '' }), $dx, $(if ($dyv -ge 0) { '+' } else { '' }), $dyv, $(if ($dhf -ge 0) { '+' } else { '' }), $dhf
    Txt $g2 $lab ($px + 8) ($py - 7) $fSmall $cInk
}

$g2.Dispose()
$p2 = Join-Path $OutDir 'fig2-pareto.png'
$img2.Save($p2, [System.Drawing.Imaging.ImageFormat]::Png)
$img2.Dispose()

# ---------------- 图3：样本不足，不伪造 office 情境 ----------------
Write-Output ''
Write-Output '图3 参数热力图：NOT DRAWN'
Write-Output '  六特征判据已按卷二 §10.7 固定；samples.csv 第 9 列 scen 从 5.10.5 开始积累。'
Write-Output '  旧档没有前台证据，情境为未知，绝不反推 office；每格分母不足 30 档前只写样本不足。'
Write-Output ''
Write-Output ("产出：{0}" -f $p1)
Write-Output ("      {0}" -f $p2)
Write-Output ("      {0}" -f $readinessPath)
