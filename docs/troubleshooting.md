# 故障排查指南（5.10.25）

每条按「症状 → 先看哪 → 判读 → 下一步」组织。日志位置与状态口先列在下面。

## 0. 日志位置与状态口

| 位置 | 内容 |
|---|---|
| `diag\ui.log` | 界面线程、采样线程、看门狗、托盘与任务栏可见性记录；`guard: on=` 状态行也写在这里 |
| `diag\guard.log` | 守护规则、情境观察、配置加载记录；`守护暂停`、`配置 | ini | …` 行 |
| `diag\reader.log` | 传感器进程启动诊断与 MSR 读数记录（只保留启动后若干拍） |
| `data\samples.csv` | 样本账本，表头 `t,avail,standby,free,hardfault,commit,cpu,queue,scen`；`t` 为 Unix 秒 |
| `nm.exe status --json` | 状态查询口：运行态、快照年龄、温度字段、守护阈值与状态 |

只读核对命令：

```powershell
& '<安装目录>\nm.exe' status --json | ConvertFrom-Json
```

日志关键字口径与仓库参考解析器 `analyze30.ps1` 一致。

## 1. 温度显示「—℃」或「温度暂无」

**先看**

- `nm.exe status --json` 的 `temp_ok`、`temp_c`、`temp_source`、`temp_err_code`、`temp_err_reason`；
- `diag\reader.log` 前两行：成功时为 `=== NotchMonSens start ===` 与 `PawnIO open + blob loaded; Tjmax=100 …`。

**判读**

