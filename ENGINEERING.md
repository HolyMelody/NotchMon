# 工程账本（ENGINEERING）

这份文件是给「下一个接手的人或 AI」看的，不是用户手册。目标只有一个：**换一台机器、换一个 AI，能在不重复踩坑的前提下把定制改完。**

约定三条：

1. 动手前先读本文件第 2、3、4 节，确认这台机器的事实和构建链没变。
2. 任何一次改动，无论成败，都在第 7 节「变更记录」追加一条。写清现象、根因、试过什么、最后怎么解。
3. 本节结论只写已经在这台机器上跑过的；没跑的一律标 `未验证`，不要把推断写成结论。

---

## 1. 项目定位

Windows 原生状态观察与动态控制系统，以刘海条/任务栏条与管理面板反馈。5.10.22 是当前正式运行件，策略窗口只描述资源读数对照，不再生成代理收益或推荐。历史内存动作保持安全暂停，尚无真实前台配对收益证据。约束：不常驻 PowerShell、不装驱动、不弹 UAC；界面与采样全在原生 C++；配置只走 ini 与计划任务。

三个可执行 + 两个脚本的分工见 `README.md`「组成」。这里只记工程事实。

## 2. 本机事实快照（定制基线）

| 项 | 值 |
|---|---|
| 机型 / CPU | `11th Gen Intel Core i5-11300H @3.10GHz`，4 核 8 线程，Tiger Lake-H，TjMax≈100℃ |
| 内存 | 15.79 GB（任务管理器口径），提交上限 28 GB |
| 系统 | Windows 10 19045（22H2），任务栏在底部、未自动隐藏 |
| 屏幕 / DPI | 2240×1400，缩放 150%（DPI 144） |
| 权限模型 | 界面与传感器走计划任务 `NotchMonUI` / `NotchMonSens`，`HighestAvailable`，开机即为提权态；`schtasks /create /rl HIGHEST` 在非管理员会话会被拒 |
| HVCI（内存完整性） | 注册表项不存在，未开启 |
| 温度来源 | 主：`PawnIO + IntelMSR.bin`（Intel 签名只读驱动，随 `NotchMonSens.exe` 落地） |
| HWiNFO64 | `C:\Program Files\HWiNFO64` 已安装、默认不运行、`Shared Memory` 未勾（仅当需要每核温度时才启用） |
| 工具链 | `E:\app\MinGW\bin\g++.exe` / `windres.exe`；`C:\Program Files\7-Zip\7z.exe` |

换机器时先重测这几项，尤其**分辨率+DPI**与**任务栏位置/自动隐藏**，条的位置算法全依赖它们。

## 3. 构建与部署（唯一入口，别自创）

```powershell
# 界面（改动 src\NotchMon.cpp、src\nm_panel.cpp 或 src\nm_exp.cpp 后；三个都要一起编）
& "E:\app\MinGW\bin\g++.exe" -O2 -s -mwindows -municode -finput-charset=UTF-8 `
  -o NotchMon.exe src\NotchMon.cpp src\nm_panel.cpp src\nm_exp.cpp `
  -lgdi32 -luser32 -lshell32 -lpdh -lole32 -loleaut32 -lpsapi -lmsimg32

# 零告警核对（改完必跑；三个单元各自单独编一次，输出必须为空）
& "E:\app\MinGW\bin\g++.exe" -O2 -Wall -Wextra -mwindows -municode -finput-charset=UTF-8 `
  -c src\NotchMon.cpp -o diag\w1.o
& "E:\app\MinGW\bin\g++.exe" -O2 -Wall -Wextra -mwindows -municode -finput-charset=UTF-8 `
  -c src\nm_panel.cpp -o diag\w2.o
& "E:\app\MinGW\bin\g++.exe" -O2 -Wall -Wextra -municode -finput-charset=UTF-8 `
  -c src\nm_exp.cpp -o diag\w3.o

# 面板单独出工具（截图 / --selftest 用；不加 -DNM_PANEL_TOOL 就没有 wWinMain）
& "E:\app\MinGW\bin\g++.exe" -O2 -s -municode -finput-charset=UTF-8 -DNM_PANEL_TOOL `
  -o ui\ui_proto.exe src\nm_panel.cpp -lgdi32 -luser32 -lmsimg32

# 传感器
& "E:\app\MinGW\bin\g++.exe" -O2 -s -mwindows -municode -finput-charset=UTF-8 `
  -o NotchMonSens.exe src\NotchMonSens.cpp -ladvapi32

# 守护
& "E:\app\MinGW\bin\g++.exe" -O2 -s -mwindows -municode -finput-charset=UTF-8 `
  -o NotchMonGuard.exe src\NotchMonGuard.cpp

# 出包（改 tools\build-release.ps1 的 $Ver 之后）
powershell -NoProfile -ExecutionPolicy Bypass -File tools\build-release.ps1
```

替换正在运行的界面（别直接覆盖，文件被占用会失败）：

```powershell
Stop-Process -Name NotchMon -Force; Start-Sleep -Seconds 3
Copy-Item 新编译.exe NotchMon.exe -Force
schtasks /run /tn NotchMonUI
```

三条硬规矩：

