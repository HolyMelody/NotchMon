# 试验记录 schema 冻结清单（步骤 2）

- 冻结日期：2026-12-16
- 适用范围：Response A2 配对/采集层（`src/nm_resp_capture.h/.cpp`）产出的试验记录。
- 口径来源：`response-a2-integration-design.md` 第 1–4、6.2 节；观察器 CSV 口径见
  `diag/response-a2-observe.cpp`（只读）。
- 兼容性：本 schema 与 `samples.csv` 既有 9 列（`t,avail,standby,free,hardfault,commit,cpu,queue,scen`）、
  `actions.csv` 既有 19 列均不冲突；试验记录单列存放，不并入既有账本列。

## 1. 冻结字段表

| 字段 | 类型 | 单位 / 时钟来源 | 含义 | 缺失哨兵 |
|---|---|---|---|---|
| `trial_id` | string | — | 运行内唯一试验号；动作窗 `A<下标>`，基线窗由调用方分配 | 必有，无哨兵 |
| `arm` | enum string | — | `action`（动作窗口）/ `baseline`（无动作窗口） | 必有 |
| `scene` | enum string | — | `other` / `office` / `heavy` / `unknown`，对齐产品 `ScenTag` | `unknown` |
| `t_input` | int64 | QPC ticks | 输入事件时刻（`mouse_down` 回调交付） | `-1` |
| `t_fg` | int64 | QPC ticks | 前台变化时刻（`foreground` 回调交付） | `-1` |
| `t_show` | int64 | QPC ticks | 窗口显示时刻（`object_show` 回调交付） | `-1` |
| `t_done` | int64 | QPC ticks | 任务级可见完成时刻；仅独立帧/任务通道可写 | `-1` |
| `done_level` | enum string | — | `D1` / `D2` / `D3` / `none` | `none` |
| `probe_ms` | int32 | ms（探针代理量） | WM_NULL 往返时长均值；探针未开启记 `-1` | `-1` |
| `status` | enum string | — | `ok` / `incomplete` / `target_lost` / `incomparable` / `clock_error` | 必有 |
| `dropped` | uint64 | 条 | 本次运行丢弃条数，来自 `queue_overflow` 汇总行 | `0` |
| `source` | string | — | 观察器 CSV 路径与行号（`路径:行号`） | 必有 |

## 2. 闭合语义补充字段

下列字段为闭合语义补充，不改写第 1 节已有字段名，也不并入 `samples.csv` / `actions.csv` 既有列。

| 字段 | 类型 | 单位 / 时钟来源 | 含义 | 缺失哨兵 |
|---|---|---|---|---|
| `qpc_frequency` | int64 | ticks/s | QPC 频率，启动元数据取得；`0` 表示缺失/不可用 | `0` |
| `anchor_t0` | int64 | QPC ticks | 配对锚点（动作窗 = `mouse_down` 时刻；基线窗不填） | `-1` |
| `pair_trial_id` | string | — | 配对对侧试验号；未配对为空串 | `""` |
| `match` | enum string | — | `matched` / `unmatched` / `n/a` | `n/a` |
| `cpu_win_avg` | int32 | %（资源读数，非响应收益） | 窗内 `samples.csv` CPU 均值 | `-1` |

## 3. 时钟与换算纪律

1. 所有 QPC 字段同源同频；频率缺失或为 0 时拒绝换算，记录原始 ticks，`status=clock_error`。
2. 观察器 QPC ticks 与产品账本 unix 秒（`samples.csv.t`）**不同源**，本层不提供任何
   QPC↔unix 换算函数，禁止跨时钟相减。
3. `wm_null_ok` / `wm_null_timeout` 行的 `object_id` 是往返 ticks，仅作消息泵响应代理，
   折算进 `probe_ms` 单列保留，绝不写入 `t_done`，不与 D1/D2 混算。
4. tick 回退（后一事件 ticks 早于前一事件）判 `clock_error`；派生时刻早于输入时刻同样判
   `clock_error`。

## 4. 状态判定优先级

自上而下命中即定，后一条不再覆盖：

1. `clock_error`：频率缺失/为 0、tick 回退、派生时刻早于输入时刻。
2. `target_lost`：`hwnd=0`、`pid=0`（前台窗口为空同此口径）；该试验不补配窗口。
3. `incomparable`：场景/前台程序/供电/温度/负载任一不匹配；不出收益差值，不补配窗口。
4. `incomplete`：无任务级完成信号；`t_done=-1`，只保留 D1/D2 代理量，不回填完成时刻。
5. `ok`：目标有效、时钟正常、配对匹配，且有独立任务级完成信号。

## 5. 完成级别口径

- `D1`：`t_fg` 存在；只证明焦点改变。
- `D2`：`t_show` 存在；显示通知代理，不是首帧延迟。
- `D3`：首帧可见，须独立桌面采集或帧 trace 通道；观察器自身不可测，本层不从观察器事件
  产出 `D3`。
- 记录结构刻意不提供 `benefit` / 资源差值字段；未测量、观察中、不可比、数据不足时
  响应收益保持空值。

## 6. 与既有账本列的边界

- `samples.csv` 9 列：`t,avail,standby,free,hardfault,commit,cpu,queue,scen`，本层只读。
- `actions.csv` 19 列：`t0,t1,kind,ver,avail0,sb0,avail1,sb1,cpu_b,cpu_a,cpu_pk,ok,mb,sec,scen,fz0,fz1,hf_b,hf_a`，本层只读。
- 窗口口径：动作窗回填到 `t0+75 s`；统计段 `t0+15 s .. t0+75 s`；负载相近带宽 ±25%
  （基准 CPU > 5% 时，对照均值落在 `[0.75·base, 1.25·base]` 内）。
