# Windows 内存回收工具与用户证据复核

日期：2026-12-14。本文记录公开资料和仓库内测量设计，不代表 NotchMon 已证明收益。

## 查到的成熟方案

- **Mem Reduct**：上游 README 将产品描述为可清多类系统内存，并宣传约 10–50% 的可变结果；这是项目方主张，不是独立基准。源码 [`src/main.h`](https://github.com/henrypp/memreduct/blob/master/src/main.h) 的默认区域包含进程工作集、系统文件缓存、优先级 0 standby、注册表缓存、合并列表与 modified file cache；全 standby 和 modified page list 被单独标为冻结风险，standby 清理还受默认关闭的配置项限制。`src/main.c` 中自动清理默认关闭。
- **用户故障与维护调整**： [issue #17](https://github.com/henrypp/memreduct/issues/17) 报告 Win7/4 GB 机器勾选所有区域后冻结近一分钟，之后持续 stutter/lag。其 [CHANGELOG](https://github.com/henrypp/memreduct/blob/master/CHANGELOG.md) 后续记录 standby/modified list 的冻结警告、修复 auto-reduct 后冻结，v3.3.1 关闭自动清理默认值。 [issue #92](https://github.com/henrypp/memreduct/issues/92) 讨论自动清理是否清 standby；v3.4 增加限制开关。它们是单机问题报告和维护决策，不能推出现代 Windows 上的发生概率。
- **Process Lasso SmartTrim**：[官方说明](https://bitsum.com/smarttrim/)称该功能可选且默认关闭，在 RAM 紧张时才裁剪异常大的后台进程工作集；standby purge 也默认关闭。说明建议只有特定应用经实测受益时再开。该页是厂商维护策略，不是独立比较实验。
- **ISLC**：[Wagnardsoft 页面](https://www.wagnardsoft.com/content/Intelligent-standby-list-cleaner-ISLC-v1029-Released)宣传后台监控与清理 standby，并建议先建还原点；此次页面呈现 ISLC 1.0.4.1。公开页面没有可复核的配对响应数据，也未找到源码。论坛页本次抓取返回 403，不能称为已读证据。
- **RAMMap**：[Microsoft Sysinternals RAMMap](https://learn.microsoft.com/en-us/sysinternals/downloads/rammap) 提供只读的 Use Counts、Processes、Priority Summary、File Summary 等视图。它适合先确认 RAM 被谁/什么用途占用，不能证明清空某类页会改善响应。
- **用户误读内存占用**：[Microsoft Q&A](https://learn.microsoft.com/en-au/answers/questions/6069649/ram-usage-showing-way-higher-than-proccesses-are-t) 有 32 GB Windows 11 用户询问 30% 内存占用与进程列表加总不符；具名独立顾问答复称 Windows 会用 RAM 保持系统与数据可用。页面另含 AI 生成答复，本文不引用 AI 部分，也不把一条问答当作普遍结论。
- **论坛抓取边界**：交接中两条 Reddit 讨论本次返回 403，未核实正文；Wagnardsoft 论坛页同样 403。不能将这些链接标为本轮已查阅的原帖。

## 对 NotchMon 的启示

公开工具给出的共同工程信号是：主动清理功能应可选、默认关闭、明确说明影响对象，并给出排除/撤销路径。清 standby 和裁剪工作集的数值变化不能替代响应测量。NotchMon 的动作需要以用户前台任务为主结果，同时保留硬缺页、页输入、磁盘等待与动作耗时作为诊断信号。

仓库已有 [`docs/内存优化分析.md`](内存优化分析.md) §31.6 的 `WM_NULL` A/C 测量：40 ms 探测、50 ms 超时、每轮 120 秒，A P95 中位 0.51 ms、C 0.62 ms。它能测目标 HWND 的消息队列响应，不能代表点击到绘制完成或真实任务完成；高频探针本身也需要计量。该记录说明同机配对与明确砍掉条件已有范例，不是内存回收本身的验证。

## 低扰动验证路线

1. 先只读记录本机自然负载下的一项固定前台任务耗时：同一应用、同一文件/数据、同一路径，记录开始/完成的 QPC 时间；例如固定文档搜索/翻页或固定增量构建。每秒最多一次 `SendMessageTimeout(WM_NULL)` 可作为辅助队列探针，需记录 foreground HWND/PID；它不能单独证明用户体验。
2. 不人为压满 CPU 或 RAM。仅在自然压力 episode 里预登记随机动作组/不动作组，按 session 平衡 AB/BA；每轮 60 秒基线、一次候选动作或 sham、120 秒后窗，再等 5 分钟冷却。记录供电/电源模式、前台进程、CPU/队列、存储/Defender 活动、Available、FZ/standby、产品自身 CPU/WS/写盘成本。
3. 先 5 对确认数据可采、停止规则可执行，不下效果结论；正式阶段每个机器/场景至少 30 个独立配对。先按 trial 汇总 P50/P95/P99、超时率、任务时间与恢复时间，再报配对差中位数和 95% bootstrap 区间。时间序列点不能冒充独立样本。可以预登记 5% 为最低筛选效应，只有响应达到门槛、置信区间支持改善，且 P99/超时/读盘没有恶化时，才报告该机器/场景有效。
4. 前台请求超时超过 1 秒、Not Responding、丢输入/数据异常、单次动作超过 5 秒或磁盘等待持续恶化时立即停止处理轮次。当前存在约 35 秒工作集裁剪证据，应先停回收动作、采集只读基线。
5. 轻量配对出现可重复差异或尖峰无法解释后，才对一对匹配轮次各录短时 WPR General Profile，检查 CPU/ReadyThread、HardFaults 与 Disk I/O；单独测量 trace 的 CPU、I/O 与落盘开销。微软 [WPR 基础系统诊断](https://learn.microsoft.com/en-us/windows-hardware/test/wpt/recording-for-basic-system-diagnosis) 支持这类诊断；[Reference Set](https://learn.microsoft.com/en-us/windows-hardware/test/wpt/wpa-reference-set) 会清理系统工作集并改变被测状态，不能用于普通动作/对照轮次。

建议分期：保留只读状态/诊断和 UI 稳定性；暂停快车道收页、standby purge 与自动守护执行；逐条审查深度扫描的结束进程行为；取得机器/场景级配对响应改善证据后，再讨论是否恢复可撤销动作。Windows 版本、硬件和工作负载范围必须随结论一起报告，不能外推到所有旧电脑。

## 数据可信度待核实

`diag/acttest.cpp` 约 124 行把当前工作目录作为 `ExpInit(root)`，随后约 136、153 行直接写当前根下 `data/actions.csv`、`data/samples.csv`。若从仓库根执行会覆盖正式同名文件。当前账表有与回归 fixture 相似的固定值；这是需要追查的污染风险，不足以证明文件何时或由谁覆盖。先复制保全文件、时间戳和导出包，再核查命令历史、备份与测试启动目录；来源未确认前不要将当前行数或 M3 图表称为可信的真机样本。
