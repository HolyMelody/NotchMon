# 架构与熵增控制（ARCHITECTURE）

这份文件只回答三件事：代码怎么分层、新能力该落在哪一处、什么时候算「熵又开始涨」。

改代码前读第 3 节（唯一落点表）与第 4 节（预算），改完按第 6 节记账。工程事实、构建命令、踩过的坑在 `ENGINEERING.md`；入口约束在 `AGENTS.md`。

## 1. 优先级（冲突时按序号取）

1. **稳定**：任何新能力都不许引入第二套可见性判断、第二套状态口径、第二个常驻线程。
2. **轻**：常驻只有一个 UI 进程（工作集 5–15 MB）+ 两个按需侧车（Sens / Guard）。不为一个数字加线程、加驱动、加轮询。
3. **可定制**：下一个 AI 应该只改一个函数或一张表就能加指标、改样式、换位置。
4. **可读**：单文件、自上而下分区、函数名前缀声明归属。可读性服务于前三项，不是目的本身。

## 2. 分层与依赖方向

| 层 | 内容 | 代表符号 |
|---|---|---|
| L0 入口与生命周期 | 进程入口、路径、配置自愈、计划任务、命令行旁路 | `wWinMain`、`InitPaths`、`LoadCfg` |
| L1 窗口与消息 | 六个窗口的消息过程、托盘、热键、可见性闸门 | `NoteProc`、`TbProc`、`MsgProc`、`NoteApply`、`ToggleVisible` |
| L2 显示与绘制 | 三块画布、文本工具、命中区表 | `GfxFrame`、`FrameBegin/Finish/Blit/Free`、`MkFont`、`TextW`、`g_hits/g_phits/g_thits` |
| L3 数据与口径 | 温度口径、轮询、采样、守护、快照、配置读写 | `TempDisplay`、`CardPoll`、`IdleSample`、`GuardStep`、`NmSnapPush`、`IniGet` |
| L4 硬件与系统 | 传感器读取、HWiNFO 映射、任务栏位置 | `SensLoad`、`HwEnsure`、`HwPoll`、`HwCores` |
| L5 侧车与脚本 | 独立进程与外部脚本 | `NotchMonSens.cpp`、`NotchMonGuard.cpp`、`nm.cpp`、`nm_status.h`、`Optimize.ps1`、`IdleScan.ps1` |

依赖规则：

- 依赖只能由小号指向大号。L2 不许调 L1，L3 不许调 L2 的绘制。
- 需要"画完再算"时，用返回值或让下一次 `WM_TIMER` 去算，不许互相直调。
- `g_` 全局变量只允许在 L3/L4 里被写，L2 只读。
- 唯一例外：`NoteApply()` / `ToggleVisible()` 是 L1 的可见性闸门，允许被 L3 调用——这是有意留的单一入口。

## 3. 唯一落点表（One Thing, One Place）

| 能力 | 唯一落点 | 禁止 |
|---|---|---|
| 刘海条可见性 | `NoteApply()` | 别处出现 `ShowWindow(g_note, …)` / `SetTimer(g_note, 1, …)` |
| 三窗画布（渐变/圆角/细边/阴影/预乘/推屏） | `GfxFrame` + `FrameBegin / FrameFinish / FrameBlit / FrameFree` | 第二个 `CreateDIBSection` + SDF + `UpdateLayeredWindow` 组合 |
| 温度取值口径 | `TempDisplay()`（HWiNFO → Sens → 0） | 再写 `(g_tempPkg>0)?g_tempPkg:(…)` |
| 字体 | `MkFont()`（8 个槽位是缓存，不是工厂） | 散落的 `CreateFontW` |
| 状态文本 / JSON | `src\nm_status.h` 的 `nm_format_text/json` | UI 自己拼第二套字符串 |
| 配置读取 | `IniGet/IniStr`、`LoadGuardCfg`（含钳位）；**守护阈值以 `data\params.json` 为唯一权威**（`ParamInt`），ini 由 `IniRender` 回写、降级为产物 | `GetPrivateProfileIntW`（非数字值一律回 0）；在别处再写一套阈值默认值 |
| 日志 | `UiLog()`（带节流） | 事件回调里无节流刷盘 |
| 命中区 | `g_hits / g_phits / g_thits` 表驱动 | 在 `WM_LBUTTONUP` 里写字面坐标 |
| 进程/内存采样 | `IdleSample()`（单次约 30 ms，10 s 一拍） | 另起线程轮询 |
| 对外取数 | `nm.exe status` / `NotchMon.exe /status` 读 `Local\NotchMon_Status_v1` | 外部工具自己现采当"实时数" |
| 托盘气泡（启动提示 / agent 并发提示） | `TrayHintText(title, msg)` | 第二处拼 `NIF_INFO` + `szInfo` |
| agent 模式判据（队列 / 在算 / 该不该提示） | `AgentQueue()` / `AgentStreams()` / `AgentTick()`（10 秒一档，紧跟 `IdleSample()`） | 在别处读队列长度，或另起线程统计"谁在算" |
| Defender 排除清单 | `tools\nm_exclude.ps1`（默认只列，`-Apply` 才写） | 安装器/主程序静默 `Add-MpPreference` |

