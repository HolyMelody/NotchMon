# 工程账本（ENGINEERING）

这份文件是给「下一个接手的人或 AI」看的，不是用户手册。目标只有一个：**换一台机器、换一个 AI，能在不重复踩坑的前提下把定制改完。**

约定三条：

1. 动手前先读本文件第 2、3、4 节，确认这台机器的事实和构建链没变。
2. 任何一次改动，无论成败，都在第 7 节「变更记录」追加一条。写清现象、根因、试过什么、最后怎么解。
3. 本节结论只写已经在这台机器上跑过的；没跑的一律标 `未验证`，不要把推断写成结论。

---

## 1. 项目定位

Windows 顶部刘海条 + 任务栏贴窗条的轻量监控，加一键内存优化与常驻传感器。约束：不常驻 PowerShell、不装驱动、不弹 UAC；界面与采样全在原生 C++；配置只走 ini 与计划任务。

三个可执行 + 两个脚本的分工见 `README.md`「组成」。这里只记工程事实。

## 2. 本机事实快照（定制基线）

| 项 | 值 |
|---|---|
| 机型 / CPU | `11th Gen Intel Core i5-11300H @3.10GHz`，4 核 8 线程，Tiger Lake-H，TjMax≈100℃ |
| 内存 | 15.79 GB（任务管理器口径），提交上限 28 GB |
| 系统 | Windows 10 19045（22H2），任务栏在底部、未自动隐藏 |
| 屏幕 / DPI | 2240×1400，缩放 150%（DPI 144） |
| 权限模型 | 界面与传感器走计划任务 `NotchMonUI` / `NotchMonSens`，`HighestAvailable`，开机即为提权态；`schtasks /create /rl HIGHEST` 在非管理员会话会被拒 |
| HVCI（内存完整性） | 注册表项不存在，未开启 |
| 温度来源 | 主：`PawnIO + IntelMSR.bin`（Intel 签名只读驱动，随 `NotchMonSens.exe` 落地） |
| HWiNFO64 | `C:\Program Files\HWiNFO64` 已安装、默认不运行、`Shared Memory` 未勾（仅当需要每核温度时才启用） |
| 工具链 | `E:\app\MinGW\bin\g++.exe` / `windres.exe`；`C:\Program Files\7-Zip\7z.exe` |

换机器时先重测这几项，尤其**分辨率+DPI**与**任务栏位置/自动隐藏**，条的位置算法全依赖它们。

## 3. 构建与部署（唯一入口，别自创）

```powershell
# 界面（改动 src\NotchMon.cpp 后）
& "E:\app\MinGW\bin\g++.exe" -O2 -s -mwindows -municode -finput-charset=UTF-8 `
  -o NotchMon.exe src\NotchMon.cpp -lgdi32 -luser32 -lshell32 -lpdh -lole32 -loleaut32 -lpsapi

# 传感器
& "E:\app\MinGW\bin\g++.exe" -O2 -s -mwindows -municode -finput-charset=UTF-8 `
  -o NotchMonSens.exe src\NotchMonSens.cpp -ladvapi32

# 守护
& "E:\app\MinGW\bin\g++.exe" -O2 -s -mwindows -municode -finput-charset=UTF-8 `
  -o NotchMonGuard.exe src\NotchMonGuard.cpp

