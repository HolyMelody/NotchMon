# NotchMon 文献诊断报告：为什么“它在与不在都一样”

日期：2026-12-26（Asia/Shanghai）
范围：Windows 10 19045 / i5-11300H（4 核 8 线程）/ 16 GB / DPI 150% / 插电·平衡电源；单机自用；常驻负载 CPU 80–100%，主力消耗是豆包自身。
方法：先画领域地图，再按地图找一手论文、微软官方文档、厂商技术页与可信评测；只写实际读到的原文要点；本机实测与文献宣称严格分开标注。文献引用编号见 `sources.md`。

## 0. 一页结论（先看这段）

1. **当前这套工具是“观测层”，不是“作用层”。** 它不改变任何调度、优先级、内存或 I/O；而 Windows 本身已经按前台/可见/不可见自动做 QoS 和优先级提升。因此“点不点、开不开，体验一样”不是意外，是设计上的必然。目前没有找到直接针对“桌面性能 HUD”的随机对照试验；但通知疲劳、自我追踪、性能归因三组研究都指向同一结论：**只给信息、不给可执行动作，不会改变结果，而且信息越频繁越会被忽略。** [S07][S10][S11][S12][S13][S14]

2. **“谁在吃 CPU”不是因果归因。** 学术界做干扰归因需要“受害者指标 + 基线 + 同一任务多实例对比 + 跨时间相关”（CPI² 用 CPI 与请求延迟相关 0.97，并用在线互相关找 antagonist）；我们只是单机某一秒的 top-N 快照，没有前台受害者指标，也没有基线。它最多能回答“谁的资源数字最大”，不能回答“谁让你卡”。[S01][S02][S03]

3. **时间尺度对不上。** 用户感到“卡”的尺度在 10–100 ms（拖动 >25 ms 变差、按钮 >100 ms 明显变差、触摸系统常见延迟 50–200 ms）；Web/交互界的响应预算是 100 ms、帧预算 16 ms。我们的卡片 2 秒采样、正常 2–3 秒出结果，高负载实测 31 秒；15 秒自动消失。它不可能出现在“卡的那一下”。[S04][S05][S06]

4. **这台机上，“后台让路”没有明确可施力的对象。** 2026-12-26 复查：前台窗口是 `豆包`（`Doubao.exe` pid 2348），3 秒窗口里 CPU 占用最高的也是 `Doubao.exe`（pid 3268，单核 25.2%；列出的多个 Doubao 进程合计约 45%，采样期间本代理自己的 pwsh 也占约 26%，仅作方向参考）。给豆包降优先级会直接拖慢用户正在用的应用；把豆包排除在前台之外，又等于什么也没让路。微软官方明确写着：EcoQoS 不应给“性能关键或前台体验”使用。[S15][S28]

5. **Q4 判定：在当前“单机自用 + 资深工程师 + CPU 常年 80–100% + 主力消耗是豆包自己”的场景里，本工具没有不可替代的价值。** 文献不支持继续加码；建议**停止“优化/归因/常驻监控”这条产品线，降级为按需只读诊断卡（用户主动点才出现）或直接归档**。若用户确实遇到可复现的卡顿，正确工具是 WPR/WPA 或 LatencyMon 这类 ETW/内核级工具，而不是继续在用户态快照上加指标。[S25][S30][S31]

6. **今晚是否动手：不动代码、不部署新版本。** 原因不是“做不动”，而是文献证据指向“停止加码”。如果只做一件降噪的事，最小补丁是把压力雷达的条带/卡片提示关掉（只留日志），见 §6；但这只能减少打扰，不能把“没用”变成“有用”，所以留给你决定是否要保留这颗条。

---

## 1. 领域地图（先画图，再定检索词）

我没有拿现成关键词做验证式检索，而是先把问题拆成五块，再从每块找原始文献/官方页：

| 块 | 要回答的问题 | 主要来源类型 |
|---|---|---|
| **A. OS 性能干扰与尾延迟** | 多任务共跑为什么会卡？“资源占用高”与“体验差”之间缺了什么？ | EuroSys / SC / NSDI 等系统论文 |
| **B. Windows 调度、QoS、内存与观测机制** | Windows 已经自动做了什么？哪些 API 真的能改？Win10 19045 上能用什么？测“卡”需要什么层？ | Microsoft Learn、微软性能团队博客、Sysinternals、Resplendence/Bitsum 技术页 |
| **C. 用户感知性能（HCI/人因）** | “卡”的客观尺度是多少？响应时间、帧、输入延迟、主观阈值如何对应？ | CHI / ACM Computing Surveys / 工业性能模型 |
| **D. 常驻监控、通知与自我追踪** | 一直显示数字/偶尔弹提示，用户会因此行动吗？什么情况下会变成噪声？ | CHI / UbiComp / CSCW / BMC 医学信息学 |
| **E. 反面与质疑证据** | 有没有证据说明“清内存/优化器”本身有害？ | Russinovich、厂商文档、第三方评测 |

检索后，实际读到的证据按这五块列出。

---

## 2. 逐条证据（出处 + 原文要点 + 对我们系统的含义）

### A. OS 性能干扰与尾延迟

**[S01] Leverich & Kozyrakis, EuroSys 2014, “Reconciling High Server Utilization and Sub-millisecond Quality-of-Service”.**
- 原文要点：共置（co-location）导致 QoS 退化来自三类：共享缓存/内存等排队延迟、时间片共享 CPU 的调度延迟、线程负载不均；只看平均延迟不够，必须看 tail latency（p95/p99）；Linux CFS 在“低延迟 + 公平共享”上不够好。
- 对我们：CPU 100% 不是“卡”的充分条件；“谁吃得多”也不等于“谁造成了延迟”。我们既不测尾延迟，也不测调度等待。

**[S02] Zhang et al., EuroSys 2013, “CPI²: CPU performance isolation for shared compute clusters”.**
- 原文要点：用硬件性能计数器取 CPI（cycles per instruction）识别 victim 和 antagonist；搜索 leaf 任务的 CPI 与请求延迟相关系数 0.97，与 batch IPS 相关 0.97；CPI 是 symptom 而非 root cause，但治症状可恢复性能；测量开销 <0.1%；需要在同 job 的多任务间学基线和离群，再在线互相关找 antagonist。
- 对我们：真正的归因需要“受害者性能指标 + 基线 + 多实例/多时段相关”。我们的 `nm.exe whoeats` 是整机 top-N，没有 victim、没有基线、没有相关，不能叫归因。

**[S03] Kambadur et al., SC 2012, “Measuring Interference Between Live Datacenter Applications”.**
- 原文要点：live 环境测干扰有八类复杂性（高核数、异构应用、应用边界模糊、输入不可预测、平台异构、无已知最优基线、测量能力受限、组织策略）；Google 1000 台 12 核机器、1102 个应用，机器一半时间同时跑 ≥5 个应用，成对实验只覆盖约 20% 的场景；测量开销应远低于 1%。
- 对我们：单机上“按进程快照排行”很难可靠指出谁害了谁；而且我们的采样/绘制本身在 100% CPU 下会被饿（见 §3 Q1）。

### B. Windows 官方机制与观测能力

**[S14] Microsoft Learn, “Quality of Service”.**
- 原文要点：QoS 只影响核心选择与电源管理，线程调度优先级仍是主指标；In Focus/可见/不可见窗口分别由系统推断为 High/Medium/Low；播放音频的进程为 High；系统会用启发式推断 QoS。Eco 级别为 Windows 11 起。
- 对我们：条带显示的前台/后台状态，系统本来就在管；我们没有给系统任何新信息。

