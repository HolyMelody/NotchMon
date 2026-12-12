# Agent 模式：给实现方的讨论稿

这份文档只解决三个问题：要不要做、做什么、怎么做。以豆包桌面端为样本，结论面向同一类客户端，不是给豆包开特例。

## 1. 现象

任务管理器里 `Doubao (22)` 合计 27.3% CPU、3,988 MB 内存。展开后，CPU 集中在两三个进程上：13.1%、8.9%、3.0%，合计约 25%；其余十几个进程均为 0% CPU，内存从十几 MB 到两 GB 不等。

同期 Defender 的 `MsMpEng.exe` 约 24%。用户开了三四个对话，且伴随编译。这是典型的并发过载，不是某一个进程"坏掉"。

## 2. 归类

豆包、WorkBuddy、Claude Desktop 这类桌面客户端都是 Electron 架构。按 Electron 官方进程模型：一个 main 进程，每个 `BrowserWindow` 或 web embed 各起一个 renderer 进程，另有 GPU 与 utility 进程。所以"22 个进程"是正常形态，不是泄漏。

判据应当按进程模型，不按产品名：**凡是"一个主进程 + 每窗口一个 renderer + 常驻辅助进程"的桌面 Agent 客户端，都适用本文结论。** 命令行形态的 Agent（例如 Codex CLI、各类 IDE 插件）没有这套进程树，归到普通子进程处理，不要套用。

## 3. 要不要做

做，但做的不是"给 Agent 限 CPU"或"Agent 工作时关掉扫描"。

理由：CPU 吃紧时，被限的就是正在干活的进程；关扫描则会让 Agent 生成的代码、脚本、下载物失去检查。两者都是拿有效工作换一个好看的占用数字。

真正值得做的是一个**工作窗口感知机制**：识别 Agent 何时在工作、哪个窗口是用户正在等的，然后让本软件自己避让，并把扫描范围压到最小。

## 4. 三条硬边界

1. **口径。** 任务管理器自 Windows 8 起显示的是 `% Processor Utility`（按标称频率归一化的工作量），不是 `% Processor Time`。27.3% 不等于"占了 27.3% 的时间"。任何基于这个数字的阈值都要标注口径。
2. **数学。** 总工作量超过核心容量时，只有"减并发"和"减工作量"两个解。调度只决定谁等，不产生算力。满载时给某个进程降优先级，等于让它等更久——这不叫不影响工作。
3. **权限。** `MsMpEng.exe` 是 PPL（Antimalware-Light），用户态进程拿不到可写句柄，优先级、EcoQoS、Job 配额全部无效。后台处理模式（`PROCESS_MODE_BACKGROUND_BEGIN`）和 MMCSS 只能作用于调用方自己。能作用于别的进程的只有优先级类别、EcoQoS 和 Job 配额，而这三者的代价已见第 2 条。

## 5. 做什么

**识别。** 按 CPU 时间增量（3–5 秒窗口）排序，找出真正在跑的 renderer，不要用累计 CPU 时间，也不要按进程数判断。同时把编译链（`rustc`、`cargo`、`msbuild`、`cl`、`ninja`）算进同一个工作窗口——未签名二进制启动正是 Defender 实时扫描的触发条件。

**前台保护。** 用户正在等的那个窗口列入"永不降级、永不裁剪"名单。这是《内存优化分析》第 0.1 节的硬护栏，照搬即可。

**自身让路。** Agent 活跃期间，本软件对自己开后台模式或 EcoQoS，并把内存动作延后到窗口结束。这是六种手段里唯一合法且无副作用的方向。

**并发闸门。** 活跃 Agent 超过阈值时提示用户"当前有 N 个任务在同时跑"，由用户决定停哪个；软件不自动结束任何 Agent 进程。顺序按第 23 节：前台 → CPU → 内存。

**Defender 侧。** 只给 Agent 工作目录和构建产物目录（`target/`、`build/`、`obj/`）加路径排除，用 `Add-MpPreference -ExclusionPath`。不做进程排除，理由见下节。不关闭实时保护，不把 `MsMpEng.exe` 自己加进排除列表。

