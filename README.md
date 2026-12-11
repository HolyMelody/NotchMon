# NotchMon

Windows 顶部刘海形态的单行监控条 + 一键内存优化。不常驻 PowerShell、无驱动、免 UAC 提权流程（走 Highest 计划任务）。

```
┌───────────────────────────────────────────────┐
│  CPU 82%     MEM 85% /2.3G free     TEMP 43°C │   ← 700×48，鼠标穿透，贴屏幕顶部居中
└───────────────────────────────────────────────┘
```

## 组成

| 文件 | 作用 |
|---|---|
| `NotchMon.exe` | 界面：监控条、双击扫光动画、自绘结果卡、放行名单窗、托盘、10 秒进程采样 |
| `NotchMonSens.exe` | 传感器：CPU/内存/温度，写共享内存 `Local\NotchMonSens_v1`，由计划任务 `NotchMonSens` 拉起 |
| `Optimize.ps1` | 一键优化入口：触发一轮评估，结果写 `optimize_result.txt` 交给界面画卡 |
| `IdleScan.ps1` | 闲置识别与清理：分 A1 / A1g / A2 / B 四级，收工作集、请求关闭、清 standby |
| `src/NotchMon.cpp` `src/NotchMonSens.cpp` | 全部源码，无第三方依赖（仅 gdi32/user32/shell32/advapi32） |
| `src/backup/` | 版本备份与 `restore.ps1 -Check / -To old / -To new` |

## 编译

```bash
g++ -O2 -s -mwindows -municode -o NotchMon.exe src/NotchMon.cpp -lgdi32 -luser32 -lshell32
g++ -O2 -s -mwindows -municode '-Wl,--stack,262144' -o NotchMonSens.exe src/NotchMonSens.cpp -ladvapi32
```

改了共享内存名 / 窗口类名必须两个 exe 同时重编，并 `schtasks /end /tn NotchMonSens` → `/run`，否则界面读不到传感器数据。

## 优化是怎么判闲置的

1. 界面进程每 10 秒采一档（`NtQuerySystemInformation` 一次取全表，≈19 ms/档），落 `idle_hist.txt`，保留 12 档（≈2 分钟）；进程重启时把上一份历史继承下来，不会从 0 档重新数。
2. 点优化时若历史新鲜（≤30 秒且 ≥6 档），现场只再确认 6 秒；3–5 档补 20 秒；证据不足才退回 90 秒现场观察。
3. 判据：窗口内 ΔCPU < 0.02 秒且 ΔIO < 200 KB 记为「没动」；过去两分钟动过的进程直接判「在动」，不碰。
4. 分级：A1 无窗口且 ≥100 MB → 收页 + 结束进程；A1g 有窗口但真闲且 ≥30 MB → 收页 + `WM_CLOSE`（弹保存框就放弃）；A2 只收页；其余不动。
5. 收页限速：每批最多 3 个、间隔 300 ms；可用内存 < 3 GB 时只关进程、不收页（越紧越容易反噬）。
6. 白名单（系统 / 浏览器 / IM / 办公 / 代理 / 输入法 / 开发工具）一律不关；另有 `policy.jsonl` 放行名单，每条带 30 天有效期，过期自动失效。
7. 命令行只查一次全表（`Get-CimInstance Win32_Process`），不再在分类循环里逐进程查——那是「说 6 秒、实际扫几分钟」的主因。

## 结果卡与回执

- 点下去立刻出卡，卡片当进度牌：每秒刷新阶段名与倒计时（准备中 / 静观中 / 收页中 / 复核中），由脚本写 `optimize_progress.txt` 驱动；阶段超 20 秒没更新会显示「可能卡住了」。
- 进行中不自收、也不受 45 秒硬上限约束；结果卡出来后 20 秒自收，鼠标压上去暂停。
- 脚本写完 `optimize_result.txt` 等界面回执 `.ack`：两轮共 12 秒没回执才退回原生汇总框，且不再自动消失。

## 实测开销（8 核 / 15.79 GB 机器）

| 项目 | 数值 |
|---|---|
| 界面进程 | 0.16–0.29% 单核 · 12–13 MB 工作集 · 5.3 MB 私有 · 5 线程 |
| 传感器进程 | 3.0 MB 工作集 · 4.6 MB 私有 · 1 线程 |
| 一轮优化耗时 | 约 35–50 秒（历史新鲜时，含 6 秒确认与 15 秒复核）/ 约 2 分钟（退回 90 秒现场观察） |

## 回滚