**[S15] Microsoft Learn, “SetProcessInformation”.**
- 原文要点：`ProcessMemoryPriority` 只影响工作集修剪顺序；`ProcessPowerThrottling` 的 `PROCESS_POWER_THROTTLING_EXECUTION_SPEED` 使进程归为 EcoQoS，系统尝试降频或用能效核；“EcoQoS should be used when the work is not contributing to the foreground user experience… should not be used for performance critical or foreground user experiences”；Windows 11 之前 EcoQoS 级别不存在，进程只标记为 LowQoS。
- 对我们：给豆包（用户正在交互的前台）一刀切 EcoQoS 违反官方边界；Win10 19045 只有 LowQoS 语义，不能套 Win11 效果。

**[S16] Microsoft Learn, “SetThreadInformation”.**
- 原文要点：线程级 `ThreadPowerThrottling` 同样把线程标为 EcoQoS；Win11 前为 LowQoS；EcoQoS 不应用于性能关键/前台体验。
- 对我们：即便只降豆包的计算线程，如果那是生成回答/渲染界面的线程，也会直接变慢；无法靠线程名可靠区分“后台”。

**[S17] Microsoft Learn, “MEMORY_PRIORITY_INFORMATION”.**
- 原文要点：内存优先级只决定工作集修剪时哪页先被修剪（LOW=2，NORMAL=5），是内存管理器的提示，不是“释放内存”。
- 对我们：把内存优先级包装成“优化”仍是误读；它只在内存压力下间接影响换页顺序，且可能让目标应用更容易缺页。

**[S18] Microsoft Learn, “SetProcessWorkingSetSizeEx”.**
- 原文要点：把 min/max 都设为 `(SIZE_T)-1` 会“remove as many pages as possible from the working set”；`EmptyWorkingSet` 也可达到同样目的；增大工作集则可能挤占其他应用物理内存。
- 对我们：裁剪工作集就是制造后续缺页；这与 Russinovich 20 多年前批评的 RAM optimizer 是同一机制。

**[S19] Microsoft Learn, “EmptyWorkingSet”.**
- 原文要点：从指定进程工作集移除尽可能多的页。
- 对我们：同上；任何“点了内存数字变小”的路径都应视为回到被证伪的老路。

**[S20] Microsoft Learn, “Scheduling Priorities”.**
- 原文要点：线程优先级 0–31；Windows 按最高优先级的就绪线程轮转时间片，高优先级线程一就绪就抢占低优先级；默认 Normal；监控/周期刷新显示的进程应使用 `IDLE_PRIORITY_CLASS`；`HIGH_PRIORITY_CLASS` 要极其小心，`REALTIME_PRIORITY_CLASS` 几乎不应使用。
- 对我们：降低后台优先级确实能改变调度结果；但提高前台优先级不安全。微软自己建议“监控/周期刷新显示的进程”用 Idle 优先级——我们的条带反而是 Normal，且在高负载下被饿，说明它既没帮上忙还在添乱。

**[S21] Microsoft Learn, “Job Objects”.**
- 原文要点：进程一旦关联到 Job，关联不能解除；子进程默认继承；Job 的限制会覆盖进程自身的优先级/工作集请求。
- 对我们：用 Job 给已运行的用户进程做 CPU 限制会改变其运行环境，和浏览器沙箱/现有 Job 有冲突风险；不适合作为“一键优化”。

**[S22] Microsoft Learn, “JOBOBJECT_CPU_RATE_CONTROL_INFORMATION”.**
- 原文要点：`HARD_CAP` 到配额后，Job 内线程到下一调度间隔都不能运行；`WEIGHT_BASED` 权重 1–9；`MIN_MAX_RATE`；设置作用于 Job 及子 Job；Remote Desktop DFSS 下不可用。
- 对我们：硬上限会造成明显的暂停式延迟，尤其对交互进程；风险高于收益。

**[S23] Microsoft DevBlogs, Claton Hendricks, 2022-02-16, “Reduce Process Interference with Task Manager Efficiency Mode”.**
- 原文要点：Efficiency mode = (a) 把进程 base priority 降到 Low + (b) 设 QoS 为 EcoQoS；在“每核一个 normal 优先级线程 100% 忙”的合成负载下，Word Launch / Edge Launch / Task Manager Launch / Start Menu Open 完成时间改善 **52% / 49% / 76% / 14%**（区间 14–76%）；这是 Windows 11 Task Manager 功能，且提示核心系统进程会灰掉。
- 对我们：这是“后台让路”最直接的正面量级证据，但条件是**后台进程**、合成饱和、Win11；我们的主要负载是前台豆包本身，不能直接套用。

**[S24] Windows Insider Blog, Bill Karagounis, 2017-04-18, “Introducing Power Throttling”.**
- 原文要点：Power Throttling 让后台工作跑在更省电的 CPU 模式；某些最重场景 CPU 功耗节省最高 11%；系统会识别前台应用、播放音乐等“重要工作”；**插电时 power throttling 不生效**（“power throttling does not apply when plugged in”）；可用 Battery 设置对单个应用 opt out。
- 对我们：这台机是插电 + 平衡电源，官方 2017 文档说自动 Power Throttling 在插电时不生效；Win10 19045 上显式 `EXECUTION_SPEED` 最多是 LowQoS 标记，不能拿 Win11 EcoQoS 的收益来预期。

**[S25] Microsoft Learn, “CPU 分析”（Windows Performance Analyzer）.**
- 原文要点：CPU Usage (Sampled) 是 1 ms 采样，**不记录样本之间发生的短活动，短 DPC/ISR 在该图里表示不好**；CPU Usage (Precise) 基于上下文切换事件，能给出 `Waits (us)` / `Ready (us)` 等字段（线程换出→就绪→换入）；线程状态分 Running / Ready / Waiting，只有用户等待线程完成时状态才重要；DPC 优先级高于任何线程，执行 DPC/ISR 时该处理器不能跑线程。
- 对我们：要测“卡”，需要 ETW 的上下文切换与 DPC/ISR 事件；我们现有 `NtQuerySystemInformation`/`GetSystemTimes` 这种用户态快照采不到这些。

**[S26] Microsoft Learn, “Common In-Depth Analysis Issues”.**
- 原文要点：高 CPU 使用可导致 UI 无响应、音视频 glitch；处理延迟分为 CPU use、**Starvation**（线程已就绪但被其他线程阻止运行）、**Preemption**（被更高优先级线程抢占）、Sleep；WPA 能列出被延迟/被阻塞的线程与阻塞它的线程及调用栈。
- 对我们：用户感受到的“卡”通常是 starvation/preemption 的毫秒级事件，不是 2 秒平均 CPU 百分比。

**[S27] Microsoft Learn, “Record and display TraceLogging events”（WPR 示例）.**
- 原文要点：用 WPR 从**提权（以管理员身份运行）**命令提示符启动捕获。
- 对我们：ETW/内核 trace 需要管理员权限；当前 PowerShell 非提权，NotchMon 是提权进程，但用户态监控进程不应默认开 ETW 常驻（开销、权限、隐私）。

**[S28] Microsoft Learn, “Windows ML efficiency tips”, 2026-08-17.**
- 原文要点：再次确认 EcoQoS 只用于“不贡献前台体验”的后台推理；不建议给前台/延迟敏感推理；可用 `GetProcessInformation` 验证状态；内存压力时降低 idle session 的内存优先级。
- 对我们：给“整个 Doubao.exe”设 EcoQoS 的反噬风险是官方明示的。