- 所有 `.ps1` 存成 **UTF-8 带 BOM**。PowerShell 5.1 读无 BOM 的 UTF-8 会解析失败（`restore.ps1` 就这样被改坏过一次）。
- C++ 源统一 `-finput-charset=UTF-8`，文件本身是 UTF-8。
- 改完 exe 要同步三处指纹：`src\backup\new\`、`src\backup\restore.ps1` 的 `[new]` 段、README/验收报告里的哈希。`restore.ps1 -Check` 必须全绿再提交。

## 4. 可行的路径（已经跑通，可复用）

| 能力 | 做法 | 验证入口 | 代价 |
|---|---|---|---|
| 封装温度（主） | `NotchMonSens.exe` 经 `PawnIO + IntelMSR.bin` 读 `0x1A2`（Tjmax）、`0x19C`（每核 DTS），`温度 = Tjmax − 读数` | 界面 `TEMP`、`diag\ui.log` 的 SensData | 零新增进程、零新增驱动，1℃ 粒度 |
| 每核温度 + 0.5℃（可选增强） | 只读映射 `Global\HWiNFO_SENS_SM2`，校验 `0x53695748`，按显式偏移取表头与读数，每条取末尾四个 double 的第一个 | `ui.log` 的 `hwinfo: 表 … 元素 … 字节，封装偏移=…` | HWiNFO 常驻约 30 MB（**仅当用户主动勾 Shared Memory**）；未开时每 15 s 一次失败调用、零内存 |
| 贴任务栏显示 | 独立 popup 窗（`WS_EX_TOOLWINDOW\|TOPMOST\|NOACTIVATE`），每秒按 `TrayNotifyWnd` 左边缘重算位置，DPI 走 `WM_DPICHANGED` | 截屏 `diag\tb_overlay.png`；`ui.log` 的 `taskbar:` 行 | 一条 378×46 物理像素窗，无子窗口 |
| 条上直接跑优化 | 条窗口内切两块命中区：左侧开管理页，右侧 48 DIP「优化」药丸调 `DoOptimize()` | `ui.log` 的 `药丸按下，跑一键优化` + `fast lane: …` | 无 |
| 真交互验证（窗口在提权进程里） | 从**进程内部**用调试钩子触发，例如临时编译一份读环境变量后调 `PanOpen()` 的副本 | `diag\panel_shot.png`（584×488，七行完整） | 仅测试期，正式包不含任何开关 |
| 守护误清收口 | 判据改 `可用<800M` 且 `硬缺页>2000/s` 连续 3 拍 + `待机≥250M` + 冷却 240 s，成功后计数清零 | `diag\guard.log` 的 `配置 |` 与 `账本 |` 行 | 每 4 分钟一次采样，几乎零 CPU |
| 版本回滚 | `src\backup\restore.ps1 -Check / -To old / -To new`，成对替换 UI+Sens（结构体字段变过，禁止混搭） | `-Check` 两段全绿 | 无 |
| 温度通道自测（不需要真装 HWiNFO） | `tools\hwsm-selftest.exe <秒数>` 自建 `Local\HWiNFO_SENS_SM2` 假表（包温 45.5℃ + 四核 + 干扰项），界面下一轮自动接上 | `ui.log` 的 `hwinfo: 表 … 封装偏移=…，核心 4 个`；条上 `46℃`；面板 `核 44 45 46 47` | 零依赖，跑完自动写坏值让界面断开 |
| 缺 ini 自愈 | 程序启动时检查根目录，缺失就写默认 7 个键，已有不覆盖 | 删 `NotchMon.ini` 重启 → 文件重建、界面仍贴任务栏 | 无 |
| 状态取数口（对外只读） | 界面每秒把已算好的值写进 `Local\NotchMon_Status_v1`；`nm.exe`、`NotchMon.exe /status` 只读快照 | `nm status --json` 里 `source=snapshot`、`snapshot_age_ms<1000`、数字与条上一致 | 界面 WS +1.6 MB（共享段），CPU 不变；`nm status` 约 10 ms |
| 两个入口一个口径 | 结构体与格式化函数只放 `src\nm_status.h`，`NotchMon.exe`（GUI）与 `nm.exe`（console）各自编译同一份 | 两个入口输出逐字比对 | 头文件里全是 static 函数，各自内联，没有导出依赖 |
| 窗口可见性收成一道闸门 | `NoteApply()` 统一判 `g_showMode==0 && g_visible && !g_autoHidden`；启动、切形态、全屏自动藏/恢复、显示隐藏切换、第二实例提示全部走它 | 探针 `FindWindow("NotchMonBar")`+`IsWindowVisible`；合成无边框全屏进出两轮 | 一个函数、三个 bool，无新增线程与定时器 |
| 合成全屏做回归 | PowerShell 建 `FormBorderStyle=None` + 手动 `Bounds=屏幕`（**不能用 `WindowState=Maximized`**，`IsZoomed` 会被判成“普通最大化”）+ `TopMost`，进出各 2 s | 修复前 `after note=VISIBLE`，修复后 `after note=hidden` | 零依赖，不装播放器、不进游戏 |
| 任务栏条常驻不自隐 | 进制栏条只在自己那条规则下隐藏：任务栏本身不可见（自动隐藏）。不再判“前台全屏” | 合成全屏期间查 `NotchMonTaskBar` 仍是 `VISIBLE` | 少一套判断、少一个失败模式 |
| 条“该在而不在”自愈 | 每秒查 `IsWindowVisible`，不在就 `TbShow()` 并写 `taskbar: bar was hidden, re-show`；每 10 秒重申置顶 | 外部隐藏/Explorer 重启后条自动回来 | 每秒一次 `IsWindowVisible`，可忽略 |
| 自己拉起 HWiNFO（opt-in） | `[hw] wake=1` 时，映射打不开且进程不在且 exe 存在 → `ShellExecute` 拉起，每次开机最多一次 | 实测拉起成功（`ret=42`），但 HWiNFO 停在主窗口、无 Sensors 模式，映射仍 `err=2` | 只在用户明确打开开关时发生；默认关 |
| 三窗画布收口（v5.8.0） | 三块画布统一走 `GfxFrame`：`FrameBegin` 建/复用 DIB 并铺竖向渐变，`FrameFinish` 做 SDF 圆角 + 内侧细边 + 外圈淡阴影 + 预乘，`FrameBlit` 只负责 `UpdateLayeredWindow` | 管理页 `diag\pan_580.png`、放行名单 `diag\pol_580.png` 与收口前一致 | 行数 −86、exe −5 KB；三处逐字相同的数学只剩一份 |
| 不点鼠标验收面板/名单 | 停提权实例 → 以**普通权限**前台起一份 `NotchMon.exe` → `SendMessageTimeout(WM_COMMAND, 1010 或 1004)` → 按 `GetWindowRect` 截该窗 | `ui.log` 出现 `panel: 584x488` / `policy window: … 544x298`，截图内容完整 | 仅验收期；验完 `Stop-Process` 再 `schtasks /run /tn NotchMonUI` 回到提权实例 |
| 崩溃现场留痕 | `SetUnhandledExceptionFilter(CrashFilter)`：只往 `diag\ui.log` 写 `CRASH code=… at=… kind=read/write bad=…`，再 `EXCEPTION_CONTINUE_SEARCH` | `ui.log` 里搜不到 `CRASH` 就说明本轮没有未处理异常 | 不做分配、不恢复、不弹窗，避免异常上下文里再崩一次 |
| 句柄趋势（GDI/USER） | `NmSnapPush` 每 10 秒取一次 `GetGuiResources(GR_GDIOBJECTS/USEROBJECTS)` 写进快照 | `nm status` 的"界面句柄"行；`--json` 的 `handles` | 两个整数；长期单调涨就是漏 GDI/USER |

## 5. 不可行的路径（试过、死了、别再试）

| 尝试 | 现象 | 根因 | 替代方案 |
|---|---|---|---|
| `SetParent` 把条窗挂进 `Shell_TrayWnd` | 日志报 `embedded`、`IsWindowVisible=True`、`GetWindowRect` 落在任务栏内，但截屏整块空白 | 跨进程父子窗口的 DPI 虚拟化：两进程感知级别不同，坐标与绘制被换算两次 | 独立 popup 贴窗（`bar=overlay`），`bar=embed` 只记一行日志、恒按贴窗跑 |
| 创建时直接以任务栏为父（`WS_CHILD`） | 出一块纯色、位置左移一截、文字不出 | 同上 | 同上 |
| `SendMessage/PostMessage(WM_LBUTTONUP)` 触发条窗点击 | 多数不生效、偶发生效，日志时有时无 | 目标进程是 `HighestAvailable` 提权态，非提权脚本的消息被 UIPI 拦掉 | 测试走进程内钩子；真实验证交给真人点一次 |
| 用 `mouse_event` 合成点击条左侧 | 药丸区偶发成功，文字区多次无响应 | 合成输入落到哪个窗口不稳定（该点曾被 `Ghost` 类窗口覆盖） | 同上，不靠合成输入做验收 |
| 把 `NotchMon.ini` 打进安装包资源（`110 RCDATA`） | `windres` 报 `can't open file ..\dist\payload\NotchMon.ini`；`Copy-Item` 与 `[IO.File]::Copy` 都出现“复制成功但不落地” | 疑似防病毒/文件系统拦截，未定位到确证 | 安装包只靠程序内置默认值；`NotchMon.ini` 只随绿色版走 |
| 自写 KMDF 驱动读 MSR | 未实施 | 需签名/testsigning、蓝屏风险、杀软误报、HVCI 冲突、卸载残留，成本换 0.5℃ 不划算 | 复用 Intel 签名的 `PawnIO`（已随 Sens 落地） |
| `LibreHardwareMonitor + WMI` | 未采用 | 要多带一个第三方驱动 + 一个常驻进程，只有“要分发给别人”时才划算 | 自用走 MSR + 可选 HWiNFO |
| `GetPrivateProfileIntW` 读 `mode=taskbar` | 返回 0，显示位置错成刘海条 | 该函数只认十进制数字，非数字值一律回 0 | 一律用字符串读 + 自己比较 |
| `schtasks /create /rl HIGHEST` 在普通会话 | `Access denied` | 建 Highest 任务本身就要管理员 | 用已提权的安装器/`setup-*.bat` 建任务，人工只做一次 |
| `Start-Process -Verb RunAs` 自提权 | 本机秒拒 | UAC 策略 | 同上，靠计划任务的 Highest 直接起 |
| `$pid` 当变量名写进 ps1 | `Cannot overwrite variable PID` | `$pid` 是 PowerShell 只读自动变量 | 换名（如 `$ppid`） |
| 外部工具自己现采 CPU/内存当“实时数” | 每次 0.7–1 s，且和条上不是一个口径（一个 700 ms 窗、一个 1 s 窗口 + EMA） | CPU 占用必须两次采样间隔才有意义；口径不同必然对不上 | 读界面写好的快照（第 4 节第一行） |
| 按 `GetFileType` 分支用 `WriteConsoleW` 输出 | 控制台存在但 stdout 被接管（管道/重定向/宿主进程）时整段静默，文件 0 字节 | `WriteConsoleW` 只认真控制台句柄，管道上直接失败且不报错 | 一律写 UTF-8 字节；真控制台先临时切 `CP_UTF8` 再写回原 CP |
| 可见性在各处自己 `ShowWindow(g_note,…)` | 任务是任务栏形态，顶部刘海条也冒出来，`ui.log` 里 `auto hide/auto show: fullscreen` 成对刷 | `g_note` 是否可见的说法分散在三处（全屏恢复、显示切换、第二实例闪一下），都不读 `g_showMode` | 收进 `NoteApply()` 单一闸门（第 4 节） |
| 全屏判定对所有形态都跑 | 任务栏形态下每秒都做一次判定并“恢复”刘海条 | 任务栏条长在任务栏里，全屏时自己就看不见，这套逻辑只对刘海形态有意义 | 全屏判定只在 `g_showMode==0` 时执行 |
| 用 `FindWindow("NotchMon")` 找刘海条 | 返回 0，误以为窗口没创建 | `NotchMon` 是窗口标题，类名是 `NotchMonBar` | 一律按类名找：`NotchMonBar` / `NotchMonTaskBar` / `NotchMonPanel` |
| `Stop-Process` 后立刻 `Copy-Item` 覆盖 exe | `The process cannot access the file … being used by another process`，看着像没权限 | 进程被杀到镜像卸载之间有 3–5 s 间隔（提权进程更慢），不是权限问题 | 停进程后先 `Get-Process` 确认为空再拷；拷完再 `schtasks /run` |
| 任务栏条也套“全屏就藏” | 条整条消失，过一会儿或切窗口才回来，`ui.log` 无任何记录 | 任务栏条长在任务栏里，真全屏时任务栏自己就被系统收了；这层判断只会误判（无边框播放器、F11 都能触发），且是 `SW_HIDE` 静默执行 | 删掉该判断，只保留“任务栏本身不可见才藏”（v5.7.9） |
| 布局函数在空间不够时 `return false` | 托盘图标一多，整条消失 | 上层把 `return false` 直接当成“隐藏”，没有降级 | 贴住任务栏左缘，永不返回 false（v5.7.9） |
| 拉 HWiNFO 进程就以为能拿到共享内存 | 进程起来了（53 MB）、窗口在主界面，`Global\HWiNFO_SENS_SM2` 还是 `err=2` | 映射只在 HWiNFO 的 Sensors 窗口里创建；`SensorsOnly=1/OpenSensors=1` 写在它自己的 INI 里也没让它进 Sensors 模式 | 不把“拉起”当“有数”，开关保持 opt-in，缺数照旧回落到 Sens |
| 低完整性会话给提权实例发 `WM_COMMAND` | `SendMessageTimeout` 返回 0、`GetLastError()=5`，窗口毫无反应 | 目标进程是 `HighestAvailable` 提权态，UIPI 拦掉低完整性消息（`Stop-Process` 能杀是因为终止权限走的是另一套） | 程序化验收先临时起普通权限实例（第 4 节）；真实点击交给人工 |
| `FindWindow(类名, NULL)` 找自家窗口 | 返回 0，可 `EnumWindows` 明明能枚举出 `NotchMonMsg/Bar/TaskBar` | 未定位到确证（同会话、同类名可见），疑似窗口站/桌面枚举差异 | 一律 `EnumWindows` + `GetClassName` 比对类名，不用 `FindWindow` |
| 多段文本 splice 脚本，锚点在多个函数里重复出现 | `NotchMon.cpp` 从 5,100 行涨到 10,205 行，`CardPaint` 出现两次 | `IndexOf` 没带"从哪往后找"，第二次 splice 命中起点之前的同名行，`head+new+tail` 把中段整体复制一遍 | 锚点必须唯一：`IdxOf $pat $from` + 断言命中数 = 1；改前先确认 git 干净可回滚 |
| 备份与改写脚本放在同一条命令里 | 备份文件与源文件一起变成 10,205 行的坏文件，等于没有备份 | 复制发生在本次脚本执行之后（或同一管道内），源文件那时已被改写 | 备份单独一条命令先落盘；真正的干净回滚点是 git HEAD |
| 用 `strtod` 解析 `params.json` 里的 `0.08` | 编译通过、功能正确，但 exe 从 174,592 B 涨到 189,952 B（+15 KB） | mingw 的 `strtod` 会拖进整张十进制转换表（软浮点/大数分支），而项目全程只读 4 个整数阈值 | 只认整数键；比例键由 `nm_probe.ps1` 预先换算成 MB（`standby_purge_mb`），C++ 侧用 `atoi` |
| 想用 `WritePrivateProfileStringW` 顺手改 ini 的注释 | 键值能改，那行 `; 守护：…800M…250M` 原样留着，和渲染出的 647/1293 自相矛盾 | Win32 Profile API 只能写"节 + 键 + 值"，没有写注释的能力 | 注释只在模板里写一次，且不写具体数值；装机的旧注释一次性正则为"由 params.json 渲染，手改会被覆盖" |
| 用"队列长度 > 核数"判机器忙 | 本机（4C8T、Defender 常驻 200–315%）清闲时队列就有 9，判据恒真 | 队列长度是瞬时就绪线程数，杀软与 Electron 多进程会长期抬高它；它反映的是"有人在抢"，不是"用户在等" | 叠加第二条判据：近一档 CPU ≥1% 单核且 WS ≥80 MB 的进程数 ≥2；两条同时成立才算并发 |
| `Get-Counter "\System\Processor Queue Length"` 取队列 | 中文系统上按英文名报"找不到计数器" | 性能计数器名随系统语言本地化，`Get-Counter` 不做翻译 | 程序内用 `PdhAddEnglishCounterW`（内部按索引映射）；外部核对用 WMI `Win32_PerfFormattedData_PerfOS_System.ProcessorQueueLength`（MOF 名不本地化） |
| 把测试副本 `NotchMon_test.exe` 放进 `diag\` 运行 | 看着"进程起来了但什么都没写"，日志跑到 `diag\diag\ui.log`，第二次启动直接 `second instance blocked, exiting` | root 由 exe 所在目录决定（`PathUnder`），副本换目录就等于换一套数据/日志路径；单实例互斥按进程名+互斥名生效 | 测行为一律用根目录的 `NotchMon.exe`；副本只用来验证"能不能编出来" |

### 2026-12-15 补充：退出、一致性与回执

| 现象 | 根因或证据边界 | 替代 |
|---|---|---|
| 历史 Stop 忽略等待结果，超时仍关线程与事件句柄 | 活线程可能继续访问已释放依赖；第一轮完整隔离测试 Idle join 超过 3 秒并以 1460 退出，该次具体阻塞阶段未知 | 只在 WAIT_OBJECT_0 后释放；先唤醒全部生产者；Idle 给 10 秒、其他 owner 3 秒；加取消点与阶段日志。仍超时则保留依赖、记录后只终止自身，可能丢缓冲样本 |
| 追加字段却共用旧状态映射；逐字段覆盖共享账本 | reader/writer 可能布局错位或混读两个周期 | schema 4 独立映射；UI/nm 成对；sequence 校验最多重试 4 次；账本完整局部构造后发布，读锁失败复用完整旧副本并保留年龄 |
| UI 已确认但仍报告 pending | 采样线程下一拍尚未消费，被误当成界面仍未应答 | pending 同时核对原子 done ticket；实际消息队列测试覆盖 ack 后消费前状态 |
| 部署固定等 5 秒，只读一次快照就自动回滚 | 忙机快照可能超过 5 秒；旧 JSON 还把 ui_running 直接当作 fresh。第一次 5.10.22 尝试未保存失败状态，不能确定唯一原因 | 有上限地轮询新进程和新鲜快照，失败先保存证据再恢复旧配对；ui_running 表达发布者报告存活，新增 snapshot_fresh 表达新鲜度 |
| 实验列表的 static vector 同时被 IO 刷新和 UI 导出修改 | LoadSamples 的样本锁不保护 ExpList 自己的静态合并缓存，resize/sort 与迭代存在数据竞争 | 独立缓存锁仅保护 key、发布与私有快照复制；磁盘读取/排序在锁外；epoch 拒绝旧刷新覆盖，pending generation 区分同秒样本 |
| 一次读失败被缓存成零条数据 | 样本数 0 同时表示空文件与失败，只核对元数据不足以判成功 | LoadSamples 独立输出读取成功且稳定状态；失败不发布缓存，释放独占句柄后无需更改文件即可重试恢复 |

### 5.10.22：隔离 UI 验收与阶段退出

- 现象：按 DPI/96 折算点击未触发实验台体检。根因：专业面板按工作区缩小，实际缩放可小于 DPI 比例；自动周检也会造成“体检已启动”的假阳性。替代：按客户区宽/1400 定位，等待 203 命中区出现；隔离标记压住自动周检，再验证检查文件时间确实变化。
- 现象：早先候选退出时报 IO join 258，3 秒后以 1460 结束。日志只定位到 IO owner，唯一阻塞调用未知。替代：操作之间响应 shutdown 并记录阶段；正在执行的同步调用仍不可取消，超时保留依赖并终止自身。不能仅加等待预算掩盖。
- 现象：线程 CPU 加总小于进程 CPU。根因：两次 NtQuery 快照之间已退出的 RefreshOnce 不在末次线程列表。替代：隔离构建在真实函数入口/出口取 QueryThreadCycleTime，首拍初始化与稳态分开；周期不能直接换算成应用响应时间。
- 后续自然负载仍记录任务栏 WM_PAINT 5657 ms、健康拍约 5750 ms；仅凭墙钟跨度无法区分阻塞调用、缺页和调度。一次 CLI 8 秒超时，后续 Responding=True、新鲜 snapshot。保留为未解决长尾，不能用三轮隔离通过或一张截图宣称所有交互已解决。

## 6. 关键接口与数据

- **SensData 共享内存**：`Local\NotchMonSens_v1`，字段含 `cpu/mem/freeMB/tempC/freqMHz/magic`。UI 与 Sens 必须同版本成对替换。
- **HWiNFO 共享内存**：`Global\HWiNFO_SENS_SM2`；头偏移 `sig@0 / offS@24 / szS@28 / nS@32 / offR@36 / szR@40 / nR@44`；读数区每条末尾 32 B 是 `Value/Min/Max/Avg` 四个 double，取第一个；字符串为 ANSI。
- **配置** `NotchMon.ini`：`[ui] mode=taskbar|notch|off`、`bar=overlay|embed`（`embed` 已废）；`[guard] avail_mb / pages_in / standby_mb / cooldown_s`；`[hw] wake=1` 才允许软件自己拉起 HWiNFO（默认关、每次开机最多一次）。
- **日志**：`diag\ui.log`（启动轮转至 ui.log.old）、`diag\guard.log`、`diag\guard_ack.log`、`diag\guard_request.flag`。
- **窗口类名**：条 `NotchMonTaskBar`、面板 `NotchMonPanel`、消息窗 `NotchMonMsg`、刘海条 `NotchMonBar`（**不是** `NotchMon`，那是标题）。
- **计划任务**：`NotchMonUI`（界面，Highest）、`NotchMonSens`（传感器）、`NotchMonGuard`（守护）。
- **状态快照**：Local/NotchMon_Status_v4（Windows 映射名分隔符为反斜杠），schema 4；tick 为 GetTickCount，0 表示退出；单写者发布，读方最多 4 次一致性尝试；UI 与 nm 成对部署，SensData 未变。唯一格式在 src/nm_status.h。
- **状态新鲜度**：JSON 的 ui_running 是发布者报告的运行状态；snapshot_fresh 与 source=snapshot 才表示本次读取在 5 秒窗口内。source=snapshot_stale 时保留最后读数与年龄，不能据此执行控制；这不是独立的进程存活探测。共享布局不变，新增的是格式字段。
- **取数口**：`nm.exe status [--json]`（console，推荐给 AI）；`NotchMon.exe /status [--json]`（GUI，先 `AttachConsole` 再退回 `CONOUT$`）。输出字段唯一实现点是 `src\nm_status.h`。
- **自测工具**：`tools\hwsm-selftest.exe <秒数>` 造 `Local\HWiNFO_SENS_SM2` 假表；源码 `tools\hwsm-selftest.cpp`。

## 6.5 未验证清单（`已写代码` ≠ `已在这台机器跑通`）

下一个接手的人最容易犯的错，就是把「代码写了」当成「验证过了」。凡是没实测过的能力，一律列在这里，验证过了就删掉并写进第 7 节的变更记录。

5.10.22 当前边界：没有真实前台应用启动/切换/响应的配对基线或卡顿 WPR trace；内存动作保持暂停，未启用外部进程控制。最终隔离整应用三轮退出 89/2015/1138 ms，不能排除早先 IO 超时；阶段取消点不能取消正在执行的文件/内核调用。正式 CPU 30.27 秒为 0.258% 单核，随后 60.05 秒为 0.468%，未认定稳定达到 0.3%；不同负载旧窗口不构成收益对照。任务栏物理截图与双入口通过，真实全屏、Explorer 重启、多 DPI、长期体验与点击至绘制尚未完整验收。应用/钉住/删除/调参仍有 UI 文件写入，体检尚未保留子进程完成/失败反馈。缓存不能识别同路径、同大小且人为恢复 mtime 的外部替换；旧 AppendLine 短写/失败可能丢 pending 的边界仍在。

| 能力 | 状态 | 阻塞点 | 验证方法 |
|---|---|---|---|
| 5.10.8 完整运行态发布验收 | 双条热修复已部署，任务栏可见/刘海隐藏；完整发布未验收 | 全屏/Explorer 重启、真人切页、动作唯一入账、多机与持续新鲜度仍缺证据 | 局部回归用 `py -3 tools/test-visibility.py`；再逐项过 6.6，不以单次快照替代 |
| 条左侧点击 → 打开管理页 | **未验证（真人点击）** | 目标进程提权，脚本无法合成点击（UIPI） | 人手点一次条子左侧，看是否弹 `panel: WxH` 日志并出现管理页 |
| 药丸点击 → 秒级优化 | 已验证一次（真人点击命中，日志 `药丸按下` + `fast lane: … ms=1297`） | 同上，合成点击不稳定 | 人手再点一次，看结果卡与 `fast lane` 日志 |
| DPI 125% / 100% | **未验证** | 本机只有 150% | 改缩放重启，看条是否压住托盘、文字是否溢出 |
| ≥90℃ 橙色告警 | **未验证** | 本机跑不到 90℃ | 用 `tools\hwsm-selftest.exe` 把包温写成 95 再截面板 |
| 卸载后残留 | **未验证（本轮改动后）** | 需要跑一次卸载 | 装到临时目录 → 卸载 → 查目录、任务、注册表、ini 是否清空 |
| 安装器注册任务 | 已验证（历史多次） | 安装器本身是提权的 | `/extractonly <dir>` 只摊文件；完整安装需 UAC |
| 副屏行为 | 按设计不做 | 默认只主屏 | 不验 |
| 真 HWiNFO 接上 | **未验证（HWiNFO64 当前没在运行，`Global\HWiNFO_SENS_SM2` 打不开）** | 使用者手勾 Shared Memory 后必须让 HWiNFO 保持运行（管理员）；免费版 12 小时后会自动关掉，需重启 HWiNFO | 先 `OpenFileMapping` 探 `Global\HWiNFO_SENS_SM2`，有再跑 `nm status --json` 看 `temp_source=hwinfo`、`cores_c` 出数组 |
| HWiNFO 由软件自己拉起 | 实测拉起成功，但**没有共享内存**（停在主窗口，未进 Sensors 模式，映射 `err=2`） | 映射只在 HWiNFO 的 Sensors 窗口里建，属它的交互；`[hw] wake=1` 只保证“进程在”，不保证“有数” | 要 0.5℃ 就手动让 HWiNFO 进 Sensors 并保持常开；否则用 Sens 的 1℃ |
| 真实全屏程序（视频/F11/游戏）进出 | 未验证（只用合成无边框窗验过） | 合成窗覆盖“无边框铺满”这一路，独占全屏（`QUNS_RUNNING_D3D_FULL_SCREEN`）未实测 | 放一部全屏视频/进一次游戏，退出后看刘海形态能恢复、任务栏形态不冒刘海条 |
| 非提权会话读快照 | 已验证本机（`nm status` 在普通 pwsh 里读出提权进程的快照） | — | 换一个普通用户账户再跑一次 |
| 界面退出瞬间的快照窗口 | 已验证（`tick=0` 后立即走 `self`） | — | 停进程后 1 秒内跑 `nm status`，应显示 `source=self` |
| 32 位调用方读快照 | **未验证** | 本机只有 64 位；结构体含 `uint64/double`，32 位下对齐可能不同 | 若真要在 32 位工具里读，改成按字段名逐项读，别整块 memcpy |
| 管理页 / 放行名单渲染（v5.8.0 收口后） | 已验证（普通权限实例 + 消息触发 + 截窗，2026-12-12） | — | 见第 4 节"不点鼠标验收面板/名单" |
| 结果卡（v5.8.0 收口后） | 已验证（2026-12-12，`WM_COMMAND 1002` 触发快车道，`diag\card_580.png` 584x339）“优化进行中 剩 0:07” 与三按钮齐全） | — | 再点一次药丸即可复现 |

## 6.6 出包前验收清单（逐条过，缺一条不出包）

1. 编译三条全过（界面 / 传感器 / 守护），无新增警告。
2. `powershell -File src\backup\restore.ps1 -Check` `[new]` 段六项全绿，盘上就是本套。
3. 条截图：四段数字齐全、温度有值、药丸在右端、未压托盘图标（`diag\tb_overlay.png`）。
4. 面板截图：七行不溢出、`温度` 行有封装值（`diag\panel_shot.png`）。
5. `diag\ui.log` 无 `card show skipped`、无重复 `start:`、无 `CRASH`。
6. `diag\guard.log` 的 `账本 |` 行：硬缺页不是离谱值，阈值与 ini 一致。
7. 取数口：`nm status --json` 与 `NotchMon.exe /status --json` 都出数，`source=snapshot`、`snapshot_age_ms < 1000`、`temp_source` 与实际一致（没有 HWiNFO 时应为 `sens` 或 `none`）、`handles.gdi/user` 出数。
8. 进程开销：`WS ≤ 18 MB`、10 秒采样 `CPU ≤ 0.3%`。
9. 出包后核对 setup / zip 的体积与 sha256，写进 README 与验收报告。
10. 文档三件同步：`README.md` 版本节、`ENGINEERING.md` 第 7 节、验收报告对应小节。
11. 提交署名 `HolyMelody <2798425127@qq.com>`，推 Gitee 与 GitHub。

## 6.7 新增一个指标（最高频的定制动作）

以「条上再加一个数字」为例，固定五步，照抄即可：

1. **采样侧**：`NotchMonSens.cpp` 的 `SensData` 加字段；结构体变了就把版本号 +1（现在叫 `NotchMonSens_v1`），旧 UI 配新 reader 会读错位。
2. **读取侧**：`NotchMon.cpp` 的 `SensLoad()` 同步改结构体；两处必须同一次提交，成对替换。
3. **展示侧**：`TbText()` 拼字符串 → `TbMeasure()` 重算宽度（最小 150 DIP，右端还要给 48 DIP 药丸让位）。
4. **降级**：新指标拿不到值时显示 `—`，不要显示 0（0 会被当成真实读数）。
5. **验收**：截 `tb_overlay.png`；若是温度类，先用 `hwsm-selftest.exe` 造数据，别等真传感器。
6. **对外可取**：把新字段加进 `NmStatus` 与 `nm_format_json/text`，否则只有界面自己知道，AI 拿不到（v5.7.7 起这是硬要求）。

## 7. 变更记录（每次改动都往这里追加）

格式：`日期 · 版本 · 谁改 · 目标 / 改了哪些文件 / 新踩的坑 / 怎么验证 / 怎么回滚`

---

### 2026-12-12 · v5.7.5 · 任务栏四段数字 + 温度 + 优化药丸

- **目标**：条上从两段扩成 `CPU% · 内存% · 温度 · 可用`；右端加「优化」药丸；管理页补温度行。
- **文件**：`src\NotchMon.cpp`（温度读取模块、`TbText/TbMeasure/TbPaint/TbProc`、`PanPaint` 七行）、`NotchMon.ini`（未变）、`README.md`、`src\backup\restore.ps1`、`tools\build-release.ps1`（`$Ver=5.7.5`）。
- **新踩的坑**：
  1. 面板温度行一度恒显示 `封装 0℃`——格式串里用了全局 `g_tempPkg` 而不是本地的 `pkg`（回落到 Sens 值时全局仍为 0）。改成 `pkg` 后实测 `封装 45℃`。
  2. 合成点击进不了提权窗口（见第 5 节），验收改用进程内钩子编译一份测试副本，截 `diag\panel_shot.png` 确认 584×488、七行不溢出。
  3. `Set-Content -Encoding UTF8` 在 pwsh 7 写出的是**无 BOM** UTF-8，`restore.ps1` 随即被 PS 5.1 读坏（`Missing closing ')'`）。改用 `-Encoding utf8BOM`。
  4. 早期把「温度来自 MSR 通道」当新发现重讲了一遍，因为这条结论只散落在版本日志里。**本文件第 4 节就是为此建立**：结论要有唯一落点。
- **验证**：`diag\tb_overlay.png`（`CPU 100% · 内存 82% · 46℃ · 可用 2.9G` + 药丸）；`diag\panel_shot.png`（七行、`封装 45℃`）；`restore.ps1 -Check` 五项全绿；进程 `WS 16.2 MB / 私有 9.1 MB / 3 线程 / CPU 0.01%`。
- **回滚**：`restore.ps1 -To new` 回到本套；`-To old` 回 2026-12-10 改造前四行竖排版。

### 2026-12-12 · v5.7.5 文档补齐

- **目标**：把温度取数路线与失败路径写成账本，供后续每台机器定制时直接读。
- **文件**：`ENGINEERING.md`（本文件）、`AGENTS.md`、`README.md`（新增「温度取数路线账本」「走过的坑（不可行路径与替代）」两节）。
- **新踩的坑**：无（纯文档）。
- **验证**：README 两节与第 4、5 节内容一致；`AGENTS.md` 能在仓库根直接命中。
- **回滚**：`git revert` 对应提交。

### 2026-12-12 · v5.7.6 · 修三处缺陷 + 温度通道自测

- **目标**：把「未验证」变成「已验证」，顺手修掉会误伤的三处缺陷。
- **文件**：`src\NotchMon.cpp`（守护速率首拍、`HwEnsure` 每拍重试、封装优先级、`Local\` 回退、`EnsureDefaultIni`、空卡拦截、`card load` 日志）、`tools\hwsm-selftest.cpp`、`installer\Installer.cpp`（`APPVERSION` 5.7.6）、`tools\build-release.ps1`（`$Ver`）。
- **决定（按「不引入新风险、不涨开销」这条线做的取舍）**：
  1. 守护缺页率**不换数据源**，仍用 PDH，只在间隔 <2 s 或首拍时记未知。换 NtQuery 之类会引入新 API 依赖，收益不抵风险。
  2. 温度验证**不改第三方配置**，改为自己造同名假表（`Local\` 命名空间）。为此给 `HwEnsure` 加了一条 `Local\` 回退——对真 HWiNFO（Global）无影响，只是多一次失败的 `OpenFileMapping`。
  3. 封装值优先级写成四级，而不是删掉旧条件。旧条件 `!strstr(lb,"Package")` 实际会让任意 °C 读数当封装，这是选择错误的根因。
  4. ini 自愈放在**程序启动**而不是安装器。安装在 Program Files 需要提权，程序自己写根目录更简单，也顺带覆盖绿色版；安装器里对应的代码撤掉，避免留一段没被测过的提权写文件逻辑。
  5. 空卡处理选「不显示 + 留日志」，不选「弹一张占位卡」。白板比没卡更让人困惑。
  6. 没有新增常驻线程、没有新增定时器：重试并进现有每秒那一拍，内存与 CPU 与 5.7.5 持平（`WS 16.2 MB / 3 线程 / 0.01–0.02%`）。
- **新踩的坑**：
  1. `EnsureDefaultIni` 第一版编进了 exe 但没生效——原因是**替换 exe 前那次编译早于该改动**，`Copy-Item` 把旧产物又拷了一遍，`Test-Path NotchMon.ini` 为 False。教训：改完先确认二进制里真的有新代码（直接读 exe 里的特征字符串），再谈验证。
  2. `HwEnsure` 原本只在启动和面板重绘时调用，任务栏模式下永远不重试；假表建好后日志一条都没有，正是这个原因——不是解析器的问题。
  3. `Stop-Process` 传了不存在的参数名（`-ErrorAccessPreference`）直接报错，后面整段没执行；PowerShell 参数写错不会自动降级。
- **验证**：`hwsm-selftest` 假表 → `hwinfo: 表 2 传感器/8 读数 … 封装偏移=928，核心 4 个`、`共享内存接上，封装 45.5℃`；条 `46℃`；面板 `封装 46℃ · 核 44 45 46 47`；删 ini 重启后 7 键自动重建；`guard.log` 首拍写 `硬缺页 未知（首拍）/s`。
- **回滚**：`restore.ps1 -To new`（本套）；`-To old` 回四行竖排版。

### 2026-12-12 · v5.7.7 · 状态取数口（nm status / NotchMon.exe /status）

- **目标**：让“这台机器现在怎么样”有一个唯一口径的取数口，AI 不必每次现拼命令、算出跟条上不一样的数。
- **文件**：`src\nm_status.h`（新增：结构体 + 快照读写 + 现采降级 + 文本/JSON 格式化 + 输出）、`src\nm.cpp`（新增：console 入口）、`src\NotchMon.cpp`（`NmSnapPush` 每秒推快照、`/status` 分支 + `AttachConsole`、退出置 `tick=0`、include 头文件）、`installer\Installer.cpp`（`APPVERSION` 5.7.7、`g_files` 加 110）、`installer\installer.rc`（110 RCDATA）、`tools\build-release.ps1`（`$Ver`、payload 与绿色版加 `nm.exe`）。
- **决定与取舍**：
  1. **快照由界面写，不由 CLI 现采**。CLI 现采要 0.7–1 s，且与条上不是一个窗口/口径；写快照后 `nm status` 约 10 ms，数字与条上同一份。
  2. **A、B 都做，但只写一份实现**。方案 A（`NotchMon.exe /status`）复用同进程；方案 B（独立 `nm.exe` console）解决 GUI 子系统在 PowerShell 里“不等待、输出可能丢”的问题。两者共用 `nm_status.h`，格式化只写一次。
  3. **温度不在 CLI 里重新解析 HWiNFO**。CLI 只读 Sens 的主路（`Local\NotchMonSens_v1`，四个字段，零解析成本）；HWiNFO 的封装与每核只在快照里有，界面没跑就没有——宁缺不猜。
  4. **不加线程、不加定时器**：快照写进已有的每秒 `WM_TIMER`，`HwReadCores` 每次只读几个 double。实测 WS 16.2 → 17.8 MB、CPU 0.01%（共享段带来的页，不随采样增长）。
  5. **进程 Top 只按工作集、不带单进程 CPU**。单进程 CPU 也要两次采样，会让一次查询从 10 ms 变 1 s，收益不抵。
- **新踩的坑**：
  1. `.exe.new` 后缀被 PowerShell 当“文档”拒绝执行（`Cannot run a document in the middle of a pipeline`），看起来像“程序没输出”；换成正式名 `nm.exe` 才跑通。**测试二进制一律先改成正式名**。
  2. 第一版 `nm_emit` 按 `GetFileType` 分支用 `WriteConsoleW`：宿主进程把 stdout 换成管道、控制台仍存在时，整段静默、文件 0 字节。改成一律写 UTF-8 字节 + 真控制台临时切 `CP_UTF8`（见第 5 节）。
  3. 进程 Top 第一版写成 `out[cnt++]` 填满整个 `procs[5]` 数组，越界把栈踩坏，最大那个进程的工作集读出来是 **6,619,256 MB**（6.6 TB）。改成边扫边插的 top-k，永远不越界。
  4. 宽字符 `swprintf_s` 里混用 `%s` 和窄字符串字面量 `"true"`，输出成 `慦獬enotch`（把 `true\0` 当宽字符解码）。格式串统一 `%ls` + `L"true"`，窄字符串一律 `%hs`。
  5. 文本里 Top 的分隔符也写成 `%s`，结果 `Doubao.exe 1623MWeixin.exe · 474M` 连成一行。
- **验证**：`nm status` → `NotchMon 5.7.7 · 任务栏 · 提权 · 运行 0 分 4 秒 · 快照 31 毫秒前`，`账本 可用2775M · 待机2772M · 空闲2M … 硬缺页47/s`，`守护 开 · 可用<800M 且 硬缺页>2000/s 连续 3 拍 · 冷却 240 秒`；`--json` 里 `source=snapshot / ui_running=true / temp_source=sens / temp_c=45`；停 UI 后 `source=self / snapshot_age_ms=-1 / ledger.ok=false`；`NotchMon.exe /status`（含重定向到文件）500 B 文本、797 B JSON，两入口内容一致；开销 `WS 17.8 MB / 私有 10.1 MB / CPU 0.01%`。
- **回滚**：`git revert` 本提交即可（`nm.exe`、`nm_status.h` 为新增文件；`NotchMon.exe` 的 `/status` 分支与快照写入可整体摘除，不影响条上显示）。
- **本版产物指纹**：`NotchMon.exe` 176,640 B `58DD8945…297B15CB`；`nm.exe` 26,112 B `7E1EA49F…227434AE`；`NotchMonGuard.exe` / `NotchMonSens.exe` / `Optimize.ps1` / `IdleScan.ps1` 与 v5.7.6 同指纹；`dist\NotchMon-5.7.7-setup.exe` 484,352 B `7E690061…3749D30F`；`dist\NotchMon-5.7.7-portable.zip` 194,475 B `DD6E126E…579B48F5`。
- **出包校验法**：`LoadLibraryExW(setup, 0, LOAD_LIBRARY_AS_DATAFILE)` + `FindResourceW(id, RT_RCDATA)` 逐个 ID 查在不在、`SizeofResource` 对不对得上源文件——不用提权、不用真装。实测 101–110 全在，110 = 26,112 B（`nm.exe`）。

### 2026-12-12 · v5.7.8 · 两种形态同时出现 → 可见性收成一道闸门

- **目标**：修掉“显示位置选任务栏，顶部刘海条也一起冒出来”的双条现象；顺手统一两种形态的温度口径。
- **现象与根因**：刘海条是否可见，有三个地方各判各的、都不读 `g_showMode`：①全屏自动隐藏的恢复分支无条件 `ShowWindow(g_note)`；②显示/隐藏切换（热键/托盘）直接 `ShowWindow` + 重开定时器；③第二实例“闪一下”只找刘海条。任务栏形态下前台进出过一次无边框全屏，①就把刘海条拉回来了，`ui.log` 里成对的 `auto hide/auto show: fullscreen` 就是复活记录。
- **决定与取舍**：
  1. **只加一个闸门，不逐处打补丁**。`NoteApply()`：`g_showMode==0 && g_visible && !g_autoHidden` 才显示，启动/切形态/自动藏与恢复/显示切换/第二实例全走它。三个 bool 是原有状态，没有新增线程、定时器或内存。
  2. **全屏判定只在刘海形态下跑**。任务栏条长在任务栏里，全屏时自己就看不见，那套逻辑对它无意义；这样任务栏形态每秒少一次 `GetForegroundWindow`+`SHQueryUserNotificationState`。
  3. **`ToggleVisible` 不再 `KillTimer`**。原来隐藏时把每秒定时器关掉，连带快照也停；改成定时器常驻（它同时驱动快照、卡片、空闲采样），隐藏只影响可见性。代价：隐藏期间仍有每秒一拍，实测 CPU 仍 0.01%。
  4. **刘海样式也吃封装温度**。以前刘海用 Sens 的 MSR 值、任务栏用 HWiNFO 封装值，同一台机器两个数；改成封装优先、Sens 兜底，并在刘海形态补一次每秒 `HwPoll`。
  5. **第二实例改闪任务栏条**。任务栏形态下按第二下，闪的是用户实际在看的那个条，不再把刘海条拽出来。
- **新踩的坑**：
  1. 用 `FindWindow("NotchMon")` 探窗口，返回 0，误判成“窗口没创建”。`NotchMon` 是标题，类名是 `NotchMonBar`（第 5 节已记）。
  2. 合成全屏第一版用 `Form.WindowState=Maximized`，`IsZoomed` 为真，被判成“普通最大化窗口”，全屏分支根本不触发；改成 `FormBorderStyle=None` + 手动 `Bounds=屏幕`，才走到真判据。
  3. `Stop-Process` 后立刻 `Copy-Item` 覆盖 exe，报 `being used by another process`，看着像权限；实际是进程退出后镜像卸载有 3–5 s。先确认 `Get-Process` 为空再拷。
  4. 非提权会话里 `Stop-Process` 对提权进程可能“报成功但进程还在”；以 `Get-Process` 结果为准，不以命令返回码为准。
- **验证**：类名探针 + 合成全屏两轮。修复前（5.7.7，任务栏形态）`before VISIBLE / during VISIBLE / after VISIBLE`；修复后 `before hidden / during hidden / after hidden`（两轮一致）；刘海形态 `before VISIBLE / during hidden / after VISIBLE`（自动隐藏仍有效）；任务栏形态启动只有一行 `note: hide mode=1 want=1 auto=0`，之后无 `auto show`；截屏只剩任务栏一条 `CPU 100% · 内存 85% · 47℃ · 可用 2.3G`；`nm status --json` → `version=5.7.8 / source=snapshot / ui_running=true / show=taskbar`；开销 `WS 17.3 MB / 私有 10.0 MB / 6 线程 / 0.01%`。
- **回滚**：`git revert` 本提交；`restore.ps1 -To old` 回到 2026-12-10 四行竖排版，`-To new` 回本套。
- **本版产物指纹**：`NotchMon.exe` 177,152 B `72CBCF3E…F1722C5F`；`nm.exe` 26,112 B `356EBE26…2FE14D65`；`NotchMonGuard.exe` / `NotchMonSens.exe` / `Optimize.ps1` / `IdleScan.ps1` / `hwsm-selftest.exe` 与 v5.7.6 同指纹；`dist\NotchMon-5.7.8-setup.exe` 484,864 B `4600129C…E0C82774`；`dist\NotchMon-5.7.8-portable.zip` 194,792 B `2780787B…3AE2392518`。
- **HWiNFO 现状**：本机 HWiNFO64 未运行，`Global\HWiNFO_SENS_SM2` 与 `Local\` 都打不开，`temp_source` 仍是 `sens`；勾选 Shared Memory 后**必须让 HWiNFO 保持运行**，免费版 12 小时会自动关。
### 2026-12-12 · v5.7.9 · 任务栏条不再自隐 + 自愈 + 精简第一刀

- **目标**：修“任务栏条整条消失”；回答“软件能否自己拉起 HWiNFO”；在不改功能的前提下清掉确认无用的代码。
- **决定与取舍**：
  1. **任务栏条不再判“前台全屏”**。真全屏时 Windows 自己收任务栏，这层判断只会误判并把条 `SW_HIDE`，属于多余状态；整段 `FullscreenOn()` 删除。
  2. **空间不够不再隐藏**。`TbLayout` 原来 `return false` → 上层隐藏整条；改成贴住任务栏左缘，宁可挤一点也不消失。
  3. **加自愈但不加线程**：在已有的每秒一拍里查一次 `IsWindowVisible`，不在就重显并写日志；每 10 秒重申置顶。
  4. **HWiNFO 唤醒做成 opt-in**。`[hw] wake=1` 才拉，每次开机最多一次，拉起失败/找不 exe 都只写日志。实测拉起来了却没共享内存（它停在主窗口），所以**不把这个开关默认打开**，缺数照旧回落 Sens。
  5. **精简只动确认死掉的代码**：`FullscreenOn()`、4 个从未使用的排版变量、`CardPoll` 里只算不用的时间差、托盘悬停刷日志。画法层的重复（`DrawFrame`/`TbPaint`/`PanPaint`/`CardPaint`/`PolPaint` 五个自绘函数各自一套圆角+文字样板）先不动——那需要像素级回归工具，属于下一刀。
- **新踩的坑**：
  1. 拉 HWiNFO 起来 ≠ 有共享内存：映射只在它的 Sensors 窗口里创建，INI 里 `SensorsOnly=1/OpenSensors=1` 也没让它自动进 Sensors。差一点把“进程在”当成“接上了”。
  2. 非提权会话对提权窗口发 `ShowWindow(SW_HIDE)` 不可靠（返回 False、状态读回也不稳），验证自愈不能靠跨进程调用，最后改用合成全屏 + 读 `IsWindowVisible`。
  3. 之前写的 `CPU 0.01%` 是短窗口测出来的：24 秒采样实际 `0.39%`，大头是每 10 秒扫 110+ 进程的空闲采样（单次约 30 ms）。
- **验证**：合成无边框全屏进出 → `NotchMonTaskBar` 全程 `VISIBLE`（旧版会 hidden）；`nm status` 正常；`nm status --json` `version=5.7.9`；24 秒采样 `WS 17.4 MB / 私有 9.8 MB / 5 线程 / 0.39% 单核`；`restore.ps1 -Check` `[new]` 六项全绿。
- **回滚**：`git revert` 本提交；`restore.ps1 -To new/-To old` 同前。
- **本版指纹**：`NotchMon.exe` 178,176 B `46C692D5…D4D4AACAD1`；`nm.exe` 26,112 B `7138AA7F…24CF51E1`；`dist\NotchMon-5.7.9-setup.exe` 488,448 B `7CCD3B83…5C4EDCC0`；`dist\NotchMon-5.7.9-portable.zip` 196,462 B `3F033B4D…40E42E9`。
- **代码体量（精简基线）**：`NotchMon.cpp` 4,957 行 / 约 249 个函数 / exe 178 KB。五个可选子系统（管理页、结果卡、放行策略、账本守护、空闲采样）约 1,560 行（≈32%）；要“砍一半”必然砍掉其中两三个功能。下一刀优先：五个自绘函数抽公共图元（预计 −150~200 行）+ 空闲采样 10 s→30 s（CPU 约 0.39% → 0.2%）。
### 2026-12-12 · v5.8.0 · 稳定性加固 + 三窗画布收口 + 熵增门禁

- **目标**：不加功能，只降熵。把稳定性从"散落的补丁"变成结构，把三块画布抄了三遍的实现收成一份，把预算与落点写成文档，让下一个 AI 改得更快。
- **决定**：单文件不拆模块（`ARCHITECTURE.md` ADR-1）；传感器层不建 `nm_sensor.cpp`，只保留 `TempDisplay()` 一个口径入口；三窗共用 `GfxFrame`（ADR-2）；新增 `ARCHITECTURE.md` 作为熵增门禁，此后每次加能力先查"唯一落点表"。
- **文件**：`src\NotchMon.cpp`（5,463 → 5,377 行）、`src\nm_status.h`（`NM_STATUS_VER 1→2`、`gdiObj/userObj`、账本哨兵值显示修正）、`ARCHITECTURE.md`（新）、`AGENTS.md`、`README.md`、`installer\Installer.cpp`、`tools\build-release.ps1`。
- **做了什么**
  1. 删重复 `#define` 块（`ID_M_TB_*` 定义两遍）。
  2. 温度口径收成 `TempDisplay()`（HWiNFO 优先 → Sens → 0），三处调用点改调它。
  3. 字体收成 `MkFont()`，8 套字体各一行，句柄自删、尺寸钳位。
  4. 三窗画布收进 `GfxFrame`：`FrameBegin` 建/复用 DIB + 铺渐变，`FrameFinish` 做圆角/细边/阴影/预乘，`FrameBlit` 推屏。原数学逐字保留（`M=PX(12)`、`rad=PX(18)`、边色 64/70/84、taper 4px、`pow(k,2.2)`）。
  5. `CrashFilter` 装到 `wWinMain`：未处理异常只在 `ui.log` 留一行，不弹窗、不尝试恢复。
  6. 刘海条自愈：每秒 `IsWindowVisible`，被外部藏掉就 `SW_SHOWNOACTIVATE` 并写 `note: bar was hidden, re-show`（与任务栏条同一套路）。
  7. 守护配置全部钳位：`avail_mb 200–8000`、`pages_in 100–100000`、`standby_mb 50–8000`、`cooldown_s 60–3600`，手改 ini 写错不会把守护变成"每 4 秒清一次"。
  8. 快照加句柄趋势；账本时间戳 `0xFFFFFFFF` 不再打成 `4294967295 毫秒前`，文本显示"首拍"，JSON 用 `-1`。
