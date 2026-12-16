# Response A2 外部交互响应测量接入设计

## 0. 基线与适用范围

- 基线分支：`codex/response-a2-design`，HEAD `f25edc9`（来自 `codex/response-a2`）。
- 源码口径：5.10.23 仓库快照（等价于 `preserved/source-main/repository`），引用符号均按该快照核对。
- 范围：外部只读观察器 → 产品实验台账本 → 导出四件套的响应测量接入。不包含 ETW/WPR 主链路改造；WPR 失败回退口径见测量报告「WPR failure fallback」段。
- 既有边界（测量报告第 9 行、观察器源码注释第 7 行）：观察器不注入输入、不读产品数据目录、不调用产品消息接口。

## 1. 测量量与操作起止定义

### 1.1 观察器现有信号

| 事件名 | Win32 来源 | 记录内容 |
|---|---|---|
| `mouse_down` | `WM_LBUTTONDOWN`，`WH_MOUSE_LL` 低级鼠标钩子 | QPC 时刻、指针下窗口（`WindowFromPoint`）、PID、坐标 |
| `mouse_up` | `WM_LBUTTONUP`，同一钩子 | 同上 |
| `foreground` | `EVENT_SYSTEM_FOREGROUND` | 前台焦点变化通知 |
| `object_show` | `EVENT_OBJECT_SHOW` | 窗口显示通知 |
| `queue_overflow` | 收尾汇总行 | `object_id` = 本次运行丢弃记录条数（含 0） |
| `wm_null_ok` / `wm_null_timeout` | 可选 `--probe-ms` 探针 | 向当前前台窗口发 `WM_NULL`，记往返成功或超时；往返 ticks 存入 `object_id`。**无前台窗口分支**：`GetForegroundWindow()` 返回 0 时不发送消息，`result=0`，记 `wm_null_timeout` 且 `hwnd=0`、`pid=0`（`response-a2-observe.cpp:166-170`） |

钩子与事件回调位置：观察器 `MouseProc`（`response-a2-observe.cpp:58`）、`WinEventProc`（`:54`）、入队 `Enqueue`（`:48`）。

### 1.2 时钟与时间戳来源

- 采样时钟：QPC（`QueryPerformanceCounter`）。同一观察者进程内单调；QPC 频率在启动时打印（`response-a2-observe.cpp:150`），间隔换算为 `Δticks / frequency`。
- 观察者记录的是**回调交付时刻**（callback delivery），不是内核事件时间戳；WinEvent 通知异步到达（测量报告第 16 行）。
- 产品账本时间：`time(NULL)` 的 unix 秒（`nm_exp.cpp:120-123` 的 `Now()`）。QPC 与 unix 秒不同源，禁止跨时钟相减；观察者记录只落 QPC ticks 与频率，不折算墙钟。

### 1.3 操作起止定义

| 量 | 定义 | 可观测性 | 来源 |
|---|---|---|---|
| `t_input` | 输入事件时刻：`mouse_down` 回调交付 QPC（按下为动作起点；`mouse_up` 为释放参考点） | 外部可观测 | 观察器鼠标钩子 |
| `t_start` | 响应开始：应用线程开始处理输入的时刻 | 不可直接观测；只能由输入与后续事件间隔推断，不记为可测时刻 | 推断量 |
| `t_fg` | 前台变化时刻：`foreground` 回调交付 QPC | 外部可观测 | 观察器 WinEvent 钩子 |
| `t_show` | 窗口显示时刻：`object_show` 回调交付 QPC | 外部可观测 | 观察器 WinEvent 钩子 |
| `t_done` | 可见完成时刻，按 1.4 分级判据取值 | 部分可观测 | 观察器 + 独立可见帧通道 |

派生延迟：

- `D1 = t_fg − t_input`：焦点切换间隔，仅证明焦点变化。
- `D2 = t_show − t_input`：窗口显示交付间隔，是显示通知代理，不是首帧延迟。
- 探针往返：`SendMessageTimeoutW` 往返 ticks，仅作窗口线程消息泵响应代理；不与 D1/D2 混算（测量报告第 22 行）。

### 1.4 可见完成判据与使用纪律

完成判据分三级，级别越高证据越强：

- **D1 焦点切换完成**：`t_fg`。只证明前台焦点改变，不证明用户任务完成。
- **D2 窗口显示完成**：`t_show`。显示通知不等于 DWM 已合成首帧；`WM_PAINT` 返回或 show 事件不能建立首帧可见结论。
- **D3 首帧可见**：需独立桌面采集或帧 trace 通道；观察器自身读不到面板像素（测量报告第 18 行）。首帧值必须与 D1/D2 分开保留。

纪律：

- `foreground` 事件不构成任务完成证据；真实应用任务需要任务级完成信号或可见帧（测量报告第 20 行）。
- NotchMon 自身点击或消息回执，只证明 NotchMon 处理了自身输入，不能外推为其他应用响应（测量报告第 20 行）。
- 无明确完成信号时，试验只能记 D1/D2 代理量，状态标为不完整，不出响应收益结论。

