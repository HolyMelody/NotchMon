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
| `src/NotchMon.cpp` `src/NotchMonSens.cpp` | 主程序与传感器；主程序另带 `src/nm_panel.cpp`（三页面板）与 `src/nm_exp.cpp`（策略库/采样/对比/导出），无第三方依赖（gdi32/user32/shell32/advapi32/pdh/ole32/oleaut32/psapi/msimg32/comdlg32） |
| `src/backup/` | 版本备份与 `restore.ps1 -Check / -To old / -To new` |
| `docs/archive/ui-proto/` | 外包 UI 原型（源码 + 验收截图），只作证据，不参与构建 |

## 编译

```bash
g++ -O2 -s -mwindows -municode -finput-charset=UTF-8 -o NotchMon.exe src/NotchMon.cpp src/nm_panel.cpp src/nm_exp.cpp -lgdi32 -luser32 -lshell32 -lpdh -lole32 -loleaut32 -lpsapi -lmsimg32 -lcomdlg32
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
| 界面进程（任务栏形态，v5.7.6） | 0.01–0.2% 单核 · 16.2–16.9 MB 工作集 · 9.2 MB 私有 · 3–4 线程 |
| 传感器进程 | 3.0 MB 工作集 · 4.6 MB 私有 · 1 线程 |
| 一轮优化耗时 | 秒级快车道约 1.3 秒（`fast lane: … ms=1297`）/ 深度扫描约 35–50 秒 |

## 回滚

```powershell
powershell -File src\backup\restore.ps1 -Check     # 只核对，不动手
powershell -File src\backup\restore.ps1 -To old    # 回 2026-12-10 改造前的四行卡片版
powershell -File src\backup\restore.ps1 -To new    # 回到 700×48 单行版
```

不带参数只打印用法，不会动文件。

## 温度取数路线账本

温度这块走过四条路，只留了一条主路、一条可选增强。判定和代价写在这里，避免下次重走：

| 路线 | 状态 | 取数机制 | 粒度 | 代价 | 备注 |
|---|---|---|---|---|---|
| `PawnIO + IntelMSR` | **已走通（主路）** | `NotchMonSens.exe` 读 `0x1A2` Tjmax、`0x19C` 每核 DTS，`温度 = Tjmax − 读数` | 1℃（封装） | 零新增进程、零新增驱动，随传感器进程一起起 | 条上温度默认就是它；管理页第 7 行有封装值 |
| HWiNFO 共享内存 | **可选增强（默认关闭）** | 只读映射 `Global\HWiNFO_SENS_SM2`，校验签名后按显式偏移取表头与读数 | 0.5℃（封装）+ 每核 | 需 HWiNFO 常驻约 30 MB 并手勾 `Shared Memory Support`；不勾时每 15 s 一次失败调用、零内存 | **不是依赖**：不勾也能正常显示封装温度，勾了才有每核与 0.5℃ |
| `LibreHardwareMonitor + WMI` | 未采用 | 第三方驱动 + WMI 查询 | 0.5℃ + 每核 | 多带一个驱动与一个常驻进程，Win10 上 WMI 查询还有百毫秒级抖动 | 只有「要分发给别人、又不能预装 HWiNFO」时才划算 |
| 自写 KMDF 驱动读 MSR | 已否决 | 内核态读 `0x19C`/`0x1A2` | 0.5℃ + 每核 | 签名/testsigning、蓝屏、杀软误报、HVCI 冲突、卸载残留 | 换来的精度提升不值这些风险 |

判定一句话：**封装温度不需要任何第三方软件；要每核温度才需要 HWiNFO，且那一步由使用者自己勾。**

路线变更的完整背景、验证入口与回滚，见 `ENGINEERING.md` 第 4 节。

## 走过的坑（不可行路径与替代）

| 尝试 | 现象 | 根因 | 替代 |
|---|---|---|---|
| `SetParent`/`WS_CHILD` 把条窗挂进 `Shell_TrayWnd` | 日志报成功、`IsWindowVisible=True`，截屏整块空白或位置左移 | 跨进程父子窗口的 DPI 虚拟化，坐标与绘制换算两次 | 独立 popup 贴窗（`bar=overlay`） |
| `SendMessage/PostMessage` 触发条窗点击 | 多数不生效、偶发生效 | 目标进程是提权态，非提权脚本的消息被 UIPI 拦掉 | 进程内钩子做测试；真实验收交给真人点 |
| `mouse_event` 合成点击条左侧 | 药丸区偶发生效，文字区多次无响应 | 合成输入落点不稳定，该点曾被 `Ghost` 类窗口覆盖 | 同上，不靠合成输入验收 |
| 把 `NotchMon.ini` 打进安装包资源 | `windres` 报 `can't open file`；复制“成功但不落地” | 疑防病毒/文件系统拦截，未确证 | 安装包用内置默认值，ini 只随绿色版 |
| `GetPrivateProfileIntW` 读 `mode=taskbar` | 返回 0，显示位置错成刘海条 | 该函数只认十进制数字 | 一律字符串读 + 自己比较 |
| `schtasks /create /rl HIGHEST`（普通会话） | `Access denied` | 建 Highest 任务本身要管理员 | 提权安装器/`setup-*.bat` 建任务，只做一次 |
| `$pid` 当变量名 | `Cannot overwrite variable PID` | `$pid` 是只读自动变量 | 换名 `$ppid` |
| 无 BOM 的 UTF-8 `.ps1` | PS 5.1 报 `Missing closing ')'` | 5.1 按 ANSI 读无 BOM 文件 | 存成 UTF-8 **带 BOM** |

每条坑的现象、根因、替代方案与验证入口都在 `ENGINEERING.md` 第 5 节；新坑必须追加到那里，而不是只写进提交信息。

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
## v5.7.3 —— 守护改成"真能救"的那一刀

**先承认一个实测结论：命令 5（只清低优先级待机）几乎不管用。** 同一时刻清完，正常优先级待机 1,517 M 原封不动、空闲页还从 2,651 M 掉到 2,488 M。真正把空闲页从 2 M 顶上去的只有命令 4（清全部待机）：实测 2,245 M 待机 → 空闲 2,271 M 涨到 4,572 M、待机只剩 33 M。

所以守护动作从"先温和后救急"直接改成**命令 4**，只在空闲页 ≤ 300 M 时动手；门控也从"正常待机 ≥ 400 M"改成"待机总量 ≥ 250 M"——因为加压实测里空闲页掉到 2 M 时，正常待机只有 159–355 M，用 400 M 那一道门会把最该救的时刻挡在外面。

**新发现的坑：命令 4 会同步阻塞。** 磁盘被压满、待机列表上 G 时，`NtSetSystemInformation(80, 4)` 实测卡了 85 秒（22:38:09 起、22:39:34 才回）。计划任务里挂这么久，界面就以为失败、反复催任务，表现正是"倒计时一个接一个、一个比一个长"。

修法两层：
- `NotchMonGuard.exe` 把清理放到独立线程，最多等 45 秒；超时就写一条 `cmd4 timeout` 回执并退出，不把计划任务挂死。
- 界面读 `guard_ack.log` 的**最后一行**判断成败：只认 `status=0x00000000`；看到 `skipped` / `failed` / `timeout` 都算失败，不再"文件被改过就当清成功"（旧版就是这么误报的）。`timeout` 另外静默 10 分钟，避免一轮接一轮催。

**顺带修掉的**：请求文件现在写 `cmd=N`，原生清理器和 `Optimize.ps1` 的快速通道都按这个值执行；`Optimize.ps1` 也认 `cmd=4`（原来固定走命令 5）。

**压力实测（分配 2.4 GB 并逐页触碰，再把 1.5 GB 待机清掉）**：

```
22:37:07 守护 | 请求 NotchMonPurge 清全部待机（第 1 次，空闲 189 M，待机 1041 M）
22:38:09 launch pid=9680 elevated=1
22:39:34 cmd4 status=0x00000000  free=4132MB -> 4651MB
```

**这一版指纹与包**：

```
NotchMon.exe        152,064 B  52B8410F...E0B0B4
NotchMonGuard.exe    44,032 B  1412CECF...BD86AA
Optimize.ps1         46,988 B  CDCD8282...03D3B3D
NotchMon-5.7.3-setup.exe     417,792 B  320B7811...2D2499
NotchMon-5.7.3-portable.zip  164,258 B  94B41E6B...9ABC44
```
## v5.7.4（2026-12-12）任务栏条 + 守护误触发收口