**[S29] Microsoft Learn, “QueryThreadCycleTime”.**
- 原文要点：返回线程使用的 CPU 时钟周期（用户+内核），但**不要试图把周期换算成经过时间**，因为不同 CPU 的计时器频率行为不同；用 Thread32First/Next 枚举线程。
- 对我们：即便拿到线程周期，也只能做相对忙闲/CPI 的粗代理，拿不到 ready wait，也不能当延迟时间。

**[S30] Resplendence, “LatencyMon — Technical Information”.**
- 原文要点：用 kernel logger session（ETW）+ 内核驱动解析驱动地址并安装内核定时器；测量 SMI/CPU stalls 会紧循环读性能计数器；会在测量过程中执行 DPC，影响 “total time spent in DPCs”；会把系统时钟 timer resolution 临时降到 1ms。
- 对我们：真测 DPC/ISR/硬缺页需要 ETW + 内核驱动，且测量本身会扰动系统；这不是我们当前这个 32MB 用户态托盘程序能“顺手”具备的能力。

**[S31] Resplendence, “Using LatencyMon”.**
- 原文要点：DPC/ISR 全部 <2000 µs 判“适合实时音频”，2000–4000 µs 为 doubtful，>4000 µs 为 unsuitable（作者称阈值是 arbitrary）；硬缺页常成组出现、线程会挂起直到页故障解决；线程争用/CPU 过载/驱动 bug 都可能导致音频 dropout。
- 对我们：LatencyMon 的“卡”指标是 DPC/ISR/硬缺页解决时间，不是整机 CPU%。我们的四维榜里只有“硬缺页次数/秒”，没有“解决时间”，也没有“哪个驱动 DPC 长”。

**[S32] Bitsum, “ProBalance in Process Lasso: How It Keeps Windows Responsive”（厂商页）.**
- 原文要点：ProBalance 动态、临时、小幅降低“问题后台进程”的优先级类（默认降到 Below Normal），**默认永不碰前台进程**；默认不碰已自设非 Normal 优先级的进程；厂商的 CPUEater 演示和 Betanews 2015 评测（48 线程 CPUEater 下 Chrome 30–40 秒 → <1 秒）作为效果证据；网页也引用“Pro Tip：不要把重要进程设 High/Real-Time，通常无效且添乱”。
- 对我们：工业界确实有“只降后台、可还原”的产品；但其证据是合成/极端演示，且明确排除前台。若主力消耗就是前台豆包，这个机制没有安全目标。

**[S33] Mark Russinovich, “The Memory-Optimization Hoax”, IT Pro, 2003-12-29.**
- 原文要点：RAM optimizer 最轻无效果、最坏严重降性能；`Available` 包含 standby + zeroed + free；优化器先分配大量内存制造缺页，把其他进程的代码/数据挤出 working set，随后访问要重新读盘；Windows 会自动修剪空闲进程工作集；他称其为 fraudware，并说没见过一个 RAM optimizer 兑现宣传。
- 对我们：清待机/清内存路线已被文献与 R8/R9 实测双重证伪，不能回头。

**[S34] Microsoft Learn, “Process Explorer v17.22”, 2026-12-09.**
- 原文要点：Process Explorer 用于看进程打开的句柄、加载的 DLL、哪些进程打开了某文件/目录。
- 对我们：资深工程师已有 Task Manager/Process Explorer/Resource Monitor 看“谁是资源大户”；我们的“四维榜”没有超出这些现成工具。

**[S35] Microsoft Learn, “What's new in Windows 11 IoT Enterprise, version 23H2”.**
- 原文要点：Task Manager 的 efficiency mode 列为 Windows 11 22H2 的新增功能（“Added an efficiency mode that allows you to limit the resource usage of a process”）。
- 对我们：Task Manager 效率模式是 Win11 22H2 起的功能；Win10 19045 上不存在这个入口，不能假设用户能在任务管理器里一键让路。

### C. 用户感知性能（HCI/人因）

**[S04] Shneiderman, ACM Computing Surveys 1984, “Response Time and Display Rate in Human Performance with Computers”.**
- 原文要点：频繁用户偏好 <1 s 响应；>15 s 通常损害生产率与满意度；0.1–0.5 s 的打字延迟已让熟练/非熟练打字员变慢且错误增加；响应时间越短生产率越高但过短也可能增加错误；响应可变性重要。
- 对我们：我们卡片的 2–3 s（高负载 31 s）远超“即时响应”档；用户不会等一个 15 秒的卡片来理解刚才的卡顿。

**[S05] Deber et al., CHI 2015, “How Much Faster is Fast Enough? User Perception of Latency & Latency Improvements in Direct and Indirect Touch”.**
- 原文要点：商用触摸系统延迟 50–200 ms；直接操作拖动可感知低至 6 ms；Jota 等发现拖动 >25 ms 性能受影响、点击 <24 ms 难感知；Kaaresoja 等按钮视觉感知阈值 85 ms、>100 ms 质量显著下降；Anderson 等 >580 ms 被用户判为不可接受。
- 对我们：“卡”的尺度是毫秒到百毫秒；我们的监控采样（1–2 s）连一个数量级都不够。

**[S06] web.dev, “RAIL 模型”（Google 官方性能模型，更新 2020-06-10）.**
- 原文要点：0–16 ms 每帧（60 fps）；0–100 ms 内响应用户操作会感觉即时；100–1000 ms 任务自然推进；>1 s 失去注意力；>10 s 沮丧/可能放弃；响应目标 100 ms 内、动画每帧 10 ms 生成。
- 对我们：用“即时感 100 ms / 帧 16 ms”当尺子，我们连“卡顿瞬间的采样”都做不到，更别说给出可行动的因果。

**[S36] Dinda et al., ExpCS 2007, “The User In Experimental Computer Systems Research”.**
- 原文要点：在受控 CPU/磁盘/内存争用实验中让 33 名用户在用 Word/PowerPoint/浏览器/游戏时按“不适按钮”；**用户对资源争用的不适阈值差异极大，且应用与用户是两个主导因素**；作者结论是“用户满意度极难用代理指标测量”，系统研究应纳入用户研究并直接利用用户反馈；文献给出四条原则：用户差异、用户指定性能指标、用户-系统界面、学习。
- 对我们：我们不能用“CPU 100% / 内存 84% / 可用 2.6GB”代替“用户是否不适”；同一台机、同一个用户在不同任务（写代码/看视频/豆包生成）下的阈值也不同。要判断“让路”是否值得，只能做真实任务上的用户对照，而不是合成基准或资源阈值。

**[S37] Cheng & Lindlbauer, CHI 2025, “Sensing Noticeability in Ambient Information Environments”.**
- 原文要点：12 名用户、98 小时办公环境研究；在用户做知识工作的同时，环境显示器每 5–10 分钟给一次周边通知；结果：用户是否注意到周边通知高度依赖其参与度/注视；用注视+参与度分类“是否注意到” AUC=0.81（不用参与度 AUC=0.76）；作者指出周边通知在用户高度投入（如编程）时可能完全不被注意。
- 对我们：任务栏条带是典型的“周边显示”；用户专注工作时，条带上的数字/变色很可能根本没进入注意。也就是说，我们的“常驻可见”≠“用户看见”，更≠“用户行动”。

### D. 常驻监控、通知与自我追踪