## 2. 数据格式与字段

### 2.1 观察器 CSV 行 schema（现状）

表头（`response-a2-observe.cpp:128`）：

```
qpc_callback_delivery_ticks,event,hwnd,pid,object_id,child_id,x,y
```

| 字段 | 类型 | 单位 | 含义 | 缺失/特殊约定 |
|---|---|---|---|---|
| `qpc_callback_delivery_ticks` | int64 | QPC ticks | 回调交付时刻 | 不为空 |
| `event` | 枚举字符串 | — | 事件名，取值见 2.2 | 未知事件记 `other` |
| `hwnd` | hex 指针 | — | 目标窗口句柄 | 无目标时为 0 |
| `pid` | uint32 | — | 目标进程号 | 取不到为 0 |
| `object_id` | uint32 | 事件行：对象 id；探针行：往返 ticks；汇总行：丢弃条数（落盘为 uint32，由内部 uint64 `g_dropped` 截断写入；4096 环形缓冲下丢弃数 > 2^32−1 不可达） | 复用列，按事件类型解释 | 探针行单位为 ticks，禁止换算成完成延迟 |
| `child_id` | uint32 | — | 子对象 id | 取不到为 0 |
| `x`, `y` | int32 | 屏幕坐标 | 指针位置 | 鼠标行有效；事件行可为 0 |

### 2.2 事件名全集

`response-a2-observe.cpp:36-47`：

- 鼠标：`mouse_down`、`mouse_up`
- 系统事件：`foreground`、`object_show`
- 汇总：`queue_overflow`
- 探针：`wm_null_ok`、`wm_null_timeout`
- 兜底：`other`

### 2.3 启动元数据与落盘样例

观察器每次运行的信息按来源分四类，不写入 CSV 表头行：

| 类别 | 字段 | 类型 | 单位 | 说明 |
|---|---|---|---|---|
| stdout 输出 | `qpc_frequency` | int64 | ticks/s | 启动时 `QueryPerformanceFrequency` 取得，stdout 打印（`response-a2-observe.cpp:150`）；仅此一项与输出路径同批打印 |
| CLI 参数 | `duration_ms` | uint32 | ms | 观察时限，取值 1–10000，默认 10000（`:93, 109-111`）；未打印、不落盘 |
| CLI 参数 | `probe_ms` | uint32 | ms | 探针周期，0 = 关闭；开启时取值 1–1000（`:113-115`）；未打印、不落盘 |
| 进程退出码 | `exit_code` | int32 | — | 进程返回值（`:184`），非落盘字段；含义见第 6.1 节 |
| CSV 汇总行 | `dropped` | uint32（落盘） | 条 | 内部 `g_dropped` 为 uint64（`:12`），收尾汇总行经 `static_cast<DWORD>` 截断写入 `object_id`（`:178`）；未落盘时无法从 CSV 取得 |

CSV 表头行仅为 8 列列名（`:128`），不含任何元数据行；「stdout 与记录头一致」的旧表述不成立，已删除。

CSV 样例（坐标与句柄为示例值）：

```csv
qpc_callback_delivery_ticks,event,hwnd,pid,object_id,child_id,x,y
9142001173,mouse_down,0x00000000000D1234,8192,0,0,1920,540
9142001904,foreground,0x00000000000D1234,8192,2147483648,0,0,0
9142002887,object_show,0x00000000000D1234,8192,32768,0,0,0
9142100000,queue_overflow,0x0000000000000000,0,0,0,0,0
```

### 2.4 配对/试验记录 schema（已冻结，步骤 2）

配对层产出的试验记录字段已冻结；完整字段表、类型、单位、时钟来源、缺失哨兵与补充字段见
`docs/response-a2-trial-record-schema.md`。冻结口径与 `samples.csv` 既有 9 列、`actions.csv`
既有 19 列均不冲突。

| 字段 | 类型 | 单位 / 时钟 | 含义 | 缺失哨兵 |
|---|---|---|---|---|
| `trial_id` | string | — | 运行内唯一试验号 | 必有 |
| `arm` | 枚举 string | — | `action` / `baseline` | 必有 |
| `scene` | 枚举 string | — | `other` / `office` / `heavy` / `unknown`，对齐产品 `ScenTag` | `unknown` |
| `t_input` | int64 | QPC ticks | 输入事件时刻（`mouse_down`） | `-1` |
| `t_fg` | int64 | QPC ticks | 前台变化时刻（`foreground`） | `-1` |
| `t_show` | int64 | QPC ticks | 窗口显示时刻（`object_show`） | `-1` |
| `t_done` | int64 | QPC ticks | 任务级可见完成时刻；仅独立帧/任务通道可写 | `-1` |
| `done_level` | 枚举 string | — | `D1` / `D2` / `D3` / `none` | `none` |
| `probe_ms` | int32 | ms（探针代理量） | 探针往返时长；未开启记 `-1` | `-1` |
| `status` | 枚举 string | — | `ok` / `incomplete` / `target_lost` / `incomparable` / `clock_error` | 必有 |
| `dropped` | uint64 | 条 | 本次运行丢弃条数，来自汇总行 | `0` |
| `source` | string | — | 观察器 CSV 路径与行号 | 必有 |

