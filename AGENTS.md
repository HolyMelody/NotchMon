# AGENTS.md

给接手这个仓库的人或 AI 的入口说明。用户手册看 `README.md`，工程事实与坑账本看 `ENGINEERING.md`。

## 每次开工前

换窗口接手先读 `docs/交接-2026-12-14.md`，区分源码提交、验证构建、正式运行件与发布验收。用户于该次交接要求先停开发，没有部署交接轮改动。后续动作以新窗口用户指令和当前状态为准。

1. 读 `ENGINEERING.md` 第 2 节（本机事实）与第 3 节（构建链）。机器换过就重测分辨率、DPI、任务栏位置。
2. 跑 `powershell -NoProfile -ExecutionPolicy Bypass -File src\backup\restore.ps1 -Check`，确认盘上是哪一套、备份是否完整。
3. 读 `README.md` 最新一节，确认当前行为，不要凭记忆改。
4. 要看机器现在什么状态，直接跑 `nm.exe status --json`（唯一口径的取数口），不要现拼 `Get-Counter` 之类的命令。

## 每次收工前

1. 编译：`ENGINEERING.md` 第 3 节的 g++ 命令，界面/传感器/守护/取数口各自一条。改完先确认新代码进了二进制（必要时读 exe 里的特征字符串），再部署。
2. 部署：`Stop-Process -Name NotchMon -Force` → 等 3 秒 → 覆盖 exe → `schtasks /run /tn NotchMonUI`。
3. 指纹同步三处：`src\backup\new\`、`restore.ps1` 的 `[new]` 段、README 的哈希。
4. 按 `ENGINEERING.md` 第 6.6 节逐条过验收清单，缺一条不出包。其中取数口那条：`nm status --json` 与 `NotchMon.exe /status --json` 都要出数，`source` 与温度来源要跟事实对得上。
5. 在 `ENGINEERING.md` 第 7 节追加一条变更记录：目标 / 文件 / **决定与取舍** / **新踩的坑** / 验证 / 回滚。
6. 新坑写进第 5 节（现象 → 根因 → 替代），未验证的能力写进第 6.5 节，不要只写在提交信息里。
7. 提交署名 `HolyMelody <2798425127@qq.com>`，推 Gitee 与 GitHub 两个远端。

## 硬约束

- `.ps1` 必须是 UTF-8 **带 BOM**；C++ 源用 `-finput-charset=UTF-8` 编译。
- 不装驱动、不常驻 PowerShell、不弹 UAC；权限靠计划任务 `HighestAvailable`。
- 界面与传感器结构体同版本成对替换，禁止混搭（`SensData` 字段变过）。
- 别改第三方的配置文件（HWiNFO 的 `Shared Memory` 由使用者自己勾）。
- 条窗挂进任务栏、合成点击这两条已验证不可行，见 `ENGINEERING.md` 第 5 节，不要重试。
- 对外取数只有 `src\nm_status.h` 一个实现点。新增指标必须同时进 `NmStatus` 与格式化函数，否则只有界面自己知道、AI 拿不到。
- 测新编译的二进制先改成正式文件名（`.exe.new` 会被 PowerShell 当文档拒绝执行，表现为“程序没输出”）。
- 刘海条（`NotchMonBar`）的可见性只准走 `NoteApply()` 一道闸门。禁止在别处直接 `ShowWindow(g_note, …)` / `SetTimer(g_note, 1, …)`——历史上“任务栏条和刘海条同时出现”就是这么来的（`ENGINEERING.md` 第 7 节 v5.7.8）。
- 探窗口按**类名**找：`NotchMonBar` / `NotchMonTaskBar` / `NotchMonPanel`。`NotchMon` 只是标题，`FindWindow` 找不到。
- 覆盖 exe 前先确认 `Get-Process NotchMon` 为空（退出到镜像卸载有 3–5 s），否则 `Copy-Item` 报“被另一个进程占用”，那不是权限问题。
- 架构门禁在 `ARCHITECTURE.md`：加能力前先查"唯一落点表"，没有落点就先明确数据所有者和模块边界再写调用方。单次改动要记录体量与验证；旧版 `src\NotchMon.cpp` 5,500 行预算已过期，不作机械门槛，当前基线见架构文档。
- 三窗画布只准走 `GfxFrame`（`FrameBegin/FrameFinish/FrameBlit/FrameFree`）。再出现第二个 `CreateDIBSection` + SDF + `UpdateLayeredWindow` 组合，按事故处理。
- 温度只准走 `TempDisplay()`，字体只准走 `MkFont()`，状态文本只准走 `src\nm_status.h`。这三处历史上分别被抄过 3–8 份。
- 程序化验收 UI：临时以**普通权限**前台起一份实例，再 `SendMessageTimeout(WM_COMMAND, 1010/1004)` 打开管理页/名单并按窗口矩形截图；提权实例收不到低完整性消息（`GetLastError()=5`，见 `ENGINEERING.md` 第 5 节）。
- 找自家窗口用 `EnumWindows` + `GetClassName` 比对类名；本机实测 `FindWindow(类名, NULL)` 返回 0。
