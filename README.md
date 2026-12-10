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

1. 界面进程每 10 秒采一档（`NtQuerySystemInformation` 一次取全表，≈19 ms/档），落 `idle_hist.txt`，保留 12 档（≈2 分钟）。
2. 点优化时若历史新鲜（≤30 秒且 ≥6 档），现场只再确认 6 秒；证据不足则退回 90 秒现场观察。
3. 判据：窗口内 ΔCPU < 0.02 秒且 ΔIO < 200 KB 记为「没动」；过去两分钟动过的进程直接判「在动」，不碰。
4. 分级：A1 无窗口且 ≥100 MB → 收页 + 结束进程；A1g 有窗口但真闲且 ≥30 MB → 收页 + `WM_CLOSE`（弹保存框就放弃）；A2 只收页；其余不动。
5. 白名单（系统 / 浏览器 / IM / 办公 / 代理 / 输入法 / 开发工具）一律不关；另有 `policy.jsonl` 放行名单，每条带 30 天有效期，过期自动失效。

## 实测开销（8 核 / 15.79 GB 机器）

| 项目 | 数值 |
|---|---|
| 界面进程 | 0.16–0.29% 单核 · 12–13 MB 工作集 · 5.3 MB 私有 · 5 线程 |
| 传感器进程 | 3.0 MB 工作集 · 4.6 MB 私有 · 1 线程 |
| 一轮优化耗时 | 9.8 秒（历史新鲜时）/ 约 40–60 秒（带现场观察） |

## 回滚

```powershell
powershell -File src\backup\restore.ps1 -Check     # 只核对，不动手
powershell -File src\backup\restore.ps1 -To old    # 回 2026-12-10 改造前的四行卡片版
powershell -File src\backup\restore.ps1 -To new    # 回到 700×48 单行版
```

不带参数只打印用法，不会动文件。

## 版本

- `v5.6.1` — 汇总去重、`devin` 进内置白名单、`restore.ps1` 补 `-Check` 并去掉「无参即回滚」
- `v5.6` — 命名统一 `NotchMon`、托盘幽灵修复、10 秒常驻采样 + 快速路径、放行名单有效期与滚动
- `v5.5.5` — 卡片圆角 SDF 修正（左边/上边被当内部导致「像两张卡叠着」）