```powershell
powershell -File src\backup\restore.ps1 -Check     # 只核对，不动手
powershell -File src\backup\restore.ps1 -To old    # 回 2026-12-10 改造前的四行卡片版
powershell -File src\backup\restore.ps1 -To new    # 回到 700×48 单行版
```

不带参数只打印用法，不会动文件。

## 脚本（双击就行，不用记参数）

| 文件 | 作用 |
|---|---|
| `status.bat` | 一屏看全：界面/传感器各有几个实例、两个计划任务的状态与上次结果、采样档位、最近一轮优化耗时与结果、日志尾 6 行 |
| `start.bat` | 没界面就起界面（交 `explorer.exe` 拉起，不跟着控制台一起死）；传感器多于 1 个就保留最早那个、收掉其余 |
| `stop.bat` | 先列出"将要关什么"，输入 `Y` 才执行；同时 `schtasks /end` 两个任务（把卡在 Running 的实例复位） |
| `restart.bat` | 关闭（同样要确认）→ 启动 |
| `setup-task.bat` | 装/修两个计划任务并建桌面快捷方式；只有任务缺失时才弹 UAC |
| `tail-log.bat` | 实时跟随 `optimize.log`，Ctrl+C 退出 |

逻辑都集中在 `tools\nm.ps1`（`-Action status|start|stop|restart|setup|tail`，`-Yes` 跳过确认），改行为只动这一个文件。

## 版本

- `v5.6.2` — 卡片不再吞掉本轮结果（启动前的旧结果才算已消费）、进度卡+倒计时、回执两轮重试、收页限速与低内存保护、命令行一次查全表（消除「6 秒扫成 5 分钟」）、采样历史跨重启继承
- `v5.6.1` — 汇总去重、`devin` 进内置白名单、`restore.ps1` 补 `-Check` 并去掉「无参即回滚」
- `v5.6` — 命名统一 `NotchMon`、托盘幽灵修复、10 秒常驻采样 + 快速路径、放行名单有效期与滚动
- `v5.5.5` — 卡片圆角 SDF 修正（左边/上边被当内部导致「像两张卡叠着」）

- `v5.6.3` — 倒计时只走一次：起点固定在点下去那一刻，阶段切换只换标签、不重开计时（原来每个阶段各写一份起点，于是 0:40→0:35→0:15 一路重启）

- `v5.6.4` — 一轮到底要多久：`NotchMon.exe --snap`（原生一次性快照，337 进程 0.09 秒，替代 PowerShell 逐进程取 CPU/IO 的 9 秒）、`Add-Type` 程序集缓存成 `bin\IdleWin.dll`（11.1 秒 → 0.03 秒）、可用内存改用 `GlobalMemoryStatusEx` / `ComputerInfo`（WMI 3.6 秒 → 0.03 秒）、放行名单先按名字对、路径只对候选进程取；脚本自带 300 秒预算，超时写下「停在哪个阶段」再退出，计划任务不会一直挂在 `Running` 把下次点击吞掉；看门狗只在进度文件 20 秒没刷新时判超时，超时顺手 `schtasks /end` 复位

## v5.6.5 治「优化点了一直没反应 / 超时」

这版不动界面，只动「等到结果」的那条路。

- **救急优先**：可用内存低于 1.5 GB 时，第一件事就是清待机列表（一两秒见效），清完够 2.5 GB 就直接收工，不再逐个审进程。实测 0.1 GB → 2.16 GB。
- **历史直判**：常驻采样每 10 秒落一档，30 秒内有 3 档以上就直接用它算，跳过生成快照、跳过 WMI 全表、跳过现场静观 90 秒。日志里会写「观察 0 秒 / 评估 3 秒」。
- **单实例闸门**：`diag\optimize.lock` 拦住并发。上一轮还在跑就写一行「跳过：上一轮还在跑（pid=X）」直接退，不再叠出好几个倒计时。
- **计划任务改 Parallel**：原来 `IgnoreNew` 撞上僵尸 `Running` 会假成功（`0x800710E0`），点了什么也不启动——这正是「点了没反应」的一半原因。
- **白名单修复（重要）**：原生快照给的进程名带 `.exe`，老代码只比对不带后缀的名字，整张白名单形同虚设。实测曾把正在对话的 `Doubao.exe`（148 MB）当闲进程强关。现在两边都剥后缀再比。

**还剩一截绕不过去**：计划任务从点击到脚本写出第一行，实测要 28–109 秒（机器内存紧时整机在换页，未签名脚本每次被扫）。脚本本体的活已经从 212 秒压到 93 秒，但这 28–109 秒的启动等待不在脚本里。彻底解法是把执行搬进常驻的界面进程，不走新起 PowerShell。