闭合语义补充字段（不改上表字段名，不并入既有账本列）：`qpc_frequency`（int64 ticks/s，`0` 缺失）、
`anchor_t0`（int64 QPC ticks，`-1`）、`pair_trial_id`（string，空串）、`match`
（`matched` / `unmatched` / `n/a`，`n/a`）、`cpu_win_avg`（int32 %，资源读数，`-1`）。

约束：

- 试验记录不得并入 `samples.csv` 既有 9 列；落盘格式与既有账本分列存放。
- 所有 QPC 字段同源同频；跨进程比较前先核对频率一致性。QPC ticks 与产品账本 unix 秒不同源，
  禁止跨时钟相减；本层不提供 QPC↔unix 换算。
- 记录结构不提供 `benefit` / 差值字段；未测量、观察中、不可比、数据不足时响应收益保持空值。

## 3. 配对实验设计

### 3.1 窗口定义

- **动作窗口**：被测动作发生前后的配对区间。**无动作窗口**：同一前台程序、同一场景、相近负载下的对照区间。
- 对齐锚点：`t0`（动作/输入时刻）。前后窗长度沿用动作账既有口径：回填窗 `t0+75 s`（`nm_exp.cpp:2236, 2283`），后窗统计段 `t0+15 s` 至 `t0+75 s`（`nm_exp.cpp:2245`）。
- 高频采样点不视为独立试验；样本量与停止规则预先确定，不在连续查看数据后挑选有利结果（闭环审计第 30、51 行）。

### 3.2 场景匹配规则

- 场景标签取值 `other` / `office` / `heavy`（`kScenTag`，`NotchMon.cpp:4797`；`ScenTag`，`:4922`）。
- 配对匹配要求：同一前台程序、同一供电模式、温度区间相近、系统负载相近（动态控制文档第 18 行）。
- 任一匹配条件不满足，对照记为 `incomparable`（不可比），不出收益差值，不补配窗口。

### 3.3 效应门槛与显著性判定

- 先按一次交互/一次试验聚合，再做配对比较（闭环审计第 26 行）。
- 比较维度：p50/p95 响应、停顿、进程读盘与缺页（动态控制文档第 18 行）。
- 样本不足 → 记「观察中」；两窗 CPU 均值差超过 25% → 记「不可比」（实验台 v1 第 39 行；`report.md` 口径 `nm_exp.cpp:1738`）。
- 效应方向相反，或产品成本高于收益 → 回退/不采用（动态控制文档第 18 行）。
- 门槛通过前，`response_benefit` 保持空值；资源读数差不得充当响应收益。

### 3.4 未知与不可比情形处理

| 情形 | 处置 | 记录状态 |
|---|---|---|
| 无任务级完成信号 | 只记 D1/D2 代理量，不记完成延迟 | `incomplete` |
| 目标窗口/进程丢失 | 该试验不补匹配窗口 | `target_lost` |
| 负载或场景不匹配 | 判不可比，不出差值 | `incomparable` |
| 时钟异常 | 拒绝换算，保留原始 ticks | `clock_error` |
| 窗口内无完成事件 | `t_done = -1`，不补结束时刻 | `incomplete` |
| 探针往返记录 | 单列代理量，不与前台到完成延迟混算 | 随所属试验 |

## 4. 与实验台 / 账本 / 导出字段的对接点

### 4.1 数据流总览

```
观察器进程（独立、只读）
  → events.csv（隔离目录，CREATE_NEW）
  → 配对/采集层（待定，需新增）：解析 CSV、QPC 换算、动作/无动作窗口配对、场景与负载匹配
  → 产品账本：
      samples.csv（ExpSample）
      ledger.csv （ExpAction）
      actions.csv（ExpActBegin / ExpActEnd / ExpActFinalize）
  → ExpExport 四件套：report.md / bundle.json / samples.csv / actions.csv
  → bundle.json profiles 项 response_benefit
```

### 4.2 现有实验台数据层（已核对）

#### 4.2.1 `samples.csv`

- 表头 `SAMP_HEADER`（`nm_exp.cpp:517`）：`t,avail,standby,free,hardfault,commit,cpu,queue,scen`。
- 写入口：`ExpSample`（`nm_exp.h:89-90`；`nm_exp.cpp:837-856`）。
- 调度：采样线程 `IdleThreadProc`（`NotchMon.cpp:7741-7777`），等待间隔 10000 ms（`:7751`）；样本攒 6 档或满 60 s 落盘（`nm_exp.cpp:844-854`）。
- 文件上限 16 MB（`nm_exp.cpp:758`）。
- 接入点：响应测量的配对层可读取本表按 `t0` 切窗；本表既有 9 列不追加响应量。

