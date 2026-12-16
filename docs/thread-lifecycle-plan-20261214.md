# NotchMon 线程退出与慢操作治理计划

日期：2026-12-14。只读源码审查与分阶段设计；未执行运行态实验。本文件不是“已修复”记录。

## 当前生命周期事实

常驻线程及相关工作如下：

| 路径 | 当前行为 | 退出/所有权问题 |
|---|---|---|
| `LedgerThread` | 2 秒循环，可能触发 `RefreshOnce`；线程句柄在启动点立即 `CloseHandle` | 无保存句柄、无 quit 标记、无 join。账本线程可创建的一次性刷新线程也仅关闭句柄，不 join；可能卡在 PDH/系统查询中。 |
| `UiWatchThread` | 500 ms `Sleep` 循环，只记录 UI 心跳停滞 | 无保存句柄与停止协议；正常退出后仍可能写 `UiLog`，而后续会关闭日志事件/销毁日志基础设施。 |
| `IoThreadProc` | 等待 `g_evIo`，处理日志/账本请求、动作结算、深度脚本协调 | `IoThreadStop` 设置 `g_ioQuit`、唤醒、等待 3 秒，但忽略等待返回码，随后关闭线程与事件句柄。若仍在慢文件/脚本/任务路径，线程可能继续使用事件及共享状态。 |
| `SampleThreadProc` | 等待 `g_evSamp`，采 CPU/内存/传感器并发布共享快照 | `SampleThreadStop` 同样在 3 秒后无条件关闭线程、工作事件和 ready 事件；若系统调用未返回，可能继续访问已卸载的传感器映射或关闭中的共享内存。 |
| `IdleThreadProc` | 等待 `g_evIdle`，跑 `IdleSample` 与 `ExpSample` | `IdleThreadStop` 同样无条件释放。它在等待之后才检查 quit；若卡在采样/落盘中，停止超时后调用方仍执行 `ExpSampleFlush()`，形成生产者与冲刷者并发。 |
| `UiLogThread` | 从队列写 `ui.log`，等待 `g_evLog` | `UiLogStop` 在 3 秒超时后关闭仍可能被线程等待/访问的句柄。它目前排在大部分资源释放之后，可能与仍在运行的看门狗写队列竞争。 |
| `OptFastThread` / `RefreshOnce` | 按需创建，句柄立即关闭；快车道可同步调用 `K32EmptyWorkingSet` | 没有统一生命周期所有者或退出 join。已记录一轮 `EmptyWorkingSet` 约 35,438 ms；Stop 本身不能取消这个调用。 |

正常主循环退出时，当前清理顺序大致为：先停 `SampleThread`，将状态快照标退出；杀窗口定时器；停 `IoThread`；停 `IdleThread` 并冲刷样本；释放窗口绘图、进程和传感器资源；最后停 `UiLogThread`。缺少 `LedgerThread` 和 `UiWatchThread` 收尾。`--panel` 调试路径在单实例判断之前启动 Idle/Sample/Io 三线程；`GetMessage` 返回后直接 `return 0`，完全绕过常规清理和日志排空。

所有上述 Stop 函数都忽略 `WaitForSingleObject(..., 3000)` 的结果，把“超时”当作“线程已结束”。这会把原本可控的退出延迟变成 use-after-close 风险。

需要区分两件事：关闭尚未退出的线程对象句柄，本身不等同于关闭该线程正在等待的工作事件；这里的危险来自继续关闭事件、卸映射和拆依赖。`ExpSampleFlush()` 与 `ExpSample()` 当前都有 `SampCs()`，因此不能仅凭二者并发就宣称 CSV 存在无锁数据竞争；确定的问题是调用方尚未确认生产者退出便宣布冲刷完成，生产者仍可能在之后再次追加样本。

## 微软 API 语义与能力边界

