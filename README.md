# NotchMon

Windows 顶部刘海形态的单行监控条 + 一键内存优化。不常驻 PowerShell、无驱动、免 UAC 提权流程（走 Highest 计划任务）。

```
┌───────────────────────────────────────────────┐
│  CPU 82%     MEM 85% /2.3G free     TEMP 43°C │   ← 700×48，鼠标穿透，贴屏幕顶部居中
└───────────────────────────────────────────────┘
```

## 组成

| 文件 | 作用 |
|---|---|
| `NotchMon.exe` | 界面：监控条、双击扫光动画、自绘结果卡、放行名单窗、托盘、10 秒进程采样 |
| `NotchMonSens.exe` | 传感器：CPU/内存/温度，写共享内存 `Local\NotchMonSens_v1`，由计划任务 `NotchMonSens` 拉起 |
| `Optimize.ps1` | 一键优化入口：触发一轮评估，结果写 `optimize_result.txt` 交给界面画卡 |
| `IdleScan.ps1` | 闲置识别与清理：分 A1 / A1g / A2 / B 四级，收工作集、请求关闭、清 standby |
| `src/NotchMon.cpp` `src/NotchMonSens.cpp` | 全部源码，无第三方依赖（仅 gdi32/user32/shell32/advapi32） |
| `src/backup/` | 版本备份与 `restore.ps1 -Check / -To old / -To new` |

## 编译

```bash
g++ -O2 -s -mwindows -municode -o NotchMon.exe src/NotchMon.cpp -lgdi32 -luser32 -lshell32
g++ -O2 -s -mwindows -municode '-Wl,--stack,262144' -o NotchMonSens.exe src/NotchMonSens.cpp -ladvapi32
```

改了共享内存名 / 窗口类名必须两个 exe 同时重编，并 `schtasks /end /tn NotchMonSens` → `/run`，否则界面读不到传感器数据。

## 优化是怎么判闲置的

1. 界面进程每 10 秒采一档（`NtQuerySystemInformation` 一次取全表，≈19 ms/档），落 `idle_hist.txt`，保留 12 档（≈2 分钟）；进程重启时把上一份历史继承下来，不会从 0 档重新数。
2. 点优化时若历史新鲜（≤30 秒且 ≥6 档），现场只再确认 6 秒；3–5 档补 20 秒；证据不足才退回 90 秒现场观察。
3. 判据：窗口内 ΔCPU < 0.02 秒且 ΔIO < 200 KB 记为「没动」；过去两分钟动过的进程直接判「在动」，不碰。
4. 分级：A1 无窗口且 ≥100 MB → 收页 + 结束进程；A1g 有窗口但真闲且 ≥30 MB → 收页 + `WM_CLOSE`（弹保存框就放弃）；A2 只收页；其余不动。
5. 收页限速：每批最多 3 个、间隔 300 ms；可用内存 < 3 GB 时只关进程、不收页（越紧越容易反噬）。
6. 白名单（系统 / 浏览器 / IM / 办公 / 代理 / 输入法 / 开发工具）一律不关；另有 `policy.jsonl` 放行名单，每条带 30 天有效期，过期自动失效。
7. 命令行只查一次全表（`Get-CimInstance Win32_Process`），不再在分类循环里逐进程查——那是「说 6 秒、实际扫几分钟」的主因。

## 结果卡与回执

- 点下去立刻出卡，卡片当进度牌：每秒刷新阶段名与倒计时（准备中 / 静观中 / 收页中 / 复核中），由脚本写 `optimize_progress.txt` 驱动；阶段超 20 秒没更新会显示「可能卡住了」。
- 进行中不自收、也不受 45 秒硬上限约束；结果卡出来后 20 秒自收，鼠标压上去暂停。
- 脚本写完 `optimize_result.txt` 等界面回执 `.ack`：两轮共 12 秒没回执才退回原生汇总框，且不再自动消失。

## 实测开销（8 核 / 15.79 GB 机器）

| 项目 | 数值 |
|---|---|
| 界面进程 | 0.16–0.29% 单核 · 12–13 MB 工作集 · 5.3 MB 私有 · 5 线程 |
| 传感器进程 | 3.0 MB 工作集 · 4.6 MB 私有 · 1 线程 |
| 一轮优化耗时 | 约 35–50 秒（历史新鲜时，含 6 秒确认与 15 秒复核）/ 约 2 分钟（退回 90 秒现场观察） |

## 回滚

```powershell
powershell -File src\backup\restore.ps1 -Check     # 只核对，不动手
powershell -File src\backup\restore.ps1 -To old    # 回 2026-12-10 改造前的四行卡片版
powershell -File src\backup\restore.ps1 -To new    # 回到 700×48 单行版
```

不带参数只打印用法，不会动文件。

## 脚本（双击就行，不用记参数）

| 文件 | 作用 |
|---|---|
| `status.bat` | 一屏看全：界面/传感器各有几个实例、两个计划任务的状态与上次结果、采样档位、最近一轮优化耗时与结果、日志尾 6 行 |
| `start.bat` | 没界面就起界面（交 `explorer.exe` 拉起，不跟着控制台一起死）；传感器多于 1 个就保留最早那个、收掉其余 |
| `stop.bat` | 先列出"将要关什么"，输入 `Y` 才执行；同时 `schtasks /end` 两个任务（把卡在 Running 的实例复位） |
| `restart.bat` | 关闭（同样要确认）→ 启动 |
| `setup-task.bat` | 装/修两个计划任务并建桌面快捷方式；只有任务缺失时才弹 UAC |
| `tail-log.bat` | 实时跟随 `optimize.log`，Ctrl+C 退出 |

逻辑都集中在 `tools\nm.ps1`（`-Action status|start|stop|restart|setup|tail`，`-Yes` 跳过确认），改行为只动这一个文件。

## 版本

- `v5.6.2` — 卡片不再吞掉本轮结果（启动前的旧结果才算已消费）、进度卡+倒计时、回执两轮重试、收页限速与低内存保护、命令行一次查全表（消除「6 秒扫成 5 分钟」）、采样历史跨重启继承
- `v5.6.1` — 汇总去重、`devin` 进内置白名单、`restore.ps1` 补 `-Check` 并去掉「无参即回滚」
- `v5.6` — 命名统一 `NotchMon`、托盘幽灵修复、10 秒常驻采样 + 快速路径、放行名单有效期与滚动
- `v5.5.5` — 卡片圆角 SDF 修正（左边/上边被当内部导致「像两张卡叠着」）

- `v5.6.3` — 倒计时只走一次：起点固定在点下去那一刻，阶段切换只换标签、不重开计时（原来每个阶段各写一份起点，于是 0:40→0:35→0:15 一路重启）

- `v5.6.4` — 一轮到底要多久：`NotchMon.exe --snap`（原生一次性快照，337 进程 0.09 秒，替代 PowerShell 逐进程取 CPU/IO 的 9 秒）、`Add-Type` 程序集缓存成 `bin\IdleWin.dll`（11.1 秒 → 0.03 秒）、可用内存改用 `GlobalMemoryStatusEx` / `ComputerInfo`（WMI 3.6 秒 → 0.03 秒）、放行名单先按名字对、路径只对候选进程取；脚本自带 300 秒预算，超时写下「停在哪个阶段」再退出，计划任务不会一直挂在 `Running` 把下次点击吞掉；看门狗只在进度文件 20 秒没刷新时判超时，超时顺手 `schtasks /end` 复位