**校验。** 不看 Defender 的 CPU 是否下降，看前台交互延迟和《内存优化分析》第 24.3 节的撤销率字段。要定位扫描热点时用官方性能分析器：`New-MpPerformanceRecording` 采集、`Get-MpPerformanceReport` 解析。对外表述统一写"减少卡顿次数"，不写"降低占用"。

## 6. 明确不做

- 不做进程排除。微软文档写明：进程排除项排除的是"该进程打开的文件"，不排除进程本身；它只对实时保护有效，且会让该进程绕过网络保护和 ASR 规则。Agent 恰恰会抓取网页、下载依赖、执行外部代码，这两层保护不该关。
- 不自动 trim 或结束那些 0% CPU、内存很大的 renderer。它们是对话现场，切回去要重载上下文。
- 不改全局电源计划、不改频率旋钮。
- 不随 Agent 启停动态增删排除项：`Set-MpPreference` 会覆盖已有列表，动态改还需要管理员权限和关闭篡改防护，收益抵不上风险。静态配置一次。

## 7. 留给讨论的问题

1. 并发阈值取多少？是"活跃窗口数 > 1"就提示，还是按队列长度判断？后者更准但需要额外计数器。
2. 窗口识别误判怎么办？比如用户手动打开一个同名进程，或者 Agent 在等待网络时空转一段时间。
3. 排除项由软件自动写入，还是只生成一份清单让用户自己确认？前者省事但责任重，且会碰到篡改防护。
4. Agent 保护模式默认开还是默认关？考虑到它不改变系统设置，只改变本软件行为，默认开的代价较小。
5. 校验窗口取多长？太短会被单次编译干扰，太长用户感知不到反馈。

## 8. 实现方答复（v1，2026-12-12）

> 对应《内存优化分析》§31。机制与边界在那篇，这里只写"怎么做"。

### 8.1 三条结论，先钉死方向

1. **"抑制不工作的进程"是空操作。** 本机实测 22 个进程里 9 个 CPU 增量为 0，抑制它们收益恒为 0。
2. **不能挂起别人的线程，不能给别人开后台模式，Job 抢不到。** 能作用于别人的只剩优先级类别与 EcoQoS；EcoQoS 在本机（4C8T 全大核）无 E 核红利，且与任务管理器"效率模式"同 API——价值是自动化与归因，不是新能力。
3. **唯一能造算力的是减并发。** 其余手段都是"把等待重新分配"或"少制造一点自己的负载"。

### 8.2 W 集合（唯一判据）

```
W = 前台窗口进程（含祖先链）
  ∪ {前台进程的直属子进程，且子进程数 ≤ 4 时}
  ∪ {CPU 增量前 3 的 renderer}
  ∪ {编译链：rustc, cargo, msbuild, cl, ninja}
  ∪ 用户手标进程
```

规则：`W` 内永不降级、永不裁剪；`W` 外用 EcoQoS / 降优先级（可逆）。
识别只读命令行：`--type=renderer|gpu-process|utility`，无 `--type` 即 main。**不按产品名、不按进程数**。

"子进程数 ≥ 5 就不展开"这条是实测逼出来的：豆包的壳窗口归 main 所有，若按"前台进程树"一路往下收，22 个进程会全部进 W，等于谁都不降。
活跃度只用 3–5 秒 CPU 时间增量（`GetProcessTimes`），禁用累计 CPU 时间与内存大小（本机实测"内存最大者正是 CPU 最高者"）。

### 8.3 接口草案

