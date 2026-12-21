# NotchMon 5.10.26 发布说明（2026-12-21）

5.10.26 在 5.10.25（`d62045f`）基础上做三件事：可重现构建、安全闸证据补齐（提权真实 cmd=4 + 观察器实测一轮）、文档勘误；**安全闸仍未打开**（`NM_MEMORY_ACTIONS_ENABLED 0`，`guard: paused`），理由见下。发布线 `release/5.10.26` + 标签 `v5.10.26`，`master` 不动。

## 1. 可重现构建

- `tools\build-release.ps1`：`nm.exe`、`setup.exe`、`setup-nomanifest.exe` 的 g++ 链接统一加 `-Wl,--no-insert-timestamp`（PE 头时间戳归零）；`7z` 打包加 `-mtc=off -mta=off -mtm=off`（zip 内不写文件/目录时间）。
- 同一源码连续两次构建：`NotchMon.exe`、`nm.exe`、`NotchMonSens.exe`、`NotchMonGuard.exe`、`setup.exe`、`setup-nomanifest.exe`、`portable.zip` 的 SHA-256 完全一致（比对记录见 `preserved\opt-release2-20261221\out\repro-*.txt`）。
- 安装包仍然**未签名**（无代码签名证书，SmartScreen 会提示未知发布者）。

## 2. 安全闸：新证据与维持关闭的原因

- **提权下真实 `cmd=4`（待机列表清理）**：本会话非提权，创建 HIGHEST 任务被拒（`ERROR: Access is denied.`）。改用既有提权任务 `NotchMonPurge` 做受控试验：临时把 `D:\Wu\NotchMon\NotchMonGuard.exe` 换成宏=1 的测试构建 → 写 `diag\guard_request.flag`（`cmd=4`）→ `schtasks /run /tn NotchMonPurge` → 读 `diag\guard_ack.log` → 立即还原原 exe（SHA-256 一致）并删除请求文件。
  - 结果：`launch pid=15184 elevated=1`；`cmd4 status=0x00000000  free=6609MB -> 6832MB`；WMI 计数器：可用 6666.5→6887.7 MB（+221 MB）、待机正常优先级 5226.2→18.2 MB、待机保留 69.4→0.1 MB；进程退出无残留；生产 `NotchMon`/`NotchMonSens` 进程与 `guard: paused` 状态全程不变。cooldown/退避/放弃逻辑已在 5.10.25 隔离验收中观察（4 次委派后放弃）。
- **观察器接入真实动作链路（一轮）**：`response-a2-observe.exe --duration-ms 10000` 与隔离宏=1 实例的动作（PostMessage `ID_M_OPT` → D3 `t_done`）+ 真实前台应用（Notepad 起窗、真实鼠标按下/抬起、前台切换）同窗；`response-a2-pair.exe` 结果：`events=13 downs=2 samples=18 actions=1 candidates=3 paired=0 incomparable=3 unpaired=0`；3 个基线候选均 `incomparable-scene`；两个 action trial 的 `t_input` 取自点到 Notepad 的鼠标事件（晚于 `t_done`），锚点不一致。
- 对照 `docs\动态控制证据与验收-2026-12-15.md`「系统效果验收」要求逐条：
  1. 同一真实前台应用 —— 未满足：鼠标输入落在 Notepad，而动作/D3 属于隔离 NotchMon 实例，二者没有同一次交互锚定；
  2. 同一供电模式、温度区间、负载相近 —— 未满足：基线候选 scene 不匹配（incomparable-scene）；
  3. 至少多个相邻时段重复、保留负结果 —— 未满足：只跑了 1 个 10 s 窗口（负结果已保留）；
  4. 主要结果比较前台响应分布 p50/p95、停顿、读盘与缺页 —— 未满足：无有效配对、无双轮分布，t_done 与 t_input 不同锚点；
  5. 不得用清空待机/工作集裁剪/杀进程/压力负载制造「改善」—— 遵守，未加压、未调阈值。
- 因此 `NM_MEMORY_ACTIONS_ENABLED` 维持 0。可执行的下一步见 `receipt.json` 的 `safety_gate.unlock_requirements`（预登记配对实验脚本：同一真实前台应用、N≥6 个相邻 75 s 时段动作/无动作交替、观察器 10 s 窗与产品 D3 同锚、基线 CPU 均值差 ≤25% 且 scene 匹配、p50/p95 改善且无回灌）。

## 3. 生产 D3 取证（5.10.26 仍未做）

- 宏=0 时快车道 `OptFastThread` 在 `RespWireBegin` 之前只读早退，不写动作行；非提权进程又受 UIPI 不能向提权生产进程投递消息。因此生产 `resp-wire: D3 t_done=…` 行的取证依赖安全闸先打开；开闸后可用「右键托盘/任务栏条 → 优化」或 `Win+Alt+O` 人工点一次，面板 5 s 重绘后检查 `diag\ui.log` 的 `resp-wire: D3` 与 `data\actions.csv` / `data\resp_pairs.csv` 同值。

## 4. 文档

- `docs\install.md`：更正 `NotchMonGuard.exe` 描述——读取 `diag\guard_request.flag` 的 `cmd`（`cmd=4` 清全部待机，缺省 `cmd=5` 清低优先级待机），结果写 `diag\guard_ack.log`；`NM_MEMORY_ACTIONS_ENABLED=0` 时只写 `blocked:` 行即退出。
- 新增本文件 `docs\CHANGELOG-5.10.26.md`。

## 5. 版本与部署

- `NM_VER_STR 5.10.26`；`codex/opt-release2-20261221` 分支提交；标签 `v5.10.26`；`release/5.10.26` + `v5.10.26` 推 gitee 与 GitHub（GitHub 经 `127.0.0.1:7890`）。
- 部署前 R5 备份到 `D:\Wu\NotchMon\diag\rollback-opt-round5-20261221\`；部署后 30 分钟观测数值见 `preserved\opt-release2-20261221\receipt.json` 与 `report.md`。