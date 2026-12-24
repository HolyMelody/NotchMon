# NotchMon 项目交接档案

更新：2026-12-21（北京时间）。唯一项目资料目录：`E:/My_New/NotchMon/`。本文是历史摘要；源码、dirty 文件、构建证据和论文以文末路径索引为准。

## 愿景与产品边界

NotchMon 是一套基于控制论的动态优化系统（程序设定动态），目标是让用户这台老 Windows 笔记本恢复流畅，体感“如沐春风、枯木逢春”。持续感知硬件/系统状态、运行程序、前台活动和系统压力，识别运行场景，选择并调整策略，再依据长期效果逐渐适应。软件是实现控制效果的程序；不以展示指标或盲目增加资源占用为目标。最终收益必须由可重复的前台响应和副作用证据支持。愿景来源：thread `01a27442-b04a-7023-8384-1ea0b376d521`，turn `01a27538-7955-7bc2-b730-a78437e29657`；当前保留愿景/交接对话 `01a27c88-ba4a-7f81-b78b-18d5e2cf6db9`。

本档案只涵盖 NotchMon（Windows）。Light/Pro、Music Original/Studio、Skill/desktop-tree 均是独立范围，不混入。历史调度与重复催办压缩；14 条旧 NotchMon 对话已删除，来源 ID 见“对话处置”。

## 仓库、分支与副本

- 主源码：`D:/Wu/NotchMon`，master HEAD `d6eb2a1344b1f54013d2936734852effcbf1be54`。最近只读状态为 26 个 tracked 修改、22 个 untracked 文件；必须视为用户工作保留，不能重置或覆盖。
- 四个独有分支仍在原 worktree：`codex/a3-ledger-write-reliability` `23df62324ba6427849631cf98578f1a052108b35`（含未跟踪 fixture）；`codex/a4-control-audit` `04021970bf4298fb08ae28fee4955df270fd8b65`；`codex/cpu-a1-evidence` `400880208a0fcad3e6a940f9625ff02c3b2ad97e`（有 ignored CSV）；`codex/response-a2` `f25edc97a4aa434dd4f5ad7ccf1e41cab5452df1`。worktree 原路径 `C:/Users/xyh/.codex/worktrees/{5901,d1ff,d7ea,e9ec}/NotchMon`。不代表这些分支已合并、发布或部署。
- 2026-12-16 17:00 复核：`D:/Wu/NotchMon` 已不再包含 `.git` 与 `src/`，只剩两个 exe、`diag/` 与 `idle_hist.txt`；主源码与提交历史以 `preserved/source-main/repository`（HEAD `d6eb2a1`）和 `preserved/NotchMon-all.bundle` 为准，实测细节见文末“17:00 续作核验”。
- 本地保留副本目录：`E:/My_New/NotchMon/preserved/source-main/repository/`、`preserved/worktrees/{a3-ledger-write-reliability,a4-control-audit,cpu-a1-evidence,response-a2}/`。文件夹存在，但截至本更新，尚无与四个原 worktree 及主树逐文件 SHA 对照回执；因此保留原始源树和 worktree，不删除。
- Gitee 和 GitHub `master` 有分歧：实时 `ls-remote` 分别为 `cff786d69360ed3d809b1ce047b57740e1b80653`、`2eaa92694e9ffed0bff86276a27a64df60ced9f4`。禁止将任一远端跟踪 ref 当成本地实时状态，也不覆盖 master。
- 归档独立分支 `archive/2026-12-16` 仅提交本文，commit `1e72000258f1d47b3ed3281fa9c790bd39dfe22e`；Gitee 与 GitHub 均已推送并通过 `ls-remote` 核实相同 SHA。独立归档仓库位于 `E:/My_New/NotchMon/`。

## 关键问题与有效/失败尝试

- 真实卡顿尚无因果归因。CPU、硬缺页、可用内存的单次读数不能独立证明原因；清空 standby list 或裁剪工作集不能宣称普遍有效。控制收益未知时应显示未知，不能以 0 冒充测得收益。早期一次约 1,952 MB 可用内存时点击任务栏 CPU 区打开面板，只是窄交互证据；主动内存操作当时暂停。
- 历史可靠性问题包括：多个 UI 面板可能重复/显示陈旧传感器值；未知状态误报；首帧响应；线程退出和实验数据归属；导出 flush 失败可能造成曲线/摘要/CSV 不一致；ExpList 并发 cache miss 与 epoch 竞争可令较早调用丢失候选样本。静态审查提出 A3 稳定 candidate 修复方向，但相关确定性交错测试曾仅被设计，未执行。历史来源与实现记录应查主仓库 `ENGINEERING.md` 第 5、6.5、7 节及各 worktree。
- 候选 build：编译器 `E:/app/MinGW/bin/g++.exe`，GCC 11.2.0（历史 manifest 记录），SHA-256 `F63137F0E70FC32B762E5F47822F4090C924E6DD53A06ED383B505488D2E09D9`。失败重建 `candidate-20261216-w03-rebuild` 在 `nm_status.h:152` 因 `nm_sens_temp()` unused warning 触发零警告门禁，后续对象/链接未执行、`artifacts=[]`；manifest SHA `C7E5F2508D73D0B5D358237F5B7BB2A750C4EED0BA9F4E3F1C88E6B6E3D3F8CB`，stderr SHA `BD172ED536D1959AFE5A9CB1D3FBF9229D7988859E876976400BC4A3859CC45A`。
- 隔离交付副本加 `[[maybe_unused]]` 后的 `candidate-20261216-w03-warnfix` manifest 报 success；记录的编译/链接命令 exit 0。UI SHA `5A52161C7F866DC8C0F0D52C958CB23AF8747432D3C5EE3103DB8BCA6FEC7CFA`；CLI SHA `8FADA3107BDCAE717D864109037AB48A9A14E95F2267E449ECB86484A118DB2B`。历史来源给出 manifest SHA `1D4A885F169C5F1EEBD8E49F307A867E6B1277A12E4B96FFA8018A9076030EA2`，但原始文件 hash 当时未独立读取。
- 候选 PID 35144 的 `nm status --json` exit 0、snapshot fresh、`ui_running=true`；Win32 窗口枚举两次均为 0 HWND、无截图。用户将“能启动”作为进程启动验收口径；UI 可见性、交互和性能收益未确认。第二候选 PID 35776 同样未见 HWND，停止回执未核实。正式 PID 17784 当时未操作。
- 旧工具/构建状态都是历史证据，不代表当前安装态。source gate 曾报告 5 PASS/3 LIMIT、exit 0，但对应原始目录未在本轮复验。

## 可复用产物、研究材料与验收边界

- 完整候选交付及失败/成功构建证据保存于 `E:/My_New/NotchMon/preserved/delivery/`。独立只读核对确认原 `D:/Wu/NotchMon-delivery-20261216` 与匹配的 3 个 `D:/Wu/NotchMon-delivery-evidence-20261216*` 目录，共 250 文件、6,767,837 bytes，与 preserved/delivery 逐文件大小及 SHA 完全一致（缺失/额外/差异均 0）。清单 SHA-256 `1A6C7BE8710721D986C0B8D50E42BFF3542F57F94BCB32BD6417B38BFFDA200D`。
- 论文/技术依据及审计：`D:/Wu/NotchMon/docs/纲领.md`、`docs/产品审计处置表.md`、`ARCHITECTURE.md`、`ENGINEERING.md`；证据边界材料包括 Windows 工作集/内存与 I/O 信号、ETW/WPR/WPA 和性能测量。相应主树副本在 `preserved/source-main/repository/`，但未逐文件 hash 完整性复核。
- 未发现 Rust/Cargo 的结论仅覆盖已检查的仓库库存；没有已确认的 `Cargo.lock`、`target/` 或 Rust 编译证据，不外推到未检查路径。

## 接手时尚未解决

真实卡顿根因与策略收益；策略长期自适应和副作用控制；真实桌面完整 UI 可见/交互验收；A3 导出/并发回归；完整源树和四 worktree 副本核对；项目专属 TEMP 内容清点、逐项哈希归并和清理；未确认独有提交是否已完整打包到归档目录。无新指令前保持只归档，不开发、不构建、不测试、不操作 GUI。

## 对话处置

保留愿景/当前交接对话：`01a27c88-ba4a-7f81-b78b-18d5e2cf6db9`。下列 14 个来源已有 `delete_thread` 成功回执（其中前 11 条为上一轮转交回执；本轮工具实测新增 3 条含构建证据与辅助来源），未把 not-found 计为删除：

`01a27ac5-3b9d-7430-bb70-f71bc35614e1`、`01a27a1d-7a50-7830-8d84-e55f0847ce3a`、`01a2753b-ea1d-7c22-86db-c7cd204e92dc`、`01a2795e-3c54-73f1-8152-03993bae3752`、`01a27912-c786-73d1-bd14-45244564ac06`、`01a27912-bb74-7cd3-ac0a-06eab74416db`、`01a27912-c057-7a41-8c26-51c0a67631da`、`01a27912-c168-7990-9ffd-b6f7a97929e6`、`01a27380-d6f0-7aa0-8e7f-f6bb65f145b6`、`01a272f8-573a-72c3-98dd-106880c6bf8f`、`01a27442-b04a-7023-8384-1ea0b376d521`、`01a27b42-110b-7391-bdb4-667e3d98fc83`、`01a27963-e408-7e40-9892-668fbcf6b761`、`01a27cc8-598c-7df3-9832-a1f44c2d8de7`。Global 来源 `01a27c9e-dba6-77e0-a508-7bf9ab76fc08` 未能成功读取，未确认归属/删除，不计入以上数量。

## 清理回执

- 已删除 `E:/My_New/NotchMon-archive/NotchMon-conversation-archive.md`（386 bytes，SHA-256 `9b83fbc0029b7e40177f95ac814a59ffd8a1d6396da7623bed5ba5a2a3624a78`），先复制到 `preserved/archive-starter/NotchMon-conversation-archive.md` 并校验。
- `E:/tmp-work/NotchMon` 曾由目录盘点确认为 0 文件/0 字节，当前路径不存在；无项目文件被删。
- 交付/证据原件已完成逐文件 hash 副本核对，但本次是否从 D 盘删除尚待实际回执；主源码、四 worktree、TEMP 均保留。

## 最终收口核验

- 四个 preserved worktree 副本与实际 linked worktree 逐项比对（排除每个 worktree 仅有的 48-byte `.git` 指针）：文件内容、长度、SHA-256 均 0 missing / 0 extra / 0 different。副本包含 A3 未跟踪 fixture `tools/a3-export-failure-fixture.cpp.txt`（14,434 B，SHA `20DEAD15EE110B45DC44363872EA9644DA47BB9EA71954651EC5A55B99068949`）及 CPU A1 ignored CSV `diag/cpu-a1-rejected-45f5a3b4040a400d8a1b640e18c73d85.csv`（1,002 B，SHA `6EAA0EB3D76CB1791D981A132366DAC39A87700CCDDFE4164A564C2499AEF285`）。四个 refs/worktrees 仍完整保留。
- 已删除经过逐文件哈希核对的 NotchMon 专属交付/证据原件：`D:/Wu/NotchMon-delivery-20261216`、`D:/Wu/NotchMon-delivery-evidence-20261216-sourcegate-01`、`D:/Wu/NotchMon-delivery-evidence-20261216-wrapper-v02`、`D:/Wu/NotchMon-delivery-evidence-20261216-wrapper-v03`。删除前合计 250 文件、6,767,837 bytes；目标 `E:/My_New/NotchMon/preserved/delivery/` 缺失/额外/差异均 0。
- 主源码树 `D:/Wu/NotchMon`、四个 linked worktree、TEMP 未删除：主树 dirty/untracked 与源码副本未完成全量 SHA 对照；TEMP 包含尚未逐项核验的项目日志/产物。保留它们供下一位 AI 接手。
- 当前核心档案文件：`E:/My_New/NotchMon/PROJECT-ARCHIVE.md`；本轮压缩后内容以核心愿景、边界、分支位置、关键证据、产物与未完成事项为主。

## 2026-12-16 收口更新

四个 preserved worktree 内容与原 worktree 均逐文件 SHA 匹配（不含 Git 指针）；A3 fixture 和 CPU A1 ignored CSV 均在副本中。已删除 D 盘交付/证据 4 个目录，共 250 文件、6,767,837 字节；E 盘目标逐文件清单 SHA `1A6C7BE8710721D986C0B8D50E42BFF3542F57F94BCB32BD6417B38BFFDA200D`，删除前 0 缺失/额外/差异。主源码、四 worktree、TEMP 保留；TEMP 未完成完整哈希与占用核验。

当前归档精简版已在 Gitee `archive/2026-12-16` 推送；GitHub 精简版推送遇 HTTPS 连接重置，未核实成功。此前较长版本 commit `1e72000258f1d47b3ed3281fa9c790bd39dfe22e` 曾成功推到双远端。最新本地核心档案的 SHA256/字节数以 `sha256sum` 与 `wc -c` 实测为准；核心30%版本仍需在收尾提交后同步 Gitee，GitHub 因网络失败待接手者处理。

### Git 快照已落盘

- `preserved/NotchMon-all.bundle` 已由 `D:/Wu/NotchMon` 的 `git bundle create --all` 生成并通过 `git bundle verify`，21,698,737 bytes，SHA-256 `6d92ac0f9d91473cb6d374de0029f1d51a47d94de151a7d57d3302d54561a0cf`。内含 18 refs：master、四个独有分支、两条远端跟踪 refs、标签及四个 worktree HEAD。
- `preserved/git-state/main-dirty.patch` 保存主树 tracked 改动，1,296,427 bytes，SHA-256 `da36b16425e93bea179e19a5bf8359b10cf8ada84a02b1a603f6a0db2008d095`；`main-status.txt`、`worktrees.txt`、`refs.txt` 为同次快照。patch 不包含 untracked 文件内容；这些仍保留在主树及 source-main 副本，主树副本尚未逐文件核验。原四个 worktree 内容副本均已 SHA 对照通过。
- GitHub HTTPS 推送在本轮连接重置，未通过替代通道重试。最终可见提交/远端结果以归档仓库 `git log` 与 Gitee `ls-remote` 为准；GitHub 尚需后续网络可用时同步。

## 最后收口与可移交版本

- 权威归档与 Git 根现在同为 E:/My_New/NotchMon/；原 archive-repo 的 Git 元数据完整迁至根目录，原提交历史保留。已删除 SHA 相同的 archive-repo/PROJECT-ARCHIVE.md（11,449 bytes）及只含占位任务文字的 preserved/archive-starter/NotchMon-conversation-archive.md（386 bytes），共 2 文件/11,835 bytes。实际回执见 preserved/cleanup-final-receipts.json；不存在自动审批拒绝回执。
- 主树完整比对：600 对 600 文件，无缺失/多余，596 项完全一致，4 项运行数据不同。四项已独立保全至 preserved/runtime-snapshot-20261216T131930+0800/，共 1,264,204 bytes，源复制前后和目标 size/SHA 均一致；snapshot-manifest.json 保存全部指纹。旧副本保留；不是整树同一时刻的原子快照。
- C 盘 TEMP 已保全至 preserved/temp/：45 目录、22 独立条目，共 381 文件/28,766,397 bytes，逐项 hash 一致、复制时源稳定。manifest 为 preserved/temp-migration-manifest.json，占用检查为 preserved/temp-occupancy.json；映射模块/目录句柄未穷尽，因此源保留。本轮未新增删除 live 源、worktree 或 TEMP。
- 对话累计仍为 14 条已删除，愿景/当前执行对话保留；本轮无新增删除回执，不把未找到计入删除。剩余确切卡点是 GitHub HTTPS 连接、live/worktree 运行依赖迁移及 TEMP 完整占用核验。论文、独有代码、dirty 补丁、四分支 bundle 和成功/失败构建证据均继续保留。

## 空间清理交接（2026-12-16 13:35 +08）

- E 盘展开的 7 张 BMP 证据图经逐项 ZIP 内容哈希与源文件核对后移入 preserved/source-main/bmp-evidence.zip（743,389 bytes，SHA 43DA9F265F3E6179E5825310FE5069FF66507D56347D3CB275002294FB27C55D），删除展开副本 7 个、58,957,754 bytes；逻辑净减少 58,214,365 bytes。路径/逐项指纹见 preserved/bmp-compaction-receipt.json。
- 自动审批明确拒绝两项删除，执行均未启动：worktree 快照目录删除（4 E 盘目录、614 文件/39,629,512 bytes）和 delivery 下 5 个 .o 文件（952,640 bytes）。原回执及精确路径/原因分别在 preserved/git-state/worktree-cleanup-receipt.json、preserved/delivery-object-cleanup.json；实际删除均为 0，未尝试绕过。为保护 CRLF/Git blob 差异与非 Git 文件，worktree receipt 还保留 307 份内容版本，共 6,927,176 bytes。
- 盘符可用量采样（bytes）：E 13,977,120,768 → 14,597,697,536；D 13,971,181,568 → 13,971,177,472；C 20,233,109,504 → 20,438,835,200。并行清理期间存在其他项目活动；盘级变化不等于 NotchMon 单项释放。NotchMon 已直接确认的释放仅为上述 BMP 净值。
- 核心档案、论文、EXE、manifest、warning/失败日志、bundle、dirty patch、live 主仓库和 worktree 原件均保留；没有 Cargo/Rust 专属缓存被核实。本轮没有删除对话。

## 17:00 续作核验（2026-12-16 实测）

### 运行态与来源

- `D:/Wu/NotchMon` 已不是 Git 工作树：`.git` 与 `src/` 均不存在，目录内只剩 `NotchMon.exe`（652,800 B，SHA-256 `CB860D605E6AEAD871B654C3DECB17123F3E01BFFE7C392472B9BE4CFFC655EE`）、`NotchMonSens.exe`（43,008 B，SHA-256 `6F50692A6271FD25238256CC8603B23B82297929E2734095182DF78329146C80`）、`diag/{guard.log,reader.log,ui.log}`、`idle_hist.txt`（6,155 B，2026-12-16 16:52 仍在写入）。
- 部署 exe 与候选 warningfix 构建（655,872 B，SHA `5A52161C…`）不同体，正式实例不是候选构建；候选痕迹仍在 `preserved/delivery/`。
- 权威源码：`preserved/source-main/repository`，HEAD `d6eb2a1`，`git fsck` 仅报 dangling blob（脏树正常现象）；非 `.git` 工作文件 593 个，加 `bmp-evidence.zip` 内 7 张 BMP 恰为原核验的 600 对，差值可解释，无缺失。
- 四条分支的活工作树已随主 `.git` 消失而失效：`C:/Users/xyh/.codex/worktrees/{5901,d1ff,d7ea,e9ec}/NotchMon/.git` 指针分别指向 `D:/Wu/NotchMon/.git/worktrees/NotchMon{3,2,1,1}`，四个目标路径均不存在，工作树退化为普通目录。与 `preserved/worktrees/` 副本逐文件比对（排除 `.git` 指针）：a3 152/152、a4 151/151、cpu-a1 157/157、response-a2 154/154，**0 缺失 0 多余 0 差异**。四条分支的内容与提交因此只存于 preserved 副本与 bundle 两处，均为完整可用。
- `git bundle verify preserved/NotchMon-all.bundle` 现测通过：`okay`、`records a complete history`，18 refs 与档案逐条一致（master `d6eb2a1`；codex 分支 `23df623`/`0402197`/`4008802`/`f25edc9`；两条远端跟踪 ref；`v5.5.5`、`v5.6`–`v5.6.4` 七标签；四 worktree HEAD）。**“独有提交是否完整打包”结案。**

### 正式实例 UI 可见性（结构级）

- PID 17784，启动 2026-12-15 16:28:03，工作集 11.9 MB，累计 CPU 518.9 s，11 线程；`NotchMonSens` PID 7260，0.2 MB，无顶层窗口。
- 顶层窗口 7 个，唯一可见者为 `NotchMonTaskBar`（hwnd `0x1450152`，可见，rect 983,903–1235,934，252×31，扩展样式 `0x08000088` = WS_EX_NOACTIVATE|TOOLWINDOW|TOPMOST）。屏幕 1493×933、工作区 1493×903，任务栏条带 y=903..934，窗口正好落在条带内。
- Z 序该窗口 #23，高于 `Shell_TrayWnd` #27 与两个 Chrome 顶窗 #49/#51，即在自身矩形内处于最上层。`NotchMonCard`、`NotchMonBar`、`NotchMonUiProto`、`NotchMonMsg` 均可见位=否。
- 结论口径：**结构级可见性成立**；此前“候选 PID 两次 0 HWND”的缺口在正式实例上关闭。像素级仍未证实：`PrintWindow`（PW_RENDERFULLCONTENT）返回 false、结果单色；`CopyFromScreen` 本身可用（全屏采样 23 色），但胶丸矩形与其左右相邻 252 px 均为 (255,255,255) 单色，无法区分“静默态纯色填充”与“同色覆盖”，故未宣称渲染内容、可读性与交互通过。
- 证据：`preserved/ui-visible-20261216/taskbar-strip.png`（3,755 B，SHA `AD42F9E389DD00A3F4D1A76068B6F87EA8FD308F00D38C2675E23DF7B537016F`，仅裁任务栏 35 px 条带，未保存全屏）与同目录 `receipt.json`。