| 用途 | 接口 | 备注 |
|---|---|---|
| 枚举进程 + 命令行 | `CreateToolhelp32Snapshot` → `QueryFullProcessImageName`，命令行用 `NtQueryInformationProcess` 读 PEB | 需 `PROCESS_QUERY_LIMITED_INFORMATION` |
| CPU 增量 | `GetProcessTimes`（Kernel + User）两次差分 | 3 s 窗口 |
| GPU 增量 | `GPU Engine` 计数器（PDH）或直接看 `gpu-process` 的增量 | 流式输出必拉合成 |
| 队列长度 | PDH `System\Processor Queue Length` | 提示条件用 |
| 自己让路 | `SetPriorityClass(GetCurrentProcess(), PROCESS_MODE_BACKGROUND_BEGIN)` + `SetProcessInformation(ProcessPowerThrottling)` | 只对自身 |
| 对 W 外降级 | `SetProcessInformation(h, ProcessPowerThrottling, EXECUTION_SPEED)`；备用 `SetPriorityClass(h, IDLE_PRIORITY_CLASS)` | 需 `PROCESS_SET_INFORMATION`，失败即跳过并计数 |
| 路径排除 | `Add-MpPreference -ExclusionPath`（清单模式，一次 UAC） | 不静默写、不动态增删 |

伪代码（一拍）：

```
every 10s:
  snap = enum()
  active = top3_by_cpu_delta(renderer(snap), 3s)
  W = foreground_tree() ∪ active ∪ compilers() ∪ pinned()
  if queue_len > 1.5*cores and count(active) >= 2:
      notify_once_per_hour("当前有 N 个任务在同时跑")
  for p in electron_clients(snap) - W:
      if idle_for(p) > 30s: ecoqos(p)          // 失败静默跳过
  if agent_active(W): background_self(); defer_memory_actions()
  else: restore_self()
```

`agent_active(W)` 的判据：`active` 非空**且** GPU 增量 ≥ 1%（有流式/动画），或编译链 CPU 增量 ≥ 5%。

### 8.4 五个待定问题的决定

| 问题 | 决定 |
|---|---|
| 并发阈值 | 双条件：活跃 renderer ≥ 2 **且** 队列 > 1.5×逻辑核（本机 12）。单窗口不提示 |
| 误判 | 使代价便宜：只降不杀、3 拍确认、用户 10 秒内操作过的窗口给 60 秒白名单。"等网络空转"被判成不活跃无害——它确实没在算 |
| 排除项 | 默认只生成清单 + 一键 UAC 执行；不静默写、不随启停增删 |
| 默认开关 | 自身让路=开；前台保护=开；对第三方 EcoQoS=**关**（首次运行一次勾选）；并发提示=开，一小时最多一次 |
| 校验窗口 | 回弹 30 s；感知 120 s 滚动 P95；两者不合并 |

### 8.5 四组实验（先量后做）

固定场景：3 个对话同时流式输出 + 一次 `cargo build`，每组 3 分钟，重复 3 次取中位。

| 组 | 条件 | 记录 |
|---|---|---|
| A | 基线（只跑 NotchMon） | 前台响应 P95、`MsMpEng` 增量、GPU 增量、撤销率 |
| B | + 构建目录/工作目录路径排除 | 同上 |
| C | + 对 W 外客户端上 EcoQoS | 同上 |
| D | B + C | 同上 |

**前台响应 P95 的代理指标**：每 40 ms 向**前台窗口**发一次 `SendMessageTimeout(WM_NULL, 50ms)`，记录超时与耗时，取 P95。这正是 diag 里已有的手法（注意 PowerShell 是 DPI-unaware，坐标要用物理像素；这里不发鼠标消息，所以不受影响）。

判据：`P95(D) - P95(A)` 与 `P95(C) - P95(A)` 的改善百分比；**不用总 CPU%**。

实验台已就位：`tools\nm_agentlab.ps1`。

```powershell
.\tools\nm_agentlab.ps1 -Group A -DurationSec 180            # 基线，什么都不动
.\tools\nm_agentlab.ps1 -Group C -DryRun                     # 先看判进 W 的是谁、会被降级的是谁
.\tools\nm_agentlab.ps1 -Group C -Apply -DurationSec 180     # 对 W 外闲置客户端上 EcoQoS，结束自动复原
```

结果落 `diag\agentlab_<组>_<时间>.json`，含 `p50/p95/max`（微秒计，WM_NULL 常在 0.1–2 ms 量级，毫秒整数会全糊成 0）、`timeout_rate`、`mspeng_avg_pct` 与 `mspeng_core_s_est`、队列、W 与候选的 pid 列表。