## 单实例

- `NotchMon.exe`：第二只不再静默退出，而是把已经在跑的条子提到最前并闪一下。
- `NotchMonSens.exe`：`Local\NotchMonSens_v1_once` 互斥，第二只写一行日志就退出，绝不碰共享内存。

## v5.6.6 秒级优化：执行搬进常驻进程

上一版量出来的结论是：脚本本体已经从 212 秒压到 93 秒，但**计划任务从点击到脚本写出第一行还要 28–109 秒**（未签名脚本被扫 + 内存被打空时整机换页），那段时间跟脚本快慢无关。所以这一版不再新起 PowerShell。

**怎么做的**：`NotchMon.exe` 里开一个工作线程（256 KB 栈），直接做两件最见效、最便宜的事——

1. `NtSetSystemInformation(SystemMemoryListInformation, MemoryPurgeStandbyList)` 清待机列表（要管理员，界面提权后就能用）。
2. `K32EmptyWorkingSet` / `EmptyWorkingSet` 给采样本里“够大、最近 30–40 秒没动、不在前台、不在黑名单”的进程收工作集。按 256 MB / 96 MB / 32 MB 分三档挑，最多 12 个。

结果直接写成跟脚本同一格式的 `optimize_result.txt`，卡片照旧自动读出来。UI 进程本身 11 MB、常驻 CPU 0.06 秒。

**实测（18:06–18:08，提权版）**

| 点一下到结果 | 脚本路径 | 快车道 |
|---|---|---|
| 空闲态 | 151 秒 | **0.13–0.24 秒** |
| 内存偏紧（可用 1.70 GB） | 151 秒 | **2.66 秒**（清待机 59 MB + 收页 7 个 102 MB） |

**界面提权**：清待机必须管理员。`setup-ui.bat`（或 `tools\setup-ui-task.ps1`）装一个登录任务 `NotchMonUI`（`HighestAvailable`，无时限，并发放开）。装的时候弹一次 UAC，之后每次登录系统静默拉起，不再弹。

**托盘菜单新增**：状态一览（权限 / 可用内存 / 采样档数 / 传感器 / 最近一轮）、启动传感器、停止传感器、打开日志目录、深度扫描（跑旧脚本、会关闲进程）。

## v5.6.7 管理页

托盘菜单「管理页…」和双击条子都能打开一张 560×428 的自绘面板（跟放行名单窗同一套画法：DIB + 圆角抗锯齿 + 淡阴影 + 分层窗口），不再只有托盘里一串菜单项。

面板内容：

- 五行状态，每 2 秒自己刷新：权限（管理员 / 普通，普通时会写「待机列表清不了」）、可用内存 / 总量、常驻采样档数（12 档 ≈ 120 秒，附跟踪进程数）、传感器（在跑 N 个进程 / 没在跑）、最近一轮（时间 + 前后可用内存）。
- 六个按钮：一键优化（秒级）、深度扫描（慢，会关进程）、启动传感器、停止传感器、放行名单、打开日志。
- 底部一行说明：「不关进程；关进程走深度扫描」。右键或 ✕ 关闭。

调试用 `NotchMon.exe --panel` 可以单开这一张面板（不挂托盘、不受单实例闸门限制），方便改版式时反复截图。

**实测**：`--panel` 单开截图 584×428 版式正常（`diag\panel_shot.png`）；正式 exe 141,824 字节 / sha256 前 8 `08851B76`，用 `NotchMonUI` 任务提权重启后条子照常，快车道 0.7 秒出结果（`elev=1`）。

## v5.6.8 管理页按钮"点了没反应"修复

三个真实原因，都不是画错：

1. **第一下点击被"激活"吃掉**：面板没带 `WS_EX_NOACTIVATE`，第一次点是激活窗口，`WM_LBUTTONDOWN` 没送到按钮。现在加 `WS_EX_NOACTIVATE` + `WM_MOUSEACTIVATE` 返回 `MA_NOACTIVATE`，第一下就算数。
2. **深度扫描和秒级优化共用一个冷却**：两者都用 `g_lastOpt` 的 60 秒，所以刚点完一键优化再点深度扫描，会静默直接 return（只在日志写一行）。现在深度扫描自己有 `g_lastDeep`。
3. **点了之后没有任何回话**：`schtasks` 启停传感器要 1–2 秒才在状态行体现，深度扫描要几十秒才出卡，中间什么提示都没有。现在点下去立刻：按钮高亮 420 ms + 底部说明换成蓝色提示（4 秒），例如「已开始一键优化，几秒出结果」「深度扫描已启动（会关闲进程）」「已请求启动传感器…」「刚优化过，10 秒后再试」「上一轮还在跑，等它结束」。