### TEMP 结案

- `preserved/temp-migration-manifest.json` 的 381 条源路径现测存在 **0** 条；`preserved/temp` 副本 381/381 逐项 size+SHA-256 一致（28,766,397 B，0 缺失 0 差异）；`C:\Users\xyh\AppData\Local\Temp` 下 `nm-*`/`nm_*`/`notch*`/`NotchMon*` 残留 0 条；315 个进程已加载模块中指向 Temp 的 0 个。
- 源已不存在，“保留 live 源待迁移”的前提消失，占用核验结案；回执 `preserved/temp-closure-20261216.json`。此前 `temp-occupancy.json` 的“映射模块未穷尽”限制由本次全进程模块扫描补上。

### 工具链与远端

- 本机已无可用的 C/C++ 工具链：`g++`/`gcc`/`cl`/`clang`/`clang++` 在 PATH 上均未找到；`E:/app/MinGW` 已不存在；`C:/Program Files/Microsoft Visual Studio` 目录存在但全盘搜索无 `cl.exe`，`vswhere.exe` 也不存在；`E:/app` 下无编译器目录。因此本轮未重建、未运行 A3 导出/并发回归（含此前只设计未执行的确定性交错测试），未新增编译实验。该测试的 `tools/test-root.h` 把数据根硬编码为 `GetTempPathW`，即便工具链到位也应先以 `TMP`/`TEMP` 重定向到项目内目录，避免在项目外落文件。
- 本仓库无 `gh`、无 SSH 密钥；凭据以 LegacyGeneric 存于 Windows 凭据管理器（`git:https://github.com`、`git:https://gitee.com`、`git:https://oauth2@gitee.com`、`git:https://x-access-token@github.com`）。全局已启 `credential.helper=wincred`，各仓库命令直接可读（详见下文“凭据”条）。
- GitHub 远端 `archive/2026-12-16` 原为 `1e72000`，与本地 `5e5c1a6` 非同源链（`a6b9c92` 起为独立根提交），快进被拒。处理：本地留 tag `backup/github-archive-1e72000` 保存旧链可回滚，再以 `--force-with-lease` 对齐；Gitee 侧为本地同 SHA，普通推送即可。
- 直连 github.com:443 在本机不稳定（`Connection was reset` 与 21 s 连接超时交替出现）。可用通道是本机 mihomo 监听 `127.0.0.1:7890`，一次性 `-c http.proxy=http://127.0.0.1:7890 -c https.proxy=…` 即通，无需写入任何配置。Gitee 不要走该代理（会以 `oauth2: Incorrect username or password` 被拒）。
- 远端状态（以本条所在提交为准）：GitHub 与 Gitee 的 `archive/2026-12-16` 均已同步至本地 HEAD。确切 SHA 以 `git log -1` 与 `ls-remote` 现测为准。
- 凭据：全局 `~/.gitconfig` 已设 `credential.helper=wincred`（此前无全局 helper）；Gitee 新令牌经 `git credential approve` 写入 Windows 凭据管理器，存为 `git:https://gitee.com`（用户名 xyh0817）与 `git:https://oauth2@gitee.com` 两条。令牌本身不写入档案、仓库或任何配置文件，只存在于本机凭据管理器。此后 `git push gitee archive/2026-12-16` 直连即可，无需 `-c` 前缀。

### 仍开放

真实卡顿根因与策略收益；策略长期自适应与副作用控制；A3 导出/并发回归（缺工具链，且需先把测试数据根重定向到项目内）；胶丸像素内容与真实交互验收。远端同步已恢复可用，后续只需按“Gitee 直连、GitHub 走 127.0.0.1:7890”执行。

## 18:30 续作（2026-12-16 实测）：A3 回归结案 · 胶丸像素通过/点击受 UIPI 阻断

### A3 导出/并发回归（PASS）

- 工具链：本机无编译器（17:00 已核实），经本机代理 127.0.0.1:7890 从 GitHub winlibs release 下载 `winlibs-x86_64-posix-seh-gcc-11.5.0-mingw-w64msvcrt-12.0.0-r1.zip`（236,028,401 B，SHA-256 `7fece4547c0478302b028dac554ea0ce83d7d7652fd1f2f130a0920f384b5dc9`，与官方 `.sha256` 一致），解压到 `preserved/a3-regression-20261216/toolchain`（1,291,278,719 B、10,716 文件）；`g++ (MinGW-W64 x86_64-msvcrt-posix-seh, built by Brecht Sanders) 11.5.0`。用毕已删除 zip 与解压目录（仅留 `toolchain/winlibs.sha256` 备查）。
- 编译：`-O2 -Wall -Wextra -finput-charset=UTF-8`；前三组为单 TU（`#include "../src/nm_exp.cpp"`），`exp-records-selftest` 额外链接 `src/nm_exp.cpp`。四组均 exit 0、stderr 0 行（0 警告）。
- 运行：每个测试进程前把 `TMP`/`TEMP` 指到 `preserved/a3-regression-20261216/tmp`（`tools/test-root.h` 的数据根建在 `GetTempPathW` 下）。首轮 + 两次复跑共 3 轮，全部 exit 0、0 行 `FAIL`：
  - `exp-export-selftest`：12 PASS（导出打开失败拒绝且不留目录；stages 1/2/3 拒绝并清理、stage 4 有效检查点；ExpList 缓存发布竞态 ×4；Export/ExpList 缓存发布竞态 ×4；不确定回滚阻断导出并保留 pending/磁盘）。
  - `exp-write-a3-selftest`：1 PASS（open/root-switch retention、short/flush/close recovery、schema replacement、same-root freshness、ambiguous-prefix exclusion）+ 5 个 fixture 根。
  - `a3-pending-tail-selftest`：2 PASS（pending>6、cap 1/6/32、同秒顺序与列表缓存；20007 条 pending 的 tail/merge/20000 行窗口/坏行）。
  - `exp-records-selftest`：1 PASS（recent actions、pending samples、cache 替换/截断/换根失效、root-owned pending flush、瞬态读恢复、并发 list/export 刷新、curve、restart）。
- 证据：`preserved/a3-regression-20261216/receipt.json`（源码文件 SHA-256、各 exe SHA-256、每轮输出）；`out/*.txt`、`build/*.exe`、脚本 `build-run.sh`/`rerun.sh`/`make-receipt.py` 保留；69 个 fixture 目录已清空。
- 源码口径：编译用 `preserved/source-main/repository` HEAD `d6eb2a1`（5.10.23）。a3 worktree 副本较旧：有 `tools/exp-write-a3-repro.cpp`、`exp-records-selftest.cpp` 文本略异，且没有 `exp-export-selftest.cpp`/`exp-write-a3-selftest.cpp`。`exp-write-a3-repro.cpp` 是“修前复现”脚本（断言旧 bug 仍在），未在修后代码上运行（预期 FAIL）。

### 胶丸（任务栏条）验收

- 像素内容 **PASS**。此前“胶丸区域纯白”是 DPI 虚拟化假阴性：真实分辨率 2240×1400、150% 缩放；未声明 DPI 的 PowerShell 只看到 1493×933 虚拟坐标，`CopyFromScreen` 得到的是缺任务栏的下采样帧。改成 DPI-aware（`SetProcessDpiAwarenessContext(PER_MONITOR_AWARE_V2)`）后全屏 2240×1400 截图正常显示任务栏。
- 窗口（物理坐标）：`NotchMonTaskBar` hwnd `0x1450152`，visible，rect 1475,1354–1853,1400（378×46，扩展样式 `0x08000088` TOPMOST|TOOLWINDOW|NOACTIVATE），紧贴 `TrayNotifyWnd` 左侧；同进程的 Card/Bar/UiProto/Msg 窗口均 hidden。
- 屏显（18:18 与 18:25）：`CPU 75% · 内存 84% · 45℃ · 可用 2.6G` + 右端“优化”药丸；18:29：`CPU 78% · 内存 84% · 45℃ · 可用 2.5G` + “优化”。底色 `#F3F3F3` = 源码浅色 `g_tbBg=RGB(243,243,243)`；药丸 `#E2E8F2` 位于 x 1808–1846 = 源码 `RGB(226,232,242)`。18:27:08–18:28:59 每 10 s 采样胶丸区位图哈希：18:27:38、:49、:59、18:28:09 连续变化 → 内容实时刷新。
- 交互（结构性）：物理坐标命中测试，胶丸文字区 (1607,1377)、药丸区 (1826,1377) → `NotchMonTaskBar`（pid 17784）；托盘 (2000,1377) → `ToolbarWindow32`（pid 7908）；任务栏中部 (1000,1377) → `MSTaskListWClass`（pid 7908）。`SendMessageTimeout(WM_NULL)` 有响应，`IsHungAppWindow=False`。
- 合成点击 **NOT RUN（被 UIPI 阻断）**：本机 shell 为 Medium 完整性（`S-1-16-8192`），NotchMon 进程提权（`/status` 文本“提权”；计划任务 NotchMonUI 以最高权限运行；exe 无 `requestedExecutionLevel` 清单）。DPI-aware `SetCursorPos(1607,1377)`+`mouse_event` 返回 err=0 但无反应；`SendInput` 返回 ret=1 err=0，但 `ui.log` 无 `taskbar: down at` 行、`NotchMonUiProto` 仍 hidden；`PostMessage(WM_LBUTTONDOWN)` 返回 False、`GetLastError=5 ERROR_ACCESS_DENIED`。点击处理（左区→Pan2Open 管理面板；右端 48 px→DoOptimize；右键→ShowTrayMenu）需提权发送方或用户亲手点一次才能实测。
- 证据：`preserved/ui-accept-20261216/receipt.json` + `pill-dpi-crop.png`、`pill-dpi-crop-t2.png`、`pill-dpi-crop-t3.png`（只裁任务栏区，不保留全屏）；脚本 `capture-dpi.ps1`、`final-check.ps1`、`sendinput-test.ps1`、`interact-dpi.ps1`、`monitor-pill.ps1`、`crop-pill.ps1`、`make-receipt.py`、`scan-log.py`。此前的 DPI-unaware 白色截图与旧探针脚本已删。
- 备注：部署的 5.10.22 无对应仓库提交，源码口径按 5.10.23；18:28 的 `/status` 快照（CPU 80%、条上均值 81%、内存 90%、可用 1545M、45℃）与胶丸屏显（75–78%、84%、2.5–2.6G）属不同采样时刻/字段，未作判定。

### 18:43 真实点击（用户手点）结果

- 通过接管请求请用户亲手在胶丸文字区点了一次（实际记录到两下）：`ui.log` 新增 `taskbar: down at 266,16`、`taskbar: down at 233,6`（客户区坐标，均在文字区，< 378−72 按钮区起点 306）与 `slow msg 0x000F 360 ms（NotchMonUiProto）`。
- 窗口状态：`NotchMonUiProto` hwnd `0xB40270` 由 hidden 变为 visible=True，但 `IsIconic=True`、`GetWindowPlacement.showCmd=2`（SW_SHOWMINIMIZED），正常位置 88,37–1488,897（虚拟坐标，= 物理 132,55–2232,1345）；任务栏多出一个面板按钮（第 5 个任务栏按钮，见 `after-user-click-taskbar.png`）。前台窗口仍是豆包（`Chrome_WidgetWin_1` 0x5B002E2），面板没有恢复到前台。
- 结论：**点击投递与处理通过**——WM_LBUTTONDOWN 日志命中，WM_LBUTTONUP→Pan2Open→NmPanelOpen 执行，管理面板窗口被显示出来；但 5.10.22 实测是“最小化出现”。5.10.23 源码 `NmPanelOpen` 已有 `ShowWindow(g_hwnd, IsIconic(g_hwnd) ? SW_RESTORE : SW_SHOW)` 分支，推断 5.10.22 缺这一保护（5.10.22 源码不在仓库）。
- 仍未实测：右端“优化”药丸→DoOptimize、右键→ShowTrayMenu。证据：`preserved/ui-accept-20261216/receipt.json`（`interaction.user_click_test`）与 `after-user-click-taskbar.png`（全屏只裁任务栏 70 px，全屏截图已删）。

### 仍开放（更新）

真实卡顿根因与策略收益；策略长期自适应与副作用控制；胶丸右端“优化”按钮与右键菜单的实测未做（属副作用/菜单路径）；5.10.22 点击后面板以最小化出现的现象是否已在 5.10.23 修复待用 5.10.23 构建验证。

## 19:00–19:45 续作（2026-12-16）：A2 观察器收尾 · A1 CPU 证据收尾 · 响应接入设计

- 工具链：同款 winlibs `g++ 11.5.0`（`winlibs-x86_64-posix-seh-gcc-11.5.0-mingw-w64msvcrt-12.0.0-r1.zip`，SHA-256 `7fece4547c0478302b028dac554ea0ce83d7d7652fd1f2f130a0920f384b5dc9`，与官方 `.sha256` 一致）下载到 `preserved/response-a2-20261216/toolchain`，用毕已删 zip 与解压目录，只留 `winlibs.sha256`、`winlibs.zip.sha256`。三块工作在各自项目内工作树与独立分支本地提交，**均未 push、未合并**，`PROJECT-ARCHIVE.md` 未动代码。

### A2 观察器收尾（提交 `6aebe53`）

- 分支 `codex/response-a2-20261216`（工作树 `preserved/response-a2-20261216/work`，基于 `f25edc9`），commit `6aebe536a1c3f36c593d272f757b3f07db573e2c`，只含 4 个文件：`diag/response-a2-observe.cpp`（10,624 B，SHA-256 `218fae70…7285a`）、`diag/response-a2-observe.exe`（119,895 B，SHA-256 `fc691b51…1645a`，与 step2 构建产物字节一致）、`diag/response-a2-smoke.ps1`、`docs/response-a2-measurement.md`。
- 重建：`g++ -O2 -Wall -Wextra -municode -finput-charset=UTF-8`，0 警告；step1 = 原源码重编（116,823 B），step2 = 加 fixture 后（119,895 B，已替换跟踪的 exe）。此前跟踪的 exe 是 64d9fdf 旧二进制，已不同步的问题关闭。
- 新 fixture：`--fixture-fault short-header|short-header-close-fail`（模拟短写头：返回 4 / 写头后关闭失败返回 6，不装钩子）、`--fixture-flood` 与 `--fixture-flood-stop-ms N`（本地线程向主循环线程连续 PostThreadMessage WM_USER+1，不注入输入、不指向外部窗口；验证仍按截止时间退出、仍响应停止标记）。
- step2 smoke 实测（`preserved/response-a2-20261216/out/smoke-step2.txt`）：PassiveExit 0 / 2085 ms；RefusalExit 3（已存在文件不改写）；FixtureExit 0（4096 行，dropped 7）；FaultShortHeaderExit 4；FaultCloseFailExit 6；BadFaultExit 2（不创建输出）；FloodDeadlineExit 0 / 675 ms（duration 400 ms）；FloodStopExit 0 / 565 ms（duration 8000 ms、stop-ms 300）；logman 8 个用例 PASS（PowerShell mock，未建真实 ETW 会话，RealEtwSessions 0）。
- 边界：fixture 仅控制流模拟，数字只证明管道与退出码，不是响应延迟或产品收益；Ctrl+C、真实队列溢出、首帧可见、真实应用任务完成、真实 logman/ETW 采集、WPR `0xc5585011` 仍未验证。
- 回执：`preserved/response-a2-20261216/receipt.json`（含各文件 SHA-256、字节数、smoke 摘要、清理清单）。已清理 `toolchain/ext`、`toolchain/winlibs.zip`、`tmp/response-a2-*`；保留 `build/step1,step2.exe`、`out/smoke-step1,step2.txt`、`dl-winlibs.sh`。

### A1 CPU 证据收尾（提交 `bd4c49c`）

- 分支 `codex/cpu-a1-20261216`（工作树 `preserved/a1-cpu-20261216/work`，基于 `4008802`），commit `bd4c49c1db9d6e023a18eb0a7015d5aef7a0be30`。改动：回填 `diag/cpu-a1-report.md`（重跑、重采样、哈希与 EOL 说明、不确定性、Files 清单）；重跑自测重新生成 `diag/cpu-a1-fixture.csv`（新哈希 `045664F4…`）；新增 `diag/cpu-a1-resample-20261216.csv`；两个 `.ps1` 未改。
- 实测：主样本复算 3 窗共 90.205 s / 0.4375 CPU 秒（加权单核 0.4850%，整机 0.0606%，单核区间 0.3642–0.5718%），与报告一致；provider-cost 每组 6 次区间与报告一致；provider 源码 cpp 与产品 exe 磁盘哈希与记录一致，provider CSV 记录的 `0D1C5D2F…` 仅在 CRLF 归一化后复现（提交件为 LF，内容未变）；自测 exit 0 全 PASS；补充重采样 PID 17784 为 90.149 s / 0.750000 CPU 秒（单核 0.8320%、整机 0.1040%，仅作上下文，不证明版本收益）。
- 未完成 7 项（已写入回执 `preserved/a1-cpu-20261216/receipt.json`）：外部 5.10.22 UI 观测值无原始 CSV；采样器自身 CPU 未记录；无第二台匹配机器状态重复运行；协议 A/B 配对测量未执行；PID 17784 无已加载映像证明；`labfreshness.cpp` 回归未跑；`a1-export-generation-fixture.cpp.txt` 缓存模型未对生产构建运行。`failed` 为空。

### 响应测量接入设计（提交 `82d3740`）

- 分支 `codex/response-a2-design`（工作树 `preserved/response-a2-20261216/design`，基于 `f25edc9`），commit `82d37404608e2a148c9c8dbc17949bb15f549b0b`，新增 `docs/response-a2-integration-design.md`（411 行），只写文档未改 src。
- 内容：测量量与操作起止定义（输入到可见完成，D1/D2/D3 判据）；观测 CSV schema 与字段；配对实验设计（动作/无动作窗口、场景匹配、效应门槛、未知与不可比处理）；与实验台/账本/导出的对接点（引用 `NmProfile`、`ExpSample`、`ExpAction`、`NmActionRow`、`ExpExport`、`response_benefit` 等）；采样成本预算与低扰动约束；失败与回退边界；7 步最小实施清单；附录源码符号表。
- 待定（文档内标明，未落地源码）：配对采集层、`actions.csv` 尾部响应列、`response_benefit` 判定结构均为新增项；design 树快照缺 `src/nm_response.h`，该文件按 `preserved/source-main/repository` 口径引用；观察器改动在设计阶段未复跑（A2 块当日已重编实测）。

### 仍开放（19:45 更新）

真实卡顿根因与策略收益；策略长期自适应与副作用控制；**前台响应配对采集层未落地**（设计已成文，下一步按 7 步清单实施）；5.10.22 点击后面板以最小化出现是否已在 5.10.23 修复待用 5.10.23 构建验证；胶丸右端“优化”按钮与右键菜单的真实点击未测；各 `codex/*` 分支只有本地提交，未合并、未推远端。

## 21:00–08:45 续作（2026-12-16→17）：三支集成 · 步骤 5 导出接线 · 静态链接构建 · 可交付包 · D3 合成帧原型

### 集成分支（`codex/resp-integration-20261216`，工作树 `preserved/resp-integration-20261216/work`）

| 提交 | 内容 |
| --- | --- |
| `e88094d` | 从 `preserved/source-main/repository` 的 dirty 5.10.23 树只读复制非 exe 源文件/测试/文档/ui，建立集成基线（未改动原 dirty 树） |
| `34e01e7` | 三支平移：流 B 19→28 列落进 5.10.23 版 `nm_exp.h/.cpp` 且保留 A3；流 A `nm_resp_capture`＋两份 schema/设计文档；流 C 观察器源码/exe/文档；设计文档 7 条口径修正写入 2.1/2.3/5.1/6.1/7.1 |
| `b8e5d9c` | 步骤 5：`ExpActSetResponse`、`ExpRespRecordPair`、`ExpExport` 仅在 `matched+ok+D3+input>=0+done>input+qpc_frequency>0` 且与 28 列动作行逐字段一致时填 `response_benefit`，否则 `null`，`recommended` 恒 false；新增 `nm_resp_bridge.h`、`tools/resp-export-selftest.cpp`；`nm_resp_capture` 扩到 13 项；新增 `diag/response-a2-pair` |
| `754c66a` | README 5.10.23 版本段 + `docs/build-5.10.23.md`（静态链接构建契约） |

### 验证（本轮实跑）

- 八个 C++ 自测全量重编：`exp-export`／`exp-write-a3`／`a3-pending-tail`／`exp-records`／`exp-actions`／`exp-act-response`／`resp-capture`（13/13）／`resp-export`（5 项），`-O2 -Wall -Wextra` 零告警、全部 PASS。
- 六个隔离根 Python 回归全部 PASS：生命周期句柄 64→64；场景 71 项；状态 10035 次 + 12 组 JSON；响应 13 项；可见性 48 状态/18 次切换；账本策略 15 项。
- 静态产物：`NotchMon.exe` 695,808 B／`nm.exe` 35,840 B，导入表只剩系统 DLL；`NotchMon.exe /status` 与 `/status --json` 均 rc=0（262 ms／137 ms），返回 5.10.23、快照新鲜、JSON 字段完整。
- 交付包 `preserved/resp-integration-20261216/delivery`：app（两个新产物 + 基线的 Sens/Guard/ini）、docs（测量设计、schema、测量报告、D3 口径）、tools（观察器与配对层）、README、`sha256.txt`、`manifest.json`、`verify.ps1`；自检 `VERIFY PASS`（12 文件哈希一致，`status_exit=0`）。
- 回执：`preserved/resp-integration-20261216/receipt.json`（8,104 B，含四个提交、产物哈希、导入表、运行时读数与未完成项）。