- **新踩的坑**：见第 5 节三条（提权窗口收不到低完整性 `WM_COMMAND`、`FindWindow` 返回 0、多段 splice 锚点重复导致 `NotchMon.cpp` 翻倍到 10,205 行），以及备份与脚本同命令执行导致备份同样被写坏。
- **验证**：编译三条通过；新 exe 173,056 B 部署启动（`start: v4 dpi=144 posX=770 size=700x48`、`taskbar: down at 360,27`）；管理页 584×488、放行名单 544×298 截图与收口前一致；`nm status` 出 `NotchMon 5.8.0`、账本行 `… 3750 毫秒前`、`界面句柄 GDI 21 · USER 9`，`--json` 有 `handles`；`ui.log` 无 `CRASH`；60 秒稳态 `CPU 0.13% 单核 / WS 16.8 MB / 私有 9.1 MB / 4 线程`（含启动的 209 秒均摊 0.87%）。
- **回滚**：`git checkout -- src\NotchMon.cpp src\nm_status.h` 回到 `40cbb78`；只回滚第二阶段的画布可用 `diag\NotchMon.preFrame.cpp`；`diag\NotchMon.pre580.cpp` 已污染不可用。

### 2026-12-12 · v5.8.1-dev · 口径合并：params.json 为唯一权威，ini 降级为渲染产物

- **目标**：消灭"同一个阈值两套数"（`NotchMon.ini [guard]` 800/2000/250/240 与 `data\params.json` 647/2000/1293/240 并存），这也是《内存优化分析》6.2 点名要合的一处。
- **文件**：`src\NotchMon.cpp`（`EnsureDefaultIni` 只写 `[ui]`；新增 `ParamInt` / `IniRender`；`LoadGuardCfg` 改为 params 优先并回写 ini）、`tools\nm_probe.ps1`（`mem` 增 `standby_purge_mb` 与对应 `why`）、`NotchMon.ini`（渲染结果 647/2000/1293/240 + 注释改写）、`.gitignore`（`data/` 属按机器生成的产物）、`ARCHITECTURE.md`（落点表与体量基线）。
- **口径**：`params.json` 是唯一权威；`ini` 是它的渲染产物，启动时若与 params 不一致就 `WritePrivateProfileStringW` 刷成同一组数，一致则不动（不刷盘）。params 缺失时回退读 ini，`guard.log` 写 `配置 | ini | …` 以标明来源。
- **新踩的坑**（详见第 5 节）：`strtod` 会把 exe 撑大 15 KB；`WritePrivateProfileStringW` 只能改键值、改不了注释。
- **验证**：本机四组——① params 存在 → `配置 | params.json | 可用<647M … 待机>1293M`，ini 同步 647/1293；② 临时改名 params → `配置 | ini | …`（值仍 647/1293，来自上次渲染）；③ 恢复 params → 回到 `params.json`；④ 进程 `Responding=True`、`ui.log` 无 `CRASH`/`ui stall`。行数 5,481 → **5,500**（预算内）；exe 174,592 → 175,616 B（+1 KB）。
- **回滚**：`git revert` 本提交；ini 旧文本在 `diag\ini_before.bak`，旧 exe 在 `diag\NotchMon_580_prev.exe`。

### 2026-12-12 · v5.8.1-dev · 回放器落实互斥规则 + 补边界样本

- **目标**：把《内存优化分析》24.3 的"回弹 / 真救互斥"从文档写进代码，并补上测不出歧义的那类样本。
- **文件**：`tools\nm_replay.ps1`（先判是否越过阈值，越过的只算真救；未越过的才判回弹带）、`tools\fixtures\sample_pressure.csv`（+7 行：600 → 640 → 660，commit 96% 走危险区）、`docs\内存优化分析.md`（24.3 / C.3 / §30 / D 表）。
- **为什么改**：旧实现是 `if 回弹 elseif 真救`，而"动作前 600、动作后 660"同时满足两边（660 正好 +10%，又已 ≥647），会重复归类，回弹率虚高。改后同一份样本从"回弹 2 / 真救 1"变成"回弹 1 / 真救 2"。
- **验证**：`tools\nm_replay.ps1 -Csv tools\fixtures\sample_pressure.csv -WindowSec 30` → `内存环 触发 3 / 回弹 1 (0.333) / 真救 2 (0.667)`、`CPU 环 触发 4 / 改善 0 / 撤销 0`；87 条样本、时间跨 14 分 20 秒。
- **回滚**：`git revert` 本提交（两份脚本都是纯读取，回滚不影响运行中的程序）。

### 2026-12-12 · v5.8.2-dev · agent 模式三项落地（自身让路 / 并发提示 / 排除清单）