**[S07] Iqbal & Horvitz, CHI 2010, “Notifications and Awareness: A Field Study of Alert Usage and Preferences”.**
- 原文要点：20 名用户两周；平均 3 封邮件通知/小时；**仅 26.2% 的通知导致立即切换**；用户把通知视为“被动 awareness”而非切换触发器；关闭通知后 Outlook 访问率整体无显著变化（12 人降、8 人升）；用户承认通知干扰但重视 awareness。
- 对我们：告知不等于行动；大部分提醒不会让用户切换任务。我们的“内存真紧张”提示没有绑定任何动作，预期只会被无视。

**[S08] Adamczyk & Bailey, CHI 2004, “If Not Now, When? The Effects of Interruption at Different Moments Within Task Execution”.**
- 原文要点：16 名被试；在任务最佳时刻打断相比最差时刻烦恼降低 56%、相比随机降低 43%；尊重感相比最差 +43%、相比随机 +27%。
- 对我们：提示时机比提示内容更重要；常驻条带/频繁闪卡片与“最佳时刻”无关，反而在最差时刻（用户正忙/正卡）出现。

**[S09] Fitz, Kushlev et al., Computers in Human Behavior 2019, “Batching smartphone notifications can improve well-being”.**
- 原文要点：N=237 的随机对照试验；把通知按每天 3 次批量投递，相比默认，用户更专注、更高效、情绪更好、更有控制感、压力更低、更少被通知打断；完全关闭通知反而带来更高焦虑/FoMO。
- 对我们：不是“越静默越好”，而是“可预期、低频、批量”优于随机/常驻刷屏。若保留任何提示，应该做成用户主动拉取的摘要，而不是每秒轮询自动弹。

**[S10] Epstein et al., UbiComp 2015, “A Lived Informatics Model of Personal Informatics”.**
- 原文要点：105/99/83 名过去/现在追踪者 + 22 次访谈；模型含 collection / integration / reflection / action，以及 lapsing 与 resume；有人出于好奇追踪、**从不据此行动**；追踪成本、工具不契合、失去兴趣都会导致停用。
- 对我们：只“收集+展示”不进入 action 的工具，用户会因好奇用一阵，然后停用；这正对应“在与不在一样”。

**[S11] Lazar et al., UbiComp 2015, “Why We Use and Abandon Smart Devices”.**
- 原文要点：17 名参与者两个月后访谈；弃用原因包括设备不符合自我认知、**数据被认为没用**、维护成本不可管理；使用原因包括形成习惯、有用、满足好奇、抱有潜在收益的希望。
- 对我们：当数据“没用/不导向行动”时，弃用是理性结果；继续加功能不会改变这一点。

**[S12] Epstein et al., CHI 2016, “Beyond Abandonment to Next Steps: Understanding and Designing for Life after Personal Informatics Tool Use”.**
- 原文要点：193 份问卷 + 12 次访谈；六类停用原因中含“**learned enough**”（已经了解够了，不需要继续追踪）；不少人在停用后“no major effect”，甚至想不起来用过。
- 对我们：用户是资深工程师，早就知道“豆包/杀软/编译器吃 CPU”；“learned enough”之后，监控不再提供新信息——这是“在与不在一样”最直接的行为学解释。

**[S13] Ancker et al., BMC Medical Informatics and Decision Making 2017, “Effects of workload, work complexity, and repeated alerts on alert fatigue in a clinical decision support system”.**
- 原文要点：112 名初级保健临床医生、2010–2013 年 EHR 数据；平均 1/4 药物警报、1/3 临床提醒是同年同患者重复；每多收到 1 条提醒/就诊，接受概率下降 **30%**；重复提醒占比每增加 5 个百分点，接受概率下降 **10%**；新上线提醒未显示随时间脱敏，主要是“重复/低信息量”造成疲劳。
- 对我们：我们的雷达两天触发 176 次点亮 + 176 次回落，且反复是同一类“可用内存低”；按这套证据，重复提示会快速稀释注意力，甚至降低对真正异常的响应。

### E. 反面/质疑证据

- **[S33]** 已列：RAM optimizer 无效甚至有害。
- **[S32]** 厂商页面自己承认“不要把重要进程设 High/Real-Time”，并把 ProBalance 限定为“只降后台、临时、小幅”。这与“清内存/拉高前台优先级”的粗暴做法相反。
- **本机实测（非文献）**：`ui.log` 在 2026-12-26 统计：`radar: memory really tight` 176 次、`radar: memory pressure cleared` 176 次、`taskbar: paint skipped` 1003 次、`slow tickbreak` 4632 次、`slow timer12` 4724 次、`slow sample` 2858 次、`ui: recovered` 29 次。也就是说，监控自身在压力下被频繁拖慢/跳过，且警报在两天内翻转 352 次。这是“测量工具在需要时不可靠 + 警报疲劳”的双重本地证据。

---

## 3. 四问回答

### Q1 为什么现在这套（条带看数字 + 点一下给谁在吃）在文献上几乎必然“在与不在一样”？

**没有找到直接针对“桌面常驻性能 HUD”的 Randomised Controlled Trial；我不把间接证据说成直接证明。** 但五组证据合起来足以解释这个结果：

1. **它只观测、不作用。** 文献里的“有效干预”都改变了调度/优先级/内存行为（[S23] 降后台优先级、[S32] ProBalance 临时降优先级）；我们的卡片只读，安全闸 `NM_MEMORY_ACTIONS_ENABLED=0`，系统状态不变，体验自然不变。Windows 还已经自动按前台/可见/不可见做 QoS 推断（[S14]），我们连“告诉系统谁更重要”都没做。
2. **信息冗余，不提供新决策。** 整机 CPU/内存 + 进程 top-N 与任务管理器/Process Explorer 同源同量级（[S34]）；用户是资深工程师，且“主力消耗是豆包自己”这个事实早已知道。按自我追踪文献，到了“learned enough”阶段，继续展示同一信息不会带来新行动（[S12]）；单纯收集/展示而不进入 action，工具会被放弃（[S10][S11]）。
3. **“谁在吃”不是因果归因。** CPI² 要 victim 指标、基线、跨时间相关（[S02]）；live 干扰存在多应用、动态、多资源耦合（[S03]）；尾延迟来自排队、调度、负载不均（[S01]）。我们的 top-N 是某一秒的单机快照，没有前台受害者指标，无法区分“共生共跑”与“真正致卡者”。尤其像豆包这种多进程应用，最大 CPU 进程可能就是当前前台窗口的浏览器/渲染进程，归因会直接指错。
4. **时间尺度错。** 卡顿感知在 10–100 ms 级（[S04][S05][S06]）；我们的卡片 2 秒采样、2–3 秒出结果（高负载 31 秒）、15 秒自收。它出现在“卡完之后”，不是“卡的时候”；用户不会为一次几十毫秒的卡顿等 15 秒看榜。
5. **提示越多越被忽略。** 通知只有约 26% 引发立即切换（[S07]）；重复低信息量提醒的接受率按 30%/10% 下降（[S13]）；两天 176 次翻转的雷达正是典型“重复低信息量警报”。而且工具自己的 UI 线程在压力下被饿（4632 次 slow tickbreak、1003 次 paint skipped），在最需要它的时候最不可靠。

结论：**“在与不在一样”不是实现 bug，而是“只读观测层 + 冗余信息 + 非因果快照 + 时间尺度错位 + 无行动闭环”共同导致的必然结果。** 要把“观测”变成“有用”，必须补上“可执行的行动”或“用户真正遇到的可复现问题证据”，而不是再加一栏数字。Dinda 等的用户实验进一步说明：用户满意度不能靠 CPU/内存阈值当代理，必须做真实任务上的用户对照（[S36]）；而周边显示在用户专注时可能根本没被注意到（[S37]），“常驻可见”不等于“进入注意”。