### 构建缺陷与修正

集成构建脚本原先不带静态链接，产物导入 `libstdc++-6.dll`、`libgcc_s_seh-1.dll`；本机这两个 DLL 既不在包内也不在 PATH，直接运行返回 `0xC0000135`（双击无反应）。已改为 `-static` 并把该硬要求写进 `docs/build-5.10.23.md`。对照：已部署的 5.10.22 与仓库内预编译 exe 均为零 MinGW 依赖。

### D3 合成帧通道原型（`codex/resp-d3c-20261217`，commit `3386de0`，未进主链接）

- 文件：`src/nm_resp_d3c.h/.cpp`（判定）、`src/nm_resp_d3c_win.h/.cpp`（DWM 采样）、`tools/resp-d3c-selftest.cpp`（12 用例）、`tools/resp-d3c-probe.cpp`、`docs/response-a2-d3-compose-channel.md`；12/12 自测与 13/13 既有配对层回归通过，零告警。
- 口径：帧取「内容侧自绘 ack」与「呈现侧 DWM 合成时钟」的交集，`k = ack<=qpcCompose ? 0 : ceil((ack-qpcCompose)/refresh)`，`present = qpcVBlank + k*refresh`，且必须观察到 `cFrame` 越过该帧才判 `Acquired`；`NoFrame/Unavailable/Invalid` 一律不升 D3。
- 实机：`channel_available=true`，refresh=16.6661 ms（60.00 Hz）；探针没有自绘 ack，返回 `no-frame`（`need=123 seen=4`），即通道给未知而不是编时刻；空闲 500 ms 只前进 1 帧，印证 DWM 按需合成。

### 仍开放（08:45 更新）

整应用启动/退出验收（生产实例 pid 17784 持有单实例互斥，未停它）；真实 `paired` 记录仍为零（观察窗内无真实 mouse_down）；UI/采集线程尚未实际调用 `ExpActSetResponse`／`ExpRespRecordPair`；D3 通道未进主链接、面板自绘 ack 未接 `uiPaintQpc`；内存动作总闸仍关闭；未部署 `D:\Wu`；工具链 zip 与 `tmp/` 残留未清理；五个 `codex/*` 分支仍只有本地提交。

## 2026-12-17 优化六条 · 集成分支 · 统一构建 · 部署 · 实机温度与 30 分钟同负载复测

### 六条工作流（均基于 `754c66a`，仅本地提交）

| 工作流 | 分支 / 提交 | 内容 |
| --- | --- | --- |
| 数据新鲜度与温度 | `codex/opt-fresh-20261217` @`007e05c` | `nm_status.h` 新增 `temp_err_code`/`temp_err_reason`/`taskbar_deferred`/`budget_cut`；Sens 七类 errCode、5 s 重试、Tjmax 回落 100；采样 600 ms 预算 `SAMP_BUDGET_MS`；TbTick 迁到 BELOW_NORMAL 外壳线程 `TbShellStart/TbShellStop`；installer 文件表补 `IntelMSR.bin` |
| 退出稳健性 | `codex/opt-shutdown-20261217` @`da0610d` | `JoinOwnedByDeadline` + `kExitTotalBudgetMs=15000`；`g_sampStage` 1–7 与 `g_sampQuit`/`g_ioQuit` 中段检查；AppWorkersStop 两轮 join |
| 自耗与卡顿 | `codex/opt-perf-20261217` @`32e134e` | `OptElevatedRefresh` 30 s 限频；`ExpRecentActionsImpl` size+mtime 缓存 |
| UI 设计审查（HIG） | `codex/opt-ui-hig-20261217` @`f87ebcd` | `COL_DIM`、`nm_format_text` 的 `if (esrc[0])` 与“温度暂无”、`docs/design-tokens.md`、`docs/design-review-hig.md` |
| 响应测量接线 + D3 | `codex/opt-resp-wire-20261217` @`2a3cfbd` | `nm_resp_wire.*`、`nm_resp_d3c*`；`RespWireBegin` 于 1984/2044/3678 行（DeepStartIo/StartScriptDirect/OptFastThread/AccFlushIo），`RespWireSettle` 于 3753/7563，`RespWirePaintAck` 于 `nm_panel.cpp:2774`；`NM_MEMORY_ACTIONS_ENABLED` 保持 0 |
| 配对观测验收 | 纯证据（无分支无提交） | `preserved/opt-paired-20261217/`（receipt.json、验收报告.md）：窗口内无完成信号，不回填 `t_done`，`matched` 候选仍为零 |

### 集成分支与构建

- `codex/opt-integrate-20261217`（工作树 `preserved/opt-integrate-20261217/work`）按 fresh → shutdown → perf → ui-hig → resp-wire 顺序 `--no-ff` 合并：`5a0f265`（无冲突）→ `a429fd1`（`src/NotchMon.cpp` 两处：600 ms 预算叠加 `g_sampStage` 与中段 quit 检查；`TbShellStop` 以 `tbShellOk` 并入两轮 deadline，日志加 `tbshell=%d`）→ `a808c00` → `9dc6e45`（`src/nm_status.h` 保留 `nm_sens_reason` 与 `if (esrc[0])` 条件输出）→ `6a5656f`。
- 统一构建：单 g++ 串行、`-O2 -s -static -municode`，4 产物 rc=0、0 warning、0 error，导入表仅系统 DLL。R1（`6a5656f`）NotchMon.exe `3ad68aab…1ed2`（1,442,304 B）、nm.exe `2ca096aa…440b`、NotchMonSens.exe `1479510c…bebf`、NotchMonGuard.exe `f21bbc4d…dd45`。
- 门禁三轮一致：C++ 自测 10/10（基线 8 + resp-d3c 2），R1 另跑 status-selftest 6032 checks PASS；Python 回归 6/6 首跑无超时。

### 部署与温度验收（通过）