- Microsoft [`WaitForSingleObject`](https://learn.microsoft.com/en-us/windows/win32/api/synchapi/nf-synchapi-waitforsingleobject) 文档明确说明：如果在等待仍 pending 时关闭被等待对象的 handle，行为未定义。它支持“必须检查 `WAIT_OBJECT_0` 后再关闭线程/事件句柄”的结论。
- Microsoft [`CloseHandle`](https://learn.microsoft.com/en-us/windows/win32/api/handleapi/nf-handleapi-closehandle) 关闭的是调用方 handle，不等同于安全地请求工作线程停止。关闭线程对象句柄不会回收线程正在执行的函数栈或其引用资源。
- Microsoft [`TerminateThread`](https://learn.microsoft.com/en-us/windows/win32/api/processthreadsapi/nf-processthreadsapi-terminatethread) 不应作为超时兜底：强杀线程可能让临界区、堆和 DLL 状态处于未定义/锁死状态。
- Microsoft [`CancelIoEx`](https://learn.microsoft.com/en-us/windows/win32/fileio/cancelioex-func) 针对指定文件 handle 上的挂起 I/O，主要配合 overlapped I/O；它不是通用线程取消，也不取消任意 PDH、内存管理器或系统调用。Microsoft 另有 `CancelSynchronousIo` API（应以其线程目标与同步 I/O语义逐项核实），但即使存在也只针对该线程的挂起同步 I/O，不能推导成可以取消 `EmptyWorkingSet` 或 PDH。
- Microsoft [`EmptyWorkingSet`](https://learn.microsoft.com/en-us/windows/win32/api/psapi/nf-psapi-emptyworkingset) 只承诺尽可能从目标进程工作集中移除页面，没有超时参数或取消 token。现有现场显示某次调用与动作线程耗时 35 秒并存；因为调用本身在 `OptFastThread`，日志并不能证明 UI 消息线程同步卡了 35 秒。它可能通过硬缺页/回灌使用户操作与系统负载变慢，但这条因果路径需要 ETW 与前台响应配对观测确认。
- Microsoft [Job Objects](https://learn.microsoft.com/en-us/windows/win32/procthread/job-objects) 可以约束与管理进程组、在需要时终止 job 内的进程；它不能中断调用它的进程里某个线程正在执行的内核 API。可考虑把高风险/难取消动作放到单独 worker process，以便超时后限制并结束产品自己的执行器；这仍不能保证内核操作立即取消，也不能把“杀 worker”当作系统资源回滚。

## 最小分阶段改造

### 阶段 0：建立退出边界

新增一个单向 `g_shutdown` 闸门。收到 `WM_QUIT`/主循环结束后，立即置位并拒绝新快车道、新深度脚本、账本刷新和守护请求；线程间只投递取消意图，不在 UI 线程同步等慢任务。`LedgerKick`、`DeepQueue`、`DoOptimizeFast` 与异步刷新创建点都检查该闸门。不要再启动无法被统一收尾的 one-shot 工作。

退出日志应先记录 stop 开始、线程名称、等待返回码和耗时；超时是“还在运行”，不打印 stopped，也不释放其依赖资源。

### 阶段 1：给线程明确所有者和停止事件

用统一但轻量的 `ThreadOwner`（或等价结构）保存 `HANDLE thread`、`HANDLE stopEvent`、短名和所有者状态。`LedgerThread`、`UiWatchThread` 改为持有 handle 的长期线程；为它们加 stop 事件/有限等待，替换无限循环和 `Sleep`。所有线程 wait 使用 stop event 或被唤醒的现有工作事件；检查 quit 应在可能长操作后也执行。

资源遵守“生产者先停，消费者后停”：

1. 关闭动作入口和守护调度，停止 `LedgerThread`，禁止新的 `RefreshOnce`；等待当前刷新结束或标记其仍在进行。
2. 请求停止 `SampleThread` 与 `IdleThread`，等待确认退出；若 Idle 已退出且最后一次样本提交完成，才由单一所有者 `ExpSampleFlush()`。
3. 停止 `IoThread`，结束或拒绝未执行的深度任务，完成必要的动作账收尾；不得和 Idle 样本写入并行收尾。
4. 停止 `UiWatchThread`，之后不再产生诊断日志。
5. 最后让 `UiLogThread` 写空队列并退出；成功 join 后关闭日志事件与文件。
6. 仅在线程全部确认退出后，才卸共享内存、关闭事件、删除 GDI/窗口资源和退出互斥。

`--panel` 走同一套 `AppShutdown()`，不再有 `GetMessage` 直接返回的旁路。

### 阶段 2：明确超时语义

停止请求后优先等 3 秒；若 `WAIT_OBJECT_0`，关闭线程与 stop event。若 `WAIT_TIMEOUT`，记录“线程仍在运行”，保留其事件、共享状态、临界区和它可能访问的资源；继续短间隔等待到一个有上限的全进程退出期限。不得将资源先释放后让线程自行“自然退出”。也不得为了 UI 退出能返回而无限等或用 `TerminateThread`。

如果超过应用级退出期限仍卡在不可取消外部调用，先保留线程所需资源，记录未完成项并进入受限清理态；UI 关闭后的状态提示须由仍在工作的监督者承载。若产品必须提供强制退出，需另行明确整个进程终止的失写/挂起风险，而不是在线程仍活着时拆局部对象。普通 `ExitProcess` 也涉及 DLL detach，不能声称它必然立即完成；本阶段不新增未经验证的强制终止兜底。

### 阶段 3：隔离不可取消的慢操作

先关闭产品执行器中的 `EmptyWorkingSet` 和主动 standby 清理，直到有配对收益证据。仅将线程优先级降低或把 API 挪到后台不会减少它对目标进程造成的回灌。

若后续恢复某个回收动作，将其放到短命 worker process，并设置一个不可被主 UI 等待的监督期限。worker 超时只表示产品能停止继续发起动作并隔离执行器，不能宣称内核操作被取消、目标进程回滚或系统卡顿必然结束。后台 ETW/用户响应测量负责验证实际后果。

## 分层验证指标

1. **线程协议单测**：测试构建给每类工作线程注入可解除的 5 秒阻塞；退出 3 秒时应报告 timeout，相关 event/映射仍有效；解除后线程退出，再由所有者关闭资源。不得使用生产数据根。
2. **生命周期循环**：重复启动/退出至少 100 次；检查线程/handle/事件数量稳定、无 `CRASH`、退出时所有线程均记录 `WAIT_OBJECT_0`，无生产者在 flush 后继续写文件。
3. **调试旁路**：`--panel` 打开和关闭至少 20 次，与正常入口比较进程线程、句柄基线及数据目录写入；确认退出经过同一 `AppShutdown`。
4. **慢操作隔离**：只在隔离 worker 与测试目标/虚拟环境验证超时路径，记录主界面心跳/Responding、worker 退出耗时、句柄清理和系统响应。不得在用户正常会话故意清全系统 standby 或制造内存压力。
5. **系统影响因果验证**：如考虑恢复工作集回收，使用自然负载的动作/无动作配对记录前台固定任务时间、消息响应 timeout/P95/P99、硬缺页、Disk I/O 等待、动作耗时与 NotchMon 成本；需要归因时再用短 WPR General Profile。样本独立单位是 trial，不是 1 Hz 点。Reference Set 不得放入常规配对试验。

## 仍不确定的事项

- 35 秒日志能证明一次动作路径慢，不能单独证明 `EmptyWorkingSet` 本身耗满 35 秒；同一时段还可能包括内存计数、跨进程/内核等待和调度延迟。当前分段日志没有逐个 `OptTrim` 的调用耗时，需要后续在隔离路径增加逐调用计时。
- 调用发生在 `OptFastThread`，所以不能只凭持续时长断言 UI 消息线程卡住。用户报告卡顿、硬缺页/页输入升高与该轮相邻是负效应线索，不是干净的因果实验。
- Windows 对任意内核内存管理调用没有通用取消接口；`CancelSynchronousIo` 是否覆盖特定等待必须针对具体 API 文档判断，不能泛化。
- 统一线程 owner 是实现建议，不代表架构必须引入复杂线程池。先补所有权、join 和 shutdown 闸门，再根据真实退出故障决定是否抽象更大并发框架。

## 2026-12-15 实施补记（5.10.14）

正文为改造前事实与计划。当前已保存线程 owner；shutdown 闸门拒绝新工作，先唤醒全部生产者，再 join Ledger、Watch、Refresh、Fast、Sample、Idle、Io；确认停止后才释放事件/映射。Idle 在最后一次生产后自行冲刷。正式构建拒绝写入型调试旁路。

首次完整隔离退出以 1460 结束：Idle join 超过 3 秒，具体阶段未知。现增加内核查询后、进程表每 64 项、窗口枚举前及落盘前取消点与阶段码；Idle 给 10 秒有界排空，其他 owner 3 秒。各 owner 依次等待，不是全局 3 秒 SLA。同步内核查询仍不可取消；超时保留依赖，记录后只 TerminateProcess 本进程，避免活线程进入 CRT/DLL 析构，可能损失缓冲样本。没有 TerminateThread，也不终止外部应用。这项实现决策补充正文原先尚未验证的退出计划。

最终完整隔离 3 轮均 exit 0，耗时 96/232/26 ms；此前另一构建 3 轮为 140/1268/32 ms。原失败保留，不能声称所有压力退出解决。原语测试覆盖 WAIT_FAILED、真实 timeout、保留依赖、释放后重试及每种 Stop 20 轮，句柄 45→45；不等于完整应用超时覆盖。