### Q2 学术界/工业界怎么测量“用户感觉卡”？这台机实际能采什么、采不到什么？

**学术界/工业界的“卡”不是单一数字，而是分层的：**

- **用户层**：任务完成时间、响应时间、输入到显示延迟、帧时间/掉帧、主观评分、是否愿意继续等。阈值参考：<100 ms 即时、100–1000 ms 可接受连续感、>1 s 失注意、>10 s 放弃（[S06]）；触摸拖动/点击感知在 6–25 ms 级（[S05]）；键盘打字 0.1–0.5 s 已影响速度和错误（[S04]）。
- **OS/调度层**：ready wait（线程就绪到真正运行）、starvation、preemption、DPC/ISR 执行时间、硬缺页解决时间、磁盘队列、CPU P-state/频率、饥饿的 UI 线程（[S25][S26][S30][S31]）。
- **干扰归因层**：CPI（cycles per instruction）与请求延迟的相关、按 job/任务基线找 outlier、在线互相关找 antagonist（[S02]）；tail latency p95/p99（[S01]）。
- **用户研究层**：Dinda 等直接让 33 名用户在使用 Word/PowerPoint/浏览器/游戏时逐步加大 CPU/磁盘/内存争用，直到用户按“不适按钮”；结果显示用户阈值差异极大，用户满意度不能用单纯资源指标代理，必须做真实任务上的用户研究（[S36]）。这意味着**即使我们在本机测到了 ready/DPC，也仍要回到用户任务上验证**。

**这台机（Win10 19045, i5-11300H 4C8T, 16GB, DPI 150%, 插电）现有 NotchMon 能采到的：**

| 类型 | 现有能力 | 来源/限制 |
|---|---|---|
| 整机 CPU | 用户/内核/空闲时间，推算整机 % | `GetSystemTimes`/`NtQuerySystemInformation`；约 1 s 粒度 |
| 内存 | 总/可用/commit/commit limit/待机/空闲/分页池/非分页池 | `GlobalMemoryStatusEx` + `NtQuerySystemInformation`；只读 |
| 进程 | 每进程 CPU 时间增量、工作集、私有字节、读写字节、硬缺页计数增量 | `NtQuerySystemInformation(SystemProcessInformation)`；top-N 快照 |
| 温度/频率 | 封装温度、倍频/频率（Tjmax 0x1A2、0x1B1、0xCE、0x198） | `NotchMonSens.exe` 经 PawnIO + IntelMSR.bin 只读 MSR；共享内存 `Local\NotchMonSens_v1` |
| 窗口/输入 | 前台窗口、窗口显示、低层鼠标 down/up 时间戳（Response A2 的 `SetWinEventHook`）；可做 `WM_NULL` 消息泵探针 | 只能测“事件送达/消息泵往返”，不是首帧可见/任务完成延迟；现有文档已明确这一点 |
| 线程 | 可用 `QueryThreadCycleTime` 读每线程 CPU 周期（用户+内核），但官方说**不要换算成经过时间**（[S29]） | 只能做相对忙闲/粗 CPI 代理；拿不到 ready wait |

**现有工具采不到、需要 ETW/内核/硬件计数器的：**

| 指标 | 为什么采不到 | 需要什么 |
|---|---|---|
| 线程 ready wait / starvation / preemption 时长 | 需要上下文切换事件（换出→就绪→换入） | ETW kernel 调度事件（WPA CPU Usage Precise 的 Wait/Ready，[S25][S26]） |
| DPC/ISR 执行时间、哪个驱动 | 需要内核 ETW 与驱动符号；采样法会漏掉短 DPC/ISR（[S25]） | ETW kernel logger，通常管理员权限（[S27]）；LatencyMon 还要内核驱动并会把 timer resolution 降到 1ms（[S30]） |
| 硬缺页“解决时间”（而不仅是次数） | 现有快照只有计数；不知道每个故障阻塞了哪个线程多久 | ETW 页故障/磁盘 I/O 事件，或内核计数器；LatencyMon 报告 resolution time（[S31]） |
| 输入到光子/显示首帧（D3） | 需要显示管线/帧通道或高速相机 | 独立帧捕获/ETW 图形事件/外部设备；`WM_PAINT`/`WM_NULL` 不能证明 DWM 合成了一帧（现有 Response A2 文档已确认） |
| CPI / 缓存/内存总线干扰 | 需要硬件性能计数器（如 `CPU_CLK_UNHALTED.REF` / `INSTRUCTIONS_RETIRED`） | 性能计数器/内核/特权接口；CPI² 用 cgroup + perf_event，开销 <0.1%（[S02]）；普通用户态读不到 |
| 磁盘队列/控制器延迟 | 现有只有系统读写字节数/秒 | 性能计数器/ETW；需要设备层 |

**Win10 19045 的特殊限制：**
- Win11 的 Task Manager Efficiency Mode（Low 优先级 + EcoQoS）是 22H2 起的功能（[S35]）；Win10 没有该 UI。
- Win10 上 `PROCESS_POWER_THROTTLING_EXECUTION_SPEED` 只标 LowQoS，不是 Win11 EcoQoS（[S15]）；2017 官方 Power Throttling 文档说插电时不生效（[S24]）。所以本机插电状态下，EcoQoS 的收益很可能接近 0；如果有效果，更可能来自降低优先级类。
- 要常驻采 ETW，需要管理员权限与内核会话，且测量自身会扰动（LatencyMon 自己执行 DPC、改 timer resolution，[S30]）。在当前 100% CPU 的机器上，常驻 ETW 不是“低占用”方案；WPR 适合短时抓取（比如用户报告卡顿后抓 10–30 秒），不是常驻。

### Q3 哪些机制能真正改善前台体验，且可逆、不改系统设置、无风险？量级与风险？

按证据强度列：

1. **降低“真正后台”重 CPU 进程的优先级类（Below Normal / Idle），临时、可还原。**
   - 证据：[S23] 微软在合成饱和负载下测得前台启动/开始菜单完成时间改善 14–76%（Word 52%、Edge 49%、Task Manager 76%、开始菜单 14%）；[S32] Process Lasso ProBalance 厂商称默认只降后台、不碰前台，临时 Below Normal；本机 2026-12-25 的 ABBA 10 对合成实验（8 个 dummy 忙循环 + 主机本身接近满载）显示探测线程唤醒额外延迟 263.77→90.60 ms（−63.3%）、1.5M 计算块 37.52→18.50 ms（−49.2%），10/10 对更好（本机实测，非文献）。
   - 量级：合成饱和下是“几十个百分点”；真实桌面、非饱和时收益未知，可能很小。
   - 风险：只能作用于**非前台、非系统、非音频、非安全**的进程；如果误伤用户正在用的应用（比如豆包），会直接变慢；降低整个进程会影响它的 UI 线程/工作线程，可能导致卡顿或死锁（高优先级线程等低优先级线程时，官方要求用阻塞等待避免优先级反转，[S20]）。可逆：保存原优先级，退出/按钮还原；但进程若重启或自行改优先级，需重新确认。不改系统设置，安全闸保持 0。
   - **在本机场景的判定**：不可用。前台是豆包，最大消耗也是豆包（见 §0.4）。排除前台后，没有明显“后台大户”可降；不排除前台，就会拖慢用户正在用的东西。

