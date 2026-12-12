# UI 接入 v1：到哪一步了

> 口径：`docs\UI-最终方案.md` 定稿 v1；验收缺口见 `docs\UI-验收-v1.md`。
> 进度：P0 / P1a / P1b / P2 已落地（P2 = 7 行规则开关接真 gate）；P2b 动作面、P3 台账、P4 出包未做。
> 一句话：**界面能开、数字是真的、开关真的一按就停、没接的地方都写在脸上。**

## 1. 改了什么

| 位置 | 内容 |
|---|---|
| `src\nm_panel.h` | 新增。`NmPanelInput`（面板的全部输入）+ `NmPanelPullFn` + 四个导出函数 |
| `src\nm_panel.cpp` | 新增。由 `ui\ui_proto.cpp` 接入：`BuildLive()` 把真值装进原 `Scen`，`BuildRules()` 用真阈值；`#ifdef NM_PANEL_TOOL` 才保留 `wWinMain`（截图/自测） |
| `src\NotchMon.cpp` | 新增 `Panel2Pull()`；`--panel2` 调试口起新版面板；**旧管理页仍是默认入口**（`PanOpen` 原样），避免未接线的版本顶掉日常动作页；`PdhInit` 增 `\Processor(_Total)\% DPC Time`；`LoadGuardCfg` 记 `g_cfgFromParams` |
| `ARCHITECTURE.md` | ADR-7 + 面板单列预算（当前 2,645 / 上限 2,650） |
| `ENGINEERING.md` | §3 构建命令改成两条；§7 记 P0/P1a、P1b、P2 三段变更与各自踩的坑 |

旧 584×488 面板（`PanPaintReal` 起）暂留源码但没有调用点，**P2b 删除**（约 300 行）。

## 2. 现在是真的

- 状态带 12 格：CPU（`g_cpuEma`）、内存、可用、待机（Normal+Reserve）、空闲、硬缺页（`pagesInPerSec`，首拍写 —）、DPC（新计数器）、队列（`AgentQueue()`）、频率/温度（`g_freq`/`g_temp`，断线写 —）、句柄（`GetGuiResources`）、采样年龄（`g_led.at`）。
- 简版三词判据只看容量：危险 = 可用 < 阈值一半或空闲 < 100 MB；开始紧 = 可用 < 阈值或待机 ≥ 清理阈值或空闲 < 300 MB；否则还够用。队列只影响"护栏"徽标，不改三词。
- 头部：版本取 `NM_VER_STR`（不再写死 5.8.1）；参数来源按 `g_cfgFromParams` 如实标 `params.json` / `NotchMon.ini`；采样过期（>10 s）出黄条。
- 规则表 7 行的阈值全部来自 `params.json`（读不到才退回 ini）：可用/缺页、待机、闲置判据（`trim_idle_s`、`trim_ws_mb`、`trim_max_per_round`）、护栏（`queue_factor` × `logical_cores`、`freq_floor_pct`）、危险区（`cooldown_normal_s` → `cooldown_danger_s`）。
- Agent 行改为 ADR-6 口径：`→ 只让路，不降速`（对外 EcoQoS 已砍）。
- 7 行开关里 6 行是真开关（`[rules]` 段读写 + `GuardStep`/`AgentTick` gate，P2 落地）；第 4 行"闲置判据"仍写"未接线"，见 §3.2。

## 3. 现在明确没有（界面上也这么写）

| 位置 | 现在显示 | 什么时候接 |
|---|---|---|
| 7 行开关第 4 行 | "未接线"，无命中区 | P2b：`Optimize.ps1` 分级收页接线后才可打开 |
| 上次 / 结果列 | "— / 未记账" | P3：撤销台账落地后回填 |
| 一键优化按钮 | "秒级 · 按钮未接线（P2）"，只闪 200 ms | P2b：`Optimize.ps1` 单动作入口 + 进度回传 |
| 只清待机 / 只收页 | 卡片有、无单动作入口 | P2b：脚本侧补两个单动作参数 |
| 撤销可逆动作 | "台账未接" | P3：只把"收页"进撤销台账（清待机物理不可回） |
| 简版页脚 | "上一轮 — · 救回 — · 未记账" | P3 |
| 进程表 / 趋势 / Agent 卡 | 进程表与趋势已是真值（P1b 落地）；Agent 卡四组实验仍是示例值 | P2b/P3 |

## 4. 验证记录（本机 144 DPI）