## 4. 熵增预算（硬门禁）

- **只准一个主 .cpp**：`src\NotchMon.cpp`。新能力一律进这个文件。只有"必须是独立进程"或"独立子系统超过 1500 行"才允许新 .cpp，并在本节登记。
- **总行数预算 5,550**。当前 5,589（v5.8.2-dev；v5.8.1 基线 5,500）。加功能要么在预算内，要么同一次提交先删等量代码；超预算必须在 §7 登记一条 ADR 说明"为什么不是新子系统"。5,550 这一档是 v5.8.2 的 agent 模式判据（+89 行）换来的，下一版不再抬高。
  - **ADR-7 的单列预算**：`src\nm_panel.cpp` 基线 2,228 行（原型）、当前约 3,300 行、单列上限 **3,600**（多出的 546 行是接入层：`BuildLive()` 真值装填、`BuildRules()` 真阈值、账本三行 / 进程表 / 趋势三块的真值渲染、开关列 `g_swOk[7]` 逐行接线、`ClickItem` 走 `onSwitch`/`onOpt`、动作面按钮与页脚的 live 文案、`NmPanelOpen/Close/Hide/Minimize/IsOpen/Refresh` 六个导出与 `#ifdef NM_PANEL_TOOL` 分界；P2c 新增窗口控制 −/× 与设置浮层 `DrawSetSheet()`（任务栏条 / 开机自启 / 守护三项，整行可点），涨 125 行，上限由 2,650 调到 2,800；再拆三页签 + 实验台页（策略表 / 并排对比 / 曲线 / 调参浮层）后涨到约 3,300 行，上限抬到 3,600）；主 `.cpp` 只留 `Panel2Pull()` + `PanOpen/Pan2Open` 转发 + `PanelSetRule/PanelOptRun/PanelCfgToggle` + 规则 gate，旧面板残块 300 行留给删旧面板那一步（删完主 .cpp 从 6,008 回 5,600 以内）。
- **单次改动 ≤ 150 行新增**。超了说明没有复用已有落点，先找落点。
- **复制粘贴超过 40 行算事故**。必须收口成函数或表，并把原位置补进第 3 节。
- 分区注释每文件一份，不再新增"第 N 部分"标题；新函数放进所属层，不追加到文件末尾。

## 5. 「熵在涨」的四个信号

1. 同一个判断条件出现第三次（例如 `g_showMode==0`）。
2. 同一个魔法数出现第三次（边色 64/70/84、`PX(12)`、`PX(18)`）——收进常量区。
3. 新增一个 `g_` 布尔来"记住"某个窗口状态——通常说明缺一个闸门函数。
4. 同一个 bug 要在两处各加一行 `if`。

出现任一条，先停手重构，再继续加功能。

## 6. 改动流程（三步，不许跳）

1. **查表**：要加的能力是否已有落点？没有就先设计落点函数，再写调用方。
2. **验收**：`ENGINEERING.md` 6.6 逐条过 + 本节预算复核（行数、重复块）。三窗视觉改动必须截 `diag\pan_580.png` / `diag\pol_580.png` 级别的对照图。
3. **记账**：`ENGINEERING.md` §7 一条；新坑进 §5；未验证进 6.5。

## 7. 已做的架构决定（ADR）

**ADR-1 单文件不拆模块。** 拆 .cpp 会让单条 g++ 命令变成多文件链路，静态函数要 extern、全局状态要导出，收益只是"文件变小"，成本是链接与可见性复杂度。结论：用分区注释 + 前缀命名代替物理拆分。传感器层同理，只保留 `TempDisplay()` 一个口径入口，不建 `nm_sensor.cpp`。

**ADR-2 三窗共用一个画布（v5.8.0）。** 结果卡 / 放行名单 / 管理页各自抄了一份约 110 行的"建 DIB → 竖向渐变 → SDF 圆角 + 内侧细边 + 外圈淡阴影 → alpha 预乘 → 推屏"，数学逐行相同。收进 `GfxFrame` 后总行数 −86、exe 从 178,176 B 降到 173,056 B，视觉逐像素不变（管理页 / 放行名单已截图核对）。

**ADR-3 用状态快照，不现采。** 界面每秒把算好的值写进 `Local\NotchMon_Status_v1`；`nm.exe` 与 `NotchMon.exe /status` 只读快照，口径必然与条上一致。结构体与格式化只有一个实现点 `src\nm_status.h`。