2. **EcoQoS / Power Throttling（`PROCESS_POWER_THROTTLING_EXECUTION_SPEED`）。**
   - 证据：微软官方将其定位为“不贡献前台体验”的后台工作；Win11 前只是 LowQoS；插电不自动生效（[S15][S24][S28]）；2022 年 Efficiency Mode 的 14–76% 是“Low 优先级 + EcoQoS”的组合，不能单独归因给 EcoQoS（[S23]）。
   - 量级：2017 文档的 11% 是**CPU 功耗**节省，不是响应提升；插电/平衡电源下可能无感。本机 2026-12-25 的 ABBA 实验里，`BELOW_NORMAL` 与 `EcoQoS` 是同时设置的，未分离；结合 Win10 19045 只标 LowQoS、2017 官方称插电不生效，63% 更可能主要来自优先级类下降，不能把功劳归给 EcoQoS。
   - 风险：前台/延迟敏感应用被降频会反噬（官方明示，[S15][S28]）；Win10 19045 上语义不完整，不应作为“优化”卖点。

3. **Job Object CPU rate control（HARD_CAP / WEIGHT_BASED / MIN_MAX_RATE）。**
   - 证据：[S21][S22]；可以硬限制/权重调度；但 Job 关联不可解除、子进程默认继承、与现有 Job/沙箱可能冲突；HARD_CAP 到限额后整个 Job 的线程等到下一调度间隔。
   - 风险：高。会让被限进程出现“停一下再跑”的节奏，交互应用可能明显卡顿；不适合对已运行的用户进程使用。

4. **Memory Priority（`ProcessMemoryPriority`）与工作集修剪（`SetProcessWorkingSetSizeEx` / `EmptyWorkingSet`）。**
   - 证据：[S17][S18][S19][S33]；内存优先级只影响修剪顺序，不立即释放；工作集修剪会制造后续缺页。
   - 判断：**不是“优化”，不应回到清内存老路**。若只是给后台进程设低内存优先级，可能在内存紧张时让它先被换出、减少对前台缓存的挤压；但收益取决于内存压力与访问模式，官方没有给出响应改善数字；风险是目标应用后续访问变慢。对本机 16GB/commit 84% 情况，不能宣称会“变快”。

5. **提高前台进程优先级（HIGH/REALTIME）或 MMCSS 音频优先级。**
   - 证据：[S20] 对 HIGH 要极其小心，REALTIME 几乎不应使用；会饿死系统线程/输入/磁盘刷新；[S32] 厂商也反对把重要进程设 High/RealTime。
   - 判断：不安全，不采用。

6. **让监控自身退出/降级（最安全、但不算“优化”）。**
   - 证据：[S20] 明确建议“监控或周期刷新显示的进程”使用 `IDLE_PRIORITY_CLASS`；我们的条带/采样在 100% CPU 下已出现大量 `slow tickbreak`/`paint skipped`，说明它既是干扰源又被干扰。
   - 判断：如果保留常驻，至少应把它放进最低可行优先级、减少绘制；但最彻底的是默认不常驻、按需启动。这是“减少自身伤害”，不是“提升前台”。

**小结：** 文献与官方文档支持的正面机制只有一个方向——**只降低真正后台重进程的优先级，且可还原**；它的效果量级在合成饱和下 14–76%，真实场景未知；EcoQoS 在 Win10 19045 + 插电下不可依赖；Job 限流/内存优先级/工作集修剪要么风险高，要么回到被证伪的“清内存”。在这台机上，唯一可安全降优先级的大户恰好是用户正在用的豆包，所以这个方向在 Q4 场景里走不通。

### Q4 在“单机自用、资深工程师、CPU 常年 80–100%、主力消耗是豆包自己”的场景里，这工具做什么才有不可替代价值？还是应当降级/收手？

**明确判定：当前形态没有不可替代的价值；应当停止加码/默认常驻，降级为按需只读诊断卡或归档。**

证据链：

1. **主力消耗是“用户正在使用的应用本身”，不是可牺牲的后台。** 本地实测：前台窗口属于 `Doubao.exe`（pid 2348）；3 秒采样中最大 CPU 进程是 `Doubao.exe`（pid 3268，25.2% 单核），列出的多个 Doubao 进程合计约 45%（采样自身 pwsh 约 26%，仅作方向参考）；工作集前五里 4 个是 Doubao。任何“让路/降优先级”要么打中豆包（伤害用户正在等的回答/界面），要么排除豆包后没有目标（等于没做）。
2. **信息价值已到“learned enough”。** 用户是资深工程师，知道 CPU 高、知道豆包吃 CPU；自我追踪文献显示，用户“学够了”就会停用，且停用后“no major effect”（[S12]）；纯收集展示、无行动闭环的工具会被放弃（[S10][S11]）。我们的卡片重复告诉用户已知事实。
3. **观测本身不可靠且不因果。** `ui.log` 里 4632 次慢 tickbreak、1003 次 paint skipped、29 次卡顿恢复；雷达 176 次点亮/176 次回落；而“卡顿”的毫秒级指标（ready/DPC/ISR/帧）我们采不到（[S25][S26][S30]）。把 top-N 叫“归因”是过度承诺。
4. **文献中的有效机制都不在“再加一个监控条”里。** 要么是后台优先级让路（[S23][S32]），要么是内核级测量/诊断（[S25][S30][S31]）；前者在本机场景无目标，后者不属于现有工具能力，且对资深工程师而言 WPR/LatencyMon 已经存在且更专业。
5. **没有“不可替代”的 niche。** 若用户真遇到间歇性卡顿，最有价值的是“事件发生后可复盘：当时前台是谁、它的 ready wait/DPC/硬缺页解决时间是多少、谁在同时跑”，这需要 ETW/内核 trace；Task Manager/WPR/LatencyMon 已覆盖。我们的用户态快照给不了这个证据。**继续堆“工作集/CPU/IO/硬缺页 top-N”只会更像任务管理器，边际价值递减。**

**如果一定要保留一个最小价值点：**
- 不是“优化”，不是“归因”，而是“**一次性体检卡**”：用户主动点一下，看当前前台进程 + 四维榜 + 一句“你现在用的程序自己就是最大消耗者；没有可安全让路的大户”。它至少能防止误导（让人以为关掉某个后台就能变快）。但这仍然只是诊断辅助，随时可被任务管理器替代；是否值得保留由用户决定。
- 若将来用户能给出可复现的卡顿（比如“切到豆包输入框卡 1 秒”），正确路线是：用 WPR 抓 15 秒 `CPU Usage (Precise)` + `DPC/ISR`（需要管理员），或 LatencyMon 跑 1–2 分钟；若结果显示是某个非前台进程导致的 starvation，再讨论“手动让路”；否则应承认是负载本身/硬件/驱动问题，不是本工具能解的。

---

## 4. 诊断为“系统哪里设计错了”的清单（具体到设计决策）

