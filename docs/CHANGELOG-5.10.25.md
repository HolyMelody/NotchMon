# NotchMon 5.10.25 发布说明（2026-12-21）

5.10.25 是 R4（5.10.24，`dbe67b2`）之后的收敛发布：处理安全闸验收、安装包工具链与载荷、响应测量 D3 回填、7 天长跑准备、用户向文档与 HIG B 类小项。发布线为 `release/5.10.25` 分支 + `v5.10.25` 标签；`master` 分支未动（理由见第 6 节）。

## 1. 响应闭环：面板 ack 触发 D3 回填（`src\nm_resp_wire.h/.cpp`、`src\NotchMon.cpp`）

- 旧口径只在动作结算那一瞬判定 D3；快车道/收尾跑在工作线程，面板重绘通常晚于结算，于是 `t_done` 长期停在 -1。
- 新口径：`RespWireSettle` 结算时若还没有可接受的合成帧，只登记一笔「待结算」；随后有一次面板把结果画到屏幕的自绘 ack（`RespWirePaintAck`，规则由纯函数 `respwire::AckAcceptedForD3` 判定：QPC 与 tick 均不早于动作开始、且不晚于动作开始后 10 s），就在该 ack 上等 DWM 首帧（≤150 ms）并回填：
  - 成功（Acquired 且首帧不早于 ack）→ `AttachTrialToLastAction` 写动作账尾部，`RecordPair` 写 `data\resp_pairs.csv`，ui.log 记 `resp-wire: D3 t_done=<qpc>`；
  - 未解析（NoFrame/超时）→ 保留待结算，下一拍重试，超窗即丢弃并记日志，`t_done` 保持 -1，不补时刻、不写半成品。
- 新增日志钩子 `RespWireSetLog`，`NotchMon.cpp` 启动后注册 `UiLog("resp-wire: %s\n", ...)`。
- 新增纯函数自测 `tools\resp-wire-selftest.cpp`（11 条检查），门禁共 11 项（基线 10 + 1）。
- 口径边界不变：`ExpExport` 的 `response_benefit` 仍需 `match=matched && status=ok && level=D3 && t_input>=0 && t_done>t_input` 且与 `actions.csv` 对齐；产品内没有外部观察器的 `t_input/t_fg/t_show` 来源，这三项仍为 -1，配对记录 `match=n/a`。

## 2. UI：HIG B 类可零成本项（`src\NotchMon.cpp`、`docs\design-review-hig.md`）

| 项 | 处置 |
|---|---|
| B1 结果卡关闭按钮命中区 | 已改：新增 `g_cdCloseHit`（视觉 20×20 不变，命中区四边各外扩 `PX(4)` → 28×28），`WM_LBUTTONDOWN` 用新命中区判定 |
| B2 条形态焦点环 | 不改：条是无焦点托盘指示件、不承载表单操作，已可交互面板/卡片已有焦点环 |
| B3 刘海条 Latin 标签 | 已改：`CPU / MEM / TEMP` → `处理器 / 内存 / 温度`（标签宽度本就由 `TextW` 动态量） |
| B4 面板 9pt 小字 | 不改：已过对比度校验（4.86:1 起），放大要重排版式，非零成本 |
| B5 颜色非唯一载体 | 已符合，无需改 |

## 3. 安装包工具链与载荷（`tools\build-release.ps1`）

- g++ / windres 不再硬编码 `E:\app\MinGW\bin`：默认用项目内 `preserved\resp-integration-20261216\toolchain\mingw64\bin`，可用 `-ToolchainBin` 覆盖。
- 新增 `-BinDir`（默认依次找 `build\app`、`preserved\opt-release-20261221\build\app`、仓库根）与 `-NoManifest`（另出一份去掉 requireAdministrator 清单的安装包，仅用于 `/extractonly` 隔离测试，不弹 UAC）。
- 载荷固定 11 项并与 `installer\installer.rc` 101–111 对齐；产物额外写 `dist\release-manifest-sha256.txt`（11 项载荷 + 成品 sha256）。
- 生产 `D:\Wu\NotchMon` 原缺 6 项载荷脚本（`Optimize.ps1`、`IdleScan.ps1`、`README.md`、`setup-optimize-task.ps1`、`tools\setup-ui-task.ps1`、`tools\setup-guard-task.ps1`），本次随 5.10.25 部署补齐，并补 `uninstall.ps1`；部署前 R4 五件套 + blob 备份在 `diag\rollback-opt-round4-20261221\`。

## 4. 安全闸（`src\nm_safety.h`）

- `NM_MEMORY_ACTIONS_ENABLED` **保持 0**（`guard: paused`）。隔离环境（独立互斥名 + 独立 data/diag）里把开关打开后跑过触发路径验收；但文档 `docs\动态控制证据与验收-2026-12-15.md` 规定的前提「本机前台响应配对证据」仍缺（D3 端到端只在隔离构建取证、无配对基线），按文档不开闸。
- 开闸条件：见 receipt.json 的 `safety_gate` 节——需要 (1) 提权令牌下真实 cmd=4 动作对本机前台响应的配对改善证据（多相邻时段、保留负结果）；(2) D3 端到端在真实产品构建取得 `t_done` 与外部观察器 `t_input` 的配对通过。

## 5. 文档与长跑工具

- 新增 `docs\install.md`（安装/11 项载荷/4 条计划任务/注册表/PawnIO 与 IntelMSR.bin/卸载/回滚）、`docs\troubleshooting.md`（—℃ 看 `temp_err_code`、ui stall 看 `ui.log`、守护暂停含义等）、`docs\longrun-7d.md`（每日汇总命令与判读阈值）。
- 新增 `tools\health-summary.ps1`：只读 `diag\ui.log`、`data\samples.csv`、`diag\guard.log` 与 `nm.exe status --json`，输出 ui stall 次数/最大、slow sampler 分桶、slow sample/tickbreak/timer12/watchdog/slow msg、快照年龄当次值、自耗 CPU n/a 依据、温度历史 n/a 依据与当次字段、样本缺口、守护状态。
- 长跑起点记录：2026-12-20 21:40（R4 5.10.24 重启时刻）。

## 6. 发布线说明（为何不动 master）

`preserved\source-main\repository` 是一份 dirty 的 `master` 工作树（上游/历史遗留改动未提交），直接在其上提交会把无关改动混入发布线。因此 5.10.25 从 `dbe67b2` 长出新分支 `codex/opt-release-20261221`，发布时打标 `v5.10.25` 并推 `release/5.10.25` 分支与标签；`master` 保持原状。

## 7. 已知边界 / 未验证项

- 安装包为本地编译符号未签名；正式 `setup.exe` 带 requireAdministrator 清单，隔离测试用 `-NoManifest` 版的 `/extractonly`。
- 安全闸真实 `NtSetSystemInformation(cmd=4)` 动作在普通权限会话不可执行（需管理员令牌），隔离验收只覆盖到「判定 → 委派请求/计划任务调起 → 回执等待/重试/退避」路径；真实动作与配对收益需提权压测。
- `samples.csv`、`ui.log` 均无温度/快照年龄/自耗 CPU 列，健康汇总对这三项只给当次值或 n/a 依据。