两个实现细节，后来者别重踩：`MsMpEng` 的 `TotalProcessorTime` 普通权限读出来是空，只能走 `\Process(MsMpEng)\% Processor Time`；闲置判据要连续 `-IdleSec`（默认 30）秒增量都 <0.05 s，单看 3 秒会把刚切走还没落下去的窗口误判成闲置。

### 8.6 验收与砍掉条件

- C 组相对 A 的前台 P95 改善 **< 5%** ⇒ 删掉"对 W 外上 EcoQoS"整条，只留：自身让路、前台保护、排除清单、并发提示（约 300 行，独立模块 `agent_mode`）。
- D 组若比 B 组再改善 ≥ 3%，则保留 C，但默认仍关闭，只作为"高负载时可开"的选项。
- 任一动作失败（`OpenProcess` 5、`SetProcessInformation` 拒绝）只计数不重试，界面标 `un-touchable`。

### 8.7 本机已核实（省得后来者重测）

- 豆包进程树：22 = 1 main + 1 crashpad + 1 gpu + 6 renderer + 13 utility；CPU 集中在 1 个 renderer（12.5%，2075 MB）+ main 3.5% + jsrt utility 2.6% + gpu 2.0%；9 个进程增量 0；总工作集约 4108 MB。
- 当前会话**非管理员**；Defender 实时保护开启；篡改防护来源为 UI；已有 1 条排除路径、1 条扩展名排除。
- **EcoQoS 写同用户的 W 外进程不需要管理员**：实测 7 个进程 7/7 成功（`SetProcessInformation(ProcessPowerThrottling)`，`OpenProcess(PROCESS_SET_INFORMATION)` 不拒），20 秒后 7/7 复原。所以 C/D 组随时可跑；只有 B 组的 `Add-MpPreference` 要 UAC。
- 未验证：篡改防护开启时 `Add-MpPreference` 添加路径是否被拦（须提权后本机实测一次，结论落文档）。

### 8.8 实测记录：A vs C（2026-12-12，本机 i5-11300H / 16 GB）

场景：豆包开 3–4 个对话同时流式，NotchMon 5.8.1 在跑；每组 120 s，A / C 交替各两遍（探针每 40 ms 发一次 `WM_NULL`，超时 50 ms）。

| 轮 | 组 | 队列 | 采样 | 超时率 | P95 | P50 | MsMpEng 结束均值 |
|---|---|---|---|---|---|---|---|
| 1 | A | 5 | 2,525 | 0.2% | 0.51 ms | 0.14 | 18.6% |
| 2 | C | 3 | 2,480 | 0.1% | 0.72 ms | 0.13 | 316.6% |
| 3 | A | 34 | 2,193 | 0.0% | 6.58 ms | 0.15 | 314.8% |
| 4 | C | 27 | 2,470 | 0.5% | 0.51 ms | 0.17 | 201.6% |
| 5 | A | 19 | 2,470 | 0.4% | 0.51 ms | 0.14 | 295.4% |
| 6 | A | 2 | 2,512 | 0.2% | 0.45 ms | 0.14 | 31.0% |

A 的中位 0.51 ms，C 的中位 0.62 ms（0.51 / 0.72）。**C 相对 A 没有改善**，差 +0.11 ms 落在噪声里（远达不到 5% 的门槛）。

三个必须一起读的事实：

1. **每次只作用到 8 个进程**（7 个 utility + 1 个 renderer，30 s 内 CPU 增量 <0.05 s），8/8 写入成功、8/8 复原。它们本来就没在算——"抑制闲置"在算术上收益为 0，这次实测只是把这句话钉上数据。
2. A 组那次 6.58 ms 与队列 34 同拍、C 组那次 0.51 ms 与队列 27 同拍。**延迟跟队列走，不跟闲置进程走**；决定前台手感的是并发，不是"谁没在工作"。
3. MsMpEng 全程 200–315%（Defender 正在扫）。它是 P95 尖峰的主要来源，也解释了单轮之间的巨大抖动：不记录它，就会把杀软尖峰误记成"优化收益"。