**显示位置三选一，一个 exe 通吃。** 托盘菜单 `显示位置` 分 `任务栏 / 顶部刘海条 / 都不显示`，写在 `NotchMon.ini` 的 `[ui] mode=`，默认 `taskbar`：开机直接是一条贴着任务栏的 `CPU 41% · 可用 4.2G`，右对齐通知区左侧 6 px，高度贴满任务栏，点击开管理页、右键出托盘菜单。

**真嵌任务栏（`SetParent` 进 `Shell_TrayWnd`）已试过并放弃。** 两条路都试了：事后 `SetParent`、创建时就以任务栏为父窗口（`WS_CHILD`）。两者都能“挂上”（`taskbar: embedded into Shell_TrayWnd`），但在这台 Win10 19045 / 2240×1400 / 150% 上，要么整块不渲染（截屏全空白），要么位置差一截——跨进程 DPI 虚拟化把坐标算歪了。`bar=embed` 保留在 ini 里但只记一行日志、按贴窗运行；`bar=overlay`（默认）是唯一验证可用的形态。

**贴窗的几个坑都收了口：**
- 任务栏在屏幕顶/左/右、自动隐藏、被图标挤到左边，都能正确落位（按 `rcBar` 的长宽比判朝向，取 `TrayNotifyWnd` 左边缘）。
- 全屏程序（游戏、播放器、投屏）前台时自动让位隐藏；任务栏自动隐藏时一起藏。
- 每秒对一次位置，Explorer 重启走 `TaskbarCreated` 重挂，改缩放走 `WM_DPICHANGED` 重算字号。
- 配置读取从 `GetPrivateProfileIntW` 换成字符串读：`mode=taskbar` 这种非数字值原来会被读成 0（变成刘海条）。

**守护误触发修掉了。** 旧扳机是“空闲页 ≤300 M”，而 Windows 空闲页常年个位数——16 GB 机器健康状态下只有 2 MB，于是每 4 分钟空清一次（日志里 299 次动作）。新判据是 `可用 < 800 M 且硬缺页 > 2000/s 连续 3 拍`，再加 `待机 ≥ 250 M` 和 240 秒冷却，成功后计数清零。`guard.log` 会把当前阈值打一行，改 ini 就能调。

**这一版指纹与包**：

```
NotchMon.exe        160,768 B  036DDB75...83B8D4F07
NotchMonGuard.exe    44,032 B  1412CECF...BD86AA
Optimize.ps1         46,988 B  CDCD8282...03D3B3D
NotchMon-5.7.4-setup.exe     429,056 B  0944BE01...3483083
NotchMon-5.7.4-portable.zip  169,955 B  36A3691F...C93B3A7
```
## v5.7.5（2026-12-12）条上四段数字 + 温度 + 一键优化药丸

**条上改成四段：`CPU 95% · 内存 85% · 46℃ · 可用 3.4G`，右端多一个「优化」药丸。** 条宽仍按最小 150 DIP 起算，右对齐通知区左侧 6 px；药丸占最右 48 DIP，点它直接跑快车道一键优化，点左边照旧开管理页。

**温度其实早就有了，不靠 HWiNFO。** 机器上 `NotchMonSens.exe` 一直在读 `PawnIO + IntelMSR.bin`（Intel 签名的只读驱动）：`0x1A2` 取 Tjmax、`0x19C` 读每核 DTS，条上那个 42–46℃ 就是真实封装温度，1℃ 粒度，零新增驱动、零新增进程。

**同时挂了一条 HWiNFO64 共享内存的可选通道**（只读，不碰对方的配置）。对方不开 Shared Memory 时，每 15 秒试一次 `OpenFileMappingW("Global\HWiNFO_SENS_SM2")`，失败静默返回，一个字节都不多占；开了就接上，条上温度换成 HWiNFO 的 0.5℃ 值，管理页第 7 行能列每核。解析按显式偏移读头（sig/offS/szS/nS/offR/szR/nR），读数取每条末尾四个 double 的第一个（Value），不猜结构体对齐；传感器按名字挑含 `CPU` 且不含 GPU/SSD 的那一条，接受 `CPU Package` / `Package` / `CPU (Tctl/Tdie)`，核心取 `Core N`。

**管理页加了第 7 行「温度」**：`封装 46℃ · 核 44 43 45 46`，≥90℃ 标橙；没有温度时写「不可用（传感器未启动，HWiNFO 也无数据）」。面板高度随行数从 458 长到 488，实测 584×488、`封装 45℃`（HWiNFO 没开时只有封装、没有每核）。

**开销**：进程 WS 16.2–18.0 MB（绘制瞬时高、稳定后回落，比两段版最多 +1.2 MB）、私有 9.1 MB、3 线程、10 秒采样 CPU 0.01–0.02%。HWiNFO 没开时这条通道的常驻成本是每 15 秒一次失败的系统调用。

**这一版指纹与包**：

```
NotchMon.exe        164,352 B  81D9CCCF...6076C64F
NotchMonGuard.exe    44,032 B  1412CECF...BD86AA
NotchMonSens.exe     43,008 B  0E825F96...C54FAD024
Optimize.ps1         46,988 B  CDCD8282...03D3B3D
IdleScan.ps1         33,644 B  79FD2C2A...9173437
NotchMon-5.7.5-setup.exe     436,736 B  883D8A75...E749BCF
NotchMon-5.7.5-portable.zip  174,136 B  0DEBE869...F6560D
```





## v5.7.6（2026-12-12）修三处缺陷，温度通道第一次真正验证

**守护首拍不再拿垃圾值当硬缺页率。** `\Memory\Pages Input/sec` 是速率计数器，只有两次采样之间的差才有意义，`AddCounter` 后的第一拍报过 217473/s（换算下来 10 秒读 8.9 GB，物理不可能）。现在间隔不足 2 秒或首拍一律记「未知」，`guard.log` 里直接写 `硬缺页 未知（首拍）/s`，不进判据。这条如果留着，开机瞬间可用内存恰好紧张时会误判成「真卡」并直接清一遍。

**温度通道第一次拿到真实结构验证。** 新增 `tools\hwsm-selftest.cpp`：自己 `CreateFileMapping` 造一份 `Local\HWiNFO_SENS_SM2`，里面放 CPU 包温 45.5℃、四核 44/45/46/47，再故意混进 `CPU Total`、`Core Clock`（单位 MHz）和 GPU 传感器当干扰项。跑起来后日志确认：

```
hwinfo: 表 2 传感器/8 读数 元素 256/384 字节，封装偏移=928，核心 4 个
hwinfo: 共享内存接上，封装 45.5℃，4 个核心温度可用
```

条上显示 `46℃`（45.5 四舍五入），管理页第 7 行 `封装 46℃ · 核 44 45 46 47`。解析优先级也一起正了：先认 `CPU Package`，再认带 `Package`/`Tctl` 的，再认带 `CPU` 的，最后才拿第一条 °C 兜底——旧写法里 `!strstr(lb,"Package")` 会让任意一条带 °C 的读数都可能被当成封装。

**顺带修掉一个真 bug：HWiNFO 通道原来永远不会重连。** `HwEnsure()` 只在启动和面板重绘时调用，任务栏模式下没人开面板，所以「每 15 秒重试」从来没发生过——开机时 HWiNFO 没开，之后开了也接不上。现在并进每秒那一拍。

**没 ini 也能自愈。** 安装包不内嵌 ini（`windres` 读 payload 会失败，老坑），之前装完的用户手里没有配置文件、改不了阈值。改成程序启动时检查根目录，缺了就写一份默认值，已有则一个字都不碰。实测：删掉 ini 重启，7 个键全部按默认生成，界面照旧贴任务栏。

**空卡片不再弹。** 解析结果里没有任何标题时直接跳过显示（日志 `card show skipped: head empty`），不再给人看一张白板；同时 `card load` 会记下行数，下次再有异常能直接对上。

**这一版指纹与包**：