| errCode | 含义与常见原因 |
|---|---|
| 1 | `PawnIOLib.dll` 加载失败：PawnIO 未安装，或 `C:\Program Files\PawnIO\` 路径已变更 |
| 2 | PawnIO 导出符号缺失：运行库版本不匹配 |
| 3 | `pawnio_open` 失败：驱动未起、服务被禁或权限不足 |
| 4 | `IntelMSR.bin` 缺失：文件没落到安装目录 |
| 5 | blob 为空或损坏：文件被截断、哈希不符 |
| 6 | `pawnio_load` 返回负 rc：固件加载被拒 |
| 7 | 热状态 MSR 读取失败：通道打开但读不到 `0x1B1` |

**下一步**

1. 核对 `IntelMSR.bin` 大小（5,452 字节）与 SHA-256（见 `install.md` 第 5.2 节）；
2. 确认 PawnIO 运行库目录存在且未被安全软件隔离；
3. 重启传感器任务：`schtasks /end /tn NotchMonSens` 后 `schtasks /run /tn NotchMonSens`；
4. 仍无温度，保留 `reader.log` 与 `nm status --json` 输出对照错误码定位。

## 2. 界面卡顿、ui stall

**先看**

`diag\ui.log` 中两条关键字：

- `ui stall: N ms` —— 界面线程被卡住的时长；
- `ui: recovered after N ms` —— 从卡顿中恢复的耗时。

**判读**

- 单次 `stall` 数值即界面线程被阻塞的毫秒数；伴随出现的 `slow sampler` / `slow sample` / `slow tickbreak` / `slow timer12` / `watchdog delayed` / `slow msg` 是同一根因在不同线程上的表现。
- 参考阈值：出现一次 ≥ 3000 ms 的 stall 记为明显卡顿（实测样本中即有一条 3000 ms）；多条 `slow sampler` 说明采样线程被内核拖住，界面线程本身不受影响。
- `watchdog delayed N ms` 表示看门狗节拍延后；`slow msg 0x… N ms` 表示单条消息处理耗时。

**下一步**

1. 用 `tools\health-summary.ps1` 汇总本次运行的 stall 次数、最大值与各慢指标；
2. 结合 `samples.csv` 的 `hardfault`（硬缺页/秒）、`queue`（队列）与 `cpu`（宿主 CPU）判断是否整机换页造成；
3. 若卡顿集中在高负载场景，先记录情境与占用最高进程，再对照 `README.md` 的闲置判据。

## 3. 慢采样、采样器落后

**先看**

`diag\ui.log` 两类条目：

- `slow sampler N ms（采样线程被内核拖住；界面线程不受影响）`；
- `slow sample N ms（量机器 … · 落盘 …；在工作线程里，界面不受影响）`。

**判读**

- `slow sampler` 是采样线程单轮耗时；`slow sample` 是单档「量机器 + 落盘」耗时，括号内分别给出量机器与落盘的毫秒数。
- 落盘占比偏高说明 IO 通道紧张；采样线程被内核拖住时，界面线程照常响应，不算 UI 卡死。
- 分桶参考：<1 s 为正常波动；1–3 s 为关注；≥3 s 条目需要结合硬缺页与队列看是否为整机压力外溢。

**下一步**

1. 统计 ≥3 s 的 `slow sampler` / `slow sample` 条目数量与最大值；
2. 对照同时段 `samples.csv` 的 `hardfault`、`queue` 是否同步抬升；
3. 长跑期间每天跑一次健康汇总（见 `longrun-7d.md`），看慢采样是否逐天加重。

## 4. 守护显示「暂停（安全闸关闭）」

**先看**

- `nm status` 文本输出的守护行：`守护 暂停（安全闸关闭） · 可用<800M 且 硬缺页>2000/s 连续 3 拍 · 待机>250M · 冷却 240 秒`；
- `nm.exe status --json` 的 `guard.on`、`guard.state`、`guard.avail_below_mb`、`guard.pages_in_above`、`guard.standby_above_mb`、`guard.cooldown_s`；
- `diag\guard.log` 的 `配置 | ini | …` 行与 `守护暂停 | …` 行。

**判读**

- 源码总闸 `NM_MEMORY_ACTIONS_ENABLED` 在 5.10.25 仍为 0（`src\nm_safety.h`），对应「本机前台响应改善证据不足，内存回收保持暂停」。
- **暂停 = 只观测、只读，不做任何内存动作**；面板显示、账本记录、情境观察照常进行，不会因为暂停而停止采样。
- 守护触发条件（配置口径）：可用 <800 MB 且硬缺页 >2000/s 连续 3 拍，待机 >250 MB，冷却 240 秒。

**下一步**

这是设计内的安全状态，不是故障。证据链与动作门槛见：

- `docs\动态控制证据与验收-2026-12-15.md`
- `docs\系统闭环审计-2026-12-15.md`

## 5. 托盘图标或顶部状态条不显示

**先看**

`diag\ui.log` 中以下行：

- `tray add=…`、`tray rect hr=…`、`tray hint=…`；
- `boot show mode=…（ini [ui] mode）`；
- `taskbar: …`（如 `taskbar: not visible yet, will retry on health tick`）；
- `hwinfo: wake=…（ini [hw] wake=1 才自己拉起）`。

**判读**

- `tray rect hr=0x80004005` 一类 HRESULT 多发生在托盘位尚未就绪、外壳还没摆好图标的阶段；任务栏不可见时会在健康节拍自动重试。
- `boot show mode` 取自 `NotchMon.ini` 的 `[ui] mode` 配置；配置缺失或值不被识别时，显示位置可能落在默认形态。
- `hwinfo: wake=0` 表示未配置外部唤醒；不影响本机监控条本身。

**下一步**

1. 打开 `NotchMon.ini` 核对 `[ui] mode` 与期望形态一致；
2. 重启界面进程（`restart.bat`）后观察 `taskbar:` 行是否转为可见；
3. 若托盘留影不消失，鼠标划过托盘区即可清除；持续不显示则保留 `ui.log` 对照关键字排查。

## 6. 安装后计划任务没起

**先看**

四条任务逐条只读核对：

```powershell
schtasks /query /tn NotchMonUI        /fo list /v
schtasks /query /tn NotchMonSens      /fo list /v
schtasks /query /tn NotchMonOptimize  /fo list /v
schtasks /query /tn NotchMonPurge     /fo list /v
```

**判读**

- 任务不存在：安装时 setup 脚本未跑成，或绿色版尚未执行 `setup-ui.bat`。
- 任务存在但状态 `Ready`：`NotchMonOptimize`、`NotchMonPurge` 本就只在手动/界面调起时运行，待机状态属正常。
- 动作（Task To Run）为空或指向不存在路径：目录被挪动，需要重装或在脚本里修正路径。

**下一步**

1. 绿色版先双击 `setup-ui.bat` 注册界面任务；
2. 传感器任务用 `tools\nm.ps1 -Action setup` 补建，或手工执行 `schtasks /create /tn NotchMonSens /tr "<NotchMonSens.exe 路径>" /sc ONLOGON /rl HIGHEST /ru <用户名> /f`；
3. 安装包路径下确认 `tools\setup-ui-task.ps1`、`setup-optimize-task.ps1`、`tools\setup-guard-task.ps1` 三个脚本都已落地。

## 7. 卸载残留

**先看**

- 四条任务是否仍在（`schtasks /query`）；
- 注册表 `HKLM\Software\Microsoft\Windows\CurrentVersion\Uninstall\NotchMon` 是否存在；
- 安装目录内文件与 `diag\` 日志是否保留。

**判读**

- `Uninstall.exe /uninstall` 走全量清理：删任务、结束进程、删快捷方式与注册表项，辅助进程再清目录自删。
- `uninstall.ps1` 基线只删自启项、任务与进程，文件日志保留；加 `-Purge` 才删除可再生成的产物。
- 脚本卸载刻意保留 `src\`、`Optimize.ps1`、`setup-optimize-task.ps1` 与桌面「一键优化.bat」，这些不算残留。

**下一步**

1. 残留任务：`schtasks /delete /tn <任务名> /f`；
2. 残留注册表项：删除 `HKLM\Software\Microsoft\Windows\CurrentVersion\Uninstall\NotchMon`；
3. 残留目录：确认无进程占用后手动删除整个安装目录；
4. 删完用 `schtasks /query` 与注册表编辑器复核一遍。

## 8. 日志没覆盖到的现象

- 先跑 `nm.exe status --json`，确认界面运行态、快照年龄、温度与守护字段是否正常；
- 再用 `tools\health-summary.ps1` 汇总 ui.log 与 samples.csv，定位是哪一类指标异常；
- 保留 `diag\ui.log`、`diag\guard.log`、`diag\reader.log` 与状态 JSON 输出，按 `install.md` 的落位清单核对文件是否齐全。