- **目标**：把《内存优化分析》31.6 砍掉"抑制其他软件"之后剩下的零风险项落成代码。前台保护经查早已在 `IdleScan.ps1` 里（按快照头 `fg=` 跳过前台 pid），只补文档、不重复实现。
- **文件**：`src\NotchMon.cpp`（`IdleEnt` 加 `lastCpu`；`TrayHintOnce` 拆出唯一入口 `TrayHintText`；`PdhInit` 加 `\System\Processor Queue Length`；新增 `AgentQueue/AgentStreams/AgentTick`；`WM_TIMER` w==4 采样包在最低优先级里）、`tools\nm_exclude.ps1`（新）、`ARCHITECTURE.md`（落点表 + ADR-6 + 预算 5,500→5,550）、`docs\Agent模式-讨论稿.md`（8.9）、`docs\内存优化分析.md`（31.7）。
- **一条写了又撤的改动**：原本"忙时采样从 10 秒改 30 秒"。实测后回退——收益只有 30 ms/10 s，而 `idle_hist` 的 `interval=10`、`ticksSeen × 10 秒`、"覆盖 2 分钟"全按 10 秒写死；本机常态队列 9–40、在算 15–17 条，等于长期跑在 30 秒档。最终只降优先级、不改档位。
- **新踩的坑**：
  1. 判"忙"不能只看队列。本机（4C8T，Defender 常驻 200–315%）队列常态就是 9–40，单靠 `队列 > 核数` 会把清闲也判成忙；必须叠加"在算 ≥2"。
  2. 队列计数器必须用 `PdhAddEnglishCounterW` 加英文名 `\System\Processor Queue Length`；中文系统上 `Get-Counter` 按英文名取不到（计数器名被本地化）。对表用 WMI 的 `Win32_PerfFormattedData_PerfOS_System.ProcessorQueueLength`（MOF 名不本地化）。
  3. 排查"采样没写文件"时先看 `ui.log` 的 `idle sample: N pids written`。`idle_hist.txt` 落在 **exe 同级的根目录**（`P_IDLE_HIST` 由 `PathUnder` 拼），`diag\idle_hist.txt` 是旧路径遗留；拿它看 mtime 会误判成"采样停了"。
  4. 测试副本不要放 `diag\`：root 跟着 exe 路径走，日志与状态会写到 `diag\diag\`，而且单实例互斥会让第二份直接 `second instance blocked, exiting`。要测就用根目录的 `NotchMon.exe` 本身。
- **验证**：`g++ -Wall` 编译 exit 0、新增区段零告警；`guard.log` 首拍 `agent | 首拍：队列=37 核=8 在算=15 → 并发（只提示，不加工）`；`idle_hist.txt` mtime 仍每 10 秒刷新（档位没被改动）；`tools\nm_exclude.ps1` 列出 7 条并打印现成 `Add-MpPreference` 命令；进程 `Responding=True`、WS ≈21 MB、`ui.log` 无 `CRASH`/`ui stall`。行数 5,500 → **5,589**；exe 175,616 → **177,152 B**。
- **回滚**：`git revert` 本提交；`tools\nm_exclude.ps1` 是纯新增，删掉即可。

### 2026-12-12 · v5.8.2-dev · 两态面板接入（ADR-7，P0 + P1a）

- **目标**：把验收过的 UI 原型接进主程序，先保证"数字是真的、口径不撒谎"，动作与开关留给 P2；不替换根目录 `NotchMon.exe`，只在 `diag\` 里跑验证副本。
- **文件**：`src\nm_panel.cpp`（新，由 `ui\ui_proto.cpp` 接入：`BuildLive()` 装真值、`BuildRules()` 取真阈值、末尾 `NmPanelOpen/Close/IsOpen/Refresh` 四个导出；`#ifdef NM_PANEL_TOOL` 才保留 `wWinMain`）、`src\nm_panel.h`（新，`NmPanelInput` + `NmPanelPullFn`）、`src\NotchMon.cpp`（`Panel2Pull()`、`PanOpen()` 改为转发、`PdhInit` 加 `\Processor(_Total)\% DPC Time`、`g_cfgFromParams`）、`ARCHITECTURE.md`（ADR-7 + 单列预算）、`ENGINEERING.md`（§3 构建命令）。
- **接缝**：面板不认识任何业务全局，唯一入口是 `NmPanelOpen(pull)`；主 `.cpp` 只实现 `Panel2Pull()`（搬运 + 单位换算，判据仍在 `GuardStep`/`AgentQueue`）。旧 `PanPaintReal/PanPaint/PanProc` 暂留但已无调用点，P2 连同 `g_pan*` 一起删（约 300 行）。
- **还没有的（不许假装有）**：7 个规则开关在 `switchesLive=0` 时写"未接线"、点击直接 return；"上次 / 结果"列写"— / 未记账"；"一键优化"只闪一下（真实入口 P2 接 `Optimize.ps1`）；简版页脚与"撤销可逆动作"同样标"台账未接"。
- **新踩的坑**：
  1. `--panel` 调试口不跑主初始化，第一拍 `PdhInit` 会把中文计数器枚举一遍，实测阻塞约 2.5 s（`ui.log` 里那串 `ui stall` 就是它）。面板因此自己有"账本超过 4 秒没更新就补一拍"，正常路径由主定时器供数，不会重复。
  2. 跨进程截图的 PowerShell 默认 DPI 不感知，`GetWindowRect` 拿到的是 1.5 倍虚拟坐标（840×630 读成 560×420），`PrintWindow` 也会糊。截图脚本必须先 `SetProcessDpiAwarenessContext(-4)`。
  3. 主进程已是 PerMonitorV2，桌面 `GetDeviceCaps` 仍可能报 96；窗口真实 DPI 只有 `GetDpiForWindow` 知道。缩放比与窗口尺寸必须同源，否则右侧裁字。
  4. `swprintf` 在 MinGW 下把 `%s` 当窄串：宽字符一律用 `%ls`，否则版本串会印成"5"。
  5. 验证副本仍别放 `diag\`：`PathUnder` 以 exe 所在目录为 root，会读不到 `data\params.json`、退回 `NotchMon.ini`（面板会如实显示"ini 回落"）。
- **验证**：`g++` 联编 exit 0；`diag\NotchMon_p2.exe --panel2` 起窗 840×630 @144DPI，截图数字与 `nm status` 同源（可用 511 MB / 待机 431 MB / GDI 23），页脚写"未记账"；进程 `Responding=True`。行数：主 `.cpp` 5,589 → **5,701**（面板回调 + DPC 计数器，含旧面板残块），`nm_panel.cpp` 2,533 / `nm_panel.h` 71。**主 .cpp 暂超 5,550 预算 151 行**，P2 删掉旧 584×488 面板（约 300 行）后回落；`nm_panel.cpp` 单列上限从 2,400 调到 2,600（接入层 305 行）。
- **回滚**：`git revert` 本提交（新增两个文件一并回退）；运行态无副作用（未改 `NotchMon.ini`、未写排除、未替换根目录 exe、旧管理页仍是默认入口，新版只在 `--panel2` 开）。

### 2026-12-12 · v5.8.2-dev · 两态面板接入（ADR-7，P1b：账本 / 进程表 / 趋势换真值）

- **目标**：专业面板里"看着像真数、其实是原型示例"的三块换掉——账本三行、进程判定 5 行、近 6 小时趋势；没有数据源的一律改成空态，不摆假动作。
- **文件**：`src\nm_panel.h`（`NmPanelInput` 加账本三项、进程 5 行（名/CPUΔ/WS/tag）、趋势 24 槽、`wSetCount`）、`src\nm_panel.cpp`（`Scen` 加对应字段；`BuildLive()` 装填；`DrawLedger`/`DrawProc`/`DrawTrend` 分 live / 工具两支；`Gb()` 百分位小数字符串）、`src\NotchMon.cpp`（`Panel2Pull()` 从 `g_led` 取池内存、从 `g_idle` 取前 5、24 槽环形每 10 s 落一档；`--panel2` 下 `g_idle` 空时按同一 10 s 节拍补拍 `IdleSample()`）。
- **口径**：进程 tag 只给有证据的两档——`在算·W`（CPUΔ ≥ 1% 单核且 WS ≥ 80 MB）、`可降速`（其余）；类型列写"—"；`un-touchable` / `有声会话` 等有权限或音频会话证据再上。私有合计、本轮清单写"—（待 P3 落账）"。
- **趋势说实话**：主程序没有 6 小时序列，只有 24 槽内存环（4 分钟），卡片标题就写"近 N 分钟 · 每 10 s 一档 · 内存内"；不足两档写"还没攒够两档"。量程按实际最大值 ×1.15 自适应，右上写"X GB 满格"。
- **顺带修掉的缺陷**：工具版 `g_swLive` 默认 `false` 让 `--selftest` 的「开关独立」「命中区回查」一直 FAIL；改成工具版默认 `true`、接入版每拍由 `in.switchesLive` 覆盖（P2 前恒 0 → 仍画"未接线"）。自检恢复"全部通过"。
- **新踩的坑**：
  1. `nm_panel.cpp` 里 `Fix(...) + L" GB"` 不能直接喂 `const wchar_t*` 形参，得先落成 `std::wstring` 再 `.c_str()`；第一次编出来的"exit=0"是管道把错误截掉了，**编译一定看 `$LASTEXITCODE` 与 exe 的 `LastWriteTime`**，别只看输出前几行。
  2. `--panel2` 不跑主定时器，`g_idle` 是空的：面板必须自己补 `IdleSample()`，否则进程表永远是空态。补拍占 UI 线程，点击注入要等一拍。
  3. 点击注入要按**设计坐标**算：`ClientToScreen` + 真实 `mouse_event`，并留 900 ms 等重绘；"返回简版"按钮实测命中心约 (1320,36)，(1330,30) 会打空。
- **验证**（144 DPI，真机）：`g++` 联编 `$LASTEXITCODE=0`、exe 时间戳更新；`--panel2` → 840×630，点"专业面板"一次到位 2100×1290，账本 `1.59/0.95 GB`、`1.06/1.20 GB` 与状态带同源；进程表 `WorkBuddy-app.exe 5.25 s 785 MB 在算·W`、`MsMpEng.exe 15.87 s 591 MB`、`audiodg.exe 0.00 s 可降速`，W 集合 36 个；趋势"近 2 分钟"曲线是真档；"返回简版"回到 840×630、简版判"开始紧"。工具版 `--selftest` → 全部通过。行数：主 `.cpp` 5,701 → 5,757，`nm_panel.cpp` 2,533 → 2,632（单列上限同步到 2,650）。
- **回滚**：`git revert` 本提交；驱动侧无副作用（未改 ini、未写排除、未替换根目录 exe）。

### 2026-12-13 · v5.8.2-dev · 两态面板接入（ADR-7，P2：7 行规则开关改成真 gate）

- **目标**：规则表那 7 个圆点从"摆样子"变成"点了真停动作"。点一下写 `NotchMon.ini` 的 `[rules]`，同一个进程里立刻读到，守卫按开关跳分支；跳过的分支在 `guard.log` 留痕。
- **文件**：`src\NotchMon.cpp`（`g_ruleOn[7]`、`RULE_KEY[7]`、`RULE_CN[7]`、`RulesLoad()`、`RuleSkipLog()`、`PanelSetRule()`、`GuardStep()` 五处 gate、`AgentTick()` 顶部 gate、`LoadGuardCfg()` 读 `cooldown_danger_s`、`Panel2Pull()` 装 `swOn[7]`/`onSwitch`）、`src\nm_panel.h`（`NmPanelInput` 加 `swOn[7]` 与 `onSwitch`）、`src\nm_panel.cpp`（`g_swOk[7]` 逐行接线标记、`BuildLive()` 按 `swOn` 装 `g_sw[]`、`DrawRules` 开关列按 `g_swLive && g_swOk[i]` 才画、`ClickItem` 开关分支走 `onSwitch` 并按其返回值落 `g_sw[i]`）。
- **开关口径**：7 行的 key 依次 `r_avail / r_hardfault / r_standby / r_idle / r_queue / r_danger / r_agent`，默认全开；第 4 行（闲置判据）的动作在 `Optimize.ps1` 的分级收页里，本进程无处 gate，`PanelSetRule(3, …)` 直接返回 0，界面这一行照旧写"未接线"、无命中区。总闸是 `r_avail`：关掉它整轮守卫直接 return。`r_danger` 只影响冷却（可用×2 低于阈值时用 `cooldown_danger_s`，否则用常规冷却），不单独拦动作。
- **留痕**：同一条规则一分钟最多写一条，形如 `规则 | 硬缺页 → 关（面板点击，已写 NotchMon.ini）`；守卫真的跳过一个分支时写 `规则 | X 关闭，跳过…`。
- **验证**（144 DPI，真机，`diag\NotchMon_p2.exe`）：
  1. 起 `--panel2` → 840×630，点"专业面板" → 2100×1290；7 行里 1/2/3/5/6/7 画成真开关（青点朝右），第 4 行写"未接线"。
  2. 点第 2 行（硬缺页）：`diag\NotchMon.ini` 多出 `[rules]` 段、`r_hardfault=0`；`diag\diag\guard.log` 落 `00:38:14 规则 | 硬缺页 → 关（面板点击，已写 NotchMon.ini）`。再点一次：`r_hardfault=1`，日志落 `00:38:35 … → 开`。
  3. 点第 4 行（未接线）：ini 与日志都不动（无命中区）。
  4. 点第 5 行（并发护栏）：只多出 `r_queue=0`，`r_hardfault` 不动；日志落 `00:40:26 规则 | 并发护栏 → 关`。再点恢复 `r_queue=1`。
  5. 工具版 `--selftest` 仍"全部通过"（开关独立 / 命中区回查 PASS）。
- **新踩的坑**：
  1. **别拿截图肉眼看坐标**。开关列 `cx[6]` 只 36 宽（`colW[6]`），中心在设计 x≈874、首行 y≈254，行距 52；按截图目测的 1183 连着点了十几次全打空，`ini` 一直没有 `[rules]` 段，白查半小时。截图读回时若被缩放到 2048 宽，还要乘 2100/2048 才回到物理像素。
  2. `diag\` 里跑的副本，`PathUnder` 以 exe 目录为根：ini 落在 `diag\NotchMon.ini`、日志落在 `diag\diag\guard.log`，不是仓库根的那两份。查"点没点动"要先确认改的是哪一份。
  3. 工具版单编必须带 `-mwindows -municode`，只给 `-DNM_PANEL_TOOL` 会 `undefined reference to WinMain`。
- **告警口径**：主程序版加 `-Wall -Wextra` 是 39 条（`-Wmisleading-indentation`、`-Wcast-function-type`、`-Wmissing-field-initializers` 这类旧账，加 `nm_panel.cpp` 里 4 个只给工具版用的函数 / 3 个只给截图模式用的变量未用）。工具版干净。**"零告警"只对工具版成立**，别拿它当主程序的验收口径。
- **行数**：`nm_panel.cpp` 2,632 → 2,645（单列上限 2,650，只剩 5 行）；主 `.cpp` 5,757 → 5,837（预算 5,550，超 287 行，全部是旧面板 `PanPaintReal/PanPaint/PanProc` 约 300 行的存量，P2 未删）。
- **回滚**：`git revert` 本提交；ini 里若已生成 `[rules]` 段，删掉该段即回到默认全开。

### 2026-12-13 · v5.8.2-dev · 两态面板接入（ADR-7，P2b：一键优化接真入口，进度来自脚本）

- **目标**：面板右上那颗「一键优化」不再只闪一下——按下去真投递提权任务（`NotchMonOptimize`），进度条只认脚本自己写的 `optimize_progress.txt`（`prog|阶段|总秒|起于 unix 秒`），不拿定时器凑数；脚本一收尾就回到常态。
- **文件**：`src\NotchMon.cpp`（`PanelOptRun()`：先 `schtasks /run /tn NotchMonOptimize`，任务没装或 rc≠0 才直跑 `Optimize.ps1 -Safe -NoElevate`，与旧面板同一条路；`OptBusyByProgress()` 挡重复点；`Panel2Pull()` 里 `actionLive=1`、`onOpt=PanelOptRun`，进度按 `CardProgress()` + `progPct=已用/总秒` 装填）、`src\nm_panel.h`（`actionLive` + `onOpt`）、`src\nm_panel.cpp`（`ClickItem` 走 `onOpt`；`ActDisabled` 的禁用文案改用 `s.progText`，不再写死「剩 4 s」；简版按钮副行按 `actionLive` 换文案；页脚 live 时写真实阶段与「参数在生效」，不再印假时间戳）。
- **脚本侧一个真缺陷**：`Optimize.ps1` 兜底 `WScript.Shell.Popup($msg, 0, ...)` 是「永不关」的模态框。计划任务里没有界面时它会一直挂着，任务状态卡在 Running，之后每次 `/run` 都被系统忽略——表现就是「点了没反应」。改成 **8 秒自动关**（结论仍看得清，通道不再堵）。新面板还不写 `optimize_result.ack`、也还没有结果卡（P3 才做），所以这条兜底路径现在每次都会走。
- **验证**（144 DPI，真机，根目录跑 `NotchMon_p2b.exe --panel2`）：点「一键优化」→ `diag\guard.log` 落 `动作 | 一键优化（面板点击，已投递计划任务 NotchMonOptimize）`；面板变「优化中」，按钮副行与页脚都写 `准备中 · 剩 11x s`（数字随脚本阶段走：准备中 → 静观中 → 收工作集 → 复核中）；脚本 `===== 结束 =====` 后进度文件被删，面板回到 `一键优化 · 1.3 s`，页脚回 `配置 | 参数在生效…`。待机从 `2.4 GB` 掉到 `325 MB`——提权清待机是真跑了的旁证。任务在结束约 11 秒后回 `Ready`（8 秒框 + 收尾）。
- **坑**：① 任务已被上一轮弹框卡成 Running 时，`schtasks /run` 返回 0 却什么也不做，日志只有一行投递成功；先 `schtasks /end` 再点。② `optimize_progress.txt` 只在换阶段时写，静观一次能停 90 秒，所以判「在跑」不能看「文件多久没更新」，要看「文件在、年龄 < 总预算 + 60 s」；脚本收尾会删文件，这才是结束信号。③ 验证副本若放在 `diag\` 并改名（如 `NotchMon_p2b.exe`），脚本的 `Get-Process -Name NotchMon` 认不到界面，必然走兜底弹框；要有意义地验这条链，副本必须放仓库根且叫 `NotchMon*.exe`。
- **行数**：`nm_panel.cpp` 2,645 → 2,649（上限 2,650，压行后只剩 1 行）；主 `.cpp` 5,837 → 5,927（预算 5,550，超 377，仍是旧面板存量，删旧面板时一并回落）。
- **回滚**：`git revert` 本提交；`Optimize.ps1` 的弹框秒数改回 0 即恢复旧行为（不建议）；`src\backup\new\Optimize.ps1` 与 `restore.ps1` 指纹同步在同一提交里。

### 2026-12-24 · v5.10.28-dev（不发）· 换方向：`whoeats` 扩成四维卡顿归因 + 待机标签更正

- **目标**：2026-12-24 调研报告判定「清待机自动优化线」三层错（问题定义 / 机制 / 判据），砍掉 cmd4/cmd5/自动触发/守护 purge，5.10.28 不发不开闸；首选 A（卡顿归因只读面板）落第一版——`nm.exe whoeats` 从"内存 + CPU 两榜"扩成**四维归因**（内存：工作集/提交；CPU；进程 IO 增量；磁盘/硬缺页），顶部一句话回答「现在谁在吃、该关谁」；顺手更正「低优先级待机」标签。不改任何清理行为，`NM_MEMORY_ACTIONS_ENABLED` 保持 0，`NM_VER_STR` 仍为 `5.10.27`（不升正式版）。
- **文件**：`src\nm.cpp`（whoeats 整块重写为 v3 + `WeAdvise` 名单扩充）、`tools\whoeats-capture.ps1`（新，UTF-8 BOM）、`tools\whoeats-capture.bat`（新）、`docs\install.md`（4.4 + 命令表 110 行）、`docs\内存优化分析.md`（新增 §32、重写 C.5、A.1/A.2/A.3、§30、附录 D 3.4）、`ENGINEERING.md`（本节）。
- **决定与取舍**：
  1. **去 PDH，全走 `NtQuerySystemInformation`**。首版用 PDH 加磁盘计数，实跑 11.9 s、CPU 93.8 ms，定位到 `PdhAddEnglishCounterW` 解析英文计数器名一次约 6.7 s；改成类 5 `SystemProcessInformation`（x64 固定偏移，与 `NotchMon.cpp` 的 `IdleSnapOnce` 同源：16 HardFaultCount、40/48 User/KernelTime、56/64 ImageName、80 pid、144 WorkingSetSize、200 PrivatePageCount、232/240 Read/WriteTransferCount）+ 类 2 `SystemPerformanceInformation`（8/16 系统 IO、44/48/52 可用/提交/提交上限页、80 PageReadCount）+ 类 80 `SystemMemoryListInformation`（[0] 零页、[1] 空闲、[5..12] PageCountByPriority[0..7]）+ `GlobalMemoryStatusEx`。去掉 `GetPerformanceInfo`（忙时 ~46 ms），提交量由 SystemPerformanceInformation 换算。
  2. **待机标签更正**：系统行「待机（Normal+Reserve，优先级 0–5）」= prio0–5 之和（本机 Win10 19045 实测 Reserve = prio0–4、Normal = prio5、Core = prio6–7）；另单列「待机 prio0 直读」= `PageCountByPriority[0]`（cmd5 真正会清的那一档，通常 0–几 MB）。旧称「低优先级待机」名不副实，不再使用。
  3. **JSON `schema:3`**：新增 `standby_normal_reserve_mb`、`standby_prio0_mb`、`hard_faults_per_sec`、`sys_io_mbps`、行内 `hfps`；`verdict.code` 改为 `cpu_pressure` / `mem_pressure` / `disk_pressure` / `cpu_single_core` / `io_active` / `hf_active` / `hf_burst` / `no_pressure`（旧五值作废）。
  4. **只给建议，不执行**：`WeAdvise()` 按进程类别（系统/安全=别结束；编译/脚本=等它跑完或效率模式；浏览器=关标签；聊天/常驻=退出或效率模式）给一句话；未知进程提示可关掉/重启但先确认是否在前台。
  5. **配套采集脚本**：`whoeats-capture.ps1/.bat`，默认 `-SampleMs 4000 -Top 10`，调 `nm whoeats --json` 一次，落盘 `whoeats-captures\snap-*.json/.txt` + `index.tsv`；`-Latest` / `-List` / `-Show <文件>` 回看。`nm.exe` 自身零写，写盘只在脚本。
- **新踩的坑**：
  1. PDH 英文计数器名解析慢到 6.7 s（单次调用），把整次 whoeats 拖到 11.9 s；任何"自身 <1%"的只读诊断都不能在热路径用 PDH 英文名。
  2. `SystemPerformanceInformation` 缓冲只给 256 B 时部分字段读不到；要按结构体实际长度给。
  3. `SystemProcessInformation` 缓冲一次给 2 MB 偶发 `procs=0`（进程表在窗口内增长），改成最多 4 次 "+25% + 64KB" 重试。
  4. 12:18:05 一次采集遇到 `PageReadCount` 突发 19461/s 但系统 IO 仅 13.2 MB/s、进程级硬缺页仅 ~14/s，旧逻辑误报 `disk_pressure` 且无元凶；改为 `diskHigh = hfSys>=2000 && (sysIo<0 || sysIo>=20 || topHf>=50)`，新增 mild 档 `hf_burst`。
  5. 旧测试目录 `bin\whoeats-snaps` 里的快照用 PS `Remove-Item` / .NET `File.Delete` / Git Bash `rm -rf` 都报成功但文件仍在（文件系统/过滤层保护），无法清理；OutDir 改名 `whoeats-captures` 避开，旧目录残留三份测试快照。
  6. 自耗对采样窗口敏感：1 s 窗口 31.2 ms = 2.47% 单核（不达标），4 s 窗口才是 0.75–0.77%；验收必须写清窗口（`-SampleMs 4000`）。内存极紧（avail 349 MB）时 62–78 ms（1.5–1.9%），非稳定态。
- **验证**：`g++ -O2 -Wall -Wextra -finput-charset=UTF-8 -c src\nm.cpp` 仅余 `nm_status.h:78 nm_shm_create` 原有未用警告；`-O2 -s -static -municode -Wl,--no-insert-timestamp -finput-charset=UTF-8` 产出 97,792 B，SHA-256 `DD7B91EFCD43AF36D8E39D82136A2BB9941873AAA4F2EEBF7B89CE08FC721AD3`（2026-12-24 12:39 最终重建，`Get-FileHash` 现值）；4 s 窗口 3 连测 `cpu_ms=31.2, peakWS=7.6 MB, 单核%=0.75/0.76/0.77`；12:24:56 快照一句话「CPU 整机 89% 被多进程吃满（单核：Doubao.exe 117%、Doubao.exe 81%、rustc.exe 66%）→ 先处理 Doubao.exe…」，系统行 `可用 3039 MB · 待机（Normal+Reserve，优先级 0–5）310 MB · 待机 prio0 直读 0.0 MB · 空闲零页 2730 MB · 提交 25941/31683 MB (81%) · 硬缺页 4643/s · 系统 IO 17.4 MB/s`；`-Latest`、`-List` 均 exit=0。
- **回滚**：`git revert` 本提交（新增 `tools\whoeats-capture.*` 一并删除；`src\nm.cpp` 回到 whoeats 两榜旧实现；文档回 §C.5 旧口径）。生产 `D:\Wu\NotchMon` 全程未动，`NM_MEMORY_ACTIONS_ENABLED=0`、`NM_VER_STR L"5.10.27"` 未改。
- **归档**：`preserved\opt-gate2-20261222\report.md` §13、`archive-section.md`、`receipt.json` 的 `pivot_20261224`；调研底稿 `preserved\mem-research-20261224\report.md`。

### 2026-12-24 晚 · 归因卡片接到「优化」药丸（不清理，只读）

- **目标**：用户反馈「不要让我去找 bat，任务栏那个优化按钮怎么不用了」。把只读四维归因接到任务栏右端「优化」药丸单击，以及托盘「优化」/ `Win+Alt+O` / 面板「一键优化」（同一条 `DoOptimize()`）：点一下就在右下角弹现有自绘卡片——顶部大字「该关谁：<进程>」+ 一句话 + 四张榜（工作集 / CPU / IO / 硬缺页）前 2 名，2 秒采样、15 秒自收；`NM_MEMORY_ACTIONS_ENABLED` 保持 0，不走 purge。
- **文件**：`src\nm_diag.h`（新，只读采样与判据，同 `nm.cpp` whoeats v3 口径，精简为 Top 2）、`src\NotchMon.cpp`（`DoOptimize()` 暂停分支 → `DoDiagRun()`；新增 `CARD_MODE_DIAG`/`CardPaintDiag`/`DiagFastThread`/`DiagCardShow`/`WM_NM_DIAG`；托盘提示改为「点一下看谁在吃」）、`docs\install.md` §4.4、`ENGINEERING.md` 本节。
- **决定与取舍**：
  1. 不启 `nm.exe` 子进程、不弹控制台、不写快照文件：直接把采样放进主程序后台线程（2 s 窗口，Top 2），复用 `g_fastBusy` 与 `g_thFast` 串行护栏（关闭时已有 join）。
  2. 同一张自绘卡片新增 mode 3；保留旧结果 `g_diagHave/g_diagRes`（SRWLOCK 保护），再次点击先显示「上次 HH:MM:SS · 刷新中…」的旧结果，采样完成自动刷新（最多 2–3 秒）。
  3. 卡片不遵守 `CpuPressed()` 跳过首帧：卡顿当下 CPU 常 ≥85%，第一版实测被 `BlitSkip` 跳过导致只有空窗；归因卡只做一次内存 DIB 绘制，必须画出来。
  4. 卡片只显示、不清理；`nm.exe` 仍独立保留，`whoeats-capture.bat` 保留给代理自用，不再要求用户找文件。
- **新踩的坑**：`CardPaint` 原有的压力节流（`CpuPressed`/`BlitSkip`）会把归因卡首帧跳过（ui.log: `blit skipped under pressure`，无 `card paint diag`）；归因卡去掉该早退后实测 `card paint diag: 584x622 at 1638,714`。高负载时第一次弹卡 `slow msg 0x8007 3719 ms`，属界面线程被系统拖慢，结果仍正常出。
- **部署与验证**：`build/app/NotchMon.exe`（1,586,688 B，SHA-256 `A0698E60691956F7CC201661DF921B242313377974A151191FD09304A9A56664`）与 `build/app/nm.exe`（97,792 B）；备份生产 `D:\Wu\NotchMon` 至 `diag\rollback-20261224-1343\`（旧 `NotchMon.exe` `1B25A681…C003F4`、`nm.exe` `98F8F1CD…A3F9B6`）。替换 `NotchMon.exe`/`nm.exe` 后重启（新 pid 27800），`NotchMonSens`（pid 8604）未动。经 `diag\opt_request.flag`（与药丸/托盘/热键/面板同一条 `DoOptimize()`）实测两次：ui.log 依次出现 `opt request: consumed` → `diag card: running (have=0/1)` → `diag lane: ok=1 verdict=cpu_pressure culprit=Doubao.exe/msedge.exe sample_ms=2031/2313` → `card paint diag: 584x622` → `diag card: shown`。
- **回滚**：停 `NotchMon.exe`，从 `D:\Wu\NotchMon\diag\rollback-20261224-1343\` 拷回 `NotchMon.exe`、`nm.exe`，重启 `NotchMon.exe`；工作树 `git revert` 本提交。

### 2026-12-25 凌晨 · v5.10.28 定版（内部包）+ Option C 只读压力雷达 + Option B 受控基准

- **目标**：把「换方向」正式定版为 5.10.28：清待机自动优化线停用（`NM_MEMORY_ACTIONS_ENABLED` 仍为 0）、优化按钮/托盘/热键/面板走只读四维归因卡片、满载时条带保底绘制；补上 Option C 只读压力雷达；Option B 只做受控微基准不默认开启。
- **文件**：
  - `src/nm_status.h`：`NM_VER_STR` → `5.10.28`。
  - `src/nm_diag.h`：恢复进仓库（0fbfdf3 曾误删）；`GrabRaw` + `SRWLOCK g_grabLock` 保护共享快照缓冲；新增 `QuickTopWs()`（单次快照取最大工作集，仅点亮/每 60 秒调用）。
  - `src/NotchMon.cpp`：Option C 雷达（`RadarTick()` 在外壳 1 Hz `TbTick` 里；`g_radarTicks/g_radarCold/g_radarActive/g_radarWho/g_radarAdvice` 与 `g_radarLock`；`TbText` 点亮时显示「内存真紧张 · 谁在吃：X」；`TbMeasure` 加雷达文案宽度；`TbRenderBar` 加 `DT_END_ELLIPSIS`；`CardPaintDiag` 点亮时加顶部横幅与关闭建议）。规则：`commit ≥ 90%` 或 `available < 10%` 连续 3 拍点亮；点亮后连续 3 拍不 hot 熄灭（避免抖动）；不清内存、不弹窗、不写注册表。
  - `tools/build-release.ps1`：修 `-NoManifest` 未传时 `Get-Item -LiteralPath` 收到空串导致脚本尾报错退出 1 的 bug。
  - `tools/radar-selftest.cpp`（纯逻辑自测）、`tools/yield-bench.cpp`（Option B ABBA 基准）、`docs/CHANGELOG-5.10.28.md`、`docs/install.md`（清理线停用/按钮入口/雷达说明）、`docs/内存优化分析.md`（顶部 3.4 换方向说明）。
- **构建指纹（`E:\app\MinGW\bin\g++.exe`，16.2.0）**：
  - `NotchMon.exe`：`-O2 -s -static -mwindows -municode`，1,589,248 B，SHA-256 `5ad68968c5009a52710f3548384f49ec64ae9fe5dd7ce3c6f27724d7b61f8a24`（必须带 `-static`，否则会导入 `libgcc_s_seh-1.dll`/`libstdc++-6.dll`，部署目录没有这两个 DLL）。
  - `nm.exe`：`-O2 -s -static -municode -Wl,--no-insert-timestamp`，97,792 B，SHA-256 `0c05ed34a76ccff9a693a5d5fef3a502b1a3b7e0d046269530e700945cb9f64c`（与 build-release 重编一致）。
  - 内部包（`dist\`）：`NotchMon-5.10.28-portable.zip` 787,160 B SHA-256 `484b420156898915416509df42945f7b3ab3227df7532fca56fc0a09683c429c`；`NotchMon-5.10.28-setup.exe` 2,101,248 B SHA-256 `845417fe5d0cd9bbb4df35c32e02fa0965e74bbf47d221defbe65ab9c91e1860`；`release-manifest-sha256.txt` 已写。未打对外 release tag。
- **部署（2026-12-25 00:44–00:53）**：备份生产顶层文件到 `D:\Wu\NotchMon\diag\rollback-20261225-0044\`（旧 `NotchMon.exe` SHA `64bc91ca59a7c206d63f24bba25591c4dc3067803104fc65f87ba876fe809c34`，旧 `nm.exe` `78b28f1a2ca5794e75b7d9f8a50e5a41818f8ba4ecfc583f19ad0204040ce4ee`）；只替换 `NotchMon.exe`、`nm.exe`，`NotchMonSens`（pid 9336）未动。重启走 `schtasks /run /tn NotchMonUI`（提权，与登录自启一致），新 `NotchMon.exe` pid 20628（启动 00:53:14，普通手动启动版曾短暂验过一次后停掉）。启动日志 `hotkey=2(vk=K) err=1409` 是 `Win+Alt+M` 被别的进程占用后的正常降级；`optkey=O` 正常。
- **验证证据**（原始记录 `preserved\mem-research-20261224\deploy-5.10.28-verify.txt`）：
  - `nm.exe status`：`NotchMon 5.10.28 · 任务栏 · 提权 · 运行 2 分 44 秒 · 快照 140 毫秒前`。
  - 条带：EnumWindows 实测 `NotchMonTaskBar visible=1 rect=933,903,1212,934`；CPU 100% 压力下虽有 `taskbar: paint skipped under pressure; previous frame may be stale` 与多次 `slow tickbreak`，窗口仍可见（0fbfdf3 保底 path 生效）。
  - 归因卡片：`diag\opt_request.flag`（与药丸/托盘/热键/面板同一条 `DoOptimize()`）实测 `opt request: consumed (panel=0)` → `diag card: running (have=0)` → `diag lane: ok=1 verdict=cpu_pressure culprit=Doubao.exe sample_ms=2016` → `card paint diag: 584x622 at 1638,714` → `diag card: shown verdict=cpu_pressure culprit=Doubao.exe sample_ms=2016`；15 秒后 `NotchMonCard visible=0` 自收。高负载下从请求到弹出约 31 s（界面线程被系统 100% CPU 拖慢），空载应恢复到 2–3 s。
  - 自耗：pid 20628 WS 15.7–19.5 MB（<30 MB）；20 s 空闲窗 CPU 0.06 s = 0.31% 单核（<1%）。峰值弹卡后短时约 32 MB，隐藏后回落。
- **Option C 自测**：`tools\radar-selftest.cpp` 编译运行 `radar-selftest: PASS (thresholds, 3-tick on/off, jitter, single-dip)`（覆盖 90%/10% 边界、连续 3 拍亮/灭、抖动不误亮、单拍不误灭）。部署后夜间真实负载触发 **19 次点亮 / 19 次回落**（`ui.log`: `radar: memory really tight (commit=73% avail=4% hot_streak=3 cold_streak=0)` / `radar: memory pressure cleared (commit=67% avail=15% hot_streak=0 cold_streak=3)`，由 `available < 10%` 连续 3 拍触发；全夜 `errors=0`，条带 20/20 可见；只读提示、无清理/弹窗），阈值与回落逻辑已在真实负载下跑通。
- **Option B 结果**：`work\build\yield-bench.exe --pairs 10 --reps 30 --hogs 8`（自身 dummy 子进程，A=NORMAL / B=BELOW_NORMAL+EcoQoS，ABBA×10，约 8 分钟，全部子进程已终止还原）：唤醒额外延迟 A 263.77 ms → B 90.60 ms（改善 63.3%，10/10 对 B 更好）；1.5M 计算块 A 37.52 ms → B 18.50 ms（改善 49.2%，10/10 对 B 更好）；`api_ok=1`、B 优先级实测 16384。结论：合成饱和下方向成立，但真实轻载收益未测，**默认关闭不接入**；详见 `preserved\mem-research-20261224\option-b-design.md` / `option-b-report.md` / `yield-bench-result.json`。
- **回滚**：停 `NotchMon.exe`（等进程完全退出；它退出可能需 10–30 s），从 `D:\Wu\NotchMon\diag\rollback-20261225-0044\` 拷回 `NotchMon.exe`、`nm.exe`（及需要时的其他顶层文件），`schtasks /run /tn NotchMonUI` 重启；工作树 `git revert` 本提交。
- **未做/待观察**：Option B 真实桌面配对实验未做（默认不启用）；`radar:` 在真实负载下已触发 19 次并回落 19 次，但未做物理像素截图（窗口枚举与 ui.log 已验证）；夜间 5 小时 20 拍探针已完成（20/20 条带可见、errors=0），汇总见 `preserved\mem-research-20261224\night-report-20261224.md` 与 `night-watch-20261224\night-watch-20261224.md`。

## 8. 下一个 AI 的开工顺序

1. 读 `AGENTS.md` → 本文件第 2、3 节，重测机器事实。
2. `restore.ps1 -Check`，确认盘上是哪一套、备份是否完整。
3. 读 `README.md` 最新一节，确认当前行为。
4. 动手；改完按第 3 节编译、按第 7 节追加记录、跑 `-Check`、提交三处指纹。
5. 任何新坑先进第 5 节（现象/根因/替代），不要只写在提交信息里。
6. 要判断机器状态、改阈值前后对比，先跑 `nm status --json`，不要现拼 PowerShell 计数器。





### 2026-12-13 · v5.8.2-dev · 实验台闭环（三页签 + 策略实验 + 四键调参）

- 新增 `src/nm_exp.h` / `src/nm_exp.cpp`（约 900 行）：`params_<ver>.json` / `profiles.csv` / `runs.csv` / `samples.csv` / `ledger.csv` 五类落盘，保留 50 份 + 钉住永久；`ExpList/ExpApply/ExpPin/ExpImportFile/ExpMakeManual/ExpExport/ExpSample/ExpCurve/ExpAppliedAt`。
- 面板拆三页签（简版 / 现状 / 实验台），删 Agent 实验卡，中栏底加「当前策略」条；实验台 = 全量策略表 + 勾选并排对比 + 收益曲线 + 导出 MD/JSON / 导入 / 重体检 / 手动调参浮层。
- 修原型遗留硬编码：守护卡 647/1293/240、状态带阈值、内存总量副行，全部改读 params.json 实值。
- 导出四件套升级：`bundle.json` v2 带 machine / current / profiles（六键 + 收益）/ runs / samples_summary / curve_avail / actions_csv；`report.md` 加机器与运行记录；空 samples/actions 也落表头。
- 应用即生效：`ParamReset()` + `LoadGuardCfg()`；手动调参写 `p<时刻>`（src=manual）后走同一条 ExpApply。
- 行数预算：`nm_panel.cpp` 约 3,300 行（ADR-7 上限抬到 3,600）。
- 闭环补齐（同日）：到点托盘提醒 / 7 天自动体检 / ★建议与采纳 / 删除所选 / clean 真回收落账 / 调参改动键数提示。
- 回弹判定（同日）：`ExpList` 扫 `ledger.csv` 的 `clean` 行（ok 且 mb ≥ 100），以该时刻首档样本的可用内存为起点，取其后 300 s 内最小值；`起点 − 最小 > mb × 0.5` 记一次 `rebound`（脚本侧若自己写了 `rebound` 行也累加）。`NmProfile` 增加 `trueSave` / `rebound`，策略表与 `report.md` 各加「真救 / 回弹」两列（13 列）。
- 外部 CSV 容错（同日）：`ReadAll` 剥 UTF-8 BOM——PowerShell / 记事本改过的 `profiles.csv`、`samples.csv` 首行不会再被当成一条假版本记录。
- 验证（合成场景 `diag\rb`，自测 `diag\rb_test.cpp`）：`T,clean,optimize,1,400` + 应用后可用 5000→4600，列表打出 `win=469 cls=2 base=1 gain=-400 tn=1 rb=1`；`ExpExport` 出的 `report.md` 表头 13 列、该行「真救 1 / 回弹 1」。真机 `clean` 行尚未产生（没跑完整优化），所以真仓库里两列仍是 0——这是缺观测窗口，不是逻辑没接。
- 曲线带时间戳（同日）：`ExpCurve` 签名改为 `(int* avail, long long* ts, int cap, int* applyIdx)`，`ts` 可传 nullptr；面板缓冲区 64 → 96 档，相邻两档时间差 > 20 s 在断开处画点线竖标（`CreatePen(PS_DOT)`，画完即删），曲线分段不再跨缺口连线。顺带修一处老错位：生效点竖线原按整条序列算槽位，N 超过绘制窗口时会和曲线错开，改按截取后下标算。
- 长跑自检（同日）：面板挂 10 分钟（约 600 次重绘）后 `GetGuiResources` GDI 23 / USER 19，与启动时相同；累计 CPU 4.7 s（≈0.8% 单核），工作集 41 MB。字体走 64 槽缓存（`g_font` 重建前统一 DeleteObject），画笔用完即删，无逐帧泄漏。
- 导入说明书（同日）：新增 `docs\导入格式.md`——bundle.json 字段表、判断口径、四键 schema 与钳位范围、可直接复制的 AI 提示词、导入后会发生什么、五种常见错误。文档不是代码，但"导出给 AI 再调"这条闭环靠它才成立。

### 2026-12-13 · v5.8.3-dev · 任务栏条"有时在、有时没了"的根因与修复

- 现场：条子窗口存在、`IsWindowVisible`=1、rect 正好压在工作区 903–933，但人看不见；杀掉 UI 进程只剩 `NotchMonSens` 时更是彻底没有条。
- 根因一（z 序竞争）：Win10 真嵌 `Shell_TrayWnd` 不渲染，只能独立置顶窗；任务栏同为置顶层，被抬到最顶（点任务栏 / 托盘溢出面板 / 通知 / 退出全屏）就把条子整块盖住。原代码只在每 10 拍重申一次置顶，现场表现为"消失十秒又自己回来"。实测：`SetWindowPos(Shell_TrayWnd, HWND_TOPMOST)` 后条子肉眼消失，最长 10 s 才回。
- 根因二（自愈载体错了）：1 Hz 采样定时器挂在条子窗口自己身上（`SetTimer(g_tb, 11, …)`），条子被销毁（Explorer 重启带走 / 异常路径）后定时器一起消失，之后所有 `if (!g_tb) return;` 永久静默。
- 修复：
  1. 定时器搬到常驻消息窗 `g_msg`：`SetTimer(g_msg, 12, 1000)` 做健康拍（采样 + `TbEnsure` + 停靠 + 文本刷新），`SetTimer(g_msg, 13, 150)` 做 z 序守卫（`TbRaise`）。
  2. 新增 `TbMake` / `TbEnsure`：窗口不在就按同一套参数重建（`g_tbInst` 保存 HINSTANCE），重建后立刻 `TbShow`。
  3. 新增 `TbCoveredBy` / `TbRaise`：沿 z 序往上最多 16 个窗口，只认"排在前面 + 可见 + 未最小化 + 中点压在我们身上"的窗口；`NotchMon*` 自家类跳过（面板开着不算遮挡）。
  4. 启动不再"一失败就把形态钉死成刘海条"，改为记一行日志交给健康拍继续试。
  5. 停靠/被盖/重建/显示变化日志节流 60 s；`ui.log` 启动轮转成 `ui.log.old`（原为 `CREATE_ALWAYS`，每次撕掉故障证据）。
  6. 条子窗口 `WM_DISPLAYCHANGE` 重新布局；`WM_TIMER` 分支清空（不再接活）。
- 验证：① 把 `Shell_TrayWnd` 抬到 `HWND_TOPMOST` 后 120 ms 截屏，条子已可见（修复前 8 s 仍不可见）；② 向条子发 `WM_CLOSE`，1–2 秒内枚举到新窗口且正常绘制（`diag\t4_recreated.png`）；③ `ui.log` 出现 `covered by a topmost window, raise again` 与 `bar window recreated` 两类行。
- 已知边界（写进文档不出门）：UI 线程 2–8 s 级长阻塞时条子跟着停画，任何守卫都无效；`ui stall` 看门狗已记录，下一步是把进程枚举与脚本拉起移出消息循环。
- 顺手修一处假警报：简版状态句原用「空闲（零页）<100 MB」判危险、「待机≥阈值」判开始紧，实测 `可用 4840 MB / 待机 3992 MB` 被喊「开始紧」、`可用 4074 MB` 被喊「危险」。改为：危险 = commit ≥95% 或可用 < 阈值一半；开始紧 = 可用 < 阈值或护栏已介入。真机复验显示「还够用」。
- 论文同步：`docs\UI-最终方案.md` 从"给外包的施工图 v1"改写为"已建成 v2"，新增 §1 八条被真机推翻的判断、§5 任务栏条根因与修法、§6 验收现状（已过 8 条 / 待补 3 条）、§7 三条教训。
- 版本与包：`NM_VER_STR` 5.8.2 → **5.8.3**；`NotchMon.exe` 564,736 B / sha `1F0902AB…`；`dist\NotchMon-5.8.3-setup.exe` 885,760 B（sha `E9BF4B53…`）、`-portable.zip` 359,005 B（sha `9D98B8A3…`）；`src\backup\new\NotchMon.exe` 与新 size/sha 同步，`restore.ps1 -Check` 六件全绿。
- 慢拍探针（同日）：`WM_TIMER` 里 `w==4`（10 s 档采样）与消息窗 `w==12`（1 s 健康拍）各加一段计时，单次 ≥200 ms 记 `slow timer4/timer12 N ms`。实测 timer4 在 200–266 ms（`IdleSample` 枚举 130 进程 + 写 `idle_hist.txt`），满载时整拍可到 2 s 以上；这是 UI 线程当前唯一的已知长活，去向是搬出消息循环，不在本期强改。
- 探针非白留：`ui.log` 与 `ui.log.old` 两份合起来，能直接对上 `slow timer4` / `ui stall` / `covered by a topmost window` / `bar window recreated` 四类事件的先后顺序。

## v5.8.4（2026-12-13）实验台"收益 0"的真因：指标采样被显示形态绑架

- 现场：`profiles.csv` 4 份策略，最新两份（`p20261212195519` 钉住、`p20261213031956` 生效）实验台都写「不可比」、窗口 30/30、收益 `+0 / +0`；`samples.csv` 556 档里 368 档 `cpu=0`，连续段 03:19–08:50。
- 根因：CPU/内存 1 Hz 采样原来放在 `TbTick()`（任务栏条的健康拍）里，而 `TbTick` 只在 `g_showMode==1` 时跑；切到刘海 / "都不显示"后 `g_cpuEma` 一直是 0。等长窗口对比拿两窗 CPU 均值判负载，一边 0 一边 52%，必然 >25% → `classify=3` 不可比 → 收益清零。0 不是"没效果"，是"没数据"。
- 修法一（采样与形态解耦）：`SampleCpu()` / `SampleMem()` 从 `TbTick` 移到 `NoteProc` 的 1 Hz 主定时器（`w==1` 开头），任何显示形态下都采；`TbTick` 只读 `g_cpuEma`。实测重启后 `samples.csv` 立即恢复非 0（57–100）。
- 修法二（新增结论档 `数据不足`）：`nm_exp.cpp` 判定加覆盖门槛——30 分钟窗口两窗各应有 180 档，**任一窗 <90 档**或**三分之一以上档 `cpu<=0`** → `classify=5`「数据不足」、`hasBase=0`、收益置 0，不再冒充"不可比"。面板 `ClsTxt` 扩到 6 档，`classify==5` 时收益显示 `—`；`report.md` 的结论文案同步。旧的假结论因此会从"不可比"变成"数据不足"，指回真问题。
- 验证：`-O2` 编过；运行时 `NotchMon 5.8.4`；`samples.csv` 新档 `cpu` 非 0；`ui.log` 正常记 `taskbar: covered ... raise again`。
- 顺带记下一个更硬的边界：满载（CPU 100%、队列 30+）时 `slow timer4` 实测 **7125 ms / 15985 ms**，`ui recovered after 15985 ms` —— 条子在这段时间停画。这是论文 §6 待补第 3 条（把 `IdleSample` 与脚本拉起搬出消息循环）的直接证据。
- 版本与包：`NM_VER_STR` 5.8.3 → **5.8.4**；`NotchMon.exe` 564,736 B / sha `96A41CE5…`；`dist\NotchMon-5.8.4-setup.exe` 885,760 B（sha `E5CD22DD…`）、`-portable.zip` 359,145 B（sha `EC8973F4…`）；`src\backup\new\NotchMon.exe`、`restore.ps1` 的 size/sha 已同步，`-Check` 六件全绿。
## v5.8.5（2026-12-13）托盘与任务栏条指向同一个面板；仓库做一次清仓

- 现场：托盘菜单「管理页…」走的是旧管理页（`PanOpen`），任务栏条点击走的是新版三页签面板（`Pan2Open`），两套 UI 并存。用户点托盘看到的是旧界面，误以为新版没生效。
- 修法：托盘 `ID_M_PANEL` 与「状态一览…」（`ID_M_STATUS`）统一改调 `Pan2Open`；旧 `ShowStatusBox`（MessageBox 版状态框）与旧入口一并退役，`PanOpen` 只保留给 `--panel` 调试口。托盘、条子、热键、消息命令四条入口现在都进同一个面板。
- 验证：对 `NotchMonMsg` 发 `WM_COMMAND 1010`，2 秒内弹出 840×630 新面板并显示 `5.8.5`（`diag\v585_panel.png`）。
- 清仓（用户要求"版本只留最新、下次开工干净"）：
  1. `dist\` 只留 `NotchMon-5.8.5-setup.exe` / `-portable.zip`，5.7.3–5.8.4 共 22 个包全部删除（已全部入库过，历史可 checkout）。
  2. 删 `ui\ui_proto.exe`（外包原型可执行）：源码、构建脚本、23 张 shots 仍在库里，但不再有第二个 UI 可执行文件让人误开。
  3. `diag\` 只留脚本（`lswin/grab_panel/click_msg/tbtest/zt/q` 等），截图与临时 exe/o/pdb/合成场景目录清掉，体量 19.8 MB → 1.7 MB；`diag` 本就在 .gitignore。
  4. `data\export` 清掉空目录，只留真有内容的 3 份；`data\` 本身不入库。
- 版本与包：`NM_VER_STR` 5.8.4 → **5.8.5**；`NotchMon.exe` 562,688 B / sha `19328138…`；setup 883,712 B（sha `4B75EE47…`）、portable 358,337 B（sha `3591CF7C…`）；`src\backup\new` 与 `restore.ps1` 同步。
## v5.9.0（2026-12-13）架构收口：旧管理页删净、托盘提示换载体、工作区归位

- 起因：5.8.5 只改了入口指向，旧管理页实现（`PANEL_CLS`、`PanPaintReal/PanPaint/PanProc/PanOpen/PanFonts/PanSensCount/PanLastRun`、`g_pan*` 与 `PN_*`）仍编译在 exe 里。入口改了不等于实现删了：旧窗口类还在注册表，任何残留调用都会把第二套 UI 带回来。
- 改法一（删净）：`src\NotchMon.cpp` 删 7 个函数（约 322 行）、`PANEL_CLS`、16 个旧全局、`PN_CLOSE..PN_LOG` 七个宏、`wpan` 与 `--panel` 分支里的 `wq` 两次 `RegisterClassW`、`bPan2`；`--panel` / `--panel2` 统一直接 `Pan2Open()`。
- 改法二（提示换载体）：`PanToast` 原实现在旧面板底部自绘一行，随旧面板一起失去载体。改为 `Shell_NotifyIconW(NIM_MODIFY)` + `NIF_INFO`/`NIIF_INFO`/`uTimeout=3000`、标题 `NotchMon`，不再依赖任何窗口存活。
- 改法三（工作区归位）：`ui/` → `docs/archive/ui-proto/`（`git mv`，源码/`build.bat`/23 张 shots 一并留证，不再产出可执行）；根目录清 12 件临时物（`NotchMon.exe.new`、`nm.exe.new`、`*.bak-v564`、`idle_hist.txt`、`optimize.log`、`idlescan.log`、`migrate.log`、`optimize_result.txt/.ack`、`.optstate.json`）；`bin/`（Add-Type 缓存）、`dist\payload`、`dist\portable` 删除；`dist` 只留当前版本两包。
- 验证：`-O2` 编过；`-Wall -Wextra` 无新增告警（存量 42 条＝主程序 32 + 面板 10，均为历史风格类：`misleading-indentation`、`cast-function-type`、`MemLedger` 聚合初始化缺字段、只在调试入口可达的 `Con/Ratio/SaveBmp/FadeOverlay` 与 4 个 shot/selftest 变量）；向 `NotchMonMsg` 发 `WM_COMMAND 1010`，2 秒内弹出 840×630 面板、标题 `5.9.0`（`diag\v590_panel.png`）；`restore.ps1 -Check` 的 `[new]` 六件全绿（`NotchMon.exe` 553,984 B / sha `BFB369F7…`）。
- 踩坑（务必遵守）：不要用"行号区间"切 `NotchMon.cpp`——`ReadAllLines` 与 `Get-Content` 的计数不一致（6367 vs 5844），硬编码会整段重复、把文件写坏（本轮之前已两次回滚）。可靠做法：改前 `git checkout`；按 `^static void XXX\(...\)$` 内容锚点 + 花括号配平删除，删前 assert 首尾行内容；pattern 带 `$` 结尾，避免误中前向声明。
- 版本与包：`NM_VER_STR` 5.8.5 → **5.9.0**；`NotchMon.exe` 553,984 B（sha `BFB369F7…`，比 5.8.5 少 8.7 KB）；`dist\NotchMon-5.9.0-setup.exe` 875,008 B（sha `3A317375…`）、`-portable.zip` 354,415 B（sha `16992073…`）；`src\backup\new\NotchMon.exe` 与 `restore.ps1` 第 31 行 size/sha 已同步。

## v5.9.1（2026-12-13）采样搬出界面线程；清理"真回收"有了噪声线；单键候选派生

- 现场（5.9.0 实测）：整机被算满时 `slow timer4` 1328 ms，随之 `ui stall: 2078 ms`、`ui: recovered after 10375 ms`；同一时段的 `slow sample` 一路到 6281 ms。根因是 `IdleSample()`（`NtQuerySystemInformation` 全表 + `EnumWindows` + 写 96 KB `idle_hist.txt`）挂在 10 秒定时器 4 上，跑在界面线程里。
- 改法一（采样线程）：新增 `IdleThreadProc`，独占 `IdleSample` 与 `ExpSample`，10 秒一档；定时器 4 只剩 `LabTick` + `AgentTick`，`slow timer4` 探针保留。优先级取 `BELOW_NORMAL`——先试过 `LOWEST`，满载会被饿到 6281 ms 才跑完一档，曲线照样稀。
- 改法二（工作面 / 发布面）：采样线程只写 `g_work[600]`，扫完写完文件才 `IdlePublish()` 整表 `memcpy` 到 `g_idle[600]`（`SRWLOCK` 持有时间＝一次拷贝）。界面读 `IdleSnap()` 拷副本再遍历；`OptFastThread` 的收页循环（`OptTrim` 慢系统调用）同样先拷副本，不持锁做重活。
- 改法三（一处写）：`Panel2Pull` 原来也调 `ExpSample`（同一档写两次、界面线程被文件 IO 拖），已删；`--panel` / `--panel2` 调试口改走同一个采样线程（否则进程表永远空）。
- 改法四（收益真值）：`clean` 记账加 100 MB 噪声线（`ok=1` 才算真回收），并同时记"待机+零页 %+d MB"到 `guard.log`；起跑基线 `OptBaseSnap()` 取 `g_led`。之前只判 `d>0`，±几十 MB 抖动都算成功，`trueSave` 会虚高。
- 改法五（单键候选派生）：`ExpDerivePair(baseVer)` 以已应用策略为底稿，把 `avail_low_mb` 上下各走 128 MB，生成 `d<tag>_<ts>` 两份候选（`src=derive`、`note="派生±128→新/旧"`），只进策略库、不排队、不自动应用；策略库满（`EXP_PROF_MAX+16`）拒绝生成。应用成功后的提示里会带"已派生 N 份候选（未应用）"。自检口 `--derive=<ver>`（只跑一次，写 `ui.log` 后退出）。
- 验证：`-O2` 编过，`-Wall -Wextra` 32 条与 5.9.0 持平（无新增）；重启后 `ui.log` 有 `idle thread: started (10 s cadence...)`，12 秒内无 `ui stall` / `slow timer4`；`samples.csv` 正常续写（cpu 列非 0）；`--derive=p20261213031956` 实测 `made=2`，生成 `params_da_*.json` / `params_db_*.json`，`profiles.csv` 两行 `derive`，备注 `派生-128→519/647`、`派生+128→775/647`；自检产物已清理，`profiles.csv` 回到 4 行。面板 840×630 实拍 `5.9.1`（`diag\v591_panel.png`）。
- 版本与包：`NM_VER_STR` 5.9.0 → **5.9.1**；`NotchMon.exe` 558,080 B（sha `76607380…`）；`dist\NotchMon-5.9.1-setup.exe` 881,152 B（sha `91606508…`）、`-portable.zip` 357,537 B（sha `A2F7BEFF…`）；`src\backup\new` 与 `restore.ps1` 第 31 行已同步，`-Check` `[new]` 六件全绿。

## v5.9.2（2026-12-13）面板"上一轮收益"接上台账；修掉接台账时自己踩的挂死

- 起因：用户在面板上永远看到"救回 —"、"未记账"，于是 4 次版本里"收益 0"读不出是没跑过、还是跑了没救回。
- 改法：`nm_exp` 新增 `ExpLastAction(kind,ok,mb,ts)`——从 `ledger.csv` 尾部倒着找最后一条同 kind 的记录（按文件大小 + 修改时间缓存，1 Hz 调用不产生每秒读盘）。`Panel2Pull` 用它填 `recycledMB` / `trueSave`；面板页脚改成"上一轮 · 救回 N MB · 真救 N / 回弹待测"，`ok=0` 如实显示 0，没跑过才显示"—"。
- **踩坑（本轮实测）**：首版 `ExpLastAction` 的倒序切行写成 `if (!nl) break;`。第一行之前没有换行，`rfind` 返回 `npos`，`!npos` 为假 → `end = npos` 回卷 → 循环重来，打开面板时进程直接挂死（`Responding=False`，CPU 累计 17.6 s 且继续涨，`SendMessageTimeout` 8 s 超时）。二分法确认是该调用引起（临时关掉台账读取，面板 4000 ms 内打开、`Responding=True`）；用独立小程序 `diag\t_ledger.cpp` 复现循环，第 7 次迭代 `end=18446744073709551615` 露底。改 `if (nl == std::string::npos) break;` 后：开面板 `send 134 ms`、`panel` 立即存在、`Responding=True`。
- 顺手：清掉 `profiles.csv` / `ledger.csv` 里的 6 行 + 4 行 `derive` 自检残留（`params_da_*` / `params_db_*` 早已删除），策略库回到 4 条真实记录。
- 验证：`-O2` 编过；`--panel` 实拍 `5.9.2`（`diag\v592_panel.png`，页脚 `上一轮 · 救回 — · 未记账`）；`ui stall=0`、`slow timer4=0`；`restore.ps1 -Check` 的 `[new]` 六件全绿。
- 版本与包：`NotchMon.exe` 559,104 B（sha `C38511D8…`）；`dist\NotchMon-5.9.2-setup.exe` 884,224 B（sha `85A2DC10…`）、`-portable.zip` 359,133 B（sha `E24476A5…`）。

## v5.9.3（2026-12-13）事故：优化器重启 AudioSrv 把音频服务卡死在 STOP_PENDING；该动作永久停用

- 现场（用户 10:53 在托盘和面板各点了一次一键优化，随后系统报"一个或多个音频服务未运行"）：
  - `guard.log` 10:53:21 `动作 | 一键优化（面板点击，已投递计划任务 NotchMonOptimize）`；同秒 `powershell.exe` pid 18536 起，`schtasks` 一直 `Running`，`ledger.csv` 没有 `clean` 行 → 这一轮从没跑完。
  - `sc queryex Audiosrv`：`STATE : 3 STOP_PENDING (NOT_STOPPABLE)`，宿主 `svchost` pid 4236（该 svchost 只承载 Audiosrv），`CHECKPOINT 0x48`。
  - 根因：`Optimize.ps1` 的 `Step-Audio` 在 `audiodg` 私有内存 >150 MB 且是管理员时会 `Stop-Service Audiosrv -Force` → `Start-Service`。`Stop-Service` 没有超时；当时音频设备被 BASS 播放器（Sincerus / Sampan Music）独占，引擎不释放，服务停在 STOP_PENDING 不出来，脚本也一起卡死。
- 恢复（需管理员，已执行）：结束 `svchost 4236` → 服务转 `Stopped` → `Start-Service Audiosrv` → `Running`；`audiodg` 重建（pid 14596），三个声卡设备状态 `OK`，播放测试有声。
- 修法（策略层面，不是打补丁）：
  1. `Step-Audio` 只测不救：audiodg 超阈值时写"音频引擎不归优化器管"并返回，**不再停止/重启 AudioSrv**。
  2. `Do-ServiceStep` 的 AudioSrv 分支删除，改为直接回"已停用"；`Invoke-Elevated`（UAC 提权重入）整段删除——不再有需要提权的优化步骤。
  3. 脚本头部的 `-Safe` 说明同步改写。
- 验证：`pwsh -File Optimize.ps1 -Safe -Idle -NoElevate -NoPurge -ObserveSec 10` 全流程跑通，audio 只出提示不动手（`audiodg 占 577.4 MB；音频引擎不归优化器管…`），结束时 `+=` 正常打印；`Audiosrv` 保持 `Running`。
- 版本与包：`NotchMon.exe` 559,104 B（sha `3559C6A8…`）；`dist\NotchMon-5.9.3-setup.exe` sha `CD476897…`、`-portable.zip` 359,306 B（sha `B6008485…`）；`src\backup\new\Optimize.ps1` 43,893 B（sha `723123DB…`），`restore.ps1 -Check` 的 `[new]` 六件全绿。

## v5.9.4（2026-12-13）动作账：把"离散的一下"记成一行；快车道也落账；脚本加安全边界

- 起因：用户连看四版，"最新两次收益都是 0"。查下去发现不是"没救回"，而是**根本没记上**：`samples.csv` 是 10 秒一档的连续曲线，动作是离散的一下，两者没有主键；`ledger.csv` 只有内存；`optimize_result.txt` 只有回收量。真实的"CPU 90→50、内存没动"在哪个文件里都查不到。
- 新增 `data/actions.csv`，表头 `t0,t1,kind,ver,avail0,sb0,avail1,sb1,cpu_b,cpu_a,cpu_pk,ok,mb,sec`：
  - `ExpActBegin` 落行（后段写 `-1`）；`t0+75 s` 后 `ExpActFinalize` 读 `samples.csv` 回填：前窗 `[t0-60,t0]`、后窗 `[t0+15,t0+75]`（只算 `cpu>0` 的档），峰值取 `[t0,t0+75]`，后段内存取窗口末尾最近一档；`t1=t0+75`、`sec=75`；行数上限 260（超出从头裁）。
  - 回填节流 5 s：先扫有没有 `cpu_a<0` 的行，没有就不读盘；进程中途退出，下次启动补。
  - `ExpActEnd(ok,mb)` 在动作结束一拍就落 `ok/mb`，不等窗口；`ok` 仍按可用内存增量 ≥100 MB（噪声线）。
- **关键漏洞（本轮修掉）**：`ExpActBegin` 只挂在两条脚本启动路径（约 1399 / 3791 行 `OptBaseSnap()` 之后），而面板那颗"一键优化"走 `WM_COMMAND 1002` → `OptFastThread`（约 2795–2848 行）**不写账**，所以 `actions.csv` 一直不存在。现补：快车道开头 `g_optBaseMB=f0; OptBaseSnap(); ExpActBegin("clean","fast",f0,g_optBaseSb)`；收尾 `d=f2-f0`、`ok=(d>=100 && denied<=0)`、`ExpActEnd` + `ExpActFinalize` + `g_optBaseMB=-1`。
- 并发：`actions.csv` / `samples.csv` 被"界面 1 Hz 回填（`w==1` 拍）"与"快车道线程写行"同时读改写，`ReadAll→改→WriteAll` 不原子。`nm_exp.cpp` 里 4 个入口改成 `*Impl` + 外层包 `CRITICAL_SECTION`（`ActCs()`，magic static 初始化），锁只护读写不护计算。
- 面板：`NmPanelInput` 增 `cpuBefore/cpuAfter/cpuPeak`；`Panel2Pull` 优先 `ExpActLast(&ar)`，没有再退回 `ExpLastAction("clean")`；页脚 `上一轮 · 救回 N MB · CPU a→b · 真救/回弹`，缺数写"未采到/窗口待测"。
- 采样自诊：`slow sample` 日志拆成"量机器（PDH + 逐进程内存）· 落盘"两段；`IdleSample` 单独 ≥5 s 时这一档跳过 `ExpSample`（盘紧时不要再加 50 KB 重写）。实测编译窗口内出现 `3859 / 10359 / 12563 ms`，机器静下来后 100 秒零条慢采样 → 那几次是编译+杀毒的盘争用，不是采样算法退化。
- 脚本安全边界：`Optimize.ps1` 增 `$script:Protected` 名单 + `Test-Protected()`（`svchost,csrss,winlogon,wininit,smss,services,lsass,dwm,audiodg,doubao,doubaoime,imeinput,notchmon,notchmonsens,notchmonguard,powershell,pwsh,wmiprvse,taskhostw,sihost,ctfmon,searchhost`，另 `*doubao*`/`*notchmon*` 通配），`Step-IdleNode` 关进程前拦截；`Get-AudioState()` 入口预检（非 Running 只记一行"本轮不碰任何音频对象"）、收尾后检（从 Running 变了只报警不动手）；新增 `-SelfCheck` / `Invoke-SelfCheck()`。`IdleScan.ps1` 增 `Idle-Protected($proc)`（读不到名字即视为受保护），A1 与 A1g 两个关进程循环前都拦截。
- 验证：
  - `pwsh -File Optimize.ps1 -SelfCheck` → `SELF-CHECK PASS：脚本里没有停/重启系统服务的语句`（exit 0）；`Parser::ParseFile` 两脚本零错。
  - 点一次一键优化：3 秒内 `1797132451,-1,clean,fast,2328,2048,-1,-1,-1,-1,-1,0,0,0`；80 秒后 `1797132451,1797132526,clean,fast,2328,2048,2260,2148,66,64,84,0,0,75`。
  - 面板实拍 `diag\v594_panel.png`（5.9.4，页脚 `上一轮 · 救回 0 MB · CPU 66→64 · 真救 0 / 回弹待测`）。
- 版本与包：`NotchMon.exe` 568,832 B（sha `9DDC7A91…`）；`dist\NotchMon-5.9.4-setup.exe` 897,536 B（sha `6DF5DA93…`）、`-portable.zip` 366,239 B（sha `904756B3…`）；`Optimize.ps1` 47,313 B（sha `3D2813D6…`）、`IdleScan.ps1` 34,376 B（sha `30AAB5F6…`）；`src\backup\new\` 已同步，`restore.ps1 -Check` 的 `[new]` 六件全绿。

- 补记（同一轮实测，`slow sample` 已拆段）：静置 8 分钟里 6 条慢采样，`量机器 15/125/203/234 ms`，`落盘 125/328/360/750 ms`——慢的不是 PDH 也不是逐进程内存，而是 `samples.csv` 每次 append 都要过一遍杀毒扫描。候选改法是常开句柄（`FILE_SHARE_READ` + 单行写）；评估后**不做**：句柄常开会让导出/外部读取撞共享冲突，与"稳定性高于优化"冲突，留给下一轮单独验证。

## v5.9.5（2026-12-13）简版加 CPU；温度"区间化"并去掉空位

- 简版副行改为 `可用 · 待机 · CPU · 温度`（`Seg` 数组从 11 扩到 13，560 宽实测不换行）；温度断源时 `n -= 2` 把标签与值一起撤掉，不再出现"温度 —"。
- 温度取证（本轮实测）：`NotchMonSens.exe` pid 15292 自 12-11 21:30 常驻；`reader.log` 显示 `PawnIO open + blob loaded`、`Tjmax=100`、`0x1B1 off=53`；用探针连读共享内存四拍得到 `temp=46/47 valid=1 stamp 134886→134891`（每秒 +1）→ **温度是真的，只是 1℃ 粒度 + 空载稳定**，不是假值。
- 改法：`NotchMon.cpp` 加 60 拍温度环（心跳那一拍推进，`TempRingPush`），`TempRange` 算出最近一分钟区间，透传到 `NmPanelInput::tempMin/tempMax`；面板 `aTemp` 有起伏写 `46–47℃`，否则单值。
- 验证：`NotchMon 5.9.5` 部署；面板实拍 `diag\v595_panel.png`（`可用 2248 MB · 待机 1142 MB · CPU 92% · 温度 47℃`）。
- 版本与包：`NotchMon.exe` 569,344 B。

## v5.9.9（2026-12-13）情境分档、动作账带场景、采样攒批

**一、为什么**

- 一套阈值管所有负载：办公要"更早动手"，跑 Agent/OCR 要"更少打扰"，二者方向相反。没有情境这一维，所有"最优"都是混合负载下的折中。
- 面板"一键优化"投递的是 2 分钟计划任务，托盘"优化"是 0.2 秒快车道；且 `PanelOptRun` 在"上一轮还在跑"时 `return 0`，面板只闪一下 —— 用户看到"点了没反应"。
- 采样每拍开一次文件，`slow sample 1328 ms（落盘 1172）` 就是写盘尖峰。

**二、改法**

- `ScenNow()`：CPU 均值 >70% 或队列 >3×核 → heavy（连中 3 拍才切）；CPU<60% 且队列≤2×核才退出 heavy；前台是 Office/WPS/PDF/编辑器 → office；其余 idle。倍率三对：`avail 1.15/1.00/0.80`、`standby 1.00/1.00/0.80`、`cooldown 0.80/1.00/1.50`。情境变更写 `guard.log`。
- 有效阈值改为 `ScenAvailLow()` / `ScenStandbyMin()` / `ScenCooldown()`，守护判据与面板显示同源。
- 动作账 15 列：`ExpActBegin(kind, ver, avail, sb, scen)`；表头就地迁移；`NmActionRow.scen`；面板不管这一列，只用于分析。
- 面板 `onOpt` → `PanelFastRun`（= `DoOptimize`），`onDeep` → `PanelOptRun`；`g_optNote` 记录拒绝原因，面板按钮副行直接显示。
- `ExpSample` 攒 6 档/60 秒落盘；`ExpSampleFlush()` 在退出、导出前强制写；`ExpSampleFlush` 与 `ExpSample` 共用文件级缓冲。

**三、验证**

- 编译：三个单元 `-Wall -Wextra` 全 0；链接 583,680 B。
- 情境：`14:57:25 情境 | 静置 → 重载（CPU 72% · 队列 0 · 阈值×0.80/冷却×1.50）`；迟滞前对照 `14:56:53 → 14:56:59` 两次翻转。
- 账本：`diag\acttest_root\acttest.exe`（离线，独立 data 目录）输出 15 列表头 + `...,1,120,0,office`。
- 采样：两分钟内 `samples.csv` 只在 ~60 秒处 +6 行。

**四、版本与包**

- `NM_VER_STR` → **5.9.9**；`NotchMon.exe` **583,680 B**（sha `87372A8921D0C9F03B550879C200A13EC36791CA46833DA13D0B7C20A4E5710B`）。
- `dist\NotchMon-5.9.9-setup.exe` **925,184 B**（sha `395A2B378B4A7A34BF2AB00E08A6D94E6EEE4040CE15C4E20F9FE7551B719ECE`）、`-portable.zip` **378,116 B**（sha `6E3AD8CB844E4C9BBFFF89F90C8D35D73525B3D9723BB4D889325642382DC6CC`）。
- `src\backup\restore.ps1` 的 `[new]` 已更新到 583,680 / 新 sha，`-Check` 六件全绿。
## v5.9.8（2026-12-13）瞬时收益 ≠ 留存收益：页脚同时报两个数；修掉宽字符 `%s` 拼串

**一、问题（用真数据发现的）**

- 5.9.7 页脚 `上一轮 · 救回 1009 MB`，而同一行动作账是 `avail0=1508, avail1=1699` —— 75 秒窗口关掉时净留存只有 **191 MB**。
- `mb` 记的是脚本收尾那一拍的可用增量（页被搬走、还没被重新读回），`avail1-avail0` 才是窗口口径的留存。两个数都是真值，但只写前者，等于告诉用户"救了 1 GB"，一分钟后只剩 191 MB。
- 这不是第一次"口径问题"：5.9.4 之前把"快车道 0.2 秒"和"脚本 2 分钟"混在一起记，也是同一类错误——**同一个数字换了测量时刻，含义就变了**。

**二、改法**

- `nm_panel.cpp` 页脚：窗口已跑满（`avail1>0`）写 `瞬时 X · 净 Y MB`；未跑满时退回 `救回 X MB`，不估算。
- 拼串 bug：第一版 `swprintf(L"瞬时 %s · 净 %s MB", Mm(x).c_str(), Mm(net).c_str())`，mingw 按 MS CRT 语义把 `%s` 当**窄串**，`wchar_t*` 被当 `char*` 读，只取第一个字符的低字节 —— `1009` 打成 `1`、`191` 也打成 `1`，页脚显示"瞬时 1 · 净 1 MB"。改为 `std::wstring` 相加。这条不崩不报警，只有截图放大两倍才看见。

**三、验证**

- `diag\v598_panel.png`（840×630）：标题 `5.9.8`、`可用 1827 MB · 待机 1039 MB · CPU 95% · 温度 48℃`。
- `diag\v598_footer.png`（页脚 2 倍放大逐字）：`上一轮 · 瞬时 1009 · 净 191 MB · CPU 78→76 · 峰 95`；右侧 `GDI 38` / `打开 diag` 未被挤压，560 宽不换行。
- `-Wall -Wextra` 五个单元仍为 0（面板新代码首轮一条 `-Wunused-variable`，当场删）。
- 端到端跑通的那一跑（14:11）本身也是 5.9.7 安全闸的回归证明：`post 1005 → optimize task started: state written → optimize task done: result rewritten`，账本新增一行 `1797141156,1797141231,clean,optimize,1508,1032,1699,593,78,76,95,1,1009,75`。

**四、版本与包**

- `NM_VER_STR` → **5.9.8**；`NotchMon.exe` **580,608 B**（sha `F801E50BDBBB4BBF7D677DAB3E43E816F62CED5DB61C9D32579E061291A14189`）。
- `dist\NotchMon-5.9.8-setup.exe` **922,112 B**（sha `92584BDF3A15C120A300B54572C831DDB70AA5B32D3A8441CD842BD537953F73`）、`-portable.zip` **376,534 B**（sha `62D1B3E8ED0A343318E99DF58FF75842E2C66BAD854C034C75ED36AE950A8EC5`）。
- `src\backup\new\` 六件已同步，`restore.ps1 -Check` 的 `[new]` 六件全绿。

## v5.9.7（2026-12-13）安全从约定变成不变量；进程退出留证

**一、为什么还要动安全这条线**

- 5.9.3 立的规矩是"脚本里永远不许出现停/重启系统服务的语句"，靠 `-SelfCheck` 人工跑。可它证的是"提交那一刻干净"，证不了第二天被谁改过——那次事故本身就是一次"看起来无害"的改动引起的（`Stop-Service Audiosrv -Force` 无超时，音频设备被独占流占着 → `STOP_PENDING` → 整机没声音）。
- 5.9.6 又发现一个同类漏洞：`schtasks /run` 对僵尸任务回 `SUCCESS`，说明"相信我拉起来了"这类判断都不可靠。两件事指向同一条工程结论：**约定必须变成每次动手前机器自己判的不变量**。

**二、实现**

- `StripPowCode()`：逐字符剥掉注释（`#` 之后）与字符串（单/双引号内，含转义状态），只留"会被执行的代码"，并统一转小写。剥字符串不是讲究，是必需：`Invoke-SelfCheck` 里那句 `-match '^\s*Stop-Service\b'` 就在字符串里，不剥会把自己误判成违规、把功能永久锁死。
- `ScriptHasBan()`：`CreateFileW` 读整个脚本（上限 256 KB），按行扫；整行注释跳过；命中 `stop-service / restart-service / set-service / sc stop / sc.exe stop / net stop` 即返回 true 并写 `line N: token`。文件不存在 → 不算违规；**存在但读不到 → 按不安全处理**（不猜）。
- `ScriptGateOK()`：`Optimize.ps1` 与 `IdleScan.ps1` 两个都过（IdleScan 是被 dot-source 进来的，只扫主脚本等于没扫）。命中即 `UiLog("optimize refused: banned statement (…)")` 并返回 false。
- 两个入口都挂：`DoOptimizeDeep()` 在投递计划任务之前、`StartScriptDirect()` 在拉起进程之前。后者是"任务失效回退"走的路，不挂就等于留了一个后门。
- `--gate` 调试口：不开窗、不碰托盘、不碰单实例，直接 `printf` 结论，退出码 0/2。闸门必须能被单独验收。