```
NotchMon.exe        164,864 B  D6AE3241...DDE056E918
NotchMonGuard.exe    44,032 B  1412CECF...BD86AA
NotchMonSens.exe     43,008 B  0E825F96...C54FAD024
Optimize.ps1         46,988 B  CDCD8282...03D3B3D
IdleScan.ps1         33,644 B  79FD2C2A...9173437
hwsm-selftest.exe    40,960 B  A7F02F63...4D2C7D7BB
NotchMon-5.7.6-setup.exe     440,832 B  9BFBAE96...B28602DF
NotchMon-5.7.6-portable.zip  176,116 B  659B688E...8977717
```



## v5.7.7（2026-12-12）状态取数口：`nm status` / `NotchMon.exe /status`

**动机。** 之前任何“看看这台机器现在怎么样”的问题，都只能临时拼命令：CPU 要两次采样间隔、内存要挑口径、温度只有程序自己知道。AI 每次现算一遍，慢，而且算出来的数和条上不是一个口径，对不上就不知道该信谁。

**做法。** 界面进程每秒把已经算好的那份数写进命名共享内存 `Local\NotchMon_Status_v1`；外部工具只读这份快照，亚毫秒返回，也不扰动界面。同一份结构定义与格式化函数放在 `src\nm_status.h`，被 `NotchMon.exe`（GUI 子系统，`/status` 分支）和 `nm.exe`（控制台子系统）共同编译，所以两个入口的输出逐字一致，口径不可能漂。

**两个入口，一个口径**：

```
nm status            一行人读：CPU / 内存 / 可用 / 温度 / 账本 / 守护 / 占用最高
nm status --json     机器读：全部字段，键名纯 ASCII
NotchMon.exe /status         同上（GUI 子系统，先 AttachConsole 再退回 CONOUT$）
NotchMon.exe /status --json
```

**读数从哪来**：

| 字段 | 来源 |
|---|---|
| `cpu_pct` / `cpu_ema_pct` | 快照（界面每秒两次 `GetSystemTimes` 区间）；界面没跑则 700ms 现采近似 |
| `mem_*` / `avail_mb` | 快照（`GlobalMemoryStatusEx`），与条上“可用”同源 |
| `temp_c` / `temp_source` | 优先 HWiNFO 封装（`hwinfo`），否则 Sens 的 MSR 主路（`sens`），都没有就是 `none` 且 `temp_ok=false` |
| `cores_c` | 只有 HWiNFO 接上才有（每核温度走它的读数表） |
| `ledger` / `guard` | 快照里带的账本与守护阈值，和 `guard.log` 同源 |
| `top` | 调用方自己扫（只按工作集排，含 pid），因为界面不算单进程 CPU |

**降级规则。** 界面没在跑 → `source` 变 `self`、`snapshot_age_ms=-1`、`ui_running=false`，CPU 是 700ms 区间近似；`ledger.ok=false`、`guard.on=false`（没有账本就不假装有守护）；温度读不到写 `none`，绝不填 0 冒充。界面在跑但快照超过 5 秒没刷新（卡死或刚退出）也按这套走。

**代价。** 界面进程工作集 16.2 → 17.8 MB（多为共享段的页），CPU 仍是 0.01–0.02% 单核；`nm status` 本身约 10 ms（界面在跑时）、约 750 ms（降级现采，含 700 ms 采样窗）。

**这一版指纹**：

```
NotchMon.exe   176,640 B  58DD8945...297B15CB
nm.exe          26,112 B  7E1EA49F...227434AE
nm_status.h       —        单一结构/格式化源（两个入口各自编译同一份）
包体积与 sha256 见 ENGINEERING 第 7 节 v5.7.7（README 在包内，写包自身的哈希会自指）
```

## v5.7.8（2026-12-12）两种形态同时出现：可见性收成一道闸门

**现象。** 显示位置选“任务栏”，任务栏条在右边，顶部刘海条也一起冒出来，两条各说各的温度。

**根因。** 刘海条该不该显示，散落在三个地方各判各的，谁都不看当前形态：

1. 全屏自动隐藏的恢复分支——前台全屏时藏起刘海条，退出全屏就无条件 `ShowWindow` 回来，不管现在是任务栏形态；
2. 显示/隐藏切换（热键与托盘菜单）——直接 `ShowWindow` + 重开定时器；
3. 第二实例“闪一下提示已在运行”——同样只找刘海条来闪。

所以任务栏形态下只要前台进出过一次无边框全屏（视频、F11、播放器），刘海条就被第 1 条重新拉出来；`ui.log` 里成对的 `auto hide: fullscreen` / `auto show: fullscreen exit` 就是它在反复复活。

**修法。** 加一个唯一闸门 `NoteApply()`：`g_showMode==0 && g_visible && !g_autoHidden` 才允许刘海条可见，否则一律隐藏。上面三处（连带启动、切形态）全部改走它；全屏判定本身也只在刘海形态下跑——任务栏条长在任务栏里，全屏时自己就看不见，不需要那套逻辑。同时把切换形态时的 `g_visible`/`g_autoHidden` 复位，第二实例在任务栏形态下改闪任务栏条。顺手统一温度口径：刘海条有 HWiNFO 封装值也用它（0.5℃），不再和任务栏条各显示一个数。

**验证（同一台机器，同一套探针）。** 用 `FindWindow("NotchMonBar")` + `IsWindowVisible` 读状态，再拿无边框铺满显示器、非“最大化”的窗口模拟全屏进出：

```
修复前（5.7.7，任务栏形态）   before note=VISIBLE   during note=VISIBLE   after note=VISIBLE
修复后（5.7.8，任务栏形态）   before note=hidden    during note=hidden    after note=hidden   （连续两轮）
修复后（5.7.8，刘海形态）     before VISIBLE        during hidden         after VISIBLE       （自动隐藏仍有效）
```

日志侧同样对得上：任务栏形态启动只有一行 `note: hide mode=1 want=1 auto=0`，之后不再出现 `auto show`。

**代价。** 界面进程工作集 17.3 MB、私有 10.0 MB、6 线程，CPU 仍 0.01%；刘海形态隐藏期间不再跑 `Refresh()` 与全屏判定，反而更省。

**这一版指纹**：

```
NotchMon.exe   177,152 B  72CBCF3E...F1722C5F
nm.exe          26,112 B  356EBE26...2FE14D65
包 NotchMon-5.7.8-setup.exe     484,864 B  4600129C...E0C82774
包 NotchMon-5.7.8-portable.zip  194,792 B  2780787B...3AE2392518
```

## v5.7.9（2026-12-12）“条怎么又没了”：任务栏条不再自己躲起来

**现象。** 上一版修完双条，任务栏条又出现“整条消失”，过一会儿或切一下窗口才回来。

**根因（两条都是静默的，日志里一句话都没有）。**

1. 任务栏条继承了刘海条那套“前台全屏就藏起来”的判断。合成全屏能过、真人开个无边框播放器也能过，只要判成“全屏”，整条就被 `SW_HIDE`，日志不写、用户只看到条没了。
2. 布局函数在“任务栏被图标占满”时直接 `return false`，上层随即隐藏整条。托盘图标一变多就可能触发。

**修法。** 任务栏条不再因“前台有全屏程序”隐藏——真全屏时 Windows 自己就把任务栏收了，这一层判断纯属多余，删掉 `FullscreenOn()` 整段。只剩一条规则：任务栏本身不可见（自动隐藏）时才跟着藏。位置不够时贴住任务栏左缘，不再整条消失。另加两道保险：每秒检查一次“条该在而不在”就重新显示并写日志，每 10 秒重申一次置顶。

**HWiNFO 能不能自己拉起来：能，但不保证有数。** 新增 `[hw] wake` 开关（默认关，本机也关）。实测把它打开、软件拉起了 `HWiNFO64.exe`（工作集 53 MB），但它停在主窗口、没有进入 Sensors 模式，`Global\HWiNFO_SENS_SM2` 仍然 `err=2`（找不到）。也就是说“唤醒进程”这件事能干，能不能拿到 0.5℃ 与每核温度，取决于 HWiNFO 自己有没有进 Sensors 界面——那是它自己的交互，不归我们控制。所以这个开关保持 opt-in，不默认开。

**顺手清掉的冗余。** 删掉 `FullscreenOn()` 19 行、4 个从未使用的排版变量、`CardPoll` 里一段只算不用的时间差、托盘回调把鼠标悬停（`WM_MOUSEMOVE`）也写日志的刷屏逻辑。