1. **命名错位：把“观测”叫“优化”。** 入口是「优化」药丸、面板「一键优化」，实际 `DoOptimize()` 只触发只读卡片；用户预期机器变快，实际什么都没变。品牌承诺与行为不一致，是“没用”感受的直接来源。
2. **把“整机读数”当“体验指标”。** 条带显示 CPU/内存/温度/可用；卡片给工作集/CPU/IO/硬缺页。这些都是**资源消费**，不是**用户等待**。真正对应卡顿的是 ready wait、starvation、DPC/ISR、硬缺页解决时间、帧时间（[S25][S26][S31]），这些都不在现有数据里。
3. **把“top-N 快照”叫“归因”。** `nm_diag.h` 用 2 秒窗口求每个进程的 CPU/IO/硬缺页增量，再按维度排序；`Advise()` 直接对第一名给“关掉/先处理”建议。没有前台进程标识、没有基线、没有受害者指标、没有时间相关；`Doubao.exe` 多进程还会把同一应用的不同进程拆开/混淆。与 CPI²/SC'12 的归因定义相差甚远（[S02][S03]）。
4. **时间尺度不匹配。** 2 秒采样、正常 2–3 秒出卡、高负载 31 秒、15 秒自收；而卡顿感知在 10–100 ms（[S04][S05][S06]）。卡片永远滞后于事件，不能作为“刚才卡了一下”的解释。
5. **没有行动闭环，还给出不可执行的建议。** 卡片说“先处理 X：关掉/重启/别清内存”；但主力 X 是用户正在用的豆包，不能关；且安全闸为 0，工具自身不执行任何动作。文献里的有效闭环必须落到 action（[S10][S23][S32]）；只到 reflection 就断了。
6. **压力雷达阈值贴在常态上、无冷却，导致抖动。** `RadarTick()` 用 `commit>=90% || avail<10%` 连续 3 拍（约 3 秒）就点亮，回落也是连续 3 拍；本机常态 commit 75–90%、可用 7–12% 波动，于是两天 176 次点亮/176 次回落。按 [S13] 的重复警报证据，这是主动制造 alert fatigue；按 [S09]，应改成低频、可预期摘要，而不是秒级翻转。
7. **常驻轮询，而不是事件触发/按需。** 条带每秒采样+绘制，雷达每秒判断；用户不需要时它一直在，用户需要时（卡顿瞬间）它没有留下可回看的证据。`ui.log` 里 4632 次 slow tickbreak、1003 次 paint skipped、29 次 recovered 证明它在高负载下自身难保。
8. **监控自身优先级/开销设计矛盾。** 条带 UI 线程是 Normal 优先级，采样线程 1 s 节拍；微软文档建议监控/周期刷新进程用 Idle（[S20]）。我们既没有用低优先级保护自己，也没有在 UI 线程被饿时退化成“只记录不绘制”，导致卡顿时 UI 跳帧/日志刷屏。
9. **验收标准看“工程动作”，不看“用户体验”。** 之前的验收是“条带可见、卡片弹出、ui.log 有 diag card: shown、合成基准 10/10 对更好”；这些只能证明功能存在，不能证明用户任务变快/卡顿减少。缺少真正的前台任务级 A/B（如消息发送到首字、切窗到首帧、打开新会话完成时间）和盲测。
10. **安全闸=0 与“优化”入口长期并存，形成信任透支。** 既然决定不做任何动作，就不应继续用“优化”命名；要么明确叫“看看/诊断”，要么隐藏入口。否则用户每次点都重新确认“它什么都没做”。
11. **雷达的“谁在吃”用 `QuickTopWs`（工作集最大）来回答内存压力，但内存压力可能来自 commit、驱动池或页面文件，不一定是工作集最大者；且只看进程名，不看同一应用的前台/后台/GPU 进程。** 这会把“谁占内存多”误当“谁导致紧张”。
12. **没有“最近一次结果”的持久回看**（卡片 15 秒消失；虽有“上次 HH:MM:SS”旧结果，但用户不点就看不到）；按 [S09] 可预期摘要更有价值，但当前设计是即时弹窗+自动消失，无法在事后复盘。

---

## 5. 结论：继续做什么 / 停做什么 / 判据 / 否定线

### 继续做什么（仅保留最低限度）
- 保留 `nm.exe status` 作为开发/自检只读口；保留 MSR 温度/频率只读显示（不宣称优化）。
- 保留“手动点一下才出现的只读诊断卡”，但把它定位为**事后查看当前资源**，不再叫“优化/归因”，并建议在文案里明确“不清理、不改变任何进程”。
- 若用户确实遇到可复现卡顿：用 WPR 抓 10–30 秒 `CPU Usage (Precise)` + `DPC/ISR`（管理员），或 LatencyMon 1–2 分钟；先分清 CPU 抢占 / 驱动 DPC/ISR / 硬缺页 / 磁盘，再决定要不要动手。不要用常驻快照猜。

### 停做什么
- 停止新增常驻监控指标（工作集/CPU/IO/硬缺页四维榜已经够多，再多也只是更像任务管理器）。
- 停止把 top-N 叫“归因”、把卡片叫“优化/该关谁”。
- 停止自动压力雷达的条带/卡片提示（至少默认关闭；两天 176 次翻转是明确负体验）。
- 停止任何清内存/清待机/裁剪工作集/降内存优先级/给豆包降 CPU 优先级/EcoQoS 的动作；安全闸继续 0。
- 停止把合成微基准（10 对 dummy）当产品收益证据；它只能证明机制存在。

### 判据（怎么证明有用）
只认**真实任务、同机、同时段、可对照**的证据：
1. 选一个用户真正在意的任务：例如“在豆包输入框按回车→首字出现”“切换窗口→首帧可见”“打开新会话→内容可交互”。用屏幕录制/高速相机或 D3 帧通道测端到端时间（不能只用 `WM_NULL`/`WM_PAINT` 当完成）。
2. ABBA 至少 10 对、每对 ≥30 次；报告 p50 与 p95，不只均值；至少跨 3 个不同时段/会话。
3. 工具自身开销：空闲/采样时 <1% 单核、WS <30 MB；报警/卡片出现次数/小时要能统计。
4. 用户盲测：随机开关功能，用户能否分辨哪次“更快”；分不出就不算有用。
5. 任何“让路”改动必须保存/还原原优先级，且不碰前台/系统/音频/安全进程；回滚后可复现。

### 否定线（什么结果就承认该收手）
- 真实任务 p95 改善 <5% 或 95% 置信区间跨 0 → 判“无实际收益”，停止该功能。
- 只有降低豆包自身优先级/频率才有效，或会让豆包响应变慢 → 判“有害”，停止。
- 用户在一周内没有因为卡片/雷达采取过任何行动，或说不出最近一次看到的内容 → 判“无价值”，停用常驻。
- 自耗 >1% 单核或 >30 MB，或在 CPU 80%+ 时 UI/采样持续被饿 → 判“测量不可靠”，停止常驻测量。
- 若要用 ETW 才能拿到可行动证据，而用户不愿常留管理员 trace → 判“超出产品边界”，归档本工具，改用 WPR/LatencyMon。

**按以上判据，当前版本已经落在否定线内：无前台任务级证据、卡片未导致行动、雷达高频翻转、监控自身被饿。所以结论是收手/降级，不是继续加功能。**

---

## 6. 今晚是否动手 & 最小补丁计划

**今晚没有改代码、没有构建、没有部署。** 这是有意的：文献与本地证据都指向“停止加码”，而唯一明确符合证据的小改动是“关掉雷达的可见提示”，它只降低打扰，不解决 Q4 的“无不可替代价值”。在没有用户确认是否还保留这个产品之前，不把“降级”偷偷做成新版本。

如果之后决定保留条带、只做最小降噪，补丁计划如下（**未执行**，供复核）：