#### 4.2.2 `ledger.csv`

- 表头列：`t,kind,target,ok,mb`（`nm_exp.cpp:863-868`）。
- 写入口：`ExpAction`（`nm_exp.h:96`；`nm_exp.cpp:858-870`）。
- 文件上限 8 MB（`nm_exp.cpp:869`）。
- 接入点：动作类事件可经 `ExpAction` 记台账；台账行不承载响应延迟明细。

#### 4.2.3 `actions.csv`

- 表头 `ACT_HEADER`（`nm_exp.cpp:518`），19 列：`t0,t1,kind,ver,avail0,sb0,avail1,sb1,cpu_b,cpu_a,cpu_pk,ok,mb,sec,scen,fz0,fz1,hf_b,hf_a`。
- 结构体 `NmActionRow`（`nm_exp.h:100-109`）：`t0,t1`；`kind,ver,scen`；`avail0,sb0,avail1,sb1`；`cpuB,cpuA,cpuPeak`；`ok,mb,sec`；`fz0,fz1`；`hf0,hf1`。
- 写入口与实现：
  - `ExpActBegin`（`nm_exp.h:110`；`nm_exp.cpp:2077, 2348`）
  - `ExpActEnd`（`nm_exp.h:111`；`nm_exp.cpp:2110, 2355`）
  - `ExpActAbort`（`nm_exp.h:114`；`nm_exp.cpp:2137, 2383`）
  - `ExpActSweepStale`（`nm_exp.h:118`；`nm_exp.cpp:2156, 2390`）
  - `ExpActFinalize`（`nm_exp.h:119`；`nm_exp.cpp:2194, 2362`）
  - `ExpActLast`（`nm_exp.h:120`）、`ExpRecentActions`（`nm_exp.h:123`；`nm_exp.cpp:2323, 2376`）
- 回填窗：`t0+75 s`（`nm_exp.cpp:2236, 2283`）；行上限 260（`nm_exp.cpp:2104`）。
- schema 校验：`ActionCsvSchemaOk`（`nm_exp.cpp:653-676`），要求每行 19 列（`:673`）。
- 接入点：响应量若入动作账，按既有尾部追加方式新增列（参照 `fz0/fz1`、`hf0/hf1`，`nm_exp.h:107-108`；`nm_exp.cpp:2100`），不改老行位置。

#### 4.2.4 导出 `ExpExport`