**代价（实测 24 秒采样）。** `WS 17.4 MB / 私有 9.8 MB / 5 线程 / 平均 0.39% 单核`。此前写的 0.01% 是短窗口测出来的假数——真正的大头是每 10 秒一次的进程空闲采样（扫 110+ 进程，单次约 30 ms），这条要在“精简”里继续处理。

**这一版指纹**：

```
NotchMon.exe   178,176 B  46C692D5...D4D4AACAD1
nm.exe          26,112 B  7138AA7F...24CF51E1
包 NotchMon-5.7.9-setup.exe     488,448 B  7CCD3B83...5C4EDCC0
包 NotchMon-5.7.9-portable.zip  196,462 B  3F033B4D...40E42E9
```

## v5.8.0（2026-12-12）不加功能，只降熵：稳定性加固 + 一块画布

**起因。** 上一版把“条怎么又没了”修掉了，但补丁是散的：温度口径三处各写一遍、结果卡/放行名单/管理页各抄一份约 110 行的渐变+圆角+阴影+推屏、字体工厂五处、崩溃了什么都不留、配置写错能把守护变成“每 4 秒清一次”。

**做了什么（全部不加新功能）。**

1. 三块画布收成一套：`FrameBegin / FrameFinish / FrameBlit / FrameFree`。三个窗口只是推屏位置不同，数学一模一样。源码 −86 行，exe 178,176 → 173,056 B（−5 KB），管理页与放行名单逐像素不变。
2. 温度只剩一个口径 `TempDisplay()`（HWiNFO → Sens → 无），条上、面板、任务栏不再各算一次。
3. 字体只剩一个工厂 `MkFont()`，8 套字体各一行，句柄自动回收、字号钳位。
4. 崩溃留痕：未处理异常在 `diag\ui.log` 留一行 `CRASH code=… at=…`，不弹窗、不尝试恢复（异常上下文里恢复常常把状态弄得更烂）。
5. 刘海条自愈：被外部藏掉后一秒内自己回来，并写一行 `note: bar was hidden, re-show`。
6. 守护配置全部钳位（`avail_mb 200–8000`、`pages_in 100–100000`、`standby_mb 50–8000`、`cooldown_s 60–3600`），手改 ini 写错也不会变成高频清理。
7. 状态快照新增 GDI/USER 句柄趋势；账本“还没对过账”不再显示成 `4294967295 毫秒前`。

**工程侧（这一版真正的重点）。** 新增 `ARCHITECTURE.md`：分层与依赖方向、唯一落点表（每件能力只准有一个实现点）、熵增预算（一个主 .cpp、总量 5,500 行、单次 ≤150 行、复制 40 行算事故）、四个“熵在涨”的信号、五条已定架构决定。目的很直接：让下一个接手的人或 AI 改一处，而不是改五处。

**实测。** 60 秒稳态 `CPU 0.13% 单核 / WS 16.8 MB / 私有 9.1 MB / 4 线程`；含启动的 209 秒均摊 0.87%。管理页 584×488、放行名单 544×298，与上一版一致。

**这一版指纹**：

```
NotchMon.exe   173,056 B  6ECD0737...3FB72322
nm.exe          27,136 B  84A2F77A...2C0669F7
包 NotchMon-5.8.0-setup.exe     488,960 B  9262327E...7D58D654
包 NotchMon-5.8.0-portable.zip  197,483 B  3CC2D3BB...AEDD5DB2
```

## v5.8.1（2026-12-12）同一个阈值只剩一套数

**起因。** 上一轮体检发现同一个守护阈值在 `NotchMon.ini [guard]` 里是 800/2000/250/240，而 `data\params.json` 按本机内存算出来是 647/2000/1293/240。两边永远对不上账，评测脚本照着 ini 读，就等于在测一个不存在的配置。

**改了什么。**

1. `data\params.json` 成为唯一权威：启动时读 `avail_low_mb / hardfault_high_s / standby_purge_mb / cooldown_normal_s`，钳位后再把值渲染回 ini（值没变就不写盘）。`diag\guard.log` 的 `配置 |` 行会标出这次用的是 `params.json` 还是 `ini`（后者只在参数文件缺失时出现）。
2. `EnsureDefaultIni()` 不再内置一套 800/2000/250/240 的默认值，只写 `[ui]` 两项——默认值只能有一个来源。
3. ini 里那行旧注释会跟渲染值自相矛盾，改成"由 `data\params.json` 渲染，手改本段会被覆盖"。

**回放器同步收口（v3.2 论文口径）。** `nm_replay.ps1` 的内存环改成"先判是否越过可用阈值，越过的只记真救；没越过的才判回弹带"。原因是"动作前 600 MB、动作后 660 MB"同时满足两边（660 正好 +10%，又已 ≥647），旧写法会让回弹率从 33% 虚高到 67%。补了 7 条边界样本后，同一份 87 行构造集给出 `触发 3 / 回弹 1 / 真救 2`。

**实测。** 参数文件在时 `配置 | params.json | 可用<647M 且 硬缺页>2000/s 连续 3 拍，待机>1293M，冷却 240 秒`，ini 同步为 647/2000/1293/240；临时改名后日志变 `配置 | ini |`（沿用上次渲染值），恢复后回到 `params.json`。`nm status` 出 `NotchMon 5.8.1`，进程 `Responding=True`，`ui.log` 无 `CRASH` / `ui stall`。

**这一版指纹**：

```
NotchMon.exe   175,616 B  3D26BF28...587802BB
nm.exe          27,136 B  A7BBBF35...C9F1C9A5
包 NotchMon-5.8.1-setup.exe     491,520 B  509422F8...E5D3085
包 NotchMon-5.8.1-portable.zip  198,780 B  23DB8B64...EFB6CC
```

## v5.8.2（2026-12-12）agent 模式：只留"不抢"，不留"去抢"

**起因。** 论文 31.6 实测把"给别的进程上 EcoQoS"整条否了：命中的 8 个进程本来就在 0 CPU 附近，P95 中位数 0.51 → 0.62 ms，没有改善。于是只剩四项零风险能力要落地——其中"前台保护"一查早就在 `IdleScan.ps1` 里按快照头 `fg=` 跳过前台 pid，实际只做三项。

**改了什么。**

1. **自身让路**：`IdleSample()` 整段跑在 `THREAD_PRIORITY_LOWEST`，跑完按旧值还原。只让"采样这一下"排队，不压低整条 UI。
2. **并发提示**：新增 `AgentTick()`，每 10 秒一档，判据是 `\System\Processor Queue Length`（`PdhAddEnglishCounterW`，中文系统也认）+ "近一档 CPU ≥1% 单核且 WS ≥80 MB 的进程数"，两条同时成立（队列 > 核数、在算 ≥2）才亮，命中后 1 小时最多一次托盘气泡，走新的唯一入口 `TrayHintText()`。
3. **排除清单**：`tools\nm_exclude.ps1` 默认只把 7 条候选路径写进 `diag\exclude_list.txt` 并打印现成 `Add-MpPreference` 命令；`-Apply` 才真写，非管理员自己弹一次 UAC。

**一条写了又撤的改动。** 原本"忙的时候采样从 10 秒拉到 30 秒"。实测后回退：省下的只有 30 ms/10 s（约 0.3% 单核），而 `idle_hist.txt` 的 `interval=10`、`ticksSeen × 10 秒`、"覆盖 2 分钟"全按 10 秒一档写死；且本机常态就是队列 9–40、在算 15–17 条，拉长档位等于长期跑在 30 秒档，判闲历史直接失真。用判闲精度换 0.3% 不划算。

**实测。** `guard.log` 首拍 `agent | 首拍：队列=37 核=8 在算=15 → 并发（只提示，不加工）`；重启后再看 `agent | 队列>8 核、15 条在算：并发提示已亮，采样仍 10 秒一档（已最低优先级）`；`idle_hist.txt` 的 mtime 仍每 10 秒刷新（档位没被改）；`nm status` 出 `NotchMon 5.8.2`，进程 `Responding=True`、WS ≈21 MB，`ui.log` 无 `CRASH` / `ui stall`。行数 5,500 → 5,589（预算按 ADR-6 抬到 5,550 并登记）。