# 出包（改 tools\build-release.ps1 的 $Ver 之后）
powershell -NoProfile -ExecutionPolicy Bypass -File tools\build-release.ps1
```

替换正在运行的界面（别直接覆盖，文件被占用会失败）：

```powershell
Stop-Process -Name NotchMon -Force; Start-Sleep -Seconds 3
Copy-Item 新编译.exe NotchMon.exe -Force
schtasks /run /tn NotchMonUI
```

三条硬规矩：

- 所有 `.ps1` 存成 **UTF-8 带 BOM**。PowerShell 5.1 读无 BOM 的 UTF-8 会解析失败（`restore.ps1` 就这样被改坏过一次）。
- C++ 源统一 `-finput-charset=UTF-8`，文件本身是 UTF-8。
- 改完 exe 要同步三处指纹：`src\backup\new\`、`src\backup\restore.ps1` 的 `[new]` 段、README/验收报告里的哈希。`restore.ps1 -Check` 必须全绿再提交。

## 4. 可行的路径（已经跑通，可复用）

| 能力 | 做法 | 验证入口 | 代价 |
|---|---|---|---|
| 封装温度（主） | `NotchMonSens.exe` 经 `PawnIO + IntelMSR.bin` 读 `0x1A2`（Tjmax）、`0x19C`（每核 DTS），`温度 = Tjmax − 读数` | 界面 `TEMP`、`diag\ui.log` 的 SensData | 零新增进程、零新增驱动，1℃ 粒度 |
| 每核温度 + 0.5℃（可选增强） | 只读映射 `Global\HWiNFO_SENS_SM2`，校验 `0x53695748`，按显式偏移取表头与读数，每条取末尾四个 double 的第一个 | `ui.log` 的 `hwinfo: 表 … 元素 … 字节，封装偏移=…` | HWiNFO 常驻约 30 MB（**仅当用户主动勾 Shared Memory**）；未开时每 15 s 一次失败调用、零内存 |
| 贴任务栏显示 | 独立 popup 窗（`WS_EX_TOOLWINDOW\|TOPMOST\|NOACTIVATE`），每秒按 `TrayNotifyWnd` 左边缘重算位置，DPI 走 `WM_DPICHANGED` | 截屏 `diag\tb_overlay.png`；`ui.log` 的 `taskbar:` 行 | 一条 378×46 物理像素窗，无子窗口 |
| 条上直接跑优化 | 条窗口内切两块命中区：左侧开管理页，右侧 48 DIP「优化」药丸调 `DoOptimize()` | `ui.log` 的 `药丸按下，跑一键优化` + `fast lane: …` | 无 |
| 真交互验证（窗口在提权进程里） | 从**进程内部**用调试钩子触发，例如临时编译一份读环境变量后调 `PanOpen()` 的副本 | `diag\panel_shot.png`（584×488，七行完整） | 仅测试期，正式包不含任何开关 |
| 守护误清收口 | 判据改 `可用<800M` 且 `硬缺页>2000/s` 连续 3 拍 + `待机≥250M` + 冷却 240 s，成功后计数清零 | `diag\guard.log` 的 `配置 |` 与 `账本 |` 行 | 每 4 分钟一次采样，几乎零 CPU |
| 版本回滚 | `src\backup\restore.ps1 -Check / -To old / -To new`，成对替换 UI+Sens（结构体字段变过，禁止混搭） | `-Check` 两段全绿 | 无 |

## 5. 不可行的路径（试过、死了、别再试）

| 尝试 | 现象 | 根因 | 替代方案 |
|---|---|---|---|
| `SetParent` 把条窗挂进 `Shell_TrayWnd` | 日志报 `embedded`、`IsWindowVisible=True`、`GetWindowRect` 落在任务栏内，但截屏整块空白 | 跨进程父子窗口的 DPI 虚拟化：两进程感知级别不同，坐标与绘制被换算两次 | 独立 popup 贴窗（`bar=overlay`），`bar=embed` 只记一行日志、恒按贴窗跑 |
| 创建时直接以任务栏为父（`WS_CHILD`） | 出一块纯色、位置左移一截、文字不出 | 同上 | 同上 |
| `SendMessage/PostMessage(WM_LBUTTONUP)` 触发条窗点击 | 多数不生效、偶发生效，日志时有时无 | 目标进程是 `HighestAvailable` 提权态，非提权脚本的消息被 UIPI 拦掉 | 测试走进程内钩子；真实验证交给真人点一次 |
| 用 `mouse_event` 合成点击条左侧 | 药丸区偶发成功，文字区多次无响应 | 合成输入落到哪个窗口不稳定（该点曾被 `Ghost` 类窗口覆盖） | 同上，不靠合成输入做验收 |
| 把 `NotchMon.ini` 打进安装包资源（`110 RCDATA`） | `windres` 报 `can't open file ..\dist\payload\NotchMon.ini`；`Copy-Item` 与 `[IO.File]::Copy` 都出现“复制成功但不落地” | 疑似防病毒/文件系统拦截，未定位到确证 | 安装包只靠程序内置默认值；`NotchMon.ini` 只随绿色版走 |
| 自写 KMDF 驱动读 MSR | 未实施 | 需签名/testsigning、蓝屏风险、杀软误报、HVCI 冲突、卸载残留，成本换 0.5℃ 不划算 | 复用 Intel 签名的 `PawnIO`（已随 Sens 落地） |
| `LibreHardwareMonitor + WMI` | 未采用 | 要多带一个第三方驱动 + 一个常驻进程，只有“要分发给别人”时才划算 | 自用走 MSR + 可选 HWiNFO |
| `GetPrivateProfileIntW` 读 `mode=taskbar` | 返回 0，显示位置错成刘海条 | 该函数只认十进制数字，非数字值一律回 0 | 一律用字符串读 + 自己比较 |
| `schtasks /create /rl HIGHEST` 在普通会话 | `Access denied` | 建 Highest 任务本身就要管理员 | 用已提权的安装器/`setup-*.bat` 建任务，人工只做一次 |
| `Start-Process -Verb RunAs` 自提权 | 本机秒拒 | UAC 策略 | 同上，靠计划任务的 Highest 直接起 |
| `$pid` 当变量名写进 ps1 | `Cannot overwrite variable PID` | `$pid` 是 PowerShell 只读自动变量 | 换名（如 `$ppid`） |