- **目标**：压力雷达仍可用于日志复盘，但不再在任务栏条/卡片上显示“内存真紧张 · 谁在吃：X”；不改阈值、不删日志、不动安全闸。
- **位置**：
  - `work\src\NotchMon.cpp` `RadarTick()`（约 7028–7069 行）：把当前 `g_radarActive` 的“UI 状态”与“原始判定”拆开：新增 `g_radarRawActive` 只用于日志边沿（避免每秒重复日志），`g_radarActive` 永远保持 0（或 `#define NM_RADAR_UI 0` 控制赋值）。
  - 读取点：`TbText()`（约 7071–7082 行）和 `CardPaintDiag()`（约 3030、3087–3089 行）都读 `g_radarActive`，保持 0 后自然不再显示警报。
  - 版本：`work\src\nm_status.h` `NM_VER_STR` → `5.10.29`；新增 `docs\CHANGELOG-5.10.29.md` 一行说明；若出包，运行 `tools\build-release.ps1`。
- **验证命令**：
  1. 编译零告警：`E:\app\MinGW\bin\g++.exe -O2 -Wall -Wextra -mwindows -municode -finput-charset=UTF-8 -c src\NotchMon.cpp -o diag\w1.o`（三单元同样）。
  2. 构建：`E:\app\MinGW\bin\g++.exe -O2 -s -static -mwindows -municode -finput-charset=UTF-8 -o build\app\NotchMon.exe src\NotchMon.cpp src\nm_panel.cpp src\nm_exp.cpp -lgdi32 -luser32 -lshell32 -lpdh -lole32 -loleaut32 -lpsapi -lmsimg32`；`nm.exe` 用 `-O2 -s -static -municode -Wl,--no-insert-timestamp`。
  3. 部署前备份 `D:\Wu\NotchMon\diag\rollback-YYYYMMDD-HHMM\`；停 `NotchMon`，替换 `NotchMon.exe`/`nm.exe`，`schtasks /run /tn NotchMonUI`。
  4. 只读验证：`D:\Wu\NotchMon\nm.exe status` 显示 `5.10.29`；`diag\ui.log` 在 commit≥90% 期间仍有 `radar:` 日志，但条带文本不再出现“内存真紧张”；`opt_request.flag` 写入 `opt=1` 后仍出现 `diag card: shown`（证明卡片路径未被破坏）；`NotchMonTaskBar` 可见。
- **回滚**：停 `NotchMon`，从 `diag\rollback-*` 拷回 `NotchMon.exe`/`nm.exe`，`schtasks /run /tn NotchMonUI`；代码 `git revert` 对应提交。`NotchMonSens` 不动。

---

## 7. 反驳位四栏

| 结论 | 可被什么推翻 | 推翻实验怎么做 | 谁来做 |
|---|---|---|---|
| 当前“条带看数字 + 点一下给谁在吃”对实际体验无增量（Q1） | 在真实用户、真实任务上，长期开关条带/卡片能显著降低可感知卡顿或任务 p95 延迟 | 同机 ABBA 至少 10 对、每对 ≥30 次真实任务（豆包发送到首字、切窗到首帧）；盲测；p95 改善 ≥10% 且 CI 不跨 0 | 用户/代理共同，须用户实际使用 |
| 主力消耗是豆包自身，后台让路在本机无安全目标（Q4） | 找到另一个非前台、非系统/音频/安全进程，持续占用 ≥30% 且降低其优先级后，前台任务 p95 明显改善 | 先只读采样 24h 按“前台进程 vs 其余进程”分类统计；再对候选后台进程做可还原 ABBA | 代理采样 + 用户确认哪些进程可牺牲 |
| 现有用户态采样无法给出“卡”的证据（Q2） | 仅凭 `NtQuerySystemInformation` 的进程快照就能与 ETW 的 ready/DPC/ISR 证据高度一致 | 同一时段同时跑 NotchMon 快照 + WPR CPU Usage Precise/DPC/ISR；比较“快照 top-N”与“真正的 starvation/preemption 源”一致率 | 代理（需管理员 WPR） |
| 压力雷达的高频提示会造成 alert fatigue（Q1/Q4） | 用户实际表示“内存真紧张”提示有帮助、且据此行动；或提示次数减少后用户反而抱怨信息不足 | 7 天日志：提示次数、用户点击/关闭/行动次数；用户访谈 | 用户 + 代理 |
| 降后台优先级在真实桌面上的收益只有合成量级（Q3） | 真实桌面 ABBA 显示接近 14–76% 的响应改善 | 对真实后台进程（非豆包/非系统）做 Below Normal ABBA，前台任务 p95 测量 | 代理（需用户允许改动进程优先级） |
| 本工具没有不可替代价值，应降级/归档（Q4） | 出现一个用户长期反复使用、且 Task Manager/WPR/LatencyMon 无法替代的具体场景（例如一键导出“卡顿前 10 秒四维快照”并据此解决真实问题） | 记录 2 周使用日志 + 用户访谈；对比同问题的 WPR/LatencyMon 解决时间 | 用户 |

---

## 8. 附：本机证据（2026-12-26，只读）

- `D:\Wu\NotchMon\nm.exe status`：`NotchMon 5.10.28 · 任务栏 · 提权 · 运行 2086 分 3 秒`；CPU 100%，内存 84%（13.2/15.8G），可用 2626M，52℃；硬缺页 286/s；占用最高：`Doubao.exe(3268) 1688M`、`Doubao.exe(7604) 548M`、`VBCSCompiler.exe(45280) 347M`、`python.exe(5196) 257M`、`Doubao.exe(43872) 253M`。
- 前台窗口：`车间台项目方案判断与规划 - 豆包`，pid 2348（`Doubao.exe`）。
- 3 秒瞬时 CPU（含本代理 PowerShell 自扰动）：`Doubao.exe(3268) 25.2%`、`python.exe(5196) 10.2%`、`pwsh 多条共约 26%`、`Doubao.exe(2348) 6.9%`、`Doubao.exe(17908) 5.6%`、`Doubao.exe(8812) 5.5%`、`Doubao.exe(11488) 2.0%`；上述列项合计约 81%（余为未列出的系统/其他进程与采样误差，整机 8 逻辑核归一）。**仅作方向参考，不作为精确归因。**
- `D:\Wu\NotchMon\diag\ui.log` 全量计数：`radar: memory really tight` 176；`radar: memory pressure cleared` 176；`diag card: shown` 5；`taskbar: paint skipped` 1003；`slow tickbreak` 4632；`slow timer12` 4724；`slow sample` 2858；`ui: recovered` 29；`slow cardpaint` 1。
- 现有测量能力（源码核对）：`src\NotchMonSens.cpp` 仅通过 PawnIO + IntelMSR.bin 读 MSR `0x1A2/0x1B1/0xCE/0x198`，共享内存 `SensData` 只有温度/频率；`src\nm_diag.h` 用 `NtQuerySystemInformation` 读系统/进程 CPU、工作集、私有字节、I/O、硬缺页计数；`src\nm_resp_capture.h` 用 `SetWinEventHook` 记录鼠标 down/up、前台切换、对象显示，`WM_NULL` 仅消息泵探针；`docs\response-a2-measurement.md` 明确“D3 首帧可见需独立桌面/帧通道，没有任务级完成信号不能出响应收益结论”。
- 环境：Windows 10 家庭中文版 19045；i5-11300H（4 核 8 线程）；当前电源方案“平衡”；插电（`Win32_Battery` BatteryStatus=2，电量 95%）；当前 PowerShell 非提权；`wpr.exe`/`logman.exe`/`typeperf.exe` 存在，`xperf.exe` 不存在；WPR 官方示例要求管理员权限（[S27]）。

---

*本报告只把文献原文、微软官方页、厂商文档与本机只读观测作为证据；没有编造文献、数字或引文。所有未实际读取的内容未写入。*