**这一版指纹**：

```
NotchMon.exe   177,152 B  7210CC86...A0A4F952
nm.exe          27,136 B  CF1163A3...58981313
包 NotchMon-5.8.2-setup.exe     495,104 B  E51D44E3...AF5B4348
包 NotchMon-5.8.2-portable.zip  200,370 B  A7E351AA...CB5DF2D
```
## v5.9.0（2026-12-13）只剩一套 UI：旧管理页删净 + 工作区清仓

**起因。** 5.8.5 把四条入口都改调新面板，但旧管理页的代码还在（`PANEL_CLS` + `PanPaintReal` 170 行 + `PanProc` 74 行 + `PanLastRun` 27 行 + 一套 `g_pan*` 全局与 `PN_*` 命中区）。它不再被入口调用，却仍占着注册表里的窗口类和一块内存——只要有人（或旧快捷键、旧消息命令）碰到它，第二个 UI 就回来了。同时托盘提示 `PanToast` 原本画在旧面板底部，旧面板一删，提示就没了载体。

**改法。**
1. 删除旧管理页全套：7 个函数、`PANEL_CLS`、`g_pan / g_panf / g_panTW/TH / g_qf* / PanHit / g_ph / g_panMsg* / g_panPress*`、`PN_CLOSE..PN_LOG` 七个宏、两处 `RegisterClassW`（含 `--panel` 分支里的那份）；`--panel` 与 `--panel2` 现在都直调 `Pan2Open()`。
2. `PanToast` 改载体：从"旧面板底部自己画一行字"改成 `Shell_NotifyIconW(NIM_MODIFY)` 托盘气泡（`NIF_INFO` / `NIIF_INFO` / 3 秒），不再依赖任何窗口存活。
3. 工作区归位：`ui/` 整体 `git mv` 到 `docs/archive/ui-proto/`（源码 + 23 张验收截图留证，根目录不再有第二个 UI 目录）；根目录清掉 `NotchMon.exe.new` / `nm.exe.new` / `*.bak-v564` / `idle_hist.txt` / `optimize.log` / `.optstate.json` 等 12 件临时物；`dist/` 只留 5.9.0 两包（5.8.5 两包已入库，删除）。

**后果（可量）。** 主程序源码少约 322 行；exe 562,688 → **553,984 B**（−8.7 KB）；`-Wall -Wextra` 无新增告警（存量 42 条仍为历史风格类，登记在 `ENGINEERING.md`）。

**这一版指纹**：

```
NotchMon.exe   553,984 B  BFB369F7...78D9BA3A
包 NotchMon-5.9.0-setup.exe     875,008 B  3A317375...CA674F80B
包 NotchMon-5.9.0-portable.zip  354,415 B  16992073...C9259715
```

## v5.9.1（2026-12-13）采样搬出界面线程；收益有了噪声线；单键候选派生

**起因。** 5.9.0 把两套 UI 合成一套之后，用户仍说"不稳定"。日志给了硬证据：整机被算满时 `slow timer4 1328 ms`，紧接 `ui stall: 2078 ms`、`ui: recovered after 10375 ms`。那一段是 `IdleSample()` 在扫全表（`NtQuerySystemInformation` + `EnumWindows` + 写 96 KB `idle_hist.txt`），跑在界面线程的 10 秒定时器里。

**改法。** 采样（`IdleSample` / `ExpSample`）搬进 `IdleThreadProc`，10 秒一档、`BELOW_NORMAL` 优先级；采样线程只写工作面 `g_work[]`，写完整体发布到 `g_idle[]`（`SRWLOCK` 只护一次 `memcpy`），界面用 `IdleSnap()` 拿副本——不持锁遍历、不持锁调系统 API。定时器 4 只剩到点提醒与并发提示。面板不再自己补采样（同一档会被写两次）。

**收益真值。** `clean` 行加 100 MB 噪声线：可用内存没涨过 100 MB 一律记 0，不再把 ±几十 MB 抖动算成"救回"；同时把"待机+零页"的削减量写进 `guard.log`，看得出清理到底动了什么。

**单键派生。** 应用一份策略后，以它为底稿把"可用触底"上下各走 128 MB，生成两份候选进策略库（不排队、不自动应用）。自检口：`NotchMon.exe --derive=<ver>`。

**实测。** 重启后 `idle thread: started`，12 秒内无 `ui stall`、无 `slow timer4`；`samples.csv` 续写正常；`--derive=p20261213031956` 生成 `da_/db_` 两份，`profiles.csv` 备注 `派生-128→519/647`、`派生+128→775/647`。WS 22.5 MB / 12 线程。

**这一版指纹**：

```
NotchMon.exe   558,080 B  76607380...A84A01E8A
包 NotchMon-5.9.1-setup.exe     881,152 B  91606508...893FD4B1
包 NotchMon-5.9.1-portable.zip  357,537 B  A2F7BEFF...C7B9631A21
```

## v5.9.2（2026-12-13）面板上的"上一轮"终于有数了；接台账时踩死过一次

**改了什么。** `data\ledger.csv` 里最后一条 `clean` 行就是"这一轮到底回收了多少"，面板以前写死 `-1`，所以永远显示"救回 — / 未记账"。现在 `ExpLastAction()` 把它读出来：页脚写"上一轮 · 救回 128 MB · 真救 128 / 回弹待测"；`ok=0` 如实写 0；一次都没跑过才写"—"。读取按文件大小 + 修改时间缓存，1 秒一刷不会变成每秒读盘。

**踩了什么。** 首版倒序切行的终止条件写成 `if (!nl) break;`。第一行前面本来就没有换行，`rfind` 给的是 `npos`，`!npos` 为假，`end = npos` 回卷到 64 位最大值，循环从头再来一遍——打开面板时整个进程挂死（`Responding=False`，CPU 一路涨，8 秒消息超时）。二分法确认后，用独立小程序复现（第 7 次迭代 `end=18446744073709551615`）。一行改成 `if (nl == std::string::npos) break;` 就恢复：开面板 134 ms。

**这一版指纹**：

```
NotchMon.exe   559,104 B  C38511D8...9D19D2A54F
包 NotchMon-5.9.2-setup.exe     884,224 B  85A2DC10...44D701E41
包 NotchMon-5.9.2-portable.zip  359,133 B  E24476A5...9AE000D35E
```

## v5.9.3（2026-12-13）优化器把音频服务卡死了：这条动作永久停用

**发生了什么。** 用户先后在托盘和面板点了"一键优化"，随后系统弹"一个或多个音频服务未运行"。取证：10:53:21 优化任务投递、同秒 `powershell` 起、任务一直 `Running`、台账没有 `clean` 行；`sc queryex Audiosrv` 为 `STOP_PENDING`（`NOT_STOPPABLE`），宿主是只承载它的 `svchost`。

**为什么。** `Step-Audio` 里写着：`audiodg` 超过 150 MB 就用管理员身份 `Stop-Service Audiosrv -Force` 再启动，想把音频引擎的内存收回来。`Stop-Service` 没有超时；当时音频设备被 BASS 播放器独占，引擎不释放，服务卡在"正在停止"，脚本也跟着卡死。

**怎么修的。** 不是给 Stop-Service 加超时，而是**不做这件事**：audiodg 超阈值只记录下来（"音频引擎不归优化器管"），服务一律不碰；提权重入那段（`Invoke-Elevated`）整段删除，优化流程里不再有任何需要 UAC 的步骤。规矩写进论文 §7 第 9 条：拿系统服务换内存，收益再大也不做。

**恢复。** 管理员结束卡住的 `svchost` → 服务回到 `Stopped` → 启动 → `Running`；`audiodg` 重建，声卡设备全部 `OK`，播放测试有声。

**这一版指纹**：

```
NotchMon.exe   559,104 B  3559C6A8...82B7F0F2A8
包 NotchMon-5.9.3-setup.exe      CD476897...835686B04
包 NotchMon-5.9.3-portable.zip   359,306 B  B6008485...E42ABC951
Optimize.ps1   43,893 B  723123DB...CA66E8C0A7
```

## v5.9.4（2026-12-13）收益记成"一次动作一行"；面板同时报内存与 CPU；脚本加安全边界