**ADR-4 HWiNFO 只读、opt-in。** 不改别人的配置文件、不默认拉起第三方常驻；映射打不开就回落 Sens 的 1℃。

**ADR-5 不嵌任务栏。** 跨进程父子窗口会被 DPI 二次换算，实测整块空白。用独立 popup 贴窗（`bar=overlay`）。**代价写清楚（v5.8.3 补）**：popup 与任务栏同为置顶层，任务栏被抬到最顶（点任务栏 / 托盘溢出 / 通知 / 退出全屏）就把条子盖住，而 `IsWindowVisible` 仍为 1——"看不见"不等于"没显示"。对策是 150 ms z 序守卫（只抬被真盖住的，自家 `NotchMon*` 类不算），不接受"改成子窗口"这条回头路。

**ADR-8 自愈的载体必须比被守护对象活得久。** 原来 1 Hz 定时器挂在任务栏条窗口自己身上，条子被 `DestroyWindow` 后定时器一起消失，后续 `if (!g_tb) return;` 全部变成永久静默。结论：凡"守护某个窗口/资源"的周期任务，定时器一律挂在常驻消息窗上，周期里先查存在性、再重建、最后才做业务。同批还定下：`ui.log` 启动轮转 `ui.log.old`，不许 `CREATE_ALWAYS` 清空——偶发故障只有一次留证机会。

**ADR-6 agent 模式只留"不抢"，不留"去抢"。** 对外部进程上 EcoQoS 已按实测（P95 无改善，8/8 命中的都是本来 0 CPU 的进程）整条删除；留下的是三条"不新增抢占"的能力：采样整段最低优先级（不改 10 秒档位——改了 `interval=10` 的历史语义就错）、并发提示（队列 > 核数且 ≥2 条在算，1 小时一次气泡）、排除清单（工具默认只列，`-Apply` 才写）。判据集中到 `AgentTick()` 一个入口，禁止散落读队列。预算因此从 5,500 抬到 5,550。

**ADR-7 两态面板单独编译，数据只走一条回调。** UI 定稿（`docs\UI-最终方案.md`）的 2,228 行面板必须进主程序，但主 `.cpp` 有"只准一个 .cpp"的硬约束（ADR-1）。破例理由按 §4 的两条：这是独立子系统且超过 1,500 行；面板本身不采集、不落盘、不认识任何业务全局，天然可单测（`-DNM_PANEL_TOOL` 时自带 `--shot/--selftest`，与 `ui\ui_proto.exe` 同一份源码）。接缝只允许一条：`NmPanelOpen(pull)` 交进 `NmPanelPullFn`，面板每秒调一次拿 `NmPanelInput`，主 `.cpp` 里唯一实现是 `Panel2Pull()`；禁止把 `g_led`、`g_cfg*` 摊成 extern 让面板直接读。开关在未接真实路径前一律写"未接线"并拒绝点击——不许摆一排假开关。旧 584×488 面板（`PanPaintReal` 起约 300 行）在 P2 全部下线，删完主 `.cpp` 回落到 5,400 行以内。

**ADR-9 采样独立成线程 + 发布式快照；`NotchMon.cpp` 的物理拆分登记为下一步。** 5.9.1 把 `IdleSample` / `ExpSample` 搬进 `IdleThreadProc`（10 秒、`BELOW_NORMAL`），采样线程只写工作面 `g_work[]`，扫完整体发布到 `g_idle[]`（`SRWLOCK` 只护一次 `memcpy`），读者一律 `IdleSnap()` 拷副本。理由：`NtQuerySystemInformation` + `EnumWindows` + 96 KB 文件写在满载时 1.3–6.3 秒，挂在界面线程上就是 `ui stall 2078 ms / recovered 10375 ms`。同批定下"第 4 行闲置判据不做进程内接线"：分级判据只留 `Optimize.ps1` 一处，避免两套阈值。物理拆分（`nm_sampling` / `nm_taskbar` / `nm_optimize`）按 `docs\UI-最终方案.md` §9 的口径推进，拆完主文件 ≤2,500 行；ADR-1"单文件不拆"自此收窄为"除已立 ADR 的子系统外不拆"。

## 8. 体量基线（v5.9.1，改完更新这一行）

`src\NotchMon.cpp` 约 5,7xx 行 / 约 140 个顶层函数（含采样线程与发布面）；`src\nm_panel.cpp` 约 3,1xx 行（ADR-7 上限 3,600）；`src\nm_exp.cpp` 约 1,2xx 行。常驻开销：UI 工作集 22 MB 左右（含面板缓存）、12 线程、CPU 约 0.3–0.4% 单核；采样单独一线程后，界面线程只在 1 Hz/10 s 两拍做轻活。exe 558,080 B。