## 6. 关键接口与数据

- **SensData 共享内存**：`Local\NotchMonSens_v1`，字段含 `cpu/mem/freeMB/tempC/freqMHz/magic`。UI 与 Sens 必须同版本成对替换。
- **HWiNFO 共享内存**：`Global\HWiNFO_SENS_SM2`；头偏移 `sig@0 / offS@24 / szS@28 / nS@32 / offR@36 / szR@40 / nR@44`；读数区每条末尾 32 B 是 `Value/Min/Max/Avg` 四个 double，取第一个；字符串为 ANSI。
- **配置** `NotchMon.ini`：`[ui] mode=taskbar|notch|off`、`bar=overlay|embed`（`embed` 已废）；`[guard] avail_mb / pages_in / standby_mb / cooldown_s`。
- **日志**：`diag\ui.log`（每次启动清空）、`diag\guard.log`、`diag\guard_ack.log`、`diag\guard_request.flag`。
- **窗口类名**：条 `NotchMonTaskBar`、面板 `NotchMonPanel`、消息窗 `NotchMonMsg`、刘海条 `NotchMon`。
- **计划任务**：`NotchMonUI`（界面，Highest）、`NotchMonSens`（传感器）、`NotchMonGuard`（守护）。

## 7. 变更记录（每次改动都往这里追加）

格式：`日期 · 版本 · 谁改 · 目标 / 改了哪些文件 / 新踩的坑 / 怎么验证 / 怎么回滚`

---

### 2026-12-12 · v5.7.5 · 任务栏四段数字 + 温度 + 优化药丸

- **目标**：条上从两段扩成 `CPU% · 内存% · 温度 · 可用`；右端加「优化」药丸；管理页补温度行。
- **文件**：`src\NotchMon.cpp`（温度读取模块、`TbText/TbMeasure/TbPaint/TbProc`、`PanPaint` 七行）、`NotchMon.ini`（未变）、`README.md`、`src\backup\restore.ps1`、`tools\build-release.ps1`（`$Ver=5.7.5`）。
- **新踩的坑**：
  1. 面板温度行一度恒显示 `封装 0℃`——格式串里用了全局 `g_tempPkg` 而不是本地的 `pkg`（回落到 Sens 值时全局仍为 0）。改成 `pkg` 后实测 `封装 45℃`。
  2. 合成点击进不了提权窗口（见第 5 节），验收改用进程内钩子编译一份测试副本，截 `diag\panel_shot.png` 确认 584×488、七行不溢出。
  3. `Set-Content -Encoding UTF8` 在 pwsh 7 写出的是**无 BOM** UTF-8，`restore.ps1` 随即被 PS 5.1 读坏（`Missing closing ')'`）。改用 `-Encoding utf8BOM`。
  4. 早期把「温度来自 MSR 通道」当新发现重讲了一遍，因为这条结论只散落在版本日志里。**本文件第 4 节就是为此建立**：结论要有唯一落点。
- **验证**：`diag\tb_overlay.png`（`CPU 100% · 内存 82% · 46℃ · 可用 2.9G` + 药丸）；`diag\panel_shot.png`（七行、`封装 45℃`）；`restore.ps1 -Check` 五项全绿；进程 `WS 16.2 MB / 私有 9.1 MB / 3 线程 / CPU 0.01%`。
- **回滚**：`restore.ps1 -To new` 回到本套；`-To old` 回 2026-12-10 改造前四行竖排版。

### 2026-12-12 · v5.7.5 文档补齐

- **目标**：把温度取数路线与失败路径写成账本，供后续每台机器定制时直接读。
- **文件**：`ENGINEERING.md`（本文件）、`AGENTS.md`、`README.md`（新增「温度取数路线账本」「走过的坑（不可行路径与替代）」两节）。
- **新踩的坑**：无（纯文档）。
- **验证**：README 两节与第 4、5 节内容一致；`AGENTS.md` 能在仓库根直接命中。
- **回滚**：`git revert` 对应提交。

## 8. 下一个 AI 的开工顺序

1. 读 `AGENTS.md` → 本文件第 2、3 节，重测机器事实。
2. `restore.ps1 -Check`，确认盘上是哪一套、备份是否完整。
3. 读 `README.md` 最新一节，确认当前行为。
4. 动手；改完按第 3 节编译、按第 7 节追加记录、跑 `-Check`、提交三处指纹。
5. 任何新坑先进第 5 节（现象/根因/替代），不要只写在提交信息里。