**为什么做。** 连看四个版本，"最新两次收益都是 0"——可这个 0 既可能是"跑了没救回"，也可能是"根本没记上"。`samples.csv` 是 10 秒一档的连续曲线，动作是离散的一下，两者没有主键，真实收益（CPU 90→50、内存几乎没动）在任何文件里都查不到。

**改了什么。**

1. 新账本 `data/actions.csv`：`t0,t1,kind,ver,avail0,sb0,avail1,sb1,cpu_b,cpu_a,cpu_pk,ok,mb,sec`，一次动作一行。开始落行，`t0+75 s` 用 `samples.csv` 回填前窗 `[t0-60,t0]`、后窗 `[t0+15,t0+75]` 的 CPU 均值与 `[t0,t0+75]` 峰值，只取 `cpu>0` 的档；内存取后窗末尾最近一档。
2. **快车道也落账**。之前 `ExpActBegin` 只挂在两条脚本启动路径上，而面板那颗"一键优化"走的是进程内快车道（`OptFastThread`），所以账永远是空的——这解释了"收益一直是 0"。现在快车道开头 `ExpActBegin("clean","fast",…)`，收尾 `ExpActEnd` + `ExpActFinalize`。
3. 面板页脚报 CPU：`上一轮 · 救回 N MB · CPU a→b · 真救/回弹`，数据来自 `ExpActLast`，没有就退回 `ledger.csv` 的 `clean` 行，再没有写"未记账"。
4. 一把锁：动作账被"界面 1 Hz 回填"与"快车道线程写行"同时读改写，全部入口过 `CRITICAL_SECTION`（`ActCs`），避免半截文件。
5. 采样自诊：`slow sample` 拆成"量机器 / 落盘"两段；"量机器"单独 ≥5 s 时这一档不落盘（盘紧的时候别再加一份重写）。
6. 脚本安全边界：`Optimize.ps1` 加受保护名单（`svchost/csrss/winlogon/services/lsass/dwm/audiodg`、输入法、豆包、NotchMon 自身…）与 `Test-Protected`；入口预检 `Audiosrv` 状态，收尾再后检一次（只报警不动手）；新增 `-SelfCheck` 逐行扫"停/重启服务"语句。`IdleScan.ps1` 的 A1/A1g 两个关进程循环前都过 `Idle-Protected`。

**实测。** 面板点一次一键优化：3 秒内出现 `1797132451,-1,clean,fast,2328,2048,…`；80 秒后回填为 `…,2260,2148,66,64,84,0,0,75`。结论是硬的：**快车道这一下 CPU 只降 3%（66→64），可用内存反而 -68 MB**——用户看到的"90 掉到 50"来自脚本路径（关进程 + 收页 + 观察窗），两条路径必须分开记账，否则又是一次归因错误。

**这一版指纹**：

```
NotchMon.exe   568,832 B  9DDC7A91...AFF83773
包 NotchMon-5.9.4-setup.exe      897,536 B  6DF5DA93...48859A07
包 NotchMon-5.9.4-portable.zip   366,239 B  904756B3...F4B42D
Optimize.ps1    47,313 B  3D2813D6...F7713129
IdleScan.ps1    34,376 B  30AAB5F6...57B20738
```

## v5.9.5（2026-12-13）简版副行加 CPU；温度改成"有起伏就写区间，没源就不占位"

**加 CPU。** 简版原来只有 可用 / 待机 / 温度，用户最关心的 CPU 只在专业页。这一版把 CPU 塞进同一行：`可用 2248 MB · 待机 1142 MB · CPU 92% · 温度 47℃`，560 宽不换行，版式不动。

**温度。** 先取证：`NotchMonSens` 活着（12-11 21:30 起），共享内存 `Local\NotchMonSens_v1` 的 `stamp` 每秒 +1，连读四拍 `temp=46/47℃ valid=1`——**数据是真的**，只是 MSR 只有 1℃ 粒度、空载又稳，看起来像写死的。改法两条：最近 60 秒有起伏就画区间 `46–47℃`，没起伏画单值；`valid=0` 时整段温度不占位，不再显示"温度 —"。

**指纹。**

```
NotchMon.exe   569,344 B
包 NotchMon-5.9.5-setup.exe / -portable.zip
```

## v5.9.6（2026-12-13）账本不再撒谎：任务路径真落账、投递不等于真跑、重启自愈、告警清零

**为什么做。** 连看两天，`actions.csv` 里只有快车道（`ver=fast`）的行，深度扫描（`ver=optimize`）**一行都没有**，面板于是永远写"救回 0 MB"。读码发现不是优化没干活，而是这条路压根没记账：`DoOptimizeDeep` 走最高权限计划任务时，`schtasks /run` 回 0 就直接 `return`，既不设 `g_proc`、也不落基线与 `ExpActBegin`。拉起的 powershell 不是我们的子进程，拿不到句柄，于是"看起来没开始"。

**改了什么。**

1. **任务路径落账**：投递前记基线（可用 MB + 待机/零页）、落一行 `-1` 开头、记 `optimize_result.txt` 的 FILETIME；记账算式抽成 `FinishOptimizeAccounting()`，直跑与任务两处共用，不写两套口径。
2. **投递成功 ≠ 任务真跑**：现场抓到一个卡死的旧实例（`LastRunTime 停在 10:53`、`LastTaskResult 0xFFFFFFFF`），`schtasks /run` 对它照样回 `SUCCESS`，界面只能干等 15 分钟。三层修法：投递前 `schtasks /end` 收旧实例；脚本进门第一件事写活体信号 `optimize_state.txt`（`phase|时间|PID`）；30 秒没见它变新就判"根本没跑"，撤掉空行、改走直跑。
3. **账本三处薄弱点**：`ExpActEnd` 只收"本进程开出的那一行"（比对 `t0`），进程重启后不会把新结论写到上一跑头上；新增 `ExpActAbort` 撤掉填不上的空行；启动时 `ExpActSweepStale(60)` 把"窗口已跑满、`ok` 仍为 -1"的行按已有数据结掉，判据与收尾同一条（可用增量 ≥100 MB 才算真救）。
4. **界面线程**：深度扫描前后两次 `schtasks` 同步等待从 5000 ms 收到 1500 ms，面板不再被按住两秒（实测 `ui stall 2047 ms`）。
5. **温度只剩一个口径**：`TempRingPush` 原来只在 MSR 那一拍推进，HWiNFO 接管后温度环就停了。现在统一在 1 Hz 心跳里取 `TempDisplay()` 入环，面板与刘海条同一个数。
6. **面板可见**：专业页账本卡加两行——`动作 CPU 前→后 · 峰`、`动作内存 可用 前→后 · 待机 前→后`；简版页脚把"真救/回弹"换成 `CPU 98→100 · 峰 100`（560 宽下前者必然挤爆）。
7. **告警清零**：`-Wall -Wextra` 从 42 条降到 **0**（五个编译单元）。拆单行双 `if`、函数指针统一 `(T)(void*)`、聚合初始化补 `= {}`、只在调试工具构建里用的符号标 `NM_MAYBE_UNUSED`。

**实测。** 首条完整的深度扫描行：`1797138014,1797138089,clean,optimize,3108,2425,3269,2852,98,100,100,1,111,75`——可用 3108→3269 MB、待机 2425→2852 MB、CPU 前 60 秒均值 98、后窗 100、峰值 100、`ok=1 mb=111`；`ui.log` 三行对应 `optimize via task` → `optimize task started: state written` → `optimize task done: result rewritten`。温度连读 12 次 `48/47/47/48/48/49/47/47/47/48/48/47`、`stamp` 每 1–2 秒前进，是真的在动。面板实拍 `diag/v596_simple.png`（`CPU 93%`、页脚 `救回 111 MB · CPU 98→100 · 峰 100`）与 `diag/v596_pro.png`（账本两行动作账、`真救 111`）。

**指纹。**

```
NotchMon.exe          577,024 B  94CCFA92...20A3216A
NotchMonSens.exe       43,008 B  6F50692A...29146C80
NotchMonGuard.exe      44,032 B  5F9E384B...5DCA1634
Optimize.ps1           47,989 B  ED0F5DDB...CCABC7AA
IdleScan.ps1           34,376 B  30AAB5F6...57B20738
包 NotchMon-5.9.6-setup.exe / -portable.zip
```