- 联编 exit 0（主 `.cpp` + 面板两个 TU，`-lmsimg32`）。
- `diag\NotchMon_p2.exe --panel2` → 窗口 840×630，截图数字与 `nm status` 同源；页脚写"未记账"；进程 `Responding=True`。
- 行数：主 `.cpp` 5,837（含未删的旧面板约 300 行，P2b 删完回落），面板 2,645（上限 2,650）。
- P2 开关实测（144 DPI）：点第 2 行 → `diag\NotchMon.ini` 生成 `[rules] r_hardfault=0`，`diag\diag\guard.log` 落 `00:38:14 规则 | 硬缺页 → 关（面板点击，已写 NotchMon.ini）`；再点 → `r_hardfault=1`、日志 `→ 开`。点第 4 行（未接线）ini 与日志都不动。点第 5 行只写 `r_queue`（`00:40:26 规则 | 并发护栏 → 关`），`r_hardfault` 不动。
- 验证副本在 `diag\` 时 `params.json` 读不到（`PathUnder` 以 exe 所在目录为根），面板如实显示"ini 回落"——这正好证明了来源标注是活的，不是装饰。

### 3.1 P1b 落地（2026-12-12 深夜，真机核对）

| 区块 | 现在是真的 | 来源 | 还差什么 |
|---|---|---|---|
| 账本三行 | 池 `1.59 GB` / 非分页 `0.95 GB`、待机 / 空闲、Commit 18.1 / 29.0 GB | `g_led.pagedMB/nonpagedMB`、`standby*`、`freeZeroMB`、`commitMB` | 私有合计写"—（待 P3 落账）"，要逐进程累加 |
| 进程判定 | 真名 + WS + CPUΔ：`WorkBuddy-app.exe 5.25 s 785 MB 在算·W`、`MsMpEng.exe 15.87 s 591 MB`、`audiodg.exe 0.00 s 可降速` | `g_idle[]`（IdleSample 现成枚举，按 WS 降序前 5） | 类型列写"—"（无证据不猜）；un-touchable / 有声会话两档未接 |
| 近 6 小时 | 改成"近 N 分钟 · 每 10 s 一档 · 内存内"，线是真档 | `Panel2Pull()` 里 24 槽环形（每 10 s 落一档，最多 4 分钟） | 真正的 6 小时要落盘（P3 与 ledger 一起做）；不足两档写"还没攒够两档" |
| 本轮清单 | 空态："本轮 0 条：动作台账还没落盘（P3 才写 ledger.csv）" | —— | P3 落 `ledger.csv` 后按时间倒序 5 条 |
| 趋势量程 | 顶格写"2.4 GB 满格"，按实际最大值 ×1.15 自适应 | 环形里的真值 | —— |

副作用与坑（已复现）：`--panel2` 调试口不跑主定时器，`g_idle` 为空 → 面板在 `Panel2Pull()` 里按同一 10 s 节拍补拍 `IdleSample()`（与主循环同一函数，不另写枚举）；补拍期间 UI 线程会被占住一拍，点击注入要等它跑完再点。

顺带修掉一个 P1a 遗留缺陷：工具版 `g_swLive` 默认是 `false`，导致 `--selftest` 的两项（开关独立 / 命中区回查）一直是 FAIL；改成工具版默认 `true`、接入版每拍由 `in.switchesLive` 覆盖后，自检回到"全部通过"。

### 3.2 P2 落地：7 行开关真 gate（2026-12-13 凌晨，真机核对）

| 行 | `[rules]` key | 现在点下去会发生什么 | 证据 |
|---|---|---|---|
| 可用触底 | `r_avail` | 总闸。关掉后整轮守卫直接 return，任何动作都不做 | `GuardStep()` 首段 |
| 硬缺页 | `r_hardfault` | 关掉后"硬缺页 > 2000/s"这条判据不再触发，只剩可用触底 | 点一次 ini 变 `r_hardfault=0`，日志 `规则 | 硬缺页 → 关` |
| 待机膨胀 | `r_standby` | 关掉后不再拿"待机 < 1293 MB"当附加条件 | `GuardStep()` 第三段 |
| 闲置判据 | `r_idle` | **未接线**：这一行的动作在 `Optimize.ps1` 的分级收页里，本进程无处 gate；点上去无命中区 | 点第 4 行 ini 与日志都不动 |
| 并发护栏 | `r_queue` | 关掉后不再因"队列 > 3×8"跳过本轮 | 点一次只多 `r_queue=0`，日志 `规则 | 并发护栏 → 关` |
| 危险区放宽 | `r_danger` | 只改冷却：关掉后一律用常规 240 s，不再在可用×2 低于阈值时降到 60 s | `LoadGuardCfg()` 读 `cooldown_danger_s`，`cdNeed` 三元 |
| Agent 模式 | `r_agent` | 关掉后 `AgentTick()` 顶部直接返回，自发动作全停 | `AgentTick()` 首段 |

口径四条：① 写的是 `NotchMon.ini` 的 `[rules]` 段（面板显示"改动即写 NotchMon.ini"不是空话）；② 启动时 `RulesLoad()` 读回，不存在"点完重启又全开"；③ 同一条规则一分钟最多一条日志，守卫真跳过时写 `规则 | X 关闭，跳过…`；④ 第 4 行照旧画"未接线"、不做假开关，这条是 ADR-7 的硬约束。

### 3.3 P2b 落地：一键优化接真入口（2026-12-13 凌晨，真机核对）

按下去走的是旧面板同一条路：`schtasks /run /tn NotchMonOptimize`（Highest 运行，不弹 UAC）；任务没装或 rc≠0 才直跑 `Optimize.ps1 -Safe -NoElevate`。

| 环节 | 现在是真的 | 来源 |
|---|---|---|
| 启动 | 日志落 `动作 \| 一键优化（面板点击，已投递计划任务 NotchMonOptimize）` | `PanelOptRun()` |
| 进度 | 按钮副行与页脚都写脚本的阶段和剩余秒：`准备中 · 剩 11x s` → `静观中` → `收工作集` → `复核中` | `optimize_progress.txt`（`prog\|阶段\|总秒\|起于 unix 秒`），`CardProgress()` 解析，`progPct = 已用/总秒` |
| 防连点 | 进度文件在、且年龄 < 300 s + 60 s 时再点不投递；`g_proc` 非空时同样挡 | `OptBusyByProgress()` |
| 结束 | 脚本删掉进度文件，面板自动回 `一键优化 · 1.3 s`，页脚回「参数在生效」 | 文件消失即结束信号 |
| 旁证 | 待机从 `2.4 GB` 掉到 `325 MB` | 提权清待机确实执行 |

配套改的两处「假文案」：按钮禁用原因原来是写死的 `优化进行中 · 剩 4 s`，改成读 `s.progText`；页脚原来固定印 `12:31:02 配置 | params.json …`，live 时改成「参数在生效（左栏「阈值来源」写明来自哪一份）」。

还有一处脚本缺陷顺手补了：`Optimize.ps1` 的兜底 `WScript.Shell.Popup($msg, 0, ...)` 是永不关的模态框，计划任务里没界面时会一直挂着，任务卡 Running，之后每次 `/run` 都被忽略（点一下没反应）。改成 8 秒自动关，实测任务在脚本结束后约 11 秒回 `Ready`。新面板还不写 `optimize_result.ack`、也没有结果卡（P3 才做），所以这条兜底路径现在每次都会走。

## 5. 下一步（按代价从低到高）

1. **P2b 收尾**：补「只清待机 / 只收页」两个单动作入口（脚本侧加参数 + 面板传 idx）；删旧 `PanPaintReal/PanPaint/PanProc` 约 300 行（删完主 `.cpp` 从 5,927 回 5,500 以内）；第 4 行「闲置判据」接脚本后可转真开关；Agent 卡四组实验换真值。
2. **P3 台账**：`Accept`/`Rebound` 落 `diag\ledger.csv`，面板"上次 / 结果 / 撤销 / 本轮清单 / 私有合计"从 CSV 读；趋势改 6 小时落盘；清待机标"不可回"；新面板补写 `optimize_result.ack` 并把结果画成卡（兜底弹框就能退场）。
3. **P4 出包**：版本抬 5.9.0，重编四件套、同步 `src\backup\new\` 与 `restore.ps1`、更新 README 指纹与截图。
4. **已决（P2c）**：默认入口切到新面板——托盘「管理页…」与任务栏药丸左键都进 `Pan2Open()`，`--panel` 留作旧页回退；旧面板残块待 P4 一并删除。

## 3.4 P2c：窗口控制与设置项（按用户诉求补）

用户原话两条：一是面板没有最小化/关闭，"只能去托盘那里点"；二是软件跑着却没有任务栏状态条、软件内也没有"显示哪些东西 / 开机自启"这类开关。落法：

1. **− / ×**：两页顶栏最右侧各加一颗方钮。− 走系统 `SW_MINIMIZE`（任务栏按钮保留，点回来复原），× 走 `NmPanelHide()`（只藏窗口、保活面板对象，托盘图标继续）。面板保持 `WS_EX_APPWINDOW`，所以最小化后在任务栏能找回，不用去托盘。
2. **设置浮层**（`DrawSetSheet()`，点顶栏「设置」开合，Esc 或点空白关）：三项——任务栏条 / 开机自启 / 守护。整行可点，不要求戳中小开关。
3. **任务栏条**：和托盘「显示位置」同一把闸 `SetShowMode(1|2, true)`，关掉写 `[ui] mode=off`、开写 `taskbar`；开关旁补一句"此刻可见/不可见"，判据是 `IsWindowVisible(g_tb)`，不是按钮自己的记忆。
4. **开机自启**：`HKCU\...\Run` 值 `NotchMon` = `"<exe>" --tray`；删除时把"本就没有"也当成功。
5. **守护**：`g_guardOn` 现落 `[guard] on=0/1`，启动 `LoadGuardCfg()` 读回；环境变量 `NOTCHMON_GUARD=0` 仍是最高否决（调试临时关不被 ini 翻回来）。
6. **默认入口**：托盘「管理页…」与任务栏药丸左键从 `PanOpen()` 切到 `Pan2Open()`；`--panel` 仍开旧页作回退，旧面板残块暂不删。

真机验证（`diag\NotchMon_p2c.exe`，工作目录仓库根）：托盘 + `NotchMonTaskBar` 可见 + 面板同开；设置浮层三项按真实状态显示；点「守护」→ `[guard] on=0` 落盘、`guard.log` 记 `守护 关（面板点击）`；点「开机自启」→ 注册表值删除、日志记 `已删除`（随后已恢复用户原有项）。

已知未收口：设置按钮与整行的像素命中在 144 DPI 下有约一行的偏差（整行可点后只剩"设置按钮本身"一处的坐标待用截图复核），不影响其它入口。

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