**三、退出留证**

- 13:26 那个实例"悄悄没了"：`ui.log` 停在半句、`guard.log` 断在 13:29、`Get-WinEvent` 干净。没有崩溃记录也没有退出记录，于是"到底谁杀掉的"无法回答。
- 现在消息循环之后第一行：`UiLog("ui: exit (msg=0x%04X quitcode=%d last msg=0x%04X beat=%ld)")`。`msg.message` 此时是 `WM_QUIT(0x0012)`，`wParam` 是退出码，`g_uiMsg`/`g_uiBeat` 是最后一条消息与心跳数。
- 验收：临时实例（`diag\nm_exittest.exe`，独立工作目录）`PostMessage(NotchMonMsg, WM_COMMAND 1003)` → 日志 `quit by tray` → `ui: exit (msg=0x0012 quitcode=0 last msg=0x0111 beat=575)` → `idle thread: stopped`。

**四、验证**

- 闸门端到端：`--gate` 基线 `PASS`(rc=0)；`Optimize.ps1` 末尾追加 `Stop-Service -Name Audiosrv -Force` → `REFUSED`(rc=2)、`ui.log` 记 `line 935: stop-service, script #0`；还原脚本（sha `ED0F5DDB…CCABC7AA` 逐字节一致）→ `PASS`(rc=0)。
- `-Wall -Wextra` 五个编译单元仍为 0 告警（新代码首轮就带了一条 `-Wunused-parameter`，当场修掉：改用 `snprintf(why, cap, …)` 让 `cap` 真正参与）。
- 静置 60 秒：`ui.log` 零新增；`NotchMon` CPU 0.75 s / 60 s（≈1.2% 单核）；`NotchMonSens` 共享内存 `temp=47/48`、`stamp` 每秒前进。
- 现场一条副作用记录：`NotchMonSens` 在 13:29–13:51 之间自己退出了（任务 `Status: Ready`、进程不在），`schtasks /run` 拉起后温度立刻恢复。面板对这种情形本来就有"通道断开"状态，不属于本轮改动引入的问题，记在这里以便下次遇到时直接查这一条。

