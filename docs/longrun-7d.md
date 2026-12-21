# 7 天长跑准备与判读（5.10.25）

本文说明长跑前的核对项、每日健康汇总命令、判读阈值与观察口径。汇总脚本为 `tools\health-summary.ps1`，只读生产文件，不写安装目录。

## 1. 长跑前核对清单

开始 7 天长跑前，逐项确认：

- [ ] 四条计划任务均存在且身份正确：`NotchMonUI`、`NotchMonSens`（登录触发、最高权限），`NotchMonOptimize`、`NotchMonPurge`（手动/界面调起、最高权限）；
- [ ] `nm.exe status --json` 返回 `ok: true`，界面运行、快照新鲜；
- [ ] 温度通道正常：`temp_ok` 为 `true`，`temp_err_code` 为 0；
- [ ] 安装目录下 `diag\` 可写，日志能就地生成；
- [ ] `diag\rollback-*` 备份目录在位，回滚路径可用（见 `install.md` 第 7 节）；
- [ ] 界面句柄基线已记录：`GDI`、`USER` 数值（长跑看趋势，持续上涨即泄漏）。

只读核对命令：

```powershell
schtasks /query /tn NotchMonUI        /fo list /v
schtasks /query /tn NotchMonSens      /fo list /v
schtasks /query /tn NotchMonOptimize  /fo list /v
schtasks /query /tn NotchMonPurge     /fo list /v
& '<安装目录>\nm.exe' status --json | ConvertFrom-Json
```

## 2. 每日健康汇总命令

每天跑一次汇总（默认根目录 `D:\Wu\NotchMon`）：

```powershell
pwsh -NoProfile -File tools\health-summary.ps1
```

可覆盖的参数：

| 参数 | 作用 | 默认值 |
|---|---|---|
| `-Root` | 安装根目录 | `D:\Wu\NotchMon` |
| `-UiLog` | 覆盖 ui.log 路径 | `<Root>\diag\ui.log` |
| `-SamplesCsv` | 覆盖 samples.csv 路径 | `<Root>\data\samples.csv` |
| `-OutFile` | 汇总文本落盘路径；缺省只写 stdout，不写生产目录 | 无 |

落盘示例（把当天汇总存进 `diag\`）：

```powershell
pwsh -NoProfile -File tools\health-summary.ps1 -OutFile "D:\Wu\NotchMon\diag\health-2026-12-21.txt"
```

### 计划任务注册示例（仅示例，本次发版不实际注册）

若希望每天定时自动跑汇总，可手工注册一条计划任务；下面是命令示例，**本次发版不执行注册**：

```powershell
schtasks /create /tn NotchMonHealth `
  /tr "pwsh.exe -NoProfile -ExecutionPolicy Bypass -File \"D:\Wu\NotchMon\tools\health-summary.ps1\"" `
  /sc daily /st 10:00 /f
```

撤销示例：

```powershell
schtasks /delete /tn NotchMonHealth /f
```

## 3. 汇总输出与判读阈值

脚本输出分为九节，口径与依据如下：

| 小节 | 指标 | 正常口径 | 关注阈值 | 依据 |
|---|---|---|---|---|
| 1. 样本时间范围 | 起始/结束本地时间、跨度 | 跨度与长跑时长一致 | 起点晚于开机时间过多、或存在大段空档 | `samples.csv` 列 `t`（Unix 秒），排序取首末 |
| 2. UI 卡顿 | `ui stall` 次数与最大 ms；恢复耗时 | 0 次 stall | 出现单次 ≥3000 ms 记为明显卡顿 | 关键字 `ui stall: (\d+) ms`、`ui: recovered after (\d+) ms` |
| 3. 慢采样与节拍 | `slow sampler` 分桶（<1 s / 1–3 s / ≥3 s）与最大；`slow sample` 最大；`slow tickbreak` / `timer12` 最大；`watchdog delayed` 次数与最大；`slow msg` 次数与最大 | `slow sampler` 多数 <1 s | `slow sampler` ≥3 s 条目关注；`watchdog delayed` / `slow msg` 反复出现记录情境与占用最高进程 | 各慢指标正则，口径同 `analyze30.ps1` |
| 4. 快照年龄 | 当次快照年龄（ms） | 数百毫秒级 | 当次值持续偏大对照 `samples.csv` 新鲜度 | `nm status --json` 的 `snapshot_age_ms`；归档无年龄列 |
| 5. 进程自耗 CPU | n/a | — | — | `samples.csv` 仅含宿主 `cpu` 列，无进程自耗列；`ui.log` 也不记录 |
| 6. 温度 | 历史序列 n/a；当次 `temp_ok` / `temp_c` / `temp_source` / `temp_err_code` / `temp_err_reason` | `temp_ok=true`，错误码 0 | 温度缺失按 `troubleshooting.md` 第 1 节错误码表定位 | 归档无温度列、无温度记录；当次值取自 `nm.exe status --json` |
| 7. 样本缺口 | 行数；相邻 `t` 差 >60 s 次数；最大空档秒数 | 缺口少、空档短 | >60 s 缺口偏多或最大空档过大，对照停机/换页记录 | `t` 排序后逐对求差 |
| 8. 守护状态 | `guard: on=` 次数与取值；`守护暂停` 次数；当次 `guard.on` / `guard.state` 与阈值 | `paused` 为安全闸关闭的设计状态 | 状态异常时对照审计文档 | `ui.log`、`guard.log`、`nm status --json` |
| 9. 判读提示 | 阈值与处置方向 | — | — | 脚本内固化口径 |

### 阈值说明

- **ui stall ≥3000 ms**：界面线程单次阻塞达到 3 秒，记一次明显卡顿；先结合慢采样条目判断是否整机换页造成。
- **slow sampler ≥3 s**：采样线程单轮耗时超过 3 秒，属关注条目；结合 `samples.csv` 的 `hardfault`（硬缺页/秒）与 `queue`（队列）判断压力来源。
- **watchdog delayed / slow msg**：看门狗节拍延后、单条消息处理变慢；反复出现时记录使用情境与占用最高进程。
- **样本空档 >60 s**：视为采样中断或停机；统计次数与最大空档，长跑期间逐天对比是否加重。

## 4. 长跑期间持续观察项

- **句柄趋势**：`GDI`、`USER` 句柄数只应小幅波动；持续单调上涨即疑似句柄泄漏，保留 `ui.log` 对照。
- **内存账本**：`avail`（可用）、`standby`（待机）、`free`（空闲）、`hardfault`（硬缺页/秒）、`commit`（提交量）、`queue`（队列）、`cpu`（宿主 CPU）逐档记录；压力场景下看硬缺页与队列是否同步抬升。
- **温度当次值**：归档不保留历史温度曲线，每天只记录当次 `temp_c` 与 `temp_source`；读数异常先查错误码。
- **守护状态**：`paused` 表示只观测、只读，不做任何内存动作；面板与账本照常更新，不是故障。证据链见：
  - `docs\动态控制证据与验收-2026-12-15.md`
  - `docs\系统闭环审计-2026-12-15.md`

## 5. 跑完归档与异常对照

- 每天的汇总文本留存到 `diag\`（或 `-OutFile` 指定目录），按日期命名；
- 出现卡顿、慢采样偏多、温度缺失、守护状态异常时，对照 `troubleshooting.md` 对应条目排查；
- 回滚路径与备份目录说明见 `install.md` 第 7 节；回滚后用 `nm status --json` 与 `reader.log` 首行验证温度通道。