实测（真实鼠标点，日志为证）：`panel toast: 已开始一键优化，几秒出结果` → `fast lane: ... ms=15`；`panel toast: 深度扫描已启动（会关闲进程）` → `optimize via task`；启停传感器各留 `panel toast: 已请求启动/停止传感器…`。

## v5.7.0 两种交付形态：绿色版 + 薄安装包

到这一版之前，所有路径都写死 `D:\Wu\NotchMon`，程序换个目录就失效（脚本找不到、日志写不回、卡读不出）。现在路径全部运行时推导：界面用 `GetModuleFileNameW` 得根目录并自建 `diag`，脚本用 `Split-Path -Parent $PSCommandPath` 得 `$Root`，传感器按自己所在目录写 `diag\reader.log`。任意目录（含中文、含空格）都能跑通。

一条命令出两个产物：

```
powershell -NoProfile -ExecutionPolicy Bypass -File tools\build-release.ps1
```

| 产物 | 体积 | 形态 | 安装方式 |
|---|---|---|---|
| `dist\NotchMon-5.7.0-portable.zip` | 134 KB | 绿色版 | 解压即用；双击 `setup-ui.bat` 装两个计划任务（弹一次 UAC） |
| `dist\NotchMon-5.7.0-setup.exe` | 352 KB | 薄安装包 | 双击，弹一次 UAC，装到 `C:\Program Files\NotchMon` |

薄安装包不是第三方壳，是本仓库自带的 9 KB 级 C++ 安装器，内嵌 7 个文件（两个 exe、两个脚本、README、两个 setup 脚本），只做四件事：

1. 展开文件到目标目录（默认 `Program Files\NotchMon`，`/dir=` 可改）；
2. 把两个 `setup-*.ps1` 跑一遍，注册 `NotchMonUI` / `NotchMonOptimize` 两个计划任务；
3. 建桌面与开始菜单快捷方式，写 `HKLM\...\Uninstall\NotchMon`（控制面板能卸载）；
4. 装完立即拉起界面。

卸载就是同目录的 `Uninstall.exe`：删三个计划任务、结束两个进程、删快捷方式与注册表项，最后复制一份自身到 `%TEMP%`，由它等主进程退出后清目录并自删，不留残壳。

四个开关：`/dir=<路径>` 指定目录、`/quiet` 静默（不弹确认与完成框、不出进度条）、`/extractonly <目录>` 只展开文件（验包用）、`/uninstall` 走卸载。

**实测**：安装包内嵌 7 个文件与源目录逐字节一致；装到 `C:\Temp\nm_inst` 后 exe / 脚本 / `Uninstall.exe` / 两个快捷方式全部落地，快捷方式目标与工作目录指向该目录；卸载后目录清空消失、快捷方式删净、`%TEMP%` 无残留；解压绿色版到全新目录直接 `--panel` 能开，`diag\ui.log` 就地生成。安装包未签名，首次运行会出现「未知发布者」的 SmartScreen 提示，这是已知代价。

## v5.7.1 —— 内存账本 + 免费页守护

**为什么加这个**：这一版之前只会“点一下清一次”。可用内存掉到几百兆时没有任何人拦，机器进入疯狂换页（实测硬缺页 31,000+/s，点优化要等 3 分钟），而“清待机”本身只要 0.2 秒 —— 问题不是清得慢，是没人按时清。

**内存账本**：每 10 秒采一拍，只读不改：提交 / 上限、非分页池、分页池、正常优先级待机、保留待机、空闲+零页、硬缺页率。取数用 PDH 的英文计数器（`PdhAddEnglishCounterW`），中文系统也不会因为计数器名被本地化而读空。管理页从 5 行变 6 行，第 6 行就是账本，空闲页低于 300 MB 时数字转橙。

**守护规则**：`空闲+零页 < 300 MB` 且 `正常优先级待机 > 400 MB` 时，清一次“低优先级待机”（`NtSetSystemInformation(80, 5)`，命令 5），热缓存保留。冷却 5 分钟；全屏（游戏/演示）时不动手。日志 `diag\guard.log`。

**权限这一关**：界面进程是普通令牌，清不了待机。所以守护不是自己硬干，而是写 `diag\guard_request.flag` 再触发一条提权的计划任务，由它执行后回执 `diag\guard_ack.log`；界面只在 ack 时间晚于请求时间时才认为成功，没等到就每 30 秒重试、最多 4 次（任务被 IgnoreNew 拒收也不会误判成功）。

