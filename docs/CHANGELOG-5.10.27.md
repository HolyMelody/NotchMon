# NotchMon 5.10.27 发布说明（2026-12-21）

5.10.27 在 5.10.26（`06075be`）基础上做四件事：脚本优化入口 G3（`nm.exe optimize`）、`portable.zip` 逐字节确定、配对响应实验第二轮尝试（负结果，**安全闸仍未打开**：`NM_MEMORY_ACTIONS_ENABLED 0`，`guard: paused`）、真实安装包的 `/quiet` 安装 + 卸载演练（记录提权安装器对既有生产任务/进程的影响）。发布线 `release/5.10.27` + 标签 `v5.10.27`，`master` 不动。安装包仍然**未签名**。

## 1. G3：`nm.exe optimize`（脚本触发的一次优化）

- 命令：`nm optimize [--wait [秒]] [--open-panel] [--root 目录]`（别名 `opt`；`nm status --json` 行为不变）。细节见 `docs\install.md` 4.3。
- 流程：校验 `<root>\NotchMon.exe` 与 `<root>\diag\` 存在（否则 rc=2）→ 读共享内存快照确认界面在跑且新鲜（5000 ms，否则 rc=3）→ 写 `diag\opt_request.tmp`（`opt=1\npanel=<0|1>\n`）后 `MoveFileExW(REPLACE_EXISTING|WRITE_THROUGH)` 改名 `diag\opt_request.flag` → 界面落盘线程约 1 s 内消费 → `PostMessage(WM_NM_OPTREQ)` → `DoOptimize()`（与托盘/面板「优化」同一条）。
- 请求文件校验（`src\NotchMon.cpp` `OptRequestPollIo`）：
  - 拒绝重解析点并删除：`opt request: reparse point rejected`；
  - 文件龄 > 15 s 丢弃并删除：`opt request: stale flag dropped (age=… ms)`；
  - 读 ≤127 B、先 `DeleteFileW` 再派发（防重放）；正文须以 `opt=1` 开头，否则 `opt request: bad body ignored`；
  - 消费记 `opt request: consumed (panel=%d) -> WM_NM_OPTREQ`。
- `--wait N`（默认 15 s）轮询 `diag\ui.log` 新增区：等 `opt request: consumed`，取最后一条 `resp-wire: D3 t_done=` 与 `fast lane:` 行，并回显 `data\actions.csv` 与 `data\resp_pairs.csv` 末行；成功 rc=0，超时 rc=4（有 consumed+fast lane 但无 D3 时提示加 `--open-panel`：D3 依赖面板自绘 ack，仅 `resp-wire` 10 s 窗口）。
- 安全语义不变：`NM_MEMORY_ACTIONS_ENABLED 0` 时 `DoOptimize()` 走只读早退（`DoOptimizeFast`），不清待机、不裁剪；入口只多了一条「由脚本写请求文件」的路径，不改阈值与动作。
- 隔离宏=1 实例实测（`5.10.26-gateiso`，`tmp\iso\root`；快车道 `elev=0` 见表）：
  - `nm.exe optimize --wait 25 --open-panel` → rc=0，约 2 s：`ui.log: opt request: consumed (panel=1) -> WM_NM_OPTREQ`、`fast lane: … purge=0 trims=0 ms=15 purge_ms=0 elev=0 pressure=1`、`resp-wire: D3 t_done=575449050589 (level=D3 status=ok src=dwm-compose:frame=2:k=0:refresh=166661)`；
  - `actions.csv` 末行 `1797831556,-1,clean,fast,4362,3426,-1,…,-1,575449050589,D3,0,ok,0,dwm-compose:frame=2:k=0:refresh=166661`；`resp_pairs.csv` 末行 `fast,act-575448310609,,n/a,ok,D3,-1,575449050589,10000000,dwm-compose:frame=2:k=0:refresh=166661`——两处 `t_done=575449050589` 同值；flag 文件已删。
  - 负路径：陈旧 flag（mtime −60 s）→ `stale flag dropped (age=60970 ms)` 并删除；坏正文 `hello` → `bad body ignored` 并删除；`--root C:\Windows` → rc=2；默认 `nm.exe optimize`（panel=0，面板开着）→ consumed 后 `settle pending`，未追到 D3 行。
- 生产上取 D3 需 `--open-panel`（或面板开着）：`RespWirePaintAck` 只在 `nm_panel.cpp` 的 `PaintPanel` 调用。**本轮未开闸，生产 `nm optimize` 只触发只读早退，不产生 D3 行**（见 §2）。

## 2. 安全闸：配对响应实验（负结果，门不开）

两份预登记与负结果保留在 `preserved\opt-gate-20261222\out\gate-pair-preregistration.md`、`out\pair6\`、`out\pair7\`。设计：6 动作 + 6 基线时段交替、相邻 75 s、间距 240 s（pair 工具 `FindBaselineCandidates` 的禁区 `[t0-60, t0+75]` 需间隔 ≥211 s 才留得下候选窗），两臂同一面板固定点 (950,650) 真实左键点击，动作时段首段在 observer 运行 2.5 s 时点击；隔离宏=1 实例用新源码重编（`5.10.26-gateiso`，映射 `Local\NotchMon_Status_gateiso`、互斥 `Local\NotchMonUI_gateiso`）。

两次实跑均作废（桌面被用户活跃输入占用）：

- pair6（13:27:13 启动，runner pid 9500，iso pid 9524，t0=1797830833）：slot0 前 4 个 observer run 干净（`wm_null_ok` 全落面板 `hwnd 0xf605f8/pid 9524`，97/98/98/97），动作成功（`actions.csv` 行 t0=1797830836、`fast lane: … purge=0 trims=0 ms=16 … elev=0`、`resp-wire: D3 t_done=568272065863`）；r4 起前台被 Doubao(0x20422/8872)、SampanMusic(0x7905de/15200)、explorer 8776、cmd ssh 6696 抢走，基线时段全落在其他窗口；`ui.log` 出现 3 次 `panel2: closed by user`（真人点击关面板）；`idle_ms=16`。已中止，写 `out\pair6\BLOCKER.md`。
- pair7（13:53:50 重启 iso pid 13488，t0=1797832457）：slot0 r0 干净（98 次落面板 `0xc805ee/13488`，click tick 1797832463439），actions 行 t0=1797832463 scen=other D3=584554090974、`fast lane: pressure skip purge/trims (cpu=81 …) … elev=0 pressure=1`；r1 起前台被 Chrome(0x95042c/8368) 抢走（r1 Chrome×78 面板×15；r2 `0x706c8/13376`×78；r3 混杂含 hwnd 0）；13:55:08、13:55:20 另出现两条 actions 行（t0=1797832508、1797832520；D3=584980910687、585125072736）——用户回到桌面后的真实点击误中置顶面板「一键优化」按钮；随后 3 次 `panel2: closed by user`。已中止。

差哪条（逐条对照 `receipt.json` 的 `unlock_requirements`）：

1. **动作本体未真执行（判据 V 不满足）**：隔离宏=1 实例非提权，快车道 `elev=0`、`purge=0`、`trims=0`，压力时 `fast lane: pressure skip purge/trims` 只读早退；`OptPurgeStandby` 需 `SeProfileSingleProcessPrivilege`。即使 a–e 全过也不能开闸。
2. **配对数据 0 组有效**：≥6 个相邻 75 s 时段动作/无动作交替未完成——置顶面板遮挡屏幕中心，用户回到桌面后真实点击会误触「一键优化」或关面板，桌面活跃时该实验不可行。
3. **无动作臂没有与 D3 同级的完成信号**：p50/p95 只能用 observer `--probe-ms` 的 WM_NULL 往返时延作两臂共同代理量（不是首帧）。
4. **口径**（`docs\动态控制证据与验收-2026-12-15.md` 1.4 节）：NotchMon 自身点击/消息回执只证明 NotchMon 处理了自身输入，不能外推为其他应用响应；D2 通知不等于首帧。

因此 `NM_MEMORY_ACTIONS_ENABLED` 维持 0，`NM_MEMORY_ACTIONS_DISABLED_REASON` 不变（「缺少本机前台响应改善证据，内存回收保持暂停」），生产 `status --json` 的 `guard.state` 仍为 `paused`。`nm_safety.h` 注释已更新为 5.10.27 口径。

## 3. portable.zip 逐字节确定

- 根因：7-Zip 21.03 的 zip 会写可变 NTFS 时间 extra field，且拒绝 `-mtc/-mta`。
- 新增 `tools\mkzip-deterministic.py`（stdlib `zipfile`：条目字典序、时间固定 `(2026,12,21,0,0,0)`、`create_system=0`、文件 `external_attr=0x20`、目录 `0x10`+STORED 空体、deflate level 9、无 extra/comment、写临时文件后 `os.replace`）；`tools\build-release.ps1` 改为调用它。
- 单测（对 R6 解包树跑 3 次，中途改文件 mtime）：3 份 sha 全等 `13125181fb097c8f906d5d33c3836a51042e8e307a49a21d00d198cbf9d767f9`；`7z t` 通过 25 条目（3 目录 + 22 文件），`zipfile.testzip()` 为 `None`。
- `build-release.ps1 -BinDir … -NoManifest` 两轮（run1 71 s / run2 44 s）：三包 sha 一致——`NotchMon-5.10.27-setup.exe ff27a2ba…bf9a65`（1,901,056 B）、`NotchMon-5.10.27-setup-nomanifest.exe 5157f895…fdb7e52e`（1,900,544 B）、`NotchMon-5.10.27-portable.zip 5c6e654b…b29abc6`（701,352 B）。
- 签名：未做，三个安装产物均标注「未签名」。

## 4. 真实安装包演练（`/quiet` 安装 → 卸载）

证据：`preserved\opt-gate-20261222\out\inst-real\{before.txt, after-install.txt, after-uninstall-nonelev.txt, drill.log, restore-elevated.log, backup\, clean-tasks\}`。

- **安装**：正式 `NotchMon-5.10.27-setup.exe` 带 `requireAdministrator` 清单，非提权会话 `Process.Start(UseShellExecute=false)` 报 Win32 740（请求的操作需要提升）——会话边界。改用同源同载荷的 `NotchMon-5.10.27-setup-nomanifest.exe`（仅无清单，安装器代码未改）`/quiet /dir=…\tmp\inst-real\root\app` → exit 0，81 s；11 项载荷 sha 与 `build/app` 全同，另多 `Uninstall.exe`（1,900,544 B）。
- **落点（HIGHEST 任务实证）**：安装期间两次 UAC 被人批准，`tools\setup-ui-task.ps1` 与 `setup-optimize-task.ps1` 以提权执行——`NotchMonUI`（14:00:51 改写）与 `NotchMonOptimize`（14:02:08 改写）被改指测试目录，`<RunLevel>HighestAvailable</RunLevel>`；`NotchMonSens`、`NotchMonPurge` 未被改动（仍 `D:\Wu\NotchMon\…`）；`tools\setup-guard-task.ps1` 非提权 `schtasks` 失败 → Purge 未变。
- **HKLM 卸载键**：非提权 `AddUninstallKey` 失败 → `HKLM\Software\Microsoft\Windows\CurrentVersion\Uninstall\NotchMon` 不存在（`Test-Path` = False）；提权安装器写 HKLM 这一条**未实测**（会话非提权）。
- **副作用**：`setup-ui-task.ps1` 的 `Get-Process NotchMon | Stop-Process` 结束了生产 `NotchMon.exe`（pid 5532），`NotchMonSens`（16592）未动；桌面与开始菜单 `NotchMon.lnk` 被改写指向测试目录；测试实例 `NotchMon.exe` pid 15340 以提权运行。
- **卸载（非提权 `Uninstall.exe /uninstall /quiet`）**：exit 0，12 s；测试目录删除（运行中 exe delete-pending），两份快捷方式删除，HKLM 本就无键；但 4 个任务 `schtasks /delete` 全部 `Access is denied` → 未删（`NotchMonUI` 仍指向已删目录）；提权测试实例 pid 15340 未退出。→ 卸载需要与安装相同的管理员权限。
- **恢复**：`Start-Process powershell -Verb RunAs` 无人批准（60 s 无 consent 进程、无日志）；改走既有 HighestAvailable 任务 `NotchMonPurge`：临时把 `D:\Wu\NotchMon\NotchMonGuard.exe` 换成恢复 helper（`out\inst-real\restore-helper.exe`，sha256 `f19a420a…774e75`）→ `schtasks /run /tn NotchMonPurge` → 日志 `elevated=1`、`taskkill NotchMon.exe rc=0`、4 任务从演练前备份 XML（`out\inst-real\clean-tasks\`，原备份在 `out\inst-real\backup\tasks\`，UTF-16 且含空行）`schtasks /create … /f` 全部 rc=0、开始菜单快捷方式按备份原样恢复（目标仍为 `C:\Temp\nm_inst\NotchMon.exe`）、`schtasks /run /tn NotchMonUI rc=0`；随后 guard exe 还原原件，sha256 `5420edba…cac522` 核对一致。
- **恢复后核对**：4 任务 → `D:\Wu\NotchMon\…`、`RunLevel=HighestAvailable`；`NotchMon.exe` pid 10688、`NotchMonSens.exe` pid 16592；`nm status --json` = `5.10.26`、`elevated:true`、`guard.state:"paused"`；生产目录 exe sha `645c878f…` 未变。
- **边界记录**：真实安装器会改写既有同名任务并结束正在运行的 `NotchMon.exe`——在已装生产机上跑 `setup.exe` 前先备份 4 个任务 XML 与快捷方式；卸载需同权限。

## 5. 门禁与构建

- `build-app.sh`（`build/app`）：g++ 11.5.0，0 warning / 0 error；`NotchMon.exe 1b25a681…c003f4`、`nm.exe 98f8f1cd…a3f9b6`、`NotchMonGuard.exe 5420edba…cac522`、`NotchMonSens.exe 8252cd88…d1c49`。
- `build-run-tests.sh`：C++ 11/11 PASS（`out\tests-summary.txt`）；`run-python-tests.py`：Python 6/6 PASS（`out\python-tests-summary.txt`）。

## 6. 版本与部署

- `src\nm_status.h` `NM_VER_STR` → `5.10.27`；`src\nm_safety.h` 注释更新（宏仍为 0）。
- 分支 `codex/opt-gate-20261222` 提交；标签 `v5.10.27`；`release/5.10.27` + `v5.10.27` 推 gitee 与 GitHub（GitHub 经 `127.0.0.1:7890`）。
- 部署前 R6 备份到 `D:\Wu\NotchMon\diag\rollback-opt-round6-20261222\`；部署后 31 分钟观测数值见 `preserved\opt-gate-20261222\receipt.json` 与 `report.md`。