- 入口 `ExpExport`（`nm_exp.h:84`；`nm_exp.cpp:1614`）。
- 四件套落 `data\export\<stamp>\`（`nm_exp.cpp:1681, 1687-1692`）：`report.md`、`bundle.json`、`samples.csv`、`actions.csv`。
- 返回值：1 成功；0 IO/目录失败；-1 动作账 schema 错误（`nm_exp.h:83-84`）。
- 一致性口径：入口先 flush 样本，锁内固定样本 generation、文件快照与元数据（`nm_exp.cpp:1618-1660`）；导出结束复核 generation、root、pending、blocked 与文件元数据（`:1957` 起）。响应记录接入后须复用同一快照口径，禁止跨代打包。

### 4.3 `response_benefit` 字段现状与对接规则

- `bundle.json` 的 `profiles` 项当前写出：`evaluation_scope:"resource_observation"`、`response_benefit:null`、`recommended:false`（`nm_exp.cpp:1897`）。
- 现状语义：仅资源读数对照，未测量前台响应（`report.md` 口径 `nm_exp.cpp:1736, 1738`；闭环审计第 58 行）。
- 接入规则：
  1. 仅当配对实验完成、场景与负载匹配、达到效应门槛，`response_benefit` 才填判定值；判定结构待定，需新增，不得沿用资源评分。
  2. 未测量、观察中、不可比、数据不足：保持 `null`；`recommended` 维持 `false`。
  3. 新列追加走尾部方式，老行位置不变；schema 列数校验同步更新。
- 导出失败时不得写出半成品 `response_benefit`；快照不一致按 `ExpExport` 既有失败路径返回。

### 4.4 状态快照侧既有响应量（不可混用）

- `NmStatus`（`nm_status.h:30-58`）响应相关字段：`uiResponseMs`（`:54`）；`queueTick,uiResponseTick,uiPendingTick,uiResponseN,uiResponseMax`（`:55`）。
- 来源结构体 `NmResponse`（`nm_response.h:5-12`）：`NmResponseAck`（`:14`）、`NmResponsePending`（`:21`）、`NmResponsePoll`（`:27`）、`NmResponseWindow`（`:47`）。
- 产品内挂接：`g_response`（`NotchMon.cpp:304`）；`WM_NM_RESPONSE`（`:302`）；回执处理（`:7360`）；轮询（`:7669`）；快照回填（`:6468-6472`）。
- 导出 JSON 段 `self_response`（`nm_status.h:425`）；文本行 `responseLine`（`:327-331`）。
- 边界：该探针只测本程序消息泵，不测其他应用，不等于点击至绘制延迟（`nm_response.h:1`；动态控制文档第 24 行），不得作为外部响应收益证据。

### 4.5 改动点清单

1. 观察器（`diag/response-a2-observe.cpp`，只读参考）：现有信号已覆盖第 1.1 节；接入产品账本属新增模块，不改动既有 `Exp*` 接口签名。
2. 配对/采集层：待定，需新增；读观察器 CSV 与产品 `samples.csv` / `actions.csv`，按 `t0` 切动作/无动作窗。
3. `actions.csv` 尾部响应列：待定，需新增；列名与取值在实施步骤 4 冻结。
4. `ExpExport` 的 `bundle.json`：`response_benefit` 由 `null` 改为配对判定；`report.md` 口径段（`nm_exp.cpp:1736`）同步注明响应测量口径。
5. 状态快照：若新增对外响应指标，必须同时进 `NmStatus` 与格式化函数（项目 AGENTS.md 第 31 行）；本设计不改动快照既有字段。

## 5. 采样成本预算与低扰动约束

### 5.1 观察者成本预算

| 项 | 预算 / 上界 | 依据 |
|---|---|---|
| 鼠标钩子 | 仅 `LBUTTONDOWN` / `LBUTTONUP` 入队，其余事件透传 | `response-a2-observe.cpp:58-66` |
| WinEvent 钩子 | 出上下文钩子，`WINEVENT_OUTOFCONTEXT | WINEVENT_SKIPOWNPROCESS` | `:142-143` |
| 环形缓冲区 | 4096 条（`kCapacity`，`:9`；`Record`，`:8`）；满则丢弃并累计 `g_dropped`（`:12, 48-52`） | 收尾汇总行 `object_id` = 丢弃条数（`:178`） |
| 观察时限 | `--duration-ms` 1–10000，默认 10000（`:93, 109-111`）；协作式 deadline，非硬墙钟保证（测量报告第 49 行） | 每次 PeekMessage、派发前、探针前复查 stop/deadline |
| 探针 | 默认关闭；`--probe-ms` 1–1000；`SendMessageTimeoutW` 带 `SMTO_ABORTIFHUNG | SMTO_BLOCK`，超时 50 ms（`:168`） | 往返 ticks 存 `object_id`（`:170`） |
| 消息循环 | PeekMessage 排空 → `Drain`（`:82-84, 161`）→ 探针节流 → `MsgWaitForMultipleObjects` 20 ms（`:173`） | 队列被持续 replenish 时仍须遵守 deadline（测量报告第 49 行） |
| fixture CLI（仅测试） | `--fixture-overflow`、`--fixture-flood`、`--fixture-flood-stop-ms N`、`--fixture-fault <name>` | 源码 `:96-107`；只做控制流模拟，不注入输入、不调用外部窗口/应用、不建 ETW 会话；越界或未知参数退出码 2；fault 取值 `short-header`→4、`short-header-close-fail`→6 | 测量报告「Rebuild and fixture verification」节 |

### 5.2 产品侧预算与低扰动

- 常驻 CPU 目标 0.3% 单核（闭环审计第 47 行）；响应测量接入不得抬高常态占用。
- 采样线程 `BELOW_NORMAL` 优先级（`NotchMon.cpp:7745`）；样本攒批 6 档 / 60 s（`nm_exp.cpp:844-854`）。
- 观察者不注入输入、不读产品数据目录、不调产品消息接口（测量报告第 9 行）。
- 探针为同步消息，可能影响被测窗口线程：优先低频；比较时与探针关闭的对照并行（测量报告第 22 行）。

### 5.3 事件频率、内存与文件上界

- 事件频率：鼠标按钮事件每个动作 2 条；前台/显示事件随系统发生；探针周期 = `probe_ms`。缓冲区满即丢弃，不在观察者内排队重试。
- 内存：观察者 4096 × `sizeof(Record)`；产品侧 `samples.csv` 16 MB、`ledger.csv` 8 MB、`actions.csv` 260 行（`nm_exp.cpp:758, 869, 2104`）。
- 禁止事项：不常驻 PowerShell、不装驱动、不弹 UAC（项目 AGENTS.md 第 27 行）；观察器故障不得写产品数据目录；每次运行新建隔离目录（测量报告第 9 行）。

## 6. 失败与回退边界

### 6.1 降级与回退对照

| 情形 | 处置 | 记录 / 退出码 |
|---|---|---|
| 语义不明确：无任务级完成信号 | 只记 D1/D2 代理量，不记收益 | `status=incomplete` |
| 时钟异常：QPC 频率缺失/为 0、tick 回退、跨时钟相减 | 拒绝换算，保留原始 ticks | `status=clock_error`（**配对层状态**：观察器不检查 QPC 频率是否为 0，源码 `:121` 未校验，也没有 clock_error 退出码；该状态仅在配对/采集层记录） |
| 目标丢失：`hwnd` 失效、PID 取不到、前台窗口为空 | 该试验不补匹配窗口 | `status=target_lost` |
| 未观测到完成：窗口内无 foreground/show/完成信号 | `t_done=-1`，不补结束时刻 | `status=incomplete` |
| 权限不足：钩子安装失败 | **立即停机**（不继续无钩子观察），仍写出汇总行、卸载已装钩子后退出；错误原因打印 stderr | 退出码 5（`response-a2-observe.cpp:144, 178-181`） |
| 用法/参数错误：未知 fault、flood-stop-ms/duration-ms/probe-ms 越界、未知参数、缺 `--out` | 拒绝执行，不创建输出文件 | 退出码 2（`:102, 106, 111, 115, 116, 118`） |
| 输出路径已存在（CREATE_NEW 拒绝覆盖） | 不写旧文件 | 退出码 3（`:119-120`） |
| 表头短写 | 关闭输出句柄，拒绝继续；关闭成功→4，关闭失败→6 | 退出码 4（`:129-131`） |
| flush / close 失败 | 标记输出失败，退出前清理钩子 | 退出码 6（`:182-183`） |
| 产品样本 flush 失败 / 阻塞 / 有待定行 | 导出拒绝打包 | `ExpExport` 返回 0（`nm_exp.cpp:1630-1631, 1658-1659`） |
| 动作账 schema 错误 | 导出中止 | `ExpExport` 返回 -1（`nm_exp.cpp:1671`） |

### 6.2 硬约束

- 不伪造、不补齐：缺失值写 `-1` / `null` / 未知；旧行不反推场景（`nm_exp.cpp:702, 728`）；探针往返不得记成完成延迟。
- 未知或过期数据不得当作零收益（动态控制文档第 25 行）；温度类读数取不到不填 0（`nm_status.h:8`），响应量沿用同一哨兵纪律。
- 观察器不写产品数据目录；隔离目录每次新建，旧 CSV 不覆盖（测量报告第 9、16 行）。
- 未测量前台响应前，`evaluation_scope` 维持资源观察口径，`response_benefit` 保持空值。

## 7. 最小实施步骤清单

每步可独立验收；涉及 `src/` 的改动属于后续实施期，本设计文档阶段不触源码。

### 步骤 1：冻结观察器记录口径

- 涉及文件：`work/diag/response-a2-observe.cpp`（只读参考）；本文档第 1–2 节。
- 动作：核对 CSV 列、事件名全集、时钟口径、退出码、溢出汇总行。
- 验收判据：文档行号与源码一致；样例 CSV 可按 schema 解析；事件名集合与 `EventName` 分支闭合。

### 步骤 2：冻结试验记录 schema

- 涉及文件：`docs/response-a2-trial-record-schema.md`、`src/nm_resp_capture.h`；本文档 2.4。
- 动作：冻结字段名、类型、单位、时钟来源、缺失哨兵。
- 验收判据：字段表齐全；与 `samples.csv`、`actions.csv` 既有列不冲突；缺失值哨兵与第 6.2 节一致。

### 步骤 3：配对/采集层实现

- 涉及文件：`src/nm_resp_capture.h`、`src/nm_resp_capture.cpp`、`tools/resp-capture-selftest.cpp`；读取观察器 CSV 与产品账本（只读）。
- 动作：按 `t0` 切动作/无动作窗口；执行场景与负载匹配检查；产出试验记录。
- 验收判据：配对记录可复现；不可配对照判为 `incomparable`；未测量不出响应收益；不回填缺失完成时刻。

### 步骤 4：动作账尾部响应列对接

- 涉及文件：`src/nm_exp.h`、`src/nm_exp.cpp`（实施期改动）。
- 动作：按尾部追加方式新增响应列；同步 `ActionCsvSchemaOk` 列数校验；`ExpActBegin` / `ExpActEnd` / `ExpActFinalize` 链路回填一致。
- 验收判据：新列追加尾部、老行位置不变；回填/撤行/自愈逻辑不覆盖新列；schema 校验通过。

### 步骤 5：导出对接

- 涉及文件：`src/nm_exp.cpp`（`ExpExport`）。
- 动作：仅配对通过时填 `response_benefit`；否则保持 `null`；`recommended=false`；`report.md` 口径段与响应测量口径一致。
- 验收判据：未测量/不可比/观察中行均为空值；导出快照 generation 一致性口径不被破坏；失败路径不写出半成品。

### 步骤 6：成本与故障回归

- 涉及文件：`diag/response-a2-observe.cpp`；隔离 fixture。
- 动作：核对观察者 CPU、内存、事件频率在第 5 节预算内；故障注入覆盖退出码 3 / 4 / 5 / 6。
- 验收判据：溢出 fixture 保持 4096 行口径（测量报告第 39 行）；失败退出码与第 6.1 节一致；观察者常态占用不抬高产品基线。

### 步骤 7：验收边界归档

- 验收判据：未测量保持 `null`；不可比/未知规则落地；本文档与测量报告、系统闭环审计、动态控制证据与验收文档口径一致。

### 7.1 口径修正记录（集成期，2026-12-16）

按流 C 的 `schema_audit` 复核结论，本文档完成以下 7 条修正：

1. **2.3 启动元数据**：删除「stdout 与记录头一致」导语，按 stdout（仅 `qpc_frequency`）、CLI 参数（`duration_ms` / `probe_ms`）、进程退出码（`exit_code`）、CSV 汇总行（`dropped`）四类分列。
2. **6.1 退出码 5**：钩子安装失败改为「立即停机，仍写汇总行、卸载已装钩子后退出 5」，不再是「降级为无钩子运行」。
3. **6.1 补退出码 2**：用法/参数错误返回 2，不创建输出文件（源码 `:102, 106, 111, 115, 116, 118`）。
4. **dropped 宽度**：2.1 / 2.3 明确观察器落盘经 `static_cast<DWORD>` 写入 `object_id`（uint32），内部 `g_dropped` 为 uint64；4096 环形缓冲下 >2^32−1 不可达，文档按 uint32 落盘口径描述。
5. **探针空前台分支**：1.1 补注 `GetForegroundWindow()==0` 时记 `wm_null_timeout` 且 `hwnd=0`、`pid=0`。
6. **fixture CLI**：5.1 增补 `--fixture-overflow` / `--fixture-flood` / `--fixture-flood-stop-ms` / `--fixture-fault` 一行（仅测试、不注入输入、退出码 2/4/6）。
7. **clock_error 归属**：6.1 注明 `clock_error` 为配对层状态；观察器不检查 QPC 频率为 0，也没有对应退出码。

## 8. 集成实现记录（2026-12-16）

- **Trial ↔ 28 列 resp_* 接线**：`src/nm_resp_bridge.h` 提供 `TrialToActionTail` / `ActionTailToTrial` / `AttachTrialToLastAction` / `RecordPair`。默认哨兵与 `ActPadRow` 一致（`-1,-1,-1,-1,none,-1,,0,-`）。`ExpActSetResponse` 只改 `actions.csv` 最后一行尾部 9 列，前 19 列不动。
- **配对存证**：`data\resp_pairs.csv`（表头 `ver,trial_id,pair_trial_id,match,status,level,t_input,t_done,qpc_frequency,source`），由 `ExpRespRecordPair` 追加，512 KiB 上限轮转只留表头。
- **导出判定**：`ExpExport` 仅当 `resp_pairs.csv` 存在某条记录 `match=matched && status=ok && level=D3 && t_input>=0 && t_done>t_input && qpc_frequency>0 && pair_trial_id` 非空，且 `actions.csv` 存在同 `ver`、同 `resp_source`、同 `input/done/level/status` 的 28 列行时，填 `response_benefit={"verdict":"paired_ok",...,"action_response_ms":(t_done-t_input)*1000/qpc_frequency,"source":...}` 并将 `evaluation_scope` 记为 `resource_observation+response_measurement`；否则 `response_benefit=null`、`evaluation_scope=resource_observation`。`recommended` 恒为 `false`。配对文件缺失=未测量（全部 null），存在但读失败按导出 IO 失败返回 0。
- **自动基线窗**：`FindBaselineCandidates` 以样本时刻为起点取 `[t0, t0+75]`，跳过与任意动作禁区 `[action.t0-60, action.t0+75]` 重叠的区间，区间互不重叠；场景一致、有效 CPU 档 ≥2 的区间按 `CompareMatched` 给 `matched` / `incomparable-load` / `incomparable-scene` / `insufficient-samples`。
- **QPC ↔ Unix 桥接**：`QpcUnixBridge` 锚点成对采样；`QpcToUnixSeconds` / `UnixToQpcTicks` 只做相对锚点的 QPC 增量除以频率（或 unix 秒差乘频率），目标早于锚点或频率≤0 返回 false（未知）。
- **D3 首帧通道**：`D3Frame{state, done_ticks, detail}` + `ResolveD3Ticks`（仅 `Acquired && ticks>=0` 有效）+ `MakeActionTrialWithD3`。通道不可用/非法 tick 一律按未知处理：`done_level` 不升 D3、`t_done=-1`、`status=incomplete`。

## 附录 A. 已核对源码符号一览

| 文件 | 行号 | 符号 / 字段 | 说明 |
|---|---|---|---|
| `work/diag/response-a2-observe.cpp` | 8 | `Record` | 观察者记录结构：`qpc,event,hwnd,pid,objectId,childId,x,y` |
| 同上 | 9 | `kCapacity = 4096` | 环形缓冲区容量 |
| 同上 | 12 | `g_dropped` | 丢弃计数 |
| 同上 | 36-47 | `EventName` | 事件名枚举分支 |
| 同上 | 48 | `Enqueue` | 入队与溢出丢弃 |
| 同上 | 54 | `WinEventProc` | WinEvent 回调 |
| 同上 | 58 | `MouseProc` | 低级鼠标钩子回调 |
| 同上 | 73 | `WriteRecord` | 单行序列化 |
| 同上 | 82 | `Drain` | 缓冲排空 |
| 同上 | 128 | CSV 表头 | `qpc_callback_delivery_ticks,event,hwnd,pid,object_id,child_id,x,y` |
| 同上 | 142-143 | `SetWinEventHook` | 前台/显示事件钩子 |
| 同上 | 163-171 | 探针块 | `WM_NULL` 往返与超时记录 |
| 同上 | 178 | 汇总行 | `object_id` = 丢弃条数 |
| `src/nm_exp.h` | 21-24 | `EXP_WIN_SEC` 等 | 观察窗与面板条数常量 |
| 同上 | 26-44 | `NmProfile` | 策略库结构体 |
| 同上 | 89-90 | `ExpSample` | 样本写入口 |
| 同上 | 96 | `ExpAction` | 台账写入口 |
| 同上 | 100-109 | `NmActionRow` | 动作账结构体 |
| 同上 | 110-123 | `ExpActBegin/End/Abort/SweepStale/Finalize/Last/RecentActions` | 动作账链路 |
| 同上 | 84 | `ExpExport` | 四件套导出入口 |
| `src/nm_exp.cpp` | 387-391 | `Samp` | 样本结构体 |
| 同上 | 517 | `SAMP_HEADER` | `samples.csv` 表头 |
| 同上 | 518 | `ACT_HEADER` | `actions.csv` 表头（19 列） |
| 同上 | 758 | 16 MB 上限 | `samples.csv` 文件轮转 |
| 同上 | 837-856 | `ExpSample` 实现 | 攒批与落盘 |
| 同上 | 858-870 | `ExpAction` 实现 | `ledger.csv` 追加 |
| 同上 | 2077-2337 | 动作账各实现 | Begin/End/Abort/Sweep/Finalize/Parse/Recent |
| 同上 | 2104 | 260 行上限 | `actions.csv` 轮转 |
| 同上 | 1614 | `ExpExport` 实现 | 快照固定、四件套写出 |
| 同上 | 1671 | schema 校验失败 | 返回 -1 |
| 同上 | 1897 | `response_benefit` | `bundle.json` profiles 项，现状 `null` |
| `src/nm_response.h` | 5-12 | `NmResponse` | 本程序消息泵探针结构体 |
| 同上 | 14 | `NmResponseAck` | 回执写入 |
| 同上 | 21 | `NmResponsePending` | 待回执判定 |
| 同上 | 27 | `NmResponsePoll` | 探针轮询与投递 |
| 同上 | 47 | `NmResponseWindow` | 60 s 窗口统计 |
| `src/nm_status.h` | 30-58 | `NmStatus` | 状态快照结构体 |
| 同上 | 54 | `uiResponseMs` | 最近回执时长 |
| 同上 | 55 | `uiResponseTick` 等 | 回执/待回执/次数/峰值字段 |
| 同上 | 425 | `self_response` | 导出 JSON 段 |
| 同上 | 327-331 | `responseLine` | 文本响应行 |
| `src/NotchMon.cpp` | 302 | `WM_NM_RESPONSE` | 探针消息号 |
| 同上 | 304 | `g_response` | 探针实例 |
| 同上 | 4797 | `kScenTag` | 场景标签表 |
| 同上 | 4922 | `ScenTag` | 场景标签取值 |
| 同上 | 6468-6472 | 快照回填 | 响应字段写入 `NmStatus` |
| 同上 | 7360 | 回执处理 | `NmResponseAck` 调用 |
| 同上 | 7669 | 探针轮询 | `NmResponsePoll` 调用 |
| 同上 | 7741-7777 | `IdleThreadProc` | 采样线程与 10 s 节拍 |

## 附录 B. 参考材料

- 测量报告：`work/docs/response-a2-measurement.md`（外部观察器口径、隔离 smoke 结果、证据边界）。
- 观察器源码：`work/diag/response-a2-observe.cpp`（只读）。
- `docs/系统闭环审计-2026-12-15.md`：闭环缺口、噪声分类、三环隔离、证据门槛。
- `docs/动态控制证据与验收-2026-12-15.md`：信号口径、动作优先级、配对门槛与回退边界。
- `docs/UI-实验台-v1.md`：实验台三页签、数据层与对比口径。
- Microsoft 引用：
  - QPC 高分辨率时间戳：<https://learn.microsoft.com/en-us/windows/win32/sysinfo/acquiring-high-resolution-time-stamps>
  - `SetWinEventHook`：<https://learn.microsoft.com/en-us/windows/win32/api/winuser/nf-winuser-setwineventhook>
  - 前台事件常量：<https://learn.microsoft.com/en-us/windows/win32/winauto/event-constants>
  - WPR 与 ETW 概览：<https://learn.microsoft.com/en-us/windows-hardware/test/wpt/introduction-to-wpr>
  - `logman create trace`：<https://learn.microsoft.com/en-us/windows-server/administration/windows-commands/logman-create-trace>
