# NotchMon 安装指南（5.10.25）

本指南覆盖两种交付形态的安装方式、落位清单、计划任务、注册表、温度通道（PawnIO）依赖、卸载与回滚。程序内部组成、采样判据与脚本说明见仓库根目录 `README.md`。

## 1. 交付形态

| 产物 | 形态 | 安装方式 |
|---|---|---|
| `NotchMon-<版本>-setup.exe` | 薄安装包（自带 C++ 安装器，无第三方运行时） | 双击，安装时弹一次 UAC |
| `NotchMon-<版本>-portable.zip` | 绿色版（解压即用） | 解压后双击 `setup-ui.bat` 补装任务 |

运行环境：Windows 10 / 11；PowerShell 5.1 及以上（安装器以 `powershell.exe -NoProfile -ExecutionPolicy Bypass -File` 调用脚本）。安装包未签名，首次运行可能出现 SmartScreen「未知发布者」提示。

### 1.1 薄安装包 setup.exe

默认安装目录为 `C:\Program Files\NotchMon`，可用命令行开关覆盖。

| 开关 | 作用 |
|---|---|
| `/dir=<路径>` | 指定安装目录（含空格需加引号） |
| `/quiet` | 不弹确认框、不弹结果框、不出进度条（供脚本调用） |
| `/extractonly <目录>` | 只把内嵌文件摊到目录，不写任务、不写注册表（验包用） |
| `/uninstall` | 走卸载流程（安装目录里的 `Uninstall.exe` 就是它自己） |

安装流程（`DoInstall`）：