## v5.9.7（2026-12-13）安全从"约定"变成"不变量"：脚本禁用语句运行期闸门；进程退出留证

**为什么做。** 5.9.3 那次事故的代价是整机没声音——脚本里一句 `Stop-Service Audiosrv -Force` 没有超时，音频设备被独占流占着，服务停在 STOP_PENDING 不出来。当时立的规矩是"脚本里永远不许出现停/重启系统服务的语句"，靠 `-SelfCheck` 人工跑一次。问题在于：那证的是"提交那一刻干净"，证不了明天被谁改成什么样（这次事故本身就来自一次"看起来无害"的改动）。

**改了什么。**

1. **运行期闸门 `ScriptGateOK()`**：每次进深度扫描前（直跑与计划任务两条入口都过）把 `Optimize.ps1` 与 `IdleScan.ps1` 读进来，**只扫"会被执行的代码"**——注释与字符串先剥成空格，再匹配 `stop-service / restart-service / set-service / sc stop / sc.exe stop / net stop`。命中就整轮拒绝，只出一条气泡加一行日志，一行脚本都不跑。剥字符串这一步是必需的：`-SelfCheck` 里那句 `-match '^\s*Stop-Service\b'` 就在字符串里，不剥会把自己判成违规。
2. **可单独验收**：新增 `--gate` 调试口，不开窗、不碰托盘，直接打印 `gate: PASS / REFUSED`，退出码 0 / 2。闸门如果不能被单独验收，它自己迟早会变成"据说有"。
3. **退出留证**：消息循环之后第一行写 `ui: exit (msg=… quitcode=… last msg=… beat=N)`。加这条是因为 13:26 那个实例"悄悄没了"：`ui.log` 停在半句、`guard.log` 断在 13:29、事件日志干净——崩溃有事件日志可查，悄悄退出才是不可查的。

**实测（端到端，不是推测）。**

```
NotchMon.exe --gate                  → gate: PASS     (rc=0)
Optimize.ps1 末尾塞 Stop-Service …    → gate: REFUSED  (rc=2)
  ui.log: optimize refused: banned statement (line 935: stop-service, script #0)
还原脚本（sha 逐字节一致）            → gate: PASS     (rc=0)
临时实例 PostMessage(WM_COMMAND 1003) → quit by tray
  → ui: exit (msg=0x0012 quitcode=0 last msg=0x0111 beat=575)
  → idle thread: stopped
```

`-Wall -Wextra` 仍为 **0**（五个编译单元）；静置 60 秒 `ui.log` 零新增、CPU 0.75 s/60 s。

**指纹。**

```
NotchMon.exe          580,096 B  A722E306...9EDF1E
NotchMonSens.exe       43,008 B  6F50692A...29146C80
NotchMonGuard.exe      44,032 B  5F9E384B...5DCA1634
Optimize.ps1           47,989 B  ED0F5DDB...CCABC7AA
IdleScan.ps1           34,376 B  30AAB5F6...57B20738
包 NotchMon-5.9.7-setup.exe / -portable.zip
```

## v5.9.8（2026-12-13）瞬时收益 ≠ 留存收益：页脚把两个数都写出来

**问题。** 5.9.7 的页脚写 `上一轮 · 救回 1009 MB`。跟动作账一对就露馅：同一行 `avail0=1508, avail1=1699`，也就是 75 秒窗口关掉时净留存只有 **191 MB**，而 `mb` 记的是脚本收尾那一拍的 **1009 MB**——中间那 800 多 MB 是"页被搬走、还没被重新读回"的一段。两个数都是真值，但"救回 1009"会让人以为过了一分钟还剩 1 GB。

**改了什么。**

1. 页脚改成 `上一轮 · 瞬时 1009 · 净 191 MB · CPU 78→76 · 峰 95`：`mb` 叫瞬时（脚本文档里的口径），`avail1-avail0` 叫净（窗口口径）。窗口没跑满（`avail1<=0`）时不估算，退回只写瞬时。
2. 顺手修掉一个拼串 bug：第一版用 `swprintf(L"瞬时 %s …", Mm(x).c_str())`，mingw 按 MS 语义把 `%s` 当窄串，`wchar_t*` 只读到第一个字符的低字节——`1009` 打成 `1`、`191` 也打成 `1`。改成 `std::wstring` 直接相加。**这个 bug 不崩不报警，只有把截图放大两倍才看出来**，所以验收规矩补了一条：数字类文案必须放大逐字读。

**实测。**

```
diag/v598_panel.png（840×630，5.9.8，可用 1827 MB · 待机 1039 MB · CPU 95% · 温度 48℃）
diag/v598_footer.png（页脚 2 倍放大）：上一轮 · 瞬时 1009 · 净 191 MB · CPU 78→76 · 峰 95
```
右侧 `GDI 38`、`打开 diag` 没有被挤压。`-Wall -Wextra` 仍为 **0**（面板单元新代码首轮带了一条 `-Wunused-variable`，当场删掉）。

**指纹。**

```
NotchMon.exe          580,608 B  F801E50B...1A14189
NotchMonSens.exe       43,008 B  6F50692A...29146C80
NotchMonGuard.exe      44,032 B  5F9E384B...5DCA1634
Optimize.ps1           47,989 B  ED0F5DDB...CCABC7AA
IdleScan.ps1           34,376 B  30AAB5F6...57B20738
包 NotchMon-5.9.8-setup.exe / -portable.zip
```

## 文档结构（2026-12-13 起）

- `docs/纲领.md`（v3.3，卷一）：问题定义、度量、机制、控制、情境、不变量、路线图、参考文献。
- `docs/UI-最终方案.md`（v2.11，卷二）：界面规格、实现细节、验收清单、教训、同行对照、§15 实施判据与实测。

## v5.10.6（2026-12-14）实验台与并发状态修复

- 实验台导出校验动作账 schema，避免把 `ledger.csv` 等不同格式误导出为动作账；写入失败会清理本次生成的文件。
- 曲线副标题显示最新采样距今时间；压力期间任务栏跳过绘制后，在压力解除时请求补画，并在采样过期时显示延迟状态。
- 修复专业页切换时淡入未重画标题区造成的旧标题残影。
- 修复 `AgentTick()` 的 timer 4 未创建问题；现在每 10 秒刷新活动进程数和并发提示，面板读取使用原子操作。
- 安装器版本从 `nm_status.h` 读取，与开发版本 5.10.6 保持一致。

**5.10.6 发布构建。** `NotchMon.exe` 645,120 B，SHA-256 `7E8C7E8D1D0D0147B5FFBA515601429336CEB631B42218247A3571B7E3050C52`；`nm.exe` 27,136 B，SHA-256 `C01FD051D303921769347EB37BC587B63C722E74325807D2BBF3B8D9EFF8890B`。5.10.6 已在本机计划任务启动，状态快照实测 `source=snapshot`、`snapshot_age_ms<1000`，温度来源为 `sens`。安装包 `NotchMon-5.10.6-setup.exe` 996,352 B / SHA-256 `B14F9F9211478F0B0095711CA9A701B48506282EE8BDCEC2EEDB9CE8E6AEA504`；portable 412,537 B / SHA-256 `B34B95D636AD35B29F683C6C60C751824E9A1E9033D8587BD91986BD1B27ABD9`。任务栏可见性恢复修复已经并入本机运行构建。

## v5.10.5（2026-12-14）工程收口：界面零系统调用补完 + 动作账联合判定

- 深度扫描两个入口合并为一个 IoThread 后台任务：脚本安全闸（当次重读）、任务复位、投递与直跑回退全部离开界面线程；界面只接收完成消息。
- `Panel2Pull` 只读发布值：DPC/队列、情境、权限、自启动、全屏、ledger 兜底、任务时间戳、实验台快照全部由工作线程缓存；常驻面板日志删除。
- 刘海条推帧纳入压力闸；压力下**整帧不画**（不只是不推帧）——burn2 实测"画完不推"仍有 `slow cardpaint 2156 ms`。
- 情境退出加 3 拍确认，59/60% 边界不再单拍翻转。
- 动作账 `ok=1` 必须同时满足：瞬时 FZ 增量 ≥100 MB 且后窗硬缺页下降；缺数据不判成功。`samples.csv` 追加 `scen` 列（旧行补 `-`）。
- 结果卡补 CPU 行（同动作 t0 关联，未回填写"待回填"）；新增 `slow cardpaint` 五段探针与 `deep queued/refused` 显式日志。
- burn2 对照：5.10.4 基线 50/55 → 5.10.5 **55/55 True**，界面侧零慢行（证据见卷二 §15.3 与 `diag\burn2-*.txt`）。
- 图 2 改为 FZ 净留存 × CPU 增量、hf 着色（n=59）；图 3 六特征规格已钉死，等 `scen` 列积累到每格 30 档前不画。