**五、版本与包**

- `NM_VER_STR` → **5.9.7**；`NotchMon.exe` **580,096 B**（sha `A722E30627FED00F0BE6E17D3C46055F95791C151725A507CEE57BFA119EDF1E`）；`NotchMonSens.exe` 43,008 B（sha `6F50692A…29146C80`）、`NotchMonGuard.exe` 44,032 B（sha `5F9E384B…5DCA1634`）、`Optimize.ps1` 47,989 B（sha `ED0F5DDB…CCABC7AA`）、`IdleScan.ps1` 34,376 B、`nm.exe` 27,136 B。
- `dist\NotchMon-5.9.7-setup.exe` **919,552 B**（sha `327B927F998E7806CA4C85C285F1AA3CC8A2B2D15819C49E89BFFA540957C541`）、`-portable.zip` **375,580 B**（sha `EE86EC4B790067D45C8CA70412AD3D02BDCDE18BB090B19266965C6184B5B7FD`）。
- `src\backup\new\` 六件已同步，`restore.ps1 -Check` 的 `[new]` 六件全绿、盘上六件"是这一套"。

## v5.9.6（2026-12-13）账本不撒谎：任务路径真落账、投递≠真跑、重启自愈、告警清零

**一、`ver=optimize` 一直为空的结构性原因（读码 + 实跑确认）**

- `DoOptimizeDeep` 在"最高权限计划任务"分支 `schtasks /run` 回 0 之后直接 `return`：不设 `g_proc`、不落 `g_optBaseMB`、不 `ExpActBegin`。因为这个分支拉起的 powershell 不是我们的子进程，拿不到句柄，所以走路时"以为没开始"，账本一行不写。
- 修法：新增 `g_optViaTask / g_optTaskAt / g_optResStamp / g_optHasStamp`；投递前记基线（可用 MB + 待机/零页）、`OptBaseSnap()`、`ExpActBegin("clean","optimize",…)`、记 `optimize_result.txt` 的 FILETIME、`g_optViaTask=true`；把记账算式抽成 `FinishOptimizeAccounting(const wchar_t*)`，由 `g_proc` 收尾块与任务心跳两处共用。

**二、真正的卡点：`schtasks /run` 对僵尸任务照样回 SUCCESS**

- 现场：`Get-ScheduledTaskInfo NotchMonOptimize` 返回 `LastRunTime=12/13 10:53:53`、`LastTaskResult=4294967295`（仍在 Running）。这就是 12-13 10:53 音频事故那一轮留下的僵尸实例。`schtasks /run` 只打印 `INFO: … is currently running`，脚本没启动，`optimize.log` 无新行。界面却以为已开跑，干等 15 分钟超时。
- 三层修法：① 每次深优投递前 `KillTaskInstance()`（`schtasks /end`，等 1500 ms）；② `Optimize.ps1` 加**活体信号** `optimize_state.txt`（`phase|时间|PID`），自检分支之后写 `start`、收尾前写 `done`；界面用 `OptStateFresh()` 看时间戳是否变新；③ 心跳里 `!g_optStarted && el>30` 判"根本没跑" → `KillTaskInstance()` + `ExpActAbort()` 撤掉空行 + `StartScriptDirect()` 直跑（原直跑块抽成函数，与任务路径共用同一套基线口径）。
- `-SelfCheck` 不再动 state 文件（回归验证：`SELF-CHECK PASS`、rc=0）。

**三、账本三处结构性薄弱点**

- 归属错配：`ExpActEndImpl` 原来只"填最后一条 ok<0 的行"，进程重启后新一跑的结论会写到上一跑头上。加 `s_actT0`（Begin 记自己那行 t0），End 时 `_atoi64(c[0]) != s_actT0` 直接返回 0；Abort 清 `s_actT0`。
- 撤行：新增 `ExpActAbort()`，只撤最后一行且必须 `ok<0`——"任务没起来改走直跑"不该留永远填不上的空行。
- 启动自愈：新增 `ExpActSweepStale(int minAgeSec)`，只碰"t1 已回填、ok 仍 -1、已过 minAge"的行，判据与 `FinishOptimizeAccounting` 一致（可用增量 ≥100 MB 才算真救）；`wWinMain` 里 `LabInit()` 之后 `ExpActSweepStale(60)` 并 `UiLog("actions: swept %d stale row(s) at startup")`。实测：塞一行 `1000→1200 MB`，重启后变成 `ok=1 mb=200`，日志出现 `swept 1 stale row(s)`；随后用 `diag\actions_pre_sweep.bak` 回滚。

**四、界面线程与温度口径**

- `KillTaskInstance()` 与 `/run` 都在 UI 线程同步等待，两次叠加实测冻面板 5–10 s（`ui stall: 2047 ms`）。三处等待 5000 → **1500 ms**。
- 温度只剩一个口径：删掉 `ReadSens()` 里的 `TempRingPush`（HWiNFO 接管后那条环不再推进），改在 1 Hz 心跳 `w==1` 里 `HwEnsure(); HwPoll();` 之后 `TempDisplay()` 入环；`Panel2Pull` 的温度同口径。实测共享内存连读 12 次 `48/47/47/48/48/49/47/47/47/48/48/47`，`stamp` 每 1–2 秒前进 → **真值、在动**，HWiNFO 未开时走 MSR。

**五、面板可见**

- 专业页账本卡加两行：`动作 CPU 前→后 · 峰`、`动作内存 可用 前→后 · 待机 前→后`（读 `actions.csv` 末行，`P_LEDGER_H` 176 → 220）。
- 简版页脚把"真救/回弹"换成 `CPU 98→100 · 峰 100`（560 宽下前者必然挤爆，而 CPU 才是用户要看的数）。

**六、告警清零（42 → 0）**

- `-Wmisleading-indentation`（单行双 if 全部拆行）、`-Wcast-function-type`（`FARPROC` 强转改 `(T)(void*)`，面板/主程序/传感器 4 处/守护 1 处）、`-Wmissing-field-initializers`（`static MemLedger g_led = {}`）、`-Wunused-function` / `-Wunused-variable`（新增 `NM_MAYBE_UNUSED`，标 `g_shotMode`/`g_fadeAt`/`g_selftest`/`FadeOverlay`/`SaveBmp`/`Ratio`/`Con`；`g_tuneInit` 零引用直接删）、局部 `hi2`/`lo2` 各删一处、`-Wunused-parameter` 加 `(void)elevated;`、`-Wsign-compare` 强转。五个编译单元 `-Wall -Wextra` 全绿。

**七、验证**

- 任务路径端到端：`data\actions.csv` 首条 `ver=optimize` 完整行 `1797138014,1797138089,clean,optimize,3108,2425,3269,2852,98,100,100,1,111,75`；`diag\ui.log` 三行对应 `optimize via task` → `optimize task started: state written` → `optimize task done: result rewritten`。
- 面板实拍 `diag\v596_simple.png`（840×630，`CPU 93%`、页脚 `救回 111 MB · CPU 98→100 · 峰 100`）、`diag\v596_pro.png`（2100×1290，账本两行动作账、`真救 111`）、`diag\v596_temp_load.png`（温度格 `47℃ 封装`）。
- 触发手法：`NotchMon` 必须由本地 shell 以**中等权限**启动（计划任务拉起的是 High 完整性级别，我们的 Medium PowerShell `PostMessage` 打不通）；`PostMessage(msgHwnd, 0x0111, 1005, 0)`；`NotchMonMsg` 是 `WS_POPUP` 顶层窗，`FindWindow` 跨完整性级别返回 0，要用 `EnumWindows + GetWindowThreadProcessId`。
- 版本与包：`NM_VER_STR` → **5.9.6**；`NotchMon.exe` 577,024 B（sha `94CCFA92…20A3216A`）；`NotchMonSens.exe` 43,008 B（sha `6F50692A…29146C80`）、`NotchMonGuard.exe` 44,032 B（sha `5F9E384B…5DCA1634`）、`Optimize.ps1` 47,989 B（sha `ED0F5DDB…CCABC7AA`）、`IdleScan.ps1` 34,376 B（sha `30AAB5F6…57B20738`）、`nm.exe` 27,136 B；`dist\NotchMon-5.9.6-setup.exe` **913,920 B**（sha `7CF2EE14F81B74D9D7758830308C2853D45D9851750315F60687CADDE69824FE`）、`-portable.zip` **373,077 B**（sha `5DECE4E944B0139ED8ADC28295E0A6997B948DF727E949F7A2028222EDD2325C`）；5.9.5 两包已删（旧包入库留档）。`src\backup\new\` 六件已同步，`restore.ps1 -Check` 的 `[new]` 全绿、盘上六件"是这一套"。
- 出包脚本跑时 `installer\Installer.cpp:12` 有一条 `UNICODE redefined`（命令行的 `-DUNICODE` 与源码里的 `#define UNICODE` 重复）——历史写法，不影响产物，未在 5.9.6 动（改安装器要重测 UAC 与卸载，不在"稳定性优先"的窗口里）。


## 5.10.1（2026-12-13）M2：压力闸、配额、futile