1. 创建安装目录与 `diag\` 子目录；
2. 展开内嵌的 11 项载荷（见第 2 节）；
3. 把安装器自身复制为安装目录下的 `Uninstall.exe`；
4. 依次调用三个 setup 脚本注册计划任务（见第 3 节）；
5. 创建桌面与开始菜单快捷方式；
6. 写入 HKLM 卸载注册表项；
7. 安装完成后立即拉起 `NotchMon.exe`。

任务装不上不会把整次安装判为失败：界面会退回免提权（`-NoElevate`）模式，需要管理员的步骤只记日志、跳过。

### 1.2 绿色版 portable.zip

解压后目录内包含界面、传感器、守护三个原生程序与历史遗留的 `Optimize.ps1` / 闲置扫描脚本；**5.10.28 起清理线停用**，界面不再调用清理脚本或守护清理，只做只读诊断（安装目录里保留旧脚本仅为回滚/兼容）。补装登录自启任务的步骤：

- 双击 `setup-ui.bat`（等价于运行 `tools\setup-ui-task.ps1`），首次弹一次 UAC；之后每次登录由系统静默拉起。
- 传感器任务 `NotchMonSens` 由 `tools\nm.ps1 -Action setup` 补建（`schtasks /create /sc ONLOGON /rl HIGHEST`）。

绿色版包内文件（`tools\build-release.ps1` 的 portable 清单）：`NotchMon.exe`、`NotchMonSens.exe`、`NotchMonGuard.exe`、`Optimize.ps1`、`IdleScan.ps1`、`README.md`、`setup-optimize-task.ps1`、`setup-ui.bat`、`uninstall.ps1`、`idle-test.ps1`、`NotchMon.ini`、`IntelMSR.bin`、`nm.exe`、`tools\setup-ui-task.ps1`、`tools\nm.ps1`，以及 `status.bat`、`start.bat`、`stop.bat`、`restart.bat`、`setup-task.bat`、`guard-setup.bat`、`tail-log.bat` 包装脚本。

## 2. 安装落位清单（11 项载荷）

安装器内嵌资源 RCDATA 101–111，与落位文件一一对应（来源：`installer\installer.rc`、`installer\Installer.cpp` 的 `g_files`）：

| 资源 ID | 落位文件 | 作用 |
|---|---|---|
| 101 | `NotchMon.exe` | 界面进程：监控条、结果卡、托盘、10 秒进程采样 |
| 102 | `NotchMonSens.exe` | 传感器进程：温度/频率读数，写共享内存 `Local\NotchMonSens_v1` |
| 103 | `Optimize.ps1` | **历史脚本（5.10.28 起不随按钮/热键/面板调用）**：旧版一键优化入口；现行「优化」按钮只弹出只读归因卡片 |
| 104 | `IdleScan.ps1` | 闲置识别与分级清理（A1 / A1g / A2 / B） |
| 105 | `README.md` | 仓库说明文档 |
| 106 | `tools\setup-ui-task.ps1` | 注册 `NotchMonUI` 登录自启任务 |
| 107 | `setup-optimize-task.ps1` | 注册 `NotchMonOptimize` 免 UAC 优化任务 |
| 108 | `NotchMonGuard.exe` | **历史守护程序（5.10.28 起界面不再发清理请求）**：旧版读 `diag\guard_request.flag` 的 `cmd`（`cmd=4` 清全部待机；缺省 `cmd=5` 清低优先级待机），写 `diag\guard_ack.log` 回执；安全闸 `NM_MEMORY_ACTIONS_ENABLED=0` 时只写 `blocked:` 行即退出 |
| 109 | `tools\setup-guard-task.ps1` | 注册 `NotchMonPurge` 守护任务 |
| 110 | `nm.exe` | 状态查询 + 脚本优化入口（`nm status --json`；`nm whoeats [--json]` 只读诊断卡顿归因：内存/CPU/IO/硬缺页，见 4.4；`nm optimize [--wait [秒]] [--open-panel] [--root 目录]`，见 4.3） |
| 111 | `IntelMSR.bin` | PawnIO 固件 blob（Intel MSR 温度读取） |

## 3. 计划任务（4 条）

生产环境实际存在四条任务，可用 `schtasks /query /tn <任务名> /fo list /v` 只读核对：

| 任务名 | 触发 | 运行身份 / 权限 | 动作 | 作用 |
|---|---|---|---|---|
| `NotchMonUI` | 登录时 | 当前用户，最高权限（HIGHEST） | `NotchMon.exe` | 界面自启；电池可用、无运行时限、多实例并行（经 XML 补写） |
| `NotchMonSens` | 登录时 | 当前用户，最高权限（HIGHEST） | `NotchMonSens.exe` | 传感器读数进程，心跳写入共享内存 |
| `NotchMonOptimize` | 仅手动触发（历史） | 当前用户，最高权限（HIGHEST） | `powershell.exe -NoProfile -ExecutionPolicy Bypass -WindowStyle Hidden -File "<安装目录>\Optimize.ps1" -Safe -Idle -NoElevate` | 旧版脚本优化任务；5.10.28 起界面不再调起它，保留仅为兼容 |
| `NotchMonPurge` | 无触发（历史条目） | 当前用户，最高权限（HIGHEST） | `NotchMonGuard.exe` | 旧版清理任务；5.10.28 起界面不再 `schtasks /run` 调它，清理线已停 |

说明：

- `NotchMonOptimize` 的执行时限为 30 分钟，多实例策略 `IgnoreNew`，允许电池启动。
- 守护任务单开一条，是因为主优化任务 `IgnoreNew` 会拒收 `/run`；且内存极紧时 PowerShell 自身起不来，必须走原生 exe。
- 任务缺失时的补装：绿色版跑 `setup-ui.bat`；传感器任务用 `tools\nm.ps1 -Action setup`，或手工执行 `schtasks /create /tn NotchMonSens /tr "<NotchMonSens.exe 路径>" /sc ONLOGON /rl HIGHEST /ru <用户名> /f`。

## 4. 注册表与快捷方式

### 4.1 卸载注册表项

安装器写入 `HKLM\Software\Microsoft\Windows\CurrentVersion\Uninstall\NotchMon`：

| 值名 | 内容 |
|---|---|
| `DisplayName` | `NotchMon` |
| `DisplayVersion` | 安装版本号（编译期由 `src\nm_status.h` 的 `NM_VER_STR` 传入） |
| `Publisher` | `HolyMelody` |
| `InstallLocation` | 安装目录 |
| `DisplayIcon` | `C:\Windows\System32\shell32.dll,13` |
| `UninstallString` | `"<安装目录>\Uninstall.exe" /uninstall` |
| `NoModify` / `NoRepair` | `1`（禁止修改与修复入口） |

### 4.2 快捷方式

- 桌面：`NotchMon.lnk`，目标 `NotchMon.exe`，工作目录为安装目录；
- 开始菜单：`NotchMon.lnk`，同上；描述为「刘海条监控 + 只读卡顿归因（不做内存清理）」。

### 4.3 `nm.exe optimize`（脚本触发的一次优化）

`nm.exe optimize`（别名 `opt`）是 5.10.27 起的脚本入口：往 `<安装目录>\diag\opt_request.flag` 写一份请求文件，界面落盘线程约 1 秒内消费，走与托盘/面板「优化」同一条 `DoOptimize()`。

```powershell
& '<安装目录>\nm.exe' optimize                        # 写请求，不等结果（面板关着）
& '<安装目录>\nm.exe' optimize --wait 25 --open-panel # 等 D3：面板未开则先打开，等 resp-wire: D3 行
& '<安装目录>\nm.exe' optimize --root '<安装目录>'    # 指定安装目录（默认取 nm.exe 所在目录）
```

- 选项：`--wait [秒]`（默认 15 s；等 `diag\ui.log` 出现本轮 `opt request: consumed` 后的新 `resp-wire: D3 t_done=` 行，并回显 `data\actions.csv` 与 `data\resp_pairs.csv` 末行）；`--open-panel`（面板未开时先打开——D3 要等面板自绘 ack，10 s 窗口）；`--root <目录>`。
- 返回码：`0` 成功；`2` 用法或目录/日志文件缺失；`3` 界面没在运行或快照不新鲜（>5000 ms）；`4` 超时未见 D3。
- 请求文件规则：只接受 15 s 内新写的普通文件（更旧记为 `opt request: stale flag dropped` 并删）、读后先删再派发（防重放）、拒绝重解析点（`opt request: reparse point rejected`）、正文须 `opt=1` 开头（否则 `opt request: bad body ignored`）。
- 安全语义与手点一致：`NM_MEMORY_ACTIONS_ENABLED=0` 时 `DoOptimize()` 走只读归因（弹四维归因卡片），不清待机、不裁剪、不清理。
- 验收样例（隔离宏=1 实例）：`nm.exe optimize --wait 25 --open-panel` → `rc=0`，`ui.log` 出现 `opt request: consumed (panel=1) -> WM_NM_OPTREQ`、`fast lane: … ms=15 …`、`resp-wire: D3 t_done=…`，`actions.csv` 与 `resp_pairs.csv` 末行的 `t_done` 同值。

### 4.4 `nm.exe whoeats`（只读诊断：卡顿归因，谁在吃、该关谁）

`nm.exe whoeats`（别名 `we`）是 5.10.28（R9）起的**纯只读**诊断子命令；2026-12-24「换方向」判决后扩成四维归因（卡顿归因面板的命令行版）。不写文件、不建窗口、不开进程句柄、不清内存、不裁工作集，跑一次约 1–1.2 秒（默认 1000 ms 窗口；配套采集脚本默认 4000 ms）。

```powershell
& '<安装目录>\nm.exe' whoeats                  # 文本版：一句话 + 系统一行 + 判据 + 四张榜
& '<安装目录>\nm.exe' whoeats --json           # 给脚本：单行 JSON（schema=3）
& '<安装目录>\nm.exe' whoeats --top 12 --sample-ms 2000
```

- 选项：`--json`（单行 JSON，`verdict.code` 是机器可读结论）；`--top N`（每榜条数，默认 8，上限 20）；`--sample-ms 毫秒`（采样窗口，默认 1000，范围 200–5000）。
- 顶部 `[一句话]` 直接回答「现在谁在吃、该关谁」；四张榜：按**工作集**（附私有提交与近窗提交 Δ）、按 **CPU%**（单核归一：1 个逻辑核满载 = 100%，多核合计可超 100%，附整机占比）、按 **IO**（进程读写 MB/s，含硬缺页/s）、按**硬缺页**（进程 HardFaultCount 增量/秒）。
- 标签口径：系统行写「待机（Normal+Reserve，优先级 0–5）」= 进程优先级 0–5 的待机页（本机 Win10 19045 实测 Reserve = prio 0–4、Normal = prio 5、Core = prio 6–7）；另单列「待机 prio0 直读」= `PageCountByPriority[0]`（cmd5 真正会清的那一档，通常 0–几 MB）。不再把前者叫「低优先级待机」。
- 判据阈值（只给建议，不执行动作）：内存紧 = 可用 <1200 MB 或 提交 ≥85%；CPU 忙 = 整机 ≥85%；磁盘压力 = 硬缺页 ≥2000/s **且**（系统 IO ≥20 MB/s 或单一进程硬缺页 ≥50/s）；单核热点 = 某进程 ≥40% 单核；IO 活跃 = 某进程 ≥5 MB/s；硬缺页瞬时高但无旁证 = `hf_burst`。`verdict.code` 取值 `cpu_pressure` / `mem_pressure` / `disk_pressure` / `cpu_single_core` / `io_active` / `hf_active` / `hf_burst` / `no_pressure`；`verdict.gist` 是一句话，`verdict.advice` 按进程类别（系统/安全、编译/脚本、浏览器、常驻客户端）给建议。
- 取数（全部只读）：`NtQuerySystemInformation(SystemProcessInformation=5)` 一次拿全表（CPU/工作集/私有提交/IO/硬缺页 + 名字，不逐个 OpenProcess）、`SystemPerformanceInformation=2`（提交量/上限、系统 IO 吞吐、PageReadCount 差分 = 系统硬缺页/s）、`SystemMemoryListInformation=80`（待机分桶与零页/空闲页）、`GlobalMemoryStatusEx`（总量/可用）。**不用 PDH**：本机 `PdhAddEnglishCounterW` 解析英文计数器名一次要约 6.7 s，自身开销过不了线。取不到的字段写 `-1` / `null`，不填 0 冒充。
- 自耗（4000 ms 窗口、~390 进程，3 连测）：CPU 31.2 ms（≈0.75–0.77% 单核，占 8 核整机约 0.1%）、峰值工作集 7.6 MB；满足 <1% 单核 / <30 MB。
- 返回码：`0` 成功；`2` 用法错误；`5` 取不到系统内存信息。
- 配套一键采集/回看：`tools\whoeats-capture.bat`（双击采一次，默认 4000 ms、Top 10；落盘 `whoeats-captures\snap-*.json/.txt` + `index.tsv`），`whoeats-capture.bat -Latest` 回看最近一次，`-List` 列全部，`-Show <文件名>` 看指定。`nm.exe` 自身仍零写，写盘只发生在采集脚本。
- 与旧脚本 `tools\who-eats.ps1` 的差别：`whoeats` 的 CPU 是**单核归一**（旧脚本是整机归一，差一个核数因子）；`whoeats` 现采待机分桶（旧脚本用状态快照账本，账本里没有 Normal/Reserve 细分）。两者不可混着比数。
- **按钮入口（2026-12-24 晚）**：任务栏右端「优化」药丸点一下 / 托盘「优化」/ `Win+Alt+O` / 面板「一键优化」走同一条 `DoOptimize()`；`NM_MEMORY_ACTIONS_ENABLED=0` 时不再走清理快车道，改为直接用同一套四维采样（`src\nm_diag.h`，2 秒窗口）并在右下角弹出同一张自绘卡片：顶部大字「该关谁：<进程>」+ 一句话 + 四张榜前 2 名，15 秒自收；不写文件、不启子进程、不清内存。再次点击会先亮出上一次结果并刷新。
- **内存真紧张只读雷达（5.10.28，Option C）**：外壳 1 Hz 读系统提交比与可用内存；`commit ≥ 90%` 或 `available < 10%` 连续 3 拍点亮，任务栏条显示「内存真紧张 · 谁在吃：<进程>」，归因卡片加同文案横幅与关闭建议；连续 3 拍回落熄灭。只读：不清内存、不弹窗、不写注册表，进程快照只在点亮时与之后每 60 秒取一次（单次只读快照，不 Sleep）。

## 5. 温度通道与 PawnIO 依赖

### 5.1 读数链路

`NotchMonSens.exe` 的温度取数路线（来源：`src\NotchMonSens.cpp`）：

1. 加载 `C:\Program Files\PawnIO\PawnIOLib.dll`；
2. 取导出符号 `pawnio_open` / `pawnio_load` / `pawnio_execute` / `pawnio_close`，打开 PawnIO 系统驱动；
3. 从 exe 所在目录读取 `IntelMSR.bin` 作为固件 blob，交给 `pawnio_load`；
4. 经 `ioctl_read_msr` 读 MSR：`0x1A2`（TEMP_TARGET，取 Tjmax）、`0x1B1`（IA32_PACKAGE_THERM_STATUS，封装温度）、`0xCE`（MSR_PLATFORM_INFO，非睿频倍频，仅日志）、`0x198`（IA32_PERF_STATUS，诊断用）；
5. 温度 = Tjmax − 距 Tjmax 偏移，写入共享内存供界面只读。

全程只读，不写任何寄存器。

### 5.2 IntelMSR.bin 校验

- 大小：5,452 字节；
- SHA-256：`30a5a302283de1e080dfee99e686eca91d7e53e911095cb91a320fb961f1ce12`；
- 核对命令：`Get-FileHash "<安装目录>\IntelMSR.bin" -Algorithm SHA256`。

源码树 `modules\` 目录下另存有 AMD、AppleT2、Nvidia、Zhaoxin 等其他平台 blob；安装包载荷只携带 `IntelMSR.bin`。

### 5.3 降级与错误码

无 PawnIO 运行库、驱动未起、blob 缺失或损坏时，温度不显示，界面进入降级态。错误码随共享内存心跳发布，可由状态口读取：

```powershell
& '<安装目录>\nm.exe' status --json | ConvertFrom-Json
```

关注字段：`temp_ok`、`temp_c`、`temp_source`、`temp_err_code`、`temp_err_reason`。

| errCode | 含义 |
|---|---|
| 1 | `PawnIOLib.dll` 加载失败（PawnIO 未安装或路径变更） |
| 2 | PawnIO 导出符号缺失 |
| 3 | `pawnio_open` 失败（驱动未起或权限不足） |
| 4 | `IntelMSR.bin` 缺失 |
| 5 | blob 为空或损坏 |
| 6 | `pawnio_load` 返回负 rc |
| 7 | 热状态 MSR 读取失败 |

传感器启动诊断写在 `diag\reader.log`：前两行为 `=== NotchMonSens start ===` 与 `PawnIO open + blob loaded; Tjmax=100 …`。

## 6. 卸载

### 6.1 `Uninstall.exe`（薄安装包自带）

`Uninstall.exe /uninstall`（等价于 `setup.exe /uninstall`）执行流程：

1. 删除四条计划任务：`NotchMonUI`、`NotchMonSens`、`NotchMonOptimize`、`NotchMonPurge`；
2. `taskkill` 结束 `NotchMon.exe`、`NotchMonSens.exe`；
3. 删除桌面与开始菜单快捷方式；
4. 删除 HKLM 下的卸载注册表项；
5. 复制一份自身到 `%TEMP%`，由辅助进程等主进程退出后清空安装目录并自删，不留残壳。

第 1 步与第 2 步需要与安装相同（管理员）权限：非提权会话里跑 `Uninstall.exe /uninstall /quiet` 时 `schtasks /delete` 会 `Access denied`（任务保留，`NotchMonUI` 仍指向已删目录）、提权运行的 `NotchMon.exe` 不会被 `taskkill` 结束（2026-12-21 真实安装包演练实测）；此时需要管理员执行卸载，或从演练前备份的 XML 重建任务（见 `preserved\opt-gate-20261222\out\inst-real\`）。

### 6.2 `uninstall.ps1`（脚本卸载）

脚本位于安装目录，用法：

```powershell
powershell -NoProfile -ExecutionPolicy Bypass -File uninstall.ps1           # 基线
powershell -NoProfile -ExecutionPolicy Bypass -File uninstall.ps1 -Purge    # 连产物一起删
powershell -NoProfile -ExecutionPolicy Bypass -File uninstall.ps1 -DryRun  # 只打印，不动手
```

基线行为：

- 删除自启项 `HKCU\Software\Microsoft\Windows\CurrentVersion\Run\NotchMon`；
- 删除计划任务 `NotchMonSens`、`NotchMonPurge`、`NotchMonOptimize`；
- 结束 `NotchMon`、`NotchMonSens` 进程；
- 全部文件与日志保留。

`-Purge` 在基线之上再删：`optimize.log`、`optimize.log.1`、`idlescan.log`、`idlescan.log.1`、`.optstate.json`、`diag\` 目录，以及 `NotchMon.exe`、`NotchMonSens.exe`。

刻意不动的内容：`src\`（源码与旧版备份）、`Optimize.ps1`、`setup-optimize-task.ps1`、桌面「一键优化.bat」。需要彻底删干净，卸载完成后手动删除整个安装目录即可。

## 7. 回滚

### 7.1 备份目录

安装目录下 `diag\rollback-*` 为各轮变更前的文件备份。实测生产目录（只读列出）共 5 个：

| 备份目录 | 内含文件 |
|---|---|
| `rollback-5.10.22-before-5.10.23-20261217` | `NotchMon.exe`、`NotchMon.ini`、`NotchMonSens.exe` |
| `rollback-5.10.23-before-opt-20261217` | `nm.exe`、`NotchMon.exe`、`NotchMon.ini`、`NotchMonSens.exe` |
| `rollback-opt-round1-20261217` | `nm.exe`、`NotchMon.exe`、`NotchMon.ini`、`NotchMonGuard.exe`、`NotchMonSens.exe` |
| `rollback-opt-round2-20261217` | `nm.exe`、`NotchMon.exe`、`NotchMon.ini`、`NotchMonGuard.exe`、`NotchMonSens.exe` |
| `rollback-opt-round3-20261217` | `nm.exe`、`NotchMon.exe`、`NotchMon.ini`、`NotchMonGuard.exe`、`NotchMonSens.exe` |

### 7.2 恢复步骤

1. 先停掉界面与传感器进程（`stop.bat`，或 `taskkill /f /im NotchMon.exe`、`taskkill /f /im NotchMonSens.exe`）；
2. 从选定的 `rollback-*` 目录把 `NotchMon.exe`、`NotchMonSens.exe`、`NotchMonGuard.exe`、`nm.exe`、`NotchMon.ini` 复制回安装目录，覆盖现有文件；
3. 重新拉起界面，核对状态。

更早的基线（2026-12-10 改造前的卡片版、单行版）由源码树 `src\backup\restore.ps1` 管理：

```powershell
powershell -File src\backup\restore.ps1 -Check     # 只核对，不动手
powershell -File src\backup\restore.ps1 -To old    # 回卡片版
powershell -File src\backup\restore.ps1 -To new    # 回单行版
```

### 7.3 回滚后验证

- `nm.exe status --json` 返回 `ok: true`；
- `diag\reader.log` 前两行为 `=== NotchMonSens start ===` 与 `PawnIO open + blob loaded; Tjmax=100 …`；
- 温度字段 `temp_ok` 为 `true`，`temp_c` 有合理读数。

## 8. 安装后核对清单

- [ ] 四条计划任务均存在：`schtasks /query /tn NotchMonUI`、`NotchMonSens`、`NotchMonOptimize`、`NotchMonPurge`；
- [ ] `nm status` 显示界面运行、快照新鲜；
- [ ] 托盘图标与顶部状态条可见；
- [ ] 温度有读数，`temp_err_code` 为 0；
- [ ] 桌面与开始菜单快捷方式指向正确目录。