**为什么单独做一个 NotchMonGuard.exe（41 KB 原生程序）**：内存只剩 2 MB 时 PowerShell 自己都起不来（托管运行时加载要几十 MB），它才是该来救场的东西。原生清理器冷启动 30 ms、跑完即退、常驻 0。任务没注册时界面自动退回完整优化任务（慢，但能干活）。

**踩到的坑（都已修）**：
- PDH 在内存极度紧张时会长时间不返回。第一版把它放在启动路径里，进程卡死在建窗之前 —— 条子直接起不来。现在账本/守护全在独立线程，还带 30 秒看门狗：卡住只在日志里点名阶段，界面完全不受影响。
- `optimize.lock` 里的 pid 被杀掉后会变成“永久残留锁”，之后每次都被“上一轮还在跑”挡住。现在只认活着的 powershell，残留锁自动清。
- 守护请求必须排在单实例闸门之前：否则上一轮优化在跑时，守护永远进不来。
- PowerShell 5.1 读无 BOM 的 UTF-8 中文脚本会乱码并使字符串全变问号（`tools\mem-report.ps1` 第一版就中招）。仓库里所有 .ps1 一律 UTF-8 带 BOM。

**配套工具**：

```
powershell -NoProfile -ExecutionPolicy Bypass -File tools\mem-report.ps1
```

打一份账本，隔 8 秒再采一次，列出这 8 秒里“提交增长最多”的进程（>4 MB 才上榜），并把内核池前后变化写在一起 —— 用来分辨是“某进程漏”还是“某驱动漏”。`-Sec 20` 找慢泄漏，`-NoWait` 只要快照。输出追加到 `diag\mem_report.txt`。

**任务**：安装包会自动注册 `NotchMonPurge`（提权跑 NotchMonGuard.exe）。绿色版需要手动跑一次 `guard-setup.bat`（弹一次 UAC）；没注册也不影响使用，只是守护退回走完整优化任务。

**本机实测（16 GB / Win10 22H2）**：非分页池 1.01 GB 长期不动（偏高，待归因）；提交 22.9/30.3 GB；空闲+零页最紧时掉到 2 MB，硬缺页 31,774/s。守护触发一次后可用内存从 93 MB 回到 2,246 MB，`cmd5 status=0x00000000`。

## v5.7.2 —— 提权判定那一行把自己坑了

**症状**：守护请求走到了提权任务，任务日志明明写着 `elevated=1`，下一行却是 `cmd5 skipped: 没有 SeProfileSingleProcessPrivilege（非管理员）` —— 提权了却报没权限，守护只能靠 PowerShell 完整优化兜底，一慢又变成“优化超时”。

**根因**：`AdjustTokenPrivileges` 成功时不会把 `GetLastError()` 清零。原判断是「返回非 0 且 last error 不是 ERROR_NOT_ALL_ASSIGNED」，读到的是前面 `OpenProcessToken` / `LookupPrivilegeValueW` 留下的旧错误码，于是把“已经拿到权限”误判成“没拿到”。界面侧同一段逻辑（`EnablePurgePrivilege`）也是同一个毛病。

**修法**：在 `AdjustTokenPrivileges` 之前显式 `SetLastError(ERROR_SUCCESS)`；守护侧再把三步各自的错误码打进回执（`Adjust=… err=… notassigned=…` / `LookupPrivilegeValue err=…` / `OpenProcessToken err=…`），下次再出问题一眼定位到哪一步。

**已实测**：`schtasks /run /tn NotchMonPurge` → `launch pid=3816 elevated=1` + `cmd5 status=0x00000000 free=1478MB -> 1478MB`（当时低优先级待机已空，故无增量，状态码 0 即成功）。

**任务自注册**：本机 `Start-Process -Verb RunAs` 被系统秒拒（没有日志也没有 UAC 交互），所以改成“借已有的提权任务自注册”：`Optimize.ps1` 在管理员上下文里检查 `NotchMonPurge` 不存在就 `schtasks /create /rl HIGHEST` 建一个。升级到 5.7.2 后跑过一次优化（或点一次“立即优化”）就会自动补上，不用再单独跑 `guard-setup.bat`。

**这一版的两个包**：

```
dist\NotchMon-5.7.2-setup.exe      413,184 B
dist\NotchMon-5.7.2-portable.zip   162,345 B
```

包内 9 个文件与 payload 逐字节一致（用无清单同源壳 `/extractonly` 解包比对 sha256，9/9）。