- `Panel2Pull` 只 `LedgerKick()`，`g_refKick` CAS 单飞；`PdhInit/LedgerRefresh` 留在采集线程。
- `OptFastThread`：`StandbyLowMB()` 门槛 300 MB；`pressure = cpu≥85 && f1<1200` 时跳过收页；收页配额 `min(sb/4,512)` 下限 64，允许一个进程超标；日志新增 `purge_ms` 与 `pressure`。
- `FutileTick`：`ExpActLast` 结算后按 `hf1>=hf0` 计数，`ScenAvailLow` 同源的入场门槛按 `1+0.05n` 抬（封顶 1.2）；`data\futile.txt` 读写，启动 `FutileLoad`。
- 文案：`actWindowFull` 新字段，区分"待回填"与"采样缺失"。

## 5.10.0（2026-12-13）M1：账本换尺子

**一、动作账 19 列（追加式）**

- `ACT_HEADER` → `...,scen,fz0,fz1,hf_b,hf_a`；`ExpActBegin` 增 `fzMB` 参数（4 个调用点都传 `g_optBaseFz`）。
- `ExpActFinalizeImpl` 回填 `fz1`（窗口末最近一档的 `free`）、`hf_b`（t0−60…t0）、`hf_a`（t0+15…t0+75）；`fz0` 缺失时用 t0 前最近一档补。
- 回填/收尾/自愈全部改为字段级改写（`ActSet/ActSetInt/ActRowOf`），不再用 printf 重排。**修掉 5.9.9 的真 bug：回填格式串只有 14 个占位符，`scen` 被丢掉。**
- 表头迁移判据 `ActHeaderOld` 追 `hf_a`，并在迁移时把老数据行补 `-1` 到 19 列。

**二、params.json 自愈**

- `ParamReadInto / ParamJsonOk / ParamBoot`：校验 `param_version` + `mem` + 末尾 `}`；坏则读 `.bak` 并写回主文件、`GuardLog` 留一行；两份都坏才回落 ini。
- `ExpApply` 覆盖前把旧稿存 `params.json.bak`（仅当旧稿含 `param_version`）。

**三、文案与口径**

- `Optimize.ps1`：新增 `FzMB`（WMI `Win32_PerfRawData_PerfOS_Memory.FreeAndZeroPageListBytes`）；两处清待机记账改 fz 差，日志与结果行同步改词。
- `nm_panel.cpp` 页脚：`腾出 ±X MB · 缺页 A→B/s（降 C% / 未降）`。

**四、验证**

- 三单元 `-Wall -Wextra` 全空；`NotchMon.new.exe` 588,800 B，sha `13A065BBFC12157D527E17D292D09FFEC8DEC45A2C329006902287517F0280C7`。
- 离线单测 `diag\acttest_root\acttest.exe`：老 15 列表 + 100 秒前旧行 → 回填后行 `...,office,200,720,1900,800`，表头 19 列；新开行 19 列齐全。
- 自愈实测：`params.json` 写成 `{"param_version":"p0",` → 重启后 `diag\guard.log`：`17:53:53 配置 | params.json 损坏或缺失，已从 .bak 恢复`；恢复件与 `.bak` 同哈希 `78703F4AEC30D3A41E70E7910DAAF4A2681CE1183BFD0999B2CE67F2EE20AC99`。
- 部署：PID 26044，`Responding=True`；`src\backup\new\NotchMon.exe` 已同步。
- 待补：真实点击一次的端到端行（fz/hf 四数）与页脚截图。

## 5.10.5（2026-12-14）工程收口：界面零系统调用补完 + 动作账联合判定

**目标**：把 5.10.4 交接清单里的残余界面线程调用全部收口，并修复 burn2 基线暴露的刘海条绕闸问题；动作账 `ok` 改为 FZ+硬缺页联合判定。

**一、改了什么**

1. 深度扫描两个入口（托盘 `DoOptimizeDeep` / 面板 `PanelOptRun`）合并为 IoThread 后台任务 `DeepStartIo`：脚本存在性、`ScriptGateOK`（当次重读，不吃缓存）、`KillTaskInstance`、`schtasks /run`+1.5 s 等待、直跑回退全部离开界面线程；界面只收 `WM_NM_DEEPDONE`（接管 `g_proc`/任务状态/错误气泡）。30 秒活体回退同样走后台直跑。无后台线程时拒绝，不回退界面同步。
2. `Panel2Pull` 只读发布值：DPC/队列缓存（`LedgerRefresh` 唯一现采发布 `g_dpc10Cache/g_queueCache`）、情境缓存（`g_scenPub` + `ScenView()`，面板不再触发 `ScenNow` 的前台进程查询）、权限/自启动/全屏缓存（采样线程刷新）、ledger 兜底 `LegacyCache`、任务时间戳 `OptFileStamps`、实验台快照（IoThread 本地计算后整块发布 `g_labView*`，界面零 CSV 读取）。面板常驻 `shots\paint.log` 与鼠标日志删除（只留 `NM_PANEL_TOOL` 工具构建）。
3. `LabInit`/启动自愈从界面线程移入 `IoThreadProc`；`LabTickIo` 5 秒节流。托盘菜单深度入口去掉重复动画。
4. 刘海条 `PushLayer` 纳入 `BlitSkip/BlitResume` 共用压力闸；burn2 复测发现"压力下只摆位置"仍会 `slow cardpaint 2156 ms（draw=2141）`，改为压力下整帧不画（`CardPaint`/`Refresh` 入口即返回，`g_cardDirty` 恢复后补帧）；`AnimStep/AnimHover/NoteApply` 压力下跳过。
5. 情境退出加 3 拍确认（`s_calmHits`），59/60% 单拍不再翻转参数；日志 CPU 改 `%.1f%%` 消除取整遮蔽。
6. 动作账：新动作 `mb` = 动作结束瞬时 FZ 增量（`OptFzNow()` 新鲜度判据，无效回退可用差）；`ok` 由 `ExpActFinalizeImpl` 联合判定（`mb≥100 && hf_b>hf_a`，缺数据不判成功）；`ExpActSweepStale` 同口径；`ledger.csv` 待回填行 `ok=-1`，不提前写成功。历史已收尾行不重算。
7. `samples.csv` 追加第 9 列 `scen`（`SamplesSchema` 迁移旧行补 `-`，断言 9 列）；`ExpSample` 多收 `ScenTagCached()`。图 3 六特征已在卷二 §10.7 钉死，旧采样无情境不反推 office。
8. 结果卡补 CPU 行（`g_cCpu`）：从 `ActLastCache` 取同 `t0`（±300 s 窗口）动作行，未回填写"75 秒窗待回填"；回填完成由 IoThread `WM_NM_CARDIO wParam=1` 补帧，不重写回执。
9. 结果卡绘制五段探针 `slow cardpaint（begin/draw/finish/workarea/blit）`；`deep queued/refused` 显式日志（空 toast 不再是唯一线索）。

**二、新踩的坑**

- `Tee-Object` 在 PS 5.1 没有 `-Encoding` 参数（`-Encoding` 是 `Out-File` 的）；压测记录用默认 UTF-16 落盘后需显式转 UTF-8 才能被文本工具读。
- 压力下 `SetWindowPos` "只摆位置"也会等窗口管理器（`slow cardrun 10593`）；"画完不推"仍不够（`slow cardpaint 2156`，draw 段 2141）——压力闸必须在**本地绘制之前**就返回，不能只在推帧前。
- Medium→High 的 `PostMessage` 被 UIPI 拦截（`POST_DEEP=-1`），与既有坑一致；Medium 同根实例可送达（`POST_DEEP=1`）。
- 计划任务 `NotchMonUI` 在进程被杀后会自动重启新实例（LastResult 0x41301）；部署排空要 `schtasks /end` + 长轮询，不能只 `Stop-Process`。

**三、怎么验证**

- 三单元 `-Wall -Wextra` 零输出；最终件 639,488 B / SHA-256 `8F56400E8030B368C69BCF51B635B50F69C1BF13B4E64F31FF982920AF0EC1C8`；`/status` 首行 `NotchMon 5.10.5 · 任务栏 · 提权`；`restore.ps1 -Check` `[new]` 全绿。
- burn2 对照：5.10.4 基线 50/55（`diag\burn2-5104-baseline-20261213.txt`）→ 5.10.5 最终 **55/55 True**、界面侧零慢行（`diag\burn2-5105-final-20261214.txt`、`diag\ui.log`）；中间两轮 54/55 与 55/55 但有 `slow cardpaint` 的证据保留在 `diag\burn2-5105-20261213.txt` / `-r2-`。
- 离线：`--gate` PASS(rc=0) / 禁句 REFUSED(rc=2)；`diag\acttest.cpp` 联合判定断言 PASS（hf 下降→ok=1，hf 上升→ok=0）+ samples 9 列迁移断言 PASS。
- 深度扫描：压力闸拒绝实测 `deep refused: pressure ema=96 inst=100.0`（Responding=True、无残留行）；完整任务启动 **NOT RUN**（机器长期 EMA≥90%，闸门按设计拒绝；复现命令见卷二 §15.3）。
- M3：图 2 新口径 n=59（`data\m3\fig2-pareto.png`）；图 3 NOT DRAWN（规格已钉、等 scen 列积累）。

**四、怎么回滚**

- 部署件回滚：`powershell -File src\backup\restore.ps1 -To new` 前先 `schtasks /end /tn NotchMonUI` 并排空进程；5.10.4 版本回源码回 `git checkout 9fb7b12 -- src/ tools/`。
- 数据不回滚：`actions.csv` 新行的联合口径只影响 5.10.5 之后的新动作；`samples.csv` 第 9 列迁移把旧行补 `-`，图 3 分母不会伪造。

## 5.10.6（2026-12-14）修复实验台动作账导出

- **目标**：导出的 `actions.csv` 与 `bundle.json.actions_csv` 必须对应 `data\actions.csv` 的动作账 schema，拒绝错误数据源造成的静默误导。
- **改动**：`ExpExport` 读取一次动作表，校验当前 19 列表头与每条数据行列数，再将同一份内容写入独立 CSV 和 bundle。缺失或空表生成当前表头。旧版 14/15 列表明确返回 schema 错误，导出目录创建前拒绝；界面显示账本格式异常。导出任一文件写入失败会删除本轮已生成文件和目录。同一秒重复导出时目录追加序号。
- **决定与取舍**：导出不改写源账本。旧版表需先经一次新动作触发既有迁移，再导出。动作表损坏时拒绝导出，避免生成列名与数据错位的文件。
- **任务栏可见性**：压力期间跳过绘制或窗口遮挡检查时写出限频状态日志；压力解除后强制请求重绘，避免因为期间的 WM_PAINT 已被消费而一直留在旧帧。采样快照超过 3 秒时显示数据延迟文案。压力期间仍可能保留上一帧，这是避免同步窗口绘制长时间阻塞界面的取舍。
- **实验台曲线**：图表副标题显示最新曲线样本距今时间，区分策略应用时间与采样时间。曲线仍只绘最近 96 档。
- **专业面板切页**：淡入只作用于内容区，但窗口尺寸变化时标题区和页脚也要从新页缓存重画；补齐淡入帧的非内容区域，避免旧简版标题残留在专业页顶部，形成视觉重影。
- **安装器版本**：`build-release.ps1` 从 `nm_status.h` 读取版本，并把相同宏传给安装器；当前开发版本为 5.10.6，修复注册表卸载项与确认文案仍报 5.8.2。
- **验证**：三个 UI 编译单元分别以 `-O2 -Wall -Wextra -mwindows -municode -finput-charset=UTF-8 -c` 编译，输出为空；完整 UI 三单元链接成功；本地 `diag\acttest.cpp` 隔离回归程序通过，验证 CSV 与源动作表一致、bundle 含 19 列动作表头、不会误用 5 列 ledger，错误 schema 返回 `-1` 且不生成导出目录。`git diff --check` 通过。没有部署。
- **本轮验证补充**：主程序、面板和导出单元分别 `-Wall -Wextra` 编译零输出；三单元完整链接成功。面板工具编译后 `--selftest` 全部通过。安装器使用发布脚本相同的 `APPVERSION` 定义参数编译成功，保留已有 `UNICODE redefined` 与未使用函数警告。版本号宏传递已验证，发布包未重建。
- **回滚**：代码回滚恢复本节所列源码、构建脚本与文档；不需要回滚运行数据或部署件。当前安装目录仍运行已发布的 5.10.5，本次没有覆盖运行件或安装包。

## 5.10.6（2026-12-14）恢复并发状态刷新

- **现象**：管理面板“在算”始终显示 0，并发提示没有执行。
- **根因**：`AgentTick()` 只由窗口 timer 4 调用，但启动时未创建 timer 4。采样迁移到工作线程后，旧 timer 的创建调用一并消失，调用分支和逻辑仍留在代码中。
- **改动**：恢复 10 秒 timer 4，仅驱动并发状态刷新与提示。快照侧用 `InterlockedCompareExchange` 读取活动进程数，避免与 UI 线程写入竞争。
- **决定与取舍**：保持 agent 判据与采样周期不变；启动初期在下一次 timer 到期前面板仍显示 0。没有在此提交中部署到正在运行的实例。
- **验证**：完整 UI 三单元链接成功，三个单元分别以 `-O2 -Wall -Wextra` 编译且零输出；`restore.ps1 -Check` 用于核对源码基线与备份。运行时并发触发尚未实测。新 `NotchMon.exe` 为 645,120 B，SHA-256 `7E8C7E8D1D0D0147B5FFBA515601429336CEB631B42218247A3571B7E3050C52`。
- **回滚**：还原本节源代码、`restore.ps1`、`src/backup/new/NotchMon.exe` 与主目录构建产物；无需回滚用户数据。
- **发布补充验证（2026-12-14）**：计划任务启动 5.10.6 后，`NotchMon.exe /status --json` 返回 `source=snapshot`、年龄 46–312 ms、`ui_running=true`、`elevated=true`、`temp_source=sens`；`nm.exe status --json` 同样读取快照。`guard.log` 有本次进程 `agent | 首拍`，计时器链路已实跑，但该拍识别到在算=0，正数面板值未单独验收。`nm.exe` 重新编译为 27,136 B / SHA-256 `C01FD051D303921769347EB37BC587B63C722E74325807D2BBF3B8D9EFF8890B`，任务栏可见性补丁后的 `NotchMon.exe` 为 645,120 B / SHA-256 `7E8C7E8D1D0D0147B5FFBA515601429336CEB631B42218247A3571B7E3050C52`，并同步 `src/backup/new/` 与 restore 指纹。完整安装包 996,352 B / SHA-256 `B14F9F9211478F0B0095711CA9A701B48506282EE8BDCEC2EEDB9CE8E6AEA504`，portable 412,537 B / SHA-256 `B34B95D636AD35B29F683C6C60C751824E9A1E9033D8587BD91986BD1B27ABD9`。运行时当前为 5.10.6；随后纳入的任务栏补丁同步更新 exe 与备份指纹。

## 5.10.7（2026-12-14）修复面板切页与实验台记录

- **现象**：切换专业面板出现卡顿或视觉重影；实验台曲线延迟约一分钟，且不展示最近优化记录与应用时间。面板快车道请求在忙碌或冷却拒绝时仍回报成功。
- **改动**：页面切换合并尺寸与内容更新，保留同一 HWND；修正 GDI 位图销毁顺序；专业面板按工作区适配高 DPI。动作账的最近三条通过 IoThread 快照发布，实验台显示路径、联合判据、FZ 与硬缺页数据。曲线并入未落盘的采样缓冲，并为该缓冲加锁。优化入口仅在线程确实启动时报告已接受。
- **决定与取舍**：切页取消淡入中间帧以避免旧内容短暂残留。策略库更新时间通过文件属性读取，调用受限在 5 秒节流的 IoThread 路径。真实优化效果仍由动作账指标判定，不以面板提示代替。
- **验证**：三个 UI 单元 `-O2 -Wall -Wextra` 编译零输出；完整三单元链接成功。面板自测连续 20 次复用同一 HWND、单帧绘制且 GDI 25→25；96/120/144/192 DPI 通过。隔离实验台测试覆盖旧列、待写样本、曲线、最新采样重启恢复与策略时间；动作账联合判据回归通过。部署后真人点击和真实优化端到端尚未验证。
- **回滚**：从 Git 还原本节涉及的源码与文档；本地部署文件由 `src/backup/restore.ps1 -To new` 恢复本轮同步的 5.10.7 版本。用户数据不需回滚。
- **部署补充验证（2026-12-14）**：`NotchMonUI` 任务重启后进程 `Responding=True`；`NotchMon.exe /status --json` 与 `nm.exe status --json` 均返回 `source=snapshot`、`version=5.10.7`、`show=taskbar`、`elevated=true`，快照年龄低于 1 秒，温度来源 `sens`。机器 CPU 满载时 `pages_in_per_sec=-1`，保留无效值语义。正式件 `NotchMon.exe` 649,728 B / SHA-256 `4B276F64DF97DCA16AC191026138AA12DA2EDA9A963DB1BD1AB789FCE4374546`；`nm.exe` 27,136 B / SHA-256 `C2950918627842836B75AD7D341C5D28C287465E07B7A58F25FDB51E9B1C9AE5`。`restore.ps1 -Check` 六件全绿。未触发真实清理优化，因此新动作端到端入账仍待真人点击验收。

## 5.10.8（2026-12-14）校正实验台数据新鲜度与缺页有效性

- **目标**：让实验台区分持续采样与事件型动作/策略记录，并避免把未知硬缺页读数算作零。
- **实现**：采样落盘将无效硬缺页率保存为 `-1`；策略评估只平均非负硬缺页样本，30 分钟结算时有效基准/当前样本各少于 30 档即标记数据不足。`ExpList()` 的评估缓存每 5 秒刷新，并把最多 6 条待落盘样本与 CSV 合并后按时间排序，避免文件大小未变时界面仍沿用旧评估。实验台分别显示档案更新时间、最新样本年龄、最近优化动作时间、最近策略应用时间；无动作时明确显示“暂无优化动作”。
- **决定与取舍**：不合成动作或策略事件；事件账只有对应动作发生才前进。策略结论保留固定 30 分钟观测窗。“Agent 模式”更名“并发提示”，因为实现只按系统队列和活跃大进程数提示并降低采样优先级，不识别 Agent 软件。真实 UI 树观察因桌面技能私有文件 DACL 拒绝且原生窗口通道不可用，未完成。
- **验证**：三个 UI 编译单元分别以 `-O2 -Wall -Wextra` 编译无告警；`diag\labfreshness.cpp` 在临时数据根目录通过末档仍在缓冲、未知硬缺页被排除的回归；面板 `--selftest` 通过（20 次切页、GDI 25→25）；`restore.ps1 -Check` 通过，当前安装件仍为 5.10.7。没有部署，也未触发真实优化。真实运行面板观察受桌面通道权限阻挡。
- **回滚**：从 Git 还原 `src/NotchMon.cpp`、`src/nm_exp.cpp`、`src/nm_exp.h`、`src/nm_panel.cpp`、`src/nm_panel.h` 与本节。
- **功能审计补充**：`docs/产品审计处置表.md` 列出逐功能保留/收敛建议与待验收项。自动守护和自动候选派生建议后续收窄，本提交没有改变这两项的当前运行行为。

## 2026-12-14 · 审计记录：纠正架构基线并补齐 Windows 内存证据

- **目标**：按当前源码与本机运行状态重新审视线程预算、实验台数据语义及内存优化效果指标。
- **改动**：更新 ARCHITECTURE.md 中过期的线程原则、采样入口、体量基线和线程职责；补记两个缺少显式退出协议的长期线程。扩展 docs/产品审计处置表.md，列入 Microsoft 工作集/WPR/RAMMap 文档、桌面 thrashing 论文、Linux/Android 页面回灌论文、论坛症状样本及 ZeroHook 等开源项目，并记录证据边界。收益门槛要求测硬缺页、读盘、前台响应、回灌和无动作对照，不以回收 MB 作为成效。
- **决定与取舍**：本轮只改审计文档，没有删除功能、改变自动守护行为或运行会影响机器内存状态的清理测试。论文中的旧 Windows XP 和 Linux/Android 结果不外推为现代 Windows 产品收益。论坛与项目 README 只作问题线索。WPR Reference Set 会清空系统工作集并改变被测状态，不作为正常产品动作对照。
- **验证**：desktop-tree skill 的 doctor 只读检查 16 项通过、1 项可选 OCR 提醒、0 失败；NotchMon 窗口 UIA 观察因私有文件 DACL 返回 PERM_DENIED。nm.exe status --json 与 NotchMon.exe /status --json 分别读到版本 5.10.7 的同一共享快照，年龄约 625 ms 与 515 ms；samples.csv 修改时间 11:53:40。源码行数复核为 7,828 / 3,664 / 1,937。没有重建或部署二进制。restore.ps1 -Check 已通过，六件新版本均与备份匹配。
- **回滚**：仅回滚 ARCHITECTURE.md、docs/产品审计处置表.md 和本记录即可；没有运行数据、配置或二进制改动。

### 2026-12-14 · 验收流程提速与回归复跑

- **目标**：减少无关全量重跑，同时保留每类改动所需的覆盖。
- **改动**：ARCHITECTURE.md 增加按改动文件选择告警编译、隔离回归、面板自测、完整联编和发布验收的流程。独立检查可并行，隔离测试在临时目录运行，失败后先诊断启动方式再重跑对应步骤。
- **验证**：并行完成主单元与 nm_exp 单元 -Wall -Wextra 编译、面板工具构建及 selftest、动作账回归、实验台陈旧数据回归、restore.ps1 -Check 和 git diff --check。面板自测 20 次复用同窗，GDI 25→25。实验台回归初次编译漏传 -municode，链接器报缺 WinMain；补传 Unicode 入口参数后通过，测试程序在临时目录执行，输出 pending sample included, unknown hard-fault excluded。本轮没有完整链接或部署程序，因为源码无变化。
- **回滚**：回滚 ARCHITECTURE.md 的验收流程与本条记录即可；测试未改生产数据或运行程序。

### 2026-12-14 · 修复高负载下刘海与任务栏条同时显示

- **现场证据**：运行实例 PID 20260 的 NotchMon.ini 配置为 mode=taskbar，但 EnumWindows 同时观察到可见的 NotchMonBar 与 NotchMonTaskBar。ui.log 记录开机 show mode=1，并持续出现“visibility checks deferred under pressure”。UIA 读取因私有文件 DACL 返回 PERM_DENIED。两种形态的 CPU 文本都来自同一个 g_cpuEma，但刘海在压力闸期间跳过重绘，可能保留旧帧；任务栏有独立的 3 秒数据新鲜度提示。
- **根因与改动**：NoteApply() 原先在 CpuPressed() 时整体返回，因此任务栏形态启动或模式切换时，CPU 压力会阻止刘海隐藏，而任务栏仍会显示。现在隐藏优先执行，CPU 压力只延迟刘海显示/置顶。刘海 CPU 样本超过 3 秒时显示未知符号，避免旧数值被当作实时读数。
- **验证**：主程序单元 -Wall -Wextra 编译通过；完整 NotchMon.exe 联编通过；git diff --check 通过。当前运行实例仍是旧二进制，未自动结束或覆盖用户正在运行的程序，更新后的运行态需在后续正常重启时复核。
- **回滚**：回滚 src/NotchMon.cpp 本条改动即可恢复旧行为。

### 2026-12-14 · 用户要求暂停开发并换窗口交接

- 用户要求先停止新增开发，完整保存工程状态及下一位 AI 的提示词。已中断 thread_lifecycle_fix 子代理，停止后受跟踪源码无新增差异，没有部署或触发新的优化测试。
- 新增 docs/交接-2026-12-14.md，覆盖版本/构建/运行分离、哈希、提交、用户故障、实验台数据语义、线程生命周期、论文边界、测试覆盖、剩余门槛与代码地图。AGENTS.md、旧交接和旧重审提示词增加最新入口，避免沿用过期结论。
- 用户指定的提示词另存 D:/Wu/codex提示词/NotchMon-Windows内存工具-重构接手提示词-2026-12-14.md。该目录已有其他工程提示词，均未修改。外置提示词不在本仓库 Git 跟踪范围内，项目交接正文纳入本次提交。
- 只修正文档编码问题，移除 ARCHITECTURE.md 的意外 UTF-8 BOM，补末尾换行。没有改变程序行为或系统配置。
- 交接复核显示正式运行仍为 5.10.7、PID 20260、Responding=True，nm status 返回约 531 ms 的新鲜快照，guard.on=true。samples.csv 持续更新到 12:54:12。restore.ps1 -Check 六件通过。已核对旧 NotchMon.new.exe 与正式件哈希相同，新验证件在 diag/NotchMon.verify.exe，不能混用。
- 文档按当前文件与命令输出核对，git diff --check 通过。本轮仅交接，不重跑程序回归，不推送远端，不把未部署修复说成已在用户机器生效。完整产品目标未完成，按用户要求暂停，后续由新窗口继续。

## 5.10.9（2026-12-14）本机回收暂停与未知值传播