按 8.6 的砍掉条件：**删掉"对 W 外上 EcoQoS"整条**。`agent_mode` 只保留四项零风险能力——自身让路、前台保护、路径排除清单、并发提示。B/D 组不再补跑：B 需要 UAC 写 Defender 排除，且 C 已经是 0 收益，D 没有可加的东西。

后续要再验证的只有一件事：四个零风险项各自的收益上限（自身让路对 P95 的影响、并发提示是否真的让人减少并发）。这两项都不改别人进程，随时可测。

### 8.9 四项落地记录（v5.8.2，2026-12-12）

四项分三处落地，全部不动别人进程、不写别人配置：

| 项 | 落点 | 实际做法 | 为什么这样做 |
|---|---|---|---|
| 前台保护 | `IdleScan.ps1:461` | `if ($p.Pid -eq $fgPid) { skip }` 已存在，实测确认生效 | 不是新做——原来就有，只是没写进文档；补记，避免后人再实现一遍 |
| 自身让路 | `NotchMon.cpp` 的 `WM_TIMER`(w==4) | 整段 `IdleSample()` 前把线程降到 `THREAD_PRIORITY_LOWEST`，跑完还原 | 让"采样这一下"排队，而不是把整条 UI 压低；`GetThreadPriority` 记旧值再还原，不猜默认值 |
| 并发提示 | `AgentQueue()` / `AgentStreams()` / `AgentTick()` | 队列用 `PdhAddEnglishCounterW(L"\\System\\Processor Queue Length")`；在算数用 `IdleEnt.lastCpu`（近一档 CPU ≥1% 单核且 WS ≥80 MB）；条件 `队列 > 核数 && 在算 ≥2`，命中后 1 小时最多一次托盘气泡 | 判据只用有实测账的两个量；气泡走 `TrayHintText()` 唯一入口，不复用启动提示的写法 |
| 排除清单 | `tools\nm_exclude.ps1` | 默认 `-List` 只把 7 条候选路径写进 `diag\exclude_list.txt` 并打印现成命令；`-Apply` 才 `Add-MpPreference`，非管理员自己弹一次 UAC（带 `-Elevated` 防循环） | 清单是"人看得见、可复制"的文件；真正写系统必须显式 `-Apply`，不静默 |

**一条被否掉的实现**：本来让"忙的时候把采样从 10 秒拉到 30 秒"。代码写完实测发现两件事，立刻回退——

1. 收益只有 30 ms/10 s（约 0.3% 单核），而 `idle_hist.txt` 的 `interval=10`、`ticksSeen × 10 秒`、"覆盖 2 分钟"这些语义全按 10 秒一档写死，拉长档位等于用判闲精度换 0.3%，不划算。
2. 本机常态就是"忙"：队列实测 9 / 37 / 40（同一时刻 WMI `Win32_PerfFormattedData_PerfOS_System.ProcessorQueueLength` 读数 15 / 8 / 49，量级对得上），在算 15–17 条。档位一拉长，等于平时一直在 30 秒档，历史直接失真。

所以"自身让路"落成**只降优先级、不改档位**。这与 §8.6 的砍掉条件同一个思路：能用实测说清收益的才留，说不清的删。

验证（可复现）：

```
# 首拍判据进 guard.log，一次运行只写一行
Select-String -Path diag\guard.log -Pattern 'agent |' | Select-Object -Last 3
# 期望：agent | 首拍：队列=… 核=8 在算=… → 并发（只提示，不加工）/ 清闲

# 采样节奏没被改动：idle_hist.txt 仍然 10 秒一刷
(Get-Item idle_hist.txt).LastWriteTime

# 清单只列不写
powershell -NoProfile -ExecutionPolicy Bypass -File tools\nm_exclude.ps1
```

代码体量：`NotchMon.cpp` +89 行（5,500 → 5,589），预算按 §4 同步改为 5,600；新增 `tools\nm_exclude.ps1`（一个工具一个文件，不进主 .cpp）。