# UI 接入 v1：到哪一步了

> 口径：`docs\UI-最终方案.md` 定稿 v1；验收缺口见 `docs\UI-验收-v1.md`。
> 本轮只做 P0（拆模块、登记 ADR-7）与 P1a（真值装填），动作与开关一律留到 P2。
> 一句话：**界面能开、数字是真的、没接的地方都写在脸上。**

## 1. 改了什么

| 位置 | 内容 |
|---|---|
| `src\nm_panel.h` | 新增。`NmPanelInput`（面板的全部输入）+ `NmPanelPullFn` + 四个导出函数 |
| `src\nm_panel.cpp` | 新增。由 `ui\ui_proto.cpp` 接入：`BuildLive()` 把真值装进原 `Scen`，`BuildRules()` 用真阈值；`#ifdef NM_PANEL_TOOL` 才保留 `wWinMain`（截图/自测） |
| `src\NotchMon.cpp` | 新增 `Panel2Pull()`；`--panel2` 调试口起新版面板；**旧管理页仍是默认入口**（`PanOpen` 原样），避免未接线的版本顶掉日常动作页；`PdhInit` 增 `\Processor(_Total)\% DPC Time`；`LoadGuardCfg` 记 `g_cfgFromParams` |
| `ARCHITECTURE.md` | ADR-7 + 面板单列预算 2,400 行 |
| `ENGINEERING.md` | §3 构建命令改成两条；§7 记本轮变更与五个坑 |

旧 584×488 面板（`PanPaintReal` 起）暂留源码但没有调用点，**P2 删除**（约 300 行）。

## 2. 现在是真的

- 状态带 12 格：CPU（`g_cpuEma`）、内存、可用、待机（Normal+Reserve）、空闲、硬缺页（`pagesInPerSec`，首拍写 —）、DPC（新计数器）、队列（`AgentQueue()`）、频率/温度（`g_freq`/`g_temp`，断线写 —）、句柄（`GetGuiResources`）、采样年龄（`g_led.at`）。
- 简版三词判据只看容量：危险 = 可用 < 阈值一半或空闲 < 100 MB；开始紧 = 可用 < 阈值或待机 ≥ 清理阈值或空闲 < 300 MB；否则还够用。队列只影响"护栏"徽标，不改三词。
- 头部：版本取 `NM_VER_STR`（不再写死 5.8.1）；参数来源按 `g_cfgFromParams` 如实标 `params.json` / `NotchMon.ini`；采样过期（>10 s）出黄条。
- 规则表 7 行的阈值全部来自 `params.json`（读不到才退回 ini）：可用/缺页、待机、闲置判据（`trim_idle_s`、`trim_ws_mb`、`trim_max_per_round`）、护栏（`queue_factor` × `logical_cores`、`freq_floor_pct`）、危险区（`cooldown_normal_s` → `cooldown_danger_s`）。
- Agent 行改为 ADR-6 口径：`→ 只让路，不降速`（对外 EcoQoS 已砍）。

## 3. 现在明确没有（界面上也这么写）

| 位置 | 现在显示 | 什么时候接 |
|---|---|---|
| 7 行开关 | "未接线"，点击无效 | P2：gate 真实路径 + `guard.log` 留 `规则关闭，跳过` |
| 上次 / 结果列 | "— / 未记账" | P3：撤销台账落地后回填 |
| 一键优化按钮 | "秒级 · 按钮未接线（P2）"，只闪 200 ms | P2：`Optimize.ps1` 单动作入口 + 进度回传 |
| 撤销可逆动作 | "台账未接" | P3：只把"收页"进撤销台账（清待机物理不可回） |
| 简版页脚 | "上一轮 — · 救回 — · 未记账" | P3 |
| 进程表 / 趋势 / Agent 卡 | 原型示例值（P1b 换真数据） | P1b |

## 4. 验证记录（本机 144 DPI）

- 联编 exit 0（主 `.cpp` + 面板两个 TU，`-lmsimg32`）。
- `diag\NotchMon_p2.exe --panel2` → 窗口 840×630，截图数字与 `nm status` 同源；页脚写"未记账"；进程 `Responding=True`。
- 行数：主 `.cpp` 5,701（含未删的旧面板约 300 行，P2 回落），面板 2,533。
- 验证副本在 `diag\` 时 `params.json` 读不到（`PathUnder` 以 exe 所在目录为根），面板如实显示"ini 回落"——这正好证明了来源标注是活的，不是装饰。

## 5. 下一步（按代价从低到高）

1. **P1b 数据面**：左栏守护/账本/近 6 小时趋势三卡、进程表 5 行（四语义 chip）、Agent 卡四组实验，全部换成 `g_led`、`IdleEnt`、`agentlab_*.json` 的真值；专业面板真机点开逐格核对（本轮点击注入被前台窗口抢走，未做成）。
2. **P2 动作面**：`g_sw[]` gate `GuardStep` 的七个分支 + 每次跳过写 `guard.log`；一键优化走 `Optimize.ps1` 单动作参数；进度从脚本回传（不伪造）。同时删除旧 `PanPaintReal` 一套。
3. **P3 台账**：`Accept`/`Rebound` 落 `diag\ledger.csv`，面板"上次 / 结果 / 撤销"从 CSV 读；清待机标"不可回"。
4. **P4 出包**：版本抬 5.9.0，重编四件套、同步 `src\backup\new\` 与 `restore.ps1`、更新 README 指纹与截图。

## 6. 复现命令

```powershell
# 联编（ADR-7 之后必须两个 TU 一起编）
& "E:\app\MinGW\bin\g++.exe" -O2 -s -mwindows -municode -finput-charset=UTF-8 `
  -o diag\NotchMon_p2.exe src\NotchMon.cpp src\nm_panel.cpp `
  -lgdi32 -luser32 -lshell32 -lpdh -lole32 -loleaut32 -lpsapi -lmsimg32

# 起面板（工作目录必须是仓库根，否则读不到 data\params.json）
Start-Process "D:\Wu\NotchMon\diag\NotchMon_p2.exe" -ArgumentList '--panel2' -WorkingDirectory "D:\Wu\NotchMon"

# 面板工具版（截图 / 自测，不进主程序）
& "E:\app\MinGW\bin\g++.exe" -O2 -s -municode -finput-charset=UTF-8 -DNM_PANEL_TOOL `
  -o ui\ui_proto.exe src\nm_panel.cpp -lgdi32 -luser32 -lmsimg32
```