- **目标/改动**：系统级回收全入口暂停；守护开关/UI 显示暂停；数据不足的收益不再以 0 导出。
- **决定与取舍**：先保护本机前台响应，待用户体验后再验证；未部署安装包。
- **指纹**：NotchMon.exe 641,024 B / C26AA038768857A3FD655E51266595B03BA394E76A49BD179609DE4A4E1130A8。
- **验证**：候选完整联编；本轮部署后仅核对状态口，未跑测试或触发清理。
- **回滚**：restore.ps1 -To old；运行旧件前需先确保 UI/Sens 成对。
- **状态口指纹**：nm.exe 27,136 B / 784839E79F741A85A87F4904A7926FB45A97C859232539F48B41C078B2F4C856；UI 与 nm.exe 同编译 5.10.9 的 nm_status.h。

## 5.10.10 快速修正（2026-12-14）
设置暂停项点击留在设置层；只读动作结果收益改未知。构建完成并准备部署，体验回归待用户反馈。UI 66EB3DB7E936F8BEFC124C87C3698AFE349AD0BE00535A64391D5DEA037D281C；nm.exe 0A38146F7E2618C43637E725338921B1DDF24A273D9E45B14A08B61DE700B7B0。
## 2026-12-14 · 5.10.10 本机部署与卡顿处理

- **目标/文件**：面板复用窗口时不在任务栏鼠标释放链同步取数；记录慢面板调用。收益不足时沿 UI/Markdown/JSON 保持未知。快车道、深扫、守护和独立 PowerShell 清理入口默认封闭，避免绕过暂停。部署 NotchMon.exe、NotchMonGuard.exe、Optimize.ps1、IdleScan.ps1 并同步 src/backup/new/ 与 restore.ps1 指纹。
- **决定与取舍**：运行外观保持原样；先暂停系统级回收，等待本机前台响应配对证据。点 CPU 后是否恢复顺畅必须由实际点击确认，不把程序响应标志当作点击验收。
- **验证**：完整构建及隔离回归通过；restore.ps1 -Check 六项匹配；UI PID 18448 Responding=True。两个状态入口返回同一 5.10.10 新鲜快照、任务栏模式、提权与 sens 温度来源；guard 关闭。未做真人点击与清理动作测试。
- **回滚**：先退出 UI 并等镜像卸载，再用 src/backup/new/ 中本次同步件恢复；需要退到旧版本时使用 restore.ps1 -To old 并按 UI/Sens 配对要求操作。

## 5.10.11（2026-12-14）面板点击、收益语义与动作许可

- **目标/文件**：修复任务栏 CPU 点击打开面板时的同步工作；让未应用、观察中、数据不足、不可比与已结算收益保持真实语义；统一主程序和 Guard 的内存动作许可，并将安全暂停与用户关闭分开。改动 `src/nm_panel.cpp`、`src/NotchMon.cpp`、`src/nm_exp.cpp/.h`、`src/nm_status.h`、新增 `src/nm_safety.h`、Guard 与两份脚本及备份/状态指纹。
- **决定与取舍**：面板先出窗口再首读，常规数据刷新为 5 秒；实验台锁争用时取上次发布视图。该方案避免点击链等数据，但首次读数仍在 UI 消息线程执行一次，非完全异步。内存回收默认拒绝；脚本保留独立总闸以覆盖直接调用。未知收益用空/`null`，不伪造成 0。
- **新踩坑**：在共享状态结构末尾追加 `guardState` 后，映射头 `ver` 必须随每次快照写入更新；否则同一运行实例中的 `nm.exe` 仍会按旧 schema 读取并误把暂停报告为关闭。状态 schema 升为 3，旧版 CLI 安全退回现采。
- **验证**：四个 C++ 单元 `-Wall -Wextra` 零输出；完整 UI 联编 643,072 B；Guard、`nm.exe`、面板工具构建通过。面板 `--selftest` 全项通过；实验台隔离回归验证有效 -50%、近零硬缺页基准未知、窗口未满时差值未知；Guard/Optimize/IdleScan 独立入口拒绝回归、脚本解析与 BOM 检查通过。完整测试均未运行生产清理。
- **部署/验收边界**：验证构建位于 `diag/NotchMon-5.10.11.exe`；本轮用户已授权部署，真人 CPU 点击是否不再卡顿仍未验证；快照 CPU 99% 只是单次观察，根因未知。
- **回滚**：保留部署前 5.10.10 的运行文件副本；部署后如需回滚，停止 UI 并确认进程退出，再恢复该副本。状态客户端若不支持 schema 3 会自动退回现采。

### 2026-12-14 · v5.10.12 · 修正动作收益显示并部署

- **目标 / 文件**：解决动作收益出现伪零或陈旧值；调整 src/nm_panel.cpp、src/nm_exp.cpp、src/nm_exp.h 的面板与策略评价字段，src/nm_status.h 版本号升至 5.10.12；同步 nm.exe、src/backup/new/ 与 src/backup/restore.ps1 指纹。
- **决定与取舍**：不可比时清空收益及有效标记；动作未结算或证据不足时保留未知，已测负差和零差如实显示。内存动作许可继续默认暂停。
- **新踩的坑**：交互自测能验证回调和绘制口径，但提权运行窗口不在 desktop-tree 的可见窗口列表中；工具无法替代真人点击验收。
- **验证**：三个 UI 单元 -Wall -Wextra 编译零输出；完整联编；面板 selftest 与隔离实验台回归通过，覆盖负收益、未知、未应用、不可比和 JSON 导出。两个状态入口都返回 5.10.12、新鲜 snapshot、任务栏模式、paused、sens；PID 17944 Responding=True；restore.ps1 -Check 六件全部与备份一致。
- **运行件 / 回滚**：UI 642,560 B SHA-256 450016819013C740D2F5FCDE78727729C0079292132AC9A1CCE0246E2334745F；nm 27,136 B SHA-256 AA65C7CAE1929C284B4A65C4AE9EC6536864F5386066E2DE961A1C6ADB01392E。当前正式件已部署；旧 UI 回滚副本为 diag/rollback-5.10.11-20261214.exe。未打包、提交或推送。

### 2026-12-14 · v5.10.13 · 低内存任务栏点击卡顿防护

- **目标 / 文件**：处理低可用内存时任务栏条仍在 UI 线程访问 Explorer，以及面板首开和 IO 缓存竞争导致点击/重绘等待。改 src/NotchMon.cpp、src/nm_panel.cpp、src/nm_status.h，更新 src/backup/new/ 与 restore.ps1 指纹。
- **决定与取舍**：任务栏健康拍复用 OptPressureGate，CPU 忙、可用内存低于 2,560 MB 或内存读数未知时暂缓 Explorer 窗口检查与布局，压力解除后恢复；暂停期间条上布局可能暂时不跟随任务栏变化。面板首帧交给消息循环自然绘制；LegacyCache / ProgGet 抢不到锁就返回未知/空进度，不让 UI 等 IoThread。首次真值读取仍在显示后的首个定时器回调中执行。
- **新踩的坑**：只按 CPU 保护任务栏窗口维护不够；低内存而 CPU 瞬时较低时，跨进程 Explorer 调用仍可能卡 UI。AvailPhysMB() 的 -1 必须按压力处理，不能当作宽裕。
- **验证**：三个 UI 单元 -Wall -Wextra 无警告，完整联编；面板 --selftest 全项通过（含首次打开不在点击调用链内 pull）；两个状态入口都返回 5.10.13、snapshot，UI Responding=True。部署时现场可用内存 2,156 MB，ui.log 记录 taskbar: visibility checks deferred (cpu=0 avail_mb=2181)；restore.ps1 -Check 六项全绿。随后用户在约 1,952 MB 可用内存时实际点击任务栏 CPU 区，反馈正常打开、没有未响应；本次点击无单独耗时日志，只能证明该次操作通过，不能据此认定所有低内存卡顿场景均解决或根因已确定。未制造压力。
- **运行件 / 回滚**：UI 642,048 B / E5C51ADE56B502C20992673BE9EDA20BDAF05AC520390BAC4FAAF624A03DE030；nm.exe 27,136 B / 1E271A9BB6D81B7EA1E6AF20A9A4F6869BF0C1D2EECD9D22203DE580AA43B9B3。回滚副本 diag/rollback-5.10.12-20261214.exe、diag/rollback-nm-5.10.12-20261214.exe。未打包、提交或推送。

### 2026-12-15 · v5.10.14 · 可信观测与后台生命周期，本机部署

- 目标：修正暂停时场景冻结、账本混读、陈旧未知值、暂停按钮错误承诺和线程退出资源顺序。改动 NotchMon.cpp、nm_panel.cpp、nm_status.h、新 nm_response.h；状态/场景/生命周期/回执及面板和动作隔离回归通过。
- 取舍：LedgerThread 唯一场景评估者；完整账本发布；schema 4 独立映射，UI/nm 同步。自身回执不冒充应用响应。内存、深扫、守护保持 fail-closed。
- 新坑：首次完整隔离退出 Idle 超 3 秒以 1460 结束，具体阶段未知；增加取消点/阶段、Idle 10 秒预算。同步查询不可取消；超时保留依赖并终止自身，可能丢缓冲样本。提权 PID Path 为空，首轮部署检查在停止/覆盖前安全拒绝；随后经任务 XML 确认执行路径。
- 验证：完整隔离三轮 96/232/26 ms；状态 8451、场景 71、回执 13；生命周期超时/释放/20 轮每 owner、handles 45→45；动作账、freshness、面板通过。部署 PID 22812，双接口 12 份 484–953 ms 快照、sens/paused，任务栏可见/刘海隐藏。真实前台因果收益及全部压力场景未证明。
- 正式指纹：NotchMon.exe 648704 B / DA358F83D6FFDA6E62598F5CF542217BD2AC4D69507843632EA0979F8A36948A; nm.exe 30720 B / 7EDED3E276BE7AFB3BD8BF83D86057FBED2B2F1531DB83E75E92885516F6ABF3。回滚目录 D:/Wu/NotchMon/diag/rollback-5.10.13-20261215-021927。未打包、提交、推送。

### 2026-12-15 · v5.10.15 · 去掉重复置顶唤醒，本机部署

- **目标 / 文件**：移除 150 ms 定时器对任务栏条层级的重复唤醒；改 `src/NotchMon.cpp`、`src/nm_status.h` 版本号，成对更新 UI/nm、备份和指纹。
- **决定与取舍**：健康拍保留每秒一次的 `TbRaise()`；其自身已有 1 秒限频，因此 150 ms 定时器重复唤醒不产生更快的有效检查。压力时层级检查仍受原门控。此改动减掉一个定时器，不承诺可测 CPU 收益。
- **新踩的坑**：提权进程停止后，3 秒检查仍短暂看到进程；按退出/镜像卸载状态确认后才覆盖，未发生写入中途覆盖。当前 shell 的 `wpr -start CPU -filemode` 报 0xc5585011（无法启用系统性能采样策略），未生成 ETL，不能从 WPR 得到热点结论。
- **验证**：三个 UI 单元 `-Wall -Wextra` 零告警；面板 selftest、场景 71、状态 638 与 12 JSON、回执 13、生命周期 45→45、可见性 48/18、隔离应用 3 轮通过（85/246/254 ms）。双状态入口部署后均返回 5.10.15、snapshot、sens、paused；Responding=True。
- **运行成本**：30 秒 0.99% 单核、10 秒 0.938% 单核；工作集样本 20.4→17.4→10.5 MB。CPU 仍高于 6.6 节 0.3% 门槛，不以短窗口或系统负载变化宣称通过。普通权限隔离插桩副本测得一次性 `PdhInit` 约 1.03–1.17 CPU 秒；UI 主线程约 62.5 ms / 22.2 秒（约 0.28% 单核）；其他线程时间多落在 15.6 ms 计时粒度，不能精确解释正式进程的 0.94%。不把一次性初始化当成稳态热点。
- **正式指纹 / 回滚**：UI 648,704 B / `C1A23FD026E3478F203CE8F37258898C326097D8DAE3711D2C43D53C1808E3D1`；nm 30,720 B / `1928B8A990C5F3904568AC3BE9DC8776EFC1A45B72EACDA5F1B623076AC4EC72`。5.10.14 配对回滚目录 `diag/rollback-5.10.14-20261215-025519`。未打包、提交或推送。

### 2026-12-15 · v5.10.16 · 新账本评估与暂停态降采样，本机部署

- **目标 / 文件**：避免同一份内存账本在 LedgerThread 2 秒循环中被重复算作守护连续命中；安全暂停时减少完整 PDH 账本刷新开销。修改 src/NotchMon.cpp、src/nm_status.h、tools/test-ledger-policy.py、场景测试断言及架构记录，并同步 UI/nm 备份与 restore 指纹。
- **决定与取舍**：场景观察保持 2 秒；5.10.16 将暂停账本到期触发点设为 5 秒、由 2 秒主循环检查，许可开启时仍为 2 秒。GuardStep 只消费新账本；缺失/过期会清空命中 streak。实测年龄到约 6.7 秒后，5.10.17 将暂停触发点提前至 3 秒。控制许可为关闭常量，因此没有启用系统动作。
- **验证**：账本策略 15 项、场景 71 项、状态 839 项与 12 组 JSON、生命周期句柄 45→45、回执 13 项通过；UI 三单元 -Wall -Wextra 零输出，UI/nm 完整构建成功。随后由 5.10.17 的 restore.ps1 -Check 复核六件全绿。
- **部署观察**：任务 NotchMonUI 启动 PID 22908，Responding=True；两个状态入口均返回 5.10.16、新鲜 snapshot、temp_source=sens、guard.state=paused。当前机器自然 CPU 负载约 83%、可用内存约 3.5 GB、硬缺页指标暂时未知；不能用该单点宣称 CPU 或前台体验改善。WPR 仍未取得 ETL。
- **正式指纹 / 回滚**：UI 648,704 B / 66E60EA88593F073445B43AF096731BABC8DD3D138C863DAF9AB34D9F25127F5；nm 30,720 B / 0E88CB9A1E3633A30E9039C5520A2D13274347FBEE6601B48ADF5D65FB5DC992。5.10.15 配对回滚目录 diag/rollback-5.10.15-20261215-1120。未打包、提交、推送。

### 2026-12-15 · v5.10.19 · 压力态任务栏条层级自愈，本机部署

- **目标 / 文件**：修复进程存活、任务栏模式正常但状态条被系统任务栏窗口压住后不恢复的问题。修改 src/NotchMon.cpp、src/nm_status.h、src/backup/new/NotchMon.exe、src/backup/new/nm.exe、src/backup/restore.ps1、README.md、ARCHITECTURE.md。
- **根因与取舍**：低内存/高 CPU 压力闸同时跳过 TbRaise；条窗仍 IsWindowVisible，故隐藏自愈不触发。压力态只对已存在、可见的 overlay 限频重申 HWND_TOPMOST，不遍历其他窗口、不访问 Explorer；TbEnsure/TbLayout/SysTaskbar 继续受保护。代价是置顶浮窗压在任务栏区域时可能短暂被盖。
- **验证**：离屏 Win32 重叠窗口抽取生产 TbCoveredBy/TbRaise 验证普通压力路径被门控、压力轻路径恢复遮挡；可见性回归 48 状态/18 切换；三个 UI 编译单元 -Wall -Wextra 零输出，UI/nm 完整构建成功。部署后真实 EnumWindows 与截图确认任务栏条可见。
- **运行件 / 指纹**：5.10.19 PID 28220 Responding=True；双状态入口均读取 5.10.19。UI 648,704 B / 01C43B128F16B49FAB325C73B1654619C9D1DC9165E5A7D5A91D1B84FDDE7B0D；nm 30,720 B / 3192ADF59BE507B57D3745E454F52AB5EC00BF56974560CDC16BCC656EA830C9；restore.ps1 -Check 六件通过，脚本 BOM EF BB BF。回滚副本 diag/rollback-5.10.18-before-5.10.19-20261215。
- **边界**：系统自然高负载时采样线程多次慢于 5 秒，状态快照曾陈旧；不能据此宣称 CPU 收益。托盘溢出、通知浮窗及面板边缘交互仍需自然使用观察。未打包、提交或推送。

### 2026-12-15 · v5.10.21 · 策略候选检查与噪声收敛，本机部署

- **目标 / 文件**：修正策略库“自动更新”被关闭的内存动作总闸挡住、并可能覆写当前 `params.json` 的问题；减少时间戳不同但策略相同的重复档案。修改 `src/NotchMon.cpp`、`src/nm_exp.cpp/.h`、`src/nm_panel.cpp`、`src/nm_status.h`、`tools/nm_probe.ps1`、实验台隔离自测、README、ARCHITECTURE 与系统闭环审计文档。
- **决定与取舍**：每周只检查硬件基线；场景新鲜且非重载、CPU 未繁忙、可用量高于当前阈值两倍、没有优化工作时才运行。候选模式只输出 `params_<ver>.json` 和 `probe_last_check.txt`；阈值已存在则不重复加档；不学习日常行为、不改生效参数、不自动应用，也不采集不参与参数决策的进程榜。检查脚本仍查询 CIM/WMI；隔离两次运行 9.4 秒和 5.1 秒，证明这是低频工作但不为零成本。
- **新踩的坑**：若只保存新策略文件，检查发现阈值未变时就没有新档案；程序重启后会再次判为到期。现在用 `probe_last_check.txt` 记录检查时间，并纳入实验台活动时间。
- **验证**：候选隔离试验首次写一份、第二次不重复，当前参数 sentinel 哈希不变；`ExpLastProbeAt`/`ExpProfilesUpdatedAt` 时间戳隔离断言通过。三个 UI 单元告警编译零输出；完整链接 UI 649,216 B；面板、实验台新鲜度/账本、场景、状态、回执、线程生命周期回归通过。WPR CPU 再次报 `0xc5585011`，无 ETL。
- **部署 / 观察**：旧实例退出且镜像卸载后替换，由 `NotchMonUI` 启动 PID 12644。双状态入口均为 5.10.21、新鲜 snapshot、`temp_source=sens`、`guard.state=paused`；任务栏条可见、刘海条隐藏；`restore.ps1 -Check` 六件匹配、BOM 正确。部署前 5.10.20 的 60 秒自然 CPU 为 1.14% 单核；部署后 5.10.21 首个 60.2 秒为 1.40%，随后两段 30 秒合计 1.09%。负载窗口不匹配，不能归因版本变化；均未达到 0.3% 门槛。
- **运行件 / 回滚**：UI 649,216 B / `633C8B5A4B822D8047FC383C4B71B02DBB0C6E451DD9EA3FC4A9D30632724CC0`；nm 30,720 B / `40A1D2720CC26782EC288F796C243277E8820A2C4730AD45C7EB6A36C7FA48FD`。部署前配对副本及 `restore.ps1` 保存在 `diag/rollback-5.10.20-before-5.10.21-20261215`。未打包、提交或推送。

### 2026-12-15 · v5.10.17 · 修正暂停账本检查延后，本机部署

- **目标 / 文件**：5.10.16 的 5 秒账本到期值由 2 秒主循环检查，实际新鲜度一度超过目标；把暂停态账本到期触发点提前至 3 秒，降低检查循环带来的延后。修改 src/NotchMon.cpp、src/nm_status.h、账本策略测试与架构/README 记录。
- **决定与取舍**：账本许可关闭时 3 秒触发、每 2 秒检查；许可开启时保持 2 秒。此门槛让常规检查延后落在约 5 秒内；线程调度或 PDH 阻塞仍可能让完成时间更长。场景观察独立保持 2 秒，GuardStep 每份新鲜账本仅评估一次，过期/缺失即清连续命中。动作继续 fail-closed。
- **验证**：账本策略 15 项、场景 71、状态 657 + 12 JSON、生命周期句柄 45→45、回执 13 项通过；三个 UI 单元 -Wall -Wextra 无输出，UI/nm 完整构建成功。七次约 2 秒间隔取样的 scene 均有效且年龄约 1.0–1.3 秒，ledger 年龄约 1.0–3.2 秒。
- **部署**：NotchMonUI PID 27904，Responding=True；双状态入口返回 5.10.17、snapshot、sens、paused。30 秒 CPU 0.78% 单核，工作集 19.8 MB；超过 0.3% 工程门槛，没有相同负载下的配对对照，不能宣称性能收益。restore.ps1 -Check 六件全绿，脚本 BOM 为 EF BB BF。
- **正式指纹 / 回滚**：UI 648,704 B / 36AFA73E743D22B4C6C92300963BB69CB5006709E7ACFB8EF15CF23A1C142C56；nm 30,720 B / 76635C085ED68E7A49C31029BDA7A10BEC9402572B4454575176AB8755A39651。5.10.16 回滚目录 diag/rollback-5.10.16-20261215-1140。未打包、提交、推送。

### 2026-12-15 · v5.10.22 · 反馈去噪、缓存与后台操作，本机部署

- 目标 / 文件：资源读数不再充当体验收益，降低重复解析并将实验导入、导出、手动体检移出 UI。修改 src/NotchMon.cpp、nm_exp.cpp/.h、nm_panel.cpp、nm_status.h、隔离回归、备份与三件文档。
- 决定与取舍：取消内存代理分数及最佳策略推荐，响应收益保持未知；暂停时不学历史 futile。缓存有界、元数据失效、失败可恢复；IO 单槽发布后禁止并发 UI 策略写入。UI 应用/钉住等同步写入、体检完成反馈、AppendLine 短写边界仍未解决，不宣称 UI 零 IO 或在线学习。
- 新坑：先前候选 IO 退出超时 1460，唯一调用未知；操作间加停止点和阶段记录，保持 3 秒 join 预算。专业面板按工作区缩放，隔离点击不能仅按 DPI；抑制自动周检才可证明手动入口。测试提取 IoThreadStop 需要携带新阶段变量，已补依赖。
- 验证：三个 UI 单元零告警，nm 有既有 unused-function 警告；资源语义 8 项和 records 缓存/切根/瞬态失败/并发导出通过。最终完整隔离三轮退出 89/2015/1138 ms；手动体检完成且当前参数不变；生命周期超时/释放与句柄 45→45 通过。候选源码哈希在构建前后匹配。
- 部署：确认正式进程退出、再等 5 秒后覆盖 UI/nm；计划任务启动 PID 17784。双入口 12 份新鲜快照、sens、paused；六件恢复指纹匹配，restore BOM EF BB BF。物理截图任务栏条 1475,1354–1853,1400，位于 Shell_TrayWnd 之前、刘海隐藏。
- 成本：正式自然 30.27 秒 / 0.078125 CPU 秒 / 0.258% 单核；随后 60.05 秒 / 0.281250 CPU 秒 / 0.468%。未稳定达 0.3%，负载不同不推断相对旧版收益。raw 为 diag/thread-cpu-51022-deployed-20261215-162825.json 与 diag/thread-cpu-51022-deployed-20261215-confirm60.json。真实应用配对响应和 WPR ETL 仍缺证据。
- 运行件 / 回滚：UI 652800 B / CB860D605E6AEAD871B654C3DECB17123F3E01BFFE7C392472B9BE4CFFC655EE；nm 31232 B / DE8CD99967105C9E7B8D0997806DD892DF36F7C10BABCBD4D55AD1573022838D。配对副本 diag/rollback-5.10.21-before-5.10.22-20261215-162756。内存动作继续暂停；未打包、提交或推送，完整发布验收未通过。

### 2026-12-15 · Export 采样一致性候选回归（未部署）

- **目标 / 文件**：验证 dirty 主树 src/nm_exp.cpp 中样本 flush 失败拒导出、generation 快照及 ExpList cacheEpoch 竞争修复；本记录不表示这些候选已进入正式运行件。
- **决定与取舍**：用独立 TEMP 根对 Export、写入故障恢复、pending 尾部及 records/cache 做短回归；不启动 UI、不操作正式数据，也不以自测替代真实应用响应测量。
- **新踩的坑**：ExpList 稳定 cache miss 即使输掉共享缓存 publication epoch，也必须把自己的稳定 candidate 返回给当前调用；共享缓存发布胜负不能决定本地结果。
- **验证**：NM-SHORT-01 jobs=1 顺序运行四组：exp-export-selftest.cpp、exp-write-a3-selftest.cpp、a3-pending-tail-selftest.cpp、exp-records-selftest.cpp + src/nm_exp.cpp。均以 MinGW -O2 -Wall -Wextra -finput-charset=UTF-8 编译无警告，运行退出码 0；覆盖 flush/短写/flush-close 故障、恢复 exactly-once、generation 阶段、cacheEpoch 并发交错、pending tail 与缓存替换/切根/瞬态读取恢复。构建件和数据在 C:\Users\xyh\AppData\Local\Temp\NotchMon-NM-SHORT-01-2783619d709f47a89d221c0e730fb343 及各自测试 TEMP 根，任务结束后窗口已释放。
- **运行件 / 回滚**：正式运行件保持 5.10.22，本轮未构建正式 UI/nm、未部署、未改运行件指纹、未打包或推送。仍需真实前台应用配对响应、稳定自然 CPU 测量和 WPR/WPA 根因证据；导出错误在 UI 的分类反馈也尚未改善。若候选回归后续发现缺陷，只回退本轮 nm_exp.cpp 对应局部差异并保留其他 dirty 用户修改。