**指纹。**

```
NotchMon.exe          639,488 B  708414BF...D45514E
NotchMonSens.exe       43,008 B  6F50692A...29146C80
NotchMonGuard.exe      44,032 B  5F9E384B...5DCA1634
Optimize.ps1           47,989 B  ED0F5DDB...CCABC7AA
IdleScan.ps1           34,376 B  30AAB5F6...57B20738
包 NotchMon-5.10.5-setup.exe    989,184 B  557B0ECC...84F2DE
包 NotchMon-5.10.5-portable.zip 409,363 B  783E9E40...BC556B
```

## 文档结构（2026-12-13 起）

- `docs/纲领.md`（v3.0，卷一）：问题定义、度量、机制、控制、情境、不变量、路线图、参考文献。
- `docs/UI-最终方案.md`（v2.8，卷二）：界面规格、实现细节、验收清单、教训、同行对照。
- `ENGINEERING.md`：逐版本的"为什么改、怎么改、怎么验、指纹"。

## v5.10.1（2026-12-13）压力闸 + futile：清不动就少清（M2）

- 界面线程不再同步读 PDH：面板刷新只起后台采集（`LedgerKick` 单飞），"点优化后未响应"的第一处置。
- 压力闸：CPU ≥ 85% 且清完可用 < 1200 MB 时跳过所有收页，只清低优先级待机。依据是账本里一次快照 `hf 96→532/s`：页交出去立刻被摸回来。
- 收页配额：`min(待机/4, 512 MB)`，三档按工作集大小累计，到配额即停。
- 清待机两道限定：只清 0 级；低优先级待机 < 300 MB 不发内核调用。
- `futile`：动作窗口跑满后硬缺页没真降，该情境计数 +1（`data\futile.txt` 跨重启保留）；连续 3 次起入场门槛 +5%/次，封顶 +20%；真降即清零。
- 面板页脚 `CPU 未采到` 拆成"窗口未满（待回填）"与"窗口内采样缺失"。

## v5.10.0（2026-12-13）账本换尺子：腾出量 + 缺页前后（M1）

**为什么做。** 纲领 §2 定了两条：`Available = standby + free + zero`，清待机不会抬高可用；收益必须用"减少的停等"来记，不能用读数差。旧账本只有 可用/待机 两列，等于拿一把对动作不敏感的尺子量收益。

**改了什么。**
- 动作账 15 → 19 列（只追加）：`fz0,fz1`（空闲+零页前后）、`hf_b,hf_a`（硬缺页前 60 s / 后 15–75 s 均值）。`mb` 语义改为"腾出"：有 fz 就用 fz 差。
- 修掉回填丢列的真 bug：`ExpActFinalize` 的格式串只有 14 个占位符，`scen` 被静默丢掉；改成字段级改写，表头迁移判据改追 `hf_a`，老行补 `-1` 到 19 列。
- `params.json` 自愈：写前留 `.bak`；读时校验，坏了从 `.bak` 恢复并写回、留日志，两份都坏才回落 ini。
- 文案：脚本收益行改"腾出空闲页（待机→空闲）"，数字用 WMI `FreeAndZeroPageListBytes` 差；面板页脚改"腾出 ±X · 缺页 A→B/s（降 C%）"，不降就写"未降"。

**验证。** 三单元 `-Wall -Wextra` 零告警；离线单测 `diag\acttest_root` 回填后 `scen` 保留、四新列 `200,720,1900,800`；`params.json` 写坏实测日志 `已从 .bak 恢复`、恢复件与 `.bak` 哈希一致（`78703F4A…`）。
## v5.9.9（2026-12-13）情境分档、账本带场景、采样成本压到 1/6

**为什么做。** 三个问题连着：① 卡片只报内存不报 CPU，一键优化点了会走 2 分钟的计划任务（托盘那条才是秒级），而且"上一轮还在跑"时静默 `return 0`，用户看到的就是"点了没反应"；② 所有参数只有一套，办公和跑 Agent 用同一组阈值——可这两类负载要的东西正好相反；③ 采样每 10 秒开一次文件，慢采样日志里出现过 1.3 秒（落盘 1.1 秒）。

**改了什么。**

1. **情境识别**（`ScenNow`）：只用已有观测量——CPU 均值、CPU 队列、前台 exe 族——判 `idle / office / heavy` 三档；办公档阈值 ×1.15、冷却 ×0.80（更早动手、更勤快），重载档 ×0.80、×1.50（更晚动手、更少打扰）。带迟滞：进"重载"连中 3 拍，出"重载"要 CPU<60% 且队列≤2×核。切换写 `guard.log`。
2. **动作账加第 15 列 `scen`**：`ExpActBegin` 多收一个标签；老 14 列表头在下次写行时就地换成 15 列；`ExpActEnd` / `ExpActSweepStale` 保留该列；`NmActionRow` 同步加字段。
3. **一键优化语义拆开**：面板/专业页"一键优化"改走快车道（和托盘同一条路径，点完立刻出卡），"深度扫描"单独接计划任务长路径。拒绝时把原因写进 `g_optNote`，面板直接印在按钮下面（10 秒有效）——不再"点了没反应"。
4. **采样攒批**：`ExpSample` 攒 6 档（≈60 秒）落一次盘，写盘次数 1/6；退出与导出前 `ExpSampleFlush()` 强制落盘。代价写明：硬杀最多丢 60 秒样本。
5. 面板头部 meta 改为 `5.9.9 · 情境 办公 · 采样 0 s 前`；阈值显示用情境后的有效值。

**实测。**

```
guard.log 14:57:25 情境 | 静置 → 重载（CPU 72% · 队列 0 · 阈值×0.80/冷却×1.50）  ← 带迟滞后不再 6 秒内翻两次
diag\acttest_root：t0,...,sec,scen  与  ...,1,120,0,office   ← 离线单测，15 列 + 标签
samples.csv：两分钟只在 ~60 秒处 +6 行（写盘 1/6）
```
`-Wall -Wextra` 三个单元全 0 告警；离线单测进程 `acttest.exe` 跑在 `diag\acttest_root`，不碰生产数据。

**指纹。**

```
NotchMon.exe          583,680 B  87372A89...4E5710B
包 setup / portable   925,184 B / 378,116 B
```

## v5.10.7（2026-12-14）面板切页与实验台记录

- 专业面板切页改为一次提交尺寸和内容，继续复用单个窗口句柄。
- 实验台从最近动作账显示优化时间、快/深路径、联合判据状态、FZ 变化和硬缺页前后值；策略应用时间与采样时间分开展示。曲线合并尚未落盘的采样。
- 当优化请求因忙碌、冷却或线程创建失败而未启动时，面板会收到拒绝结果。
- 验证：三个 UI 编译单元 `-O2 -Wall -Wextra` 零告警；面板 `--selftest` 的 20 次切页和 DPI 96/120/144/192 检查通过；实验台隔离回归与联合判据回归通过。
- 本地运行：5.10.7 由 `NotchMonUI` 计划任务启动；`NotchMon.exe /status --json` 与 `nm.exe status --json` 均读到新快照，UI 为任务栏模式、提权运行、采样年龄低于 1 秒，温度来源为 `sens`。当前高 CPU 下 `pages_in_per_sec=-1` 保留为无效值。
- 指纹：`NotchMon.exe` 649,728 B / SHA-256 `4B276F64DF97DCA16AC191026138AA12DA2EDA9A963DB1BD1AB789FCE4374546`；`nm.exe` 27,136 B / SHA-256 `C2950918627842836B75AD7D341C5D28C287465E07B7A58F25FDB51E9B1C9AE5`。`restore.ps1 -Check` 六项全绿。
- 真人点击切页和真实优化端到端入账仍待用户实际操作确认，本轮没有触发可能清理内存的优化。