- 备份：5.10.23 → `D:\Wu\NotchMon\diag\rollback-5.10.23-before-opt-20261217\`（NotchMon.exe `bfc17c07…390f` 695,808 B）；其后每轮部署前把上一轮存入 `rollback-opt-round1-20261217`、`rollback-opt-round2-20261217`。
- 载荷 4 exe + `IntelMSR.bin`（5,452 B，sha `30a5a302…ce12`）。生产目录此前无此文件，正是 `temp_source=none` 的直接现场原因（reader.log `PawnIO open/blob failed`，Sens errCode 4）。PawnIO 服务本已 RUNNING，未装驱动、未重启整机。`schtasks /end` 两任务后 `/run` 重启。
- 首次实机温度通过：`nm.exe status --json` 得 `temp_ok:true`、`temp_c` 45–47、`temp_source:"sens"`、`temp_err_code:0`；`reader.log` 有 `PawnIO open + blob loaded; Tjmax=100 ratio=31` 与 t01–t18 的 `198=0x000017C200001100`（0x198 倍频 1700 MHz），无 PawnIO/blob 报错。当前在线 R3：NotchMon pid 2712、NotchMonSens pid 7240（21:00 启动），NotchMon.exe sha `33acdc77…c510`。

### 30 分钟同负载对比（三轮实跑）

| 指标 | 改前基线（40 min） | R1（31 min） | R2（31 min） | R3（31 min，最终） |
| --- | --- | --- | --- | --- |
| ui stall | 14 次 2.0–2.5 s | 3 次 2062–2438 ms | 1 次 2079 ms | **0** |
| slow msg 0x000F 最大 | 7734 ms | 4781 ms | 13063 ms（blit 7125） | **0 条** |
| slow sampler | 230+，2782–5812 ms | 150，329–18375 | 181，312–5968（p50 844） | 42，344–5875（p50 906） |
| slow sample 最大 | 52250 ms | 63672 ms | 9500 ms | **2375 ms** |
| slow tickbreak/timer12 最大 | 13031 ms | 19016 ms | 10593 ms | 4750 ms（均在外壳线程） |
| watchdog delayed | 最大 5296 ms | 1 次 5921 | 6 次 3062–5687 | 2 次 3282/3547 |
| 快照年龄 p50/p95/max | 844 起；ledger 9765；queue 9781 | 953/4922/11641 | 766/4672/7828 | **594/1907/9734** |
| 快照年龄 <2 s 占比 | — | 74.05% | 78.82% | **94.94%**（fresh 98.88%） |
| 自耗 CPU（单核） | 约 0.5% | 0.462% | 0.499% | 0.612%（sens 0.005%） |
| 温度 | none | 158/158，45–47℃ | 170/170，42–46℃ | 178/178，40–46℃，sens |
| 主机 CPU p50/p95/max | — | 78.2/92.2/98.8 | 78.5/89.9/97.7 | 72.7/92.5/100 |

负荷注记：R3 窗口主机 CPU 中位 72.7% 略低于 R1/R2 的约 78，但 p95 92.5%、峰值 100%，178 样本中 116 个为 heavy 场景。

### 两轮追加调优（同分支本地提交）

- R2 `79a181e`：任务栏条离屏缓存（`TbCacheReset`/`TbRenderBar` + `TbPaint` 单次 BitBlt，DPI/设置变化与退出失效）。文字排版耗时归零（`render=0`），但唯一一次重绘 `total=13063 blit=7125`——饱和主机上 win32k 的 BitBlt 与取/释放 DC 被拉长；且采样线程被饿死 >3 s 使 `g_cpuInst` 过期、EMA 未过 85%，压力闸在最不该开的一拍开着。构建 sha：NotchMon.exe `9fcef4e8…8fc2`、nm.exe `80d727cb…9508`、NotchMonSens.exe `3fc4d522…816c`、NotchMonGuard.exe `34206d91…0365`。
- R3 `cf6b580`：`CpuPressed` 判据过期（>3 s 无采样）即按压力处理；跳过拍改 `ValidateRect(NULL)` 不取 DC；`TbMeasure` 按最长可能文本定宽，消除每秒一次跨进程 `SetWindowPos`（R2 `slow tickbreak … layout=4750`）。构建 sha：NotchMon.exe `33acdc77…c510`（1,442,816 B）、nm.exe `518f6d30…ea8c`、NotchMonSens.exe `f83c6e8a…e270`、NotchMonGuard.exe `a75d923c…4909`；C++ 10/10、Python 6/6 PASS 后部署。R3 结果：0 次 ui stall、0 条 slow msg、slow sample 最大 2375 ms、<2 s 占比 94.94%。

### 回滚

```
schtasks /end /tn NotchMonSens ; schtasks /end /tn NotchMonUI
copy /Y D:\Wu\NotchMon\diag\rollback-opt-round2-20261217\* D:\Wu\NotchMon\
schtasks /run /tn NotchMonSens ; schtasks /run /tn NotchMonUI
```

回 5.10.23 把目录换成 `diag\rollback-5.10.23-before-opt-20261217\`；`IntelMSR.bin` 可保留。回执与报告：`preserved/opt-integrate-20261217/receipt.json`、`report.md`；原始采集 `out/run30`、`out/run30-r2`、`out/run30-r3`。

### 仍开放（2026-12-17 21:40 更新）

hwsm-selftest 入口 wmain 链接失败（非门禁）；resp-wire 的 D3 端到端未在真实动作链路取证（t_input/t_fg/t_show 恒 −1，面板 ack 与 75 s 结算窗口解耦）；配对观测无完成信号不回填 `t_done`；installer 实打包是否携带 `IntelMSR.bin` 未确认；生产缺 Optimize.ps1/IdleScan.ps1 等 installer 其余载荷（历史即如此，未拷）；`NM_VER_STR` 仍为 5.10.23；R3 自耗 0.612% 单核略高于基线约 0.5%；全部 `codex/*` 分支仍只有本地提交。

## 2026-12-18 R4：任务栏条渲染移出 UI 线程 · 采样抗饿 · 收开放项（5.10.24）

- 分支/提交：`codex/opt-r4-20261217`（从 `cf6b580` 长出）@`dbe67b2`，仅本地提交；`+136/−86`（`src/NotchMon.cpp`、`src/nm_status.h`、`installer/installer.rc`、`tools/build-release.ps1`）。
- 过夜 R3 复读（`out/run30-r3night/ui.log.session`，191 min）：ui stall 5 次 2063–2453 ms，last msg 全 `0x000F`、`timer=1 painting=0`——`0x000F` 是 WM_PAINT（WM_TIMER 是 `0x0113`），不是定时器回调；同拍 `paint stages … render=2125–4765 blit=0`，耗时在 UI 线程 WM_PAINT 的 `TbRenderBar`（DrawTextW×2 / FillRect / RoundRect）。slow tickbreak 3610–9500 ms 全在外壳线程；`layout=4750/5719/5781` 是 TbLayout 的 timed 段（lk：SysTaskbar/GetWindowRect/FindWindowEx），`layout=0 pressed=1` 的 4719 ms 是 deferShell 分支的 `TbRaise(true)` SetWindowPos。
- R4 改动：① `TbFrame[2]` 双槽 + `g_tbPub` 原子发布；外壳线程 `TbPublishFrame`（CreateCompatibleDC/Bitmap + `TbRenderBar`，≥100 ms 记 `taskbar: shell render`）；UI 线程 `TbPaint` 只 `BeginPaint+BitBlt+EndPaint`（跳过拍 `ValidateRect(NULL)`）；paintMs≥250 ms → `g_tbPaintSlowUntil` 冷却 clamp(6×, 2–30 s)；② `WM_DPICHANGED` / `WM_SETTINGCHANGE` 只置 `g_tbFontDirty` / `g_tbColorDirty`，由外壳线程 TbTick 处理；③ TbTick 改由 `TbPublishFrame` 成功后 InvalidateRect；TbLayout 分段探针 `g_tbLkMs` / `g_tbSpMs`，`slow tickbreak` 日志加 `lk= setpos=`；④ `SampleThreadProc` BELOW_NORMAL→ABOVE_NORMAL；⑤ `NM_VER_STR` 5.10.23→5.10.24；⑥ `installer.rc` 加 `111 RCDATA "..\\dist\\payload\\IntelMSR.bin"`、`build-release.ps1` 载荷与 portable 列表补 `IntelMSR.bin`。
- 构建与门禁：单 g++ 串行 `-O2 -s -static -municode`，4 产物 rc=0、0 warning、0 error；R4 SHA：NotchMon.exe `03da1caf…fa58`（1,443,328 B）、nm.exe `5d601532…efa8`、NotchMonSens.exe `14da19c3…7f03`、NotchMonGuard.exe `ed8a77fd…1b2f`。C++ 10/10 PASS、Python 6/6 PASS。`hwsm-selftest` 根因 `wmain` 缺 `-municode`：修好后 `-static -municode` 编译 rc=0（50,688 B），`hwsm-selftest.exe 6` exit=0 输出 `Local\HWiNFO_SENS_SM2 3712 6`。
- 部署与温度：备份 R3 → `diag\rollback-opt-round3-20261217\`；部署 4 exe + IntelMSR.bin（SHA 校验）；`schtasks /end` → 拷贝 → `/run`；在线 NotchMon pid 11228（02:07:39）、Sens pid 1756（02:07:38）；`nm.exe status --json` version=5.10.24、temp_ok=true 45℃ sens err=0。
- installer 实打包验证（隔离目录 `tmp/inst-verify`，未动 work/dist）：真实 `installer.rc` + 11 个载荷 `windres` rc=0 → `g++` 链接 rc=0 → `/extractonly` 提取 11 个文件 SHA-256 全 MATCH（IntelMSR.bin 5,452 B `30a5a302…ce12`）。带 manifest（requireAdministrator）的 exe 启动会弹 UAC，提取用去掉 `1 24 "installer.manifest"` 一行、其余完全相同的 rc；`build-release.ps1` 未整跑（g++/windres 硬编码 `E:\app\MinGW\bin`）。
- 30 分钟 R3→R4 对比（均 31 min 窗口，原始 `out/run30-r3`、`out/run30-r4`）：

| 指标 | R3（21:01–21:32） | R4（02:08–02:39） |
| --- | --- | --- |
| ui stall | 0 | 0 |
| slow msg 0x000F | 0 | 0 |
| slow sampler | 42（<1 s 24 / 1–3 s 13 / ≥3 s 5），max 5875 | 2（<1 s 1 / 1–3 s 1 / ≥3 s 0），max 1125 |
| slow sample | 11，max 2375 | 6，max 985 |
| slow tickbreak / timer12 | 6，max 4750 | 3，max 485（layout=0 lk=0 setpos=0；485 与 shell render 同拍） |
| taskbar 新日志 | — | shell render 485 ms (418x46) ×1；paint skipped ×1；resumed ×1；paint stages 0；slow paint 0；deferred/resumed 68/69 |
| watchdog delayed | 2，max 3547 | 0 |
| 快照年龄 p50/p95/max（<2 s） | 594/1907/9734（94.94%） | 547/1000/1516（100%；fresh 100%） |
| 采样器年龄 p50/p95/max | — | 1547/2000/2516 |
| 自耗 CPU（单核） | 0.612%（sens 0.005%） | 0.481%（sens 0.002%；8.953 s/1859.8 s） |
| 温度 | 178/178 40–46℃ sens | 177/177 44–48℃ sens |
| 主机 CPU p50/p95/max | 72.7/92.5/100 | 95.5/100/100 |
| scene | heavy 116/178 | heavy 172/177 |

- 自耗增量查证：R2→R3 仅 +26/−7 行，无新增每秒路径；R4 在更重主机（p50 95.5）下自耗反降到 0.481%。逐线程原始计数器（`Win32_PerfRawData_PerfProc_Thread`，15.625 ms 粒度、和 3.14 s 仅对账进程增量的 35%）相对份额：外壳线程 Tid 16952 ≈54%、采样/IO 线程 Tid 7864 ≈29%、主界面线程 Tid 16400 ≈2.5%。结论：0.612% 与 0.5% 的差是宿主负荷条件相关的调度/测量波动，不是某条代码增量。
- 理论上界（硬约束判据）：宿主 p50 95.5、p95 100 时，采样线程每 1 s 拍的系统查询受调度片支配；R4 已把 ≥3 s 事件压到 0，但 1–2.5 s 拖尾仍在（sampler_age max 2516 ms），判为不可再降。复现判据：同一 collect30+analyze30 流程，若慢拍全落在采样线程/外壳线程且 ui stall 为 0，即属宿主调度而非本进程缺陷。
- 仍开放：resp-wire D3 端到端未在真实动作链路取证（保留登记）；配对观测无完成信号不回填 `t_done`；生产目录缺 installer 其余载荷（历史即如此）；`build-release.ps1` 未整跑；全部 `codex/*` 分支仅本地提交。
- 回滚：`D:\Wu\NotchMon\diag\rollback-opt-round3-20261217\`（R3 4 exe + ini）；命令见 receipt.json `rollback_commands.r4_to_r3`。

## 2026-12-21 R5：发布收敛 5.10.25（安全闸验收留关 · D3 回填 · build-release · 文档/HIG）

- 分支/提交：`codex/opt-release-20261221`（从 `dbe67b2` 长出）@`d62045f`，作者 HolyMelody <2798425127@qq.com>，15 文件 +1286/−118；annotated tag `v5.10.25`（object `2f8fcf9…`）；`release/5.10.25` 与 `v5.10.25` 已推 gitee（`xyh0817/NotchMon`）与 GitHub（`HolyMelody/NotchMon`，经 127.0.0.1:7890 代理）并 `ls-remote` 核实同 SHA；**`master` 未动**（`preserved/source-main/repository` 是 dirty master 工作树，禁改），发布线用 release 分支 + 标签。
- 安全闸：`NM_MEMORY_ACTIONS_ENABLED` **保持 0**（`guard: paused`）。隔离验收（`preserved/opt-release-20261221/tmp/iso`：宏=1、互斥 `Local\NotchMonUI_r5iso`、状态映射 `Local\NotchMon_Status_r5iso`、独立 root/data/diag、params.json `avail_low_mb=8000 / hardfault_high_s=100 / standby_purge_mb=50 / cooldown_normal_s=60`）触发 22 s 命中；非提权走委派路径：写 `diag\guard_request.flag`（cmd=4）+ `schtasks /run /tn NotchMonOptimize`，30 s 间隔共 4 次（10:40:21/10:40:53/10:41:25/10:41:55）→ 10:42:29「委派 4 次都没等到成功回执，本轮放弃」；「并发护栏 关闭，跳过（队列高于 3×核数）」也按预期出现。真实 `NtSetSystemInformation(4)` 需管理员令牌，非提权会话未执行（动作本体影响/恢复未验）。生产未受影响（无 guard_request.flag）。生产 samples.csv 28,164 行中 `avail<800` 113 拍、`avail<800 且 hardfault>2000` 56 拍（min avail 105、max hardfault 194,865/s）→ 现阈值真实负载会命中，不能声称正常负载不误触发；宏=0 部署后状态 paused、只观察不动作。开闸缺：提权真实动作 + 外部观察器配对响应改善证据（多时段、保留负结果）。
- 响应闭环：`RespWireSettle` 无 ack 时登记待结算，`RespWirePaintAck` 按 `respwire::AckAcceptedForD3`（QPC/tick 不早于开始、tick 差 ≤10 s）接受后 `WaitComposeAfterAck(≤150 ms)` → `FinalizeD3` 写 `actions.csv` 尾 9 列 + `resp_pairs.csv` + ui.log `resp-wire:` 行；超窗弃置回 -1；新增 `RespWireSetLog` 由 NotchMon.cpp 注册；新增 `tools/resp-wire-selftest.cpp`（11 检查）。隔离端到端（iso 宏=1）：PostMessage 消息窗 `WM_COMMAND ID_M_PANEL(1010)` 开面板 + `ID_M_OPT(1002)` 触发 OptFastThread，ui.log `settle pending` → `D3 t_done=470406046935 (level=D3 status=ok src=dwm-compose:frame=3:k=0:refresh=166661)`，动作行与 resp_pairs.csv 同值（action ok=0 mb=0 ms=16 purge=0 trims=0 pressure=0）。生产（宏=0）不产生动作行，生产 D3 **未取证**；产品内 `t_input/t_fg/t_show` 恒 -1、`match=n/a`，`ExpExport response_benefit` 仍被配对门槛挡住；`nm.exe` 无动作 CLI，生产需人工点一次「优化」（右键/ Win+Alt+O）受 UIPI 限制。
- build-release 整跑：`tools/build-release.ps1` 工具链默认项目内 `preserved/resp-integration-20261216/toolchain/mingw64/bin`（`-ToolchainBin` 覆盖）、`-BinDir`、`-NoManifest`、11 项载荷清单 sha256、版本宏改临时头 `installer\_appversion.h`（PS7 下 `-DAPPVERSION=L\"…\"` 引号失效）、`-UUNICODE -U_UNICODE` 消警告 → 0 warning 0 error。成品：`NotchMon-5.10.25-setup.exe` 1,866,752 B `1e27f240…`、`-setup-nomanifest.exe` 1,866,240 B `e7ece80e…`、`-portable.zip` 662,057 B `c5ad5aa1…`、`release-manifest-sha256.txt`（留档 `preserved/opt-release-20261221/release/`）。nomanifest 版 `/extractonly` exit=0，提取 11 文件 sha256 11/11 一致，IntelMSR.bin 5,452 B `30a5a302…ce12`。生产 `D:\Wu\NotchMon` 补 6 项缺载荷（Optimize.ps1、IdleScan.ps1、README.md、setup-optimize-task.ps1、tools\setup-ui-task.ps1、tools\setup-guard-task.ps1）+ uninstall.ps1（新增删 NotchMonUI 任务与恢复提示），逐文件 SHA 校验；`uninstall.ps1 -DryRun` 只读 PASS（识别自启键、4 任务、2 进程）。
- 构建/门禁/部署：单 g++ 串行 `-O2 -s -static -municode`，4 产物 0 warning：NotchMon.exe 1,445,888 B `8a044822…a1c5`、nm.exe 36,864 B `0a9ea35e…cc25`、NotchMonSens.exe 52,224 B `596fe737…55d4`、NotchMonGuard.exe 49,152 B `4bdf92a8…7f5a`（nm.exe 非确定构建，各次 sha 不同）。C++ 门禁 11/11 PASS（基线 10 + resp-wire-selftest）、0 warning；Python 6/6 PASS。10:44:37–10:44:50 备份 R4 六件 → `diag\rollback-opt-round4-20261221\`，停任务、拷 4 exe + 7 脚本、`/run`；NotchMon pid 6668（10:44:44）、Sens pid 7892；`nm status --json` version=5.10.25、temp_ok=true 46℃ sens err=0、guard=paused、snap_age=953、elevated=true。
- 31 分钟部署后观测（`preserved/opt-release-20261221/out/run30-r5`，10:45:15–11:16:15，177 样本）：ui stall 0；slow msg 0；slow sampler 6（312/1140/937/625/391/579，全 <1.5 s，无 ≥3 s）；slow sample 0；slow tickbreak/timer12 各 1×203；watchdog 0；快照年龄 p50/p95/max 500/953/1281（<2 s 100%，fresh 100%）；采样器年龄 p50/p95/max 1500/1969/2375；自耗 0.467%（sens 0.002%；8.688 s/1860 s）；温度 177/177 39–48℃ sens；主机 CPU p50 56.9 / p95 99.8；scene heavy 57 / other 120；taskbar deferred/resumed 58/58；GDI/User 35/14 不增长；self_resp_max 32 ms；guard 无请求/动作。R4 参考：ui stall 0、slow msg 0、slow sampler 2 max 1125、slow sample 6 max 985、自耗 0.481%、温度 44–48、主机 CPU p50 95.5——两轮负载不同，慢采样不可直接同比。
- 文档与 HIG B：新增 `docs/install.md`、`docs/troubleshooting.md`、`docs/longrun-7d.md`、`docs/CHANGELOG-5.10.25.md`、`tools/health-summary.ps1`（只读汇总 ui.log/samples.csv/guard.log + 当次 nm status；温度历史/快照年龄历史/自耗 CPU 标注 n/a 依据）；长跑起点记录 **2026-12-20 21:40:37**（R4 启动；5.10.25 于 10:44:44 重启后新窗口起算），未加计划任务。HIG B：B1 已改（关闭命中区 28×28，外扩 PX(4)）、B3 已改（处理器/内存/温度）；B2 不适用、B4 非零成本、B5 已符合（理由写入 `docs/design-review-hig.md` §5）。
- 回滚：`schtasks /end /tn NotchMonSens ; schtasks /end /tn NotchMonUI ; copy /Y D:\Wu\NotchMon\diag\rollback-opt-round4-20261221\* D:\Wu\NotchMon\ ; schtasks /run /tn NotchMonSens ; schtasks /run /tn NotchMonUI`。回执与报告：`preserved/opt-release-20261221/receipt.json`、`report.md`、`archive-section.md`。
- 仍开放：安全闸开闸与真实动作/配对证据；生产 D3 人工一次取证（右键/热键）与外部观察器配对基线；真实安装器 `/quiet` 安装与 `Uninstall.exe /uninstall` 未演练；安装包无签名；`nm.exe` 非确定构建；PawnIO 安装来源不在仓库。

## 2026-12-21 R6：发布收尾 5.10.26（提权真实 cmd=4 取证 · 观察器接入实测负结果 · 可重现构建 · 安装器 clone 演练）

- 分支/提交：`codex/opt-release2-20261221`（从 `d62045f` 长出）@`06075be39251b687218837a5f1e5e92b32c6b71a`，作者 HolyMelody <2798425127@qq.com>，5 文件 +63/−17（`docs/CHANGELOG-5.10.26.md` 新增、`docs/install.md` 更正 guard 描述、`src/nm_safety.h` 注释、`src/nm_status.h` 5.10.26、`tools/build-release.ps1` 可重现构建）；annotated tag `v5.10.26`（object `f13850ed0fb6ed33d45eff68ceab7ae574c9db52`）；`release/5.10.26` 与 `v5.10.26` 已推 gitee（`xyh0817/NotchMon`）与 GitHub（`HolyMelody/NotchMon`，经 127.0.0.1:7890）并 `ls-remote` 核实同 SHA；**`master` 未动**。输出目录 `preserved/opt-release2-20261221/`。
- **A1 提权真实 `cmd=4`（成功）**：本会话非提权（Administrators 为 deny-only / Medium IL），`schtasks /create ... /rl highest` 返回 `ERROR: Access is denied.`。改用现成提权任务 `NotchMonPurge`（Highest，用户 xyh）做受控试验：把 `D:\Wu\NotchMon\NotchMonGuard.exe` 临时换成宏=1 构建（52,736 B，sha256 `91d06b28…2ca8`；仅 `nm_safety.h` 宏=1）→ 写 `diag\guard_request.flag`（`cmd=4`）→ `schtasks /run /tn NotchMonPurge`（11:27:04.325）→ 读回执 → 立即还原原 exe 并校验 sha 与原始 `4bdf92a8…7f5a` 一致、删请求文件。结果：`guard_ack.log` 新增 `11:27:05 launch pid=15184 elevated=1`、`11:27:07 cmd4 status=0x00000000 free=6609MB -> 6832MB`；Win32_PerfRawData_PerfOS_Memory 前后：可用 6666.5→6887.7 MB（+221 MB）、待机正常优先级 5226.2→18.2 MB、待机保留 69.4→0.1 MB、cache 271.2→225.5 MB；NotchMonGuard 进程退出无残留；生产 NotchMon 6668 / Sens 7892 与 `guard: paused` 全程未受影响。冷却/退避/放弃沿用 5.10.25 隔离验收（委派 4 次 → 放弃 → 冷却，`out/iso-safety-extended.txt`）。证据：`out/elevated-cmd4-evidence.txt`、`run-elevated-cmd4.ps1`。
- **A2 观察器接入真实动作链路（一轮，负结果）**：`response-a2-observe.exe --duration-ms 10000`（被动 WinEvent+鼠标钩子，只读）与隔离宏=1 实例的真实动作（PostMessage `ID_M_OPT` → D3 `t_done=496666035706`）+ 真实前台应用（Notepad 起窗、真实 mouse_down/up、foreground）同窗；`response-a2-pair.exe <csv> 10000000 samples.csv actions.csv <pid> ...` 输出：`events=13 downs=2 samples=18 actions=1 candidates=3 paired=0 incomparable=3 unpaired=0`；3 个基线候选全部 `incomparable-scene`；两个 action trial 的 `t_input` 取自点到 Notepad 的鼠标事件（`496679550090` / `496683217554`，晚于 `t_done`），锚点不一致。对照 `docs/动态控制证据与验收-2026-12-15.md`「系统效果验收」：① 同一真实前台应用 — 未满足（鼠标输入在 Notepad，动作/D3 属隔离 NotchMon，同一次交互未锚定）；② 同一供电模式/温度区间/负载相近 — 未满足（incomparable-scene）；③ 多个相邻时段重复并保留负结果 — 未满足（仅 1 个 10 s 窗，负结果已保留）；④ 比较 p50/p95、停顿、读盘缺页 — 未满足（无有效配对、无两轮分布）；⑤ 不得用清空待机/裁剪/杀进程/压力负载制造改善 — 遵守。证据：`out/observe-r1-evidence.txt`、`out/observe-r1/{events.csv,pair.json}`、`run-observer-pass.ps1`。
- **安全闸**：`NM_MEMORY_ACTIONS_ENABLED` **保持 0**（`guard: paused`）；`docs/CHANGELOG-5.10.26.md` 写明新证据与缺口；`docs/install.md` 更正 `NotchMonGuard.exe` / `NotchMonPurge` 描述（读 `diag\guard_request.flag` 的 `cmd`：4=全部待机、缺省 5=低优先级待机；宏=0 只写 `blocked:` 行）。
- **B 生产 D3 取证（阻断）**：宏=0 快车道在 `RespWireBegin` 前只读早退，不写 `actions.csv`/`resp_pairs.csv`/`resp-wire: D3` 行；生产 `data/` 只有 export/import/runs.csv/samples.csv，`ui.log` 无 resp-wire 行；非提权脚本向提权生产进程 PostMessage 受 UIPI 拦截。未为测试给产品加脚本入口；需用户在生产实例点一次优化（右键托盘/任务栏条「优化」或 `Win+Alt+O`）——且该动作只在开闸（宏=1）构建上才会产出 D3 行，当前 5.10.26 宏=0 点了也只记 `fast lane: read-only pause`。
- **C 安装器 clone 演练（PASS，含边界）**：非提权会话写 HKLM 与建 HIGHEST 任务不可行；`installer\` 与 3 个 task ps1 克隆到 `tmp\inst-clone`：改名（`NotchMonCloneUI/Optimize/Purge`、注册表键 `…\Uninstall\NotchMonClone` 落 HKCU 代 HKLM、快捷方式 `NotchMonClone.lnk`、开始菜单目录 `NotchMonClone`）、`StopRunning()` 去掉 `taskkill /f /im NotchMon.exe|NotchMonSens.exe`（不杀生产）、task 脚本去掉 UAC RunAs 与 `/rl HIGHEST`、UI 脚本不杀任何 NotchMon 进程。`setup-clone.exe /quiet /dir=<tmp\inst-clone\root\app>` exit=0：11 载荷全在、桌面与开始菜单快捷方式已建、HKCU 卸载键（DisplayVersion 5.10.26-clone、UninstallString 正确）已写、HKLM 未写；clone NotchMon.exe 启动时因生产已运行被单实例挡回（`diag/ui.log`：`second instance blocked, exiting`）。任务落点：非提权下 `setup-ui-task.ps1`（ONLOGON）`ERROR: Access is denied.`，`setup-optimize-task.ps1`（Limited）与 `setup-guard-task.ps1`（ONCE，无 HIGHEST）可建成 Limited 任务；安装器隐藏调用未生成任务（忽略失败），手动跑 clone 脚本后 `NotchMonCloneOptimize`（Limited/Interactive）、`NotchMonClonePurge`（ONCE）存在、`NotchMonCloneUI` 不存在。`Uninstall.exe /uninstall /quiet` exit=0：安装目录整棵删除、两份快捷方式删除、HKCU 键删除、三个 clone 任务查询均 `cannot find`、无 `nm_uninst_*.exe` 残留；生产 4 任务（UI/Sens Running、Optimize/Purge Ready）、进程 6668/7892 与 `D:\Wu\NotchMon` 全程未受影响。边界：非提权下无法验证 HKLM 卸载键与 HIGHEST 任务的真实落点（生产安装由提权安装器完成；生产当前无 HKLM 键）。证据：`out/installer-clone-evidence.txt`。
- **D 可重现构建（app 4/4 一致；安装器 3 项中 2 项一致）**：`tools\build-release.ps1` 的 `nm.exe`/`setup.exe`/`setup-nomanifest.exe` 链接统一加 `-Wl,--no-insert-timestamp`（`Start-Process` 传参，绕开 PS 把 `-Wl,--no-insert-timestamp` 当缺参解析），portable zip 先把所有条目 Creation/LastAccess/LastWrite 时间统一为 `2026-12-21 00:00:00` 再 7z 打包（本机 7z 21.03 的 zip 不接受 `-mtc/-mta`，报 System ERROR）。`build-app.sh` 连续两次构建 to `build/app` 与 `tmp/rep2/app`：4 产物 SHA-256 全部相同——NotchMon.exe `645c878f…7422`（1,445,888 B）、nm.exe `6defe736…ef8f`（36,864 B）、NotchMonSens.exe `8252cd88…c49`（52,224 B）、NotchMonGuard.exe `5420edba…c522`（49,152 B）。`build-release.ps1 -BinDir … -NoManifest` 连续两次：`NotchMon-5.10.26-setup.exe` `4db2550e…fdbe`（1,866,752 B）、`-setup-nomanifest.exe` `5c2daa38…e52d`（1,866,240 B）、payload `nm.exe` `6defe736…ef8f` 一致；`-portable.zip`（662,033 B）两次字节不同（`e01de229…` vs `41a51658…`），解包 22 文件 SHA 全一致——zip 容器非逐字节确定，如实记录。安装包**未签名**。
- **门禁**：C++ 11/11 PASS、0 warning（`out/gate-cpp.txt`）；Python 6/6 PASS（`out/gate-python.txt`）；最终 `NotchMon-5.10.26-setup.exe /extractonly tmp\extract-final` exit=0，提取 11 文件 SHA-256 与 manifest 11/11 一致（`out/extractonly-check.txt`）。
- **部署**：`deploy-r6.ps1` 12:02:31–12:02:48：R5 六件（NotchMon.exe `8a044822…`、nm.exe `0a9ea35e…`、NotchMonSens.exe `596fe737…`、NotchMonGuard.exe `4bdf92a8…`、NotchMon.ini、IntelMSR.bin）备份到 `diag\rollback-opt-round5-20261221\`；`schtasks /end` → 拷 4 exe（SHA 逐一核对）+ 7 载荷 → `/run`；NotchMon pid 5532（12:02:42）、Sens pid 16592（12:02:41）；`nm status --json` version=5.10.26、elevated=true、temp_ok=true 47℃ sens err=0、guard=paused。
- **31 分钟部署后观测**（`out/run30-r6`，12:03:03–12:34:03）：179 样本：ui stall 0；slow msg 0；slow sampler 29（312–2532 ms，p50 469 / p95 1625，全 <3 s）；slow sample 4（max 500）；slow tickbreak/timer12 各 16（max 1484）；watchdog delayed 8（3094–5062 ms，宿主 CPU 重时看门狗自身被饿）；快照年龄 p50/p95/max 578/1250/2969（<2 s 97.21%，fresh 100%）；采样器年龄 p50/p95/max 1578/2562/4110；自耗 0.579%（sens 0.002%；10.765 s / 1860.2 s）；温度 179/179 46–50℃ sens；主机 CPU p50 89.5 / p95 100（重）；scene heavy 151 / other 18 / unknown 10；tb deferred/resumed 85/85；GDI/User 35/14 不增长；self_resp_max 78 ms；guard 无请求/动作，ui.log 无 fast lane / resp-wire 行。R5 参考（主机 CPU p50 56.9）：ui stall 0、slow sampler 6 max 1140、slow sample 0、watchdog 0、快照 <2 s 100%、自耗 0.467%、温度 39–48℃——两轮负载不同（R6 更重），慢采样/看门狗不可直接同比；稳定项：ui stall 0、slow msg 0、≥3 s 慢采样 0、fresh 100%、GDI/User 不增长、guard 无动作。
- 回滚：`schtasks /end /tn NotchMonSens ; schtasks /end /tn NotchMonUI ; copy /Y D:\Wu\NotchMon\diag\rollback-opt-round5-20261221\* D:\Wu\NotchMon\ ; schtasks /run /tn NotchMonSens ; schtasks /run /tn NotchMonUI`。回执与报告：`preserved/opt-release2-20261221/receipt.json`、`report.md`、`archive-section.md`。
- 仍开放：安全闸开闸（缺同前台应用、同场景/负载、多相邻 75 s 时段重复的 matched 配对 + p50/p95 改善）；生产 D3 需开闸构建 + 人工点一次优化；portable.zip 非逐字节可重现；安装包未签名；非提权会话无法实测 HKLM 卸载键与 HIGHEST 任务落点；PawnIO 安装来源不在仓库。

## 2026-12-21 R7：发布收尾 5.10.27（配对响应实验负结果 · G3 `nm.exe optimize` · portable.zip 逐字节确定 · 真实安装包演练）

- 分支/提交：`codex/opt-gate-20261222`（从 `06075be` 长出）@`3da131f7a7f84541af2a6ee4b738e3212596c3c7`，作者 HolyMelody <2798425127@qq.com>，8 文件 +425/−26（`docs/CHANGELOG-5.10.27.md` 新增、`docs/install.md` 4.3 nm.exe optimize + 6.1 卸载权限边界、`src/nm_safety.h` 注释、`src/nm_status.h` 5.10.27、`src/nm.cpp` optimize 子命令、`src/NotchMon.cpp` OptRequestPollIo/WM_NM_OPTREQ、`tools/build-release.ps1` 改调 mkzip、`tools/mkzip-deterministic.py` 新增）；annotated tag `v5.10.27`（object `dfa0dabaf6257d05b9cd4bcd19a6eac634b01fd7`）；`release/5.10.27` 与 `v5.10.27` 已推 gitee（`xyh0817/NotchMon`）与 GitHub（`HolyMelody/NotchMon`，经 127.0.0.1:7890）并 `ls-remote` 核实同 SHA；**`master` 未动**（gitee master `cff786d6…`）。输出目录 `preserved/opt-gate-20261222/`。
- **配对响应实验（负结果，安全闸维持关闭）**：预登记 `out/gate-pair-preregistration.md`（6 动作 + 6 基线时段交替、相邻 75 s、间距 240 s、两臂同一面板固定点 (950,650) 真实左键点击）；隔离实例 `5.10.26-gateiso`（新源码重编，宏=1，映射 `Local\NotchMon_Status_gateiso`、互斥 `Local\NotchMonUI_gateiso`）。干跑 (950,650)：observer 记 `mouse_down,hwnd=0x82058e,pid=14744,950,650`、97 次 `wm_null_ok` 全落面板、点击触发动作并出 D3（`out/obs-t4/events.csv`）。
  - pair6（13:27:13，runner 9500，iso 9524，t0=1797830833）：slot0 r0–r3 干净（97/98/98/97 落面板 `0xf605f8/9524`），actions t0=1797830836、`fast lane: … purge=0 trims=0 ms=16 … elev=0`、D3 t_done=568272065863；r4 起前台被 Doubao/SampanMusic/explorer/cmd 抢走，3 次 `panel2: closed by user`，`idle_ms=16`。中止（`out/pair6/BLOCKER.md`、`run.log`、`slots.csv`、`s0-*.csv`）。
  - pair7（13:53:50，iso 13488，runner 11244，t0=1797832457）：slot0 r0 干净（98 次落面板 `0xc805ee/13488`）；actions 行 t0=1797832463、D3=584554090974、`fast lane: pressure skip purge/trims (cpu=81 …) … elev=0 pressure=1`；r1 起被 Chrome(0x95042c/8368) 抢走；13:55:08、13:55:20 两条额外 actions 行（t0=1797832508/1797832520，D3=584980910687/585125072736）系用户回桌面后真实点击误中置顶面板「一键优化」；随后 3 次 `panel2: closed by user`。中止（`out/pair7/run.log`、`slots.csv`、`s0-*.csv`）。
  - 差哪条：① **判据 V 不满足**——隔离宏=1 实例非提权，`elev=0`、`purge=0`、`trims=0`，压力时 `fast lane: pressure skip purge/trims` 只读早退（`OptPurgeStandby` 需 `SeProfileSingleProcessPrivilege`）；② **≥6 个相邻 75 s 时段交替未完成**（0 组有效配对）——置顶面板遮挡屏幕中心，用户活跃时真实点击误触/关面板；③ 无动作臂没有与 D3 同级的完成信号，p50/p95 只能以 observer `--probe-ms` 的 WM_NULL 往返时延作两臂共同代理量（不是首帧）；④ 口径（`docs/动态控制证据与验收-2026-12-15.md` 1.4 节）：NotchMon 自身点击/消息回执只证明 NotchMon 处理了自身输入，不能外推为其他应用响应，D2 通知不等于首帧。→ `NM_MEMORY_ACTIONS_ENABLED` 保持 0，`guard: paused`。
- **G3 脚本入口 `nm.exe optimize`**：`nm optimize [--wait [秒]] [--open-panel] [--root 目录]`（别名 `opt`）→ 校验目录/快照（rc=2/3）→ 写 `diag/opt_request.tmp` 后 `MoveFileExW(REPLACE_EXISTING|WRITE_THROUGH)` 成 `diag/opt_request.flag`；界面 `OptRequestPollIo` 消费（拒绝重解析点、>15 s 陈旧丢弃、读后先删防重放、正文须 `opt=1`）→ `PostMessage(WM_NM_OPTREQ)` → `DoOptimize()`；`--wait` 轮询 `diag/ui.log` 新增区取 D3 行并回显 `actions.csv`/`resp_pairs.csv` 末行，rc 0/4。隔离宏=1 实例 `nm.exe optimize --wait 25 --open-panel` rc=0 约 2 s：`opt request: consumed (panel=1) -> WM_NM_OPTREQ`、`fast lane: … purge=0 trims=0 ms=15 … elev=0 pressure=1`、`resp-wire: D3 t_done=575449050589 (level=D3 status=ok src=dwm-compose:frame=2:k=0:refresh=166661)`，`actions.csv` 与 `resp_pairs.csv` 末行 t_done 同值 575449050589；负路径（陈旧 flag → `stale flag dropped (age=60970 ms)`；坏正文 → `bad body ignored`；`--root C:\Windows` → rc=2；panel=0 → settle pending 无 D3）均按预期。生产（宏=0）实跑 `nm.exe optimize --wait 12 --open-panel` → rc=4（12 s 超时，consumed=1 fast=1），`ui.log`：`opt request: consumed (panel=1) -> WM_NM_OPTREQ`、`panel open: 109 ms`、`fast lane: read-only pause f0=3873 f1=3873 f2=3873 ms=0`——入口可用但宏=0 只读早退，生产 D3 证据要等开闸后再跑（`out/g3-prod-attempt.txt`）。
- **portable.zip 逐字节确定**：新增 `work/tools/mkzip-deterministic.py`（stdlib zipfile：条目字典序、固定时间 `(2026,12,21,0,0,0)`、`create_system=0`、文件 `external_attr=0x20`、目录 `0x10`+STORED 空体、deflate 9、无 extra/comment、`os.replace`）；`build-release.ps1` 改调它。单测 3 次 sha 全等 `13125181…d767f9`（`7z t` 25 条目 OK，`testzip()` None）；build-release 两轮（13:57:37 / 13:58:29）三包 sha 一致：`NotchMon-5.10.27-setup.exe` `ff27a2ba…bf9a65`（1,901,056 B）、`NotchMon-5.10.27-setup-nomanifest.exe` `5157f895…fdb7e52e`（1,900,544 B）、`NotchMon-5.10.27-portable.zip` `5c6e654b…b29abc6`（701,352 B）。安装包**未签名**。
- **真实安装包演练（PASS + 边界）**：正式 `setup.exe`（requireAdministrator）非提权会话 `Process.Start` 报 Win32 740 → 用同源同载荷 `NotchMon-5.10.27-setup-nomanifest.exe /quiet /dir=…\tmp\inst-real\root\app` exit 0、81 s，11 载荷 sha 与 `build/app` 全同（另多 `Uninstall.exe`）。安装期间两次 UAC 被批 → `setup-ui-task.ps1`/`setup-optimize-task.ps1` 提权执行 → `NotchMonUI`（14:00:51）、`NotchMonOptimize`（14:02:08）被改指测试目录且 `RunLevel=HighestAvailable`（HIGHEST 落点实证）；`NotchMonSens`/`NotchMonPurge` 未动；`AddUninstallKey` 非提权失败 → HKLM 卸载键未创建（`Test-Path` False；提权写 HKLM 未实测）。副作用：`setup-ui-task.ps1` 的 `Stop-Process NotchMon` 杀了生产 `NotchMon.exe`（pid 5532），Sens 16592 未动；桌面/开始菜单 lnk 被改指测试目录。卸载（非提权 `Uninstall.exe /uninstall /quiet`）exit 0、12 s：测试目录与快捷方式删除；4 任务 `schtasks /delete` Access denied → 未删；提权测试实例 15340 存活（→ 卸载需同权限）。恢复：`-Verb RunAs` 60 s 无 consent/无日志 → 走 `NotchMonPurge`（HighestAvailable）：临时把 `D:\Wu\NotchMon\NotchMonGuard.exe` 换成 `restore-helper.exe`（sha `f19a420a…774e75`）→ `elevated=1`、taskkill rc=0、4 任务从备份 XML（`out/inst-real/clean-tasks/`，原备份 `out/inst-real/backup/tasks/*.xml` UTF-16 含空行）`schtasks /create /f` rc=0、开始菜单快捷方式按备份原样恢复（目标 `C:\Temp\nm_inst\NotchMon.exe`）、`schtasks /run /tn NotchMonUI` rc=0；还原 guard exe（sha `5420edba…cac522` 一致）；核对 4 任务 → `D:\Wu\NotchMon\…`、进程 10688/16592、`nm status --json` 5.10.26 `elevated=true` `guard.state=paused`、生产 exe sha `645c878f…` 未变。证据：`out/inst-real/{before.txt, after-install.txt, after-uninstall-nonelev.txt, drill.log, restore-elevated.log, restore-helper.cpp, restore-prod.ps1}`。
- **门禁与可重现**：C++ 11/11 PASS（`out/tests-summary.txt`）、Python 6/6 PASS（`out/python-tests-summary.txt`），0 warning；`build/app` vs `tmp/rep7/app` 4/4 SHA 相同（`out/repro-app-compare.txt`）：NotchMon.exe `1b25a681…c003f4`（1,446,912 B）、nm.exe `98f8f1cd…a3f9b6`（70,144 B）、NotchMonSens.exe `8252cd88…d1c49`、NotchMonGuard.exe `5420edba…cac522`。
- **部署**：`deploy-r7.ps1` 14:14:17–14:14:30：备 R6 六件（NotchMon.exe `645c878f…`、nm.exe `6defe736…`、NotchMonSens.exe `8252cd88…`、NotchMonGuard.exe `5420edba…`、NotchMon.ini、IntelMSR.bin）到 `D:\Wu\NotchMon\diag\rollback-opt-round6-20261222\`；`schtasks /end` → 拷 4 exe（逐一核对 sha）+ 7 载荷 → `/run`；NotchMon pid 16492（14:14:24）、Sens pid 1784（14:14:24）；`nm status --json` version=5.10.27、elevated=true、temp_ok=true 47℃ sens、guard=paused（阈值 avail_below_mb 800 / pages_in_above 2000 / standby_above_mb 250 / cooldown_s 240）。
- **31 分钟部署后观测**（`out/run30-r7`，14:14:49–14:45:49）：177 样本：ui stall 0；slow msg 0；slow sampler 4（328–1438 ms，p50 406 / p95 641，全 <3 s）；slow sample 1（max 532）；slow tickbreak/timer12 各 1（max 203）；watchdog delayed 0；快照年龄 p50/p95/max 563/1000/1547（<2 s 100%，fresh 100%）；采样器年龄 p50/p95/max 1563/1984/2547；自耗 0.543%（sens 0.001%；10.093 s / 1860.3 s）；温度 177/177 42–50℃ sens（p50 47 / p95 49）；主机 CPU p50 63.7 / p95 99.3；scene heavy 89 / other 88；tb deferred/resumed 91/91；GDI 35（176/177）·37（1）、User 14 不增长；self_resp_max 16 ms；guard 无动作（guard.log 窗口 45 行 = 44 情境观察 + 1 agent 并发提示；ui.log 窗口内 fast lane 0 / resp-wire 0 / opt request 0）。R6 参考（主机 CPU p50 89.5）：ui stall 0、slow msg 0、slow sampler 29 max 2532、watchdog 8、快照 p50/p95 578/1250、自耗 0.579%。
- 回滚：`schtasks /end /tn NotchMonSens ; schtasks /end /tn NotchMonUI ; copy /Y D:\Wu\NotchMon\diag\rollback-opt-round6-20261222\* D:\Wu\NotchMon\ ; schtasks /run /tn NotchMonSens ; schtasks /run /tn NotchMonUI`。回执与报告：`preserved/opt-gate-20261222/receipt.json`、`report.md`、`archive-section.md`。
- 仍开放：安全闸开闸（缺动作本体真执行 + 同前台应用、同场景/负载、多相邻 75 s 时段重复的 matched 配对 + p50/p95 改善）；生产 D3 需开闸构建 + `nm.exe optimize --wait --open-panel`；安装包未签名；非提权会话无法实测提权安装器写 HKLM 卸载键；真实安装器会改写既有同名任务并结束正在运行的 NotchMon.exe；PawnIO 安装来源不在仓库。

## 2026-12-21 R8：5.10.28 候选（实验台改造 · 提权隔离实例真执行 elev=1 purge=82 · 配对判据未齐 → 安全闸保持关闭）

- 分支/提交：`codex/opt-gate2-20261222`（从 `3da131f` / 5.10.27 长出）@`bd3dc644d9978f0cb9d919853d565e99550f517a`，作者 HolyMelody <2798425127@qq.com>，1 文件 +55/−6（`src/nm_panel.cpp`：`NM_TEST_RIG` 实验台开关）；**未 tag、未推 `release/5.10.28`、未改 `nm_safety.h`（宏仍 0）、未改 `nm_status.h`（仍 5.10.27）、未部署**；`master` 未动。输出目录 `preserved/opt-gate2-20261222/`。
- **实验台改造（完成，冒烟通过）**：`nm_panel.cpp` 新增 `TestRigOn()`（`-DNM_TEST_RIG_FORCE` 或环境变量 `NM_TEST_RIG=1`，静态缓存）与 `TestRigParkPos()`（`x=SM_XVIRTUALSCREEN+SM_CXVIRTUALSCREEN+16`）；6 处接线：`CreateProtoWindow` 屏外建窗 + `WS_EX_TOOLWINDOW`；`PageGo` / `NmPanelOpen` DPI 校正 `SetWindowPos` 前 park；`NmPanelOpen` 两分支改 `SW_SHOWNOACTIVATE`、不 `SetForegroundWindow`、不 `HWND_TOP`；`WndProc` `WM_MOUSEACTIVATE→MA_NOACTIVATE`；`WM_PAINT→PaintNow→RespWirePaintAck` 与 D3 未改。隔离构建 `build-iso2.sh`（`5.10.27-gateiso2`、映射 `Local\NotchMon_Status_gateiso2`、互斥 `Local\NotchMonUI_gateiso2`、宏=1、**不带** FORCE 宏，0 warning）：`NotchMon.exe` 1,467,392 B `e720e482…88f360`、`nm.exe` 70,656 B `b52c1c22…cd3a0d`。非提权冒烟（`rig-test.ps1`/`out/rig-test.log`）：启动+`nm optimize` 前后 fg 不变；窗口 `class=NotchMonUiProto vis=True ex=0x180(WS_EX_TOOLWINDOW) rect=2256,16,3096,646`（虚拟屏 2240×1400 外）；结果卡 `584x244 at 1638,1092`；ui.log `fast lane: … elev=0 pressure=1`、`resp-wire: D3 t_done=671810617786 … frame=2`，actions/resp_pairs 同值。
- **提权下隔离宏=1 实例真执行（成功：elev=1、purge=82 MB）**：`elev-run.ps1` 借 `NotchMonPurge`（HighestAvailable）任务：核 guard sha `5420edba…cac522` → 备份 → 临时换入 `out/elev/iso-launch.exe`（50,688 B `417158b4…9c0b0b`；MinGW 下 `CreateProcessW` 传自建 env block 一律 `err=87`，改用 `SetEnvironmentVariableW(NM_TEST_RIG=1)` + `lpEnvironment=NULL`）→ `/run` → 任务回 Ready 后还原 guard 并核 sha `ok=True`。隔离实例 `5.10.27-gateiso2`，`elevated:true`，pid 16028。`g3-try.ps1 -Tag try2`（等 `cpu_ema<85 && avail≥2600 && fresh` 连续 2 次）16:47:57 命中：`QUIET WINDOW: pre cpu=73.2 ema=78 avail=3870 standby=2041 freezero=1824` → 16:48:03 `nm optimize --wait 25 --open-panel` rc=0 → `opt request: consumed (panel=1) -> WM_NM_OPTREQ` → **`fast lane: f0=3860 f1=3940 f2=3940 purge=82 trims=0 ms=1484 purge_ms=1437 elev=1 pressure=1`** → `resp-wire: D3 t_done=688713240738 (level=D3 status=ok src=dwm-compose:frame=3:k=0:refresh=166661)`；`actions.csv` 行 `1797842878,…,fast,3860,2041,…,-1,0,0,heavy,1824,…,-1,688713240738,D3,15,ok,0,…frame=3…`、`resp_pairs.csv` `fast,act-688662639301,,n/a,ok,D3,-1,688713240738,…` 同值；**post `cpu=84.6 avail=4110 standby=29 freezero=4019`**（待机 2041→29 MB，可用 3860→4110 MB）；残留 `opt_request.flag/.tmp`、`guard_request.flag` 均不存在。注：同轮 ui.log 另有 `fast lane: pressure skip purge/trims (cpu=84 f0=3860 f1=3940)`——那是 purge **之后** f1 上复判压力为真只跳过 trims，不代表 purge 没跑；判 V 看 `fast lane` 行的 `elev`/`purge` 字段（下轮更正预登记措辞）。16:52 `elev-run.ps1 -Action kill`（`iso-kill.exe` 49,664 B `18b06e0b…f391e907e`）结束实例，guard 还原 sha 一致，`ui_running:false`。证据：`out/g3-real-try2.log`、`out/g3-evidence/{ui.log,actions.csv,resp_pairs.csv,samples.csv}`、`out/elev/*`。
- **门禁**：C++ 11/11 PASS、0 warning（`out/tests-summary.txt`、`out/gate-cpp.out.txt` `GATES_DONE`）；Python 6/6 PASS（`out/python-tests-summary.txt`）。
- **配对实验（未取得 → 不开闸）**：预登记 `out/gate-pair-g3-preregistration.md`（12 个 75 s 相邻时段交替，Notepad 前台，观察器 `--probe-ms 100` WM_NULL 往返为两臂共同响应代理量，动作臂槽起点+2 s 跑 `nm optimize --wait 25 --open-panel`，`t_done`=D3；判据 V/a/b/c/c′/d/e，c′ 需 ≥4/6 对严格改善）。sanity2（1 pair，`out/pair-g3-sanity2/`）失败：fg_share 0.232/0.000、`nm optimize rc=3`（快照 stale）、每槽 ~7 次前台被抢。正式 `-Pairs 6 -Tag run1`（~17.5 min）**未启动**：本机全程被用户其它活动占用（rustc/MsMpEng/winget 装 Python 3.13 → CPU 80–100%、可用 1.5–4.2 GB；Doubao 客户端等频繁抢前台），动作臂会被 `OptPressureGate` 跳过、fg_share 不可能 ≥0.90。判据不齐（缺 V 6/6 动作臂、缺 ≥6 对 matched、缺 p50/p95 数据）→ `NM_MEMORY_ACTIONS_ENABLED` 保持 0、`guard: paused`；未备份 R7 到 `diag\rollback-opt-round7-20261222\`、未部署 5.10.28、未做 31 分钟观测、未跑生产 `nm.exe optimize --wait 25 --open-panel`、未 tag v5.10.28、未推 release。生产只读核对：5.10.27（NotchMon.exe `1b25a681…c003f4`、nm.exe `98f8f1cd…a3f9b6`、guard `5420edba…cac522`）、pid 16492、`elevated:true temp_ok:true 50.0℃ guard.state=paused`。
- **口径（1.4）判定**：G3 触发 + `--probe-ms` WM_NULL 往返**符合 1.4 的代理量口径**（D3 只是动作完成信号，probe 是窗口消息泵响应代理、不与 D1/D2 混算），但**不等于**验收文档第 4 条的「同一真实前台应用的启动/切换/响应分布 vs 不操作基线」——即使拿到数值也只是方向性证据，不能写成「证明清内存让前台更快」。
- **折中方案「手动才清」评估（仅结论，未实现）**：技术可行（约一个版本：把一把宏拆成 manual/auto 两把，并改面板与卡片文案、确认交互、status schema、actions.csv、全套门禁），但**不建议现在做**——与 2026-12-15 验收纪律相反（「内存修剪/清待机继续由统一安全闸拒绝」），收益无证据、短期可能因重读盘更差、不可回滚；若用户拍板：独立开关默认关 + 手动入口 + 每次确认（写明不可撤销/效果未知）+ 自动守护全关（状态显示「仅手动」）+ 照常记 `actions.csv` + 同套门禁与 31 分钟观测。更便宜的替代：只做状态展示与引导。
- 回执与报告：`preserved/opt-gate2-20261222/receipt.json`、`report.md`、`archive-section.md`、`out/report-notes.md`。回滚：本轮未部署、未改生产文件（仅 `NotchMonGuard.exe` 在 `elev-run.ps1` 运行期间临时替换后已还原，sha 一致）。
- 仍开放：配对实验（需 ~20 分钟机器空闲、前台稳定窗口）；拿到 ≥6 对 matched 且 c′ 达标后再走开闸→5.10.28→备份 R7→部署→31 分钟观测→生产 D3→tag/推 release；下轮更正预登记 V 措辞。

### run1 实跑补充（2026-12-21 17:48–18:05，空闲窗口）
- 触发：17:47:10 `elev-run.ps1 -Action launch`（隔离实例 pid 12720，elevated，5.10.27-gateiso2）→ 17:48:11 `run-gate-pair-g3.ps1 -Pairs 6 -Tag run1` → 18:05:16 DONE（`out/pair-g3-run1/`）→ analyze verdict：`pairs 6, V_pass 0, a_pass 6, b_matched 0, c_not_worse 0, cprime 0, d_hardfault_ok 5, pressure_skip_lines 5, pass_gate_open false`。
- 动作臂：slot0 `elev=1 pressure=0 purge=0 purge_ms=1203`（samples 证清待机真生效：standby 4726→427，free 3→4479；`purge=` 是 avail 差，待机页也算 avail 所以显示 0）；slot2/4/6/8 `pressure skip`（cpu 90–100）；slot10 `elev=1 pressure=1 purge=220`（sb 4039→649）。「purge 真执行」2/6，按原字段 0/6。
- 前台：slot0 fg_share 0.658（461/700 落 Notepad 16524）；slot1–11 fg_share 0.000（全落豆包 Chrome_WidgetWin_1 pid 8872 / explorer 8776）；fg_reset 每槽 7–8 次，ForceFront(Notepad) 17:49:50 起失效。CPU 比 pair0 1.572、pair5 1.410 超 25%，pair4 比值 0.778 但 scene 不一致。
- 结论：V 与 b 未过 → 安全闸保持关闭，未开闸、未发版、未 tag。18:07 `elev-run.ps1 -Action kill` 收掉隔离实例（ui_running:false，只剩生产 16492），guard sha 一致。下一步：等 20 分钟「豆包不在前台 + 无后台扫描」窗口原样重跑 run2，或改预登记用真实前台窗口作观察对象（设计变更需拍板）。

### v2 口径预登记 + 自动等窗口实跑 run2/run3/run4（2026-12-21 18:20–20:30，三轮均未过 → 停手、不开闸）

- **预登记（运行前写定，18:20）**：`out/gate-pair-g3-preregistration-v2.md`。改动理由来自 run1 证据（slot 1–11 自然前台全落豆包窗口 `0x20422/8872/Chrome_WidgetWin_1`，`fg_share` 可达 1.0；`ForceFront(Notepad)` 17:49:50 起失效）。v2 设计：① 观察对象改为「槽起点真实前台窗口」（`GetForegroundWindow()` 的 hwnd/pid/class 写入 `slots.csv` 的 `fg_hwnd,fg_pid,fg_class`；槽内 `fg_share` 按该槽固定窗口算，不再拉回前台、不再用 Notepad）；② V 判据改为 `elev=1 && purge_ms>0`（`purge=` 是 `ullAvailPhys` 差、待机页计入 avail 故成功也可能显示 0；`pressure=` 是 purge 后复判值；standby 下降只作辅助证据，因 natural 波动可达 1090 MB 会误判，已撤回原 OR 分支）；③ matched 新增「同窗口（hwnd+pid 相同）」，其余同 v1（两侧 `fg_share≥0.90`、scene 唯一相同、`cpu_avg` 比 ∈[0.75,1.25]）；④ a、c/c′（≥4/6 对严格改善且无一对两项同时变差）、d（hardfault 平均与最大不升）不变，不放水；单次 6 对全过才算过，不跨批拼接。脚本：`run-gate-pair-g3-v2.ps1`、`analyze-gate-pair-g3-v2.py`。
- **sanity3（18:22–18:26，1 对，`out/pair-g3-sanity3/`）**：两槽 fg_target 都是 `0x20422/8872/Chrome_WidgetWin_1`（fg_same=True）；slot0 `pressure=1 purge_ms=0`（pressure skip）、D3 ok；verdict `V_pass 0, a_pass 1, matched 0`（pair0 fg-share 0.622/0.950 <0.90 一侧）→ 脚本工作正常，随后 `elev-run.ps1 -Action kill` 收掉。
- **等窗口**：18:27→19:36 轮询生产 `nm.exe status --json`，安静条件 `cpu_ema<60 && cpu_pct<70 && avail_mb>=2600` 连续 3 次（每 5 s）；期间机器被别的 AI 的 rustc/MsMpEng/SampanMusic 等占满（cpu 90–100%，ema 96–100）一直未出现窗口（18:56 一次 1500 s 超时未起跑）。19:22 起用后台编排 `auto-run.ps1`（等窗口 → launch → 6 对 → analyze → kill → 写 `out/auto-progress.log`；最多 run2/run3/run4，不结束任何别人进程）自动盯。
- **run2**（`out/pair-g3-run2/`）：19:36:05 命中窗口 `cpu=49.4 ema=51.9 avail=4873` → launch 隔离实例（elevated, 5.10.27-gateiso2）→ 19:53:20 DONE。verdict `V_pass 5, a_pass 6, b_matched 1, c_not_worse 0, cprime 0, d_hardfault_ok 5, pass_gate_open false`。未过原因：pair0 `fg-window-changed`（基线 slot1 前台落到 `0x68089C/16924/WinUIDesktopWin32WindowClass`，fg_share 0.951）；pair1 fg-share（基线 0.684）+ V 未过（slot2 `purge_ms=0`）；pair2 scene 不一致（动作 heavy,other / 基线 heavy）；pair3 fg-share 0.396 + scene；pair4 fg-share 0.310 + fg-window-changed + scene；pair5 matched 但 c 不过（动作 p50 0.192 / p95 1.109 vs 基线 0.172 / 1.073，cpu 比 1.209）。动作臂 6 槽 `elev=1` 全真，purge 真执行 5/6（slot0 purge=74 MB purge_ms=907；slot4 110 MB / 1656 ms；slot6 28 MB；slot8 6 MB；slot10 4 MB；slot2 pressure skip）；D3 6/6 ok（t_done−t_input 539–5750 ms）。
- **run3**（`out/pair-g3-run3/`）：19:55:07 命中窗口 `cpu=42.2 ema=34.7 avail=4220` → 20:12:17 DONE。verdict `V_pass 5, a_pass 6, b_matched 0, c 0, cprime 0, d_hardfault_ok 4, pass_gate_open false`。6 对全不 matched：pair0 scene+cpu-load 1.525、pair1 fg-share 0.716/0.685 + fg-window-changed（基线 `0x2908B6/7916/WinUIDesktopWin32WindowClass`）+ scene、pair2 scene（两侧 scen_set 都是 {heavy,other}，不唯一 → scene 判不过）、pair3 scene+cpu-load 0.591、pair4 fg-share 0.396/0.976 + fg-window-changed + scene、pair5 fg-share 0.118 + fg-window-changed（动作槽前台 `0x14208D0/21124/WinUIDesktopWin32WindowClass`）+ scene + cpu-load 0.721，且 slot10 `purge_ms=0`（V 未过）。
- **run4**（`out/pair-g3-run4/`）：20:12:34 命中窗口 `cpu=16.6 ema=23.7 avail=4677` → 20:29:44 DONE。verdict `V_pass 4, a_pass 6, b_matched 1, c_not_worse 1, cprime 1, d_hardfault_ok 2, pass_gate_open false`。唯一 matched pair0：V/a/c/c′ 都过（动作 p50 0.157 / p95 0.663 vs 基线 0.181 / 0.925，cpu 比 0.774，同窗口 `0x20422/8872/Chrome_WidgetWin_1`，purge_ms=844）但 **d 不过**：动作槽 hardfault 平均 16753 / 最大 61309 vs 基线 102 / 215（清待机后硬缺页重读盘明显上升）。其余 5 对因 fg-share/fg-window-changed/scene/cpu-load 不 matched；V 未过 2 槽（slot2、slot6 purge_ms=0）。
- **三轮汇总**：`run2 V5 a6 m1 c0 c′0 d5`、`run3 V5 a6 m0 c0 c′0 d4`、`run4 V4 a6 m1 c1 c′1 d2`，`pass_gate_open` 均为 false。b（matched）三轮分别 1/6、0/6、1/6：真实前台在 75 s 槽内于豆包 `Chrome_WidgetWin_1 (0x20422/8872)`、Shell `WinUIDesktopWin32WindowClass (16924/7916/21124/19580)`、`InputSiteWindowClass (19580)`、`ATL:… (11912)` 之间来回切，且 scene 分类随窗口变；c/c′ 只在 2 对这唯一 matched 对可算：run2 pair5 未改善（略差），run4 pair0 改善但 d 不过。**结论：按预登记判据未过 → `NM_MEMORY_ACTIONS_ENABLED` 保持 0、未改 nm_status.h、未构建/部署 5.10.28、未备份 R7、未做 31 分钟观测、未跑生产 optimize、未 tag/推 release；生产 5.10.27 未动。**
- **收尾**：run4 分析后 `elev-run.ps1 -Action kill`，`Get-Process NotchMon` 只剩生产 pid 16492（启动于 14:14:24），隔离实例 `ui_running:false`；guard sha `5420edba…cac522`、NotchMon.exe `1b25a681…c003f4`、nm.exe `98f8f1cd…a3f9b6` 均未变；`prod: ver=5.10.27 ui_running=True elevated=True`。
- **卡在哪 / 建议下一步**：卡在 b（matched，需 6/6）+ d（hardfault 不升）。① 现实桌面下「同一前台窗口 + 同一 scene + CPU 比 ±25%」两个相邻 75 s 槽同时成立的概率极低（3 轮 18 对仅 2 对）；② 唯一通过 c/c′ 的那一对 hardfault 显著上升（清待机丢缓存→重读盘，正是 1.4 担心的副作用）。建议（需用户拍板）：(A) 放弃「实时前台窗口」作为观察对象，改为**受控前台**（脚本放一个自己的只读测试窗并保证真在前台——需要用户停用豆包客户端/不触碰机器，且先证明该窗能稳定占前台）并且把槽缩短（如 30 s）或前后台各 2 槽同 window 的「块设计」；(B) 或承认三次配对实验为负证据，不再开闸，把 5.10.28 的目标改为「只交付实验台开关 + 更正后的判据文档」；(C) 不建议降低 matched/d 判据硬凑过关。

### v3 夜间受控前台轮（2026-12-21 21:04 – 2026-12-22 07:37；30 有效轮 0 过闸 → 按预登记不开闸）

- **用户拍板（20:40）**：否决 B/C 与「占用白天」；走 A（受控前台）+ 深夜无人时段整夜自动跑（睡前启动、机器自己跑、早上拿数据）；整条 release 链已授权，任一判据不过则不开闸。
- **预登记 v3**：`preserved/opt-gate2-20261222/out/gate-pair-g3-preregistration-v3.md`（20:50 写定；21:00 `v3a 补记`）。观察对象 = 自建受控前台测试窗 `out\v3\nm-testwin.exe`（420×200 置顶 Win32 窗，类 `NmTestWinClass`、进程 `nm-testwin.exe`；启动即拉前台，每 250 ms 检查不是前台就拉回并记 `out\v3\testwin-<tag>.log`）；单槽 75 s → 45 s（12 槽 9 min，一轮≈12 min）；**判据 V/a/b/c/c′/d/e 与开闸线（单轮 n=6 全过，不放水）与 v2 一字不改**。夜间规则：起跑需无键鼠 ≥480 s 且生产 `cpu_ema<60 && cpu<70 && avail≥2600` 连续 3 次（每 5 s）；防休眠 `SetThreadExecutionState(0x80000001)`（ES_CONTINUOUS|ES_SYSTEM_REQUIRED，允许熄屏，night-watch 等待循环与 runner `Check-Idle` 都调）；中途键鼠恢复（空闲 <30 s）→ runner 写 `ABORTED.txt` 退出码 3，编排收实例/测试窗、记 aborted、回等待；硬上限 `MaxRounds=30`（只计产出 verdict 的轮）或次日 07:30，`maxAttempt=60`。
- **v3a 补记（sanity 发现→修）**：testwin 曾约 40 s 自退，消息日志复现为 `WM_SYSCOMMAND SC_CLOSE`→`WM_CLOSE`（sanity 期间用户在用键鼠，按键落进被强制前台的测试窗）；修法 `WndProc` 吞 `WM_CLOSE`/`SC_CLOSE`（记 `ignored SC_CLOSE`），只由编排在轮末结束；重编 exe 52,736 B sha256 `52a28a82…c51238`，复测 24 s 内 3 次 ignored 存活。sanity s1（`out\pair-g3-s1\`）：1 对 45 s，runner rc=0、analyze rc=0，`V_pass 1, a_pass 1, matched 0`（用户在用键鼠）→ 仅验脚本可跑。
- **脚本**（均在 `preserved\opt-gate2-20261222\`）：`run-gate-pair-g3-v3.ps1`、`analyze-gate-pair-g3-v3.py`、`night-watch.ps1`（守夜编排，已挂上 pid 5100，21:04:56 起，日志 `out\v3\night-watch.log`、轮汇总 `out\v3\rounds.tsv`）、**`release-5.10.28.ps1`（新写，通过即自动跑）**：`nm_safety.h` 0→1 + `nm_status.h` 5.10.28 + `docs\CHANGELOG-5.10.28.md` → commit → 门禁（build-app.sh 4 产物 0 warning、build-run-tests.sh 11/11、run-python-tests.py 6/6）→ `deploy-r8.ps1`（备份 R7 六件到 `diag\rollback-opt-round7-20261222\`）→ `collect30.ps1 -Minutes 31`（`out\run30-r8`）+ `analyze30.ps1` + `health-summary.ps1` → 生产 `nm.exe optimize --wait 25 --open-panel` 取 `resp-wire: D3` == `actions.csv resp_done` == `resp_pairs.csv t_done` → `build-release.ps1 -NoManifest` → 产物拷 `release\` → `release/5.10.28` + tag `v5.10.28` 推 gitee 与 GitHub → 收尾核对写 `out\v3\release-done.txt`。
- **21:05 状态**：工作树未改（`nm_safety.h` 仍 0、`nm_status.h` 仍 5.10.27，HEAD `bd3dc64`）；未构建/部署 5.10.28；生产未动（5.10.27，pid 16492，`guard.state=paused`，`NotchMonSens` 1784）；隔离实例 `ui_running:false`；第一心跳 `wait: idle=0s cpu=98.9 ema=87.4 avail=3361 streak=0`（用户还在用机，正常等待）。明早看 `out\v3\night-watch.log`、`rounds.tsv`、`PASS.flag`（有则看 `release-done.txt` / `release-FAILED.txt` / `out\run30-r8` / `out\g3-prod-r8-check.txt`）。
- **结果（2026-12-22 07:37:44 收尾）**：`night-watch end 2026-12-22 07:37:44 rounds=30 attempts=37 pass=False`（自行收尾，原因 `MaxRounds=30` 用满，第 30 个有效轮 n37 07:26:31–07:37:44 跨过 07:30；pid 5100 正常退出）。`out\v3\PASS.flag` **不存在** → release 链一次没触发；`out\run30-r8\`、`out\g3-prod-r8-check.txt`、`diag\rollback-opt-round7-20261222\` 均未生成，5.10.28 未构建/部署/打 tag。
- **37 次起跑 = 30 有效轮 + 7 次 rc=3**：n01 22:47:57、n02 22:58:32、n03 23:17:51、n04 23:29:01、n05 00:15:36、n06 00:57:06、n09 02:01:03，全部 `user-activity`（`GetLastInputInfo` 空闲 <30 s，idle_ms 0–266）——深夜仍有人动键鼠；02:08 起连续 28 轮无打断。
- **30 轮逐轮（V/a/matched/c/c′/d，均 /6）**：n07 6·6·2·0·2·1；n08 4·5·3·1·2·3；n10 4·6·6·1·6·1；n11 5·6·6·1·2·3；n12 4·6·6·1·4·2；n13 5·6·6·3·4·3；n14 4·6·3·2·3·2；n15 5·6·3·1·3·3；n16 4·6·6·1·5·1；n17 5·6·3·2·3·3；n18 4·6·3·2·2·1；n19 5·6·6·3·5·3；n20 4·6·4·0·3·3；n21 5·6·4·1·1·4；n22 4·6·6·2·5·2；n23 5·6·3·0·2·4；n24 4·6·3·3·3·1；n25 5·6·5·2·2·4；n26 4·6·5·0·4·2；n27 4·6·5·1·4·3；n28 5·6·4·2·4·3；n29 5·6·4·1·2·3；n30 4·6·6·1·4·3；n31 6·6·4·1·4·3；n32 4·6·6·4·5·2；n33 5·6·3·0·1·3；n34 5·6·5·1·2·2；n35 4·6·4·2·2·2；n36 5·6·1·0·0·3；n37 5·6·3·1·2·4。
- **聚合**：V 6/6 ×2（n07、n31）、5/6 ×14、4/6 ×14；matched 6/6 ×9、5/6 ×4、4/6 ×6、3/6 ×9、2/6 ×1、1/6 ×1；c 均 **1.33/6**（40/128 对）；c′ 均 **3.03/6**（91/128 对）、≥4/6 共 12 轮；**d 6/6 ×0**（最高 4/6）、均 **2.57/6**（77/128 对）。180 个动作槽 `elev=1` 全中、`purge_ms>0` 138/180、单槽均 909 ms、全夜累计清待机 ≈125 s。128 个 matched 对动作 p50 中位 0.2217 vs 基线 0.2229 ms（差 1.2 µs），逐对「不更差」仅 74/128。唯一 V=6 且 matched≥4 的 n31：c′=4/6、d=3/6，仍不过。
- **三条结构性发现**：① V 天花板是机械的——42 个空槽 41 个 `pressure=0` 且清前待机中位仅 22 MB（正常槽 3000 MB+），空槽 37/42 集中 pair1/3/5、pair0 从不空，故 V=6/6 更像运气；② c/c′ 方向对但幅度贴噪声（差 1.2 µs）；③ **d 的读盘债在相邻两槽之间串**——动作侧更高 75 对、基线侧更高 53 对（n10 pair1 动作 31123 vs 基线 157；n10 pair3 动作 220 vs 基线 32978；n21 pair3 动作 1779.5 vs 基线 1.0），逐对通过 60% 但单轮 6/6 零次（按 60% 独立估算应≈1.4 次）。
- **结论**：在这台机器、这套判据下，**清待机的收益（响应 c/c′）与代价（硬缺页/重读盘 d）不能同时成立**；整夜实测总内存 16,167 MB、可用中位 7,145 MB（44% 空闲），本机根本没有内存压力，收益无处可落。按预登记 **不开闸**，不发布 5.10.28。连同 run1 与 run2–run4，累计 34 个有效轮、0 轮 `pass_gate_open=true`。
- **残余复核（2026-12-22 07:45 实测）**：进程只有 `NotchMon` 16492 + `NotchMonSens` 1784（12-21 14:14 起），无 `nm-testwin*`、无隔离实例、无 observer 残留；隔离实例 `ui_running:false`；无 `PASS.flag`/`release-*`/`run30-r8`；7 份 `ABORTED.txt` 全在 `out\pair-g3-n01…n09\` 内属负结果证据保留（下一夜沿用 `n01` 编号会撞目录，需换 `-TagPrefix` 或先归档）；每轮 cleanup 行 `guard_ok=True`，guard sha `5420EDBA…CAC522` 一致；生产 5.10.27 / pid 16492 / `guard: paused` / `elevated:true` / 48 ℃，`NotchMon.exe 1B25A681…C003F4`、`nm.exe 98F8F1CD…A3F9B6` 未变；工作树 `codex/opt-gate2-20261222` @ `bd3dc64` 干净，`nm_safety.h` 仍 0、`nm_status.h` 仍 5.10.27。**未改代码、未开闸、未发 5.10.28、未动生产。**
- **若不放弃该功能的改法排序（报告 §10.8，不进 release）**：P 前置修 d 测量口径（相邻槽配对→15 min 长窗或轮内 ABBA；判据：同窗前后半 hf 计数比 ∈[0.7,1.4]）→ ① 只在真内存压力下清（`avail<2500 && standby>800`，需人为压到 avail<1500 验证）→ ② 小步清 + 清后预热（回收上限 200–300 MB + `PrefetchVirtualMemory`；判据：动作槽 hf_avg 升幅 ≤1.5× 且 c′≥4/6）→ ③ 换目标为前台进程热页保活（判据：d 必须 6/6 且 c′≥4/6）→ ④ 退成只手动（§5 折中，作负证据归档）。
- 证据：`preserved/opt-gate2-20261222/out/v3/rounds.tsv`（37 行）、`out/v3/night-watch.log`、`out/v3/night-watch-end.txt`、`out/pair-g3-nXX/`（30 有效 + 7 中止）、`report.md` §10、`receipt.json` → `step3_gate.pairing_experiment.v3_night_result`。

### R9：cmd 5（只清低优先级待机）+ 计量修正 + 内存压力触发 + 测试窗自保（2026-12-22 白天准备；夜跑 21:00 起，结果待明早）

- **起因（承 R8 §10）**：R8 的 30 轮里动作一律是 **cmd 4（清全部待机，热文件缓存也丢）**、触发是「CPU 闲 → 清」（本机整夜可用中位 7,145 MB、44% 空闲，压根没内存压力）。R9 只改三处 + 加一个只读诊断，**判据不放水（V 收紧），不动生产、不开闸、不发 5.10.28**。
- **代码（工作树 `preserved/opt-integrate-20261217/work` 分支 `codex/opt-gate3-20261222` @ `e816a36`，只改 `src/NotchMon.cpp`，+173/−28；`nm_safety.h` 仍 0、`nm_status.h` 仍 5.10.27）**：
  - 动作：`NM_PURGE_STANDBY_LOW=5`（`MemoryPurgeLowPriorityStandbyList`，只放低优先级待机页）、`NM_PURGE_STANDBY_ALL=4`；快车道 `OptFastThread` 默认传 **cmd 5**；cmd 4 降为救急档，只在 `ini [guard] purge_all=1` 且清完低优先级后可用仍 <800 MB 时才升级（iso3 的 `NotchMon.ini` 写死 `purge_all=0` → 本轮 cmd 4 不可能被调用）。`GuardStep` 默认也改 5（iso3 `[guard] on=0`，守护不参与）。
  - 计量：`purge=` 旧口径是 `ullAvailPhys` 差（待机页本就计入可用 → 恒 0，R8 满屏 `purge=0` 的真因）→ 新 `StandbyLowMBFresh()` 用独立 PDH 查询现采 `\Memory\Standby Cache Normal Priority Bytes` + `\Memory\Standby Cache Reserve Bytes` 的清前/清后差，日志 `purge cmd=5 sb_low X->Y MB got=Z`；`fast lane:` 行前 9 字段顺序不动，末尾追加 `skip= cmd= mem_tight= cpu_pressed= commit=%% sb_low= rig=`。口径依据：Alex Ionescu《MemInfo》—— PDH Standby Cache Reserve = 优先级 0–3、Normal Priority = 4–5、Core = 6–7（https://www.alex-ionescu.com/meminfo-peer-inside-memory-manager-behavior-on-windows-vista-and-server-2008/ ）；`docs\内存优化分析.md` §A.3 注「cmd5 只清优先级 0 只能从命名推断，无官方依据」。
  - 触发：`memTight = (avail<1200 MB) || (commit≥85% 上限)`；`actPurge = memTight && (sbLow≥300 MB) && !cpuPressed`；不满足分别 `skip=1`（内存不紧）/`skip=2`（CPU 忙），未触发不再裁工作集。**实验台放宽只有一条**：`RigOverride()`（`-DNM_TEST_RIG_FORCE` 或 `NM_TEST_RIG=1`）只把 `memTight` 强制为真；`sbLow≥300`、`!cpuPressed`、`elev=1` 与全部判据一字不动，行内记 `mem_tight=1 rig=1` 与真实 `commit=…% sb_low=…`。
- **iso3 隔离构建**（`build-iso3.sh`，08:39–08:42，0 warning）：`tmp\iso3\src` = 工作树 src + 4 处隔离 sed（版本 `5.10.27-gateiso3`、状态映射 `Local\NotchMon_Status_gateiso3`、互斥 `Local\NotchMonUI_gateiso3`、`NM_MEMORY_ACTIONS_ENABLED 1`）+ `-DNM_TEST_RIG_FORCE`；`diff -rq` 对工作树 src 逐文件核对只有预期三处差异。产物：`tmp\iso3\root\NotchMon.exe` 1,468,416 B sha256 `30A83427692411C0B608C9CBCBB383559D150C3F45ACE8C55F35FA9BDA63C269`；`tmp\iso3\root\nm.exe` 70,656 B `77EE98750FB9397AD2AF735BC6CFA482F7C21B2C7C922294E0C53420C67CD754`；`NotchMon.ini`：`[ui] mode=off bar=overlay`、`[guard] on=0 purge_all=0`；提权起/收 `elev-run.ps1 -Action launch|kill -Src iso3-launch.exe|iso3-kill.exe`（guard sha `5420EDBA…CAC522` 每轮核并还原）。
- **08:44–08:55 白天误跑事故（已改正）**：上一任白天手工 sanity 跑了 v3 测试窗 `out\v3\nm-testwin.exe`（每 250 ms 抢焦点、吞 `WM_CLOSE`/`SC_CLOSE`）——用户鼠标点不进打字框、强制重启。该 exe 已改名 `out\v3\nm-testwin.exe.disabled`；`out\pair-g3-s4`、`out\pair-g3-s4b` **作废**（不作判据、不进 rounds.tsv；s4b 时 iso3 CPU 100% → `fast lane: cpu busy (ema=100) -> no purge`、`skip=2`、V=0；ABORTED `before slot 0 idle_ms=1078`）。
- **永久规则（写进预登记 v4 与脚本）**：① 编排只在**夜间 21:00–07:30** 等窗口/起轮，白天只睡（60 s/轮，心跳 300 s 一条 `wait: daytime …`），不建窗、不防休眠；离 07:30 不足 12 min 不再起新轮；② 起跑前 `GetLastInputInfo` 无键鼠 ≥ **900 s**（v3 为 480 s）+ 原 quiet（`cpu_ema<60 && cpu<70 && avail≥2600` 连续 3 次）；③ 测试窗换 **v4 自保版 `out\v4\nm-testwin.exe`**（54,784 B sha256 `6196A5E602ACFE51DF7601F3E7CA4A849A42A34AE9EC82AEA98FE2E21678FED9`，源码 `tools\nm-testwin-v4.cpp`，构建 `build-testwin-v4.sh`，0 warning）：建窗前自查空闲 <900 s → 不建窗退 4；**任何键鼠输入 → 100 ms 内自退（code 5）并把前台还给抢走前的窗口**；`WM_CLOSE`/`SC_CLOSE` 照常关；最长寿命 900 s；连续 50 次抢不回前台退 6；右下角 420×200，`WS_EX_TOPMOST|WS_EX_TOOLWINDOW`；④ runner `Check-Idle` 每拍 `IsWindow(testwin)`：窗口没了 → 写 `ABORTED.txt`（`testwin-gone …`）退 4；先查键鼠（<30 s → rc 3）再查窗口；⑤ 编排起测试窗 1.5 s 后见其已退（rc 4/5）→ 记 `testwin exited before round`、rc=-100+code、**不耗 30 轮名额**。
- **白天只验证了「拒绝建窗」**：`out\v4\testwin-v4-refuse-selftest.log`（`require_idle=100000000 s` → `idle 0 ms < require` → `no window created, exit 4`，exitcode=4）。建窗/抢前台/输入自退/恢复前台/正常关闭 白天一律不测（不运行任何窗口），首轮 `testwin-m01.log` 即首次实跑记录（见预登记 v4 §4 的测试窗自保规则）。
- **预登记 v4** `out\gate-pair-g3-preregistration-v4.md`（09:20 写定，正式轮之前）：**a/b/c/c′/d/e 与开闸线与 v3 一字不改**；**V 收紧**为 `elev=1 && cmd=5 && purge_ms>0 && purge>0 && rig=1`；单轮 6 对全过才开闸、不跨轮拼接。
- **脚本/分析器**（`preserved\opt-gate2-20261222\`）：`analyze-gate-pair-g3-v4.py`（24,433 B sha256 `ED5203D4…F0070`，解析新字段与 `purge cmd=5 …` 行；verdict 加 `cmd5_purge_lines`/`cmd4_purge_lines`；ACTION 明细行末列 `cmd skip rig cpu_pressed sb_low commit`；自测 `tools\selftest-analyzer-v4.py` PASS，含 V 的四反例；对 n10 旧数据回归 `V 0, a 6, m 6, c 1, c′ 6, d 1`，旧格式无 cmd/rig 按设计不算 V）；`run-gate-pair-g3-v4.ps1`（15,886 B sha `815DC037…E57E`，加 `IsWindow` 判窗）；`night-watch-v4.ps1`（12,048 B sha `E5557321…2267`：夜间时段门 + `IdleNeedSec=900` + testwin v4 核 sha + 早退不耗轮 + 仅夜间 KeepAwake + `-Release` 默认关）；PSParser 语法 0 error。
- **只读诊断兜底 `tools\who-eats.ps1`**（纯只读：`nm.exe status --json` 快照 + 1 s 两拍 Get-Process 算 CPU% / WS / 私有内存；输出系统摘要 + 内存 & CPU 两个 Top N + 按 R9 判据给出「内存紧/不紧 → 清待机做不做」；不清内存、不裁工作集、不改设置、不弹窗；`-Json` 可出结构化）。实跑 `out\v4\who-eats-20261222-0915.txt`：总内存 15.79 GB、可用 4771 MB、待机 4697 MB、空闲零页 366 MB、提交 11586/24359 MB (48%)、页/秒 340、CPU 100% (EMA 96.3%) → 「内存不紧 → 清待机不做」；WS 前三 Doubao 13196 964.7 MB、SampanMusic 8920 556.7 MB、MsMpEng 5816 474.7 MB；255 进程。
- **守夜 v4 已挂上**：`night-watch-v4.ps1` 后台启动，pid **10268**（09:14:03 起，互斥 `Local\NmNightWatch_v4`），`out\v4\night-watch.pid`=10268；`out\v4\night-watch.log`：`09:14:09 night-watch v4 start pid=10268 deadline=2026-12-23 07:30 nightWindow=21:00-07:30 maxRounds=30 … idleNeed=900s … release=NO testwin_sha=6196A5E6…FED9`、`testwin check: … ok=True`；此刻白天 → `wait: daytime` 分支，**不建窗不碰前台**；21:00 起等「空闲 ≥900 s + quiet×3」才起 m01（tag 前缀 `m`，目录 `out\pair-g3-mNN\`）。旧 v3 守夜 pid 5100 昨夜 07:37:44 已自行收尾退出。
- **现场状态（2026-12-22 09:20 只读实测）**：进程只有 `NotchMon` 8632（08:52:46 重启后起，`NotchMonTaskBar`）+ `NotchMonSens` 8604，无 `nm-testwin*`、无隔离实例、无 observer、无旧守夜；隔离实例 `tmp\iso3\root\nm.exe status` → `version 5.10.27-gateiso3, ui_running:false, elevated:false`；生产 `D:\Wu\NotchMon` 5.10.27、`ui_running:true`、`elevated:true`、`guard.state=paused`、`guard.on=false`，guard sha `5420EDBA…CAC522` 一致；工作树 `codex/opt-gate3-20261222` @ `e816a36` 干净（`nm_safety.h` 仍 0、`nm_status.h` 仍 5.10.27）；`out\v4\rounds.tsv` 已建表头。**未开闸、未发 5.10.28、未动生产。**
- **明早先看**：`out\v4\night-watch.log` → `out\v4\rounds.tsv` → `out\pair-g3-mXX\analysis.txt`（V 是否 `cmd=5` 且 `purge>0`、`cmd5_purge_lines`、d 是否被 cmd 5 救回、c/c′）→ `out\v4\testwin-mXX.log`（`window up`、`reclaim`、`user_input` 自退、`restore prev fg ok=1`）→ `out\v4\PASS.flag`（有则走 release 链；本轮 `-Release` 默认 NO）。
- 证据：`report.md` §11、`receipt.json` → `r9_cmd5_round`、`out\gate-pair-g3-preregistration-v4.md`、`out\v4\*`、`tools\nm-testwin-v4.cpp`、`tools\who-eats.ps1`、`tools\selftest-analyzer-v4.py`、`out\v4\who-eats-20261222-0915.txt`、`out\v4\testwin-v4-refuse-selftest.log`。回滚：未部署、未改生产文件；工作树分支未合 `master`。

### R9 补记（2026-12-23）：昨夜 0 轮（守夜进程被外部收走）+ 改由计划任务 NotchMonNightWatch4 托管

- **昨夜（12-22 21:00 → 12-23 07:30）结果：0 轮。** 复核（12-23 10:32 只读）：`out\v4\night-watch.log` 最后一行 `12-22 19:19:32 wait: daytime 19:19 — …`，之后再无输出（无 `wait: idle`、无 `ROUND m…`、无 `night-watch end`）；`out\v4\rounds.tsv` 仅表头；无 `night-watch-end.txt`、无 `PASS.flag`、无 `testwin-m*.log`、`out\pair-g3-m*` 不存在；进程 10268 已不在（pid 文件仍 10268）。系统 12-22 08:52:29 开机后未重启，Kernel-Power 42/107 无记录，19:15–19:25 Application/System 无错误 → 非关机/睡眠；Doubao 主进程 8:53 起一直在跑。**判断**：脚本 19:19:32 还在白天心跳中正常睡，随后被外部 TerminateProcess 收走（最可能是它作为对话会话子进程，会话/沙盒清理时被一并带走）→ 之后 21:00 起的整个夜间没有进程活着，一晚 0 轮。不是判据失败，是编排托管方式不可靠。
- **改法：Windows 计划任务托管（不依赖任何对话/会话进程）**。任务名 **`NotchMonNightWatch4`**（`schtasks /Create`）：`C:\Windows\System32\WindowsPowerShell\v1.0\powershell.exe -NoProfile -ExecutionPolicy Bypass -WindowStyle Hidden -File E:\My_New\NotchMon\preserved\opt-gate2-20261222\night-watch-v4.ps1`（脚本默认参数：`-TagPrefix m -MaxRounds 30 -DeadlineHHMM 07:30 -EarliestHHMM 21:00 -IdleNeedSec 900 …`，`-Release` 默认关）；`/SC ONCE /ST 21:00 /SD 2026-12-23`；`Run As User xyh`、`Logon Mode: Interactive only`、未加 `/RL HIGHEST`（保持昨晚实测一致的非提权令牌；提权起隔离实例仍走 `elev-run.ps1` → `NotchMonPurge`）；`-WindowStyle Hidden` 实测 `MainWindowHandle=0` 无可见窗口；任务由 Task Scheduler 服务托管（父进程 `svchost.exe`），对话/沙盒清理不再连坐；单实例互斥 `Local\NmNightWatch_v4` 保留（重复触发 → 日志 `another night-watch is already running — exit`、`exit 9`）。
- **ps 5.1 兼容**：`night-watch-v4.ps1` 原为 UTF-8 无 BOM，Windows PowerShell 5.1 按系统代码页读中文 → 解析 2 错（行 80、184 的 `}`）；补 3 字节 UTF-8 BOM（内容一字未改）后 5.1 与 pwsh 7 均 0 error，任务用系统自带 `powershell.exe`（5.1.19041），不依赖 `sandbox_runtime` 里的 pwsh 7。sha256：`E5557321…2267`（12,048 B）→ `29C01AEFBDBBCF0233C5E76181AC68E863E401F414B741FA7735FD6BAE93A978`（12,051 B）。
- **手动触发一次验证（10:34，白天，不得出窗）**：`schtasks /Run` → `10:34:17` 起 `powershell.exe` pid **38284**（父进程 `svchost.exe`）；`10:34:19` 日志 `night-watch v4 start pid=38284 deadline=2026-12-24 07:30 nightWindow=21:00-07:30 … idleNeed=900s … release=NO testwin_sha=6196A5E6…FED9`、`testwin check: … ok=True`、`night-watch.pid`=38284；无 `nm-testwin`、无隔离实例、生产 `NotchMon` 8632 / `NotchMonSens` 8604 未动；任务 `Status: Running`、`Next Run Time: 2026/12/23 21:00:00`（该次触发时若本实例仍在 → 互斥 `exit 9`，不重复跑）；第一个白天心跳约 `10:39:19`。
- **注意**：任务是一次性（ONCE），今晚这一跑由当前实例承担到 `12-24 07:30`（`rounds.tsv` 仍只有表头，tag 从 `m01` 起）。若明早结果出来还要再跑一夜，需再建任务或改 `/SC DAILY 21:00`（未做，等结果）。
- 本段未改生产、未开闸；工作树 `codex/opt-gate3-20261222` @ `e816a36` 未动；E: 盘删除被静默还原的异常仍在（归档仓提交照旧在 C: 临时 clone 完成并推送，本地仓 ref 同步）。
- 证据：`report.md` §11.10、`receipt.json` → `r9_cmd5_round.night_20261222_result` / `r9_cmd5_round.scheduled_task_20261223`、`out\v4\night-watch.log`、`out\v4\night-watch.pid`（=38284）、`schtasks /Query /TN NotchMonNightWatch4 /V`。
### R9 白天补记（2026-12-23 上午）：whoeats 产品化 + cmd5 计量静态自检 + 夜间第三道保险

- **`nm.exe whoeats [--json]`（只读诊断产品化）**：原来「谁在吃内存/CPU」只有一次性脚本 `tools\who-eats.ps1`；本轮做进 `nm.exe`（别名 `we`），`src/nm.cpp` +352 行。取数全走只读接口：`GlobalMemoryStatusEx`（总量/可用）、`GetPerformanceInfo`（提交量/上限）、`EnumProcesses` + `GetProcessTimes` + `GetProcessMemoryInfo`（工作集/私有/CPU 差分）、独立 PDH 查询（`\Memory\Standby Cache Normal Priority Bytes` + `Reserve` + `Free & Zero Page List Bytes` + `Pages Input/sec`）。输出：系统一行 + 一句判据结论 + 两份排行（按工作集、按 CPU%）。判据与产品闸门同阈值（`avail<1200 MB` 或 `commit≥85%` = 紧；`sb_low≥300 MB` = 有料；整机 CPU≥85% = 忙），`--json` 的 `verdict.code ∈ no_pressure / tight_actionable / tight_cpu_busy / tight_no_material / not_satisfied`、`act_purge_now` 仅四条件同时满足为 1。**不清内存、不裁工作集、不写文件、不建窗口、不改设置**；返回码 `0/2/5`。构建 `build-app.sh` 的 nm.exe 行补 `-lpdh -lpsapi`，`build-app.sh build/whoweats` 全链 0 warning 0 error（nm.exe 81,408 B sha256 `30477258a51c0299433972df725095023ee2cc79be26ec22d40a58e9e0d0119b`，依赖新增 `pdh.dll`）。实跑（11:09:43）：可用 2820 MB、低优先级待机 2190 MB、空闲零页 578 MB、提交 18754/25971 MB (72%)、整机 CPU 21.4%、173 进程；WS 首位 `Doubao.exe 13196 1558.6 MB`；结论 `no_pressure`「内存不紧 → 不清待机；下面看谁在吃」。输出存 `out\v4\whoeats-20261223-1109.txt` / `.json`。文档：`docs\install.md` §4.4 + 载荷表 110 行、`docs\内存优化分析.md` 附录 C.5。**口径差提醒**：whoeats 的 CPU 是单核归一（1 核满载=100%），旧 `who-eats.ps1` 是整机归一，同一进程差 8 倍（本机 8 逻辑核），不可混引。
- **cmd5 计量静态自检（只读，未触发任何清理）**：`e816a36` 摘要按函数拆到 report §11.11——`RigOverride()` +16、前置声明+`CommitUsedPct()` +14、清待机档位宏 +11/−1、`OptPurgeStandby()` +13/−6、新增 `StandbyLowMBFresh()`+`PdhGaugeMB()` +30、`OptWriteResult()` +12/−3、`OptFastThread()` +51/−14、`GuardStep()` +23/−4（合计 +170/−28，另 3 行空行与 git 的 +173 对得上）。三条结论：① `fast lane` 摘要行的 `cmd=` 只可能是 **5 或 0**（`actPurge ? 5 : 0`），**cmd 4 不进摘要行**，它是独立一行 `fast lane: emergency cmd4 purge_all=%d MB`，且要 `ini [guard] purge_all=1`（iso3 是 0 → 本轮不可能出现）；② `sb_low before->after` 只出现在 `purge cmd=%d sb_low %d->%d MB got=%d`（清待机成功时），摘要行的 `sb_low=` 是动作开始前的账本值；③ **`actions.csv` 的 `mb` 列不是 purge**，它是动作结束瞬时 FZ（空闲零页）增量（s4b 那行 `mb=−376` 对应结束点 FZ≈3 MB），purge MB 的唯一来源是 `ui.log` 的 `purge cmd=` 行。对账实测（s4b，唯一跑到 fast lane 的一次）：`actions.csv sb0=4012→sb1=3614`，`samples.csv standby 4017(t=…514)→3614(t=…620)`（终点完全一致，起点差 5 MB 为 1 Hz 账本 vs 20 s 采样），`ui.log purge=0 purge_ms=0 skip=2 cmd=0`（CPU 忙未清）→ 398 MB 是自然漂移，等式 `0 ≤ got ≤ sb0−sb1=398` 成立，新口径能把「清掉的」与「自己漂的」分开。**必须记的事实**：`grep -a "purge cmd="` 在全部 `ui.log` **0 命中**，cmd5 计量行从未真正打印过，真实样本（`got>0`）的首个观测点是今晚 m01——静态自检只做口径/接线核对，不假装有实测。
- **夜间自动化第三道保险（12-23 加，`night-watch-v4.ps1` 12,051 → 18,477 B，sha256 `50650FFEDFB06DE1982068AE15C1231A0DB86CD64FC05D57459E8A2098E2B5F7`）**：核对确认原脚本**没有**这三样，本轮补上——（a）新参数 `-AwakeIdleSec`（默认 **120 s**）：夜间等待里 `idle<120 s` → 当轮不建窗、**连 `nm status` 都不查**，记 `wait: user active … stand down (no window, no status)` 睡 30 s，不退出（睡回去 idle≥900 s 继续），夜里 07:30 前用户起床能立刻停手；（b）起跑前除 `idle≥900 s` 外还要**当前没有前台全屏、没有输入法组字**（`GetForegroundWindow`+`GetWindowRect`+`MonitorFromWindow/GetMonitorInfo` 判是否铺满所在显示器；`GetGUIThreadInfo(...).flags & GUI_INCOMPOSITION` 判组字），任一为真 `streak=0` 不进 ready，心跳行加 `fs= ime=`；（c）测试窗启动 +1.5 s、`HasExited` 通过后**再查一次** `idle/fs/ime`，撞上立刻收窗回等待、`rounds.tsv` 记 `rc=-103`（不耗轮次、不进判据），通过记 `post-window recheck ok`。`ROUND … start` 行追加 `fs= ime= fg=[hwnd/pid/title]`，启动行加 `awakeIdle=120s(stand-down) fullscreen+ime=on`。兼容：仍 UTF-8 带 BOM，PowerShell 5.1.19041 解析 0 error，`Add-Type` 段在 5.1 下编译并调用四个新接口全部成功（`idle_s=1632 fs=0 ime=0 fg=hwnd=0x103F0 pid=12300 title=AI资料处理系统流程搭建 - 豆包`）；任务仍用系统自带 `powershell.exe` 5.1。
- **守夜实例换代（为什么必须换）**：pid 38284 是 10:34 用旧脚本起的，PowerShell 启动即读完脚本——改文件对它无效；而它持 `Local\NmNightWatch_v4` 互斥到 12-24 07:30，21:00 的定时触发会 `exit 9` 让位给它。故 `11:26:56` 收掉 38284（当时在白天 60 s 睡眠里，无窗口、无测试窗、无隔离实例，零影响）→ `11:26:58` `schtasks /Run` 起新实例 **pid 46180**（父进程 1644 = 任务计划服务宿主，`MainWindowHandle=0`）；日志 `11:27:00 night-watch v4 start pid=46180 … idleNeed=900s awakeIdle=120s(stand-down) fullscreen+ime=on … testwin_sha=6196A5E6…FED9`、`testwin check … ok=True`。复核：`nm-testwin*` 0 个、隔离实例 0 个、生产 `NotchMon` 8632 / `NotchMonSens` 8604 未变；任务 `NextRunTime 2026/12/23 21:00:00`、`LastTaskResult 267009`（0x41301 运行中）。今晚由 46180（新脚本）等到 21:00 后且满足「夜间 + idle≥900 s + 无全屏 + 无组字 + quiet×3」才起 m01。
- **提交与推送**：工作树 `codex/opt-gate3-20261222` → `83f75ab43118cec98f07a1ce5d3ec984de1ebf34`（父 `e816a36`；3 files changed, 383 insertions(+), 2 deletions(-)：`src/nm.cpp` +352、`docs/install.md` +19/−2、`docs/内存优化分析.md` +14；作者 `HolyMelody <2798425127@qq.com>`），已推 gitee（直连）与 GitHub（经 `127.0.0.1:7890` 代理），`e816a36..83f75ab`。**未合并 master、未发版、未动生产、未开闸**（master gitee `cff786d6…` / github `2eaa9269…`，github `release/5.10.27` `3da131f7…` 全程未动）。E: 盘删除仍被静默还原：`.git/worktrees/work12/index.lock` 是 12-22 09:00 遗留的 0 字节锁（删不掉）→ 改名收进 `.git/zz_r9_leftover/work12-index.lock.20261222-0900` 后提交成功；归档仓提交仍走 C: 临时 clone。
- 证据：`report.md` §11.11 / §11.12 / §11.13、`receipt.json` → `r9_cmd5_round.{commit_20261223_whoweats, whoeats_nm, static_check_cmd5_20261223, night_watch_v4_insurance_20261223, watcher_restart_20261223, push_20261223b}`、`out\v4\whoeats-20261223-1109.txt` / `.json`、`out\v4\night-watch.log`、`docs\install.md` §4.4、`docs\内存优化分析.md` 附录 C.5。回滚：`83f75ab` 只在本分支；生产与 master 未动；night-watch 脚本改动只影响编排，收掉 pid 46180 即停止今晚的自动跑。

### R9 夜跑结果（2026-12-24 上午）：cmd5 温和档 20 轮全不过 → 不开闸；sb_low 名不副实 + 真·低优先级待机计数器核查

#### 12.1 一句话

20 轮（m01–m20）跑满、测试窗正常、无干扰，**0 轮过闸 → 不开闸**（`PASS.flag` 不存在；生产 5.10.27 未动、5.10.28 未发、master / release 未动）。

不过闸的不是判据，是**动作**：`sb_low` 读的是 PDH `\Memory\Standby Cache Normal Priority Bytes` + `\Memory\Standby Cache Reserve Bytes`，本机实测这两条桶合起来 = 待机优先级 **0–5 全部**（几乎全是优先级 5）；而 cmd5（`MemoryPurgeLowPriorityStandbyList`）只清**待机优先级 0** 这一条表——本机 prio 0 三次采样 0–1.4 MB。**119 次 cmd5 里 112 次 `got=0`（最大 12 MB）。**

> **必须记住的事实：`sb_low` 名不副实。** 我们叫它「低优先级待机」，量的却是 Normal+Reserve（优先级 0–5）；Windows 说的 low priority standby list 只有优先级 0 一条。cmd5 对这 1900–3000 MB 是**空操作**。

#### 12.2 夜跑实况

| 项 | 实测 |
|---|---|
| 守夜实例 | `night-watch-v4.ps1`，**pid 46180**（12-23 11:26:58 `schtasks /Run` 起，父进程 = 任务计划服务宿主），到 12-24 07:18:01 自行收尾退出；此刻无 night-watch 进程、无 `nm-testwin`、无隔离实例 |
| 轮次 | **20 轮** m01–m20（maxRounds 30，attempts 20）；`rounds.tsv` 20 行 `rc` 全 0 |
| 时间 | m01 01:23:30 起 → m20 05:21:18 止（每轮约 11.2 min）；`07:18:01 deadline close (less than 12 min to 07:30) — stop`；`night-watch end 2026-12-24 07:18:01 rounds=20 attempts=20 pass=False` |
| 21:00–01:23 的空档 | 21:03:03 / 21:08:35 两行 `wait: user active idle=… < 120s — stand down (no window, no status)`——**第三道保险第一次实战拦截**（没建窗、连状态都没查）；21:14 起 idle 已爬到 349 s…3064 s，但 `cpu=100.0 ema=100.0` → quiet×3 长期不满足、`streak` 一直 0，直到 01:23:30 才起 m01。后半段 m16–m20 的 `pressure_skip_lines` 升到 4/6、6/6、6/6 与这段 CPU 忙一致 |
| 测试窗 | `out\v4\testwin-m01..m20.log` 20 份齐全（每份 ~375 B），无 `ABORTED.txt`、无 `rc<0` 轮 |
| 生产面 | `NotchMon` 8632 / `NotchMonSens` 8604 仍是 12-22 08:52:46 起的那两个；未开闸、未发 5.10.28 |

#### 12.3 20 轮逐轮判据（v4 分析器；`verdict_json` 列回填）

收尾时 `night-watch-v4.ps1` 用 PATH 里的 `python` 调分析器，解析到 `C:\Python27\python.exe`（2.7）→ `SyntaxError: Non-ASCII character '\xe2' in file …analyze-gate-pair-g3-v4.py on line 2`（每轮 `out\v4\analyze-mNN.txt` 就是这段报错），`rounds.tsv` 的 `verdict_json` 列全空。用 `C:\Users\xyh\AppData\Local\Programs\Python\Python313\python.exe` 对 20 个 `out\pair-g3-mNN` 补跑 → `out\v4\analyze-all-m.txt`（用户跑，104,270 B / 901 行）。本次用同一解释器再跑一遍 → `out\v4\analyze-all-m-rerun.txt`（920 行，与前者 20 行 `verdict:` **逐行一致**，见 `analyze-all-m-rerun.err` 0 B）。

| 轮 | V | a | b(matched) | c | c′ | d | 压力跳过行 | cmd5 行 | 过闸 |
|---:|---:|---:|---:|---:|---:|---:|---:|---:|:---:|
| m01 | 1 | 6 | 3 | 3 | 3 | 2 | 1 | 5 | 否 |
| m02 | 0 | 6 | 6 | 3 | 4 | 2 | 0 | 6 | 否 |
| m03 | 0 | 6 | 4 | 1 | 2 | 1 | 0 | 6 | 否 |
| m04 | 0 | 6 | 5 | 0 | 1 | 4 | 0 | 6 | 否 |
| m05 | 1 | 6 | 6 | 2 | 5 | 3 | 0 | 6 | 否 |
| m06 | 0 | 6 | 5 | 2 | 5 | 3 | 0 | 6 | 否 |
| m07 | 0 | 6 | 4 | 2 | 4 | 1 | 0 | 6 | 否 |
| m08 | 0 | 6 | 6 | 1 | 4 | 0 | 0 | 6 | 否 |
| m09 | 0 | 6 | 6 | 3 | 5 | 2 | 0 | 6 | 否 |
| m10 | 0 | 6 | 6 | 2 | 5 | 3 | 0 | 6 | 否 |
| m11 | 0 | 6 | 5 | 3 | 4 | 2 | 0 | 6 | 否 |
| m12 | 0 | 6 | 6 | 0 | 3 | 1 | 0 | 6 | 否 |
| m13 | 0 | 6 | 4 | 1 | 4 | 1 | 1 | 6 | 否 |
| m14 | 0 | 6 | 6 | 3 | 5 | 1 | 0 | 6 | 否 |
| m15 | 0 | 6 | 6 | 1 | 4 | 3 | 3 | 6 | 否 |
| m16 | 0 | 6 | 6 | 2 | 5 | 1 | 4 | 6 | 否 |
| m17 | 0 | 6 | 6 | 4 | 5 | 1 | 4 | 6 | 否 |
| m18 | 0 | 6 | 5 | 1 | 3 | 2 | 6 | 6 | 否 |
| m19 | 0 | 6 | 6 | 4 | 5 | 2 | 6 | 6 | 否 |
| m20 | 0 | 6 | 6 | 2 | 5 | 1 | 6 | 6 | 否 |
| **合计** | **2** | 120 | 107 | 40 | 81 | 36 | 31 | 119 | **0/20** |

列义（`analyze-gate-pair-g3-v4.py` L367–425，预登记 v4 一字未改）：

- **V** = 6 对里满足 `ui_elev==1 && ui_purge_ms>0 && ui_cmd==5 && ui_purge>0 && ui_rig==1` 的对数（v4 比 v3 更严）
- **a** = D3 响应有效（`t_done>trigger_qpc`、`resp_level==D3`、`resp_status==ok`）
- **b(matched)** = 配对可比（场景同、CPU 负载在 ±25% 内）
- **c** = 动作槽不比基线槽慢（p50 与 p95 都不高于）；**c′** = 至少一个指标严格更好且不同时变差
- **d** = 硬缺页不恶化（`hf_avg` 与 `hf_max` 都不高于基线）
- `pass_gate_open = !aborted && nvalid>=6 && V==6 && a==6 && b==6 && c==6 && d==6 && c′>=max(1,ceil(0.67*6))=4`；20 轮全 `false`，`pass_not_worse_only` 也全 `false`
- 两轮有 V 的：**m01** 有 1 对 `purge cmd=5 sb_low 1857->1845 MB got=12`、**m05** 有 1 对 got=2 → V=1；其余 18 轮 V=0。**没有一轮拿到 V=6**
- `cmd4_purge_lines` 20 轮全 0（`ini purge_all=0`，救急档 cmd4 一次没进）——判据与动作链没走错，是 cmd5 没东西可清

#### 12.4 `got` 分布：cmd5 几乎每次都是空操作

20 轮 `iso-snap\ui.log` 里的 `purge cmd=5 sb_low X->Y MB got=Z` 行共 **119** 条（m01 只有 5 条——那一轮 1 对 `pressure skip`；其余 19 轮各 6 条），全部 cmd=5、**0 条 cmd=4**。`sb_low` 清前值 1857–3051 MB。

| got (MB) | 次数 | 占比 |
|---:|---:|---:|
| 0 | **112** | 94.1% |
| 1 | 2 | 1.7% |
| 2 | 1 | 0.8% |
| 4 | 1 | 0.8% |
| 5 | 2 | 1.7% |
| 12 | 1 | 0.8% |

**非零 7 条原文**（最大 got = **12 MB**，非零 7 条 got 合计 30 MB）：

```
1857->1845 got=12     (m01)
2792->2790 got=2      (m05)
2943->2939 got=4      (m06)
2427->2426 got=1      (m14)
2475->2470 got=5      (m16)
2296->2295 got=1      (m19)
2373->2368 got=5      (m20)
```

（逐轮看：只有 7 轮出现过非零 got、每轮至多 4 条里的 1 条；m02/m03/m04/m07/m08/m09/m10/m11/m12/m13/m15/m17/m18 这 13 轮 6 条全是 got=0。）

#### 12.5 根因：`sb_low` 名不副实——量的是 Normal+Reserve（优先级 0–5），cmd5 只清优先级 0

**(a) 代码读的是什么**：`StandbyLowMB()`（`src/NotchMon.cpp:4591`）/ `StandbyLowMBFresh()`（同文件 4599–4628）= PDH 现采 `\Memory\Standby Cache Normal Priority Bytes` + `\Memory\Standby Cache Reserve Bytes`（清前/清后差 = `got`）。`docs\内存优化分析.md` §A.3 当时已注「cmd5 只清优先级 0 只能从命名推断，无官方依据」，本轮把这条空白补上了。

**(b) Windows 实际的分层**：从 Vista 起待机列表按**页优先级 0–7** 分成 8 条表（0 最低、7 最高；分配内存时从低到高回收）。PDH 的 `\Memory` 对象**没有**「low priority standby」这一条计数器——只有三个把 8 级拍扁的桶：`Standby Cache Reserve Bytes` / `Standby Cache Normal Priority Bytes` / `Standby Cache Core Bytes`。本机 `typeperf -q "\Memory\*"` 37 条计数器里与待机有关的只有这三条桶 + `Long-Term Average Standby Cache Lifetime (s)`。

**(c) 三条桶与 0–7 的边界——本机实测（Win10 19045）**：读 `NtQuerySystemInformation(SystemMemoryListInformation=80)` 的 `PageCountByPriority[0..7]`，同刻对 PDH 三桶判等（`tmp\lowprio-bracket.ps1`，`out\v4\lowprio-bracket-20261224.txt`，11:08:33 采样，9 拍两次 NtQuery 完全一致、可用于判等）：

| 假设 | 命中 |
|---|---|
| A：Reserve = prio 0–3，Normal = prio 4–5（2008 年 Alex Ionescu《MemInfo》的说法，也是本报告 §11.2 原来引的那句） | **0 / 9** |
| B：Reserve = prio 0–4，Normal = prio 5，Core = prio 6–7 | **9 / 9** |

实测例子（11:08:33 那一拍，MB）：`prio0..7 = 6.5 46.7 193.7 0.0 266.2 1528.5 0.0 0.0`；PDH `Reserve=513.1 Normal=1528.5 Core=0.0` → 6.5+46.7+193.7+0+266.2 = 513.1 ✓，prio5 = 1528.5 ✓。**即：在这台 Win10 上 Reserve 是「0–4」五条表之和、Normal 就是「5」这一条、Core 是「6–7」**（2008 年那篇博客的分组与现在的内核不一致，§11.2 的引用按实测更正为：Reserve ⊇ prio 0–4）。无论哪套分组，**都没有任何 PDH 计数器能单独给出 prio 0**。

**(d) cmd5 到底清什么**：`MemoryPurgeLowPriorityStandbyList` 就是「Empty Priority 0 Standby List」——RAMMap 的菜单项与 Process Hacker／System Informer 的 `Memory Lists` 对话框都把它接到同一条命令（`processhacker/source: ProcessHacker/memlists.c`：`ID_EMPTY_EMPTYPRIORITY0STANDBYLIST → MemoryPurgeLowPriorityStandbyList`）；phnt `SYSTEM_MEMORY_LIST_COMMAND` 里它排在 `MemoryPurgeStandbyList`(4) 之后（5），也叫「Clear Low-Priority Standby RAM Only：只清优先级 0」。**只有优先级 0 一条表。**

**(e) 本机 prio 0 有多大**：`tmp\lowprio-probe.ps1`（只读；`out\v4\lowprio-probe-20261224.txt`，11:03 起 24 次采样，间隔 0.7 s）：

| 口径 | 采样区间（MB） |
|---|---|
| `PageCountByPriority[0]`（**cmd5 真正清的**） | 0.00 – 0.02（本次 24 拍）；同日另两次采样最大 1.38（10:54，24 拍）/ 0.07（11:03，24 拍）→ **三次合计 0–1.4 MB** |
| `PageCountByPriority[0–4]`（= PDH Reserve） | 0.0 – 436（随负载漂） |
| `PageCountByPriority[5]`（= PDH Normal，`sb_low` 的绝对大头） | 1,420 – 1,606 |
| `PageCountByPriority[6–7]`（= PDH Core） | 恒 0 |

**因果链**：`sb_low` ≈ prio 4–5 之和（近 1000–3000 MB，几乎全是 prio 5）→ cmd5 只把 prio 0（≤1.4 MB）那条表挪走 → `got = sb_low(清前) − sb_low(清后)` 天然 ≈ 0（偶尔 1–12 MB 是清那一瞬其它变化 + 采样的抖动）→ `V` 的 `purge>0` 条件 6 对里几乎一对也拿不到 → 20 轮全不过。**判据没有失效，也不该放宽；失败的是动作与计量对不上号。**

#### 12.6 影响面（本轮只写事实，**代码一处未改**）

| 位置 | 现状 | 后果 |
|---|---|---|
| `StandbyLowMB()` / `StandbyLowMBFresh()` 与所有日志字段名 `sb_low` / `sb_low X->Y` | 量的是 Normal+Reserve（= prio 0–5） | 名字说「低优先级」，实际是「除 Core 外的全部待机」 |
| `OptFastThread()` 的触发前置 `actPurge = memTight && sbLow>=300 && !cpuPressed` | `sbLow` 实则 prio 0–5 之和，本机常态 1000–3000 MB | `sbLow>=300` **恒真、形同虚设**（真实 prio 0 才 0–1.4 MB）；即这段逻辑的前提被这次实测推翻 |
| `nm.exe whoeats` 输出里的「低优先级待机 2190 MB」（§11.12） | 同一对 PDH 计数器 | 标签名不副实，要改名（例如「待机（非 Core）」）或改算法（直读 `PageCountByPriority[0]` 作另一行） |
| v4 判据的 V（`purge>0`） | 靠 cmd5 真的清出东西 | 只要还用 cmd5，V 就只能是 0–1 对/轮 |

#### 12.7 收尾时 python 的坑 + 修法（已改磁盘上的 `night-watch-v4.ps1`，未重挂任务）

- **现象**：`rounds.tsv` 20 行 `rc=0` 但 `verdict_json` 列全空；`out\v4\analyze-mNN.txt` 均为 Python 2.7 的报错文本（PATH 上的 `python` = `C:\Python27\python.exe`）。
- **修法**（`preserved\opt-gate2-20261222\night-watch-v4.ps1`，19,349 B，UTF-8 **带 BOM**，sha256 `f41990ed88ef21dac342d47d1f13e6beb452fbeadf47acaa126c5872cf9223d9`）：
  - 新增 `$pyExe = 'C:\Users\xyh\AppData\Local\Programs\Python\Python313\python.exe'`（在 `$D = …` 之后）；
  - 启动行加一条 `python check: <path> (<ver>) ok=True`（5.1 下实测输出 `Python 3.13.17`）；
  - 分析器调用由 `python …` 改为 `& $pyExe (Join-Path $D 'analyze-gate-pair-g3-v4.py') $runDir *> (Join-Path $v3 "analyze-$tag.txt")`，随后 `$arc = $LASTEXITCODE`，非 0 时记 `ROUND <tag>: analyzer rc=<n> (see analyze-<tag>.txt)`。
- **验证**：Windows PowerShell 5.1.19041 语法解析 0 error；用 5.1 对片段实测 `python check: … (Python 3.13.17) ok=True`、分析器 rc=0 且 verdict JSON 能解析。
- **没做**：没有重挂计划任务。`NotchMonNightWatch4` 是 `ONCE`（StartBoundary 2026-12-23 21:00），`LastRunTime 2026/12/23 21:00:00`、`LastTaskResult 0`、`NextRunTime` 空、状态 `Ready` —— 下一次要跑得重新建任务或改 `/SC DAILY 21:00`（未做，等结论）。

#### 12.8 结论建议（**不开闸**；建议：收手，清理降级为「仅手动 + 只读诊断」）

1. **先否决两条「再测一次」的路**（都是这轮实测直接给出的）：
   - **换正确口径再测 cmd5**（用 `PageCountByPriority[0]` 当 `sb_low`）：本机 prio 0 三次采样 0–1.4 MB，就算测得准，`got` 也只能是 0–1 MB，再跑 N 夜也一样不过 —— **不值得**。
   - **按优先级分档清**（只清 prio 4–5 那一千多 MB）：Windows 只给外露两个内存列表命令 —— `MemoryPurgeStandbyList`(4) = 清全部待机（就是 R8 测过、有硬缺页代价的 cmd4）、`MemoryPurgeLowPriorityStandbyList`(5) = 只清 prio 0。**「清 prio 5、留 prio 4」没有 API**；要动那 1000–3000 MB 就只能回到 cmd4 的全清。
2. **建议走这条路：就此收手**——清理动作维持**仅手动**（默认关、不自动清），保留 `nm.exe whoeats` 作**只读诊断**；本轮 20 轮作为负证据归档：
   - `whoeats` 的「低优先级待机」一行要**改名**为「待机（Normal+Reserve，优先级 0–5）」；可选：加一行直读 `PageCountByPriority[0]` 或干脆不给，避免再次名不副实；
   - `optFastThread` 那条 `sbLow>=300 MB` 的前置条件在这套口径下不成立，若将来要动这块代码，应改为「prio 0 直读」或删掉；
   - 结论一句话：**在「没有 API 只清 prio 5」+「prio 0 常年 ≤1.4 MB」这两个事实下，cmd5 是空操作、cmd4 有代价，自动清理这条路没有第三个选项。**
3. 若用户仍要再跑一夜：唯一建议的「最小步」是只改口径不改变行为（`sb_low` 改成 `PageCountByPriority[0]` 直读、日志改名），**预期 V 仍 0/6**——那次只为把计量口径钉死，不作为过闸依据。**未改任何代码、未开闸、未动生产、未发 5.10.28。**

证据：`out\v4\analyze-all-m.txt` / `analyze-all-m-rerun.txt`、`out\v4\rounds.tsv`、`out\v4\night-watch.log`、`out\v4\night-watch-end.txt`、`out\pair-g3-m01..m20\`（`iso-snap\ui.log`、`analysis.json`、`analysis.txt`）、`out\v4\lowprio-probe-20261224.txt`、`out\v4\lowprio-bracket-20261224.txt`、`tmp\lowprio-probe.ps1`、`tmp\lowprio-bracket.ps1`、`receipt.json` → `r9_cmd5_round.night_20261224_result` / `r9_cmd5_round.lowprio_counter_probe_20261224` / `r9_cmd5_round.python_path_fix_20261224`。
