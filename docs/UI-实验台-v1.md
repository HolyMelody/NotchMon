# 实验台（策略实验闭环）v1

> 一句话：装机体检给一份起点，之后每换一组数就记一次账，等长窗口比完再决定要不要长期钉住。

## 1. 三页签

| 页 | 键 | 干什么 |
|---|---|---|
| 简版 | 560×420 | 一眼看状态，点「专业面板」进现状 |
| 现状 | 1400×860 | 状态带 + 守护 + 账本 + 7 行规则 + 动作 + 进程前 5；中栏底部是「当前策略」条 |
| 实验台 | 1400×860 | 全量策略表 + 并排对比 + 收益曲线 + 进出口 |

窗口尺寸没动：1400×860 的设计坐标不变，只是把原来的一页切成三页；页签在顶栏左侧（简版 / 现状 / 实验台），当前页青字 + 2px 底线。

## 2. 现状页的唯一改动

- 删掉「Agent 实验卡」（原 A/B/C/D 四组示例），右栏进程判定吃满高度。
- 中栏底部加「当前策略」横条：ver + 三数（可用 / 待机 / 冷却）+ 结论（观察中 / 更好 / 更差 / 不可比 / 持平）+ 窗口进度 + `调参` / `导出` / `实验台 →`。
- 守护卡、危险区放宽的阈值文案改为读 params.json 实值（原 647 / 1293 / 240 是原型硬编码）。

## 3. 数据层（`src/nm_exp.h` / `nm_exp.cpp`）

`data\` 下四类文件，都是本机自产、只认定长键：

| 文件 | 列 | 说明 |
|---|---|---|
| `params_<ver>.json` | 与 params.json 同构 | 一份策略；ver = `p` + `YYYYMMDDHHMMSS` |
| `profiles.csv` | ver,src,when,pinned,note | 策略库索引；src = probe / manual / import |
| `runs.csv` | run,applied_at,ver,prev | 每次「应用」记一行，`prev` 是上一份 |
| `samples.csv` | t,avail,standby,free,hardfault,commit,cpu,queue | 10 s 一档，16 MB 上限自轮转 |
| `ledger.csv` | t,kind,target,ok,mb | 动作账（apply / manual / import），8 MB 上限 |

保留策略：最近 50 份 + 钉住的永久保留；删 params 文件不动 runs。

## 4. 对比口径（写死，不解释成因果）

- 窗口 = 应用前后各 30 分钟（`EXP_WIN_SEC 1800`）。
- 窗口未满 → 「观察中」；样本 < 30 档 → 也「观察中」。
- 两窗 CPU 均值差 > 25% → 「不可比」。
- score = 可用低点差 + 待机峰值差 / 2；±200 MB 之外才判更好 / 更差，其余「持平」。
- 收益只做对比，不承诺因果；一次只动一组数（四键）。

## 5. 三个入口 / 一个出口

- **重新体检**：跑 `tools\nm_probe.ps1`，把机器看一遍，写一份 `params_<ver>.json`（src=probe）。
- **导入策略**：读固定 schema（`avail_low_mb` / `standby_purge_mb` / `cooldown_normal_s` / `hardfault_high_s`），以当前 params.json 为底稿只换这四键，**只生成候选、不自动应用**。
- **手动调参**：四键小步进浮层（步进 50 / 100 / 30 / 500，范围 200–8000 / 50–8000 / 60–3600 / 500–20000），点「生成并应用」会写一份 `p<时刻>`（src=manual）并立即生效（`ParamReset` + `LoadGuardCfg`，不用重启）。
- **导出**：`data\export\<stamp>\` 四件套 —— `report.md` / `bundle.json` / `samples.csv` / `actions.csv`，导出后打开目录。

`bundle.json`（v2）给 AI 的内容：`machine`（RAM / 提交上限 / 核数 / 最高频率）、`current`（当前 ver 与应用时刻）、`profiles`（每份的完整六键 + 窗口收益 + 样本数）、`runs`、`samples_summary`（档数 / 覆盖时段 / 可用低点均值 / 待机峰值均值 / 硬缺页峰值 / CPU 均值）、`curve_avail`（最近 120 档）、`actions_csv`（最近 200 行账）。

## 6. 交互

- 滚轮翻策略表；Esc 从实验台 → 现状 → 简版（浮层开着时先关浮层）。
- 行内：勾选框 → 并排对比（最多 4 份）；「应用 / 生效」；「钉 / 钉住」。
- 5 秒刷一次文件（不每秒读 samples.csv）；面板开着也会补采样，所以曲线不必等主定时器。
- 调试口：`NM_PANEL_PAGE=pro|lab` 直接落到对应页；`NM_HITDUMP=1` 把命中区 dump 到 `shots\hits.txt`（验版式用，不影响正常使用）。

## 7. 已知边界

- `ledger.csv` 只记 apply / manual / import；`kind=clean` 还没接，所以报告里 `trueSave` / `rebound` 恒 0，口径如实写 0，不拿示例数凑。
- 第 4 行「闲置判据」仍标「未接线」：分级收页在 Optimize.ps1，不在本进程。
- `samples.csv` 要先跑满 10 s 定时（或开着面板 10 s）才开始落档；新装机器第一次进实验台，曲线是空态，这是预期。
