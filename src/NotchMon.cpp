// NotchMon —— 顶部刘海监控条（界面进程，普通权限，不弹 UAC）
// 单行三项：CPU% / 内存 百分比 + 剩余 GB / 温度 °C
// 频率那项已删除：本机 PROCTHROTTLEMAX=60%、PROCFREQMAX=1800MHz，MSR 0x198 恒 1700MHz，静态数字没有信息量。
// 温度来自 NotchMonSens.exe（计划任务 HighestAvailable）写入的共享内存。
// 鼠标穿透，只有右端那颗长药丸可点（双击 = 看现在谁在吃（只读归因），悬停 = 淡入“优化”两字）。
// 逃生口 = 托盘三项 + 全局热键 Win+Alt+K（显示/隐藏）、Win+Alt+O（优化）。
//
// v4 相对 v3 的改动：
//   1) 全尺寸按 DPI 缩放（基线 144dpi），并处理 WM_DPICHANGED —— 改系统缩放后条会按比例重排
//   2) 内存改成 “74%” 大字 + “/4.2G free” 小字，先给结论再给余量
//   3) CPU 显示 3 秒 EMA，不再每秒乱跳；胶囊也跟 EMA 走
//   4) 前台全屏（游戏/全屏视频/演示）时自动隐藏，退出全屏自动回来
//   5) TEMP 增加心跳判据：reader 超过 15 秒没写 stamp 才显示 off，能区分“还没采到”和“进程死了”
//
// v5.5.1：优化结果不再弹流水账文本框，改成自绘卡片（右下角，15 秒自收、鼠标压上去暂停）
//   数据来自 Optimize.ps1 写的 optimize_result.txt（UTF-8、竖线分隔），由本进程自绘：
//   结论行（起点 → 现值 + 差值胶囊）→ 收益（逐项真实回收）→ 名义收页（≈ 标上限）→ 回落 → 没碰 N 项。
//   卡片画一次就缓存，平时零开销；没读到时脚本才退回原来的文本框，绝不吞掉汇总。
//
// 编译：g++ -O2 -s -mwindows -municode -o NotchMon.exe NotchMon.cpp -lgdi32 -luser32 -lshell32
#include <windows.h>
#include <shellapi.h>
#include <tlhelp32.h>
#include <pdh.h>
#include <pdhmsg.h>
#include <psapi.h>
#include <commdlg.h>
#include <stdint.h>
#include <stdio.h>
#include <stdarg.h>
#include <stdlib.h>
#include <math.h>
#include <time.h>
#include <string.h>
#include "nm_status.h"     // 状态快照的结构 + 格式化：nm.exe 与本进程共用，口径不许分家
#include "nm_panel.h"      // 两态面板（ADR-7）：面板只管画，数据从 Panel2Pull 出
#include "nm_safety.h"     // 跨 UI/守护进程共享的 fail-closed 动作策略
#include "nm_exp.h"        // 策略实验闭环：profile/run/samples/ledger 落盘与等长窗口对比
#include "nm_response.h"   // 采样线程发一个消息，UI 回执；不测其他应用
#include "nm_resp_wire.h"  // 动作流程 -> 响应测量层接线（锚点/面板 ack/D3 合成帧判定）
#include "nm_diag.h"       // 只读四维卡顿归因：点「优化」药丸时直接采，不启子进程、不写文件

// ---------------- 共享内存布局（与 NotchMonSens.cpp 必须逐字节一致） ----------------
#define SENS_MAP_NAME L"Local\\NotchMonSens_v1"
#define SENS_MAGIC    0x4D4D5331u   // 'MMS1'

struct SensData
{
    double   tempC;
    double   freqMHz;
    uint32_t valid;
    uint32_t stamp;
    uint32_t magic;
    uint32_t errCode;    // 0=ok；1 dll；2 exports；3 open；4 blob missing；5 blob bad；6 load rc；7 read fail
    char     errReason[64];
};

// ---------------- 常量（全部是 144dpi 下的物理像素，实际值走 PX() 缩放） ----------------
#define CLS_NOTE L"NotchMonBar"
#define CLS_MSG  L"NotchMonMsg"     // 托盘/热键用的隐藏消息窗
#define WM_TRAY  (WM_APP + 1)
#define ID_TRAY  1
#define ID_HOTKEY 1
#define ID_HOTKEY_OPT 2        // 直接跑优化，不用找托盘
#ifndef NM_INSTANCE_MUTEX
#define NM_INSTANCE_MUTEX L"Local\\NotchMonUI_v1"
#endif
#define ID_M_SHOW 1001
#define ID_M_OPT  1002
#define ID_M_QUIT 1003
#define ID_M_POL  1004         // 放行名单（白名单）管理窗
#define ID_M_DEEP 1005         // 深度扫描（跑脚本，慢；会关闲进程）
#define ID_M_STATUS 1006       // 状态一览（权限 / 内存 / 采样 / 最近一轮）
#define ID_M_LOG  1007         // 打开日志目录
#define ID_M_SENSON 1008       // 启动传感器
#define ID_M_SENSOFF 1009      // 停止传感器
#define ID_M_PANEL 1010        // 管理页
#define ID_M_TB_TASKBAR 1011   // 显示位置：任务栏
#define ID_M_TB_NOTCH   1012   // 显示位置：刘海条
#define ID_M_TB_OFF     1013   // 显示位置：都不显示

static int  g_showMode = -1;   // -1=还没定 0=刘海条 1=任务栏 2=都不显示
static void SetShowMode(int mode, bool save);
static HWND  g_tb;                 // 任务栏条窗口（定义在文件后半段，设置项要问它是否真可见）

#define BASE_DPI 144          // 设计基线：150% 缩放。所有 BASE_* 都是这个 DPI 下的像素
#define MAX_W 1400            // 缓冲区上限（覆盖到 300% 缩放）
#define MAX_H 96

static const int BASE_W = 700;        // 三项 + 长药丸；12pt 保得住
static const int BASE_H = 48;         // 48 才装得下 12pt 的数值（44 会把 Consolas 字形切掉）
static const int BASE_RAD = 22;       // 圆角加大，更像从屏幕边缘长出来的一体件
static const int BASE_PAD_X = 26;
static const int BASE_CAP_H = 36;     // 胶囊高度
static const int BASE_CAP_PAD = 13;   // 胶囊内左右留白
static const int BASE_LBL_GAP = 8;
static const int BASE_GEAR_W = 72;    // 右端长药丸（唯一能点的区域）
static const int BASE_GEAR_H = 28;
static const int BASE_GEAR_GAP = 16;
static const int BASE_SEP_GAP = 8;    // 旧的竖线间距（保留常量，已不再画竖线）
static const BYTE LAYER_ALPHA = 220;  // 220/255 ≈ 86%：比原来透明一档，又不至于被壁纸花纹吃掉文字

// 颜色
static const COLORREF COL_BG      = RGB(20, 22, 27);
static const COLORREF COL_BG_TOP  = RGB(36, 39, 47);   // 竖向渐变的顶部
static const COLORREF COL_BG_BOT  = RGB(13, 14, 18);   // 竖向渐变的底部
static const COLORREF COL_EDGE_TOP= RGB(58, 64, 78);
static const COLORREF COL_EDGE_BOT= RGB(10, 11, 14);
static const COLORREF COL_EDGE_LR = RGB(44, 48, 59);
static const COLORREF COL_SEP     = RGB(44, 50, 62);
static const COLORREF COL_CPU     = RGB(238, 243, 250);
static const COLORREF COL_MEM     = RGB(120, 212, 245);
static const COLORREF COL_MEM_SUB = RGB(146, 198, 222);  // “/4.2G free” 小字，比主数字暗一档
static const COLORREF COL_FREQ    = RGB(250, 190, 110);
static const COLORREF COL_TEMP    = RGB(248, 146, 146);
static const COLORREF COL_MUTED   = RGB(124, 132, 146);
static const COLORREF COL_DIM     = RGB(126, 136, 149);  // 卡片 / 名单次级文字（对比度 5.05 on CARD）
static const COLORREF COL_PILL_BG = RGB(27, 30, 37);
static const COLORREF COL_PILL_BD = RGB(74, 82, 98);   // 常态描边
static const COLORREF COL_PILL_HI = RGB(126, 138, 158); // 悬停 / 触发后的亮边

// ---------------- 全局 ----------------
static HWND  g_note = NULL, g_msg = NULL;
static HDC   g_dcBg = NULL, g_dcFrame = NULL, g_dcScreen = NULL;
static HBITMAP g_bmBg = NULL, g_bmFrame = NULL;
static void* g_bitsBg = NULL;
static void* g_bitsFrame = NULL;
static BYTE  g_alpha[MAX_W * MAX_H];

static HFONT g_fVal = NULL;
static HFONT g_fSub = NULL;      // “/4.2G free” 小字
static HFONT g_fLbl = NULL;
static HFONT g_fBtn = NULL;
static HBRUSH g_brSep = NULL;

static HICON g_icon = NULL;
static NOTIFYICONDATAW g_nid;
static bool  g_visible = true;
static bool  g_autoHidden = false;   // 全屏时自动藏起（区别于用户手动隐藏）
static int   g_posX = 0;
static int   g_dpi = BASE_DPI;
static int   g_w = BASE_W, g_h = BASE_H;

// 数据
static double g_cpu = 0, g_cpuEma = 0, g_memUsed = 0, g_memTotal = 0;
static volatile LONG g_cpuInst = 0;   // 最近一段实测忙占比 ×10（5.10.4：闸门不能只认 EMA）
static DWORD g_cpuInstAt = 0;         // 上面那份的采集时刻；超过 3 秒没更新就当失效
// 情境（5.9.9）：定义在守护段，动作账与面板要提前用，先给声明
const char* ScenTag(void);
const wchar_t* ScenNameW(void);
static double g_tempPkg = 0;          // HWiNFO 共享内存读到的封装温度，0 = 不可用
// 句柄账缓存（5.10.4）：由采样线程每 10 秒刷一次；面板只读，不再自己调 GetGuiResources
static DWORD g_gdiObj = 0, g_userObj = 0;
static void HwEnsure(void);
static void HwPoll(void);
static int  HwReadCores(double* out, int cap);

// 压力判据（5.10.4）：EMA 平滑掉毛刺，但也把“压力刚上来”那一刻平滑掉了。
// 压力下所有跨进程窗口调用都在赌停顿，闸门必须在这一刻就关上，所以取两者的大者：
// 最近的实测（3 秒内有效）+ 3 秒时间常数的 EMA。阈值统一 85%。
static bool CpuPressed(void)
{
    if (g_cpuEma >= 85.0) return true;
    DWORD now = GetTickCount();
    DWORD at  = (DWORD)g_cpuInstAt;
    // 5.10.25：闸门的输入本身也会被饿死。采样线程是 BELOW_NORMAL，整机算满时它常被拖住
    // 3 秒以上（ui.log: slow sampler 5375 ms），此刻 g_cpuInst 过期、EMA 还没爬过 85%，
    // 闸门在最不该开的时候开着——实测 13 s 那一次 WM_PAINT 就是这么进去的。
    // 判据过期 = 拿不到“现在不忙”的证据，按压力处理；下一次采样（1 Hz）回来自然放行。
    if (at && (DWORD)(now - at) >= 3000) return true;
    if (at && (DWORD)(now - at) < 3000)
    {
        if ((double)InterlockedCompareExchange(&g_cpuInst, 0, 0) / 10.0 >= 85.0) return true;
    }
    return false;
}

// 系统级回收目前暂停；须有本机前台响应配对证据后再决定是否开放。
static const bool g_memoryActionsEnabled = NM_MEMORY_ACTIONS_ENABLED != 0;
// 低可用内存本身就是压力；CPU 短暂低于阈值不能授权裁剪工作集。
static bool OptPressureGate(bool cpuPressed, int availableMB)
{
    return cpuPressed || availableMB < 2560;
}

// 实验实例开关（只在隔离构建里开）：-DNM_TEST_RIG_FORCE 或环境变量 NM_TEST_RIG=1。
// nm_panel.cpp 里那份 TestRigOn() 管的是“窗口屏外+不抢焦点”，这里这一份只管
// “配对实验要不要放宽内存压力门槛”——分开写，谁改谁不影响谁。
static bool RigOverride(void)
{
#ifdef NM_TEST_RIG_FORCE
    return true;
#endif
    static int cached = -1;
    if (cached < 0)
    {
        wchar_t b[8] = { 0 };
        cached = (GetEnvironmentVariableW(L"NM_TEST_RIG", b, 8) > 0 && b[0] == L'1') ? 1 : 0;
    }
    return cached == 1;
}

static void UiLog(const char* fmt, ...);
static int g_blitSkip = 0;
static DWORD g_blitSkipLog = 0;
static bool BlitSkip(void)
{
    if (!CpuPressed()) return false;
    if (g_blitSkip++ == 0)
    {
        DWORD now = GetTickCount();
        if (!g_blitSkipLog || now - g_blitSkipLog > 30000)
        {
            g_blitSkipLog = now;
            UiLog("blit skipped under pressure (ema %.0f inst %.1f)\n", g_cpuEma,
                  (double)InterlockedCompareExchange(&g_cpuInst, 0, 0) / 10.0);
        }
    }
    return true;
}
static void BlitResume(void)
{
    if (!g_blitSkip) return;
    UiLog("blit resumed after %d skipped frames\n", g_blitSkip);
    g_blitSkip = 0;
}
static double g_temp = 0, g_freq = 0;
// 温度的"最近一分钟区间"：MSR 只有 1℃ 粒度，空载时 46/47 来回跳，只显示一个数会像是假的。
// 采样在心跳那一拍推进（每秒一次），面板据此画 46–47℃ 或单值。
static int  g_tRing[60] = { 0 };
static int  g_tRingN = 0, g_tRingAt = 0;
static void TempRingPush(int c)
{
    if (c <= 0) return;
    g_tRing[g_tRingAt] = c;
    g_tRingAt = (g_tRingAt + 1) % 60;
    if (g_tRingN < 60) g_tRingN++;
}
static void TempRange(int* mn, int* mx)
{
    *mn = -1; *mx = -1;
    if (g_tRingN <= 0) return;
    int a = 999, b = -999;
    for (int i = 0; i < g_tRingN; i++)
    {
        int v = g_tRing[i];
        if (v <= 0) continue;
        if (v < a) a = v;
        if (v > b) b = v;
    }
    if (a == 999 || b == -999) return;
    *mn = a; *mx = b;
}
static bool   g_tValid = false, g_fValid = false;
static ULONG64 g_pIdle = 0, g_pKern = 0, g_pUser = 0;
static bool   g_hasPrev = false;
static HANDLE g_map = NULL;
static SensData* g_sens = NULL;

// reader 心跳（stamp 每秒 +1；超过 15 秒没变 = 进程不在或共享内存失效）
static uint32_t g_stampSeen = 0;
static DWORD    g_stampChangeAt = 0;
static bool     g_sensStale = false;
static uint32_t g_sensErrCode = 0;
static char     g_sensErrReason[64] = { 0 };

// 排版
static int   g_pt10 = 120;            // 字号（0.1pt），实测自适应
static int   g_boxX[3] = { 0 }, g_boxW[3] = { 0 };          // 每项整体（含胶囊）
static int   g_lblW[3] = { 0 }, g_valW[3] = { 0 }, g_subW = 0;
static bool  g_gauge[3] = { true, true, false };            // 只有 CPU/MEM 套胶囊
static const wchar_t* g_lbl[3] = { L"处理器", L"内存", L"温度" };   // HIG B3：中文标签与条上中文文案一致；宽度由 TextW 动态量
static RECT  g_gearRect = { 0, 0, 0, 0 };                    // 唯一可点区域（长药丸）
static wchar_t g_sCpu[16], g_sMemPct[8], g_sMemSub[24], g_sTemp[16];

// 胶囊动画（320ms easeOutCubic，只在数值变化时跑）
static double g_ratio[2] = { 0, 0 };        // 当前显示比例
static double g_ratioFrom[2] = { 0, 0 };
static double g_ratioTo[2] = { 0, 0 };
static DWORD  g_animStart = 0;
static bool   g_animating = false;

// 药丸键的悬停 / 触发反馈
static bool   g_trackLeave = false;         // 是否已挂 TrackMouseEvent
static double g_hoverA = 0;                 // 0 = 只显示三条彩条，1 = “优化”两字完全显现
static bool   g_hoverIn = false;
static DWORD  g_flashStart = 0;             // 双击触发后亮边的时间戳（0 = 无）
static bool   g_flash = false;
static DWORD  g_btnLastDown = 0;            // 自己判定双击用（系统双击消息不一定来）

// 优化任务的可见状态：跑的时候药丸里有一条周期扫过的高光 + 描边脉动；结束后亮一个对勾再淡出
static int    g_runState = 0;               // 1 = 扫光在手（默认 2.4 秒自走，不跟脚本时长绑死）
static DWORD  g_lastOpt = 0;                // 上次触发优化的时间，60 秒内重按只放动画
static wchar_t g_optNote[96] = L"";         // 上一次"没起来"的原因：面板按钮下方直接显示，消灭"点了没反应"
static DWORD   g_optNoteAt = 0;
static DWORD  g_lastDeep = 0;               // 深度扫描自己一份冷却，别被秒级那轮顶掉
static bool   g_forceHover = false;         // 调试口 NOTCHMON_FORCE_HOVER=1：假装鼠标停在药丸上
static DWORD  g_runStart = 0;               // 扫光起点
static double g_runPhase = 0;               // 0..1，扫光相位，1.2 秒一轮
static DWORD  g_doneStart = 0;              // 结束对勾的起点（0 = 不显示）
static HANDLE g_proc = NULL;                // 优化脚本进程句柄，只用来挡重复双击 + 记退出码
static int    g_optBaseMB = -1;             // 优化起跑瞬间的可用内存；收尾时用它算真回收（-1=没在记）
static int    g_optBaseSb = -1;             // 起跑瞬间的（待机+零页）：清理真正该削掉的就是这块
static int    g_optBaseFz = -1;
// 计划任务这条路没有进程句柄可等：脚本收尾的唯一可靠信号是它重写 optimize_result.txt。
// 不记这两个字段的话，任务路径永远落不了账（5.9.4 之前 ver=optimize 的行一条都没有，就是这个原因）。
static bool     g_optViaTask = false;       // 这一轮是计划任务拉起的，等结果文件而不是等进程
static DWORD    g_optTaskAt  = 0;           // 任务投递时刻（超时判据用）
static FILETIME g_optResStamp = { 0, 0 };   // 起跑时 optimize_result.txt 的写入时间
static bool     g_optHasStamp = false;      // 起跑时这个文件是否存在
// 计划任务这条路只有"投递成功"这一个信号：schtasks /run 会成功回 0，哪怕任务里卡着一个
// 10:53 就没退出来的旧实例（今天实际遇到的就是这个）。所以再加一层独立活体信号：
// 脚本一进门就写 optimize_state.txt，界面看到它的时间戳变新，才承认"这一轮真的跑起来了"。
static bool     g_optStarted = false;       // 已经看到脚本写出的 state 文件
static FILETIME g_optStateStamp = { 0, 0 }; // 投递前 optimize_state.txt 的写入时间
static bool     g_optHasState = false;      // 投递前这个文件是否存在

// ================= 落盘线程（5.10.3）：界面线程不再碰文件，也不再等账本锁 =================
// 第三次"点优化就未响应"的现场（摘要）：
//   1) 点击那一刻，界面线程要写进度种子、读进度、读 idle_hist 估时长、写一行 ui.log —— 四趟落盘；
//   2) 同一秒里 1 Hz 心跳进来，又做动作账回填（读 actions.csv + samples.csv，可能要整表重写）、
//      futile 记账、结果卡轮询、进度文件读取；
//   3) 而这些账本操作都在同一个临界区 ActCs 里，快车道线程（点击刚起的那个）也用它写行。
// 于是慢盘 + 锁竞争一起压在界面线程上；实测这台机器压力下单次落盘 7–9 秒，界面 5 秒不取
// 消息就被 Windows 判"没有响应"。这不是某一次调用的毛病，是"界面线程承担落盘"这个结构。
// 所以 5.10.3 把落盘整类搬走：界面只读内存缓存，与文件有关的一切由 IoThread 按拍做。
#define WM_NM_CARDIO (WM_APP + 2)       // 落盘线程读到新的结果卡 → 叫界面去解析与弹卡
#define WM_NM_DEEPDONE (WM_APP + 3)     // 深度扫描后台投递结束 → 界面接管进程句柄/任务状态
#define WM_NM_LABHINT (WM_APP + 4)      // 实验台窗口期满 → 界面统一发托盘提示
#define WM_NM_RESPONSE (WM_APP + 5)
#define WM_NM_LABDONE (WM_APP + 6)     // 实验台后台文件操作完成
#define WM_NM_OPTREQ (WM_APP + 7)      // 脚本入口 diag\opt_request.flag：w=1 先开面板，再走一次 DoOptimize
#define WM_NM_DIAG   (WM_APP + 8)      // 只读卡顿归因采样完成 → 界面刷新卡片（15 秒自收）
static NmResponse g_response;
static DWORD g_sampBeat = 0, g_sampLastMs = 0; // 采样线程唯一所有者
static volatile LONG g_sampCut = 0;             // 本轮采样超预算截断次数
static bool g_tbVisibilityDeferred = false;    // 压力期间跳过窗口/遮挡检查，恢复后补查
#define SAMP_BUDGET_MS 600                      // 单轮采样预算：超时跳过剩余重活

struct NmProgInfo
{
    bool     ok;            // 进度文件可解析（脚本在跑）
    wchar_t  label[40];
    int      total;
    long long rem;
    int      age;           // 进度文件多少秒没更新
};

static CRITICAL_SECTION* IoCs(void)
{
    static CRITICAL_SECTION cs;
    static bool once = (InitializeCriticalSection(&cs), true);
    (void)once;
    return &cs;
}

static NmProgInfo g_progInfo;               // 进度缓存：落盘线程每拍刷新，界面只读
static char  g_resBuf[20480];               // 结果卡原文：落盘线程读文件，界面解析
static DWORD g_resLen = 0;
static int   g_runEst = 170;                // 整轮时长估计（落盘线程 60 s 刷一次）
struct OptFileStamps
{
    bool res, state, prog;
    FILETIME resAt, stateAt, progAt;
};
static OptFileStamps g_optFiles;
static void OptFilesGet(OptFileStamps* out)
{
    EnterCriticalSection(IoCs()); *out = g_optFiles; LeaveCriticalSection(IoCs());
}

static volatile LONG g_ioNeedDeep = 0, g_ioDeepDirect = 0, g_deepPending = 0;
static HANDLE g_thIo = NULL, g_evIo = NULL;
static HANDLE g_deepProc = NULL;            // IoThread → WM_NM_DEEPDONE → g_proc，跨线程只交接一次
static bool g_deepViaTask = false;
static DWORD g_deepTaskAt = 0;
static int g_deepStatus = 0;                // 0=拒绝/失败 1=任务已投递 2=脚本直跑
static wchar_t g_deepMsg[160] = L"";

static volatile LONG g_ioNeedKill = 0;      // 复位计划任务（原来界面线程起 schtasks 并等 1.5 s）
static volatile LONG g_ioNeedAck  = 0;      // 给脚本写"卡片已画出来"回执
static volatile LONG g_ioNeedAbort = 0;     // 撤掉一行永远填不上的待回填行
static volatile LONG g_ioNeedSeed = 0;      // 写一条进度种子（点下去 / 换阶段）
static volatile LONG g_ioSeedSec  = 0;
static long long     g_ioSeedStart = 0;
static wchar_t       g_ioSeedLabel[40] = L"";
static volatile LONG g_ioNeedAcc  = 0;      // 收尾记账（数值在界面算，落盘在这里）
static int           g_accD = 0, g_accCut = 0, g_accOk = 0;
static wchar_t       g_accHow[32] = L"";

static bool ProgGet(NmProgInfo* out)
{
    if (!out) return false;
    ZeroMemory(out, sizeof(*out));
    if (!TryEnterCriticalSection(IoCs())) return false;
    *out = g_progInfo;
    LeaveCriticalSection(IoCs());
    return true;
}

// 点下去那一刻自己先摆一份"在跑"，卡片才不用等文件；真正的落盘由 IoThread 补上
static void ProgSet(const wchar_t* label, int total, long long startUnix)
{
    NmProgInfo p; ZeroMemory(&p, sizeof(p));
    p.ok = true;
    wcsncpy_s(p.label, 40, label ? label : L"", _TRUNCATE);
    p.total = total;
    long long el = (long long)time(NULL) - startUnix;
    if (el < 0) el = 0;
    p.rem = (long long)total - el;
    p.age = 0;
    EnterCriticalSection(IoCs()); g_progInfo = p; LeaveCriticalSection(IoCs());
}

static int ProgEstGet(void)
{
    EnterCriticalSection(IoCs()); int e = g_runEst; LeaveCriticalSection(IoCs()); return e;
}

static void IoSeedProg(const wchar_t* label, int sec, long long startUnix)
{
    EnterCriticalSection(IoCs());
    wcsncpy_s(g_ioSeedLabel, 40, label ? label : L"", _TRUNCATE);
    g_ioSeedSec = sec;
    g_ioSeedStart = startUnix;
    InterlockedExchange(&g_ioNeedSeed, 1);
    LeaveCriticalSection(IoCs());
}

static void IoKillTask(void)     { InterlockedExchange(&g_ioNeedKill, 1); }
static void IoAckCard(void)      { InterlockedExchange(&g_ioNeedAck, 1); }
static void IoAbortPending(void) { InterlockedExchange(&g_ioNeedAbort, 1); }

static void IoAccQueue(int d, int cut, int ok, const wchar_t* how)
{
    EnterCriticalSection(IoCs());
    g_accD = d; g_accCut = cut; g_accOk = ok;
    wcsncpy_s(g_accHow, 32, how ? how : L"?", _TRUNCATE);
    InterlockedExchange(&g_ioNeedAcc, 1);
    LeaveCriticalSection(IoCs());
}

static void   OptBaseSnap(void);            // 定义在账本快照之后（那里才拿得到 g_led）
static int    OptFzNow(void);               // 同一份新鲜度判据，FZ 无效时才回退可用差
static int    StandbyLowMB(void);           // 同上：低优先级待机 MB（压力闸门用）
static int    StandbyLowMBFresh(void);      // 现采低优先级待机 MB（-1=取不到）；清待机前后各一次，差值即清掉量
static int    CommitUsedPct(void);          // 已提交/提交上限（%），0=取不到
static int    IniGet(const wchar_t* sec, const wchar_t* key, int def);   // 定义在配置加载之后

// 可用物理内存（MB）：只用来给"真回收"记账，口径固定，不和 PDH 那套混着算。
// 5.10.4：改成读采样线程发布的缓存值。这一句原来是 GlobalMemoryStatusEx ——
// 点优化那一刻（DoOptimizeDeep 记基线、FinishOptimizeAccounting 收尾）就挂在界面线程上，
// 而同一对系统查询实测吃过 14.7 秒（ui.log: slow timer1 …cpu=14782…）。
// 缓存由 SampleThreadProc 每秒刷一次，误差 ≤1 秒，记账口径不变（同一个 ullAvailPhys）。
static volatile LONG g_availMB = 0;         // 采样线程写，其余人只读；0 = 还没采到
static int AvailPhysMB(void)
{
    int v = (int)InterlockedCompareExchange(&g_availMB, 0, 0);
    return v > 0 ? v : -1;
}
static volatile LONG g_fastBusy = 0;        // 快车道是否正在动手（1 = 忙）
static volatile LONG g_fastAt = 0;          // 这一轮什么时候开始的：忙的时候能把'卡了多久'说出来

// 界面线程心跳：每处理一条消息 +1。看门狗线程靠它抓"窗口未响应"的现场，
// 省得下次再卡只能靠猜（历史上这条只能看到"某个动作之后弹了未响应框"）。
static volatile LONG g_uiBeat = 0;
static volatile LONG g_uiBeatAt = 0;        // 最后一条消息被取走的“时刻”（时间戳，不是计数）
static volatile LONG g_uiMsg = 0;           // 正在处理的最后一条消息
static volatile LONG g_uiTimer = 0;         // 正在处理的最后一条 WM_TIMER 的 ID（停摆时能指到具体那一拍）
static volatile LONG g_uiInPaint = 0;       // 1 = 正卡在绘制里
static volatile LONG g_shutdown = 0;
static HANDLE g_evShutdown = NULL, g_thLedger = NULL, g_thWatch = NULL, g_thRefresh = NULL, g_thFast = NULL;
static HANDLE g_evTbShell = NULL, g_thTbShell = NULL;
static LONG  g_tbShellQuit = 0;
static bool ShuttingDown(void) { return InterlockedCompareExchange(&g_shutdown, 0, 0) != 0; }

// 按 DPI 缩放（基线 144）
static inline int PX(int base) { return MulDiv(base, g_dpi, BASE_DPI); }

// 卡片画布的句柄组（结果卡 / 放行名单 / 管理页共用）。定义放在最前面，
// 因为这三个窗口的全局实例在文件里都声明得比绘制函数早。
struct GfxFrame
{
    HDC     dc;
    HBITMAP bm;
    void*   bits;
    int     tw, th;      // 位图尺寸（内容 + 两侧阴影余量）
    int     w, h;        // 内容尺寸
    int     m;           // 阴影余量
};

// ---------------- 路径：一律按 exe 所在目录算 ----------------
// 安装包会把程序放到 Program Files，绿色版可能被解压到任何盘，所以不能再写死 D:\Wu\NotchMon。
static wchar_t g_root[260] = L"D:\\Wu\\NotchMon";
static wchar_t P_UI_LOG[520], P_IDLE_HIST[520], P_RESULT[520], P_ACK[520], P_STATE[520];
static wchar_t P_PROG[520], P_POLICY[520], P_OPT_LOG[520], P_OPT_PS1[520], P_IDLE_PS1[520], P_DIAG[520], P_GUARD[520], P_INI[520], P_OPTREQ[520];

static void PathUnder(wchar_t* dst, size_t cap, const wchar_t* rel)
{
    swprintf_s(dst, cap, L"%s\\%s", g_root, rel);
}

static void InitPaths(void)
{
    wchar_t exe[260] = { 0 };
    GetModuleFileNameW(NULL, exe, 260);
    wchar_t* slash = wcsrchr(exe, L'\\');
    if (slash) *slash = 0;
    if (exe[0]) wcsncpy_s(g_root, 260, exe, _TRUNCATE);
    PathUnder(P_DIAG,      520, L"diag");
    PathUnder(P_UI_LOG,    520, L"diag\\ui.log");
    PathUnder(P_IDLE_HIST, 520, L"idle_hist.txt");
    PathUnder(P_RESULT,    520, L"optimize_result.txt");
    PathUnder(P_STATE,     520, L"optimize_state.txt");
    PathUnder(P_ACK,       520, L"optimize_result.ack");
    PathUnder(P_PROG,      520, L"optimize_progress.txt");
    PathUnder(P_POLICY,    520, L"policy.jsonl");
    PathUnder(P_OPT_LOG,   520, L"optimize.log");
    PathUnder(P_OPT_PS1,   520, L"Optimize.ps1");
    PathUnder(P_IDLE_PS1,  520, L"IdleScan.ps1");
    PathUnder(P_GUARD,     520, L"diag\\guard.log");
    PathUnder(P_OPTREQ,    520, L"diag\\opt_request.flag");
    PathUnder(P_INI,       520, L"NotchMon.ini");
    CreateDirectoryW(P_DIAG, NULL);       // 被拷到新目录时 diag 还不存在，先建出来
}

// ---------------- 诊断日志（追加写，启动时先清空） ----------------
static void UiLogReset(void)
{
    // 启动时不再硬清空：把上一次那份挪成 ui.log.old 再开新档。
    // 偶发故障（任务栏条不见了、托盘图标没了）唯一能查的就是这一截尾巴，清掉等于自毁证据。
    wchar_t old[1024];
    wcscpy_s(old, 1024, P_UI_LOG);
    wcscat_s(old, 1024, L".old");
    MoveFileExW(P_UI_LOG, old, MOVEFILE_REPLACE_EXISTING);
    HANDLE f = CreateFileW(P_UI_LOG, GENERIC_WRITE,
                           FILE_SHARE_READ | FILE_SHARE_WRITE, NULL, CREATE_ALWAYS, 0, NULL);
    if (f != INVALID_HANDLE_VALUE) CloseHandle(f);
}

// ---------------- 诊断日志（5.10.3：界面线程只入队，落盘另起线程） ----------------
// 事实：这台机器在压力下单次落盘实测 7–9 秒（ui.log: "slow sample 9016 ms（量机器 0 · 落盘 9016）"）。
// 5.10.2 及以前的 UiLog 每写一行都 CreateFile+WriteFile+Close 一趟，且直接跑在界面线程上：
// 点优化那一刻要写 "card run: shown"，1 Hz 心跳的自愈分支也会写。撞上一次慢盘就是 5 秒不取
// 消息——正是 Windows 判"应用程序没有响应"的判据（第三次复发的同一条链）。
// 现在界面侧只做一次内存拷贝入队（互斥里没有 IO，微秒级），落盘交给 UiLogThread；
// 崩溃过滤器改用 UiLogSync 直写，保证最后一行不丢。
#define UILOG_SLOT 512
static char g_logRing[UILOG_SLOT][512];
static int  g_logHead = 0, g_logTail = 0, g_logN = 0;
static volatile LONG g_logDrop = 0;
static HANDLE g_evLog = NULL;
static volatile LONG g_logQuit = 0;
static HANDLE g_thLog = NULL;

static CRITICAL_SECTION* LogCs(void)
{
    static CRITICAL_SECTION cs;
    static bool once = (InitializeCriticalSection(&cs), true);
    (void)once;
    return &cs;
}

static void UiLogWriteRaw(const char* s)
{
    if (!s || !s[0]) return;
    HANDLE f = CreateFileW(P_UI_LOG, GENERIC_WRITE,
                           FILE_SHARE_READ | FILE_SHARE_WRITE, NULL, OPEN_ALWAYS, 0, NULL);
    if (f == INVALID_HANDLE_VALUE) return;
    SetFilePointer(f, 0, NULL, FILE_END);
    DWORD w = 0;
    WriteFile(f, s, (DWORD)strlen(s), &w, NULL);
    CloseHandle(f);
}

static DWORD WINAPI UiLogThread(LPVOID)
{
    char line[512];
    for (;;)
    {
        WaitForSingleObject(g_evLog, 300);
        for (;;)
        {
            bool have = false;
            EnterCriticalSection(LogCs());
            if (g_logN > 0)
            {
                memcpy(line, g_logRing[g_logTail], sizeof(line));
                g_logTail = (g_logTail + 1) % UILOG_SLOT;
                g_logN--;
                have = true;
            }
            LeaveCriticalSection(LogCs());
            if (!have) break;
            UiLogWriteRaw(line);
        }
        LONG drops = InterlockedExchange(&g_logDrop, 0);
        if (drops > 0)
        {
            char b[80];
            snprintf(b, sizeof(b), "(ui log dropped %ld lines: 落盘追不上)\n", (long)drops);
            UiLogWriteRaw(b);
        }
        if (InterlockedCompareExchange(&g_logQuit, 0, 0)) break;
    }
    return 0;
}

static void UiLog(const char* fmt, ...)
{
    char buf[512];
    va_list ap; va_start(ap, fmt);
    int n = vsnprintf(buf, sizeof(buf), fmt, ap);
    va_end(ap);
    if (n <= 0) return;
    if (n > (int)sizeof(buf) - 1) n = (int)sizeof(buf) - 1;
    EnterCriticalSection(LogCs());
    if (g_logN >= UILOG_SLOT)
    {
        g_logTail = (g_logTail + 1) % UILOG_SLOT;
        g_logN--;
        InterlockedIncrement(&g_logDrop);
    }
    memcpy(g_logRing[g_logHead], buf, (size_t)n + 1);
    g_logHead = (g_logHead + 1) % UILOG_SLOT;
    g_logN++;
    LeaveCriticalSection(LogCs());
    if (g_evLog) SetEvent(g_evLog);
}

// 只在崩溃过滤器里用：不走队列，直接写盘
static void UiLogSync(const char* fmt, ...)
{
    char buf[512];
    va_list ap; va_start(ap, fmt);
    int n = vsnprintf(buf, sizeof(buf), fmt, ap);
    va_end(ap);
    if (n > 0) UiLogWriteRaw(buf);
}

// 只在线程已退出后释放 owner；超时保留线程及其事件/映射依赖。
// 默认 3 秒只覆盖正常收尾；被内核拖住的线程实测 4.7–7 秒才返回，stop 函数按各自 owner 另给预算。
static bool JoinOwned(HANDLE& thread, const char* name, DWORD timeoutMs = 3000)
{
    if (!thread) return true;
    DWORD result = WaitForSingleObject(thread, timeoutMs);
    if (result != WAIT_OBJECT_0)
    {
        UiLog("shutdown: %s join result=%lu after %lu ms, dependencies retained\n", name, (unsigned long)result, (unsigned long)timeoutMs);
        return false;
    }
    CloseHandle(thread); thread = NULL;
    return true;
}

static void UiLogStart(void)
{
    if (!g_evLog) g_evLog = CreateEventW(NULL, FALSE, FALSE, NULL);
    if (!g_evLog) return;
    g_thLog = CreateThread(NULL, 0, UiLogThread, NULL, 0, NULL);
}

static bool UiLogStop(void)
{
    InterlockedExchange(&g_logQuit, 1);
    if (g_evLog) SetEvent(g_evLog);
    // 慢盘上一行落盘实测 7–9 秒；3 秒就 TerminateProcess 会把退出证据截断在最后一行。
    if (!JoinOwned(g_thLog, "log", 8000)) return false;
    if (g_evLog) { CloseHandle(g_evLog); g_evLog = NULL; }
    return true;
}

// 未处理异常：只在 ui.log 留一行证据（异常码 / 出错地址 / 读写哪块内存）。
// 不做分配、不试图恢复，写完照系统默认流程结束 —— 目的只是让"偶尔崩一次"有据可查。
static LONG WINAPI CrashFilter(EXCEPTION_POINTERS* ep)
{
    const EXCEPTION_RECORD* er = (ep && ep->ExceptionRecord) ? ep->ExceptionRecord : NULL;
    unsigned long code = er ? (unsigned long)er->ExceptionCode : 0ul;
    unsigned long at = er ? (unsigned long)(uintptr_t)er->ExceptionAddress : 0ul;
    const char* kind = "?";
    unsigned long bad = 0;
    if (er && er->NumberParameters >= 2)
    {
        bad = (unsigned long)(uintptr_t)er->ExceptionInformation[1];
        kind = er->ExceptionInformation[0] == 1 ? "write" : "read";
    }
    UiLogSync("CRASH code=0x%08lX at=0x%08lX kind=%s bad=0x%08lX\n", code, at, kind, bad);
    return EXCEPTION_CONTINUE_SEARCH;
}

// ---------------- 界面心跳看门狗 ----------------
// 窗口被判"未响应"的门槛是 5 秒不取消息。这里 500 ms 看一次心跳：
// 停 2 秒就记一行（最后处理的消息 + 是否正卡在绘制），恢复后再记一行历时。
// 只写日志，不动界面、不杀进程 —— 取证用的，不是自愈用的。
static DWORD WINAPI UiWatchThread(LPVOID)
{
    // 看门狗只做时间戳比对，几乎不占 CPU；抬到 ABOVE_NORMAL，避免整机算满时它自己被饿，
    // 把“我没被调度”误记成“界面停了”。
    SetThreadPriority(GetCurrentThread(), THREAD_PRIORITY_ABOVE_NORMAL);
    // 5.10.4 修正：原来靠“计数有没有变”判停摆，而这条看门狗自己也是普通优先级线程，
    // 整机被算满时它会被延后调度 10 秒以上——于是把“我没看到”记成“界面停了 61 秒”，
    // 量出来的数是假的（同一段 ui.log 里 Responding 一直是 True）。
    // 现在比的是时间戳：界面每取一条消息就把时刻写进 g_uiBeatAt，停摆时长 = 现在 - 那个时刻，
    // 与看门狗自己有没有被饿无关。
    LONG at = 0;
    bool said = false;
    for (;;)
    {
        DWORD s0 = GetTickCount();
        if (WaitForSingleObject(g_evShutdown, 500) == WAIT_OBJECT_0 || ShuttingDown()) break;
        // 看门狗自己也会被饿：我睡 500 ms、实际过去 58 秒的时候，下面算出来的“停摆时长”
        // 其实是“我没被调度”，不能当成界面停了。这一行把这种情况直接写明白（5.10.4）。
        DWORD gap = GetTickCount() - s0;
        if (gap > 3000)
            UiLog("watchdog delayed %lu ms（看门狗自己被饿，紧接着的停摆数值不可信）\n", (unsigned long)gap);
        DWORD t = GetTickCount();
        if (!t) t = 1;
        LONG bat = g_uiBeatAt;
        if (bat == at)
        {
            if (!at) { at = bat; continue; }
            if (!said && (DWORD)(t - (DWORD)at) > 2000)
            {
                said = true;
                UiLog("ui stall: %lu ms, last msg 0x%04X, timer=%d, painting=%d\n",
                      (unsigned long)((DWORD)t - (DWORD)at), (unsigned)(LONG)g_uiMsg,
                      (int)InterlockedCompareExchange(&g_uiTimer, 0, 0), (int)g_uiInPaint);
            }
        }
        else
        {
            if (said)
                UiLog("ui: recovered after %lu ms (last msg 0x%04X)\n",
                      (unsigned long)((DWORD)bat - (DWORD)at), (unsigned)(LONG)g_uiMsg);
            at = bat; said = false;
        }
    }
    return 0;
}

// ---------------- 采样 ----------------
static void SampleCpu(void)
{
    ULONG64 i = 0, k = 0, u = 0;
    if (!GetSystemTimes((FILETIME*)&i, (FILETIME*)&k, (FILETIME*)&u))
    { g_cpuInstAt = 0; g_hasPrev = false; return; }
    if (g_hasPrev)
    {
        ULONG64 di = i - g_pIdle, dk = k - g_pKern, du = u - g_pUser;
        ULONG64 dt = dk + du;
        if (dt > 0)
        {
            g_cpu = (1.0 - (double)di / (double)dt) * 100.0;
            if (g_cpu < 0) g_cpu = 0;
            if (g_cpu > 100) g_cpu = 100;
            // 3 秒时间常数的 EMA（1 秒采样 ⇒ 系数 1-e^(-1/3) ≈ 0.283）
            if (g_cpuEma <= 0.0) g_cpuEma = g_cpu;
            else g_cpuEma = g_cpuEma * 0.717 + g_cpu * 0.283;
            // 压力闸不能只认 EMA：3 秒时间常数的 EMA 在负载突然压上来那一拍还停在 40%，
            // 闸门正好在这一拍是开着的——实测第一次 burn 的 4750/5609 ms 就落在这一刻。
            // 所以另发一份“最近一段实测”（×10 存整数），闸门取两者的大者；超过 3 秒没更新当它失效。
            InterlockedExchange(&g_cpuInst, (LONG)(g_cpu * 10.0));
            g_cpuInstAt = GetTickCount();
        }
    }
    g_pIdle = i; g_pKern = k; g_pUser = u; g_hasPrev = true;
}

static void SampleMem(void)
{
    MEMORYSTATUSEX ms; ZeroMemory(&ms, sizeof(ms));
    ms.dwLength = sizeof(ms);
    if (GlobalMemoryStatusEx(&ms))
    {
        g_memTotal = ms.ullTotalPhys / 1073741824.0;
        g_memUsed  = (ms.ullTotalPhys - ms.ullAvailPhys) / 1073741824.0;
        // 记账口径的 MB 版一起发布：界面的 AvailPhysMB() 只读它，绝不自己再问一次内核
        InterlockedExchange(&g_availMB, (LONG)(ms.ullAvailPhys / (1024ULL * 1024ULL)));
    }
}

static void ReadSens(void)
{
    if (!g_map)
    {
        g_map = OpenFileMappingW(FILE_MAP_READ, FALSE, SENS_MAP_NAME);
        if (g_map) g_sens = (SensData*)MapViewOfFile(g_map, FILE_MAP_READ, 0, 0, sizeof(SensData));
    }

    DWORD now = GetTickCount();
    if (!g_stampChangeAt) g_stampChangeAt = now;

    if (!g_sens || g_sens->magic != SENS_MAGIC)
    {
        g_tValid = false; g_fValid = false;
        if (now - g_stampChangeAt > 15000) g_sensStale = true;
        return;
    }

    SensData s = *g_sens;                 // 单次拷贝，避免撕裂
    if (s.magic != SENS_MAGIC) { g_tValid = false; g_fValid = false; return; }

    if (s.stamp != g_stampSeen)            // reader 心跳：stamp 每秒 +1
    {
        if (g_sensStale) UiLog("sens back: stamp=%u\n", s.stamp);
        g_stampSeen = s.stamp;
        g_stampChangeAt = now;
        g_sensStale = false;
        // 温度环不在这里推：这里的值只是 MSR 那一路，HWiNFO 接上后显示的会是另一个数。
        // 统一由 1 Hz 心跳推"真正显示的那个值"，环和显示才不会各说一套。
    }
    else if (now - g_stampChangeAt > 15000 && !g_sensStale)
    {
        g_sensStale = true;
        UiLog("sens stale: stamp=%u no update for 15s\n", s.stamp);
    }

    g_tValid = (s.valid == 1 && s.tempC > 1.0 && s.tempC < 125.0);
    g_temp   = s.tempC;
    g_fValid = (s.freqMHz >= 300.0 && s.freqMHz <= 6000.0);
    g_freq   = s.freqMHz;
    g_sensErrCode = s.errCode;
    memcpy(g_sensErrReason, s.errReason, sizeof(g_sensErrReason));
}

// 温度口径只在这里定义一次：HWiNFO 封装值优先（0.5℃），没有才退回 Sens 的 MSR 值。
// 以前这条三元表达式在刘海条 / 任务栏条 / 管理页各抄一份，改口径要改三处，是熵增的典型。
// 返回 0 = 两路都没有（调用方自己决定显示 "--" 还是 "off"）。
static double TempDisplay(void)
{
    if (g_tempPkg > 0.0) return g_tempPkg;
    return g_tValid ? g_temp : 0.0;
}

// ---------------- 形状（alpha 掩码，按当前 DPI 尺寸重建） ----------------
static void BuildAlpha(void)
{
    const int SS = 4;
    int rad = PX(BASE_RAD);
    for (int y = 0; y < g_h; y++)
    {
        for (int x = 0; x < g_w; x++)
        {
            int cov = 0;
            for (int sy = 0; sy < SS; sy++)
            {
                for (int sx = 0; sx < SS; sx++)
                {
                    double px = x + (sx + 0.5) / SS;
                    double py = y + (sy + 0.5) / SS;
                    bool in = true;
                    if (py >= g_h - rad)
                    {
                        double cy = g_h - rad;
                        if (px < rad)
                        {
                            double dx = px - rad, dy = py - cy;
                            if (dx * dx + dy * dy > (double)rad * rad) in = false;
                        }
                        else if (px > g_w - rad)
                        {
                            double dx = px - (g_w - rad), dy = py - cy;
                            if (dx * dx + dy * dy > (double)rad * rad) in = false;
                        }
                    }
                    if (in) cov++;
                }
            }
            g_alpha[y * g_w + x] = (BYTE)((cov * LAYER_ALPHA) / (SS * SS));
        }
    }
}

// ---------------- 背景（4 倍超采样后降采样，得到抗锯齿的圆角与 1px 描边） ----------------
static void BuildBackground(void)
{
    const int S = 4;
    int bw = g_w * S, bh = g_h * S;
    int rad = PX(BASE_RAD);

    HDC dc4 = CreateCompatibleDC(NULL);
    BITMAPINFO bi; ZeroMemory(&bi, sizeof(bi));
    bi.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
    bi.bmiHeader.biWidth = bw;
    bi.bmiHeader.biHeight = -bh;
    bi.bmiHeader.biPlanes = 1;
    bi.bmiHeader.biBitCount = 32;
    bi.bmiHeader.biCompression = BI_RGB;
    void* bits4 = NULL;
    HBITMAP bm4 = CreateDIBSection(dc4, &bi, DIB_RGB_COLORS, &bits4, NULL, 0);
    if (!bm4) { DeleteDC(dc4); return; }
    SelectObject(dc4, bm4);

    // 竖向渐变：顶部略亮、底部更暗，给表面一点体积感（比纯色更像一块玻璃）
    {
        int tr = GetRValue(COL_BG_TOP), tg = GetGValue(COL_BG_TOP), tb = GetBValue(COL_BG_TOP);
        int br = GetRValue(COL_BG_BOT), bg2 = GetGValue(COL_BG_BOT), bb = GetBValue(COL_BG_BOT);
        for (int y = 0; y < bh; y++)
        {
            int t = y * 255 / (bh - 1);
            COLORREF c = RGB(tr + (br - tr) * t / 255,
                             tg + (bg2 - tg) * t / 255,
                             tb + (bb - tb) * t / 255);
            HBRUSH rowBr = CreateSolidBrush(c);
            RECT rr = { 0, y, bw, y + 1 };
            FillRect(dc4, &rr, rowBr);
            DeleteObject(rowBr);
        }
    }

    HPEN pen = CreatePen(PS_SOLID, S, COL_EDGE_LR);
    HGDIOBJ oldPen = SelectObject(dc4, pen);
    HGDIOBJ oldBr  = SelectObject(dc4, GetStockObject(HOLLOW_BRUSH));
    RoundRect(dc4, S / 2, S / 2, bw - S / 2, bh - S / 2, rad * 2 * S, rad * 2 * S);

    HBRUSH top = CreateSolidBrush(COL_EDGE_TOP);       // 顶部 1px 亮边（同时把上两角压成直角）
    RECT rt = { 0, 0, bw, S };
    FillRect(dc4, &rt, top);
    DeleteObject(top);

    HBRUSH bot = CreateSolidBrush(COL_EDGE_BOT);       // 底部 1px 暗边
    RECT rb = { 0, bh - S, bw, bh };
    FillRect(dc4, &rb, bot);
    DeleteObject(bot);

    SelectObject(dc4, oldPen);
    SelectObject(dc4, oldBr);
    DeleteObject(pen);

    // 4x → 1x
    unsigned char* s4 = (unsigned char*)bits4;
    unsigned char* d1 = (unsigned char*)g_bitsBg;
    for (int y = 0; y < g_h; y++)
    {
        for (int x = 0; x < g_w; x++)
        {
            int r = 0, g = 0, b = 0;
            for (int j = 0; j < S; j++)
                for (int i = 0; i < S; i++)
                {
                    unsigned char* p = s4 + ((size_t)(y * S + j) * bw + (x * S + i)) * 4;
                    b += p[0]; g += p[1]; r += p[2];
                }
            unsigned char* q = d1 + ((size_t)y * g_w + x) * 4;
            q[0] = (unsigned char)(b / 16);
            q[1] = (unsigned char)(g / 16);
            q[2] = (unsigned char)(r / 16);
            q[3] = 255;
        }
    }

    DeleteObject(bm4);
    DeleteDC(dc4);
}

// ---------------- 字号与排版（按实测字宽自适应） ----------------
static int TextW(HDC dc, const wchar_t* s)
{
    SIZE sz; ZeroMemory(&sz, sizeof(sz));
    GetTextExtentPoint32W(dc, s, (int)wcslen(s), &sz);
    return sz.cx;
}

// 字体只在这里造：pt10 是 0.1pt。以前 5 处各写一遍 CreateFontW，
// 字号或字重被谁改漂了都查不出来；现在改字号只改调用参数。
static HFONT MkFont(HFONT* slot, int pt10, int weight, const wchar_t* face)
{
    if (*slot) { DeleteObject(*slot); *slot = NULL; }
    int h = -MulDiv(pt10, g_dpi, 720);
    if (h > -6) h = -6;                       // 极小 DPI 下别退化成 0 高的字体
    *slot = CreateFontW(h, 0, 0, 0, weight, 0, 0, 0, DEFAULT_CHARSET,
                        OUT_TT_PRECIS, CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY, 0, face);
    return *slot;
}

static void CreateValueFont(int pt10)
{
    MkFont(&g_fVal, pt10, FW_BOLD, L"Consolas");
}

static void CreateSubFont(void)
{
    MkFont(&g_fSub, 90, FW_NORMAL, L"Consolas");       // 9pt，比主数字矮一档
}

static void CreateLabelFont(int pt10)
{
    MkFont(&g_fLbl, pt10, FW_SEMIBOLD, L"Segoe UI");
}

// 药丸键上的“优化”两字：中文必须用中文字体，Segoe UI 靠字体链接也能显示但位置会跳
static void CreateButtonFont(void)
{
    MkFont(&g_fBtn, 95, FW_MEDIUM, L"Microsoft YaHei UI");
}

static void Layout(void)
{
    // 用“最宽可能值”占位，保证数字变化时位置不跳
    static const wchar_t* TPL[3] = { L"100%", L"100%", L"88\u00B0C" };
    static const wchar_t* TPL_SUB = L"/15.8G free";
    int padX = PX(BASE_PAD_X), capPad = PX(BASE_CAP_PAD), lblGap = PX(BASE_LBL_GAP);
    int gearW = PX(BASE_GEAR_W), gearH = PX(BASE_GEAR_H), gearGap = PX(BASE_GEAR_GAP);
    int avail = g_w - 2 * padX - gearW - gearGap;

    CreateLabelFont(85);                              // 标签固定 8.5pt，不随数值缩放
    CreateSubFont();
    CreateButtonFont();
    SelectObject(g_dcFrame, g_fLbl);
    for (int i = 0; i < 3; i++) g_lblW[i] = TextW(g_dcFrame, g_lbl[i]);
    SelectObject(g_dcFrame, g_fSub);
    g_subW = TextW(g_dcFrame, TPL_SUB) + 2;

    int sumItems = 0;
    for (g_pt10 = 130; g_pt10 >= 95; g_pt10 -= 5)     // 13pt 起往下试（48 高装得下 12~13pt）
    {
        CreateValueFont(g_pt10);
        SelectObject(g_dcFrame, g_fVal);
        sumItems = 0;
        for (int i = 0; i < 3; i++)
        {
            int wv = TextW(g_dcFrame, TPL[i]) + 2;
            if (i == 1) wv += g_subW;                 // MEM 多一段“/4.2G free”
            g_valW[i] = wv;
            int w = g_lblW[i] + lblGap + wv;
            if (g_gauge[i]) w += 2 * capPad;
            g_boxW[i] = w;
            sumItems += w;
        }
        if (sumItems + 2 * PX(28) <= avail) break;    // 宁可字号小半档，也要留出 28px 的间隔
    }

    int gap = (avail - sumItems) / 2;                 // 剩余宽度均分给两个间隔
    if (gap < PX(20)) gap = PX(20);
    if (gap > PX(46)) gap = PX(46);

    int x = padX + (avail - (sumItems + 2 * gap)) / 2;
    if (x < padX) x = padX;
    for (int i = 0; i < 3; i++)
    {
        g_boxX[i] = x;
        x += g_boxW[i];
        if (i < 2) x += gap;
    }

    g_gearRect.left   = g_w - padX - gearW;
    g_gearRect.top    = (g_h - gearH) / 2;
    g_gearRect.right  = g_w - padX;
    g_gearRect.bottom = g_gearRect.top + gearH;

    UiLog("layout: dpi=%d font=%d.%dpt size=%dx%d box=%d,%d,%d gap=%d gear=%d..%d,%d..%d avail=%d\n",
          g_dpi, g_pt10 / 10, g_pt10 % 10, g_w, g_h,
          g_boxW[0], g_boxW[1], g_boxW[2],
          gap, g_gearRect.left, g_gearRect.right, g_gearRect.top, g_gearRect.bottom, avail);
}

// ---------------- 绘制 ----------------
static void DrawLabel(HDC dc, int x, const wchar_t* s)
{
    SelectObject(dc, g_fLbl);
    SetTextColor(dc, COL_MUTED);
    SetBkMode(dc, TRANSPARENT);
    RECT r = { x, 0, x + PX(60), g_h };
    DrawTextW(dc, s, -1, &r, DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX);
}

static void DrawRight(HDC dc, HFONT f, int right, const wchar_t* s, COLORREF c)
{
    if (f) SelectObject(dc, f);
    SetTextColor(dc, c);
    SetBkMode(dc, TRANSPARENT);
    RECT r = { right - PX(280), 0, right, g_h };
    DrawTextW(dc, s, -1, &r, DT_RIGHT | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX);
}

// 右端那颗长药丸：常态只有三条彩条；鼠标移进去，“优化”两字在 180ms 内淡入，彩条同步淡出。
// 点一下/双击 = 弹出只读归因卡片（看现在谁在吃，不做清理）；触发后描边亮 700ms 作为反馈。
static COLORREF MixCol(COLORREF from, COLORREF to, double a)
{
    if (a < 0) a = 0;
    if (a > 1) a = 1;
    int fr = GetRValue(from), fg = GetGValue(from), fb = GetBValue(from);
    int tr = GetRValue(to),   tg = GetGValue(to),   tb = GetBValue(to);
    return RGB((int)(fr + (tr - fr) * a), (int)(fg + (tg - fg) * a), (int)(fb + (tb - fb) * a));
}

// 药丸在“优化进行中”时用的一条扫光：一道淡青色光带从左扫到右，循环。
// 直接在帧缓冲上逐像素混，形状沿用胶囊（跑道形）的圆角判据。
static void BlendSweep(int x0, int y0, int w, int h, double phase)
{
    unsigned char* bits = (unsigned char*)g_bitsFrame;
    int r = (h - 1) / 2;
    double cy = y0 + (h - 1) / 2.0;
    double band = w * 0.38;                       // 光带半宽
    double center = x0 - w * 0.35 + phase * (w * 1.7);

    for (int y = y0; y < y0 + h; y++)
    {
        for (int x = x0; x < x0 + w; x++)
        {
            double px = x + 0.5, py = y + 0.5;
            double qx = (px < x0 + r) ? (double)(x0 + r) : ((px > x0 + w - 1 - r) ? (double)(x0 + w - 1 - r) : px);
            double dx = px - qx, dy = py - cy;
            if (dx * dx + dy * dy > (double)r * r) continue;

            double d = fabs(px - center);
            double a = 1.0 - d / band;
            if (a <= 0) continue;
            a *= a;                              // 边缘更软
            a *= 0.88;
            unsigned char* p = bits + ((size_t)y * g_w + x) * 4;
            p[0] = (unsigned char)(p[0] * (1 - a) + 246 * a);   // B
            p[1] = (unsigned char)(p[1] * (1 - a) + 240 * a);   // G
            p[2] = (unsigned char)(p[2] * (1 - a) + 198 * a);   // R
        }
    }
}

// 结束后的小对勾（用线画，不依赖字体里有没有 ✓），颜色随时间褪回药丸底色
static void DrawDoneTick(HDC dc, int x, int y, int w, int h, double fade)
{
    int cx = x + w / 2, cy = y + h / 2;
    int s = PX(7);
    COLORREF c = MixCol(COL_PILL_BG, RGB(126, 226, 168), fade);
    HPEN pen = CreatePen(PS_SOLID, PX(2), c);
    HGDIOBJ op = SelectObject(dc, pen);
    MoveToEx(dc, cx - s, cy, NULL);
    LineTo(dc, cx - s / 3, cy + s);
    LineTo(dc, cx + s, cy - s);
    SelectObject(dc, op);
    DeleteObject(pen);
}

static void DrawPillButton(HDC dc)
{
    int x = g_gearRect.left, y = g_gearRect.top;
    int w = g_gearRect.right - g_gearRect.left, h = g_gearRect.bottom - g_gearRect.top;
    DWORD now = GetTickCount();

    double glow = g_hoverA;
    if (g_flash && (now - g_flashStart) < 700) glow = 1.0;
    if (g_flash && (now - g_flashStart) >= 700) g_flash = false;
    if (g_runState)                      // 跑的时候描边自己脉动，一眼看出“在动”
        glow = 0.35 + 0.65 * (0.5 + 0.5 * sin(g_runPhase * 6.2831853));

    HBRUSH fb = CreateSolidBrush(MixCol(COL_PILL_BG, RGB(40, 44, 54), glow));
    HGDIOBJ ob = SelectObject(dc, fb);
    HGDIOBJ op = SelectObject(dc, GetStockObject(NULL_PEN));
    RoundRect(dc, x, y, x + w, y + h, h, h);
    SelectObject(dc, ob);
    DeleteObject(fb);

    if (g_runState)
    {
        BlendSweep(x + 1, y + 1, w - 2, h - 2, g_runPhase);   // 光带在药丸里来回推
    }
    else
    {
        // 三条彩条（悬停时淡出；对勾在的时候先让位，别叠在一起）
        double barA = g_doneStart ? 0.0 : (1.0 - g_hoverA);
        if (barA > 0.02)
        {
            int bw = PX(3), bh = PX(14), gapt = PX(4);
            int total = 3 * bw + 2 * gapt;
            int bx = x + (w - total) / 2;
            int by = y + (h - bh) / 2;
            COLORREF cs[3] = { COL_MEM, COL_FREQ, COL_TEMP };
            for (int i = 0; i < 3; i++)
            {
                int ci = (int)(MixCol(COL_PILL_BG, cs[i], barA) & 0xFFFFFF);
                HBRUSH b = CreateSolidBrush((COLORREF)ci);
                RECT r = { bx + i * (bw + gapt), by, bx + i * (bw + gapt) + bw, by + bh };
                FillRect(dc, &r, b);
                DeleteObject(b);
            }
        }

        // “优化”两字（悬停时淡入）
        if (g_hoverA > 0.02)
        {
            if (g_fBtn) SelectObject(dc, g_fBtn);
            SetTextColor(dc, MixCol(RGB(27, 30, 37), RGB(242, 246, 252), g_hoverA));
            SetBkMode(dc, TRANSPARENT);
            RECT r = { x, y, x + w, y + h };
            DrawTextW(dc, L"优化", -1, &r, DT_CENTER | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX);
        }
    }

    COLORREF bdHi = g_runState ? RGB(140, 226, 250) : COL_PILL_HI;
    HPEN pen = CreatePen(PS_SOLID, 1, MixCol(COL_PILL_BD, bdHi, glow));
    SelectObject(dc, pen);
    SelectObject(dc, GetStockObject(HOLLOW_BRUSH));
    RoundRect(dc, x, y, x + w, y + h, h, h);
    SelectObject(dc, op);
    DeleteObject(pen);

    // 结束后的小对勾，800ms 内褪掉
    if (g_doneStart && !g_runState)
    {
        double f = 1.0 - (double)(now - g_doneStart) / 800.0;
        if (f > 0) DrawDoneTick(dc, x, y, w, h, f);
        else g_doneStart = 0;
    }
}

// 胶囊填充：把 col 按 alpha 混到已经画好的背景上，边界 2×2 超采样去锯齿
static void BlendCapsule(COLORREF col, int alpha, int x0, int y0, int w, int h, double prog)
{
    if (prog < 0) prog = 0;
    if (prog > 1) prog = 1;
    if (prog <= 0) return;

    unsigned char* bits = (unsigned char*)g_bitsFrame;
    int r = (h - 1) / 2;
    int cxL = x0 + r, cxR = x0 + w - 1 - r;
    double cy = y0 + (h - 1) / 2.0;
    double fillX = x0 + prog * w;
    int cr = GetRValue(col), cg = GetGValue(col), cb = GetBValue(col);
    int soft = PX(12);

    for (int y = y0; y < y0 + h; y++)
    {
        for (int x = x0; x < x0 + w; x++)
        {
            int cov = 0;
            for (int sy = 0; sy < 2; sy++)
                for (int sx = 0; sx < 2; sx++)
                {
                    double px = x + (sx + 0.5) / 2.0, py = y + (sy + 0.5) / 2.0;
                    if (px > fillX) continue;
                    double qx = (px < cxL) ? (double)cxL : ((px > cxR) ? (double)cxR : px);
                    double dx = px - qx, dy = py - cy;
                    if (dx * dx + dy * dy <= (double)r * r) cov++;
                }
            if (!cov) continue;
            double a = (double)alpha * cov / 4.0 / 255.0;
            double edge = fillX - x;                 // 前沿做 12px 柔化，避免一刀切的硬边
            if (edge < (double)soft) a *= (edge < 0 ? 0 : edge / (double)soft);
            unsigned char* p = bits + ((size_t)y * g_w + x) * 4;
            p[0] = (unsigned char)(p[0] * (1 - a) + cb * a);
            p[1] = (unsigned char)(p[1] * (1 - a) + cg * a);
            p[2] = (unsigned char)(p[2] * (1 - a) + cr * a);
        }
    }
}

static void Premultiply(void)
{
    unsigned char* p = (unsigned char*)g_bitsFrame;
    for (int i = 0; i < g_w * g_h; i++)
    {
        int a = g_alpha[i];
        if (a == 0) { p[0] = p[1] = p[2] = p[3] = 0; }
        else
        {
            p[0] = (unsigned char)((p[0] * a + 127) / 255);
            p[1] = (unsigned char)((p[1] * a + 127) / 255);
            p[2] = (unsigned char)((p[2] * a + 127) / 255);
            p[3] = (unsigned char)a;
        }
        p += 4;
    }
}

static void DrawFrame(void)
{
    BitBlt(g_dcFrame, 0, 0, g_w, g_h, g_dcBg, 0, 0, SRCCOPY);

    int cy0 = (g_h - PX(BASE_CAP_H)) / 2;
    int capH = PX(BASE_CAP_H);
    int capPad = PX(BASE_CAP_PAD);

    // 1) 两个胶囊的底框 + 填充（填充更淡，别再压住文字）
    for (int i = 0; i < 2; i++)
    {
        COLORREF col = (i == 0) ? COL_CPU : COL_MEM;
        BlendCapsule(col, 62, g_boxX[i], cy0, g_boxW[i], capH, g_ratio[i]);

        HPEN pen = CreatePen(PS_SOLID, 1, RGB(64, 70, 84));
        HGDIOBJ op = SelectObject(g_dcFrame, pen);
        HGDIOBJ ob = SelectObject(g_dcFrame, GetStockObject(HOLLOW_BRUSH));
        RoundRect(g_dcFrame, g_boxX[i], cy0, g_boxX[i] + g_boxW[i], cy0 + capH,
                  capH - 1, capH - 1);
        SelectObject(g_dcFrame, op); SelectObject(g_dcFrame, ob);
        DeleteObject(pen);
    }

    // 2) 标签 / 数值（图标已去掉，文字直接贴胶囊内沿）
    for (int i = 0; i < 3; i++)
    {
        int x = g_boxX[i] + (g_gauge[i] ? capPad : 0);
        DrawLabel(g_dcFrame, x, g_lbl[i]);

        int right = g_boxX[i] + g_boxW[i] - (g_gauge[i] ? capPad : 0);
        if (i == 0)
        {
            DrawRight(g_dcFrame, g_fVal, right, g_sCpu, COL_CPU);
        }
        else if (i == 1)
        {
            // “74%” 大字给结论，“/4.2G free” 小字给余量
            DrawRight(g_dcFrame, g_fSub, right, g_sMemSub, COL_MEM_SUB);
            DrawRight(g_dcFrame, g_fVal, right - g_subW - PX(2), g_sMemPct, COL_MEM);
        }
        else
        {
            COLORREF c = g_tValid ? COL_TEMP : COL_MUTED;
            DrawRight(g_dcFrame, g_fVal, right, g_sTemp, c);
        }
    }

    // 3) 右端长药丸
    DrawPillButton(g_dcFrame);

    Premultiply();
}

static void PushLayer(void)
{
    if (BlitSkip()) return;       // 刘海与结果卡同一道闸：压力下保留上一帧，恢复后 1 Hz 补齐
    BlitResume();
    POINT pt = { g_posX, 0 };
    SIZE  sz = { g_w, g_h };
    POINT src = { 0, 0 };
    BLENDFUNCTION bf = { AC_SRC_OVER, 0, 255, AC_SRC_ALPHA };
    UpdateLayeredWindow(g_note, g_dcScreen, &pt, &sz, g_dcFrame, &src, 0, &bf, ULW_ALPHA);
}

static void Refresh(void)
{
    // 5.10.4：这里原来有三行 SampleCpu(); SampleMem(); ReadSens();
    // 每次重画都向内核要一次全系统统计 —— 压力下那一对要 14.7 秒（见 ui.log 的 slow timer1 分段）。
    // 现在改由 SampleThreadProc 每秒采一次、写同一批全局，重画只读现成的数。
    DWORD cpuAt = g_cpuInstAt;
    bool cpuFresh = cpuAt && (GetTickCount() - cpuAt <= 3000);
    if (cpuFresh) swprintf_s(g_sCpu, 16, L"%.0f%%", g_cpuEma);
    else           wcscpy_s(g_sCpu, 16, L"—");
    double freeG = g_memTotal - g_memUsed;
    if (freeG < 0) freeG = 0;
    double pct = (g_memTotal > 0) ? (g_memUsed / g_memTotal * 100.0) : 0.0;
    swprintf_s(g_sMemPct, 8, L"%.0f%%", pct);
    swprintf_s(g_sMemSub, 24, L"/%.1fG free", freeG);
    // 温度口径统一：有 HWiNFO 封装值就用它（0.5℃，和任务栏条/面板显示同一个数），
    // 没接才退回 Sens 的 MSR 值 —— 同一条机器两种形态不该给出两个温度。
    double tp = TempDisplay();
    if (tp > 0.0)  swprintf_s(g_sTemp, 16, L"%.0f\u00B0C", tp);
    else           wcscpy_s(g_sTemp, 16, g_sensStale ? L"断开" : L"—");

    double t0 = g_cpuEma / 100.0;
    double t1 = (g_memTotal > 0) ? (g_memUsed / g_memTotal) : 0.0;
    if (t0 < 0) t0 = 0;
    if (t0 > 1) t0 = 1;
    if (t1 < 0) t1 = 0;
    if (t1 > 1) t1 = 1;

    static bool first = true;
    if (first)                                   // 首次直接到位，别开场就动画
    {
        g_ratio[0] = t0; g_ratio[1] = t1; first = false;
    }
    else if (fabs(t0 - g_ratio[0]) > 0.002 || fabs(t1 - g_ratio[1]) > 0.002)
    {
        g_ratioFrom[0] = g_ratio[0]; g_ratioFrom[1] = g_ratio[1];
        g_ratioTo[0]   = t0;         g_ratioTo[1]   = t1;
        g_animStart = GetTickCount();
        g_animating = true;
        SetTimer(g_note, 2, 25, NULL);           // 只在动画期间开 25ms 定时器
    }

    if (CpuPressed()) { (void)BlitSkip(); return; }  // 压力拍不画、不推；下一拍按最新缓存补
    DrawFrame();
    PushLayer();
}

static void AnimStep(void)
{
    if (CpuPressed()) return;      // 不为旧帧动画占 CPU；压力落下后按同一时间轴补帧
    if (!g_animating) { KillTimer(g_note, 2); return; }

    DWORD el = GetTickCount() - g_animStart;
    double p = (el >= 320) ? 1.0 : (double)el / 320.0;
    double e = 1.0 - pow(1.0 - p, 3.0);           // easeOutCubic
    for (int i = 0; i < 2; i++)
        g_ratio[i] = g_ratioFrom[i] + (g_ratioTo[i] - g_ratioFrom[i]) * e;

    if (p >= 1.0) { g_animating = false; KillTimer(g_note, 2); }

    DrawFrame();
    PushLayer();
}

// 悬停淡入 / 触发亮边 / 运行中扫光 / 结束对勾的推进（20ms 一帧，只在需要时开着）
static void AnimHover(void)
{
    if (CpuPressed()) return;      // 扫光不是必须帧：压力下不画、不推，定时器保留到恢复
    bool dirty = false;
    DWORD now = GetTickCount();
    double target = ((g_hoverIn || g_forceHover) && !g_runState) ? 1.0 : 0.0;
    if (g_hoverA < target) { g_hoverA += 0.11; if (g_hoverA > target) g_hoverA = target; dirty = true; }
    else if (g_hoverA > target) { g_hoverA -= 0.11; if (g_hoverA < target) g_hoverA = target; dirty = true; }

    if (g_flash && now - g_flashStart >= 700) { g_flash = false; dirty = true; }

    if (g_runState)                       // 扫光当进度条：脚本还在跑就一直扫，跑了才收对勾
    {
        DWORD el = now - g_runStart;
        g_runPhase = (double)(el % 1200) / 1200.0;
        dirty = true;
        if (el >= 2400)
        {
            // 优化现在会先观察 30–180 秒，2.4 秒的扫光早就扫完了：
            // 只要脚本进程还活着就继续扫（上限 200 秒兜底，防止句柄异常时永远转）；
            // 脚本一退出，下一帧就收成对勾。
            if (g_proc && el < 200000)
            {
                // 继续扫，什么都不做
            }
            else
            {
                g_runState = 0;
                g_doneStart = now;
                if (!g_doneStart) g_doneStart = 1;
            }
        }
    }

    if (g_doneStart && now - g_doneStart >= 800) { g_doneStart = 0; dirty = true; }

    if (dirty) { DrawFrame(); PushLayer(); }
    if (g_hoverA == target && !g_flash && !g_runState && !g_doneStart) KillTimer(g_note, 3);
}

static void StartVisual(void) { SetTimer(g_note, 3, 20, NULL); }

// ---------------- 全屏检测（采样线程现采，界面只读发布值） ----------------
static volatile LONG g_fullscreenOn = 0;
static bool FullscreenProbe(void)
{
    HWND fg = GetForegroundWindow();
    if (!fg || fg == g_note || fg == g_msg) return false;

    wchar_t cls[64] = { 0 };
    GetClassNameW(fg, cls, 64);
    if (!wcscmp(cls, L"Progman") || !wcscmp(cls, L"WorkerW") || !wcscmp(cls, L"Shell_TrayWnd"))
        return false;                                   // 桌面的几个壳窗口不算

    // 独占全屏游戏 / 演示模式：系统自己就有明确状态
    QUERY_USER_NOTIFICATION_STATE q = QUNS_ACCEPTS_NOTIFICATIONS;
    if (SUCCEEDED(SHQueryUserNotificationState(&q)))
    {
        if (q == QUNS_RUNNING_D3D_FULL_SCREEN || q == QUNS_PRESENTATION_MODE) return true;
        // 锁屏 / 熄屏时 q == QUNS_NOT_PRESENT，此时前台是满屏的「Windows 默认锁屏界面」
        // （CoreWindow 无标题栏、还铺满屏，会被下面的几何判据误判成全屏）。
        // 这种状态下条子本来就没人看，但绝不能把它记账成“全屏隐藏”，否则解锁那一下要等下一拍才回来。
        if (q == QUNS_NOT_PRESENT) return false;
    }

    // 无边框全屏（浏览器 F11、播放器、视频）：铺满显示器 + 没有标题栏 + 不是“最大化”
    RECT wr; if (!GetWindowRect(fg, &wr)) return false;
    MONITORINFO mi; ZeroMemory(&mi, sizeof(mi)); mi.cbSize = sizeof(mi);
    if (!GetMonitorInfoW(MonitorFromWindow(fg, MONITOR_DEFAULTTONEAREST), &mi)) return false;
    RECT mr = mi.rcMonitor;
    const int tol = 2;
    if (wr.left > mr.left + tol || wr.top > mr.top + tol ||
        wr.right < mr.right - tol || wr.bottom < mr.bottom - tol) return false;

    if (IsZoomed(fg)) return false;                     // 普通最大化窗口不算全屏
    LONG style = GetWindowLongW(fg, GWL_STYLE);
    if (style & WS_CAPTION) return false;
    return true;
}
static bool IsFullscreenForeground(void)
{
    return InterlockedCompareExchange(&g_fullscreenOn, 0, 0) != 0;
}

static void TbShow(void);      // 定义在文件后半段，这里先声明（切换形态要用）
static void TbHide(void);

// 可见性唯一闸门：刘海条只有「形态=刘海 + 用户没手动藏 + 不在全屏」时才可见。
// 以前 ToggleVisible、全屏自动恢复、第二实例“闪一下” 三处各自 ShowWindow(g_note)，
// 谁都不看 g_showMode —— 任务栏形态下刘海条会被 auto show 反复拉出来（v5.7.8 修的就是这个）。
static void NoteApply(void)
{
    if (!g_note) return;
    // 心跳还承担结果卡/全屏检查，隐藏期间也必须保留；创建统一归此入口。
    SetTimer(g_note, 1, 1000, NULL);
    bool want = (g_showMode == 0) && g_visible && !g_autoHidden;
    bool shown = IsWindowVisible(g_note) ? true : false;
    // 互斥隐藏不能受 CPU 压力闸影响：模式切到任务栏/关闭/全屏时，先立即收起刘海。
    // 只把显示和置顶推迟到压力解除，避免两种形态同时留在屏幕上。
    if (!want)
    {
        if (shown)
        {
            ShowWindow(g_note, SW_HIDE);
            UiLog("note: hide mode=%d want=%d auto=%d\n", g_showMode, (int)g_visible, (int)g_autoHidden);
        }
        return;
    }
    if (CpuPressed()) return;  // 显示/置顶让到压力之后；隐藏已在上面立即完成
    if (want)
    {
        if (!shown)
        {
            ShowWindow(g_note, SW_SHOWNOACTIVATE);
            SetWindowPos(g_note, HWND_TOPMOST, g_posX, 0, g_w, g_h,
                         SWP_NOACTIVATE | SWP_SHOWWINDOW);
            UiLog("note: show\n");
        }
    }
}

static void ToggleVisible(void)
{
    if (g_visible && !g_autoHidden)
    {
        g_visible = false;
        if (g_showMode == 1) TbHide();          // 任务栏形态下，这个动作作用在任务栏那条上
    }
    else
    {
        g_visible = true;
        g_autoHidden = false;
        if (g_showMode == 1) TbShow();
    }
    NoteApply();
    if (g_showMode == 0 && g_visible) Refresh();
    UiLog("toggle visible -> %d (mode=%d)\n", (int)g_visible, g_showMode);
}

// ---------------- 托盘 ----------------
static HICON MakeTrayIcon(void)
{
    const int N = 16;
    HDC dc = CreateCompatibleDC(NULL);
    BITMAPINFO bi; ZeroMemory(&bi, sizeof(bi));
    bi.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
    bi.bmiHeader.biWidth = N;
    bi.bmiHeader.biHeight = -N;
    bi.bmiHeader.biPlanes = 1;
    bi.bmiHeader.biBitCount = 32;
    bi.bmiHeader.biCompression = BI_RGB;
    void* bits = NULL;
    HBITMAP bm = CreateDIBSection(dc, &bi, DIB_RGB_COLORS, &bits, NULL, 0);
    if (!bm) { DeleteDC(dc); return NULL; }
    SelectObject(dc, bm);

    HBRUSH bgb = CreateSolidBrush(COL_BG);
    RECT all = { 0, 0, N, N };
    FillRect(dc, &all, bgb);
    DeleteObject(bgb);

    // 16px 的图标放在深色任务栏上，原来的“深底+3 根发丝线”等于隐形。
    // 改成浅色芯片底 + 3 根 3px 粗彩条：深浅对比强，缩到 16px 也认得出来。
    HBRUSH plate = CreateSolidBrush(RGB(228, 236, 247));
    RECT rp = { 1, 1, N - 1, N - 1 };
    FillRect(dc, &rp, plate);
    DeleteObject(plate);

    HBRUSH b1 = CreateSolidBrush(COL_MEM);
    RECT r1 = { 3, 4, 6, N - 4 };
    FillRect(dc, &r1, b1); DeleteObject(b1);
    HBRUSH b2 = CreateSolidBrush(COL_FREQ);
    RECT r2 = { 7, 4, 10, N - 4 };
    FillRect(dc, &r2, b2); DeleteObject(b2);
    HBRUSH b3 = CreateSolidBrush(COL_TEMP);
    RECT r3 = { 11, 4, 14, N - 4 };
    FillRect(dc, &r3, b3); DeleteObject(b3);

    // alpha：圆角 4px 的方底，四边各留 0.5px 抗锯齿
    unsigned char* p = (unsigned char*)bits;
    for (int y = 0; y < N; y++)
    {
        for (int x = 0; x < N; x++)
        {
            int cov = 0;
            for (int sy = 0; sy < 3; sy++)
                for (int sx = 0; sx < 3; sx++)
                {
                    double px = x + (sx + 0.5) / 3.0, py = y + (sy + 0.5) / 3.0;
                    bool in = true;
                    double R = 4.0;
                    if (px < R && py < R) { if ((px - R) * (px - R) + (py - R) * (py - R) > R * R) in = false; }
                    if (px > N - R && py < R) { double dx = px - (N - R), dy = py - R; if (dx * dx + dy * dy > R * R) in = false; }
                    if (px < R && py > N - R) { double dx = px - R, dy = py - (N - R); if (dx * dx + dy * dy > R * R) in = false; }
                    if (px > N - R && py > N - R) { double dx = px - (N - R), dy = py - (N - R); if (dx * dx + dy * dy > R * R) in = false; }
                    if (in) cov++;
                }
            unsigned char* q = p + ((size_t)y * N + x) * 4;
            q[3] = (unsigned char)(cov * 255 / 9);
        }
    }

    HBITMAP mask = CreateBitmap(N, N, 1, 1, NULL);
    ICONINFO ii; ZeroMemory(&ii, sizeof(ii));
    ii.fIcon = TRUE;
    ii.hbmColor = bm;
    ii.hbmMask = mask;
    HICON ic = CreateIconIndirect(&ii);

    DeleteObject(mask);
    DeleteObject(bm);
    DeleteDC(dc);
    return ic;
}

static UINT g_taskbarMsg = 0;   // RegisterWindowMessage("TaskbarCreated")：资源管理器重启后要重挂图标

static void TrayAdd(void)
{
    // 先删掉“自己”的历史条目再注册。进程被强杀时来不及 NIM_DELETE，
    // 系统里会留一堆无主的幽灵图标：点开托盘弹层能看到好几个同名图标，一秒后才被清掉。
    if (g_nid.hWnd && g_nid.uID)
    {
        g_nid.uFlags = NIF_MESSAGE | NIF_ICON | NIF_TIP;
        Shell_NotifyIconW(NIM_DELETE, &g_nid);
    }

    ZeroMemory(&g_nid, sizeof(g_nid));
    g_nid.cbSize = sizeof(g_nid);
    g_nid.hWnd = g_msg;
    g_nid.uID = ID_TRAY;
    g_nid.uFlags = NIF_MESSAGE | NIF_ICON | NIF_TIP;
    g_nid.uCallbackMessage = WM_TRAY;
    g_nid.hIcon = g_icon;
    wcscpy_s(g_nid.szTip, L"NotchMon 顶部监控条");
    BOOL ok = Shell_NotifyIconW(NIM_ADD, &g_nid);
    UiLog("tray add=%d\n", (int)ok);
}

// 托盘图标注册是成功的（tray add=1、GetRect 也拿得到矩形），但任务栏那块被别的
// 监控小挂件（CPU/RAM 胶囊）盖住，肉眼经常认不出来。所以启动时弹一次气泡，把三个入口写清楚。
// 嫌烦的话删掉 WinMain 里那一行 TrayHintOnce() 即可。
// 托盘气泡只有一个入口：启动提示与 agent 模式并发提示共用，避免两处各拼一套 NIF_INFO。
static BOOL TrayHintText(const wchar_t* title, const wchar_t* msg)
{
    g_nid.uFlags |= NIF_INFO;
    g_nid.dwInfoFlags = NIIF_INFO | NIIF_NOSOUND;
    wcsncpy_s(g_nid.szInfoTitle, 64, title, _TRUNCATE);
    wcsncpy_s(g_nid.szInfo, 256, msg, _TRUNCATE);
    BOOL ok = Shell_NotifyIconW(NIM_MODIFY, &g_nid);
    UiLog("tray hint=%d\n", (int)ok);
    g_nid.uFlags = NIF_MESSAGE | NIF_ICON | NIF_TIP;
    return ok;
}

static void TrayHintOnce(void)
{
    NOTIFYICONIDENTIFIER ni;
    ZeroMemory(&ni, sizeof(ni));
    ni.cbSize = sizeof(ni);
    ni.hWnd = g_msg;
    ni.uID = ID_TRAY;
    RECT r;
    HRESULT hr = Shell_NotifyIconGetRect(&ni, &r);
    UiLog("tray rect hr=0x%08X %d,%d %dx%d\n", (unsigned)hr, (int)r.left, (int)r.top,
          (int)(r.right - r.left), (int)(r.bottom - r.top));

    TrayHintText(L"NotchMon 已启动",
                 L"条子右端那颗长药丸：点一下就看现在谁在吃（CPU/内存/IO/硬缺页，只读诊断，不做清理）。找不到就按 Win+Alt+O。");
}

// 卡片模块在前面定义、这里先声明：点优化要立刻把“进行中”卡片亮出来
static void CardShowRun(void);
static void CardWriteProg(const wchar_t* label, int sec, long long startUnix);
static void CardRunText(void);
static void CardPaint(void);
static void Pan2Open(void);   // 新版三页签面板：托盘、任务栏条、热键统一走这一个，别再分叉
static void RunHidden(const wchar_t* cmd);

// 任务二接入：拉起 Optimize.ps1 -Safe
// 改成 CreateProcess + 拿到进程句柄：药丸里的扫光以“脚本真的还在跑”为界，跑完立刻收束。
// CREATE_NO_WINDOW：不弹黑框（否则黑框会盖在脚本最后弹出的汇总框上面）
// 把卡住的计划任务实例收掉。任务实例要是死在半路，状态会一直是 Running，
// 之后每次 /run 都被系统忽略 —— 表现就是“点了没反应”，所以看门狗超时后先 /end 复位。
static int DoOptimizeFast(void);
static int DoDiagRun(void);                 // 只读卡顿归因（点药丸/托盘/热键/面板同一条路）
static void DiagCardShow(bool ok);

// 深度扫描（旧脚本那条路）：慢（可能几十秒到几分钟），但会真的评估、关闭闲进程。
// 顶部气泡动画由调用方点灯，这里只管拉脚本。
static void DoOptimizeDeep(void);
static bool StartScriptDirect(const wchar_t* kScript);
static void PanToast(const wchar_t* s);

// 看门狗用：把卡在 Running 的计划任务收拾掉，让下一次 /run 真的能启动
static void KillTaskInstance(void)
{
    wchar_t tcmd[160];
    wsprintfW(tcmd, L"schtasks.exe /end /tn NotchMonOptimize");
    STARTUPINFOW si; ZeroMemory(&si, sizeof(si));
    si.cb = sizeof(si);
    si.dwFlags = STARTF_USESHOWWINDOW;
    si.wShowWindow = SW_HIDE;
    PROCESS_INFORMATION pi; ZeroMemory(&pi, sizeof(pi));
    if (CreateProcessW(NULL, tcmd, NULL, NULL, FALSE, CREATE_NO_WINDOW,
                       NULL, g_root, &si, &pi))
    {
        CloseHandle(pi.hThread);
        WaitForSingleObject(pi.hProcess, 1500);   // 只等一下下：这条跑在界面线程上，5 秒会把面板冻住
        DWORD rc = 1;
        GetExitCodeProcess(pi.hProcess, &rc);
        CloseHandle(pi.hProcess);
        UiLog("card watchdog: schtasks /end rc=%lu\n", (unsigned long)rc);
    }
}

static int DoOptimize(void)
{
    if (ShuttingDown()) return 0;
    // 暂停时只有只读诊断：不出优化动画、不写进度/结果文件、不清理。
    if (!g_memoryActionsEnabled)
    {
        wcsncpy_s(g_optNote, 96, L"只读诊断：看谁在吃，不做任何清理", _TRUNCATE);
        g_optNoteAt = GetTickCount();
        return DoDiagRun();
    }
    // 分段计时（取证，常驻）：这个处理器是"点下去那一下"的全部代价所在。
    // 5.10.4 那次 8 核满载复现里，WM_HOTKEY 这一条消息在处理器里吃了 11.5 秒
    // （ui.log: slow msg 0x0312 11500 ms），外壳探针只报总时长，这里再往下切一层。
    DWORD _t0 = GetTickCount();
    DWORD _mA = _t0, _mB = _t0, _mC = _t0, _mD = _t0, _mE = _t0, _mF = _t0, _mG = _t0;

    // 反馈先于一切：先把动画与卡片点亮，再去动手
    g_runStart = GetTickCount();
    if (!g_runStart) g_runStart = 1;
    g_runState = 1;
    g_runPhase = 0;
    g_doneStart = 0;
    StartVisual();
    _mA = GetTickCount();

    if (InterlockedCompareExchange(&g_fastBusy, 1, 0) != 0)
    {
        UiLog("fast lane busy\n");
        {
            LONG at = InterlockedCompareExchange(&g_fastAt, 0, 0);
            int sec = at ? (int)((GetTickCount() - (DWORD)at) / 1000) : 0;
            wchar_t note[96];
            swprintf_s(note, 96, L"上一轮还在清（已 %d 秒），等它收尾", sec);
            wcsncpy_s(g_optNote, 96, note, _TRUNCATE); g_optNoteAt = GetTickCount();
            wchar_t toast[112];
            swprintf_s(toast, 112, L"上一轮还在清（%d 秒），等它跑完", sec);
            PanToast(toast);
            UiLog("fast lane busy: %d s\n", sec);
        }
        _mB = GetTickCount();
        CardShowRun();
        _mC = GetTickCount();
        if (_mC - _t0 >= 300)
            UiLog("slow optimize %lu ms（visual=%lu gate=%lu toast=%lu card=%lu busy）\n",
                  (unsigned long)(_mC - _t0), (unsigned long)(_mA - _t0), (unsigned long)(_mB - _mA),
                  (unsigned long)(_mB - _mA), (unsigned long)(_mC - _mB));
        return 0;
    }

    DWORD now0 = GetTickCount();
    if (g_lastOpt && now0 - g_lastOpt < 10000)   // 10 秒内重复双击：只放动画，不重复动手
    {
        InterlockedExchange(&g_fastBusy, 0);
        UiLog("optimize cool 10s\n");
        wcsncpy_s(g_optNote, 96, L"刚优化过，10 秒后再试", _TRUNCATE); g_optNoteAt = GetTickCount();
        PanToast(L"刚优化过，10 秒后再试");
        return 0;
    }
    g_lastOpt = now0 ? now0 : 1;
    g_optNote[0] = 0; g_optNoteAt = 0;
    PanToast(L"已开始一键优化，几秒出结果");
    _mB = GetTickCount();

    CardShowRun();                               // 卡片立刻亮，倒计时从这一刻算
    _mC = GetTickCount();
    // 立刻把“预计 80–170 秒”改成本轮真实的几秒：不然卡片会先报一个两分钟的假倒计时。
    // 5.10.3：只摆内存 + 交给落盘线程写 —— 这一步原来在界面线程上直接写盘，是"点了就未响应"
    // 的第一趟磁盘操作。
    long long t = (long long)time(NULL);
    ProgSet(L"清待机", 5, t);
    IoSeedProg(L"清待机", 5, t);
    _mD = GetTickCount();
    CardRunText();
    _mE = GetTickCount();
    CardPaint();
    _mF = GetTickCount();

    int accepted = DoOptimizeFast();                            // 快车道：在这只进程里直接清，秒级出结果
    _mG = GetTickCount();
    if (_mG - _t0 >= 300)
        UiLog("slow optimize %lu ms（visual=%lu toast=%lu card=%lu prog=%lu text=%lu paint=%lu fast=%lu）\n",
              (unsigned long)(_mG - _t0), (unsigned long)(_mA - _t0), (unsigned long)(_mB - _mA),
              (unsigned long)(_mC - _mB), (unsigned long)(_mD - _mC), (unsigned long)(_mE - _mD),
              (unsigned long)(_mF - _mE), (unsigned long)(_mG - _mF));
    return accepted;
}

static bool FileStampOf(const wchar_t* p, FILETIME* out)
{
    WIN32_FILE_ATTRIBUTE_DATA d; ZeroMemory(&d, sizeof(d));
    if (!GetFileAttributesExW(p, GetFileExInfoStandard, &d)) return false;
    *out = d.ftLastWriteTime;
    return true;
}

// 结果文件被重写 = 脚本这一轮收尾了。脚本只在最后写 optimize_result.txt（汇总之后），
// 中途只写进度文件，所以这个信号不会提前触发。
static bool OptResultFresh(void)
{
    OptFileStamps fs; OptFilesGet(&fs);
    if (!fs.res) return false;
    if (!g_optHasStamp) return true;                     // 起跑前没有 → 现在有，就是这一轮写的
    return CompareFileTime(&fs.resAt, &g_optResStamp) > 0;
}

// state 文件被重写 = 脚本真的进门了（脚本第一件事就是写它）。这是"投递成功"之外的独立证据：
// 任务里卡着旧实例时 schtasks /run 照样回 0，只有这个信号能区分"跑起来了"和"根本没跑"。
static bool OptStateFresh(void)
{
    OptFileStamps fs; OptFilesGet(&fs);
    if (!fs.state) return false;
    if (!g_optHasState) return true;
    return CompareFileTime(&fs.stateAt, &g_optStateStamp) > 0;
}

// ---------------- 运行时安全闸：代码行里不许出现停/重启系统服务的语句 ----------------
// 事实（2026-12-13 10:53）：那一轮深度扫描里的 `Stop-Service Audiosrv -Force` 没有超时，
// 音频设备被独占流占着，服务停在 STOP_PENDING 不出来，整机"一个或多个音频服务未运行"。
// `-SelfCheck` 是作者手工跑的一次性证明；而脚本可能被任何人（包括别的 AI）改过。
// 所以每次动手前都自己扫一遍：只扫"会被执行的代码"（剥掉注释与字符串），命中就拒绝运行。
// 代价是读两个不到 60 KB 的文本文件；收益是把"约定"变成"不变量"——宁可不优化，也不拿整机声音去换。
static void StripPowCode(const char* in, char* out, int cap)
{
    bool sq = false, dq = false;                 // 单引号 / 双引号状态：字符串里的字不算代码
    int o = 0;
    for (int i = 0; in[i] && o < cap - 1; ++i)
    {
        char c = in[i];
        if (!sq && !dq && c == '#') break;        // 行尾注释
        if (!sq && c == '"') { dq = !dq; continue; }
        if (!dq && c == '\'') { sq = !sq; continue; }
        if (sq || dq) { out[o++] = ' '; continue; }
        out[o++] = (char)((c >= 'A' && c <= 'Z') ? (c - 'A' + 'a') : c);
    }
    out[o] = 0;
}

// 返回 true = 命中禁用语句（必须拒绝运行）；why 写"文件名:行号:原文"，便于在 ui.log 里对账
static bool ScriptHasBan(const wchar_t* path, char* why, int cap)
{
    static const char* kBanned[] = {
        "stop-service", "restart-service", "set-service", "sc stop", "sc.exe stop", "net stop"
    };
    why[0] = 0;
    HANDLE h = CreateFileW(path, GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE, NULL,
                           OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, NULL);
    if (h == INVALID_HANDLE_VALUE)
    {
        // 文件不在：不算违规（存在的检查在调用方做）；存在但读不到：按"不安全"处理，不猜
        if (GetLastError() == ERROR_FILE_NOT_FOUND || GetLastError() == ERROR_PATH_NOT_FOUND)
            return false;
        snprintf(why, (size_t)cap, "unreadable script");
        return true;
    }
    const int kCap = 262144;
    char* buf = (char*)malloc(kCap);
    char* code = (char*)malloc(kCap);
    DWORD got = 0;
    bool gotOK = buf && code && ReadFile(h, buf, kCap - 1, &got, NULL);
    CloseHandle(h);
    if (!gotOK) { free(buf); free(code); snprintf(why, (size_t)cap, "read failed"); return true; }
    buf[got] = 0;

    bool banned = false;
    int line = 0;
    const char* p = buf;
    while (p && *p && !banned)
    {
        const char* e = strchr(p, '\n');
        int len = e ? (int)(e - p) : (int)strlen(p);
        ++line;
        // 先看这一行的代码部分（注释与字符串被剥成空格），再逐词匹配
        if (len < kCap - 1)
        {
            char lineBuf[2048];
            int n = len < 2047 ? len : 2047;
            memcpy(lineBuf, p, (size_t)n);
            lineBuf[n] = 0;
            const char* s = lineBuf;
            while (*s == ' ' || *s == '\t') ++s;
            if (*s != '#')                       // 整行注释直接跳过
            {
                StripPowCode(lineBuf, code, kCap);
                for (size_t k = 0; k < sizeof(kBanned) / sizeof(kBanned[0]); ++k)
                {
                    if (strstr(code, kBanned[k]))
                    {
                        snprintf(why, (size_t)cap, "line %d: %s", line, kBanned[k]);
                        banned = true;
                        break;
                    }
                }
            }
        }
        p = e ? (e + 1) : NULL;
    }
    free(buf);
    free(code);
    return banned;
}

// 深度扫描与直跑共用的闸门：两个脚本都过一遍，任一命中就整轮拒绝
static bool ScriptGateOK(void)
{
    char why[128];
    const wchar_t* files[2] = { P_OPT_PS1, P_IDLE_PS1 };
    for (int i = 0; i < 2; ++i)
    {
        if (ScriptHasBan(files[i], why, 128))
        {
            UiLog("optimize refused: banned statement (%s, script #%d)\n", why, i);
            return false;
        }
    }
    return true;
}

static void DeepFinishIo(int status, const wchar_t* msg)
{
    g_deepStatus = status;
    wcsncpy_s(g_deepMsg, 160, msg ? msg : L"", _TRUNCATE);
    if (g_note) PostMessageW(g_note, WM_NM_DEEPDONE, 0, 0);
    else
    {
        // --panel 调试口没有主消息窗：只交接状态，不在后台碰 GDI。
        g_optViaTask = g_deepViaTask;
        if (g_deepViaTask) g_optTaskAt = g_deepTaskAt;
        if (g_deepProc) { g_proc = g_deepProc; g_deepProc = NULL; }
        InterlockedExchange(&g_deepPending, 0);
    }
}

static bool DeepQueue(int direct)
{
    if (ShuttingDown()) return false;
    if (!g_evIo || !g_thIo) return false;
    InterlockedExchange(&g_ioDeepDirect, direct ? 1 : 0);
    InterlockedExchange(&g_ioNeedDeep, 1);
    SetEvent(g_evIo);
    return true;
}

// IoThread 独占：所有脚本读取、进程创建与等待都只允许落在这条后台路径。
static void DeepStartIo(void)
{
    if (!g_memoryActionsEnabled)
    {
        DeepFinishIo(0, L"内存回收和进程处理目前已暂停");
        UiLog("deep start blocked: memory actions disabled\n");
        return;
    }
    const wchar_t* kScript = P_OPT_PS1;
    bool directOnly = InterlockedExchange(&g_ioDeepDirect, 0) != 0;
    g_deepViaTask = false;

    if (GetFileAttributesW(kScript) == INVALID_FILE_ATTRIBUTES)
    {
        UiLog("optimize missing script\n");
        DeepFinishIo(0, L"找不到 Optimize.ps1，优化脚本还没放到这个目录");
        return;
    }

    if (!ScriptGateOK())
    {
        DeepFinishIo(0, L"脚本里出现停/重启系统服务的语句，已拒绝运行");
        return;
    }
    if (directOnly) { StartScriptDirect(kScript); return; }

    // 1) 优先走最高权限计划任务：任务以 Highest 运行，脚本里的管理员动作（关别的用户的闲进程、
    //    清系统待机列表）才有权限，全程不弹 UAC。任务没装时 schtasks 返回非 0，落到下面的直跑路径。
    //    注意：脚本里**没有任何停/重启系统服务的语句**，这是硬边界（5.9.3 事故后立的），
    //    每次动手前 ScriptGateOK() 还会再自己扫一遍。
    {
        // 先把这个任务的旧实例收掉。任务卡在 Running 时 schtasks /run 一样回 0，
        // 结果是"投递成功、其实什么都没跑"，界面只能干等 15 分钟（5.9.6 之前就是这样丢账的）。
        KillTaskInstance();
        g_optHasState = FileStampOf(P_STATE, &g_optStateStamp);
        if (!g_optHasState) ZeroMemory(&g_optStateStamp, sizeof(g_optStateStamp));
        g_optStarted = false;

        wchar_t tcmd[160];
        wsprintfW(tcmd, L"schtasks.exe /run /tn NotchMonOptimize");
        STARTUPINFOW si; ZeroMemory(&si, sizeof(si));
        si.cb = sizeof(si);
        si.dwFlags = STARTF_USESHOWWINDOW;
        si.wShowWindow = SW_HIDE;
        PROCESS_INFORMATION pi; ZeroMemory(&pi, sizeof(pi));
        if (CreateProcessW(NULL, tcmd, NULL, NULL, FALSE, CREATE_NO_WINDOW,
                           NULL, g_root, &si, &pi))
        {
            CloseHandle(pi.hThread);
            WaitForSingleObject(pi.hProcess, 1500);   // 同上：界面线程不等 5 秒
            DWORD rc = 1;
            GetExitCodeProcess(pi.hProcess, &rc);
            CloseHandle(pi.hProcess);
            if (rc == 0)
            {
                UiLog("optimize via task\n");
                // 任务拉起的是另一个 powershell 进程，这里拿不到句柄：
                // 基线照样先记下来，收尾靠心跳里盯 optimize_result.txt。
                g_optBaseMB = AvailPhysMB();
                OptBaseSnap();
                ExpActBegin("clean", "optimize", g_optBaseMB, g_optBaseSb, g_optBaseFz, ScenTag());
                RespWireBegin("optimize", ScenTag());   // 响应通道锚点 + DWM 时钟快照（动作开始同点）
                g_optHasStamp = FileStampOf(P_RESULT, &g_optResStamp);
                if (!g_optHasStamp) ZeroMemory(&g_optResStamp, sizeof(g_optResStamp));
                g_deepViaTask = true;
                g_deepTaskAt = GetTickCount();
                if (!g_deepTaskAt) g_deepTaskAt = 1;
                DeepFinishIo(1, L"深度扫描已投递计划任务");
                return;
            }
            UiLog("optimize task missing rc=%lu, fallback\n", (unsigned long)rc);
        }
        else UiLog("optimize schtasks spawn failed\n");
    }

    // 2) 没装任务：直跑脚本，但一定带 -NoElevate —— 需要管理员的那一步只记日志、不弹 UAC
    if (!StartScriptDirect(kScript)) return;
}

// 直跑脚本（不带提权）并挂上记账基线。任务路径失效时也走这里，所以抽成函数，
// 保证「进程路径」和「任务路径退回进程路径」用的是同一份基线口径。
static bool StartScriptDirect(const wchar_t* kScript)
{
    if (!g_memoryActionsEnabled)
    {
        DeepFinishIo(0, L"内存回收和进程处理目前已暂停");
        UiLog("direct script blocked: memory actions disabled\n");
        return false;
    }
    // 任务路径失效时的回退也会走到这里，所以闸门在这里再守一道（同样的判据，不多一套）
    if (!ScriptGateOK())
    {
        DeepFinishIo(0, L"脚本里出现停/重启系统服务的语句，已拒绝运行");
        return false;
    }
    wchar_t cmd[600];
    wsprintfW(cmd, L"powershell.exe -NoProfile -ExecutionPolicy Bypass -File \"%s\" -Safe -Idle -NoElevate", kScript);

    STARTUPINFOW si; ZeroMemory(&si, sizeof(si));
    si.cb = sizeof(si);
    si.dwFlags = STARTF_USESHOWWINDOW;
    si.wShowWindow = SW_HIDE;
    PROCESS_INFORMATION pi; ZeroMemory(&pi, sizeof(pi));

    BOOL ok = CreateProcessW(NULL, cmd, NULL, NULL, FALSE, CREATE_NO_WINDOW,
                             NULL, g_root, &si, &pi);
    if (!ok)
    {
        DWORD err = GetLastError();
        wchar_t msg[160];
        swprintf_s(msg, 160, L"启动优化脚本失败（CreateProcess 错误 %lu）", err);
        DeepFinishIo(0, msg);
        UiLog("optimize exec failed err=%lu\n", err);
        return false;
    }

    CloseHandle(pi.hThread);
    g_deepProc = pi.hProcess;
    g_optBaseMB = AvailPhysMB();               // 记账基线：收尾时用「前后可用内存差」算真回收
    OptBaseSnap();                             // 再记一份（待机+零页），见 OptBaseSnap 的实现
    ExpActBegin("clean", "optimize", g_optBaseMB, g_optBaseSb, g_optBaseFz, ScenTag());   // 动作账：先落一行，后段等窗口跑满再回填
    RespWireBegin("optimize", ScenTag());   // 响应通道锚点 + DWM 时钟快照（动作开始同点）
    UiLog("optimize start pid=%lu\n", pi.dwProcessId);
    DeepFinishIo(2, L"深度扫描已改走脚本直跑");
    return true;
}

// 界面只接受请求并立刻反馈；真正的文件与进程工作全部在 DeepStartIo。
static void DoOptimizeDeep(void)
{
    if (!g_memoryActionsEnabled)
    {
        UiLog("deep refused: memory actions paused pending response evidence\n");
        wcsncpy_s(g_optNote, 96, L"深度扫描暂时暂停：此前出现负优化，正在验证安全与实际收益", _TRUNCATE);
        g_optNoteAt = GetTickCount();
        PanToast(g_optNote);
        return;
    }
    if (CpuPressed())
    {
        UiLog("deep refused: pressure ema=%.0f inst=%.1f\n", g_cpuEma,
              (double)InterlockedCompareExchange(&g_cpuInst, 0, 0) / 10.0);
        wcsncpy_s(g_optNote, 96, L"机器正忙（CPU≥85%），等压力落下再深度扫描", _TRUNCATE);
        g_optNoteAt = GetTickCount();
        PanToast(g_optNote);
        return;
    }
    if (InterlockedCompareExchange(&g_deepPending, 0, 0) || g_proc || g_optViaTask)
    {
        UiLog("deep refused: already running\n");
        wcsncpy_s(g_optNote, 96, L"上一轮深度扫描还在跑，等它结束", _TRUNCATE);
        g_optNoteAt = GetTickCount();
        PanToast(g_optNote);
        CardShowRun();
        return;
    }
    DWORD now = GetTickCount();
    if (g_lastDeep && now - g_lastDeep < 60000)
    {
        UiLog("deep refused: cooldown 60 s\n");
        wcsncpy_s(g_optNote, 96, L"刚跑过一轮，60 秒后再深度扫描", _TRUNCATE);
        g_optNoteAt = GetTickCount();
        PanToast(g_optNote);
        return;
    }
    if (!g_evIo || !g_thIo)
    {
        UiLog("deep refused: io thread unavailable\n");
        wcsncpy_s(g_optNote, 96, L"后台落盘线程不可用，已拒绝启动", _TRUNCATE);
        g_optNoteAt = GetTickCount();
        PanToast(g_optNote);
        return;
    }

    g_lastDeep = now ? now : 1;
    InterlockedExchange(&g_deepPending, 1);
    g_runStart = now ? now : 1;
    g_runState = 1; g_runPhase = 0; g_doneStart = 0;
    StartVisual();
    CardShowRun();
    PanToast(L"深度扫描已排队（先查脚本安全闸，会关闲进程）");
    UiLog("deep queued\n");
    if (!DeepQueue(0))
    {
        InterlockedExchange(&g_deepPending, 0);
        UiLog("deep queue failed: event or thread missing\n");
        wcsncpy_s(g_optNote, 96, L"后台任务投递失败，未启动", _TRUNCATE);
        g_optNoteAt = GetTickCount();
        PanToast(g_optNote);
    }
}

static void PolOpen(void);

static void ShowTrayMenu(void)
{
    HMENU mu = CreatePopupMenu();
    AppendMenuW(mu, MF_STRING, ID_M_SHOW, (g_visible && !g_autoHidden) ? L"隐藏" : L"显示");
    AppendMenuW(mu, MF_STRING, ID_M_OPT,  L"优化");
    AppendMenuW(mu, MF_STRING, ID_M_DEEP, L"深度扫描…（慢，会关闲进程）");
    AppendMenuW(mu, MF_STRING, ID_M_POL,  L"放行名单…");
    AppendMenuW(mu, MF_STRING, ID_M_PANEL, L"管理页…");
    AppendMenuW(mu, MF_STRING, ID_M_STATUS, L"状态一览…");
    {
        // 显示位置：刘海条 / 任务栏 / 都不显示（同一时刻只留一个，避免两张皮）
        HMENU sm = CreatePopupMenu();
        AppendMenuW(sm, MF_STRING | (g_showMode == 1 ? MF_CHECKED : 0), ID_M_TB_TASKBAR, L"任务栏（两段数字）");
        AppendMenuW(sm, MF_STRING | (g_showMode == 0 ? MF_CHECKED : 0), ID_M_TB_NOTCH,   L"顶部刘海条");
        AppendMenuW(sm, MF_STRING | (g_showMode == 2 ? MF_CHECKED : 0), ID_M_TB_OFF,     L"都不显示");
        AppendMenuW(mu, MF_POPUP, (UINT_PTR)sm, L"显示位置");
    }
    AppendMenuW(mu, MF_SEPARATOR, 0, NULL);
    AppendMenuW(mu, MF_STRING, ID_M_SENSON,  L"启动传感器");
    AppendMenuW(mu, MF_STRING, ID_M_SENSOFF, L"停止传感器");
    AppendMenuW(mu, MF_STRING, ID_M_LOG,  L"打开日志目录");
    AppendMenuW(mu, MF_SEPARATOR, 0, NULL);
    AppendMenuW(mu, MF_STRING, ID_M_QUIT, L"退出");
    SetMenuDefaultItem(mu, ID_M_OPT, FALSE);

    POINT p; GetCursorPos(&p);
    SetForegroundWindow(g_msg);                     // 让菜单能正常消失
    int cmd = (int)TrackPopupMenu(mu, TPM_RETURNCMD | TPM_RIGHTBUTTON, p.x, p.y, 0, g_msg, NULL);
    PostMessageW(g_msg, WM_NULL, 0, 0);
    DestroyMenu(mu);
    UiLog("menu cmd=%d\n", cmd);

    switch (cmd)
    {
    case ID_M_SHOW: ToggleVisible(); break;
    case ID_M_OPT:  DoOptimize();    break;
    case ID_M_DEEP:
        DoOptimizeDeep();
        break;
    case ID_M_POL:  PolOpen();       break;
    case ID_M_PANEL:  Pan2Open();    break;
    case ID_M_TB_TASKBAR: SetShowMode(1, true); break;
    case ID_M_TB_NOTCH:   SetShowMode(0, true); break;
    case ID_M_TB_OFF:     SetShowMode(2, true); break;
    case ID_M_STATUS: Pan2Open();    break;   // 旧「状态一览」文本框退役，统一进新面板的现状页
    case ID_M_SENSON:  RunHidden(L"schtasks.exe /run /tn NotchMonSens");   break;
    case ID_M_SENSOFF: RunHidden(L"schtasks.exe /end /tn NotchMonSens");   break;
    case ID_M_LOG:     ShellExecuteW(NULL, L"open", P_OPT_LOG, NULL, g_root, SW_SHOWNORMAL); break;
    case ID_M_QUIT:
        UiLog("quit by menu\n");
        UnregisterHotKey(g_msg, ID_HOTKEY);
        UnregisterHotKey(g_msg, ID_HOTKEY_OPT);
        Shell_NotifyIconW(NIM_DELETE, &g_nid);
        DestroyWindow(g_note);
        PostQuitMessage(0);
        break;
    }
}

// 右端药丸不再弹菜单：双击直接跑优化，所以这里不需要 ShowGearMenu。
// 显示/隐藏、退出 仍在托盘菜单（左右键同一个）与 Win+Alt+K 上。

// 按 DPI 重建一切：尺寸、位图、alpha 掩码、背景、字体、排版、窗口位置。
// 启动时和收到 WM_DPICHANGED 时都走这里（启动时窗口还没建，prc 传 NULL）。
static void ApplyDpi(int ndpi, const RECT* prc)
{
    if (ndpi < 96) ndpi = 96;
    g_dpi = ndpi;
    g_w = PX(BASE_W); g_h = PX(BASE_H);
    if (g_w > MAX_W) g_w = MAX_W;
    if (g_h > MAX_H) g_h = MAX_H;

    if (g_bmBg) { DeleteObject(g_bmBg); g_bmBg = NULL; }
    if (g_bmFrame) { DeleteObject(g_bmFrame); g_bmFrame = NULL; }
    {
        BITMAPINFO bi; ZeroMemory(&bi, sizeof(bi));
        bi.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
        bi.bmiHeader.biWidth = g_w;
        bi.bmiHeader.biHeight = -g_h;
        bi.bmiHeader.biPlanes = 1;
        bi.bmiHeader.biBitCount = 32;
        bi.bmiHeader.biCompression = BI_RGB;
        g_bmBg = CreateDIBSection(g_dcBg, &bi, DIB_RGB_COLORS, &g_bitsBg, NULL, 0);
        g_bmFrame = CreateDIBSection(g_dcFrame, &bi, DIB_RGB_COLORS, &g_bitsFrame, NULL, 0);
        if (g_bmBg) SelectObject(g_dcBg, g_bmBg);
        if (g_bmFrame) SelectObject(g_dcFrame, g_bmFrame);
    }

    BuildAlpha();
    BuildBackground();
    Layout();

    int monW = prc ? (prc->right - prc->left) : GetSystemMetrics(SM_CXSCREEN);
    int monX = prc ? prc->left : 0;
    g_posX = monX + (monW - g_w) / 2;

    if (g_note)
    {
        SetWindowPos(g_note, HWND_TOPMOST, g_posX, 0, g_w, g_h, SWP_NOACTIVATE);
        Refresh();
    }
    UiLog("apply dpi: dpi=%d size=%dx%d posX=%d\n", g_dpi, g_w, g_h, g_posX);
}

// ================= 常驻空闲采样（10 秒一档，最近 12 档 ≈ 2 分钟） =================
// 有历史时，点「优化」不必再盲等 90 秒，只补几秒确认；没有历史（刚开机 / 采样没跑）
// 就退回老路径 90 秒。采样只在这里做，PowerShell 侧只读结果，不再自己轮询。
#define IDLE_HIST_TXT P_IDLE_HIST
#define IDLE_KEEP 12
#define IDLE_MIN_WS_MB 12

typedef BOOL (WINAPI* fnK32EnumP)(DWORD*, DWORD, DWORD*);
typedef BOOL (WINAPI* fnK32MemI)(HANDLE, void*, DWORD);

typedef struct
{
    DWORD cb; DWORD PageFaultCount;
    SIZE_T PeakWorkingSetSize, WorkingSetSize;
    SIZE_T QuotaPeakPagedPoolUsage, QuotaPagedPoolUsage;
    SIZE_T QuotaPeakNonPagedPoolUsage, QuotaNonPagedPoolUsage;
    SIZE_T PagefileUsage, PeakPagefileUsage;
} PMC_M;

struct IdleEnt
{
    DWORD pid;
    wchar_t name[64];
    int wsMB, ageSec;
    int ticksSeen;                 // 见过几档（封顶 12 → 覆盖 ≈ ticksSeen × 10 秒）
    unsigned short actMask;        // 最近 12 档里哪几档动过
    int wins, minim;
    bool seen;
    unsigned long long cpuPrev, ioPrev, cpuSum, ioSum;
    unsigned long long lastCpu;    // 最近一档的 CPU 增量（100ns），并发提示用；不参与落盘格式
};

// 发布面（UI 线程只读这份）与工作面（采样线程只写这份）。
// 采样在工作线程里跑完了才 memcpy 发布一次：UI 线程永远不会看到"扫到一半"的表，
// 也不会被 NtQuerySystemInformation 在内存吃紧时的 1–2 秒卡住消息循环。
static IdleEnt g_idle[600];
static int g_idleN = 0, g_idleTicks = 0;
static bool g_idleResync = false;      // 从上一份历史继承后，第一档只对齐 CPU/IO 基线，不累计 delta
static IdleEnt g_work[600];
static int g_workN = 0, g_workTicks = 0;
static bool g_workResync = false;
static SRWLOCK g_idleLock = SRWLOCK_INIT;
static HANDLE g_thIdle = NULL, g_evIdle = NULL;
static volatile LONG g_thQuit = 0;
static volatile LONG g_idleStage = 0; // 0 等待，1 内核，2 进程表，3 窗口，4 历史落盘，5 样本冲刷

// 工作面整表发布成发布面（只有采样线程调用；持锁时间只是一次 memcpy）
static void IdlePublish(void)
{
    AcquireSRWLockExclusive(&g_idleLock);
    int n = (g_workN < 600) ? g_workN : 600;
    if (n > 0) memcpy(g_idle, g_work, sizeof(IdleEnt) * (size_t)n);
    g_idleN = n;
    g_idleTicks = g_workTicks;
    g_idleResync = g_workResync;
    ReleaseSRWLockExclusive(&g_idleLock);
}

// 读一份发布面快照（600 条 ≈ 57 KB，memcpy 是微秒级）。读者拿本地副本去做重活，
// 不持锁遍历、更不持锁调系统 API：采样线程因此永远不会被界面或清理流程卡住。
static int IdleSnap(IdleEnt* dst, int cap)
{
    AcquireSRWLockShared(&g_idleLock);
    int n = (g_idleN < cap) ? g_idleN : cap;
    if (n > 0) memcpy(dst, g_idle, sizeof(IdleEnt) * (size_t)n);
    ReleaseSRWLockShared(&g_idleLock);
    return n;
}

static int IdleIdx(const IdleEnt* arr, int n, DWORD pid)
{
    for (int i = 0; i < n; i++) if (arr[i].pid == pid) return i;
    return -1;
}

static BOOL CALLBACK IdleWinProc(HWND h, LPARAM)
{
    if (!IsWindowVisible(h)) return TRUE;
    DWORD pid = 0;
    GetWindowThreadProcessId(h, &pid);
    int i = pid ? IdleIdx(g_work, g_workN, pid) : -1;
    if (i >= 0) { if (IsIconic(h)) g_work[i].minim++; else g_work[i].wins++; }
    return TRUE;
}

static void IdleFeed(DWORD pid, const wchar_t* leaf, int wsMB,
                     unsigned long long cpuNow, unsigned long long ioNow, int ageSec)
{
    int idx = IdleIdx(g_work, g_workN, pid);
    if (idx < 0)
    {
        if (g_workN >= 600) return;
        idx = g_workN++;
        ZeroMemory(&g_work[idx], sizeof(g_work[idx]));
        g_work[idx].pid = pid;
        g_work[idx].cpuPrev = cpuNow; g_work[idx].ioPrev = ioNow;
    }
    else
    {
        if (g_workResync && !g_work[idx].seen)
        {
            g_work[idx].cpuPrev = cpuNow; g_work[idx].ioPrev = ioNow;   // 只对齐基线，别把重启前那段算成“这一档动过”
            g_work[idx].lastCpu = 0;
        }
        else
        {
            unsigned long long dCpu = cpuNow > g_work[idx].cpuPrev ? cpuNow - g_work[idx].cpuPrev : 0;
            unsigned long long dIo  = ioNow  > g_work[idx].ioPrev  ? ioNow  - g_work[idx].ioPrev  : 0;
            int moved = (dCpu > 200000ULL || dIo > 204800ULL) ? 1 : 0;   // 0.02 秒 CPU 或 200 KB IO 算“动过”
            g_work[idx].actMask = (unsigned short)(((g_work[idx].actMask << 1) | moved) & 0x0FFF);
            g_work[idx].cpuSum += dCpu; g_work[idx].ioSum += dIo;
            g_work[idx].lastCpu = dCpu;
            g_work[idx].cpuPrev = cpuNow; g_work[idx].ioPrev = ioNow;
            if (g_work[idx].ticksSeen < IDLE_KEEP) g_work[idx].ticksSeen++;
        }
    }
    wcsncpy_s(g_work[idx].name, 64, leaf, 63);
    g_work[idx].wsMB = wsMB; g_work[idx].ageSec = ageSec;
    g_work[idx].wins = 0; g_work[idx].minim = 0;
    g_work[idx].seen = true;
}

// 启动时把上一份 idle_hist.txt 继承下来：不然每次重启进程，历史从 0 档开始，
// 头一分钟里“优化”只能退回 90 秒现场观察（这就是“既然一直采样，为什么启动后还要等 3 分钟”）
static void IdleLoadHist(void)
{
    HANDLE f = CreateFileW(IDLE_HIST_TXT, GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE, NULL,
                           OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, NULL);
    if (f == INVALID_HANDLE_VALUE) return;
    WIN32_FILE_ATTRIBUTE_DATA fa;
    if (!GetFileAttributesExW(IDLE_HIST_TXT, GetFileExInfoStandard, &fa)) { CloseHandle(f); return; }
    FILETIME nowFt; GetSystemTimeAsFileTime(&nowFt);
    ULARGE_INTEGER a, b;
    a.LowPart = nowFt.dwLowDateTime; a.HighPart = nowFt.dwHighDateTime;
    b.LowPart = fa.ftLastWriteTime.dwLowDateTime; b.HighPart = fa.ftLastWriteTime.dwHighDateTime;
    int ageSec = (int)((a.QuadPart - b.QuadPart) / 10000000ULL);
    if (ageSec > 180) { CloseHandle(f); return; }   // 太旧就别继承：拿十分钟前的“闲”去关进程不安全

    static char buf[96 * 1024];
    DWORD n = 0;
    ReadFile(f, buf, sizeof(buf) - 1, &n, NULL);
    CloseHandle(f);
    if (!n) return;
    buf[n] = 0;

    int ticks = 0;
    char* line = buf;
    while (line && *line)
    {
        char* nl = strchr(line, '\n');
        if (nl) *nl = 0;
        char* s = line;
        while (*s == '\r' || *s == ' ') s++;
        if (*s == '#')
        {
            const char* t = strstr(s, "ticks=");
            if (t) ticks = atoi(t + 6);
        }
        else if (*s && g_workN < 600)
        {
            char* fld[10];
            int nf = 1;
            fld[0] = s;
            for (char* q = s; *q && nf < 10; q++) if (*q == '|') { *q = 0; fld[nf++] = q + 1; }
            if (nf >= 10)
            {
                IdleEnt& e = g_work[g_workN];
                ZeroMemory(&e, sizeof(e));
                e.pid = (DWORD)strtoul(fld[0], NULL, 10);
                if (MultiByteToWideChar(CP_UTF8, 0, fld[1], -1, e.name, 63) <= 0)
                    wcsncpy_s(e.name, 64, L"?", _TRUNCATE);
                e.wsMB = atoi(fld[2]); e.ageSec = atoi(fld[3]);
                e.ticksSeen = atoi(fld[4]);
                int act = atoi(fld[5]);
                e.wins = atoi(fld[8]); e.minim = atoi(fld[9]);
                if (e.ticksSeen < 1) e.ticksSeen = 1;
                if (e.ticksSeen > IDLE_KEEP) e.ticksSeen = IDLE_KEEP;
                if (act < 0) act = 0;
                if (act > 12) act = 12;
                e.actMask = act > 0 ? (unsigned short)((1u << act) - 1) : (unsigned short)0;
                int tk = e.ticksSeen;
                e.cpuSum = (unsigned long long)atoi(fld[6]) * 10000ULL * (unsigned long long)tk;
                e.lastCpu = (unsigned long long)atoi(fld[6]) * 10000ULL;   // 历史里只有均值：当上一档增量用，够判“在算”
                e.ioSum  = (unsigned long long)atoi(fld[7]) * 1024ULL * (unsigned long long)tk;
                e.seen = false;                 // 交给第一档采样去确认这进程还在
                g_workN++;
            }
        }
        line = nl ? nl + 1 : NULL;
    }
    if (ticks > IDLE_KEEP) ticks = IDLE_KEEP;
    if (ticks < 1) ticks = 1;
    g_workTicks = ticks;
    g_workResync = true;
    UiLog("idle hist: carried %d pids, ticks=%d, age=%ds\n", g_workN, g_workTicks, ageSec);
    IdlePublish();                          // 继承的历史立刻发布，第一档采样没跑完也能看到
}

// 一次 NtQuerySystemInformation 拿全表（1–3 ms），比 300 次 OpenProcess 便宜一个数量级。
// 字段按 x64 的固定偏移读，不依赖结构体对齐。
static unsigned long long Rd64(const unsigned char* b, int off) { unsigned long long v; memcpy(&v, b + off, 8); return v; }
static unsigned Rd32(const unsigned char* b, int off) { unsigned v; memcpy(&v, b + off, 4); return v; }

// ============ 一次性快照：给优化脚本判闲用（--snap 文件 / --avail 文件） ============
// 脚本那边逐个进程开句柄取 CPU/IO，349 个进程要 9 秒；这里一次 NtQuerySystemInformation
// 拿全表、再 EnumWindows 数一遍窗口，总共 10 ms 出文件，脚本只读结果。
// 输出（UTF-8）：
//   # avail=<MB> ts=<unix> n=<进程数>
//   pid|name|wsMB|ageSec|cpuMs|ioKB|wins|minim
static DWORD s_snapPid[2048];
static int   s_snapWins[2048], s_snapMinim[2048];
static int   s_snapN = 0;

static BOOL CALLBACK SnapWinProc(HWND h, LPARAM)
{
    if (!IsWindowVisible(h)) return TRUE;
    DWORD pid = 0;
    GetWindowThreadProcessId(h, &pid);
    if (!pid) return TRUE;
    for (int i = 0; i < s_snapN; i++)
    {
        if (s_snapPid[i] == pid) { if (IsIconic(h)) s_snapMinim[i]++; else s_snapWins[i]++; break; }
    }
    return TRUE;
}

static unsigned long long SnapAvailMB(void)
{
    MEMORYSTATUSEX ms; ZeroMemory(&ms, sizeof(ms)); ms.dwLength = sizeof(ms);
    if (!GlobalMemoryStatusEx(&ms)) return 0;
    return (unsigned long long)(ms.ullAvailPhys / (1024ULL * 1024ULL));
}

static bool IdleSnapOnce(const wchar_t* outPath, bool availOnly)
{
    typedef LONG (NTAPI* fnNtQSI)(ULONG, PVOID, ULONG, PULONG);
    static fnNtQSI pQ = NULL;
    if (!pQ) pQ = (fnNtQSI)(void*)GetProcAddress(GetModuleHandleW(L"ntdll.dll"), "NtQuerySystemInformation");
    if (!outPath || !outPath[0] || !pQ) return false;

    int bufLen = 2 * 1024 * 1024;
    unsigned char* buf = (unsigned char*)malloc(bufLen);
    if (!buf) return false;
    ULONG need = 0;
    LONG st = pQ(5, buf, (ULONG)bufLen, &need);
    if (st != 0 && need > (ULONG)bufLen && need < 64u * 1024 * 1024)
    {
        unsigned char* nb = (unsigned char*)realloc(buf, need);
        if (!nb) { free(buf); return false; }
        buf = nb; bufLen = (int)need;
        st = pQ(5, buf, (ULONG)bufLen, &need);
    }
    if (st != 0) { free(buf); return false; }

    FILETIME nowFt; GetSystemTimeAsFileTime(&nowFt);
    unsigned long long nowT = ((unsigned long long)nowFt.dwHighDateTime << 32) | nowFt.dwLowDateTime;
    unsigned long long ts = nowT / 10000000ULL - 11644473600ULL;

    static char obuf[160 * 1024];
    int o = 0;
    s_snapN = 0;

    if (!availOnly)
    {
        const unsigned char* p = buf;
        while (p && s_snapN < 2048)
        {
            DWORD pid = (DWORD)Rd64(p, 80);
            int wsMB = (int)(Rd64(p, 144) / (1024 * 1024));
            unsigned long long cpuNow = Rd64(p, 40) + Rd64(p, 48);      // 100ns：user + kernel
            unsigned long long ioNow = Rd64(p, 232) + Rd64(p, 240);     // 字节：read + write
            unsigned long long ctT = Rd64(p, 32);
            int ageSec = (int)((nowT - ctT) / 10000000ULL);

            s_snapPid[s_snapN] = pid;
            s_snapWins[s_snapN] = 0; s_snapMinim[s_snapN] = 0;

            // 名字只取文件名部分（和 hist 里的写法一致，脚本按名字对放行名单）
            wchar_t leaf[64] = L"";
            unsigned short nlen = (unsigned short)Rd32(p, 56);
            unsigned long long nptr = Rd64(p, 64);
            if (nptr && nlen)
            {
                const wchar_t* full = (const wchar_t*)(size_t)nptr;
                int chars = (int)(nlen / 2); if (chars > 300) chars = 300;
                int start = chars;
                while (start > 0 && full[start - 1] != L'\\') start--;
                int n = chars - start; if (n > 63) n = 63;
                memcpy(leaf, full + start, (size_t)n * sizeof(wchar_t));
                leaf[n] = 0;
            }
            if (!leaf[0]) wcsncpy_s(leaf, 64, L"?", _TRUNCATE);

            s_snapN++;
            char nm[96];
            WideCharToMultiByte(CP_UTF8, 0, leaf, -1, nm, sizeof(nm), NULL, NULL);
            if (o < (int)sizeof(obuf) - 1024)
                o += snprintf(obuf + o, sizeof(obuf) - o, "%lu|%s|%d|%d|%llu|%llu|%d|%d\r\n",
                              (unsigned long)pid, nm, wsMB, ageSec,
                              cpuNow / 10000ULL, ioNow / 1024ULL, 0, 0);

            ULONG next = Rd32(p, 0);
            if (!next) break;
            p += next;
        }

        // 窗口数：一次 EnumWindows 全算完（~2000 个窗口，几百次线性查找也很便宜）
        EnumWindows(SnapWinProc, 0);

        // 回填 wins/minim：按行重写一遍太贵，直接在原串后面补一份“窗口表”让脚本自己合
        // 更简单的做法：把 pid|wins|minim 追加在文件末尾的注释段里
    }

    int o2 = 0;
    char head[256];
    DWORD fgPid = 0;
    { HWND fh = GetForegroundWindow(); if (fh) GetWindowThreadProcessId(fh, &fgPid); }
    o2 += snprintf(head, sizeof(head), "# avail=%llu ts=%llu n=%d fg=%lu\r\n", SnapAvailMB(), ts, s_snapN, (unsigned long)fgPid);

    HANDLE f = CreateFileW(outPath, GENERIC_WRITE, FILE_SHARE_READ, NULL,
                           CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, NULL);
    if (f == INVALID_HANDLE_VALUE) { free(buf); return false; }
    DWORD bw = 0;
    WriteFile(f, head, (DWORD)o2, &bw, NULL);
    if (!availOnly && o > 0) WriteFile(f, obuf, (DWORD)o, &bw, NULL);
    if (!availOnly)
    {
        int o3 = 0;
        static char wbuf[32 * 1024];
        for (int i = 0; i < s_snapN && o3 < (int)sizeof(wbuf) - 64; i++)
            if (s_snapWins[i] || s_snapMinim[i])
                o3 += snprintf(wbuf + o3, sizeof(wbuf) - o3, "w|%lu|%d|%d\r\n",
                               (unsigned long)s_snapPid[i], s_snapWins[i], s_snapMinim[i]);
        if (o3 > 0) WriteFile(f, wbuf, (DWORD)o3, &bw, NULL);
    }
    CloseHandle(f);
    free(buf);
    return true;
}

static void IdleSample(void)
{
    typedef LONG (NTAPI* fnNtQSI)(ULONG, PVOID, ULONG, PULONG);
    static fnNtQSI pQ = NULL;
    static unsigned char* sBuf = NULL;
    static int sBufLen = 0;
    if (!pQ) pQ = (fnNtQSI)(void*)GetProcAddress(GetModuleHandleW(L"ntdll.dll"), "NtQuerySystemInformation");
    if (!pQ) return;
    if (!sBuf) { sBufLen = 2 * 1024 * 1024; sBuf = (unsigned char*)malloc(sBufLen); if (!sBuf) return; }

    ULONG need = 0;
    InterlockedExchange(&g_idleStage, 1);
    LONG st = pQ(5, sBuf, (ULONG)sBufLen, &need);          // 5 = SystemProcessInformation
    if (st != 0)
    {
        if (need > (ULONG)sBufLen && need < 64u * 1024 * 1024)
        {
            unsigned char* nb = (unsigned char*)realloc(sBuf, need);
            if (!nb) return;
            sBuf = nb; sBufLen = (int)need;
            st = pQ(5, sBuf, (ULONG)sBufLen, &need);
        }
        if (st != 0) return;
    }
    if (ShuttingDown()) return; // 同步内核查询无法中断；一返回就放弃本轮，不继续加工或发布

    FILETIME nowFt; GetSystemTimeAsFileTime(&nowFt);
    unsigned long long nowT = ((unsigned long long)nowFt.dwHighDateTime << 32) | nowFt.dwLowDateTime;

    for (int i = 0; i < g_workN; i++) g_work[i].seen = false;

    const unsigned char* p = sBuf;
    unsigned scanned = 0;
    InterlockedExchange(&g_idleStage, 2);
    while (p)
    {
        if (((scanned++) & 63u) == 0 && ShuttingDown()) return; // 长进程表分段响应退出
        DWORD pid = (DWORD)Rd64(p, 80);
        int wsMB = (int)(Rd64(p, 144) / (1024 * 1024));
        unsigned long long cpuNow = Rd64(p, 40) + Rd64(p, 48);          // user + kernel
        unsigned long long ioNow = Rd64(p, 232) + Rd64(p, 240);         // read + write
        unsigned long long ctT = Rd64(p, 32);
        int ageSec = (int)((nowT - ctT) / 10000000ULL);

        if (pid && wsMB >= IDLE_MIN_WS_MB)
        {
            // 名字：UNICODE_STRING（len 在 +56，Buffer 指针在 +64）
            wchar_t leaf[64] = L"";
            unsigned short nlen = (unsigned short)Rd32(p, 56);
            unsigned long long nptr = Rd64(p, 64);
            if (nptr && nlen)
            {
                const wchar_t* full = (const wchar_t*)(size_t)nptr;
                int chars = (int)(nlen / 2); if (chars > 300) chars = 300;
                int start = chars;
                while (start > 0 && full[start - 1] != L'\\') start--;
                int n = chars - start; if (n > 63) n = 63;
                memcpy(leaf, full + start, (size_t)n * sizeof(wchar_t));
                leaf[n] = 0;
            }
            if (!leaf[0]) wcsncpy_s(leaf, 64, L"?", _TRUNCATE);
            IdleFeed(pid, leaf, wsMB, cpuNow, ioNow, ageSec);
        }

        ULONG next = Rd32(p, 0);
        if (!next) break;
        p += next;
    }

    if (ShuttingDown()) return;
    InterlockedExchange(&g_idleStage, 3);
    EnumWindows(IdleWinProc, 0);

    int w = 0;                                  // 这一轮没见到的直接丢掉
    for (int i = 0; i < g_workN; i++) if (g_work[i].seen) g_work[w++] = g_work[i];
    g_workN = w;
    if (g_workTicks < IDLE_KEEP) g_workTicks++;
    g_workResync = false;                       // 第一档走完，后面恢复正常差分

    // 整轮写一次文件（168 行逐行 WriteFile 要 20 ms，攒起来一次写只要 1 ms）
    static char obuf[96 * 1024];
    int o = 0;
    o += snprintf(obuf + o, sizeof(obuf) - o, "# interval=10 ticks=%d keep=%d ts=%llu\r\n",
                  g_workTicks, IDLE_KEEP,
                  (unsigned long long)(nowT / 10000000ULL - 11644473600ULL));
    for (int i = 0; i < g_workN && o < (int)sizeof(obuf) - 512; i++)
    {
        IdleEnt& e = g_work[i];
        unsigned short m = e.actMask; int act = 0;
        while (m) { act += (m & 1); m >>= 1; }
        char nm[96];
        WideCharToMultiByte(CP_UTF8, 0, e.name, -1, nm, sizeof(nm), NULL, NULL);
        int tk = e.ticksSeen > 0 ? e.ticksSeen : 1;
        o += snprintf(obuf + o, sizeof(obuf) - o, "%lu|%s|%d|%d|%d|%d|%d|%d|%d|%d\r\n",
                      (unsigned long)e.pid, nm, e.wsMB, e.ageSec, e.ticksSeen, act,
                      (int)(e.cpuSum / (10000ULL * tk)), (int)(e.ioSum / (1024ULL * tk)), e.wins, e.minim);
    }

    if (ShuttingDown()) return;
    InterlockedExchange(&g_idleStage, 4);
    HANDLE f = CreateFileW(IDLE_HIST_TXT, GENERIC_WRITE, FILE_SHARE_READ, NULL,
                           CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, NULL);
    if (f != INVALID_HANDLE_VALUE)
    {
        DWORD bw = 0;
        WriteFile(f, obuf, (DWORD)o, &bw, NULL);
        CloseHandle(f);
    }

    if (ShuttingDown()) return;
    IdlePublish();                      // 扫完 + 写完文件，才让 UI 看见这一档（发布只花一次 memcpy）

    static int once = 0;
    if (!once) { once = 1; UiLog("idle sample: %d pids written, tick=%d\n", g_workN, g_workTicks); }
}

// ================= 结果卡片（自绘，只画一次，不常驻动画） =================
// 优化脚本把结论写成 optimize_result.txt（UTF-8，竖线分隔），这里读进来画一张卡片，
// 版式是“结论先行”：大字给可用内存变化 → 收益按贡献排序 → 回落单独一段 → 没动只给计数。
#define CLS_CARD  L"NotchMonCard"
#define CLS_POL   L"NotchMonPolicy"
#define RESULT_TXT P_RESULT
#define RESULT_ACK P_ACK
#define PROGRESS_TXT P_PROG   // 进行中的阶段/总时长，给倒计时用

enum { CK_GAIN = 0, CK_NOM = 1, CK_DROP = 2 };
struct CardRow { wchar_t label[160]; wchar_t val[28]; int kind; };
#define CARD_ROWS 14

static CardRow g_cRows[CARD_ROWS];
static int     g_cRowsN = 0;
static wchar_t g_cHead[80] = L"", g_cDelta[28] = L"", g_cSub[120] = L"";
static wchar_t g_cMute[180] = L"", g_cTime[24] = L"";
static wchar_t g_cCpu[120] = L"";
static wchar_t g_cTitleL[32] = L"本次优化", g_cTitleR[48] = L"";
static int ActLastCache(NmActionRow* out);
static int     g_cDeltaKind = 0;
static int     g_cardMode = 0;   // 0=结果卡 1=进行中 2=跑完但没拿到结果
static bool    g_cardDirty = false; // 压力下整帧未画，结果卡也要在恢复后补一帧

static HWND    g_card = NULL;
static GfxFrame g_cdf;
static HDC     g_cdMeas = NULL;              // 量字宽专用的兼容 DC（画布还没建时也能量)
static int     g_cdDpi = 0;
#define CARD_MODE_DIAG 3                     // 只读卡顿归因卡：一句话 + 四张榜，15 秒自收
static nmdiag::Result g_diagRes;
static volatile LONG g_diagHave = 0;         // 本进程内最近一次采集（点开可立即回看）
static volatile LONG g_diagRunning = 0;      // 采样线程在跑
static DWORD g_diagAtMs = 0;
static SRWLOCK g_diagLock = SRWLOCK_INIT;
static HFONT g_cfDiagHead = NULL;
// Option C：只读压力雷达（commit ≥ 90% 或 available < 10%，连续 3 拍才亮；不清内存、不弹窗）
static volatile LONG g_radarTicks = 0;      // 连续 hot 拍数
static volatile LONG g_radarCold = 0;       // 连续不 hot 拍数（点亮后连续 3 拍才熄灭）
static volatile LONG g_radarActive = 0;     // UI 用：5.10.29 起恒为 0（不再在条带/卡片上提示）
static volatile LONG g_radarRaw = 0;        // 原始判定，只用于 ui.log 边沿日志，便于以后复盘
static volatile LONG g_radarCommitPct = 0;
static volatile LONG g_radarAvailPct = 0;
static wchar_t g_radarWho[48] = L"";
static wchar_t g_radarAdvice[256] = L"";
static SRWLOCK g_radarLock = SRWLOCK_INIT;
static DWORD g_radarRefreshAt = 0;
static RECT    g_cdClose = {0,0,0,0}, g_cdLogBtn = {0,0,0,0}, g_cdOkBtn = {0,0,0,0}, g_cdPolBtn = {0,0,0,0};
static RECT    g_cdCloseHit = {0,0,0,0};   // HIG B1：关闭按钮命中区（视觉仍 20×20，命中四周各外扩 4 CSS px → 28×28）
static int     g_cdLeft = 20;                 // 还剩几秒自动消失
static bool    g_cdHover = false;
static bool    g_cdWaitLeave = false;
static int     g_cdTicks = 0;                  // 硬上限：鼠标一直压着也不能赖着不走
static long long g_runStartUnix = 0;           // 这一轮“点下去”的 unix 秒：倒计时只认它，阶段切换不重置
static int     g_runTotal = 0;                 // 整轮预估秒数（点下去时按采样历史估一次）

static HFONT g_cfTitle = NULL, g_cfBig = NULL, g_cfRow = NULL, g_cfSmall = NULL, g_cfBtnC = NULL;
static LRESULT CALLBACK CardProc(HWND h, UINT m, WPARAM w, LPARAM l);
static void PolOpen(void);

// 卡片设计尺寸（144dpi 基线，实际走 PX()）
static const int CD_W = 560, CD_PAD = 26, CD_TITLE_H = 30, CD_HEAD_H = 52;
static const int CD_SUB_H = 24, CD_SEC_H = 32, CD_ROW_H = 33, CD_FOOT_H = 54, CD_SHADOW = 12;

static COLORREF COL_GAIN = RGB(126, 226, 168);
static COLORREF COL_DROP = RGB(244, 172, 112);

static void CardFonts(void)
{
    if (g_cdDpi == g_dpi && g_cfBig) return;
    g_cdDpi = g_dpi;
    MkFont(&g_cfTitle, 135, FW_BOLD,   L"Microsoft YaHei UI");
    MkFont(&g_cfBig,   185, FW_BOLD,   L"Consolas");
    MkFont(&g_cfRow,   105, FW_NORMAL, L"Microsoft YaHei UI");
    MkFont(&g_cfSmall, 100, FW_NORMAL, L"Microsoft YaHei UI");
    MkFont(&g_cfBtnC,  105, FW_MEDIUM, L"Microsoft YaHei UI");
    MkFont(&g_cfDiagHead, 145, FW_BOLD, L"Microsoft YaHei UI");
}

// 只取 UTF-8 文本里的一行行，按竖线切字段；失败返回 false（文件不在/空/老格式）
static bool CardLoad(void)
{
    // 5.10.3：原文已由落盘线程读进 g_resBuf，这里只解析 —— 界面线程不碰文件句柄
    char buf[20480];
    DWORD n = 0;
    EnterCriticalSection(IoCs());
    n = g_resLen;
    if (n > sizeof(buf) - 1) n = sizeof(buf) - 1;
    if (n) memcpy(buf, g_resBuf, n);
    LeaveCriticalSection(IoCs());
    if (n == 0) return false;
    buf[n] = 0;
    UiLog("card load: bytes=%lu\n", (unsigned long)n);

    wchar_t wbuf[20480];
    int wn = MultiByteToWideChar(CP_UTF8, 0, buf, (int)n, wbuf, 20460);
    if (wn <= 0) return false;
    wbuf[wn] = 0;

    g_cRowsN = 0;
    wcscpy_s(g_cHead, 80, L"");
    wcscpy_s(g_cDelta, 28, L"");
    wcscpy_s(g_cSub, 120, L"");
    wcscpy_s(g_cMute, 180, L"");
    swprintf_s(g_cTime, 24, L"%02d:%02d", 0, 0);
    g_cDeltaKind = 0;

    wchar_t* p = wbuf;
    while (*p)
    {
        wchar_t* e = p;
        while (*e && *e != L'\r' && *e != L'\n') e++;
        wchar_t line[760];
        int len = (int)(e - p);
        if (len > 759) len = 759;
        wcsncpy_s(line, 760, p, len);
        line[len] = 0;

        // 切四段（gain 行的第 4 段是可执行路径，给「放行名单」用）
        wchar_t* f[5] = { line, NULL, NULL, NULL, NULL };
        int nf = 1;
        for (wchar_t* q = line; *q && nf < 5; q++)
            if (*q == L'|') { *q = 0; f[nf++] = q + 1; }

        const wchar_t* tag = f[0];
        if (!wcscmp(tag, L"time") && nf >= 2)       wcsncpy_s(g_cTime, 24, f[1], _TRUNCATE);
        else if (!wcscmp(tag, L"head") && nf >= 2)  wcsncpy_s(g_cHead, 80, f[1], _TRUNCATE);
        else if (!wcscmp(tag, L"delta") && nf >= 2)
        {
            wcsncpy_s(g_cDelta, 28, f[1], _TRUNCATE);
            g_cDeltaKind = (nf >= 3 && f[2][0] == L'd') ? 2 : ((nf >= 3 && f[2][0] == L'n') ? 1 : 0);
        }
        else if (!wcscmp(tag, L"sub") && nf >= 2)   wcsncpy_s(g_cSub, 120, f[1], _TRUNCATE);
        else if (!wcscmp(tag, L"mute") && nf >= 2)  wcsncpy_s(g_cMute, 180, f[1], _TRUNCATE);
        else if ((!wcscmp(tag, L"gain") || !wcscmp(tag, L"nom") || !wcscmp(tag, L"drop")) && nf >= 3)
        {
            if (g_cRowsN < CARD_ROWS)
            {
                CardRow& r = g_cRows[g_cRowsN++];
                r.kind = !wcscmp(tag, L"gain") ? CK_GAIN : (!wcscmp(tag, L"nom") ? CK_NOM : CK_DROP);
                wcsncpy_s(r.label, 160, f[2], _TRUNCATE);
                wcsncpy_s(r.val, 28, f[1], _TRUNCATE);
            }
        }

        p = e;
        while (*p == L'\r' || *p == L'\n') p++;
    }

    g_cCpu[0] = 0;
    NmActionRow ar;
    if (g_runStartUnix > 0 && ActLastCache(&ar) &&
        ar.t0 >= g_runStartUnix && ar.t0 <= g_runStartUnix + 300)
    {
        if (ar.t1 <= 0) wcscpy_s(g_cCpu, 120, L"CPU 75 秒窗待回填");
        else if (ar.cpuB >= 0 && ar.cpuA >= 0)
        {
            if (ar.cpuPeak >= 0)
                swprintf_s(g_cCpu, 120, L"CPU %d→%d%% · 峰 %d%%", ar.cpuB, ar.cpuA, ar.cpuPeak);
            else
                swprintf_s(g_cCpu, 120, L"CPU %d→%d%% · 峰 —", ar.cpuB, ar.cpuA);
        }
        else wcscpy_s(g_cCpu, 120, L"CPU 窗口内未采到");
    }
    return (g_cHead[0] != 0);
}

static int CardGainRows(void) { int n = 0; for (int i = 0; i < g_cRowsN; i++) if (g_cRows[i].kind != CK_DROP) n++; return n; }
static int CardDropRows(void) { int n = 0; for (int i = 0; i < g_cRowsN; i++) if (g_cRows[i].kind == CK_DROP) n++; return n; }

static void CDText(HDC dc, HFONT f, const wchar_t* s, int x, int y, int w, int h, COLORREF c, UINT flags)
{
    if (f) SelectObject(dc, f);
    SetTextColor(dc, c);
    SetBkMode(dc, TRANSPARENT);
    RECT r = { x, y, x + w, y + h };
    DrawTextW(dc, s, -1, &r, flags | DT_NOPREFIX);
}

// 圆角矩形的有符号距离：<0 在内。标准 rounded-box SDF。
// 旧实现在“十字带”里直接 return px - l，左边/上边当成负数（= 内部），
// 结果左 12 px、上 12 px 被当成卡片本体涂成不透明 —— 看上去就是另一张卡垫在后面。
static double CardSdf(double px, double py, double l, double t, double r, double b, double rad)
{
    double cx = (l + r) * 0.5, cy = (t + b) * 0.5;
    double qx = fabs(px - cx) - ((r - l) * 0.5 - rad);
    double qy = fabs(py - cy) - ((b - t) * 0.5 - rad);
    double ax = qx > 0 ? qx : 0;
    double ay = qy > 0 ? qy : 0;
    double m  = qx > qy ? qx : qy;
    if (m > 0) m = 0;
    return sqrt(ax * ax + ay * ay) + m - rad;
}

// ---------------- 共用卡片画布：一个概念只留一处实现 ----------------
// 结果卡 / 放行名单 / 管理页 曾经各抄一份「建 DIB → 竖向渐变 → SDF 圆角 + 内侧细边 + 外圈淡阴影
// → 预乘 → 推屏」，三份各自漂移，改一次样式要改三遍。这里收成一份，谁要画卡片谁用这块画布。
// 约定：渐变铺满整块（含阴影余量），阴影区在 FrameFinish 里重写成纯黑 + 半透明；
//       内容只能用 f->dc 画在 [m, m+w] × [m, m+h] 里，别碰外圈。
static unsigned char* FrameBegin(GfxFrame* f, int W, int H, int margin)
{
    int TW = W + 2 * margin, TH = H + 2 * margin;
    f->w = W; f->h = H; f->m = margin;
    if (!f->dc || f->tw != TW || f->th != TH)
    {
        if (f->bm) { DeleteObject(f->bm); f->bm = NULL; }
        if (f->dc) { DeleteDC(f->dc); f->dc = NULL; }
        f->bits = NULL;
        f->dc = CreateCompatibleDC(g_dcScreen);
        BITMAPINFO bi; ZeroMemory(&bi, sizeof(bi));
        bi.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
        bi.bmiHeader.biWidth = TW;
        bi.bmiHeader.biHeight = -TH;
        bi.bmiHeader.biPlanes = 1;
        bi.bmiHeader.biBitCount = 32;
        bi.bmiHeader.biCompression = BI_RGB;
        f->bm = CreateDIBSection(f->dc, &bi, DIB_RGB_COLORS, &f->bits, NULL, 0);
        if (f->bm) SelectObject(f->dc, f->bm);
        f->tw = TW; f->th = TH;
    }
    if (!f->dc || !f->bits) return NULL;

    // 竖向渐变底：整块铺满，阴影区后面会被重写
    unsigned char* bits = (unsigned char*)f->bits;
    for (int y = 0; y < TH; y++)
    {
        double t = (double)(y - margin) / (double)(H > 1 ? H - 1 : 1);
        if (t < 0) t = 0;
        if (t > 1) t = 1;
        int r = (int)(GetRValue(COL_BG_TOP) + (GetRValue(COL_BG_BOT) - GetRValue(COL_BG_TOP)) * t);
        int g = (int)(GetGValue(COL_BG_TOP) + (GetGValue(COL_BG_BOT) - GetGValue(COL_BG_TOP)) * t);
        int b = (int)(GetBValue(COL_BG_TOP) + (GetBValue(COL_BG_BOT) - GetBValue(COL_BG_TOP)) * t);
        for (int x = 0; x < TW; x++)
        {
            unsigned char* p = bits + ((size_t)y * TW + x) * 4;
            p[0] = (unsigned char)b; p[1] = (unsigned char)g; p[2] = (unsigned char)r; p[3] = 0;
        }
    }
    return bits;
}

// 圆角按距离做抗锯齿，外圈一圈淡阴影；颜色按 alpha 预乘（UpdateLayeredWindow 要的格式）
static void FrameFinish(GfxFrame* f, int rad)
{
    int M = f->m, W = f->w, H = f->h, TW = f->tw, TH = f->th;
    int L = M, T = M, R = M + W, B = M + H;
    unsigned char* bits = (unsigned char*)f->bits;
    for (int py = 0; py < TH; py++)
    {
        for (int px = 0; px < TW; px++)
        {
            double sd = CardSdf(px + 0.5, py + 0.5, L, T, R, B, rad);
            unsigned char* p = bits + ((size_t)py * TW + px) * 4;
            if (sd <= 0)
            {
                double cov = 0.5 - sd;
                if (cov < 0) cov = 0;
                if (cov > 1) cov = 1;
                int a = (int)(cov * 255.0 + 0.5);
                int r0 = p[2], g0 = p[1], b0 = p[0];
                if (sd > -1.3)                         // 内侧 1.3 px 一条细边：浅底上也有轮廓
                {
                    double w = (1.3 + sd) / 1.3;
                    if (w > 1) w = 1;
                    r0 = (int)(r0 * (1 - w) + 64 * w);
                    g0 = (int)(g0 * (1 - w) + 70 * w);
                    b0 = (int)(b0 * (1 - w) + 84 * w);
                }
                p[0] = (unsigned char)((b0 * a + 127) / 255);
                p[1] = (unsigned char)((g0 * a + 127) / 255);
                p[2] = (unsigned char)((r0 * a + 127) / 255);
                p[3] = (unsigned char)a;
            }
            else
            {
                double k = 1.0 - sd / (double)M;
                if (k < 0) k = 0;
                // 影子只在贴边 12 px 内轻轻压暗；贴近位图边缘时淡出，
                // 否则余量会把影子的圆角裁成直角，看着像“第二张卡”叠在后头
                double edge = px < py ? px : py;
                double e2 = TW - 1 - px; if (e2 < edge) edge = e2;
                e2 = TH - 1 - py;        if (e2 < edge) edge = e2;
                double taper = edge / 4.0; if (taper > 1) taper = 1; if (taper < 0) taper = 0;
                double sa = 0.14 * pow(k, 2.2) * taper;
                int a = (int)(sa * 255.0 + 0.5);
                p[0] = p[1] = p[2] = 0;
                p[3] = (unsigned char)a;
            }
        }
    }
}

static void FrameBlit(HWND hw, GfxFrame* f, int x, int y)
{
    if (!hw) return;
    // 压力闸（5.10.4）：UpdateLayeredWindow 不是本地拷贝，它要把像素交给 DWM 合成。
    // 整机算满时这一步会等合成线程，实测同一张结果卡：平时 312 ms，满载那一刻 27390 ms。
    // 5.10.5 起刘海 PushLayer 也复用同一计数，不能再从旁路把合成调用送进界面线程。
    if (BlitSkip())
    {
        // 5.10.5 复测：连“只摆位置”也可能等窗口管理器。压力下沿用上一矩形，恢复后一起补。
        return;
    }
    BlitResume();
    POINT pt = { x, y }, src = { 0, 0 };
    SIZE sz = { f->tw, f->th };
    BLENDFUNCTION bf = { AC_SRC_OVER, 0, 255, AC_SRC_ALPHA };
    UpdateLayeredWindow(hw, g_dcScreen, &pt, &sz, f->dc, &src, 0, &bf, ULW_ALPHA);
    SetWindowPos(hw, NULL, x, y, f->tw, f->th, SWP_NOZORDER | SWP_NOACTIVATE);
}

static void FrameFree(GfxFrame* f)
{
    if (f->bm) { DeleteObject(f->bm); f->bm = NULL; }
    if (f->dc) { DeleteDC(f->dc); f->dc = NULL; }
    f->bits = NULL; f->tw = f->th = 0; f->w = f->h = 0;
}

static void CardPaintDiag(void)
{
    // 归因卡专为「已经卡了」这一刻而画：不能因为 CpuPressed 就跳过首帧（否则点下去只有空窗）。
    // 这里只做一次内存 DIB 绘制 + 一次 UpdateLayeredWindow，不查进程表。
    CardFonts();
    AcquireSRWLockShared(&g_diagLock);
    const bool have = (g_diagHave != 0);
    const bool running = (g_diagRunning != 0);
    const bool radar = (InterlockedCompareExchange(&g_radarActive, 0, 0) != 0);
    wchar_t rwho[48] = L"", radv[256] = L"";
    if (radar)
    {
        AcquireSRWLockShared(&g_radarLock);
        wcscpy_s(rwho, 48, g_radarWho);
        wcscpy_s(radv, 256, g_radarAdvice);
        ReleaseSRWLockShared(&g_radarLock);
    }
    int M = PX(CD_SHADOW), W = PX(CD_W), pad = PX(CD_PAD);
    const int titleH = PX(CD_TITLE_H), headH = PX(46), gistH = PX(66), sysH = PX(22);
    const int secH = PX(24), rowH = PX(27), secGap = PX(8), footH = PX(52);
    const int bannerH = radar ? PX(34) : 0;
    int nsec = have ? 4 : 0;
    int bodyH = pad + titleH + bannerH + headH + PX(6) + gistH + (have ? sysH : PX(8)) + PX(4)
              + nsec * (secH + 2 * rowH) + (nsec ? secGap : 0) + footH + pad;
    int H = bodyH;
    int TW = W + 2 * M, TH = H + 2 * M;
    unsigned char* bits = FrameBegin(&g_cdf, W, H, M);
    if (!bits) { ReleaseSRWLockShared(&g_diagLock); return; }
    int L = M, T = M, R = M + W, B = M + H, rad = PX(18);
    int x0 = L + pad, x1 = R - pad, y = T + pad;

    // 标题行：卡顿归因 · 只读诊断 / 最近一次时间或刷新中 / ✕
    g_cdClose.left = R - pad - PX(20); g_cdClose.top = y - PX(4);
    g_cdClose.right = g_cdClose.left + PX(20); g_cdClose.bottom = g_cdClose.top + PX(20);
    g_cdCloseHit = g_cdClose;
    InflateRect(&g_cdCloseHit, PX(4), PX(4));
    CDText(g_cdf.dc, g_cfSmall, L"卡顿归因 · 只读诊断", x0, y, W - 2 * pad - PX(120), titleH,
           COL_MUTED, DT_LEFT | DT_VCENTER | DT_SINGLELINE);
    wchar_t tr[72] = L"";
    if (running && have)
        swprintf_s(tr, 72, L"上次 %02d:%02d:%02d · 刷新中…",
                   g_diagRes.st.wHour, g_diagRes.st.wMinute, g_diagRes.st.wSecond);
    else if (running) wcscpy_s(tr, 72, L"正在采样…");
    else if (have)
        swprintf_s(tr, 72, L"最近一次 %02d:%02d:%02d",
                   g_diagRes.st.wHour, g_diagRes.st.wMinute, g_diagRes.st.wSecond);
    CDText(g_cdf.dc, g_cfSmall, tr, x0, y, W - 2 * pad - PX(46), titleH,
           COL_DIM, DT_RIGHT | DT_VCENTER | DT_SINGLELINE);
    CDText(g_cdf.dc, g_cfRow, L"\u2715", g_cdClose.left, g_cdClose.top, PX(20), PX(20),
           RGB(120, 128, 142), DT_CENTER | DT_VCENTER | DT_SINGLELINE);
    y += titleH;

    // Option C 只读压力雷达横幅：只在 commit≥90% 或 available<10% 连续 3 拍后出现
    if (radar)
    {
        RECT rb = { x0, y, x1, y + bannerH - PX(4) };
        HBRUSH br = CreateSolidBrush(RGB(64, 42, 16));
        HGDIOBJ ob = SelectObject(g_cdf.dc, br);
        HPEN pen = CreatePen(PS_SOLID, 1, RGB(180, 120, 40));
        HGDIOBJ op = SelectObject(g_cdf.dc, pen);
        RoundRect(g_cdf.dc, rb.left, rb.top, rb.right, rb.bottom, PX(8), PX(8));
        SelectObject(g_cdf.dc, op); SelectObject(g_cdf.dc, ob);
        DeleteObject(pen); DeleteObject(br);
        wchar_t btxt[320];
        if (rwho[0])
            swprintf_s(btxt, 320, L"内存真紧张 · 谁在吃：%ls · 建议：%ls", rwho, radv[0] ? radv : L"先关不用的程序");
        else
            wcscpy_s(btxt, 320, L"内存真紧张 · 正在找谁在吃… · 建议：先关不用的程序");
        CDText(g_cdf.dc, g_cfSmall, btxt, rb.left + PX(10), rb.top, rb.right - rb.left - PX(20), rb.bottom - rb.top,
               RGB(255, 206, 120), DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS);
        y += bannerH;
    }

    // 顶部大字：该关谁（或先别关 / 没人猛吃）
    wchar_t head[96] = L"";
    if (have)
    {
        if (g_diagRes.culprit[0])
        {
            if (g_diagRes.culpritSys) swprintf_s(head, 96, L"先别关：%ls", g_diagRes.culprit);
            else swprintf_s(head, 96, L"该关谁：%ls", g_diagRes.culprit);
        }
        else if (!wcscmp(g_diagRes.code, L"no_pressure")) wcscpy_s(head, 96, L"现在没人猛吃");
        else if (!wcscmp(g_diagRes.code, L"hf_burst")) wcscpy_s(head, 96, L"瞬时读盘，不用动");
        else wcscpy_s(head, 96, L"多个进程摊满了");
    }
    else if (running) wcscpy_s(head, 96, L"正在看谁在吃…");
    else wcscpy_s(head, 96, L"这次没采到");
    CDText(g_cdf.dc, g_cfDiagHead, head, x0, y, W - 2 * pad, headH,
           COL_CPU, DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS);
    y += headH + PX(6);

    // 一句话：现在谁在吃、该关谁（换行最多三行）
    const wchar_t* gist = have ? g_diagRes.gist
        : (running ? L"采样 2 秒：谁在吃内存 / CPU / IO / 硬缺页。只读诊断，不做任何清理。"
                   : L"");
    CDText(g_cdf.dc, g_cfRow, gist, x0, y, W - 2 * pad, gistH,
           RGB(206, 214, 228), DT_LEFT | DT_TOP | DT_WORDBREAK);
    y += gistH;

    // 系统一行（简版）
    if (have)
    {
        wchar_t sys[160];
        swprintf_s(sys, 160, L"可用 %d MB · 提交 %d%%（%d/%d MB）· 硬缺页 %.0f/s · 系统 IO %.1f MB/s",
                   g_diagRes.availMB, g_diagRes.commitPct, g_diagRes.commitMB,
                   g_diagRes.commitLimitMB, g_diagRes.hfSys, g_diagRes.sysIoMBps);
        CDText(g_cdf.dc, g_cfSmall, sys, x0, y, W - 2 * pad, sysH,
               RGB(132, 142, 158), DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS);
        y += sysH;
    }
    else y += PX(8);
    y += PX(4);

    // 四张榜的简版：每榜前 2 名
    if (have)
    {
        struct DiagSec { const wchar_t* name; const wchar_t* unit; COLORREF col; };
        const DiagSec defs[4] = {
            { L"工作集（谁占着内存）", L"内存", COL_MEM },
            { L"CPU（单核归一，1 核=100%）", L"CPU%", COL_CPU },
            { L"IO 读写", L"MB/s", RGB(184, 204, 255) },
            { L"硬缺页（谁在从磁盘读回）", L"/秒", COL_TEMP },
        };
        const nmdiag::Row* lists[4] = { g_diagRes.ws, g_diagRes.cpu, g_diagRes.io, g_diagRes.hf };
        int counts[4] = { g_diagRes.nws, g_diagRes.ncpu, g_diagRes.nio, g_diagRes.nhf };
        for (int s = 0; s < 4; s++)
        {
            CDText(g_cdf.dc, g_cfSmall, defs[s].name, x0, y, W - 2 * pad - PX(70), secH,
                   defs[s].col, DT_LEFT | DT_VCENTER | DT_SINGLELINE);
            CDText(g_cdf.dc, g_cfSmall, defs[s].unit, x0, y, W - 2 * pad, secH,
                   COL_DIM, DT_RIGHT | DT_VCENTER | DT_SINGLELINE);
            y += secH;
            for (int i = 0; i < 2; i++)
            {
                wchar_t lname[96] = L"—", val[48] = L"";
                if (i < counts[s])
                {
                    const nmdiag::Row& r = lists[s][i];
                    swprintf_s(lname, 96, L"%d  %ls", i + 1, r.name);
                    if (s == 0) swprintf_s(val, 48, L"%.0f MB", r.wsMB);
                    else if (s == 1) swprintf_s(val, 48, L"%.0f%%", r.cpuPct);
                    else if (s == 2) swprintf_s(val, 48, L"%.1f MB/s", r.ioMBps);
                    else swprintf_s(val, 48, L"%.0f/s", r.hfps);
                }
                CDText(g_cdf.dc, g_cfRow, lname, x0 + PX(6), y, W - 2 * pad - PX(110), rowH,
                       i < counts[s] ? RGB(212, 220, 232) : COL_DIM,
                       DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS);
                if (val[0])
                    CDText(g_cdf.dc, g_cfRow, val, x1 - PX(96), y, PX(96), rowH,
                           RGB(214, 222, 234), DT_RIGHT | DT_VCENTER | DT_SINGLELINE);
                y += rowH;
            }
        }
        y += secGap;
    }

    // 底部：只读声明 + 知道了
    int bw = PX(92), bh = PX(32);
    int by = B - pad - bh + PX(4);
    g_cdOkBtn.right = x1; g_cdOkBtn.left = x1 - bw; g_cdOkBtn.top = by; g_cdOkBtn.bottom = by + bh;
    SetRect(&g_cdLogBtn, 0, 0, 0, 0);
    SetRect(&g_cdPolBtn, 0, 0, 0, 0);
    CDText(g_cdf.dc, g_cfSmall, L"只读：不清内存、不裁工作集、不改设置 · 15 秒自动收起",
           x0, by, W - 2 * pad - bw - PX(12), bh, RGB(120, 128, 144),
           DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS);
    {
        HBRUSH br = CreateSolidBrush(RGB(38, 44, 54));
        HGDIOBJ ob = SelectObject(g_cdf.dc, br);
        HPEN pen = CreatePen(PS_SOLID, 1, RGB(96, 108, 128));
        HGDIOBJ op = SelectObject(g_cdf.dc, pen);
        RoundRect(g_cdf.dc, g_cdOkBtn.left, g_cdOkBtn.top, g_cdOkBtn.right, g_cdOkBtn.bottom, PX(10), PX(10));
        SelectObject(g_cdf.dc, op); SelectObject(g_cdf.dc, ob);
        DeleteObject(pen); DeleteObject(br);
        CDText(g_cdf.dc, g_cfBtnC, L"知道了", g_cdOkBtn.left, g_cdOkBtn.top,
               g_cdOkBtn.right - g_cdOkBtn.left, g_cdOkBtn.bottom - g_cdOkBtn.top,
               COL_CPU, DT_CENTER | DT_VCENTER | DT_SINGLELINE);
    }

    FrameFinish(&g_cdf, rad);
    RECT wa; SystemParametersInfoW(SPI_GETWORKAREA, 0, &wa, 0);
    int px0 = wa.right - TW - PX(18);
    int py0 = wa.bottom - TH - PX(18);
    if (px0 < wa.left) px0 = wa.left;
    if (py0 < wa.top) py0 = wa.top;
    FrameBlit(g_card, &g_cdf, px0, py0);
    ReleaseSRWLockShared(&g_diagLock);
    g_cardDirty = false;
    UiLog("card paint diag: %dx%d at %d,%d\n", TW, TH, px0, py0);
}

static void CardPaint(void)
{
    if (g_cardMode == CARD_MODE_DIAG) { CardPaintDiag(); return; }
    if (CpuPressed())
    {
        g_cardDirty = true;
        (void)BlitSkip();
        return;                       // 不只做“画完不推”：压力下连本地整帧绘制也不承担
    }
    DWORD cp0 = GetTickCount(), cpBegin = cp0, cpDraw = cp0, cpFinish = cp0, cpArea = cp0;
    CardFonts();

    int M = PX(CD_SHADOW);
    int W = PX(CD_W);
    int gains = CardGainRows(), drops = CardDropRows();

    // 尾行（没碰多少项）可能很长：一行放不下就折成两行，不许打省略号糊过去
    int muteH = 0;
    if (g_cMute[0])
    {
        if (!g_cdMeas) g_cdMeas = CreateCompatibleDC(g_dcScreen);
        SelectObject(g_cdMeas, g_cfSmall);
        muteH = (TextW(g_cdMeas, g_cMute) > (W - 2 * PX(CD_PAD))) ? PX(46) : PX(26);
    }

    int bodyH = PX(CD_PAD) + PX(CD_TITLE_H) + PX(CD_HEAD_H) + (g_cSub[0] ? PX(CD_SUB_H) : 0) +
                (g_cCpu[0] ? PX(CD_SUB_H) : 0) + PX(6);
    if (gains > 0) bodyH += PX(CD_SEC_H) + gains * PX(CD_ROW_H) + PX(6);
    if (drops > 0) bodyH += PX(CD_SEC_H) + drops * PX(CD_ROW_H) + PX(6);
    if (muteH > 0) bodyH += muteH;
    bodyH += PX(CD_FOOT_H) + PX(CD_PAD);
    int H = bodyH;
    int TW = W + 2 * M, TH = H + 2 * M;

    unsigned char* bits = FrameBegin(&g_cdf, W, H, M);
    if (!bits) return;
    cpBegin = GetTickCount();
    int L = M, T = M, R = M + W, B = M + H;
    int rad = PX(18);

    // 内容坐标系（相对卡片左上）
    int x0 = L + PX(CD_PAD);
    int x1 = R - PX(CD_PAD);
    int y = T + PX(CD_PAD);

    // 标题行：左边“本次优化”，右边时间 + 关闭按钮
    g_cdClose.left = R - PX(CD_PAD) - PX(20); g_cdClose.top = y - PX(4);
    g_cdClose.right = g_cdClose.left + PX(20); g_cdClose.bottom = g_cdClose.top + PX(20);
    g_cdCloseHit = g_cdClose;
    InflateRect(&g_cdCloseHit, PX(4), PX(4));
    CDText(g_cdf.dc, g_cfSmall, g_cTitleL, x0, y, W - 2 * PX(CD_PAD) - PX(70), PX(CD_TITLE_H),
           COL_MUTED, DT_LEFT | DT_VCENTER | DT_SINGLELINE);
    CDText(g_cdf.dc, g_cfSmall, g_cTitleR, x0, y, W - 2 * PX(CD_PAD) - PX(70), PX(CD_TITLE_H),
           COL_DIM, DT_RIGHT | DT_VCENTER | DT_SINGLELINE);
    // ✕
    CDText(g_cdf.dc, g_cfRow, L"\u2715", g_cdClose.left, g_cdClose.top, PX(20), PX(20),
           RGB(120, 128, 142), DT_CENTER | DT_VCENTER | DT_SINGLELINE);
    y += PX(CD_TITLE_H);

    // 大字结论 + 右侧差值胶囊
    if (g_cDelta[0])
    {
        // 差值画成一颗有色胶囊，一眼能看出涨还是跌
        COLORREF tc = (g_cDeltaKind == 2) ? COL_DROP : ((g_cDeltaKind == 1) ? COL_MUTED : COL_GAIN);
        COLORREF bgc = (g_cDeltaKind == 2) ? RGB(46, 34, 26) : ((g_cDeltaKind == 1) ? RGB(36, 40, 46) : RGB(26, 44, 34));
        SelectObject(g_cdf.dc, g_cfTitle);
        int tw = TextW(g_cdf.dc, g_cDelta) + PX(20);
        int th = PX(30);
        int ty = y + (PX(CD_HEAD_H) - th) / 2 - PX(2);
        HBRUSH br = CreateSolidBrush(bgc);
        HGDIOBJ ob = SelectObject(g_cdf.dc, br);
        HPEN pen = CreatePen(PS_SOLID, 1, MixCol(bgc, tc, 0.45f));
        HGDIOBJ op = SelectObject(g_cdf.dc, pen);
        RoundRect(g_cdf.dc, x1 - tw, ty, x1, ty + th, th, th);
        SelectObject(g_cdf.dc, op); SelectObject(g_cdf.dc, ob);
        DeleteObject(pen); DeleteObject(br);
        CDText(g_cdf.dc, g_cfTitle, g_cDelta, x1 - tw, ty, tw, th, tc,
               DT_CENTER | DT_VCENTER | DT_SINGLELINE);
        CDText(g_cdf.dc, g_cfBig, g_cHead, x0, y, W - 2 * PX(CD_PAD) - tw - PX(14), PX(CD_HEAD_H),
               COL_CPU, DT_LEFT | DT_VCENTER | DT_SINGLELINE);
    }
    else
    {
        CDText(g_cdf.dc, g_cfBig, g_cHead, x0, y, W - 2 * PX(CD_PAD), PX(CD_HEAD_H),
               COL_CPU, DT_LEFT | DT_VCENTER | DT_SINGLELINE);
    }
    y += PX(CD_HEAD_H);

    if (g_cSub[0])
    {
        CDText(g_cdf.dc, g_cfSmall, g_cSub, x0, y, W - 2 * PX(CD_PAD), PX(CD_SUB_H),
               RGB(132, 142, 158), DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS);
        y += PX(CD_SUB_H);
    }
    if (g_cCpu[0])
    {
        CDText(g_cdf.dc, g_cfSmall, g_cCpu, x0, y, W - 2 * PX(CD_PAD), PX(CD_SUB_H),
               RGB(132, 142, 158), DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS);
        y += PX(CD_SUB_H);
    }

    // 分隔线
    {
        HPEN pen = CreatePen(PS_SOLID, 1, RGB(46, 52, 64));
        HGDIOBJ op = SelectObject(g_cdf.dc, pen);
        MoveToEx(g_cdf.dc, x0, y + PX(4), NULL);
        LineTo(g_cdf.dc, x1, y + PX(4));
        SelectObject(g_cdf.dc, op);
        DeleteObject(pen);
    }
    y += PX(10);

    // 资源读数变化；不代表前台响应改善。
    if (gains > 0)
    {
        y += PX(2);
        CDText(g_cdf.dc, g_cfSmall, L"资源变化", x0, y, PX(120), PX(CD_SEC_H), RGB(150, 160, 176),
               DT_LEFT | DT_VCENTER | DT_SINGLELINE);
        CDText(g_cdf.dc, g_cfSmall, L"MB", x0, y, W - 2 * PX(CD_PAD) - PX(88), PX(CD_SEC_H), COL_DIM,
               DT_RIGHT | DT_VCENTER | DT_SINGLELINE);
        y += PX(CD_SEC_H);
        for (int i = 0; i < g_cRowsN; i++)
        {
            if (g_cRows[i].kind == CK_DROP) continue;
            COLORREF vc = RGB(150, 160, 176);
            CDText(g_cdf.dc, g_cfRow, g_cRows[i].label, x0, y, W - 2 * PX(CD_PAD) - PX(88) - PX(12), PX(CD_ROW_H),
                   RGB(214, 222, 234), DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS);
            CDText(g_cdf.dc, g_cfRow, g_cRows[i].val, x1 - PX(88), y, PX(88), PX(CD_ROW_H),
                   vc, DT_RIGHT | DT_VCENTER | DT_SINGLELINE);
            y += PX(CD_ROW_H);
        }
        y += PX(4);
    }

    // 回落段
    if (drops > 0)
    {
        y += PX(2);
        CDText(g_cdf.dc, g_cfSmall, L"回落", x0, y, PX(120), PX(CD_SEC_H), COL_DROP,
               DT_LEFT | DT_VCENTER | DT_SINGLELINE);
        CDText(g_cdf.dc, g_cfSmall, L"MB", x0, y, W - 2 * PX(CD_PAD) - PX(88), PX(CD_SEC_H), COL_DIM,
               DT_RIGHT | DT_VCENTER | DT_SINGLELINE);
        y += PX(CD_SEC_H);
        for (int i = 0; i < g_cRowsN; i++)
        {
            if (g_cRows[i].kind != CK_DROP) continue;
            CDText(g_cdf.dc, g_cfRow, g_cRows[i].label, x0, y, W - 2 * PX(CD_PAD) - PX(88) - PX(12), PX(CD_ROW_H),
                   RGB(206, 212, 224), DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS);
            CDText(g_cdf.dc, g_cfRow, g_cRows[i].val, x1 - PX(88), y, PX(88), PX(CD_ROW_H),
                   COL_DROP, DT_RIGHT | DT_VCENTER | DT_SINGLELINE);
            y += PX(CD_ROW_H);
        }
        y += PX(4);
    }

    if (g_cMute[0])
    {
        if (muteH > PX(30))
        {
            // 折两行：允许在两行内换行，不用省略号
            CDText(g_cdf.dc, g_cfSmall, g_cMute, x0, y + PX(2), W - 2 * PX(CD_PAD), muteH,
                   RGB(120, 128, 144), DT_LEFT | DT_TOP | DT_WORDBREAK);
        }
        else
        {
            CDText(g_cdf.dc, g_cfSmall, g_cMute, x0, y, W - 2 * PX(CD_PAD), muteH,
                   RGB(120, 128, 144), DT_LEFT | DT_VCENTER | DT_SINGLELINE);
        }
        y += muteH;
    }

    // 底部三个按钮（右对齐）：看日志 / 放行名单 / 知道了
    int bw = PX(92), bh = PX(32), bgap = PX(10);
    int by = B - PX(CD_PAD) - bh + PX(6);
    g_cdOkBtn.right = x1; g_cdOkBtn.left = x1 - bw; g_cdOkBtn.top = by; g_cdOkBtn.bottom = by + bh;
    g_cdPolBtn.right = g_cdOkBtn.left - bgap; g_cdPolBtn.left = g_cdPolBtn.right - bw;
    g_cdPolBtn.top = by; g_cdPolBtn.bottom = by + bh;
    g_cdLogBtn.right = g_cdPolBtn.left - bgap; g_cdLogBtn.left = g_cdLogBtn.right - bw;
    g_cdLogBtn.top = by; g_cdLogBtn.bottom = by + bh;

    struct { RECT* rc; const wchar_t* txt; bool primary; } btn[3] = {
        { &g_cdLogBtn, L"看日志", false }, { &g_cdPolBtn, L"放行名单", false }, { &g_cdOkBtn, L"知道了", true }
    };
    for (int i = 0; i < 3; i++)
    {
        RECT* r = btn[i].rc;
        HBRUSH br = CreateSolidBrush(btn[i].primary ? RGB(38, 44, 54) : RGB(28, 32, 39));
        HGDIOBJ ob = SelectObject(g_cdf.dc, br);
        HPEN pen = CreatePen(PS_SOLID, 1, btn[i].primary ? RGB(96, 108, 128) : RGB(58, 64, 78));
        HGDIOBJ op = SelectObject(g_cdf.dc, pen);
        RoundRect(g_cdf.dc, r->left, r->top, r->right, r->bottom, PX(10), PX(10));
        SelectObject(g_cdf.dc, op); SelectObject(g_cdf.dc, ob);
        DeleteObject(pen); DeleteObject(br);
        CDText(g_cdf.dc, g_cfBtnC, btn[i].txt, r->left, r->top, r->right - r->left, r->bottom - r->top,
               btn[i].primary ? COL_CPU : RGB(176, 186, 200), DT_CENTER | DT_VCENTER | DT_SINGLELINE);
    }

    cpDraw = GetTickCount();
    FrameFinish(&g_cdf, rad);
    cpFinish = GetTickCount();

    // 推到屏幕（右下角，避开任务栏）
    RECT wa; SystemParametersInfoW(SPI_GETWORKAREA, 0, &wa, 0);
    cpArea = GetTickCount();
    int px0 = wa.right - TW - PX(18);
    int py0 = wa.bottom - TH - PX(18);
    if (px0 < wa.left) px0 = wa.left;
    DWORD cpBlit = GetTickCount();
    FrameBlit(g_card, &g_cdf, px0, py0);
    DWORD cpDone = GetTickCount();
    g_cardDirty = CpuPressed();
    if (cpDone - cp0 >= 300)
        UiLog("slow cardpaint %lu ms（begin=%lu draw=%lu finish=%lu workarea=%lu blit=%lu pressed=%d）\n",
              (unsigned long)(cpDone - cp0), (unsigned long)(cpBegin - cp0),
              (unsigned long)(cpDraw - cpBegin), (unsigned long)(cpFinish - cpDraw),
              (unsigned long)(cpArea - cpFinish), (unsigned long)(cpDone - cpBlit), (int)CpuPressed());
    UiLog("card paint: %dx%d at %d,%d\n", TW, TH, px0, py0);
}

static void CardEnsure(void)
{
    if (g_card) return;
    g_card = CreateWindowExW(WS_EX_LAYERED | WS_EX_TOOLWINDOW | WS_EX_TOPMOST | WS_EX_NOACTIVATE,
                             CLS_CARD, L"NotchMonCard", WS_POPUP,
                             0, 0, 1, 1, NULL, NULL, GetModuleHandleW(NULL), NULL);
    if (!g_card) UiLog("card create failed\n");
}

// 预热（5.10.4）：分层窗口的第一次 UpdateLayeredWindow 不只是“拷一张图”，它要把这块表面建起来
// 交给 DWM。整机算满时这一步能吃掉几十秒（测到 27390 ms），而它正好落在“人刚点下优化”那一拍。
// 启动时先在隐藏状态下画一张占位卡，把表面建好；压力下卡片弹出时只需显示，不必再推第一帧。
static void CardWarm(void)
{
    if (!g_card) return;
    wcscpy_s(g_cTitleL, 32, L"本次优化");
    wcscpy_s(g_cTitleR, 48, L"准备中");
    wcsncpy_s(g_cMute, 180, L"机器正忙，先起卡；数字等压力落下去再刷", _TRUNCATE);
    g_cRowsN = 0;
    g_cDelta[0] = 0;
    CardPaint();          // 窗口还没显示，人看不见这一帧
    UiLog("card warm: surface ready\n");
}

// 读 optimize_progress.txt：prog|<阶段名>|<总秒>|<阶段开始的 unix 秒>
// 返回 true = 读到有效内容；ageSec 回传这个文件多少秒没更新（用来感知“脚本卡住了”）
static bool CardProgress(wchar_t* label, int cap, int* total, long long* rem, int* ageSec)
{
    HANDLE h = CreateFileW(PROGRESS_TXT, GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE,
                           NULL, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, NULL);
    if (h == INVALID_HANDLE_VALUE) return false;
    char buf[512]; DWORD n = 0;
    ReadFile(h, buf, sizeof(buf) - 1, &n, NULL);
    CloseHandle(h);
    if (n == 0) return false;
    buf[n] = 0;
    wchar_t wbuf[512];
    int wn = MultiByteToWideChar(CP_UTF8, 0, buf, (int)n, wbuf, 500);
    if (wn <= 0) return false;
    wbuf[wn] = 0;
    for (wchar_t* p = wbuf; *p; p++) if (*p == L'\r' || *p == L'\n') { *p = 0; break; }

    wchar_t* f[5] = { wbuf, NULL, NULL, NULL, NULL };
    int nf = 1;
    for (wchar_t* q = wbuf; *q && nf < 5; q++) if (*q == L'|') { *q = 0; f[nf++] = q + 1; }
    if (nf < 4 || wcscmp(f[0], L"prog")) return false;

    if (label && cap > 1) wcsncpy_s(label, cap, f[1], _TRUNCATE);
    int tot = _wtoi(f[2]);
    long long start = _wtoi64(f[3]);
    if (tot <= 0 || start <= 0) return false;
    if (total) *total = tot;
    if (rem) *rem = (long long)tot - ((long long)time(NULL) - start);
    if (ageSec)
    {
        *ageSec = 9999;
        WIN32_FILE_ATTRIBUTE_DATA fa;
        if (GetFileAttributesExW(PROGRESS_TXT, GetFileExInfoStandard, &fa))
        {
            FILETIME now; GetSystemTimeAsFileTime(&now);
            ULARGE_INTEGER a, b;
            a.LowPart = now.dwLowDateTime; a.HighPart = now.dwHighDateTime;
            b.LowPart = fa.ftLastWriteTime.dwLowDateTime; b.HighPart = fa.ftLastWriteTime.dwHighDateTime;
            *ageSec = (int)((a.QuadPart - b.QuadPart) / 10000000ULL);
        }
    }
    return true;
}

// 点下去先自己写一条进度：脚本是 powershell 起的，从 CreateProcess 到它真正开跑
// 中间有十几秒（进程启动 + 脚本加载），不先落一条，卡片开头只能显示“跑了几秒”的干等。
// start 固定成“点下去那一刻”：后面脚本换阶段只改标签，不重置起点，倒计时才会一路往下走。
static void CardWriteProg(const wchar_t* label, int sec, long long startUnix)
{
    char lb[64] = "";
    WideCharToMultiByte(CP_UTF8, 0, label, -1, lb, sizeof(lb) - 1, NULL, NULL);
    char buf[128];
    int n = snprintf(buf, sizeof(buf), "prog|%s|%d|%lld", lb, sec, startUnix);
    if (n <= 0) return;
    HANDLE f = CreateFileW(PROGRESS_TXT, GENERIC_WRITE, FILE_SHARE_READ, NULL,
                           CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, NULL);
    if (f == INVALID_HANDLE_VALUE) return;
    DWORD bw = 0;
    WriteFile(f, buf, (DWORD)n, &bw, NULL);
    CloseHandle(f);
}

// 整轮大概要多久：拿常驻采样历史的档数估——6 档以上约 1 分钟，3–5 档约 1 分半，没历史就要 2 分半
static int RunEstimateSec(void)
{
    int ticks = 0, age = 9999;
    WIN32_FILE_ATTRIBUTE_DATA fa;
    if (GetFileAttributesExW(IDLE_HIST_TXT, GetFileExInfoStandard, &fa))
    {
        FILETIME nowFt; GetSystemTimeAsFileTime(&nowFt);
        ULARGE_INTEGER a, b;
        a.LowPart = nowFt.dwLowDateTime; a.HighPart = nowFt.dwHighDateTime;
        b.LowPart = fa.ftLastWriteTime.dwLowDateTime; b.HighPart = fa.ftLastWriteTime.dwHighDateTime;
        age = (int)((a.QuadPart - b.QuadPart) / 10000000ULL);
        HANDLE f = CreateFileW(IDLE_HIST_TXT, GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE, NULL,
                               OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, NULL);
        if (f != INVALID_HANDLE_VALUE)
        {
            char buf[160]; DWORD n = 0;
            ReadFile(f, buf, sizeof(buf) - 1, &n, NULL);
            CloseHandle(f);
            buf[n] = 0;
            const char* t = strstr(buf, "ticks=");
            if (t) ticks = atoi(t + 6);
        }
    }
    if (age <= 30 && ticks >= 6) return 80;
    if (ticks >= 3) return 110;
    return 170;
}

// 进行中：把同一张卡片当成进度牌来用（不复用第二个窗口，避免两张卡叠在一起）
static void CardRunText(void)
{
    wchar_t label[40] = L"静观中";
    long long rem = 0;
    int age = 9999;
    // 5.10.3：进度由落盘线程读进缓存，这里只取内存副本（原来每秒开一次文件，慢盘上直接冻界面）
    NmProgInfo pi;
    ProgGet(&pi);
    bool hasProg = pi.ok;
    if (hasProg && pi.label[0]) { wcsncpy_s(label, 40, pi.label, _TRUNCATE); rem = pi.rem; age = pi.age; }

    DWORD el = 0;
    if (g_runStart) { DWORD now = GetTickCount(); el = (now > g_runStart) ? (now - g_runStart) / 1000 : 0; }

    wcscpy_s(g_cTitleL, 32, L"优化进行中");
    wcsncpy_s(g_cTitleR, 48, label, _TRUNCATE);

    if (hasProg)
    {
        int r = rem > 0 ? (int)rem : 0;
        swprintf_s(g_cHead, 80, L"剩 %d:%02d", r / 60, r % 60);
        if (age > 20)
            swprintf_s(g_cSub, 120, L"%ls · 脚本已 %d 秒没更新进度，可能卡住了", label, age);
        else if (rem <= 0)
            swprintf_s(g_cSub, 120, L"%ls · 收尾中，马上出结果", label);
        else
            swprintf_s(g_cSub, 120, L"%ls · 预计还要 %d 秒", label, r);
    }
    else
    {
        swprintf_s(g_cHead, 80, L"%lu:%02lu", (unsigned long)(el / 60), (unsigned long)(el % 60));
        wcsncpy_s(g_cSub, 120, L"正在静观 · 出结果后这张卡自动换成结论卡", _TRUNCATE);
    }
    wcsncpy_s(g_cMute, 180, L"任务没结束前这张卡不会自己消失", _TRUNCATE);
    g_cDelta[0] = 0;
    g_cRowsN = 0;
    g_cCpu[0] = 0;
    g_cDeltaKind = 1;
}

static void CardShowRun(void)
{
    // 分段探针（5.10.4）：这一整块在 8 核满载 + 点击那一拍实测吃掉 27390 ms
    // （ui.log: slow optimize 28766 … card=27390，随后 Responding 连 4 秒 False）。
    // 卡是点下去后的第一个反馈，它压在界面线程上，就是把“点了没反应”直接演给人看。
    DWORD c0 = GetTickCount(), ce = 0, cr = 0, cp = 0, cs = 0, cw = 0, ct = 0;
    CardEnsure();
    ce = GetTickCount() - c0;
    if (!g_card) return;
    g_cardMode = 1;
    g_runStartUnix = (long long)time(NULL);
    // 5.10.3：整轮时长用落盘线程每 60 秒刷新一次的缓存，进度只摆内存一份，
    // 真正写 optimize_progress.txt 交给落盘线程——点击这一路径上不再有任何文件操作。
    g_runTotal = ProgEstGet();
    ProgSet(L"准备中", g_runTotal, g_runStartUnix);          // 先把整轮总时长摆出来，之后只换阶段名，不重开倒计时
    IoSeedProg(L"准备中", g_runTotal, g_runStartUnix);
    DWORD c1 = GetTickCount();
    CardRunText();
    cr = GetTickCount() - c1;
    c1 = GetTickCount();
    CardPaint();
    cp = GetTickCount() - c1;
    c1 = GetTickCount();
    ShowWindow(g_card, SW_SHOWNOACTIVATE);
    cs = GetTickCount() - c1;
    // 这里原来还有一句 SetWindowPos(HWND_TOPMOST | SWP_SHOWWINDOW)。卡在建窗时已经是
    // WS_EX_TOPMOST + WS_EX_NOACTIVATE，这句只是再走一遍 z 序：同一件事做两次，
    // 其中一次还要在整机算满时排进窗口管理器的队伍。去掉它，卡只留“画 + 显示”。
    cw = 0;
    c1 = GetTickCount();
    SetTimer(g_card, 9, 1000, NULL);
    ct = GetTickCount() - c1;
    UiLog("card run: shown\n");
    DWORD ca = GetTickCount() - c0;
    if (ca >= 200)
        UiLog("slow cardrun %lu ms（ensure=%lu text=%lu paint=%lu show=%lu setpos=%lu timer=%lu）\n",
              (unsigned long)ca, (unsigned long)ce, (unsigned long)cr, (unsigned long)cp,
              (unsigned long)cs, (unsigned long)cw, (unsigned long)ct);
}

static void CardShow(void)
{
    // 分段探针（5.10.4）：实测整机算满时这一段整块吃掉 27390 ms（ui.log: slow optimize … card=27390），
    // 结果卡正是压死界面的那一句。分段之后再没有“猜”的余地。
    DWORD c0 = GetTickCount(), ce = 0, cp = 0, cs = 0, cw = 0, ct = 0;
    CardEnsure();
    ce = GetTickCount() - c0;
    if (!g_card) return;
    if (!g_cHead[0])
    {
        // 解析出 0 行又没有标题，弹出来就是一张空卡；宁可日志留痕，不给人看白板
        UiLog("card show skipped: head empty rows=%d\n", g_cRowsN);
        return;
    }
    g_cardMode = 0;
    wcscpy_s(g_cTitleL, 32, L"本次优化");
    {
        wchar_t tbuf[48];
        swprintf_s(tbuf, 48, L"%ls 优化完成", g_cTime);
        wcsncpy_s(g_cTitleR, 48, tbuf, _TRUNCATE);
    }
    g_cdLeft = 20;
    g_cdTicks = 0;
    g_cdHover = false;
    DWORD c1 = GetTickCount();
    CardPaint();
    cp = GetTickCount() - c1;
    c1 = GetTickCount();
    ShowWindow(g_card, SW_SHOWNOACTIVATE);
    cs = GetTickCount() - c1;
    // 同 CardShowRun：建窗时已是 WS_EX_TOPMOST，这里不再重复一次 z 序调用
    cw = 0;
    c1 = GetTickCount();
    SetTimer(g_card, 9, 1000, NULL);
    ct = GetTickCount() - c1;
    UiLog("card show: rows=%d head=%ls\n", g_cRowsN, g_cHead);
    DWORD ca = GetTickCount() - c0;
    if (ca >= 200)
        UiLog("slow cardopen %lu ms（ensure=%lu paint=%lu show=%lu setpos=%lu timer=%lu）\n",
              (unsigned long)ca, (unsigned long)ce, (unsigned long)cp, (unsigned long)cs,
              (unsigned long)cw, (unsigned long)ct);

    // 给脚本一个“卡片确实画出来了”的回执，脚本据此决定还要不要弹文本框。
    // 5.10.3：写盘挪给落盘线程——这张卡常在"机器最难受"的时刻弹出来，不该在界面线程上再赌一次慢盘
    IoAckCard();
}

// ==================== 只读卡顿归因（点「优化」药丸/托盘/热键/面板同一条路） ====================
// 不启子进程、不弹控制台、不写文件、不清理；采样在后台线程（2 秒），界面只画卡片。
static DWORD WINAPI DiagFastThread(LPVOID)
{
    DWORD t0 = GetTickCount();
    nmdiag::Result r;
    bool ok = nmdiag::Sample(&r, 2000, 2);
    if (ok)
    {
        AcquireSRWLockExclusive(&g_diagLock);
        g_diagRes = r;
        InterlockedExchange(&g_diagHave, 1);
        ReleaseSRWLockExclusive(&g_diagLock);
    }
    DWORD ms = GetTickCount() - t0;
    InterlockedExchange(&g_fastBusy, 0);
    if (ok)
        UiLog("diag lane: ok=1 verdict=%ls culprit=%ls sample_ms=%d total_ms=%lu\n",
              r.code, r.culprit[0] ? r.culprit : L"-", r.sampleMs, (unsigned long)ms);
    else
        UiLog("diag lane: ok=0 total_ms=%lu\n", (unsigned long)ms);
    if (g_msg) PostMessageW(g_msg, WM_NM_DIAG, ok ? 1 : 0, 0);
    return 0;
}

static void DiagShowRunning(void)
{
    CardEnsure();
    if (!g_card) return;
    g_cardMode = CARD_MODE_DIAG;
    g_cdLeft = 15; g_cdTicks = 0; g_cdHover = false; g_cdWaitLeave = false;
    CardPaint();
    ShowWindow(g_card, SW_SHOWNOACTIVATE);
    SetTimer(g_card, 9, 1000, NULL);
    UiLog("diag card: running (have=%ld)\n", (long)g_diagHave);
}

static void DiagCardShow(bool ok)
{
    CardEnsure();
    if (!g_card) return;
    InterlockedExchange(&g_diagRunning, 0);
    if (!ok && !g_diagHave)
    {
        UiLog("diag card: sample failed, no previous data\n");
        PanToast(L"这次没采到进程数据，稍后再点一下");
        return;
    }
    g_cardMode = CARD_MODE_DIAG;
    g_cdLeft = 15; g_cdTicks = 0; g_cdHover = false; g_cdWaitLeave = false;
    CardPaint();
    ShowWindow(g_card, SW_SHOWNOACTIVATE);
    SetTimer(g_card, 9, 1000, NULL);
    if (ok)
        UiLog("diag card: shown verdict=%ls culprit=%ls sample_ms=%d\n",
              g_diagRes.code, g_diagRes.culprit[0] ? g_diagRes.culprit : L"-", g_diagRes.sampleMs);
    else
        UiLog("diag card: sample failed, showing previous data\n");
}

static int DoDiagRun(void)
{
    if (ShuttingDown()) return 0;
    if (InterlockedCompareExchange(&g_fastBusy, 1, 0) != 0)
    {
        // 正在采样：立刻把上一轮结果/采样中卡片亮出来，不让用户干等
        UiLog("diag lane busy -> show card\n");
        if (g_diagHave) DiagCardShow(true);
        else DiagShowRunning();
        return 0;
    }
    if (ShuttingDown()) { InterlockedExchange(&g_fastBusy, 0); return 0; }
    InterlockedExchange(&g_diagRunning, 1);
    DiagShowRunning();
    if (g_thFast) { CloseHandle(g_thFast); g_thFast = NULL; }
    g_thFast = CreateThread(NULL, 256 * 1024, DiagFastThread, NULL, 0, NULL);
    if (!g_thFast)
    {
        InterlockedExchange(&g_diagRunning, 0);
        InterlockedExchange(&g_fastBusy, 0);
        UiLog("diag lane: thread failed %lu\n", GetLastError());
        PanToast(L"诊断线程起不来，稍后再试");
        return 0;
    }
    return 1;
}

// 每 1 秒看一次结果文件 —— 由落盘线程执行。时间戳变新就把原文读进内存，再叫界面去解析、弹卡。
// 界面线程不再自己做这个 stat + 读文件：这里慢几秒只让卡片晚一点出现，条子和面板照常转。
static void CardPollIo(void)
{
    static bool seeded = false;
    static FILETIME seen = { 0, 0 };
    WIN32_FILE_ATTRIBUTE_DATA fa;
    if (!GetFileAttributesExW(RESULT_TXT, GetFileExInfoStandard, &fa)) return;

    if (!seeded)
    {
        seeded = true;
        seen = fa.ftLastWriteTime;
        // 启动时看到的是「本进程启动之前写的旧结果」才当已消费；本进程启动后新写出来的照常弹。
        // 早先这里无条件 return，把「本轮第一份结果」吞掉了，界面永远不回执。
        FILETIME ct, et, kt, ut;
        if (GetProcessTimes(GetCurrentProcess(), &ct, &et, &kt, &ut) &&
            CompareFileTime(&fa.ftLastWriteTime, &ct) < 0) return;
    }
    else
    {
        if (CompareFileTime(&fa.ftLastWriteTime, &seen) <= 0) return;
        seen = fa.ftLastWriteTime;
    }

    char buf[20480];
    HANDLE h = CreateFileW(RESULT_TXT, GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE,
                           NULL, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, NULL);
    if (h == INVALID_HANDLE_VALUE) return;
    DWORD n = 0;
    ReadFile(h, buf, sizeof(buf) - 1, &n, NULL);
    CloseHandle(h);
    if (n == 0) return;
    EnterCriticalSection(IoCs());
    memcpy(g_resBuf, buf, n);
    g_resLen = n;
    LeaveCriticalSection(IoCs());
    if (g_note) PostMessageW(g_note, WM_NM_CARDIO, 0, 0);
}

// ==================== 快车道：在这只常驻进程里直接清 ====================
// 为什么不再新起 PowerShell：实测计划任务从点击到脚本写出第一行要 28–109 秒
//（未签名脚本每次被扫 + 内存被打空时整机在换页），那段时间跟脚本写得快慢无关，
// 所以再抠脚本也抠不出这几分钟。这只进程本来就在跑，清待机、收工作集都是几毫秒的
// 系统调用，加起来几百毫秒就能出结果——这才是“点了立刻有东西”。
#define NM_SYS_MEM_LIST   80
// 清待机有两条档，区别只在“放掉哪一层待机”，不在清多少：
//   5 = 只放 0/1 级（低优先级）待机 —— 正在被读的文件缓存那层（2 级以上）留着，
//       清完不会触发整片重读盘，代价是可清量小、有时不足 300 MB 就不动手；
//   4 = 连正常优先级一起放 —— 把所有待机（含热文件缓存）交出去，实测一次阻塞 85 秒
//       （22:38:09 → 22:39:34），且清完必然重读盘。
// R6–R8 的动作路径一直写的是 4：R8 夜间 30 轮 180 个动作槽全部走 4，硬缺页判据 d 30 轮
// 0 次达标（最高 4/6，均值 2.57/6）。这条负结果的因果到此为止一直没被隔离验证过——
// 4 把热缓存一起丢了，重读盘是必然的，跟“清了有没有用”根本不是同一个问题。
// 故默认改 5；4 降级为救急档，只在显式配置 + 清完低优先级仍低于 800 MB 时才允许（见 OptFastThread）。
#define NM_PURGE_STANDBY_LOW   5
#define NM_PURGE_STANDBY_ALL   4

typedef long (WINAPI* PFN_NtSetSysInfo)(int, void*, unsigned long);
typedef BOOL (WINAPI* PFN_EmptyWs)(HANDLE);

static int OptFreeMB(void)
{
    MEMORYSTATUSEX ms; SecureZeroMemory(&ms, sizeof(ms));
    ms.dwLength = sizeof(ms);
    if (!GlobalMemoryStatusEx(&ms)) return 0;
    return (int)(ms.ullAvailPhys / (1024 * 1024));
}

// 已提交 / 提交上限（%）。0 = 取不到。
// 为什么加这条：可用物理内存高不代表不缺内存——提交量贴着上限时，任何一次分配都可能触发
// 系统自己去腾（页文件回写、压缩），那时候清低优先级待机是真的有用；反之可用量只是一时高，
// 清了纯属白清。两条合起来判“内存到底紧不紧”。
static int CommitUsedPct(void)
{
    PERFORMANCE_INFORMATION pi; ZeroMemory(&pi, sizeof(pi));
    if (!GetPerformanceInfo(&pi, sizeof(pi)) || !pi.CommitLimit) return 0;
    unsigned long long used = (unsigned long long)pi.CommitTotal * 100ull;
    return (int)(used / (unsigned long long)pi.CommitLimit);
}

static volatile LONG g_elevatedOn = 0;
static bool OptElevated(void)
{
    return InterlockedCompareExchange(&g_elevatedOn, 0, 0) != 0;
}
static void OptElevatedRefresh(void)
{
    // 进程令牌提权状态在整个进程生命周期内不变；原先采样线程每秒 OpenProcessToken +
    // GetTokenInformation 各一次，结果恒定，属于重复内核查询。改为首拍即采、之后 30 秒
    // 复采一次；发布面 g_elevatedOn 的口径不变（消费方只读这份缓存）。
    static DWORD s_at = 0;
    DWORD now = GetTickCount();
    if (s_at && now - s_at < 30000) return;
    s_at = now;
    HANDLE tok = NULL;
    bool r = false;
    if (OpenProcessToken(GetCurrentProcess(), TOKEN_QUERY, &tok))
    {
        TOKEN_ELEVATION te; SecureZeroMemory(&te, sizeof(te));
        DWORD got = 0;
        if (GetTokenInformation(tok, TokenElevation, &te, sizeof(te), &got)) r = (te.TokenIsElevated != 0);
        CloseHandle(tok);
    }
    InterlockedExchange(&g_elevatedOn, r ? 1 : 0);
}

static bool OptPriv(const wchar_t* nm)
{
    HANDLE tok = NULL;
    if (!OpenProcessToken(GetCurrentProcess(), TOKEN_ADJUST_PRIVILEGES | TOKEN_QUERY, &tok)) return false;
    LUID luid;
    bool ok = false;
    if (LookupPrivilegeValueW(NULL, nm, &luid))
    {
        TOKEN_PRIVILEGES tp; SecureZeroMemory(&tp, sizeof(tp));
        tp.PrivilegeCount = 1;
        tp.Privileges[0].Luid = luid;
        tp.Privileges[0].Attributes = SE_PRIVILEGE_ENABLED;
        SetLastError(0);
        if (AdjustTokenPrivileges(tok, FALSE, &tp, sizeof(tp), NULL, NULL) &&
            GetLastError() != ERROR_NOT_ALL_ASSIGNED) ok = true;
    }
    CloseHandle(tok);
    return ok;
}

// 清待机列表：一个系统调用，放掉的是“压在内存里但没人要的页”，不关任何程序。
// 要 SeProfileSingleProcessPrivilege（管理员），提权版本才有。返回清出来的 MB。
static int OptPurgeStandby(int cmd, int* denied)
{
    if (denied) *denied = 0;
    HMODULE nt = GetModuleHandleW(L"ntdll.dll");
    if (!nt) nt = LoadLibraryW(L"ntdll.dll");
    if (!nt) return 0;
    PFN_NtSetSysInfo fn = (PFN_NtSetSysInfo)(void*)GetProcAddress(nt, "NtSetSystemInformation");
    if (!fn) return 0;
    if (!OptPriv(L"SeProfileSingleProcessPrivilege"))
    {
        if (denied) *denied = 1;
        return 0;
    }
    // 计量口径（R9 修正）：清掉多少 = 低优先级待机的前后差。
    // 以前用 avail 差（OptFreeMB 前后），但待机页本来就计入 avail —— 清掉只是把页从
    // 待机列表挪进空闲列表，总量不变，所以 avail 差恒为 0：R8 三十轮里满屏的 purge=0
    // 不是“没清”，是“量错了”（那时的 V 判据靠 purge_ms 才没被带偏）。
    // 现采不用 g_led：那是采样线程 1 Hz 发布的缓存，清一次只要几百毫秒，前后读到的是同一份。
    int before = StandbyLowMBFresh();
    if (before < 0) before = StandbyLowMB();
    long st = fn(NM_SYS_MEM_LIST, &cmd, (unsigned long)sizeof(cmd));
    int after = StandbyLowMBFresh();
    if (st != 0)
    {
        UiLog("purge cmd=%d ntstatus=0x%08lX\n", cmd, (unsigned long)st);
        if (denied && (unsigned long)st == 0xC0000061UL) *denied = 1;
        return 0;
    }
    if (after < 0) return 0;
    int got = before - after;
    UiLog("purge cmd=%d sb_low %d->%d MB got=%d\n", cmd, before, after, got > 0 ? got : 0);
    return got > 0 ? got : 0;
}

// 这些碰不得：给它们收页会让系统自己换页，反而更卡
static bool OptBlocked(const wchar_t* leaf)
{
    static const wchar_t* k[] = {
        L"System", L"Registry", L"MemCompression", L"vmmem",
        L"MsMpEng.exe", L"NisSrv.exe", L"NotchMon.exe", L"NotchMonSens.exe",
        L"audiodg.exe", L"dwm.exe", L"csrss.exe", L"lsass.exe", L"services.exe",
        L"smss.exe", L"wininit.exe", L"sihost.exe", L"fontdrvhost.exe",
        L"WmiPrvSE.exe", L"SecurityHealthService.exe", L"SearchIndexer.exe", NULL
    };
    for (int i = 0; k[i]; i++) if (lstrcmpiW(leaf, k[i]) == 0) return true;
    return false;
}

// 收工作集：让进程把“暂时用不到的页”交回系统。不杀进程、不丢数据，用到时再换回来。
static bool OptTrim(DWORD pid)
{
    static PFN_EmptyWs fn = NULL;
    static bool tried = false;
    if (!tried)
    {
        tried = true;
        fn = (PFN_EmptyWs)(void*)GetProcAddress(GetModuleHandleW(L"kernel32.dll"), "K32EmptyWorkingSet");
        if (!fn)
        {
            HMODULE ps = LoadLibraryW(L"psapi.dll");
            if (ps) fn = (PFN_EmptyWs)(void*)GetProcAddress(ps, "EmptyWorkingSet");
        }
        if (!fn) UiLog("empty working set api missing\n");
    }
    if (!fn) return false;
    HANDLE p = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION | PROCESS_SET_QUOTA, FALSE, pid);
    if (!p) { UiLog("trim: openpid %lu failed %lu\n", (unsigned long)pid, GetLastError()); return false; }
    BOOL ok = fn(p);
    CloseHandle(p);
    return ok != FALSE;
}

// 结果卡文件：格式跟脚本写的一模一样（time/head/delta/sub/gain/mute），界面直接照着画
// skipKind（R9 新增，带默认值，旧调用点不用改）：0=这一轮真做了动作 1=内存不紧没做 2=CPU 忙没清待机
static void OptWriteResult(int f0, int f1, int f2, int purgeMB, int trims, int denied, bool elevated,
                           bool pressure, bool paused, DWORD ms, int skipKind = 0, int purgeCmd = 0, int commitPct = 0)
{
    (void)elevated;                       // 结果卡不再按权限分支：这一栏留着只为调用点语义不变
    (void)purgeCmd;
    char buf[1100];
    int n = 0;
#define APP(...) do { int _r = snprintf(buf + n, sizeof(buf) - (size_t)n, __VA_ARGS__); if (_r > 0) n += _r; if (n > (int)sizeof(buf) - 2) n = (int)sizeof(buf) - 2; } while (0)

    SYSTEMTIME st; GetLocalTime(&st);
    int end = f2 > 0 ? f2 : (f1 > 0 ? f1 : f0);
    int gain = end - f0;

    APP("time|%02d:%02d\r\n", st.wHour, st.wMinute);
    if (!denied && purgeMB <= 0 && trims <= 0)
    {
        APP("head|可用 %.2f GB\r\n", end / 1024.0);
        if (paused)      APP("delta|—|n\r\n");
        else if (gain >= 0) APP("delta|+%d MB|g\r\n", gain);
        else           APP("delta|%d MB|d\r\n", gain);
    }
    else
    {
        APP("head|%.2f → %.2f GB\r\n", f0 / 1024.0, end / 1024.0);
        if (paused)      APP("delta|—|n\r\n");
        else if (gain >= 0) APP("delta|+%d MB|g\r\n", gain);
        else           APP("delta|%d MB|d\r\n", gain);
    }

    if (denied)
        APP("sub|在常驻进程里直接动手，没起 PowerShell：%lu 毫秒出结果；但这只进程没有管理员权限，待机列表清不了\r\n", (unsigned long)ms);
    else if (paused)
        APP("sub|内存回收与深度扫描已暂时暂停。本轮只读取状态；前后变化含系统并发分配，不作为优化收益。\r\n");
    else if (skipKind == 1)
        APP("sub|内存不紧（可用 %d MB，提交 %d%%），这一轮什么都没动：清待机只在内存真的不够时才划算。%lu 毫秒\r\n",
            f0, commitPct, (unsigned long)ms);
    else if (skipKind == 2)
        APP("sub|CPU 正忙（%.0f%%），这一轮不清待机——清了也会被重读盘拖住。%lu 毫秒\r\n",
            g_cpuEma, (unsigned long)ms);
    else if (pressure)
        APP("sub|检测到 CPU 繁忙或可用内存低于 2.5 GB，本轮未清理；前后变化包含系统并发分配，不作为优化收益。%lu 毫秒\r\n", (unsigned long)ms);
    else if (purgeMB <= 0 && trims <= 0)
        APP("sub|低优先级待机不足 300 MB（可用 %d MB），没东西可清，这一轮什么都没动\r\n", f0);
    else
        APP("sub|动作完成，用时 %lu 毫秒；内存读数变化已记录，前台响应效果未知。\r\n", (unsigned long)ms);

    if (purgeMB > 0) APP("gain|%d|清掉低优先级待机（热文件缓存那层留着）\r\n", purgeMB);
    if (trims > 0)
    {
        int t = gain - purgeMB;
        APP("gain|%d|收工作集 %d 个（可用量净变化）\r\n", t, trims);
    }
    APP("mute|回收动作暂停；请以系统恢复和前台响应为准，等待进一步验证。\r\n");
#undef APP

    FILE* f = _wfopen(RESULT_TXT, L"wb");
    if (!f) { UiLog("fast lane: result write failed\n"); return; }
    fwrite(buf, 1, (size_t)n, f);
    fclose(f);
}

static DWORD WINAPI OptFastThread(LPVOID)
{
    DWORD t0 = GetTickCount();
    int f0 = OptFreeMB();
    if (!g_memoryActionsEnabled)
    {
        int f1 = OptFreeMB(), f2 = OptFreeMB();
        DWORD ms = GetTickCount() - t0;
        OptWriteResult(f0, f1, f2, 0, 0, 0, OptElevated(), false, true, ms);
        UiLog("fast lane: read-only pause f0=%d f1=%d f2=%d ms=%lu\n",
              f0, f1, f2, (unsigned long)ms);
        InterlockedExchange(&g_fastBusy, 0);
        return 0;
    }
    long long now = (long long)time(NULL);
    g_optBaseMB = f0;                            // 动作账基线（快车道这条路径也要落账）
    OptBaseSnap();
    ExpActBegin("clean", "fast", f0, g_optBaseSb, g_optBaseFz, ScenTag());
    RespWireBegin("fast", ScenTag());   // 响应通道锚点 + DWM 时钟快照（动作开始同点）

    CardWriteProg(L"清待机", 5, now);
    int denied = 0;
    bool elevated = OptElevated();
    // ================= 触发判据（R9 修正：从“CPU 压力”改成“内存压力”） =================
    // 清待机解决的是“内存不够”，不是“CPU 忙”。旧闸门是 `cpuPressed || avail < 2560`，两头都拧着：
    //   ① 内存真的紧、CPU 却安静时它不拦（该拦的是内存这一头）；
    //   ② 内存完全不紧时它照样放行去清——R8 夜间 30 轮就是这样：16 GB 的机器整夜可用 6.3–7.9 GB
    //      （44% 空闲，最低 3.4 GB），180 个动作槽照清不误，收益自然为零，重读盘的代价却全额付了。
    // 新判据：低优先级待机 ≥300 MB（有料可清）且（可用 <1200 MB 或提交量 ≥85% 上限）才动作；
    // CPU 忙不清待机（一次同步内核调用在 CPU 满载时会拖几十秒），但允许继续按配额收工作集。
    bool  cpuPressed = CpuPressed();
    int   sbLowMB    = StandbyLowMB();
    int   commitPct  = CommitUsedPct();
    bool  memTight   = (f0 < 1200) || (commitPct >= 85);
    // 实验实例（NM_TEST_RIG，只在隔离构建里开）放宽“内存紧”这一条：本机整夜没有内存压力，
    // 按产品判据 30 轮会一个动作都不做，配对实验拿不到任何 d 数据。放宽的只有这一条门槛，
    // 判据 V/a/b/c/c′/d 与“单轮 6 对全过”一字不动；每次动作都把真实的 avail/commit 记进 ui.log，
    // 好让报告能同时回答“cmd 5 行不行”和“这台机器上产品判据会不会真的触发”。
    bool  rig        = RigOverride();
    if (rig) memTight = true;
    bool  actPurge   = memTight && (sbLowMB >= 300) && !cpuPressed;
    int   skipKind   = 0;                        // 0=动作 1=没内存压力 2=CPU 忙（有料但不清）
    if (memTight && !actPurge && sbLowMB >= 300) skipKind = 2;

    int purgeMB = 0, purgeAllMB = 0;
    DWORD purgeT0 = GetTickCount(), purgeMs = 0;
    if (actPurge)
    {
        purgeMB = OptPurgeStandby(NM_PURGE_STANDBY_LOW, &denied);
        // 救急档 cmd 4（连热文件缓存一起清）：默认关闭。只有 ini [guard] purge_all=1、
        // 且清完低优先级之后可用量仍低于 800 MB 才允许——它一次能阻塞几十秒，清完必然重读盘。
        if (purgeMB > 0 && IniGet(L"guard", L"purge_all", 0) == 1 && OptFreeMB() < 800)
        {
            purgeAllMB = OptPurgeStandby(NM_PURGE_STANDBY_ALL, &denied);
            UiLog("fast lane: emergency cmd4 purge_all=%d MB (avail still < 800)\n", purgeAllMB);
            if (purgeAllMB > 0) purgeMB += purgeAllMB;
        }
        purgeMs = GetTickCount() - purgeT0;
    }
    else if (!memTight)
        UiLog("fast lane: no memory pressure (avail=%d MB commit=%d%% sb_low=%d MB) -> no purge\n",
              f0, commitPct, sbLowMB);
    else if (cpuPressed)
        UiLog("fast lane: cpu busy (ema=%.0f) -> no purge (avail=%d MB commit=%d%% sb_low=%d MB)\n",
              g_cpuEma, f0, commitPct, sbLowMB);
    int f1 = OptFreeMB();

    int trims = 0, cand = 0;
    // 动作期间可用量继续跌入压力区时，也拒绝对任何进程执行工作集裁剪。
    bool outPressure = OptPressureGate(CpuPressed(), f1);
    if (outPressure)
        UiLog("fast lane: pressure skip purge/trims (cpu=%.0f f0=%d f1=%d)\n", g_cpuEma, f0, f1);
    if (memTight && !outPressure && OptFreeMB() < 2560)   // 清完已经够用，就别再去动别人的页
    {
        CardWriteProg(L"收工作集", 8, now);
        DWORD fgPid = 0;
        HWND fg = GetForegroundWindow();
        if (fg) GetWindowThreadProcessId(fg, &fgPid);

        // 配额（纲领 §8 M2）：一轮最多交出去 min(25% 待机, 512 MB)，下限 64 MB。
        // SystemMemoryListInformation 只能"清整层待机"，没法按 MB 清；所以配额只施加在收页上，
        // 清待机靠"只清 0 级 + 待机不足 300 MB 不动手"来限定 —— 这是能力边界，不假装能精确控量。
        int budget = sbLowMB / 4;
        if (budget > 512) budget = 512;
        if (budget < 64) budget = 64;
        int spent = 0;

        // 从大到小分三档挑：大的收页收益最大，先动它们；小的一次性最多 12 个，别把时间耗在碎块上
        static const int kMinWs[3] = { 256, 96, 32 };
        static IdleEnt snap[600];                    // 本地快照：后面的 OptTrim 是慢系统调用，不能边读边变
        int sn = IdleSnap(snap, 600);
        for (int pass = 0; pass < 3 && trims < 12; pass++)
        {
            for (int i = 0; i < sn && trims < 12; i++)
            {
                IdleEnt& e = snap[i];
                if (e.wsMB < kMinWs[pass]) continue;
                if (pass > 0 && e.wsMB >= kMinWs[pass - 1]) continue;   // 上一档已经处理过的别再碰
                if (!e.seen) continue;               // 最新一档里没有了：pid 可能已被回收，绝不能碰
                if (e.ticksSeen < 2) continue;       // 刚冒出来的，还没观察够
                if (e.pid == GetCurrentProcessId()) continue;
                if (e.pid == fgPid) continue;        // 正在用的那个窗口的主人，不碰
                if (OptBlocked(e.name)) continue;
                // 有可见窗口的也可以收页，但要更久没动：40 秒（最后 4 档）没碰过才动
                if (e.actMask & (e.wins > 0 ? 0xF : 0x7)) continue;
                if (e.ageSec < (e.wins > 0 ? 120 : 30)) continue;
                if (spent > 0 && spent + e.wsMB > budget) continue;     // 配额用完了，剩下的留给下一轮
                cand++;
                if (OptTrim(e.pid)) { trims++; spent += e.wsMB; }
            }
        }
        UiLog("fast lane: trim candidates=%d done=%d spent=%d/%d MB\n", cand, trims, spent, budget);
    }
    else if (memTight && !outPressure) UiLog("fast lane: trims skipped (free already enough)\n");

    int f2 = OptFreeMB();
    DWORD ms = GetTickCount() - t0;

    {
        int fzNow = OptFzNow();
        int d = (g_optBaseFz >= 0 && fzNow >= 0) ? (fzNow - g_optBaseFz) : (f2 - f0);
        // mb 是动作结束瞬时 FZ 增量；ok 等 75 秒窗硬缺页回填后联合判定，不能在这里提前记成功。
        ExpActEnd(denied > 0 ? 0 : -1, d);
        ExpActFinalize();
        RespWireSettle("fast", ScenTag(), g_response.last);   // 动作结算同点：D3 合成帧判定 + 回填/存证
        g_optBaseMB = -1;
    }

    OptWriteResult(f0, f1, f2, purgeMB, trims, denied, elevated,
                   skipKind != 0, false, ms, skipKind, actPurge ? NM_PURGE_STANDBY_LOW : 0, commitPct);
    // 这一行是配对分析脚本的解析口（analyze-gate-pair-g3-*.py 的正则锚定
    // "f0= f1= f2= purge= trims= ms= purge_ms= elev= pressure=" 这段前缀）：
    // 老字段一个都不能删、顺序不能变，新信息一律追加在末尾。
    UiLog("fast lane: f0=%d f1=%d f2=%d purge=%d trims=%d ms=%lu purge_ms=%lu elev=%d pressure=%d"
          " skip=%d cmd=%d mem_tight=%d cpu_pressed=%d commit=%d%% sb_low=%d rig=%d\n",
          f0, f1, f2, purgeMB, trims, (unsigned long)ms, (unsigned long)purgeMs, (int)elevated,
          (int)(skipKind != 0), skipKind, actPurge ? NM_PURGE_STANDBY_LOW : 0,
          (int)memTight, (int)cpuPressed, commitPct, sbLowMB, (int)rig);

    InterlockedExchange(&g_fastBusy, 0);
    return 0;
}

static int DoOptimizeFast(void)
{
    if (ShuttingDown() || (g_thFast && WaitForSingleObject(g_thFast, 0) != WAIT_OBJECT_0))
    { InterlockedExchange(&g_fastBusy, 0); return 0; }
    if (g_thFast) { CloseHandle(g_thFast); g_thFast = NULL; }
    g_thFast = CreateThread(NULL, 256 * 1024, OptFastThread, NULL, 0, NULL);
    if (!g_thFast)
    {
        UiLog("fast lane: thread failed %lu\n", GetLastError());
        InterlockedExchange(&g_fastBusy, 0);
    }
    return g_thFast ? 1 : 0;
}

// 静默跑一条命令（schtasks /run 之类），不弹黑框
static void RunHidden(const wchar_t* cmd)
{
    STARTUPINFOW si; ZeroMemory(&si, sizeof(si));
    si.cb = sizeof(si);
    si.dwFlags = STARTF_USESHOWWINDOW;
    si.wShowWindow = SW_HIDE;
    PROCESS_INFORMATION pi; ZeroMemory(&pi, sizeof(pi));
    wchar_t buf[600];
    wcsncpy_s(buf, 600, cmd, _TRUNCATE);
    if (CreateProcessW(NULL, buf, NULL, NULL, FALSE, CREATE_NO_WINDOW,
                       NULL, g_root, &si, &pi))
    {
        CloseHandle(pi.hThread);
        CloseHandle(pi.hProcess);
        UiLog("run: %ls\n", cmd);
    }
    else UiLog("run failed: %ls err=%lu\n", cmd, GetLastError());
}

// 状态一览：托盘菜单里点一下就看，不用去翻日志文件
static LRESULT CALLBACK CardProc(HWND h, UINT m, WPARAM w, LPARAM l)
{
    switch (m)
    {
    case WM_TIMER:
        if (w == 9)
        {
            if (g_cardMode == 1) { CardRunText(); CardPaint(); return 0; }   // 进行中：每秒刷倒计时，永不自动收
            if (g_cardDirty && !CpuPressed()) CardPaint();                  // 结果卡恢复后也补帧
            g_cdTicks++;
            if (g_cdTicks >= 45) { KillTimer(h, 9); ShowWindow(h, SW_HIDE); return 0; }   // 40 秒硬上限
            if (g_cdHover) return 0;                 // 鼠标压在上面就暂停倒计时
            if (g_cdLeft > 0) g_cdLeft--;
            if (g_cdLeft <= 0) { KillTimer(h, 9); ShowWindow(h, SW_HIDE); }
        }
        return 0;
    case WM_MOUSEMOVE:
        g_cdHover = true;
        if (!g_cdWaitLeave)
        {
            TRACKMOUSEEVENT tme; ZeroMemory(&tme, sizeof(tme));
            tme.cbSize = sizeof(tme); tme.dwFlags = TME_LEAVE; tme.hwndTrack = h;
            TrackMouseEvent(&tme);
            g_cdWaitLeave = true;
        }
        return 0;
    case WM_MOUSELEAVE:
        g_cdHover = false; g_cdWaitLeave = false;
        return 0;
    case WM_LBUTTONDOWN:
        {
            POINT pt = { (int)(short)LOWORD(l), (int)(short)HIWORD(l) };
            if (PtInRect(&g_cdCloseHit, pt))
            {
                KillTimer(h, 9); ShowWindow(h, SW_HIDE);
            }
            else if (PtInRect(&g_cdLogBtn, pt))
            {
                ShellExecuteW(NULL, L"open", L"notepad.exe", P_OPT_LOG, NULL, SW_SHOWNORMAL);
                KillTimer(h, 9); ShowWindow(h, SW_HIDE);
            }
            else if (PtInRect(&g_cdPolBtn, pt))
            {
                PolOpen();                       // 名单窗自己开，卡片留在这儿，看完名单还能回到结论
            }
            else if (PtInRect(&g_cdOkBtn, pt))
            {
                KillTimer(h, 9); ShowWindow(h, SW_HIDE);
            }
        }
        return 0;
    }
    return DefWindowProcW(h, m, w, l);
}

// ---------------- 放行名单窗口（按需创建、关掉即毁，平时零 CPU 零内存） ----------------
// 数据就一个文件：policy.jsonl（每行一个 JSON，exe 现名单、on 生效开关）。
// 窗口只在点托盘「放行名单…」或卡片上那个按钮时才建；关掉时连 DIB 一起释放，基线内存不涨。
#define POLICY_TXT P_POLICY

struct PolRow { wchar_t name[64]; wchar_t exe[300]; wchar_t added[24]; wchar_t exp[12]; int on; };
struct PolCand { wchar_t label[72]; wchar_t exe[300]; int mb; };

#define POL_MAX      40
#define POL_CAND_MAX 6
#define POL_LIST_SHOW 10

static PolRow  g_pr[POL_MAX];
static int     g_prN = 0;
static PolCand g_pc[POL_CAND_MAX];
static int     g_pcN = 0;
static wchar_t g_polNote[200] = L"";

static HWND    g_pol = NULL;
static HDC     g_polMeas = NULL;
static GfxFrame g_polf;
static int     g_polW = 0, g_polH = 0, g_polTW = 0, g_polTH = 0, g_polDpi = 0;
static HFONT   g_pfTitle = NULL, g_pfRow = NULL, g_pfSmall = NULL, g_pfBtn = NULL;
static RECT    g_polCloseRc = {0,0,0,0};
static int     g_polTop = 0;                 // 名单滚动起点（超过 10 条时用滚轮翻）
static int     g_polListY = 0, g_polListH = 0;

struct PolHit { RECT rc; int type; int idx; };
static PolHit g_phits[64];
static int    g_phitN = 0;
#define PH_CLOSE  1
#define PH_OPENF  2
#define PH_DISMISS 3
#define PH_TOGGLE 4
#define PH_DEL    5
#define PH_ALLOW  6

static void PolOpen(void);
static void PolCloseWindow(const char* why);

// 有效期：exp 存“最后有效日”（YYYY-MM-DD），空 = 永久。
// 到期后条目不生效（脚本侧也会跳过），界面上那一行点「启用」即续 30 天。
#define POL_KEEP_DAYS 30

static void PolDateStr(int addDays, wchar_t* out, int cap)
{
    SYSTEMTIME st; GetLocalTime(&st);
    FILETIME ft; if (!SystemTimeToFileTime(&st, &ft)) { out[0] = 0; return; }
    ULARGE_INTEGER u; u.LowPart = ft.dwLowDateTime; u.HighPart = ft.dwHighDateTime;
    u.QuadPart += (unsigned long long)addDays * 864000000000ULL;
    FILETIME f2; f2.dwLowDateTime = u.LowPart; f2.dwHighDateTime = u.HighPart;
    SYSTEMTIME s2; if (!FileTimeToSystemTime(&f2, &s2)) { out[0] = 0; return; }
    swprintf_s(out, cap, L"%04d-%02d-%02d", s2.wYear, s2.wMonth, s2.wDay);
}

// 剩几天：0 = 今天最后一天，负 = 已过期，9999 = 永久 / 读不出来
static int PolDaysLeft(const wchar_t* exp)
{
    if (!exp || !exp[0]) return 9999;
    int y = 0, m = 0, d = 0;
    if (swscanf_s(exp, L"%d-%d-%d", &y, &m, &d) != 3) return 9999;
    SYSTEMTIME st; ZeroMemory(&st, sizeof(st));
    st.wYear = (WORD)y; st.wMonth = (WORD)m; st.wDay = (WORD)d;
    FILETIME fe; if (!SystemTimeToFileTime(&st, &fe)) return 9999;
    SYSTEMTIME now; GetLocalTime(&now);
    SYSTEMTIME t0; ZeroMemory(&t0, sizeof(t0));
    t0.wYear = now.wYear; t0.wMonth = now.wMonth; t0.wDay = now.wDay;
    FILETIME fn; if (!SystemTimeToFileTime(&t0, &fn)) return 9999;
    unsigned long long a = ((unsigned long long)fe.dwHighDateTime << 32) | fe.dwLowDateTime;
    unsigned long long b = ((unsigned long long)fn.dwHighDateTime << 32) | fn.dwLowDateTime;
    long long diff = (long long)a - (long long)b;
    return (int)(diff / 864000000000LL);
}

static bool PolExpired(const PolRow& r) { return PolDaysLeft(r.exp) < 0; }

// 极简 JSON 读：只认 "key":"value" 与 "key":true/false，够用且不用引入解析器
static bool PolKeyStr(const char* ln, const char* key, char* out, int cap)
{
    char pat[64]; _snprintf(pat, 64, "\"%s\"", key);
    const char* p = strstr(ln, pat);
    if (!p) return false;
    p = strchr(p + strlen(pat), ':');
    if (!p) return false;
    p++; while (*p == ' ') p++;
    if (*p != '"') return false;
    p++;
    int k = 0;
    while (*p && *p != '"' && k < cap - 1) out[k++] = *p++;
    out[k] = 0;
    return true;
}

static bool PolKeyBool(const char* ln, const char* key, bool def)
{
    char pat[64]; _snprintf(pat, 64, "\"%s\"", key);
    const char* p = strstr(ln, pat);
    if (!p) return def;
    p = strchr(p + strlen(pat), ':');
    if (!p) return def;
    p++; while (*p == ' ') p++;
    return (*p == 't' || *p == 'T' || *p == '1');
}

static void PolLoad(void)
{
    g_prN = 0;
    HANDLE h = CreateFileW(POLICY_TXT, GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE,
                           NULL, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, NULL);
    if (h == INVALID_HANDLE_VALUE) return;
    static char buf[16384]; DWORD n = 0;
    ReadFile(h, buf, sizeof(buf) - 1, &n, NULL);
    CloseHandle(h);
    if (n == 0) return;
    buf[n] = 0;

    char* p = buf;
    while (*p && g_prN < POL_MAX)
    {
        char* e = p; while (*e && *e != '\r' && *e != '\n') e++;
        char save = *e; *e = 0;
        if (*p == '{')
        {
            char exe[320] = "", nm[72] = "", ad[28] = "", ex[24] = "";
            PolKeyStr(p, "exe", exe, 320);
            PolKeyStr(p, "name", nm, 72);
            PolKeyStr(p, "added", ad, 28);
            PolKeyStr(p, "exp", ex, 24);
            if (exe[0] || nm[0])
            {
                PolRow& r = g_pr[g_prN];
                ZeroMemory(&r, sizeof(r));
                MultiByteToWideChar(CP_UTF8, 0, nm, -1, r.name, 64);
                MultiByteToWideChar(CP_UTF8, 0, exe, -1, r.exe, 300);
                MultiByteToWideChar(CP_UTF8, 0, ad, -1, r.added, 24);
                MultiByteToWideChar(CP_UTF8, 0, ex, -1, r.exp, 12);
                if (!r.exp[0]) PolDateStr(POL_KEEP_DAYS, r.exp, 12);   // 老记录没写 exp：按“再放 30 天”算
                r.on = PolKeyBool(p, "on", true) ? 1 : 0;
                g_prN++;
            }
        }
        *e = save;
        p = e; while (*p == '\r' || *p == '\n') p++;
    }
}

static void PolSave(void)
{
    static char out[65536];
    int o = 0;
    for (int i = 0; i < g_prN && o < 64000; i++)
    {
        char exe[900] = "", nm[220] = "", ad[120] = "", ex[40] = "";
        WideCharToMultiByte(CP_UTF8, 0, g_pr[i].exe, -1, exe, 900, NULL, NULL);
        WideCharToMultiByte(CP_UTF8, 0, g_pr[i].name, -1, nm, 220, NULL, NULL);
        WideCharToMultiByte(CP_UTF8, 0, g_pr[i].added, -1, ad, 120, NULL, NULL);
        WideCharToMultiByte(CP_UTF8, 0, g_pr[i].exp, -1, ex, 40, NULL, NULL);
        o += _snprintf(out + o, 65536 - o, "{\"exe\":\"%s\",\"name\":\"%s\",\"on\":%s,\"added\":\"%s\",\"exp\":\"%s\"}\r\n",
                       exe, nm, g_pr[i].on ? "true" : "false", ad, ex);
        if (o < 0 || o > 65000) break;
    }
    HANDLE h = CreateFileW(POLICY_TXT, GENERIC_WRITE, 0, NULL, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, NULL);
    if (h == INVALID_HANDLE_VALUE) { UiLog("policy write failed\n"); return; }
    DWORD w = 0;
    WriteFile(h, out, (DWORD)o, &w, NULL);
    CloseHandle(h);
    UiLog("policy saved: %d entries\n", g_prN);
}

// 把一条进程加进名单（已存在就重新启用，不重复堆行）
static void PolAdd(const wchar_t* name, const wchar_t* exe)
{
    for (int i = 0; i < g_prN; i++)
    {
        bool same = (exe && exe[0]) ? (_wcsicmp(g_pr[i].exe, exe) == 0) : (_wcsicmp(g_pr[i].name, name) == 0);
        if (same) { g_pr[i].on = 1; PolDateStr(POL_KEEP_DAYS, g_pr[i].exp, 12); PolSave(); return; }
    }
    if (g_prN >= POL_MAX) { wcsncpy_s(g_polNote, 200, L"名单已满（40 条），请先删掉不再需要的", _TRUNCATE); return; }
    PolRow& r = g_pr[g_prN++];
    ZeroMemory(&r, sizeof(r));
    wcsncpy_s(r.name, 64, name, _TRUNCATE);
    wcsncpy_s(r.exe, 300, exe ? exe : L"", _TRUNCATE);
    SYSTEMTIME st; GetLocalTime(&st);
    swprintf_s(r.added, 24, L"%04d-%02d-%02d %02d:%02d", st.wYear, st.wMonth, st.wDay, st.wHour, st.wMinute);
    PolDateStr(POL_KEEP_DAYS, r.exp, 12);            // 放行默认给 30 天
    r.on = 1;
    PolSave();
}

// 本轮关掉的进程（从 optimize_result.txt 的 gain 行第 4 段读出来）
static void PolLoadCands(void)
{
    g_pcN = 0;
    HANDLE h = CreateFileW(RESULT_TXT, GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE,
                           NULL, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, NULL);
    if (h == INVALID_HANDLE_VALUE) return;
    static char buf[16384]; DWORD n = 0;
    ReadFile(h, buf, sizeof(buf) - 1, &n, NULL);
    CloseHandle(h);
    if (n == 0) return;
    buf[n] = 0;

    wchar_t wbuf[16384];
    int wn = MultiByteToWideChar(CP_UTF8, 0, buf, (int)n, wbuf, 16370);
    if (wn <= 0) return;
    wbuf[wn] = 0;

    wchar_t* p = wbuf;
    while (*p && g_pcN < POL_CAND_MAX)
    {
        wchar_t* e = p; while (*e && *e != L'\r' && *e != L'\n') e++;
        wchar_t line[900];
        int len = (int)(e - p); if (len > 899) len = 899;
        wcsncpy_s(line, 900, p, len); line[len] = 0;

        wchar_t* f[5] = { line, NULL, NULL, NULL, NULL };
        int nf = 1;
        for (wchar_t* q = line; *q && nf < 5; q++) if (*q == L'|') { *q = 0; f[nf++] = q + 1; }

        if (!wcscmp(f[0], L"gain") && nf >= 4 && f[3][0])
        {
            PolCand& c = g_pc[g_pcN++];
            ZeroMemory(&c, sizeof(c));
            wcsncpy_s(c.exe, 300, f[3], _TRUNCATE);
            wcsncpy_s(c.label, 72, f[2], _TRUNCATE);
            // 名字取标签第一段（“Devin · 结束进程（驻留）” → “Devin”）
            for (wchar_t* q = c.label; *q; q++)
                if (*q == L' ' && q[1] == L'\xb7') { *q = 0; break; }
            c.mb = _wtoi(f[1]);
            // 路径 → 可执行名，便于显示
            if (!c.label[0])
            {
                const wchar_t* b = wcsrchr(c.exe, L'\\');
                wcsncpy_s(c.label, 72, b ? b + 1 : c.exe, _TRUNCATE);
            }
        }
        p = e; while (*p == L'\r' || *p == L'\n') p++;
    }
}

static void PolFonts(void)
{
    if (g_polDpi == g_dpi && g_pfTitle) return;
    g_polDpi = g_dpi;
    MkFont(&g_pfTitle, 125, FW_BOLD,   L"Microsoft YaHei UI");
    MkFont(&g_pfRow,   105, FW_NORMAL, L"Microsoft YaHei UI");
    MkFont(&g_pfSmall,  95, FW_NORMAL, L"Microsoft YaHei UI");
    MkFont(&g_pfBtn,   105, FW_MEDIUM, L"Microsoft YaHei UI");
}

static void PolBtn(HDC dc, RECT* r, const wchar_t* txt, bool primary, HFONT f)
{
    HBRUSH br = CreateSolidBrush(primary ? RGB(38, 44, 54) : RGB(28, 32, 39));
    HGDIOBJ ob = SelectObject(dc, br);
    HPEN pen = CreatePen(PS_SOLID, 1, primary ? RGB(96, 108, 128) : RGB(58, 64, 78));
    HGDIOBJ op = SelectObject(dc, pen);
    RoundRect(dc, r->left, r->top, r->right, r->bottom, PX(10), PX(10));
    SelectObject(dc, op); SelectObject(dc, ob);
    DeleteObject(pen); DeleteObject(br);
    CDText(dc, f, txt, r->left, r->top, r->right - r->left, r->bottom - r->top,
           primary ? COL_CPU : RGB(176, 186, 200), DT_CENTER | DT_VCENTER | DT_SINGLELINE);
}

static void PolPaint(void)
{
    PolFonts();

    const int M = PX(12);
    const int W = PX(520);
    const int PAD = PX(22);
    int listShown = g_prN > POL_LIST_SHOW ? POL_LIST_SHOW : g_prN;
    int candShown = g_pcN > POL_CAND_MAX ? POL_CAND_MAX : g_pcN;

    int H = PAD + PX(28) + PX(22)                       // 标题 + 说明
          + PX(10) + PX(28) + (candShown > 0 ? candShown * PX(34) : PX(28)) + PX(8)
          + PX(28) + (listShown > 0 ? listShown * PX(44) : PX(28))
          + (g_prN > POL_LIST_SHOW ? PX(22) : 0)
          + PX(14) + PX(36) + PAD;

    int TW = W + 2 * M, TH = H + 2 * M;
    g_polW = W; g_polH = H;
    g_polTW = TW; g_polTH = TH;

    unsigned char* bits = FrameBegin(&g_polf, W, H, M);
    if (!bits) return;
    int L = M, T = M, R = M + W, B = M + H;
    int x0 = L + PAD, x1 = R - PAD;
    int y = T + PAD;
    g_phitN = 0;

    g_polCloseRc.left = R - PAD - PX(18); g_polCloseRc.top = y - PX(2);
    g_polCloseRc.right = g_polCloseRc.left + PX(20); g_polCloseRc.bottom = g_polCloseRc.top + PX(22);
    CDText(g_polf.dc, g_pfTitle, L"放行名单", x0, y, W - 2 * PAD - PX(40), PX(28),
           RGB(230, 236, 246), DT_LEFT | DT_VCENTER | DT_SINGLELINE);
    CDText(g_polf.dc, g_pfRow, L"\u2715", g_polCloseRc.left, g_polCloseRc.top, PX(20), PX(22),
           RGB(120, 128, 142), DT_CENTER | DT_VCENTER | DT_SINGLELINE);
    { PolHit& hh = g_phits[g_phitN++]; hh.rc = g_polCloseRc; hh.type = PH_CLOSE; hh.idx = 0; }
    y += PX(28);

    CDText(g_polf.dc, g_pfSmall, L"放行 30 天到期；过期那行点「启用」就是再放 30 天",
           x0, y, W - 2 * PAD, PX(22), RGB(120, 128, 144), DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS);
    y += PX(22);

    if (g_polNote[0])
    {
        CDText(g_polf.dc, g_pfSmall, g_polNote, x0, y, W - 2 * PAD, PX(22),
               COL_TEMP, DT_LEFT | DT_VCENTER | DT_SINGLELINE);
    }
    y += PX(8);

    // 本轮关掉的候选
    {
        wchar_t hd[160];
        swprintf_s(hd, 160, L"本轮关掉的 %d 个（点「放行」= 以后别再关它）", g_pcN);
        CDText(g_polf.dc, g_pfSmall, hd, x0, y, W - 2 * PAD, PX(28), RGB(150, 160, 176),
               DT_LEFT | DT_VCENTER | DT_SINGLELINE);
        y += PX(28);
        if (candShown == 0)
        {
            CDText(g_polf.dc, g_pfSmall, L"本轮没有关掉任何进程", x0 + PX(2), y, W - 2 * PAD, PX(28),
                   RGB(110, 118, 132), DT_LEFT | DT_VCENTER | DT_SINGLELINE);
            y += PX(28);
        }
        else
        {
            for (int i = 0; i < candShown; i++)
            {
                bool already = false;
                for (int k = 0; k < g_prN; k++)
                    if (g_pr[k].on && ((g_pc[i].exe[0] && _wcsicmp(g_pr[k].exe, g_pc[i].exe) == 0) ||
                                       _wcsicmp(g_pr[k].name, g_pc[i].label) == 0)) already = true;
                CDText(g_polf.dc, g_pfRow, g_pc[i].label, x0 + PX(2), y, W - 2 * PAD - PX(76), PX(34),
                       already ? RGB(130, 170, 150) : RGB(206, 212, 224),
                       DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS);
                if (already)
                {
                    CDText(g_polf.dc, g_pfSmall, L"已放行", x1 - PX(60), y, PX(60), PX(34),
                           RGB(110, 160, 138), DT_RIGHT | DT_VCENTER | DT_SINGLELINE);
                }
                else
                {
                    RECT rb = { x1 - PX(60), y + PX(5), x1, y + PX(5) + PX(24) };
                    PolBtn(g_polf.dc, &rb, L"放行", false, g_pfBtn);
                    PolHit& hh = g_phits[g_phitN++]; hh.rc = rb; hh.type = PH_ALLOW; hh.idx = i;
                }
                y += PX(34);
            }
        }
        y += PX(8);
    }

    // 分隔线
    {
        HPEN pen = CreatePen(PS_SOLID, 1, RGB(46, 52, 64));
        HGDIOBJ op = SelectObject(g_polf.dc, pen);
        MoveToEx(g_polf.dc, x0, y, NULL); LineTo(g_polf.dc, x1, y);
        SelectObject(g_polf.dc, op); DeleteObject(pen);
        y += PX(6);
    }

    // 现有名单（固定 10 行高；超过就滚轮翻，右侧一条细滚动条）
    {
        wchar_t hd[80];
        int maxTop = g_prN - POL_LIST_SHOW; if (maxTop < 0) maxTop = 0;
        if (g_polTop > maxTop) g_polTop = maxTop;
        if (g_polTop < 0) g_polTop = 0;
        if (g_prN > POL_LIST_SHOW)
            swprintf_s(hd, 80, L"现有放行 %d 条 · 看 %d–%d（滚轮翻）", g_prN, g_polTop + 1, g_polTop + listShown);
        else
            swprintf_s(hd, 80, L"现有放行 %d 条", g_prN);
        CDText(g_polf.dc, g_pfSmall, hd, x0, y, W - 2 * PAD, PX(28), RGB(150, 160, 176),
               DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS);
        y += PX(28);
        if (listShown == 0)
        {
            CDText(g_polf.dc, g_pfSmall, L"还没有条目：上面点「放行」，也可以直接改文件",
                   x0 + PX(2), y, W - 2 * PAD, PX(28), RGB(110, 118, 132),
                   DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS);
            y += PX(28);
        }
        g_polListY = y; g_polListH = listShown > 0 ? listShown * PX(44) : 0;
        for (int k = 0; k < listShown; k++)
        {
            int i = g_polTop + k;
            if (i >= g_prN) break;
            bool eff = (g_pr[i].on != 0) && !PolExpired(g_pr[i]);
            int left = PolDaysLeft(g_pr[i].exp);
            int dy = y;

            RECT rbDel = { x1 - PX(52), dy + PX(9), x1, dy + PX(9) + PX(26) };
            RECT rbTog = { rbDel.left - PX(8) - PX(58), rbDel.top, rbDel.left - PX(8), rbDel.bottom };
            int zr = rbTog.left - PX(10);              // 文字区右边界：别钻到按钮底下

            // 上行：名称（左）+ 有效期（右）
            CDText(g_polf.dc, g_pfRow, g_pr[i].name, x0 + PX(2), dy + PX(2), zr - PX(104) - (x0 + PX(2)), PX(20),
                   eff ? RGB(206, 212, 224) : RGB(120, 128, 144),
                   DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS);
            wchar_t etxt[40];
            if (left >= 9999) wcsncpy_s(etxt, 40, L"永久", _TRUNCATE);
            else if (left < 0) swprintf_s(etxt, 40, L"已过期 %d 天", -left);
            else if (left == 0) wcsncpy_s(etxt, 40, L"今天到期", _TRUNCATE);
            else swprintf_s(etxt, 40, L"剩 %d 天", left);
            CDText(g_polf.dc, g_pfSmall, etxt, zr - PX(104), dy + PX(2), PX(104), PX(20),
                   left < 0 ? RGB(200, 136, 110) : (left <= 3 ? RGB(206, 172, 110) : RGB(110, 158, 128)),
                   DT_RIGHT | DT_VCENTER | DT_SINGLELINE);

            // 下行：路径（左）+ 加进名单的日期（右）
            CDText(g_polf.dc, g_pfSmall, g_pr[i].exe[0] ? g_pr[i].exe : L"按进程名（不看路径）",
                   x0 + PX(2), dy + PX(20), zr - PX(104) - (x0 + PX(2)), PX(18),
                   COL_DIM, DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS);
            wchar_t adline[40] = L"";
            if (g_pr[i].added[0])
            {
                wchar_t ad2[16] = L"";
                const wchar_t* s = g_pr[i].added;
                if (wcslen(s) >= 10) { wcsncpy_s(ad2, 16, s + 5, 5); }   // "2026-12-02 09:11" → "12-02"
                swprintf_s(adline, 40, L"加入 %ls", ad2);
            }
            CDText(g_polf.dc, g_pfSmall, adline, zr - PX(104), dy + PX(20), PX(104), PX(18),
                   COL_DIM, DT_RIGHT | DT_VCENTER | DT_SINGLELINE);

            PolBtn(g_polf.dc, &rbTog, eff ? L"停用" : L"启用", false, g_pfBtn);
            PolBtn(g_polf.dc, &rbDel, L"删掉", false, g_pfBtn);
            { PolHit& hh = g_phits[g_phitN++]; hh.rc = rbTog; hh.type = PH_TOGGLE; hh.idx = i; }
            { PolHit& hh = g_phits[g_phitN++]; hh.rc = rbDel; hh.type = PH_DEL; hh.idx = i; }
            y += PX(44);
        }

        // 细滚动条：轨道 + 滑块（只有超过 10 条才画）
        if (listShown > 0 && g_prN > POL_LIST_SHOW)
        {
            int tx = x1 - PX(2);
            RECT track = { tx, g_polListY, tx + PX(3), g_polListY + g_polListH };
            HBRUSH tb = CreateSolidBrush(RGB(30, 34, 41));
            FillRect(g_polf.dc, &track, tb);
            DeleteObject(tb);
            int th = (int)((double)g_polListH * listShown / g_prN);
            int ty = g_polListY + (int)((double)(g_polListH - th) * g_polTop / (g_prN - listShown));
            RECT thumb = { tx, ty, tx + PX(3), ty + (th < PX(16) ? PX(16) : th) };
            HBRUSH bb = CreateSolidBrush(RGB(92, 102, 118));
            FillRect(g_polf.dc, &thumb, bb);
            DeleteObject(bb);
        }
        if (g_prN > POL_LIST_SHOW)
        {
            wchar_t more[80];
            swprintf_s(more, 80, L"共 %d 条，滚轮可翻；改完直接生效，不用重启", g_prN);
            CDText(g_polf.dc, g_pfSmall, more, x0, y, W - 2 * PAD, PX(22), RGB(120, 128, 144),
                   DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS);
            y += PX(22);
        }
    }

    // 底部按钮
    {
        int by = B - PAD - PX(36) + PX(4);
        RECT rbClose = { x1 - PX(76), by, x1, by + PX(36) };
        RECT rbOpen  = { rbClose.left - PX(10) - PX(96), by, rbClose.left - PX(10), by + PX(36) };
        PolBtn(g_polf.dc, &rbOpen, L"打开文件", false, g_pfBtn);
        PolBtn(g_polf.dc, &rbClose, L"关闭", true, g_pfBtn);
        { PolHit& hh = g_phits[g_phitN++]; hh.rc = rbOpen; hh.type = PH_OPENF; hh.idx = 0; }
        { PolHit& hh = g_phits[g_phitN++]; hh.rc = rbClose; hh.type = PH_DISMISS; hh.idx = 0; }
    }

    // 圆角 + 外圈淡阴影：共用一份实现（见 FrameFinish）
    int rad = PX(18);
    FrameFinish(&g_polf, rad);

    POINT pt = { 0, 0 };
    RECT wa; SystemParametersInfoW(SPI_GETWORKAREA, 0, &wa, 0);
    pt.x = (wa.right - wa.left - TW) / 2 + wa.left;
    pt.y = (wa.bottom - wa.top - TH) / 2 + wa.top;
    FrameBlit(g_pol, &g_polf, pt.x, pt.y);
}

static void PolFreeCanvas(void)
{
    FrameFree(&g_polf);
    if (g_polMeas) { DeleteDC(g_polMeas); g_polMeas = NULL; }
    g_polW = g_polH = g_polTW = g_polTH = 0;
}

static void PolCloseWindow(const char* why)
{
    if (g_pol) { DestroyWindow(g_pol); g_pol = NULL; }
    PolFreeCanvas();
    if (g_pfTitle) { DeleteObject(g_pfTitle); g_pfTitle = NULL; }
    if (g_pfRow)   { DeleteObject(g_pfRow);   g_pfRow = NULL; }
    if (g_pfSmall) { DeleteObject(g_pfSmall); g_pfSmall = NULL; }
    if (g_pfBtn)   { DeleteObject(g_pfBtn);   g_pfBtn = NULL; }
    g_polDpi = 0;
    UiLog("policy window closed: %s\n", why ? why : "?");
}

static LRESULT CALLBACK PolProc(HWND h, UINT m, WPARAM w, LPARAM l)
{
    switch (m)
    {
    case WM_MOUSEWHEEL:
        if (g_prN > POL_LIST_SHOW)
        {
            int d = (int)(short)HIWORD(w);
            g_polTop += (d > 0 ? -1 : 1);        // 一格一条，滚起来不至于跳过头
            PolPaint();
        }
        return 0;
    case WM_LBUTTONDOWN:
        {
            POINT pt = { (int)(short)LOWORD(l), (int)(short)HIWORD(l) };
            for (int i = 0; i < g_phitN; i++)
            {
                if (!PtInRect(&g_phits[i].rc, pt)) continue;
                int t = g_phits[i].type, idx = g_phits[i].idx;
                UiLog("pol click: type=%d idx=%d at %d,%d\n", t, idx, pt.x, pt.y);
                if (t == PH_CLOSE)   { PolCloseWindow("x");   return 0; }
                if (t == PH_DISMISS) { PolCloseWindow("btn"); return 0; }
                if (t == PH_OPENF)
                {
                    if (GetFileAttributesW(POLICY_TXT) == INVALID_FILE_ATTRIBUTES)
                    {
                        HANDLE ff = CreateFileW(POLICY_TXT, GENERIC_WRITE, 0, NULL, CREATE_ALWAYS,
                                                FILE_ATTRIBUTE_NORMAL, NULL);
                        if (ff != INVALID_HANDLE_VALUE) CloseHandle(ff);
                    }
                    ShellExecuteW(NULL, L"open", L"notepad.exe", POLICY_TXT, NULL, SW_SHOWNORMAL);
                    return 0;
                }
                if (t == PH_ALLOW && idx < g_pcN) { PolAdd(g_pc[idx].label, g_pc[idx].exe); PolPaint(); return 0; }
                if (t == PH_TOGGLE && idx < g_prN)
                {
                    // 生效 = on 且没过期：点「停用」→ 关；点「启用」→ 打开并续 30 天
                    bool eff = (g_pr[idx].on != 0) && !PolExpired(g_pr[idx]);
                    if (eff) { g_pr[idx].on = 0; }
                    else { g_pr[idx].on = 1; PolDateStr(POL_KEEP_DAYS, g_pr[idx].exp, 12); }
                    PolSave(); PolPaint(); return 0;
                }
                if (t == PH_DEL && idx < g_prN)
                {
                    for (int k = idx; k + 1 < g_prN; k++) g_pr[k] = g_pr[k + 1];
                    g_prN--;
                    PolSave(); PolPaint(); return 0;
                }
            }
        }
        return 0;
    }
    return DefWindowProcW(h, m, w, l);
}

static void PolOpen(void)
{
    g_polNote[0] = 0;
    g_polTop = 0;
    PolLoad();
    PolLoadCands();

    if (!g_pol)
    {
        g_pol = CreateWindowExW(WS_EX_LAYERED | WS_EX_TOOLWINDOW | WS_EX_TOPMOST | WS_EX_NOACTIVATE,
                                CLS_POL, L"NotchMonPolicy", WS_POPUP,
                                0, 0, 1, 1, NULL, NULL, GetModuleHandleW(NULL), NULL);
        if (!g_pol) { UiLog("policy window create failed\n"); return; }
    }
    PolPaint();
    ShowWindow(g_pol, SW_SHOWNOACTIVATE);
    SetWindowPos(g_pol, HWND_TOPMOST, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE | SWP_SHOWWINDOW);
    UiLog("policy window: %d entries, %d cands, %dx%d\n", g_prN, g_pcN, g_polTW, g_polTH);
}

// 动作反馈：旧管理页退役后改走托盘气泡，不占屏、不抢焦点，也不再多开一个窗口。
static void PanToast(const wchar_t* s)
{
    UiLog("toast: %ls\n", s);
    if (!g_nid.hWnd || !g_nid.uID) return;
    NOTIFYICONDATAW nid = g_nid;
    nid.uFlags = NIF_INFO;
    nid.dwInfoFlags = NIIF_INFO;
    nid.uTimeout = 3000;
    wcsncpy_s(nid.szInfoTitle, 64, L"NotchMon", _TRUNCATE);
    wcsncpy_s(nid.szInfo, 256, s, _TRUNCATE);
    Shell_NotifyIconW(NIM_MODIFY, &nid);
}


// 传感器个数：数进程名，够用就行，不引第三方库
// 读最近一轮结果的前两行（time / head）
// ================= 内存账本（PDH 英文计数器，避开系统语言差异） =================
// 为什么用 PdhAddEnglishCounterW：中文系统上 "\Memory\..." 的计数器名是本地化的，直接按英文名加会失败。
struct MemLedger
{
    unsigned long long commitMB, commitLimitMB;   // 已提交 / 提交上限
    unsigned long long pagefileUsedMB, pagefilePeakMB;
    unsigned long long nonpagedMB, pagedMB;       // 内核池
    unsigned long long standbyNormalMB, standbyReserveMB;
    unsigned long long freeZeroMB;                // 空闲 + 零页：真正“立刻能给出去”的量
    unsigned long long availMB, totalMB, cacheMB;
    long long pagesInPerSec;                      // 硬缺页（从盘上读回来）
    DWORD at;
};
static MemLedger g_led = {};
static SRWLOCK g_ledLock = SRWLOCK_INIT;
static MemLedger LedgerRead(void)
{
    static thread_local MemLedger cache = {};
    if (TryAcquireSRWLockShared(&g_ledLock))
    { cache = g_led; ReleaseSRWLockShared(&g_ledLock); }
    return cache; // 争锁复用本线程上次完整发布，不等待采集/IO
}

// 优化起跑时的"待机 + 零页"基线。放在这里是因为 g_led 在上面才定义；
// 起跑点（托盘 / 面板）都只是调用它，不直接摸 g_led。
static void OptBaseSnap(void)
{
    const MemLedger ledger = LedgerRead();
    if (!ledger.at || (DWORD)(GetTickCount() - ledger.at) >= 30000)
    {
        g_optBaseSb = -1;
        g_optBaseFz = -1;
        return;
    }
    g_optBaseSb = (int)(ledger.standbyNormalMB + ledger.standbyReserveMB);
    g_optBaseFz = (int)ledger.freeZeroMB;
}
static int OptFzNow(void)
{
    const MemLedger ledger = LedgerRead();
    return (ledger.at && (DWORD)(GetTickCount() - ledger.at) < 30000) ? (int)ledger.freeZeroMB : -1;
}
// 低优先级待机能被清掉多少（MB）。PDH 还没采到细项时退回"可用 - 空闲"粗估，
// 至少别在明显没料的时候去发一次同步内核调用。
static int StandbyLowMB(void)
{
    const MemLedger ledger = LedgerRead();
    int m = (int)(ledger.standbyNormalMB + ledger.standbyReserveMB);
    if (m > 0) return m;
    int est = (int)ledger.availMB - (int)ledger.freeZeroMB;
    return est > 0 ? est : 0;
}
// 现采一次低优先级待机（MB），取不到返回 -1。
// 自己开一条独立 PDH 查询：g_pdhQ 归采样线程和 LedgerRefresh 用，清待机是同步内核调用，
// 前后各要一次“此刻”的数，不能去抢那条共享查询的锁，也不能读 1 Hz 的缓存（差值会恒为 0）。
static PDH_HQUERY   s_sbq = NULL;
static PDH_HCOUNTER s_sbN = NULL, s_sbR = NULL;
static int PdhGaugeMB(PDH_HCOUNTER h)
{
    if (!h) return -1;
    PDH_FMT_COUNTERVALUE v; SecureZeroMemory(&v, sizeof(v));
    if (PdhGetFormattedCounterValue(h, PDH_FMT_LARGE, NULL, &v) != ERROR_SUCCESS) return -1;
    if (v.CStatus != PDH_CSTATUS_VALID_DATA && v.CStatus != PDH_CSTATUS_NEW_DATA) return -1;
    if (v.largeValue < 0) return -1;
    return (int)((unsigned long long)v.largeValue / (1024ull * 1024ull));
}
static int StandbyLowMBFresh(void)
{
    if (!s_sbq)
    {
        if (PdhOpenQueryW(NULL, 0, &s_sbq) != ERROR_SUCCESS) { s_sbq = NULL; return -1; }
        if (PdhAddEnglishCounterW(s_sbq, L"\\Memory\\Standby Cache Normal Priority Bytes", 0, &s_sbN) != ERROR_SUCCESS) s_sbN = NULL;
        if (PdhAddEnglishCounterW(s_sbq, L"\\Memory\\Standby Cache Reserve Bytes", 0, &s_sbR) != ERROR_SUCCESS) s_sbR = NULL;
        if (!s_sbN && !s_sbR) { PdhCloseQuery(s_sbq); s_sbq = NULL; return -1; }
    }
    if (PdhCollectQueryData(s_sbq) != ERROR_SUCCESS) return -1;
    int n = PdhGaugeMB(s_sbN), r = PdhGaugeMB(s_sbR);
    if (n < 0 && r < 0) return -1;
    if (n < 0) n = 0;
    if (r < 0) r = 0;
    return n + r;
}
static PDH_HQUERY g_pdhQ = NULL;
static PDH_HCOUNTER g_hPoolNP = NULL, g_hPoolP = NULL, g_hStbN = NULL, g_hStbR = NULL, g_hFreeZ = NULL, g_hPagesIn = NULL;
static PDH_HCOUNTER g_hCpuQ = NULL;        // \System\Processor Queue Length：agent 模式判“机器在压着”用
static volatile LONG g_queueCache = 0;     // LedgerRefresh 唯一现采，其他线程只读
static volatile LONG g_queueAt = 0; // 仅成功的队列取数更新时间，0=未知
static bool g_pdhOk = false, g_pdhInited = false;
static DWORD g_pdhPrevAt = 0;             // 上一次 PDH 采样的时刻，用来判断速率值是否可信
static bool g_guardOn = false;
// 系统级回收目前暂停；须有本机前台响应配对证据后再决定是否开放。

// ---- 规则开关（面板专业页 7 行）----
// 默认全开 = 现在的行为；值落 NotchMon.ini 的 [rules]。关掉某一行的意思是"这条判据不动作"，
// 判据本身照算（状态列仍显示），只是不再触发清理/提示，并且每次跳过都写一行 guard.log。
// 第 4 行（闲置判据）的实际实现不在本进程里（分级收页在 Optimize.ps1），P2b 接脚本时再接。
static bool g_ruleOn[7] = { true, true, true, true, true, true, true };
static const wchar_t* RULE_KEY[7] = { L"r_avail", L"r_hardfault", L"r_standby", L"r_idle",
                                      L"r_queue", L"r_danger", L"r_agent" };
static const wchar_t* RULE_CN[7]  = { L"可用触底", L"硬缺页", L"待机膨胀", L"闲置判据",
                                      L"并发护栏", L"危险区放宽", L"并发提示" };
static DWORD g_cfgCooldownDanger = 60000;   // params.json 的 cooldown_danger_s
static volatile LONG g_refStage = 0;      // 0=空闲 1=PDH 初始化 2=GlobalMemoryStatus 3=GetPerformanceInfo 4=PDH 取值
static DWORD g_refStartAt = 0;
static DWORD g_guardLast = 0;
static DWORD g_guardReqAt = 0;          // 这一次委派请求的发出时刻（tick）
static ULARGE_INTEGER g_guardReqTick;   // 同一时刻的 FILETIME，用来和 ack 文件的修改时间比先后
static int g_guardTries = 0;
static unsigned g_guardN = 0;
static int g_reqH = -1, g_reqM = 0, g_reqS = 0;   // 请求发出时的本地时分秒，用来和回执行对齐

// 守护阈值（可在根目录 NotchMon.ini 里改，不必重编译）
static unsigned long long g_cfgAvailMB   = 800;    // 可用物理内存低于这个值才算“紧”
static long long          g_cfgPagesIn   = 2000;   // 硬缺页率高于这个值才算“真卡”
static unsigned long long g_cfgStandbyMB = 250;    // 待机总量少于这个值，清了也不解渴
static DWORD              g_cfgCooldown  = 240000; // 两轮清理之间的最短间隔
static bool               g_cfgFromParams = false;  // 参数是否真的来自 params.json（面板要如实标注 ini 回落）
static int g_thrashHits = 0;                       // 连续满足“紧 + 卡”的拍数

static void GuardLog(const wchar_t* fmt, ...);   // 先声明：配置加载时就要写日志
static void RulesLoad(void);                     // 同上：LoadGuardCfg 末尾要按 ini 装 7 行开关

// 安装包不再内嵌 NotchMon.ini（windres 读 payload 里的 ini 会失败，历史坑）。
// 改成程序启动时自愈：没有 ini 就在根目录写一份默认值。守护阈值不写死在这里——
// 它们由 LoadGuardCfg 从 params.json 渲染（见下方 ParamNum），单一口径。
static void EnsureDefaultIni(void)
{
    if (!P_INI[0]) return;
    if (GetFileAttributesW(P_INI) != INVALID_FILE_ATTRIBUTES) return;
    WritePrivateProfileStringW(L"ui", L"mode", L"taskbar", P_INI);
    WritePrivateProfileStringW(L"ui", L"bar", L"overlay", P_INI);
}
// params.json 是唯一权威，ini 只是它的渲染产物（《内存优化分析》6.2）。旧版两处各写一套数（ini 800 /
// 公式 647），回放器永远对不上账；现在启动时以 params 为准并回写 ini。只认整数键：浮点解析（strtod）
// 会把 exe 撑大约 15 KB，比例键由 probe 预先换算成 MB（standby_purge_mb）。
static char     g_paramJs[8192];
static bool     g_paramOnce = false, g_paramOk = false;

static bool ParamReadInto(const wchar_t* path, char* dst, int cap)
{
    HANDLE f = CreateFileW(path, GENERIC_READ, FILE_SHARE_READ, NULL, OPEN_EXISTING, 0, NULL);
    if (f == INVALID_HANDLE_VALUE) return false;
    DWORD n = 0;
    bool ok = ReadFile(f, dst, (DWORD)cap - 1, &n, NULL) != 0 && n > 0;
    CloseHandle(f);
    if (ok) dst[n] = 0;
    return ok;
}

// 结构上"像一份完整 JSON"：有版本号、有 mem 段、末尾是右花括号。
// 不引 JSON 解析器（会把 exe 撑大），只判这三种一眼能看出的损坏：
// 停电写半截、编辑器存成空文件、被别的工具覆写成 "{...}" 以外的东西。
static bool ParamJsonOk(const char* s)
{
    if (!s || !s[0]) return false;
    if (!strstr(s, "\"param_version\"")) return false;
    if (!strstr(s, "\"mem\"")) return false;
    const char* e = s + strlen(s) - 1;
    while (e > s && (*e == ' ' || *e == '\r' || *e == '\n' || *e == '\t')) --e;
    return *e == '}';
}

// 加载（含自愈）：params.json 坏了就用 .bak 顶上并把主文件写回去；
// 两份都坏才回落 ini。没有这一段，"参数损坏"= 整套判据悄悄变成 ini 默认值，
// 而面板还写着"参数在生效"。自愈要留一行日志，别做无名英雄。
static void ParamBoot(void)
{
    g_paramOk = false;
    wchar_t p[520]; PathUnder(p, 520, L"data\\params.json");
    if (ParamReadInto(p, g_paramJs, (int)sizeof(g_paramJs)) && ParamJsonOk(g_paramJs))
    {
        g_paramOk = true;
        return;
    }
    wchar_t b[520]; PathUnder(b, 520, L"data\\params.json.bak");
    char bak[sizeof(g_paramJs)];
    if (ParamReadInto(b, bak, (int)sizeof(bak)) && ParamJsonOk(bak))
    {
        memcpy(g_paramJs, bak, sizeof(g_paramJs));
        g_paramJs[sizeof(g_paramJs) - 1] = 0;
        g_paramOk = true;
        HANDLE f = CreateFileW(p, GENERIC_WRITE, 0, NULL, CREATE_ALWAYS, 0, NULL);
        if (f != INVALID_HANDLE_VALUE)
        {
            DWORD n = 0;
            WriteFile(f, g_paramJs, (DWORD)strlen(g_paramJs), &n, NULL);
            CloseHandle(f);
            GuardLog(L"配置 | params.json 损坏或缺失，已从 .bak 恢复");
        }
        return;
    }
    GuardLog(L"配置 | params.json 与 .bak 都不可用，回落 NotchMon.ini");
}
// 应用新策略后必须让这份缓存失效，否则「应用即生效」是假的（P3 加）
static void ParamReset(void)
{
    g_paramOnce = false;
    g_paramOk = false;
}

static bool ParamInt(const char* key, int* out)
{
    if (!g_paramOnce) {
        g_paramOnce = true;
        ParamBoot();
    }
    if (!g_paramOk) return false;
    char pat[48]; _snprintf_s(pat, _TRUNCATE, "\"%s\":", key);
    const char* q = strstr(g_paramJs, pat); if (!q) return false;
    q += strlen(pat); while (*q == ' ' || *q == '\t') q++;
    *out = atoi(q); return true;
}

static void IniRender(const wchar_t* key, int v)
{
    if (!P_INI[0] || (int)GetPrivateProfileIntW(L"guard", key, v, P_INI) == v) return;   // 一致就别刷盘
    wchar_t b[16]; _snwprintf_s(b, 16, _TRUNCATE, L"%d", v); WritePrivateProfileStringW(L"guard", key, b, P_INI);
}

static int IniGet(const wchar_t* sec, const wchar_t* key, int def)
{
    if (!P_INI[0]) return def;
    return GetPrivateProfileIntW(sec, key, def, P_INI);
}

// 字符串型配置：GetPrivateProfileInt 遇到 "taskbar" 这种非数字会直接返回 0，
// 所以模式这类值必须按字符串读（踩过：ini 写 mode=taskbar，读出来变成 0=刘海条）。
static void IniStr(const wchar_t* sec, const wchar_t* key, const wchar_t* def, wchar_t* out, int cap)
{
    if (!P_INI[0]) { wcsncpy_s(out, cap, def, _TRUNCATE); return; }
    GetPrivateProfileStringW(sec, key, def, out, cap, P_INI);
}

static int CfgShowMode(void)
{
    wchar_t v[32]; IniStr(L"ui", L"mode", L"taskbar", v, 32);
    if (!_wcsicmp(v, L"notch")) return 0;
    if (!_wcsicmp(v, L"off"))   return 2;
    return 1;
}

static int CfgEmbed(void)
{
    // 实测结论（2026-12-12，Win10 19045 / 2240×1400 / 150%）：把窗口 SetParent 进
    // Shell_TrayWnd，或直接以它为父窗口创建，都能“挂上”，但要么整块不渲染、要么位置
    // 差一截（跨进程 DPI 虚拟化）。所以真嵌一律按贴窗处理，ini 里的 bar=embed 只记录一行。
    wchar_t v[32]; IniStr(L"ui", L"bar", L"overlay", v, 32);
    static bool once = false;
    if (_wcsicmp(v, L"embed") == 0 && !once) { UiLog("ini bar=embed ignored (Win10 真嵌任务栏不渲染)，按贴窗运行\n"); once = true; }
    return 0;
}

static void LoadGuardCfg(void)
{
    // 一律钳位：ini 是给人手改的，写错一个数不该让守护变成常驻清内存的怪兽
    int avail = IniGet(L"guard", L"avail_mb", 800);
    int pages = IniGet(L"guard", L"pages_in", 2000);
    int stdb = IniGet(L"guard", L"standby_mb", 250);
    int cd = IniGet(L"guard", L"cooldown_s", 240);

    // 体检产出的 params.json 一到就以它为准，并把 ini 刷成同一组数（单一来源，见 6.2）
    int pAv = 0, pHf = 0, pCd = 0, pStb = 0; bool fromP = false;
    if (ParamInt("avail_low_mb", &pAv)) { avail = pAv; fromP = true; }
    if (ParamInt("hardfault_high_s", &pHf)) { pages = pHf; fromP = true; }
    if (ParamInt("cooldown_normal_s", &pCd)) { cd = pCd; fromP = true; }
    if (ParamInt("standby_purge_mb", &pStb)) { stdb = pStb; fromP = true; }

    if (avail < 200) avail = 200;
    if (avail > 8000) avail = 8000;
    if (pages < 100) pages = 100;
    if (pages > 100000) pages = 100000;
    if (stdb < 50) stdb = 50;
    if (stdb > 8000) stdb = 8000;
    if (cd < 60) cd = 60;
    if (cd > 3600) cd = 3600;

    if (fromP) { IniRender(L"avail_mb", avail); IniRender(L"pages_in", pages); IniRender(L"standby_mb", stdb); IniRender(L"cooldown_s", cd); }

    g_cfgAvailMB   = (unsigned long long)avail;
    g_cfgPagesIn   = (long long)pages;
    g_cfgStandbyMB = (unsigned long long)stdb;
    g_cfgCooldown  = (DWORD)cd * 1000;
    g_cfgFromParams = fromP;

    // 危险区冷却（可用掉到阈值一半以下时用短冷却）；第 6 行开关关掉就一律走长冷却
    int cdD = IniGet(L"guard", L"cooldown_danger_s", 60);
    ParamInt("cooldown_danger_s", &cdD);
    if (cdD < 30) cdD = 30;
    if (cdD > 900) cdD = 900;
    g_cfgCooldownDanger = (DWORD)cdD * 1000;

    RulesLoad();

    // 守护开关持久化：[guard] on=0/1。环境变量 NOTCHMON_GUARD=0 仍是最硬的否决，
    // 调试用一份临时关掉守护时，别被 ini 里那句 on=1 又翻回来。
    {
        wchar_t gv[8] = { 0 };
        bool envOff = (GetEnvironmentVariableW(L"NOTCHMON_GUARD", gv, 8) == 1 && gv[0] == L'0');
        g_guardOn = g_memoryActionsEnabled && !envOff && (IniGet(L"guard", L"on", 0) != 0);
    }
    GuardLog(L"配置 | %s | 可用<%lluM 且 硬缺页>%lld/s 连续 3 拍，待机>%lluM，冷却 %d 秒",
             fromP ? L"params.json" : L"ini", g_cfgAvailMB, g_cfgPagesIn, g_cfgStandbyMB, cd);
}

// [rules] 的读与写都在这里：面板只传"哪一行、开还是关"，落盘与判据归主程序
static void RulesLoad(void)
{
    for (int i = 0; i < 7; ++i)
        g_ruleOn[i] = IniGet(L"rules", RULE_KEY[i], 1) != 0;
}

// 跳过也要留痕，但不能把 guard.log 灌满：同一条规则一分钟最多一条
static void RuleSkipLog(int idx, const wchar_t* why)
{
    static DWORD last[7] = { 0 };
    DWORD now = GetTickCount();
    if (last[idx] && now - last[idx] < 60000) return;
    last[idx] = now;
    GuardLog(L"规则 | %ls 关闭，跳过%s", RULE_CN[idx], why ? why : L"");
}

static int PanelSetRule(int idx, int on)
{
    if (idx < 0 || idx > 6) return 0;
    if (idx == 3) return 0;                     // 闲置判据在 Optimize.ps1，本进程没有可 gate 的路径
    g_ruleOn[idx] = (on != 0);
    if (P_INI[0])
        WritePrivateProfileStringW(L"rules", RULE_KEY[idx], g_ruleOn[idx] ? L"1" : L"0", P_INI);
    GuardLog(L"规则 | %ls → %ls（面板点击，已写 NotchMon.ini）",
             RULE_CN[idx], g_ruleOn[idx] ? L"开" : L"关");
    return g_ruleOn[idx] ? 1 : 0;
}

// 面板「一键优化」：走的还是旧面板那条路——计划任务装了就用 schtasks /run（Highest，不弹 UAC），
// 没装就直跑脚本并带 -NoElevate（需要管理员的步骤只记一笔跳过）。进度不编，脚本自己写 optimize_progress.txt。
static bool OptBusyByProgress(void)
{
    OptFileStamps fs; OptFilesGet(&fs);
    if (!fs.prog) return false;
    FILETIME nowFt; GetSystemTimeAsFileTime(&nowFt);
    ULARGE_INTEGER a, b;
    a.LowPart = fs.progAt.dwLowDateTime; a.HighPart = fs.progAt.dwHighDateTime;
    b.LowPart = nowFt.dwLowDateTime;     b.HighPart = nowFt.dwHighDateTime;
    // 文件在且没超过预算就算在跑；时间戳由 IoThread 现采，界面不再 stat。
    return b.QuadPart >= a.QuadPart && (b.QuadPart - a.QuadPart) / 10000000ULL < 330;
}

static int PanelOptRun(void)
{
    DoOptimizeDeep();
    return (InterlockedCompareExchange(&g_deepPending, 0, 0) || g_proc || g_optViaTask) ? 1 : 0;
}

// 面板「一键优化」= 快车道（和托盘菜单同一条路径）：点完立刻出卡，不再投递 2 分钟的计划任务。
// 拒绝时 DoOptimize 会写 g_optNote，面板把原因直接印在按钮下面，不再"点了没反应"。
static int PanelFastRun(void)
{
    return DoOptimize();
}

static void PdhInit(void)
{
    if (g_pdhInited) return;
    g_pdhInited = true;
    if (PdhOpenQueryW(NULL, 0, &g_pdhQ) != ERROR_SUCCESS) { g_pdhQ = NULL; return; }
    PdhAddEnglishCounterW(g_pdhQ, L"\\Memory\\Pool Nonpaged Bytes", 0, &g_hPoolNP);
    PdhAddEnglishCounterW(g_pdhQ, L"\\Memory\\Pool Paged Bytes", 0, &g_hPoolP);
    PdhAddEnglishCounterW(g_pdhQ, L"\\Memory\\Standby Cache Normal Priority Bytes", 0, &g_hStbN);
    PdhAddEnglishCounterW(g_pdhQ, L"\\Memory\\Standby Cache Reserve Bytes", 0, &g_hStbR);
    PdhAddEnglishCounterW(g_pdhQ, L"\\Memory\\Free & Zero Page List Bytes", 0, &g_hFreeZ);
    PdhAddEnglishCounterW(g_pdhQ, L"\\Memory\\Pages Input/sec", 0, &g_hPagesIn);
    PdhAddEnglishCounterW(g_pdhQ, L"\\System\\Processor Queue Length", 0, &g_hCpuQ);
    g_pdhOk = (PdhCollectQueryData(g_pdhQ) == ERROR_SUCCESS);
}

static unsigned long long PdhLL(PDH_HCOUNTER h)
{
    if (!h) return 0;
    PDH_FMT_COUNTERVALUE v; ZeroMemory(&v, sizeof(v));
    if (PdhGetFormattedCounterValue(h, PDH_FMT_LARGE, NULL, &v) != ERROR_SUCCESS) return 0;
    return v.largeValue > 0 ? (unsigned long long)v.largeValue : 0;
}

static double PdhD(PDH_HCOUNTER h)
{
    if (!h) return -1;
    PDH_FMT_COUNTERVALUE v; ZeroMemory(&v, sizeof(v));
    if (PdhGetFormattedCounterValue(h, PDH_FMT_DOUBLE, NULL, &v) != ERROR_SUCCESS ||
        (v.CStatus != PDH_CSTATUS_VALID_DATA && v.CStatus != PDH_CSTATUS_NEW_DATA)) return -1;
    return v.doubleValue;
}

// ================= agent 模式：自身让路 + 并发提示 =================
// 讨论稿 §8 四项里真正能落地、且实测有账的两项（对外上 EcoQoS 已按 A/C 实测收益 0 砍掉）。
// 判据只用两个量：CPU 队列长度（PDH）与“近一档真在算”的进程数（IdleSample 的 lastCpu）。
// 不做的：不写别人的策略、不关进程、不静默改 Defender 排除。
static int   g_agentQueue = 0;      // 上一拍的队列长度
static int   g_agentStreams = 0;    // 近一档 CPU ≥1% 核且 WS ≥80 MB 的进程数
static int   g_agentBusy = 0;       // 1 = 队列 > 核数 且 至少两条在算 → 本拍让路
static DWORD g_agentHintAt = 0;     // 上次气泡时刻；1 小时最多一次

static int AgentQueue(void)
{
    DWORD at = (DWORD)InterlockedCompareExchange(&g_queueAt, 0, 0);
    if (!at || GetTickCount() - at >= 30000) return -1;
    return (int)InterlockedCompareExchange(&g_queueCache, 0, 0);
}

// ================= 情境识别（5.9.9） =================
// 场景是待验证的分类线索；倍率收益尚未证明，不能据此重新开放回收。
// LedgerThread 是唯一评估者；动作、面板和实验样本只读发布值。
enum { SC_IDLE = 0, SC_OFFICE = 1, SC_HEAVY = 2, SC_N = 3 };

static const wchar_t* kScenName[SC_N] = { L"其他活动", L"办公", L"重载" };
static const char*    kScenTag[SC_N]  = { "other", "office", "heavy" };

static int  g_scen = SC_IDLE;
static volatile LONG g_scenPub = SC_IDLE;   // 后台评估，面板与 samples 只读，不再为显示现采前台进程
static volatile LONG g_scenAt = 0, g_scenValidPub = 0;
static int ScenView(void) { return (int)InterlockedCompareExchange(&g_scenPub, 0, 0); }

// 前台是不是"文档类"：Word/Excel/PPT/WPS/PDF/编辑器。只认 exe 名，不猜窗口标题。
static int FgOfficeClass(void)
{
    HWND fg = GetForegroundWindow();
    if (!fg) return -1;
    DWORD pid = 0;
    GetWindowThreadProcessId(fg, &pid);
    if (!pid) return -1;
    HANDLE h = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pid);
    if (!h) return -1;
    wchar_t exe[320] = L"";
    DWORD n = 320;
    bool ok = QueryFullProcessImageNameW(h, 0, exe, &n) != FALSE;
    CloseHandle(h);
    if (!ok) return -1;
    const wchar_t* b = wcsrchr(exe, L'\\');
    b = b ? b + 1 : exe;
    static const wchar_t* kApp[] = {
        L"WINWORD.EXE", L"EXCEL.EXE", L"POWERPNT.EXE", L"OUTLOOK.EXE",
        L"wps.exe", L"wpp.exe", L"et.exe",
        L"Acrobat.exe", L"AcroRd32.exe", L"FoxitReader.exe", L"SumatraPDF.exe",
        L"notepad.exe", L"Code.exe", L"Notepad.exe"
    };
    for (int i = 0; i < (int)(sizeof(kApp) / sizeof(kApp[0])); ++i)
        if (_wcsicmp(b, kApp[i]) == 0) return 1;
    return 0; // 未命中白名单不等于用户空闲
}

static bool ScenValid(void)
{
    DWORD at = (DWORD)InterlockedCompareExchange(&g_scenAt, 0, 0);
    return InterlockedCompareExchange(&g_scenValidPub, 0, 0) && at && GetTickCount() - at < 5000;
}

// 每 2 秒一拍；只认新鲜证据，连续命中不能跨越采样空洞。
static int ScenNow(void)
{
    DWORD now = GetTickCount();
    static int s_heavyHits = 0, s_calmHits = 0;
    DWORD at = (DWORD)InterlockedCompareExchange(&g_scenAt, 0, 0);
    if (!at || now - at >= 5000) s_heavyHits = s_calmHits = 0;
    DWORD cpuAt = g_cpuInstAt, queueAt = (DWORD)InterlockedCompareExchange(&g_queueAt, 0, 0);
    int cores = 8, q = AgentQueue();
    ParamInt("logical_cores", &cores);
    if (cores < 1) cores = 1;
    if (cores > 64) cores = 64;
    if (!cpuAt || now - cpuAt >= 3000 || !queueAt || now - queueAt >= 30000 || q < 0)
    {
        s_heavyHits = s_calmHits = 0;
        InterlockedExchange(&g_scenValidPub, 0);
        return g_scen;
    }

    // 进、出都确认 3 拍：59/60% 的单拍穿越不再直接换一整套参数。
    bool heavyRaw = (g_cpuEma > 70.0 || q > cores * 3);
    bool calmRaw = (g_cpuEma < 60.0 && q <= cores * 2);
    if (heavyRaw) { if (s_heavyHits < 3) ++s_heavyHits; }
    else s_heavyHits = 0;
    if (calmRaw) { if (s_calmHits < 3) ++s_calmHits; }
    else s_calmHits = 0;

    int s = g_scen;
    if ((g_scen == SC_HEAVY && s_calmHits >= 3) || (g_scen != SC_HEAVY && s_heavyHits < 3))
    {
        int fg = FgOfficeClass();
        if (fg < 0)
        {
            s_heavyHits = s_calmHits = 0;
            InterlockedExchange(&g_scenValidPub, 0);
            return g_scen;
        }
        s = fg ? SC_OFFICE : SC_IDLE;
    }
    else if (s_heavyHits >= 3) s = SC_HEAVY;

    if (s != g_scen)
    {
        GuardLog(L"情境观察 | %ls → %ls（CPU %.1f%% · 队列 %d；分类不代表收益）",
                 kScenName[g_scen], kScenName[s], g_cpuEma, q);
    }
    g_scen = s;
    InterlockedExchange(&g_scenPub, s);
    InterlockedExchange(&g_scenAt, (LONG)(now ? now : 1));
    InterlockedExchange(&g_scenValidPub, 1);
    return s;
}

// 三档倍率。数值写在这里、单一口径：面板只展示，不再自己算一套。
//   办公：更早动手（1.15），冷却更短（0.80）——人对卡顿敏感，宁可多清一次
//   重载：更晚动手（0.80），冷却更长（1.50）——别跟计算抢 CPU/IO；待机门槛也降（0.80）让"值得清"的标准变松
static unsigned long long ScenAvailLow(void)
{
    static const double k[SC_N] = { 1.00, 1.15, 0.80 };
    double v = (double)g_cfgAvailMB * k[ScenView()];
    return (unsigned long long)(v + 0.5);
}

static unsigned long long ScenStandbyMin(void)
{
    static const double k[SC_N] = { 1.00, 1.00, 0.80 };
    double v = (double)g_cfgStandbyMB * k[ScenView()];
    return (unsigned long long)(v + 0.5);
}

static DWORD ScenCooldown(bool danger)
{
    static const double kNormal[SC_N] = { 1.00, 0.80, 1.50 };
    static const double kDanger[SC_N] = { 1.00, 1.00, 1.00 };   // 危险区一律不延后
    double v;
    if (danger)
    {
        v = (double)g_cfgCooldownDanger * kDanger[ScenView()];
        return (DWORD)v;
    }
    v = (double)g_cfgCooldown * kNormal[ScenView()];
    return (DWORD)v;
}

const char* ScenTag(void) { return ScenValid() ? kScenTag[ScenView()] : "-"; }
const wchar_t* ScenNameW(void) { return ScenValid() ? kScenName[ScenView()] : L"未判定"; }

// ---- futile：清完没让硬缺页降下来，这个情境就别越清越勤（纲领 §8 M2）----
// 每一档情境单独计数，连续 3 次"未降"就把该情境的硬缺页入场门槛抬 5%，
// 累计上限 +20%（即 g_futile 封到 4）。任何一次真降就清零——变好就恢复原阈值。
static int g_futile[SC_N] = { 0, 0, 0 };
static long long g_futileLast = 0;      // 已结算过的动作 t0，防同一条重复计数

static void FutileLoad(void)
{
    wchar_t p[520];
    swprintf_s(p, 520, L"%s\\data\\futile.txt", g_root);
    FILE* f = _wfopen(p, L"rb");
    if (!f) return;
    int a = 0, b = 0, c = 0;
    if (fscanf(f, "idle=%d office=%d heavy=%d", &a, &b, &c) == 3)
    {
        if (a < 0) a = 0;
        if (a > 4) a = 4;
        if (b < 0) b = 0;
        if (b > 4) b = 4;
        if (c < 0) c = 0;
        if (c > 4) c = 4;
        g_futile[SC_IDLE] = a; g_futile[SC_OFFICE] = b; g_futile[SC_HEAVY] = c;
    }
    fclose(f);
}

static void FutileSave(void)
{
    wchar_t p[520];
    swprintf_s(p, 520, L"%s\\data\\futile.txt", g_root);
    FILE* f = _wfopen(p, L"wb");
    if (!f) return;
    fprintf(f, "idle=%d office=%d heavy=%d\n", g_futile[SC_IDLE], g_futile[SC_OFFICE], g_futile[SC_HEAVY]);
    fclose(f);
}

static void FutileTick(void)
{
    // 暂停态不再把历史硬缺页波动反复当作学习反馈，也不改写历史计数。
    if (!g_memoryActionsEnabled) return;
    NmActionRow r;
    if (!ExpActLast(&r)) return;
    if (r.t1 <= 0 || r.hf0 <= 0 || r.hf1 <= 0) return;     // 窗口没跑满 / 缺页没采到，不结算
    if (r.t0 <= g_futileLast) return;
    g_futileLast = r.t0;

    int si = SC_IDLE;
    if (strcmp(r.scen, "office") == 0) si = SC_OFFICE;
    else if (strcmp(r.scen, "heavy") == 0) si = SC_HEAVY;

    bool declined = (r.hf1 >= r.hf0);                        // 降幅不足 = 没有真降
    if (declined)
    {
        if (g_futile[si] < 4) g_futile[si]++;
        if (g_futile[si] >= 3)
            GuardLog(L"实验 | 情境 %ls 连续 %d 次清完硬缺页未降（%d→%d/s），该情境入场门槛 +%d%%",
                     kScenName[si], g_futile[si], r.hf0, r.hf1, g_futile[si] * 5);
    }
    else if (g_futile[si] > 0)
    {
        GuardLog(L"实验 | 情境 %ls 这次硬缺页真降了（%d→%d/s），futile 计数 %d→0，阈值恢复",
                 kScenName[si], r.hf0, r.hf1, g_futile[si]);
        g_futile[si] = 0;
    }
    FutileSave();
}


static int AgentStreams(void)
{
    static IdleEnt snap[600];
    int n = IdleSnap(snap, 600), cnt = 0;
    for (int i = 0; i < n; i++)
    {
        const IdleEnt& e = snap[i];
        if (e.seen && e.wsMB >= 80 && e.lastCpu >= 1000000ULL) cnt++;   // 0.1 秒/10 秒 = 1% 单核
    }
    return cnt;
}

static void AgentTick(void)
{
    if (!g_ruleOn[6]) { RuleSkipLog(6, L"（并发提示也停）"); return; }
    int cores = 8;
    ParamInt("logical_cores", &cores);
    if (cores < 1) cores = 1;
    if (cores > 64) cores = 64;

    int queue = AgentQueue();
    int streams = AgentStreams();
    int busy = (queue > cores && streams >= 2) ? 1 : 0;
    InterlockedExchange((volatile LONG*)&g_agentQueue, queue);
    InterlockedExchange((volatile LONG*)&g_agentStreams, streams);
    InterlockedExchange((volatile LONG*)&g_agentBusy, busy);

    static int firstTick = 1;
    if (firstTick)
    {
        firstTick = 0;
        GuardLog(L"agent | 首拍：队列=%d 核=%d 在算=%d → %s", queue, cores, streams,
                 busy ? L"并发（只提示，不加工）" : (queue < 0 ? L"队列未知" : L"未触发并发条件"));
    }
    if (!busy) return;

    static int said = 0;
    if (!said)
    {
        said = 1;
        GuardLog(L"agent | 队列>%d 核、%d 条在算：并发提示已亮，采样仍 10 秒一档（已最低优先级）",
                 cores, streams);
    }
    if (!g_agentHintAt || GetTickCount() - g_agentHintAt > 3600000)
    {
        g_agentHintAt = GetTickCount();
        wchar_t msg[256];
        wsprintfW(msg, L"队列 %d（%d 核）、%d 个进程在算。我把采样压到最低优先级，"
                       L"但档位不改：判闲要 10 秒一档的历史。", queue, cores, streams);
        TrayHintText(L"机器在并发干活", msg);
    }
}

static void LedgerRefresh(void)
{
    MemLedger next = {}; next.pagesInPerSec = -1;
    bool memoryOk = false, commitOk = false, pdhOk = false;
    InterlockedExchange(&g_refStage, 1);
    PdhInit();
    InterlockedExchange(&g_refStage, 2);
    MEMORYSTATUSEX ms; SecureZeroMemory(&ms, sizeof(ms)); ms.dwLength = sizeof(ms);
    if (GlobalMemoryStatusEx(&ms))
    {
        memoryOk = true;
        next.availMB = ms.ullAvailPhys / (1024ull * 1024);
        next.totalMB = ms.ullTotalPhys / (1024ull * 1024);
    }
    InterlockedExchange(&g_refStage, 3);
    PERFORMANCE_INFORMATION pi; ZeroMemory(&pi, sizeof(pi));
    if (GetPerformanceInfo(&pi, sizeof(pi)))
    {
        commitOk = true;
        unsigned long long page = pi.PageSize ? pi.PageSize : 4096;
        next.commitMB      = (unsigned long long)pi.CommitTotal * page / (1024ull * 1024);
        next.commitLimitMB = (unsigned long long)pi.CommitLimit * page / (1024ull * 1024);
        next.cacheMB       = (unsigned long long)pi.SystemCache * page / (1024ull * 1024);
    }
    InterlockedExchange(&g_refStage, 4);
    DWORD pcNow = GetTickCount();
    if (g_pdhQ && PdhCollectQueryData(g_pdhQ) == ERROR_SUCCESS)
    {
        pdhOk = true;
        next.nonpagedMB        = PdhLL(g_hPoolNP) / (1024ull * 1024);
        next.pagedMB           = PdhLL(g_hPoolP)  / (1024ull * 1024);
        next.standbyNormalMB   = PdhLL(g_hStbN)   / (1024ull * 1024);
        next.standbyReserveMB  = PdhLL(g_hStbR)   / (1024ull * 1024);
        next.freeZeroMB        = PdhLL(g_hFreeZ)  / (1024ull * 1024);
        PDH_FMT_COUNTERVALUE queueValue = {};
        bool queueOk = g_hCpuQ && PdhGetFormattedCounterValue(g_hCpuQ, PDH_FMT_LARGE, NULL, &queueValue) == ERROR_SUCCESS &&
            (queueValue.CStatus == PDH_CSTATUS_VALID_DATA || queueValue.CStatus == PDH_CSTATUS_NEW_DATA) &&
            queueValue.largeValue >= 0 && queueValue.largeValue <= LONG_MAX;
        InterlockedExchange(&g_queueAt, 0);
        InterlockedExchange(&g_queueCache, queueOk ? (LONG)queueValue.largeValue : -1);
        if (queueOk) InterlockedExchange(&g_queueAt, (LONG)(pcNow ? pcNow : 1));
        // 速率型计数器只有两次采样之间的差才有意义：间隔不到 2 秒（含首拍）一律当“未知”，
        // 否则会拿一个瞬时垃圾值当硬缺页率（实测首拍报过 217473/s，物理上不可能）。
        if (g_pdhPrevAt && pcNow - g_pdhPrevAt >= 2000)
        {
            double r = PdhD(g_hPagesIn);
            next.pagesInPerSec = (r >= 0.0 && r < 500000.0) ? (long long)r : -1;
        }
        else next.pagesInPerSec = -1;
        g_pdhPrevAt = pcNow;
    }
    else InterlockedExchange(&g_queueAt, 0);
    next.at = memoryOk && commitOk && pdhOk ? GetTickCount() : 0;
    AcquireSRWLockExclusive(&g_ledLock);
    g_led = next;
    ReleaseSRWLockExclusive(&g_ledLock);
    InterlockedExchange(&g_refStage, 0);
}

// ================= 免费页守护 =================
// 目标不是“清得多”，而是“空闲页永不枯竭”：free&zero 掉到 300 MB 以下，
// 且待机里还有 ≥1 GB 低价值缓存时，清“低优先级待机”（命令 5），热缓存(高优先级)保留。
static bool EnablePurgePrivilege(void)
{
    HANDLE tok = NULL;
    if (!OpenProcessToken(GetCurrentProcess(), TOKEN_ADJUST_PRIVILEGES | TOKEN_QUERY, &tok)) return false;
    LUID luid; ZeroMemory(&luid, sizeof(luid));
    bool ok = false;
    if (LookupPrivilegeValueW(NULL, L"SeProfileSingleProcessPrivilege", &luid))
    {
        TOKEN_PRIVILEGES tp; ZeroMemory(&tp, sizeof(tp));
        tp.PrivilegeCount = 1;
        tp.Privileges[0].Luid = luid;
        tp.Privileges[0].Attributes = SE_PRIVILEGE_ENABLED;
        // AdjustTokenPrivileges 成功时不会清 last error；不先清零就会读到旧错误码，
        // 把“已经提权”误判成“没权限”，守护于是永远走委派分支（实测踩过）。
        SetLastError(ERROR_SUCCESS);
        ok = AdjustTokenPrivileges(tok, FALSE, &tp, sizeof(tp), NULL, NULL) == ERROR_SUCCESS &&
             GetLastError() != ERROR_NOT_ALL_ASSIGNED;
    }
    CloseHandle(tok);
    return ok;
}

typedef long (WINAPI* PFN_NtSetSystemInformation)(int, void*, unsigned long);
static bool MemoryListCmd(int cmd)
{
    static PFN_NtSetSystemInformation fn = NULL;
    static bool tried = false;
    if (!tried)
    {
        tried = true;
        HMODULE ntdll = GetModuleHandleW(L"ntdll.dll");
        if (ntdll) fn = (PFN_NtSetSystemInformation)(void*)GetProcAddress(ntdll, "NtSetSystemInformation");
    }
    if (!fn) return false;
    int v = cmd;
    return fn(80 /* SystemMemoryListInformation */, &v, sizeof(v)) == 0;   // 0 = STATUS_SUCCESS
}

// 中文日志：宽字符转 UTF-8 追加到 guard.log，带时间戳
static void GuardLog(const wchar_t* fmt, ...)
{
    wchar_t buf[512];
    va_list ap; va_start(ap, fmt);
    _vsnwprintf_s(buf, 512, _TRUNCATE, fmt, ap);
    va_end(ap);

    char utf8[1024]; utf8[0] = 0;
    int n = WideCharToMultiByte(CP_UTF8, 0, buf, -1, utf8, 1024, NULL, NULL);
    if (n <= 0) return;

    SYSTEMTIME st; GetLocalTime(&st);
    char line[1200];
    snprintf(line, sizeof(line), "%02d:%02d:%02d %s\n", st.wHour, st.wMinute, st.wSecond, utf8);

    HANDLE f = CreateFileW(P_GUARD, GENERIC_WRITE, FILE_SHARE_READ | FILE_SHARE_WRITE,
                           NULL, OPEN_ALWAYS, 0, NULL);
    if (f == INVALID_HANDLE_VALUE) return;
    SetFilePointer(f, 0, NULL, FILE_END);
    DWORD w = 0; WriteFile(f, line, (DWORD)strlen(line), &w, NULL);
    CloseHandle(f);
}

// 读 guard_ack.log 的最后一行：只认它，别只看“文件被改过了”
// —— 之前只看修改时间，守护其实是“skipped（没权限）”也会被当成清成功。
static bool AckLastLine(char* out, int cap)
{
    wchar_t path[520];
    swprintf_s(path, 520, L"%s\\diag\\guard_ack.log", g_root);
    HANDLE f = CreateFileW(path, GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
                           NULL, OPEN_EXISTING, 0, NULL);
    if (f == INVALID_HANDLE_VALUE) return false;
    LARGE_INTEGER sz; GetFileSizeEx(f, &sz);
    long long start = sz.QuadPart > 800 ? sz.QuadPart - 800 : 0;
    LARGE_INTEGER li; li.QuadPart = start;
    SetFilePointerEx(f, li, NULL, FILE_BEGIN);
    char buf[900] = { 0 };
    DWORD r = 0; ReadFile(f, buf, sizeof(buf) - 1, &r, NULL);
    CloseHandle(f);
    char* last = NULL;
    for (char* p = buf; *p; ++p) if (*p == '\n' && *(p + 1)) last = p + 1;
    if (!last) return false;
    strncpy_s(out, cap, last, _TRUNCATE);
    return true;
}

// 暂停态降低昂贵的完整 PDH 账本刷新频率；场景仍由 LedgerThread 每 2 秒观察。
static DWORD LedgerCadenceMs(bool actionsEnabled)
{
    return actionsEnabled ? 2000u : 3000u;
}

static bool LedgerRefreshDue(DWORD at, DWORD now, bool refreshIdle, bool actionsEnabled)
{
    if (!refreshIdle) return false;
    return !at || (DWORD)(now - at) >= LedgerCadenceMs(actionsEnabled);
}

// 只让守护消费新的、未过期账本；同一份读数不能伪装成连续多拍。
static bool GuardLedgerNew(DWORD at, DWORD now, DWORD* lastAt)
{
    if (!at || (DWORD)(now - at) >= 30000u)
    {
        *lastAt = 0;
        return false;
    }
    if (at == *lastAt) return false;
    *lastAt = at;
    return true;
}

// 每份新鲜账本至多评估一次；条件不成立就什么都不做。
static void GuardStep(const MemLedger& ledger)
{
    if (ShuttingDown()) return;
    if (g_guardN == 0)
    {
        wchar_t pinTxt[32];
        if (ledger.pagesInPerSec < 0) wcsncpy_s(pinTxt, 32, L"未知（首拍）", _TRUNCATE);
        else swprintf_s(pinTxt, 32, L"%lld", ledger.pagesInPerSec);
        GuardLog(L"账本 | 可用 %llu M · 提交 %llu/%llu G · 非分页 %llu M · 分页池 %llu M · 待机 %llu+%llu M · 空闲 %llu M · 硬缺页 %ls/s",
                 ledger.availMB, ledger.commitMB / 1024, ledger.commitLimitMB / 1024, ledger.nonpagedMB, ledger.pagedMB,
                 ledger.standbyNormalMB, ledger.standbyReserveMB, ledger.freeZeroMB, pinTxt);
    }
    g_guardN++;
    if (!g_memoryActionsEnabled)
    {
        g_thrashHits = 0;
        if (g_guardOn)
        {
            g_guardOn = false;
            if (P_INI[0]) WritePrivateProfileStringW(L"guard", L"on", L"0", P_INI);
            GuardLog(L"守护暂停 | 本机回收动作暂不执行");
        }
        return;
    }
    if (!g_guardOn) return;
    DWORD now = GetTickCount();

    // 扳机不再是“空闲页少”：Windows 拿待机列表当缓存，空闲+零页常年个位数（实测 2 M 时硬缺页才 191/s）。
    // 真卡的状态是“可用内存掉下去 + 硬缺页持续高”，两个条件同时成立并连着 3 拍才动手。
    // 阈值按当前情境取：后台守护是唯一周期评估者，面板与采样只读发布值。
    if (!ScenValid()) { g_thrashHits = 0; return; }
    unsigned long long availLow = ScenAvailLow();
    if (ledger.availMB >= availLow)      { g_thrashHits = 0; return; }
    // 第 2 行关掉 = 只按"可用掉下去"算，不再要求硬缺页也高（默认开着，两边都成立才动手）
    // futile 补偿：这个情境前几次清完都没让硬缺页降下来，就把"值得清"的门槛往上抬（每次 5%，封顶 20%）
    unsigned long long needPi = g_cfgPagesIn;
    {
        int fv = g_futile[ScenView()];
        if (fv > 4) fv = 4;
        needPi = needPi * (unsigned long long)(100 + 5 * fv) / 100ull;
    }
    if (g_ruleOn[1] && ledger.pagesInPerSec < (long long)needPi) { g_thrashHits = 0; return; }
    g_thrashHits++;
    if (g_thrashHits < 3) return;
    if (g_ruleOn[2] && ledger.standbyNormalMB + ledger.standbyReserveMB < ScenStandbyMin()) return;
    if (g_autoHidden) return;                            // 全屏（游戏/演示）时别动
    // 第 6 行：危险区（可用 < 阈值一半）用短冷却，其余用长冷却；关掉就一律长冷却
    bool danger = (g_ruleOn[5] && ledger.availMB * 2 < availLow);
    DWORD cdNeed = danger ? ScenCooldown(true) : ScenCooldown(false);
    if (g_guardLast && now - g_guardLast < cdNeed) return;

    // 第 1 行是总闸：关掉就一次都不清（判据照算，状态列仍显示）
    if (!g_ruleOn[0]) { RuleSkipLog(0, L"（可用触底已关，这次不清）"); return; }

    // 第 5 行：队列高于 3×核数时不主动动手，只记录（与面板"护栏"徽标同源）
    if (g_ruleOn[4]) {
        int cores = 8, factor = 3;
        ParamInt("logical_cores", &cores); if (cores < 1) cores = 1; if (cores > 64) cores = 64;
        ParamInt("queue_factor", &factor); if (factor < 1) factor = 1; if (factor > 20) factor = 20;
        if (AgentQueue() > cores * factor) { RuleSkipLog(4, L"（队列高于 3×核数）"); return; }
    }

    // 空闲页只剩三位数低位（≤100 M）时已经在疯狂换页，没时间先试温和档；
    // 100–300 M 之间仍先清低优先级，12 秒后还见底再升级。
    // R9 修正：默认走 cmd 5（只清低优先级，热文件缓存留着）。cmd 4 确实能把空闲页从 2 M
    // 真顶上去，但它一次阻塞几十秒、清完必然重读盘——降级为救急档，只在 ini
    // [guard] purge_all=1（默认 0）且清完低优先级仍然不够时才升级。
    int cmd = NM_PURGE_STANDBY_LOW;
    const wchar_t* cmdName = L"低优先级待机";

    if (!EnablePurgePrivilege())
    {
        // 界面进程是普通令牌：自己清不了。写请求文件 + 触发已存在的提权计划任务，
        // 由 NotchMonGuard.exe（或 Optimize.ps1 的守护快速通道）只做一次清理，0.2 秒收工。
        // 任务正在跑别的（策略是 IgnoreNew）时会拒收 /run，所以不把“委派”当成功：
        // 要等 ack 的最后一行明确是 status=0x00000000 才算数，没等到就每 30 秒重试，最多 4 次。
        wchar_t ackPath[520];
        swprintf_s(ackPath, 520, L"%s\\diag\\guard_ack.log", g_root);

        if (g_guardReqAt)
        {
            bool fresh = false;
            WIN32_FILE_ATTRIBUTE_DATA fad; ZeroMemory(&fad, sizeof(fad));
            if (GetFileAttributesExW(ackPath, GetFileExInfoStandard, &fad))
            {
                ULARGE_INTEGER t; t.LowPart = fad.ftLastWriteTime.dwLowDateTime;
                t.HighPart = fad.ftLastWriteTime.dwHighDateTime;
                if (t.QuadPart >= g_guardReqTick.QuadPart * 1ULL) fresh = true;
            }
            if (fresh)
            {
                char line[400] = { 0 };
                bool hasLine = AckLastLine(line, 400);
                bool okLine = hasLine && strstr(line, "status=0x00000000") != NULL;

                // 时间戳对齐：只认本次请求之后写下的那一行（防上一轮回执串台）
                int hh = -1, mm = 0, ss = 0;
                if (hasLine) sscanf_s(line, "%d:%d:%d", &hh, &mm, &ss);
                bool stampOk = true;
                if (hasLine && hh >= 0 && g_reqH >= 0)
                {
                    int nowSec = hh * 3600 + mm * 60 + ss;
                    int reqSec = g_reqH * 3600 + g_reqM * 60 + g_reqS;
                    if (nowSec < reqSec - 2 || nowSec > reqSec + 900) stampOk = false;
                }

                // “launch”只是“我起来了”，清理那行还没落盘：继续等，别当失败
                if (hasLine && strstr(line, "launch") && !okLine)
                {
                    if (now - g_guardReqAt < 60000) return;
                    GuardLog(L"守护 | 清理器起来了但迟迟没有结果，重试下一次（%d 秒）",
                             (int)((now - g_guardReqAt) / 1000));
                    g_guardReqAt = 0;
                }
                else if (okLine && stampOk)
                {
                    GuardLog(L"守护 | 提权任务已清%ls（%d 秒到位，可用现 %llu M）",
                             cmdName, (int)((now - g_guardReqAt) / 1000), ledger.availMB);
                    g_guardLast = now;
                    g_guardReqAt = 0;
                    g_guardTries = 0;
                    g_thrashHits = 0;
                    return;
                }
                else if (!hasLine)
                {
                    if (now - g_guardReqAt < 30000) return;
                }
                else
                {
                    char shown[200] = { 0 };
                    strncpy_s(shown, 200, line, _TRUNCATE);
                    if (strstr(line, "timeout"))
                    {
                        // 清理器自己放弃（磁盘被压满时清全部待机会阻塞一分多钟）：别立刻再催，
                        // 否则会一轮接一轮堆任务，看起来就像“反复倒计时”。
                        GuardLog(L"守护 | 清理超时，按失败处理并静默 10 分钟：%hs", shown);
                        g_guardLast = now + 300000;           // 叠加常规冷却
                        g_guardReqAt = 0;
                        g_guardTries = 0;
                        return;
                    }
                    GuardLog(L"守护 | 提权任务回报失败：%hs", shown);
                    g_guardReqAt = 0;
                }
            }
            else if (now - g_guardReqAt < 30000) return;  // 刚请求过，再等等
            else if (g_guardTries >= 4)
            {
                GuardLog(L"守护 | 委派 4 次都没等到成功回执，本轮放弃（空闲 %llu M）", ledger.freeZeroMB);
                g_guardLast = now;
                g_guardReqAt = 0;
                g_guardTries = 0;
                return;
            }
        }

        wchar_t reqPath[520];
        wchar_t taskName[64];
        wcsncpy_s(taskName, 64, L"NotchMonOptimize", _TRUNCATE);
        swprintf_s(reqPath, 520, L"%s\\diag\\guard_request.flag", g_root);
        FILETIME ftNow; GetSystemTimeAsFileTime(&ftNow);
        HANDLE f = CreateFileW(reqPath, GENERIC_WRITE, 0, NULL, CREATE_ALWAYS, 0, NULL);
        bool ok = false;
        if (f != INVALID_HANDLE_VALUE)
        {
            char body[96];
            int n = snprintf(body, sizeof(body), "cmd=%d\nfree=%llu stb=%llu\n",
                             cmd, ledger.freeZeroMB, ledger.standbyNormalMB);
            DWORD w = 0; WriteFile(f, body, (DWORD)n, &w, NULL);
            CloseHandle(f);
            ok = true;
        }
        if (ok)
        {
            STARTUPINFOW si; ZeroMemory(&si, sizeof(si));
            si.dwFlags = STARTF_USESHOWWINDOW; si.wShowWindow = SW_HIDE;
            PROCESS_INFORMATION pi; ZeroMemory(&pi, sizeof(pi));
            wchar_t cmdline[320];
            // 首选原生清理器任务（NotchMonPurge，开机极快）；它没注册时退回完整优化任务。
            // 两者交替：第一次试 Purge，等不到成功回执再试 Optimize。
            wchar_t guardExe[520];
            swprintf_s(guardExe, 520, L"%s\\NotchMonGuard.exe", g_root);
            if (GetFileAttributesW(guardExe) != INVALID_FILE_ATTRIBUTES && (g_guardTries % 2 == 0))
                wcsncpy_s(taskName, 64, L"NotchMonPurge", _TRUNCATE);
            else
                wcsncpy_s(taskName, 64, L"NotchMonOptimize", _TRUNCATE);
            swprintf_s(cmdline, 320, L"schtasks.exe /run /tn %s", taskName);
            if (CreateProcessW(NULL, cmdline, NULL, NULL, FALSE, CREATE_NO_WINDOW, NULL, NULL, &si, &pi))
            {
                CloseHandle(pi.hThread);
                CloseHandle(pi.hProcess);
            }
            else ok = false;
        }
        if (ok)
        {
            g_guardReqTick.LowPart = ftNow.dwLowDateTime;
            g_guardReqTick.HighPart = ftNow.dwHighDateTime;
            {
                SYSTEMTIME st; GetLocalTime(&st);
                g_reqH = st.wHour; g_reqM = st.wMinute; g_reqS = st.wSecond;
            }
            g_guardReqAt = now ? now : 1;
            g_guardTries++;
            GuardLog(L"守护 | 请求 %ls 清%ls（第 %d 次，可用 %llu M，待机 %llu M）",
                     taskName, cmdName, g_guardTries, ledger.availMB, ledger.standbyNormalMB);
        }
        else
        {
            GuardLog(L"守护 | 委派失败：写不进请求文件或起不来计划任务（空闲 %llu M）", ledger.freeZeroMB);
            g_guardLast = now;
        }
        return;
    }
    unsigned long long beforeFree = ledger.freeZeroMB, beforeStb = ledger.standbyNormalMB;
    unsigned long long beforeAvail = ledger.availMB;
    bool ok = MemoryListCmd(cmd);
    LedgerRefresh();
    // 救急档升级（R9）：低优先级清完，可用量仍低于 800 MB 时才有资格考虑 cmd 4；
    // 且必须 ini 里显式开了 [guard] purge_all=1。没开就只留一行日志，不擅自连热缓存一起清。
    int afterMB = OptFreeMB();
    if (ok && cmd == NM_PURGE_STANDBY_LOW && afterMB < 800)
    {
        if (IniGet(L"guard", L"purge_all", 0) == 1)
        {
            GuardLog(L"守护 | 低优先级清完仍不够（可用 %d M），升级救急档 cmd4", afterMB);
            if (MemoryListCmd(NM_PURGE_STANDBY_ALL))
            {
                cmd = NM_PURGE_STANDBY_ALL;
                cmdName = L"全部待机（救急档）";
                LedgerRefresh();
            }
        }
        else
            GuardLog(L"守护 | 低优先级清完仍不够（可用 %d M），救急档未启用（guard.purge_all=0）", afterMB);
    }
    g_guardLast = now;
    if (ok) g_thrashHits = 0;
    GuardLog(ok ? L"守护 | 清%ls成功：可用 %llu -> %llu M，待机 %llu -> %llu M"
                : L"守护 | 清%ls失败：可用 %llu M，待机 %llu M",
             cmdName, beforeAvail, ledger.availMB, beforeStb, ledger.standbyNormalMB);
    UiLog("guard: purge cmd=%d %s avail=%llu->%lluMB stb=%lluMB\n",
          cmd, ok ? "ok" : "fail", beforeAvail, ledger.availMB, ledger.standbyNormalMB);
    (void)beforeFree;
}

// 账本/守护跑在独立线程：PDH 偶尔会在极端内存压力下卡住，绝不能让它拖住界面线程。
// 实测：内存只剩 2 MB 时在启动路径里同步调 PDH，进程会卡死在建窗之前（条子起不来）。
// 5.10.1 补一条：面板的 pull 回调也跑在界面线程上，它以前在这里同步调 LedgerRefresh()——
// 内存 <1 GB、CPU 99% 时 PDH 一卡，整个窗口就"未响应"，用户点优化像点了块石头。
// 现在界面只"催一拍"，采集仍在后台线程，读数允许旧 1–3 秒（面板本来就写着"采样 N 秒前"）。
static volatile LONG g_refKick = 0;          // 1 = 已有一发后台采集在跑，别叠加

static DWORD WINAPI RefreshOnce(LPVOID)
{
    if (ShuttingDown()) { InterlockedExchange(&g_refKick, 0); return 0; }
    if (!g_refStartAt) g_refStartAt = GetTickCount() ? GetTickCount() : 1;
    LedgerRefresh();
    g_refStartAt = 0;
    InterlockedExchange(&g_refKick, 0);
    return 0;
}

// UI 与 Ledger 均可催拍；锁只保护句柄创建/回收，不等待运行中的采集线程。
static void LedgerKick(void)
{
    static SRWLOCK lock = SRWLOCK_INIT;
    AcquireSRWLockExclusive(&lock);
    if (!ShuttingDown() && InterlockedCompareExchange(&g_refKick, 1, 0) == 0)
    {
        if (g_thRefresh && WaitForSingleObject(g_thRefresh, 0) != WAIT_OBJECT_0)
        {
            InterlockedExchange(&g_refKick, 0);
            ReleaseSRWLockExclusive(&lock);
            return;
        }
        if (g_thRefresh) { CloseHandle(g_thRefresh); g_thRefresh = NULL; }
        g_thRefresh = CreateThread(NULL, 0, RefreshOnce, NULL, 0, NULL);
        if (!g_thRefresh) InterlockedExchange(&g_refKick, 0);
    }
    ReleaseSRWLockExclusive(&lock);
}

static DWORD WINAPI LedgerThread(LPVOID)
{
    ULONGLONG lastWarn = 0;
    DWORD lastGuardLedgerAt = 0;
    while (!ShuttingDown())
    {
        const MemLedger ledger = LedgerRead();
        // 用“看门狗 + 一次性线程”的方式采账：PDH 在内存极度紧张时偶尔会长时间不返回，
        // 卡住的是这个刷新线程，界面与守护逻辑都不受影响；卡超过 30 秒就在日志里点名阶段。
        DWORD now = GetTickCount();
        bool refreshIdle = g_refStage == 0 && g_refStartAt == 0 && g_refKick == 0;
        if (LedgerRefreshDue(ledger.at, now, refreshIdle, g_memoryActionsEnabled)) LedgerKick();
        else if (g_refStartAt && now - g_refStartAt > 30000)
        {
            ULONGLONG nowMs = GetTickCount64();
            if (nowMs - lastWarn > 30000)
            {
                lastWarn = nowMs;
                GuardLog(L"账本线程卡在阶段 %d 已 %d 秒（界面不受影响，守护这轮跳过）",
                         (int)g_refStage, (int)((GetTickCount() - g_refStartAt) / 1000));
            }
        }
        if (ShuttingDown()) break;
        (void)ScenNow(); // 观察独立于守护开关与回收安全暂停
        if (GuardLedgerNew(ledger.at, now, &lastGuardLedgerAt)) GuardStep(ledger);
        else if (!ledger.at || now - ledger.at >= 30000) g_thrashHits = 0;
        if (WaitForSingleObject(g_evShutdown, 2000) == WAIT_OBJECT_0) break;
    }
    return 0;
}

// 真正画一帧。只在面板可见、或调用方明确要求（打开前先备好位图）时才走。
// 每拍都要碰整块 DIB（约 1.1 MB），内存吃紧时这些页正是被 trim 的首选，
// 隐藏状态下再画一次就是白白制造一轮硬缺页。
// 统一入口：隐藏状态下直接不动（除非 force，用来在 ShowWindow 之前先把位图备好）。
// 顺手把耗时记进 ui.log：>150 ms 说明这一拍被换页或 CPU 抢占了，下次卡死能对上时间。
static void HwEnsure(void);
static void HwPoll(void);

// ================= ADR-7：两态面板的取值回调（面板不采集，数据只从这里出） =================
// 为什么值得单开一节：面板是另一个编译单元，拿不到本文件的 static；回调是唯一
// 既不破坏封装、又不用把 12 个全局摊成 extern 的路子。这里只做"搬运 + 单位换算"，
// 判据仍在各自原处（护栏在 GuardStep、队列在 AgentQueue），不许在面板里二次推导。

static int PanelDpc10(void)
{
    // DPC provider 曾给共享 PDH 查询带来 0.5–1.1 s 等待；它只供展示，
    // 不值得拖慢内存/队列账本。独立异步诊断实现前明确返回未知。
    return -1;
}

// —— P2c：窗口控制与设置项的落点。设置只有三项，改动即时生效并落盘，不另开配置窗 ——
// 开关值一律回读真实状态：注册表写了没写、条子是否真在屏上，都由这里回给面板画。
static volatile LONG g_autoStartOn = 0;
static void AutoStartRefresh(void)
{
    HKEY k = NULL; bool on = false;
    if (RegOpenKeyExW(HKEY_CURRENT_USER, L"Software\\Microsoft\\Windows\\CurrentVersion\\Run",
                      0, KEY_READ, &k) == ERROR_SUCCESS)
    {
        wchar_t v[520] = { 0 };
        DWORD cb = sizeof(v) - 2, ty = 0;
        on = RegQueryValueExW(k, L"NotchMon", NULL, &ty, (LPBYTE)v, &cb) == ERROR_SUCCESS
             && (ty == REG_SZ || ty == REG_EXPAND_SZ) && v[0];
        RegCloseKey(k);
    }
    InterlockedExchange(&g_autoStartOn, on ? 1 : 0);
}
static bool AutoStartGet(void)
{
    return InterlockedCompareExchange(&g_autoStartOn, 0, 0) != 0;
}

static bool AutoStartSet(bool on)
{
    HKEY k = NULL;
    if (RegOpenKeyExW(HKEY_CURRENT_USER, L"Software\\Microsoft\\Windows\\CurrentVersion\\Run",
                      0, KEY_SET_VALUE, &k) != ERROR_SUCCESS) return false;
    bool ok;
    if (on)
    {
        wchar_t cmd[620];
        swprintf_s(cmd, L"\"%ls\\NotchMon.exe\"", g_root);   // --tray 从未被解析，是死参数；自启一律靠 NotchMonUI 计划任务
        ok = RegSetValueExW(k, L"NotchMon", 0, REG_SZ, (const BYTE*)cmd,
                            (DWORD)((wcslen(cmd) + 1) * sizeof(wchar_t))) == ERROR_SUCCESS;
    }
    else ok = RegDeleteValueW(k, L"NotchMon") == ERROR_SUCCESS
              || GetLastError() == ERROR_FILE_NOT_FOUND;
    RegCloseKey(k);
    if (ok) InterlockedExchange(&g_autoStartOn, on ? 1 : 0);
    return ok;
}

// 本机实测 FindWindow(类名) 返回 0（AGENTS 坑位），找自家窗口一律 EnumWindows + 类名。
static HWND g_enumTarget = NULL;
static BOOL CALLBACK EnumWndByClassProc(HWND h, LPARAM lp)
{
    wchar_t cls[64] = { 0 };
    if (GetClassNameW(h, cls, 64) && !wcscmp(cls, (const wchar_t*)lp)) { g_enumTarget = h; return FALSE; }
    return TRUE;
}
static void FlashOwnWindow(const wchar_t* cls)
{
    g_enumTarget = NULL;
    EnumWindows(EnumWndByClassProc, (LPARAM)cls);
    if (!g_enumTarget) return;
    FLASHWINFO fi; ZeroMemory(&fi, sizeof(fi));
    fi.cbSize = sizeof(fi); fi.hwnd = g_enumTarget;
    fi.dwFlags = FLASHW_ALL | FLASHW_TIMERNOFG; fi.uCount = 3;
    FlashWindowEx(&fi);
}

static int Panel2Close(void)
{
    NmPanelHide();
    UiLog("panel2: closed by user (tray keeps running)\n");
    return 1;
}

static int PanelCfgToggle(int idx, int on)
{
    if (idx == 0)                                  // 任务栏条：和托盘菜单里那个「显示位置」同一把闸
    {
        SetShowMode(on ? 1 : 2, true);
        bool vis = (g_showMode == 1 && g_tb && IsWindowVisible(g_tb));
        GuardLog(L"设置 | 任务栏条 → %ls（面板点击，已写 NotchMon.ini；实际可见=%ls）",
                 on ? L"开" : L"关", vis ? L"是" : L"否");
        return vis ? 1 : (on ? -1 : 0);            // 想开却没亮：回 -1，面板按实际画
    }
    if (idx == 1)                                  // 开机自启：HKCU Run，只有一份值
    {
        bool ok = AutoStartSet(on != 0);
        GuardLog(L"设置 | 开机自启 → %ls（HKCU Run %ls）",
                 on ? L"开" : L"关", ok ? (on ? L"已写入" : L"已删除") : L"写失败");
        return ok ? (AutoStartGet() ? 1 : 0) : -1;
    }
    g_guardOn = g_memoryActionsEnabled && (on != 0); // 暂停期不允许面板重新开启系统回收
    if (P_INI[0]) WritePrivateProfileStringW(L"guard", L"on", g_guardOn ? L"1" : L"0", P_INI);
    GuardLog(L"守护 %ls（面板点击）", g_memoryActionsEnabled ? (g_guardOn ? L"开" : L"关") : L"暂停");
    return g_guardOn ? 1 : 0;
}

// ================= 实验闭环：策略库 / 应用 / 钉住 / 导出 / 导入 / 体检 =================
// 分工：这里只做动作与文件，面板通过 Panel2Pull 拿到列表与反馈，不重复算任何数。
static bool      g_expReady = false;
static NmProfile g_labRows[EXP_PROF_MAX];
static int       g_labN = 0;
static char      g_labCur[28] = { 0 };
static int       g_labAppliedMin = -1;
static int       g_labCurve[96];
static long long g_labCurveT[96];
static int       g_labCurveN = 0, g_labApplyIdx = -1;
static NmActionRow g_labActions[6], g_labViewActions[6];
static int g_labActionN = 0;
static long long g_labAppliedAt = 0;
static long long g_labProfilesAt = 0, g_labActionAt = 0;
static wchar_t   g_labMsg[200] = L"";
static int       g_labMsgKind = 0;
static wchar_t   g_labHint[240] = L"";
// IoThread 写 g_lab*，界面只持有这一份视图；LabAct 也只读视图，不与后台刷新抢数组。
static NmProfile g_labViewRows[EXP_PROF_MAX];
static int       g_labViewN = 0, g_labViewActionN = 0, g_labViewAppliedMin = -1;
static long long g_labViewAppliedAt = 0;
static long long g_labViewProfilesAt = 0, g_labViewActionAt = 0;
static char      g_labViewCur[28] = { 0 };
static int       g_labViewCurve[96];
static long long g_labViewCurveT[96];
static int       g_labViewCurveN = 0, g_labViewApplyIdx = -1;
static wchar_t   g_labViewMsg[200] = L"";
static int       g_labViewMsgKind = 0;
static DWORD     g_expSampAt = 0;          // 上一次落 samples 的 tick（主定时器与面板共用，避免重复档）
// 面板耗时实验操作单槽投递 IoThread。0=空闲，3=UI 填请求，1=执行中，2=完成待 UI 收取。
static volatile LONG g_labRequestState = 0;
static int            g_labRequestAct = 0;
static wchar_t        g_labRequestFile[MAX_PATH] = L"";
static int            g_labDoneOpenDir = 0;
static wchar_t        g_labDoneDir[520] = L"";

static void LabMsgSet(int kind, const wchar_t* msg)
{
    EnterCriticalSection(IoCs());
    g_labMsgKind = kind;
    wcsncpy_s(g_labMsg, 200, msg ? msg : L"", _TRUNCATE);
    LeaveCriticalSection(IoCs());
}

static void A2Wv(const char* s, wchar_t* out, int cap)
{
    if (MultiByteToWideChar(CP_UTF8, 0, s, -1, out, cap) <= 0) wcsncpy_s(out, cap, L"?", _TRUNCATE);
}

static int LabQueueIo(int act, const wchar_t* file)
{
    if (ShuttingDown() || !g_evIo || !g_thIo) return 0;
    // 忙时保留现有进度/最终结果，重复点击不能盖掉后台刚发布的结论。
    if (InterlockedCompareExchange(&g_labRequestState, 3, 0) != 0) return 0;
    g_labRequestAct = act;
    g_labRequestFile[0] = 0;
    if (file) wcsncpy_s(g_labRequestFile, MAX_PATH, file, _TRUNCATE);
    g_labDoneOpenDir = 0;
    g_labDoneDir[0] = 0;
    LabMsgSet(3, act == 2 || act == 3 ? L"正在后台导出实验数据…" :
                  act == 4 ? L"正在后台导入策略候选…" : L"正在后台重新体检…");
    InterlockedExchange(&g_labRequestState, 1); // 请求和初始提示全部准备好后才交给 IO 消费
    SetEvent(g_evIo);
    return 1;
}

// 体检：与面板「重新体检」同一入口，异步跑，不挡界面
static bool LabProbe(bool candidateOnly)
{
    wchar_t ps[520]; PathUnder(ps, 520, L"tools\\nm_probe.ps1");
    if (GetFileAttributesW(ps) == INVALID_FILE_ATTRIBUTES) {
        LabMsgSet(2, L"找不到 tools\\nm_probe.ps1");
        return false;
    }
    wchar_t cmd[700];
    _snwprintf_s(cmd, 700, _TRUNCATE,
                 L"powershell.exe -NoProfile -ExecutionPolicy Bypass -WindowStyle Hidden -File \"%s\"%s",
                 ps, candidateOnly ? L" -CandidateOnly" : L"");
    STARTUPINFOW si; ZeroMemory(&si, sizeof(si)); si.cb = sizeof(si);
    si.dwFlags = STARTF_USESHOWWINDOW; si.wShowWindow = SW_HIDE;
    PROCESS_INFORMATION pi; ZeroMemory(&pi, sizeof(pi));
    if (CreateProcessW(NULL, cmd, NULL, NULL, FALSE, CREATE_NO_WINDOW, NULL, NULL, &si, &pi)) {
        CloseHandle(pi.hThread); CloseHandle(pi.hProcess);
        LabMsgSet(3, candidateOnly ? L"硬件基线体检已启动：只生成未应用候选" : L"首次体检已启动：建立本机参数基线");
        GuardLog(candidateOnly ? L"实验 | 候选体检已启动（不改当前参数）" : L"实验 | 首次体检已启动（建立参数基线）");
        return true;
    } else {
        LabMsgSet(2, L"体检起不来（CreateProcess 失败）");
        return false;
    }
}

static void LabInit(void)
{
    if (g_expReady) return;
    g_expReady = (ExpInit(g_root) != 0);
    wchar_t pp[520]; PathUnder(pp, 520, L"data\\params.json");
    if (g_memoryActionsEnabled && GetFileAttributesW(pp) == INVALID_FILE_ATTRIBUTES) {
        LabMsgSet(3, L"首次装机：先体检一遍，几秒后策略库就有基线");
        LabProbe(false);
    } else if (g_expReady) {
        LabMsgSet(1, L"实验数据层就绪：应用 / 钉住 / 导出都在实验台");
    }
}

static int LabAct(int act, const char* ver)
{
    if (!g_expReady || ShuttingDown() || InterlockedCompareExchange(&g_labRequestState, 0, 0) != 0) return 0;
    wchar_t vw[40] = L"";

    if (act == 0) {                                  // 应用
        if (!ver || !ver[0]) return 0;
        wchar_t m[160] = L"";
        if (!ExpApply(ver, m, 160)) { LabMsgSet(2, m[0] ? m : L"应用失败"); return 0; }
        ParamReset();                                // 参数缓存失效，下一拍按新 params.json 判
        LoadGuardCfg();                              // 阈值立刻换到新的一份（不用重启）
        A2Wv(ver, vw, 40);
        wchar_t b[260];
        _snwprintf_s(b, 260, _TRUNCATE, L"已保存策略 %ls；回收仍受安全闸限制。%d 分钟趋势只供观察，不能归因于策略", vw, EXP_WIN_MIN);
        LabMsgSet(1, b);
        GuardLog(L"实验 | 应用策略 %s，冷却与阈值即时切换", vw);
        return 1;
    }
    if (act == 1) {                                  // 钉住切换
        for (int i = 0; i < g_labViewN; ++i) {
            if (strcmp(g_labViewRows[i].ver, ver) == 0) {
                int want = g_labViewRows[i].pinned ? 0 : 1;
                if (!ExpPin(ver, want)) { LabMsgSet(2, L"钉住写不进 profiles.csv"); return 0; }
                A2Wv(ver, vw, 40);
                LabMsgSet(1, want ? L"已钉住：保留策略不会删它" : L"已取消钉住：回到最近 50 份滚动");
                GuardLog(L"实验 | %s %s", vw, want ? L"钉住" : L"取消钉住");
                return 1;
            }
        }
        return 0;
    }
    if (act == 2 || act == 3) {                      // 导出（同一份四件套，只是顺手打开目录）
        return LabQueueIo(act, NULL);
    }
    if (act == 4) {                                  // 导入：只生成候选，不自动应用
        wchar_t file[MAX_PATH] = L"";
        OPENFILENAMEW ofn; ZeroMemory(&ofn, sizeof(ofn));
        ofn.lStructSize = sizeof(ofn);
        ofn.hwndOwner = g_note;
        ofn.lpstrFilter = L"策略 JSON (*.json)\0*.json\0所有文件 (*.*)\0*.*\0";
        ofn.lpstrFile = file; ofn.nMaxFile = MAX_PATH;
        ofn.Flags = OFN_FILEMUSTEXIST | OFN_PATHMUSTEXIST;
        if (!GetOpenFileNameW(&ofn)) return 0;
        return LabQueueIo(act, file);
    }
    if (act == 5) return LabQueueIo(act, NULL);
    if (act == 6) {                                  // 删除一份实验（不能删正在生效的）
        if (!ver || !ver[0]) return 0;
        wchar_t m[160] = L"";
        if (!ExpDel(ver, m, 160)) { LabMsgSet(2, m[0] ? m : L"删除失败"); return 0; }
        A2Wv(ver, vw, 40);
        LabMsgSet(1, L"已删除这份实验：profiles 行与 params 文件一起清掉");
        GuardLog(L"实验 | 删除策略 %s", vw);
        return 1;
    }
    return 0;
}

static int LabTune(int av, int st, int cd, int hf)
{
    if (!g_expReady || ShuttingDown() || InterlockedCompareExchange(&g_labRequestState, 0, 0) != 0) return 0;
    char ver[28] = { 0 };
    wchar_t m[200] = L"";
    if (!ExpMakeManual(av, st, cd, hf, ver, 28, m, 200)) {
        LabMsgSet(2, m[0] ? m : L"生成新策略失败");
        return 0;
    }
    wchar_t vw[40] = L"", am[200] = L"";
    A2Wv(ver, vw, 40);
    if (!ExpApply(ver, am, 200)) {
        LabMsgSet(2, am[0] ? am : L"新策略已生成，但应用失败");
        return 0;
    }
    ParamReset();
    LoadGuardCfg();
    wchar_t b[300];
    _snwprintf_s(b, 300, _TRUNCATE, L"%s；已应用并记一次运行", m);
    LabMsgSet(1, b);
    GuardLog(L"实验 | 手动调参 %s（%d / %d / %d s / %d）已应用", vw, av, st, cd, hf);
    return 1;
}

// 实验闭环的两件"没人看着也要做"的事：到点提醒评估、7 天自动体检。
// 挂在主定时器 10 s 那一档，所以面板不开也照走；不碰界面，只弹一次托盘气泡。
static void LabTickIo(void)
{
    const MemLedger ledger = LedgerRead();
    if (!g_expReady) return;

    // 文件读取只发生在 IoThread；先算本地快照，再一次发布，界面绝不读写到一半的数组。
    static DWORD listAt = 0;
    DWORD nowL = GetTickCount();
    bool refreshed = false;
    if (!listAt || nowL - listAt >= 5000) {
        listAt = nowL;
        refreshed = true;
        NmProfile rows[EXP_PROF_MAX]; ZeroMemory(&rows, sizeof(rows));
        int curve[96] = { 0 }, applyIdx = -1, n = 0, appliedMin = -1;
        long long curveT[96] = { 0 };
        char cur[28] = { 0 };
        n = ExpList(rows, EXP_PROF_MAX);
        ExpCurrent(cur, 28);
        int curveN = ExpCurve(curve, curveT, 96, &applyIdx);
        NmActionRow actions[6] = {};
        int actionN = ExpRecentActions(actions, 6);
        long long ap0 = ExpAppliedAt();
        long long profilesAt = ExpProfilesUpdatedAt();
        long long actionAt = actionN > 0 ? actions[0].t0 : 0;
        appliedMin = (ap0 > 0) ? (int)(((long long)time(NULL) - ap0) / 60) : -1;
        EnterCriticalSection(IoCs());
        memcpy(g_labRows, rows, sizeof(rows));
        g_labN = n;
        memcpy(g_labActions, actions, sizeof(actions));
        g_labActionN = actionN; g_labAppliedAt = ap0;
        g_labProfilesAt = profilesAt; g_labActionAt = actionAt;
        memcpy(g_labCur, cur, sizeof(cur));
        g_labAppliedMin = appliedMin;
        memcpy(g_labCurve, curve, sizeof(curve));
        memcpy(g_labCurveT, curveT, sizeof(curveT));
        g_labCurveN = curveN; g_labApplyIdx = applyIdx;
        LeaveCriticalSection(IoCs());
    }
    if (!refreshed) return;       // 列表/提醒/体检共用 5 秒节流，不在 IoThread 每秒重读 CSV

    // 1) 到点提醒：窗口满 + 有结论 → 托盘气泡一次（按应用时刻去重）
    static long long notifiedAt = 0;
    long long ap = ExpAppliedAt();
    if (ap > 0 && ap != notifiedAt && g_labAppliedMin >= EXP_WIN_MIN && g_labN > 0)
    {
        for (int i = 0; i < g_labN; ++i)
        {
            if (_stricmp(g_labRows[i].ver, g_labCur) != 0) continue;
            if (g_labRows[i].classify == 0 || !g_labRows[i].hasBase) break;   // 还没结论：继续等
            notifiedAt = ap;
            wchar_t b[240];
            _snwprintf_s(b, 240, _TRUNCATE,
                         L"%s 已跑满 %d 分钟：资源读数已对照（可用 %+d MB / 待机 %+d MB），前台响应收益未知；策略不会自动推荐。",
                         g_labCur, EXP_WIN_MIN,
                         g_labRows[i].availGainMB, g_labRows[i].standbyCutMB);
            wcsncpy_s(g_labHint, 240, b, _TRUNCATE);
            if (g_note) PostMessageW(g_note, WM_NM_LABHINT, 0, 0);
            LabMsgSet(3, b);
            GuardLog(L"实验 | 窗口满，提醒评估 %s", g_labCur);
            break;
        }
    }

    // 2) 每 7 天自动生成一次硬件基线候选。它不依赖内存动作许可，不修改当前参数，
    //    不会从日常样本学习，也不会自动应用；只在非重载、CPU/内存有余量时运行。
    //    6 小时最多尝试一次，失败不刷屏。
    static DWORD probeTryAt = 0;
    long long lastProbe = ExpLastProbeAt();
    bool due = (lastProbe == 0) || (((long long)time(NULL) - lastProbe) > 7LL * 86400);
    if (due && ScenValid() && ScenView() != SC_HEAVY && !CpuPressed()
        && !g_proc && !OptBusyByProgress()
        && ledger.availMB > (double)g_cfgAvailMB * 2.0
        && (!probeTryAt || (GetTickCount() - probeTryAt) > 6u * 3600u * 1000u))
    {
        probeTryAt = GetTickCount();
        if (LabProbe(true))
            GuardLog(L"实验 | 7 天硬件基线候选更新（非重载、留有内存余量）");
    }
}

// 5.10.4：面板每秒要“最近一条动作”，原来由 Panel2Pull 在界面线程里读 actions.csv。
// 现在落盘线程每秒读一次并把这一行发布成缓存，面板只读内存（界面线程零文件 I/O 的规矩补上这块）。
static NmActionRow g_actLast;
static volatile LONG g_actLastOk = 0;
static volatile LONG g_actLastSeq = 0;      // 奇数 = 正在写（读者看到奇数就重试）

static void ActLastPublish(const NmActionRow* r, int ok)
{
    InterlockedIncrement(&g_actLastSeq);
    g_actLast = *r;
    InterlockedExchange(&g_actLastOk, ok ? 1 : 0);
    InterlockedIncrement(&g_actLastSeq);
}

static int g_legacyOk = 0, g_legacyMb = 0;
static long long g_legacyTs = 0;
static bool g_legacyValid = false;
static int LegacyCache(int* ok, int* mb, long long* ts)
{
    // 面板取数跑在 UI 消息线程；IoThread 持锁时不能让点击/重绘排队等待。
    if (!TryEnterCriticalSection(IoCs())) return 0;
    *ok = g_legacyOk; *mb = g_legacyMb; *ts = g_legacyTs;
    int valid = g_legacyValid ? 1 : 0;
    LeaveCriticalSection(IoCs());
    return valid;
}

static int ActLastCache(NmActionRow* out)
{
    for (int i = 0; i < 8; i++)
    {
        LONG s1 = InterlockedCompareExchange(&g_actLastSeq, 0, 0);
        if (s1 & 1) { Sleep(0); continue; }
        *out = g_actLast;
        LONG s2 = InterlockedCompareExchange(&g_actLastSeq, 0, 0);
        if (s1 == s2) return (int)InterlockedCompareExchange(&g_actLastOk, 0, 0);
    }
    return 0;                                  // 连续撞上写入：这一拍不报（面板本来就每秒重拉）
}

static void Panel2Pull(NmPanelInput* in)
{
    const MemLedger ledger = LedgerRead();    // 面板可能是第一个来要数的（--panel 调试口），或者应用主定时器还没跑：
    DWORD pullT0 = GetTickCount();
    // 超过 4 秒没有新账本就催一发后台采集——注意是"催"，不是"等"。
    // 这一行以前是 PdhInit(); LedgerRefresh();，跑在界面线程里：内存紧的时候 PDH 一卡，
    // 面板连重绘都进不去，Windows 直接给"未响应"。
    if (!ledger.at || (GetTickCount() - ledger.at) > 4000) LedgerKick();
    SecureZeroMemory(in, sizeof(*in));
    in->ver = NM_VER_STR;
    in->admin = OptElevated() ? 1 : 0;
    in->iniFallback = g_cfgFromParams ? 0 : 1;

    // 状态带 12 格（全部取现成的口径，不新算一套）
    in->cpuPct = (int)(g_cpuEma + 0.5);
    in->memPct = (ledger.totalMB > 0) ? (int)((ledger.totalMB - ledger.availMB) * 100 / ledger.totalMB) : 0;
    in->totalMB = (int)ledger.totalMB;
    in->availMB = ledger.at ? (int)ledger.availMB : -1;
    in->standbyMB = ledger.at ? (int)(ledger.standbyNormalMB + ledger.standbyReserveMB) : -1;
    in->freeMB = ledger.at ? (int)ledger.freeZeroMB : -1;
    in->hardFaultPerSec = (ledger.pagesInPerSec >= 0) ? (int)ledger.pagesInPerSec : -1;   // 首拍未知 → 面板写 —
    in->dpc10 = PanelDpc10();
    in->queue = AgentQueue();
    in->freqMHz = g_fValid ? (int)(g_freq + 0.5) : 0;
    {
        int mx = 0;
        ParamInt("max_mhz", &mx);
        in->freqMaxMHz = mx;
    }
    {
        double tp = TempDisplay();                 // 和刘海条/任务栏条同一个数，不在面板另算一套
        in->tempC = (tp > 0.0) ? (int)(tp + 0.5) : -1;
        int mna = -1, mxa = -1;
        if (tp > 0.0) TempRange(&mna, &mxa);
        in->tempMin = (tp > 0.0) ? mna : -1;
        in->tempMax = (tp > 0.0) ? mxa : -1;
    }
    in->gdiHandles = (int)g_gdiObj;            // 缓存值，由采样线程刷新（不再在界面线程现采）
    in->userHandles = (int)g_userObj;
    in->sampleAgeSec = ledger.at ? (int)((GetTickCount() - ledger.at) / 1000) : -1;

    // 台账：优先读动作账（actions.csv，一次动作一行，带 CPU 前后），没有再退回 ledger 的 clean 行
    in->commitMB = (int)ledger.commitMB;
    in->commitLimitMB = (int)ledger.commitLimitMB;
    {
        NmActionRow ar;
        int lok = 0, lmb = 0; long long lts = 0;
        if (ActLastCache(&ar) && ar.t0 > 0)                        // 缓存行，由落盘线程每秒刷新
        {
            in->recycledMB = ar.mb;                                // 腾出量（fz 差优先，已过 100 MB 线才算真）
            in->trueSave   = (ar.ok < 0) ? -1 : ((ar.ok == 1 && ar.mb > 0) ? ar.mb : 0);
            in->cpuBefore  = ar.cpuB;                              // 动作前 60 s 均值（-1=没采到）
            in->cpuAfter   = ar.cpuA;                              // 动作后 15–75 s 均值
            in->cpuPeak    = ar.cpuPeak;
            in->actWindowFull = (ar.t1 > 0) ? 1 : 0;
            in->availBefore = ar.avail0; in->availAfter = ar.avail1;   // 可用内存 前→后
            in->sbBefore    = ar.sb0;    in->sbAfter    = ar.sb1;      // 待机+零页 前→后
            in->fzBefore    = ar.fz0;    in->fzAfter    = ar.fz1;      // 空闲+零页 前→后（腾出）
            in->hfBefore    = ar.hf0;    in->hfAfter    = ar.hf1;      // 硬缺页 前→后（回灌）
        }
        else if (LegacyCache(&lok, &lmb, &lts))
        {
            in->recycledMB = lmb;
            in->trueSave   = (lok && lmb > 0) ? lmb : 0;
            in->cpuBefore = -1; in->cpuAfter = -1; in->cpuPeak = -1;
            in->availBefore = -1; in->availAfter = -1; in->sbBefore = -1; in->sbAfter = -1;
        }
        else
        {
            in->recycledMB = -1;
            in->trueSave = -1;
            in->cpuBefore = -1; in->cpuAfter = -1; in->cpuPeak = -1;
            in->availBefore = -1; in->availAfter = -1; in->sbBefore = -1; in->sbAfter = -1;
        }
    }
    in->rebound = -1;

    // 阈值：params.json 优先，读不到才退回 g_cfg*（面板只展示，不改判据）
    in->scenName = ScenNameW();
    in->actionNote = (g_optNoteAt && GetTickCount() - g_optNoteAt < 10000) ? g_optNote : L"";
    in->availLowMB = (int)ScenAvailLow();
    in->pagesHighPerSec = (int)g_cfgPagesIn;
    in->standbyPurgeMB = (int)g_cfgStandbyMB;
    in->cooldownNormalSec = (int)(g_cfgCooldown / 1000);
    in->cooldownDangerSec = 60;
    in->queueFactor = 3;
    in->logicalCores = 8;
    in->freqFloorPct = 70;
    in->dpcHighPct = 5;
    in->trimIdleSec = 600;
    in->trimWsMB = 200;
    in->trimMaxPerRound = 5;
    in->tuneVals[0] = in->availLowMB;
    in->tuneVals[1] = in->standbyPurgeMB;
    in->tuneVals[2] = in->cooldownNormalSec;
    in->tuneVals[3] = in->pagesHighPerSec;
    in->tuneLive = g_expReady ? 1 : 0;
    in->onTune = LabTune;
    ParamInt("cooldown_danger_s", &in->cooldownDangerSec);
    ParamInt("queue_factor", &in->queueFactor);
    ParamInt("logical_cores", &in->logicalCores);
    ParamInt("freq_floor_pct", &in->freqFloorPct);
    ParamInt("dpc_high_pct", &in->dpcHighPct);
    ParamInt("trim_idle_s", &in->trimIdleSec);
    ParamInt("trim_ws_mb", &in->trimWsMB);
    ParamInt("trim_max_per_round", &in->trimMaxPerRound);

    // 动作态：冷却剩余按 g_guardLast 算（它可能被设成未来时刻，两种都覆盖）
    DWORD now = GetTickCount();
    int left = 0;
    if (g_guardLast) {
        if ((long)(g_guardLast - now) > 0) left = (int)((g_guardLast - now) / 1000);
        else if (now - g_guardLast < g_cfgCooldown) left = (int)((g_cfgCooldown - (now - g_guardLast)) / 1000);
    }
    in->cooldownLeftSec = left;
    // 动作态：脚本每换一步就重写 optimize_progress.txt（prog|阶段|总秒|起于 unix 秒），
    // 进度条只用这份数据算；读不到就是没在跑，不拿定时器假装进度。
    static wchar_t progBuf[96] = { 0 };
    in->optimizing = 0;
    in->progPct = 0;
    in->progText = NULL;
    {
        wchar_t label[128] = { 0 };
        int total = 0, age = 0;
        long long rem = 0;
        // 一个阶段可能停很久（静观 90 秒只写一次），所以不以「文件多久没更新」判死：
        // 只要文件在、能解析、且年龄不超过总预算 + 60 秒，就算这一轮在跑；脚本收尾会自己删掉它。
        // 5.10.3：取落盘线程刷新的内存缓存——面板重绘不再自己开文件（面板拉起即重绘，原本是
        // 界面线程上的又一趟落盘）。
        NmProgInfo pi; ZeroMemory(&pi, sizeof(pi));
        bool gotProg = ProgGet(&pi);
        bool live = gotProg && pi.ok;
        if (live) { wcsncpy_s(label, 128, pi.label, _TRUNCATE); total = pi.total; rem = pi.rem; age = pi.age; }
        if (live && total > 0 && age > total + 60) live = false;
        if (g_proc || live)
        {
            int pct = 0;
            if (total > 0)
            {
                int used = total - (int)rem;
                if (used < 0) used = 0;
                pct = used * 100 / total;
            }
            if (pct < 5) pct = 5;
            if (pct > 99) pct = 99;
            in->optimizing = 1;
            in->progPct = pct;
            const wchar_t* lb = label[0] ? label : L"启动中";
            if (rem > 0) swprintf_s(progBuf, 96, L"%ls · 剩 %d s", lb, (int)rem);
            else         swprintf_s(progBuf, 96, L"%ls · 收尾", lb);
            in->progText = progBuf;
        }
    }
    in->actionLive = 1;
    in->onOpt = PanelFastRun;              // 简版/专业页「一键优化」= 秒级快车道，点完立刻出卡
    in->onDeep = PanelOptRun;              // 「深度扫描」仍走计划任务那条长路径
    // 窗口控制 / 设置三项：面板只报"点了哪一项"，值从真实状态回读
    in->onClose    = Panel2Close;
    in->cfgLive    = 1;
    in->onToggle   = PanelCfgToggle;
    in->cfgOn[0]   = (g_showMode == 1) ? 1 : 0;
    in->cfgOn[1]   = AutoStartGet() ? 1 : 0;
    in->cfgOn[2]   = g_guardOn ? 1 : 0;
    in->barVisible = (g_showMode == 1 && g_tb && IsWindowVisible(g_tb)) ? 1 : 0;
    in->guardOn = g_memoryActionsEnabled ? (g_guardOn ? 1 : 0) : -1;
    in->guardActive = (g_thrashHits > 0) ? 1 : 0;
    in->zeroProc = 0;
    in->failProc = 0;
    in->streamsActive = (int)InterlockedCompareExchange((volatile LONG*)&g_agentStreams, 0, 0);
    // ——— P1b：账本三行 / 进程判定 / 趋势，全部取现成口径 ———
    in->poolPagedMB    = (ledger.pagedMB > 0) ? (int)ledger.pagedMB : -1;
    in->poolNonpagedMB = (ledger.nonpagedMB > 0) ? (int)ledger.nonpagedMB : -1;
    in->privMB         = -1;          // 私有合计要逐进程累加，和台账一起在 P3 落

    // 进程判定：正常跑的时候采样线程每 10 s 发布一档；这里**不再自己补拍**——
    // 5.9.1 起 IdleSample 只允许在采样线程里跑，界面线程一旦调它就会把整条消息循环
    // 按内存吃紧时的 1–2 秒卡住（这正是"条子/面板偶尔不动"的真因）。没数就照实空着。
    (void)0;

    // 进程判定：直接用 IdleSample 的现成枚举（发布面快照），按 WS 降序取前 5，不再重扫一遍
    {
        static IdleEnt snap[600];
        int wset = 0;
        int top[5] = { -1, -1, -1, -1, -1 };
        int n = IdleSnap(snap, 600);
        for (int i = 0; i < n; ++i) {
            if (snap[i].wsMB >= 80) wset++;
            for (int k = 0; k < 5; ++k) {
                if (top[k] < 0 || snap[i].wsMB > snap[top[k]].wsMB) {
                    for (int m = 4; m > k; --m) top[m] = top[m - 1];
                    top[k] = i;
                    break;
                }
            }
        }
        in->wSetCount = wset;
        for (int k = 0; k < 5; ++k) {
            if (top[k] < 0) break;
            const IdleEnt& e = snap[top[k]];
            lstrcpynW(in->procNm[k], e.name, 32);
            int cs = (int)(e.lastCpu / 100000ULL);   // 100ns → 10 s 窗口的 CPU 秒 ×100
            in->procCpuCs[k] = (cs > 99999) ? 99999 : cs;
            in->procWsMB[k]  = e.wsMB;
            in->procTag[k]   = (cs >= 10 && e.wsMB >= 80) ? 0 : 1;  // ≥1% 单核 → 在算·W
            in->procN = k + 1;
        }
    }

    // 趋势：内存内环形，每 10 s 落一档（最多 24 档 = 4 分钟）。真档数照实报，不假装 6 小时
    {
        static int trAv[24], trSb[24], trN = 0, trHead = 0;
        static DWORD trAt = 0;
        DWORD nowT = GetTickCount();
        if (!trAt || nowT - trAt >= 10000) {
            if (trAt) {                                  // 第一拍只建基线，不算一档
                trAv[trHead] = (int)ledger.availMB;
                trSb[trHead] = (int)(ledger.standbyNormalMB + ledger.standbyReserveMB);
                trHead = (trHead + 1) % 24;
                if (trN < 24) trN++;
            }
            trAt = nowT;
        }
        in->trendN = trN;
        for (int i = 0; i < trN; ++i) {
            int p = (trHead - trN + i + 24) % 24;        // 头部最旧档
            in->trendAvailMB[i]   = trAv[p];
            in->trendStandbyMB[i] = trSb[p];
        }
    }

    // P2：7 行开关接真实判据。第 4 行（闲置判据）的实现不在本进程里（分级收页在 Optimize.ps1），
    // 所以它如实报 -1，面板照旧写"未接线"，不给假开关。
    in->switchesLive = 1;
    for (int i = 0; i < 7; ++i) in->swOn[i] = (i == 3) ? -1 : (g_ruleOn[i] ? 1 : 0);
    in->onSwitch = PanelSetRule;
    // ——— P3：实验台一屏（列表/当前/曲线/反馈），5 秒刷一次文件，避免每秒读 samples.csv ———
    // 采样只有一处：IdleThreadProc（10 秒一档）。面板不再自己补拍——
    // 这里原来也调 ExpSample，结果是"同一档被写两次"以及界面线程被文件 IO 拖住。
    (void)0;
    {
        if (TryEnterCriticalSection(IoCs())) {
            memcpy(g_labViewRows, g_labRows, sizeof(g_labViewRows));
            g_labViewN = g_labN;
            memcpy(g_labViewActions, g_labActions, sizeof(g_labViewActions));
            g_labViewActionN = g_labActionN; g_labViewAppliedAt = g_labAppliedAt;
            g_labViewProfilesAt = g_labProfilesAt; g_labViewActionAt = g_labActionAt;
            memcpy(g_labViewCur, g_labCur, sizeof(g_labViewCur));
            g_labViewAppliedMin = g_labAppliedMin;
            memcpy(g_labViewCurve, g_labCurve, sizeof(g_labViewCurve));
            memcpy(g_labViewCurveT, g_labCurveT, sizeof(g_labViewCurveT));
            g_labViewCurveN = g_labCurveN; g_labViewApplyIdx = g_labApplyIdx;
            g_labViewMsgKind = g_labMsgKind;
            wcsncpy_s(g_labViewMsg, 200, g_labMsg, _TRUNCATE);
            LeaveCriticalSection(IoCs());
        }
        // 实验台工作线程持锁时复用上一份视图，UI 线程绝不等落盘/分析结束。
        in->labActions = g_labViewActions;
        in->labActionN = g_labViewActionN; in->labAppliedAt = g_labViewAppliedAt;
        in->labLive         = g_expReady ? 1 : 0;
        in->labRows         = g_labViewRows;
        in->labN            = g_labViewN;
        memcpy(in->labCur, g_labViewCur, 28);
        in->labAppliedMin   = g_labViewAppliedMin;
        in->labProfilesAt   = g_labViewProfilesAt;
        in->labActionAt     = g_labViewActionAt;
        in->labCurve        = g_labViewCurve;
        in->labCurveT       = g_labViewCurveT;
        in->labCurveN       = g_labViewCurveN;
        in->labApplyIdx     = g_labViewApplyIdx;
        in->labMsgKind      = g_labViewMsgKind;
        in->labMsg          = g_labViewMsg;
        in->onLab           = LabAct;
    }
    in->stale = (in->sampleAgeSec > 10 || in->sampleAgeSec < 0) ? 1 : 0;
    if (in->procN <= 0) in->zeroProc = 1;
    DWORD pullMs = GetTickCount() - pullT0;
    if (pullMs >= 100) UiLog("panel pull: %lu ms\n", (unsigned long)pullMs);
}

// 新版两态面板（ADR-7）：只在 --panel2 调试口与后续 P2 开门，旧管理页仍是默认入口，
// 避免"开关还没接线"的版本顶掉用户天天用的动作页。
static void Pan2Open(void)
{
    DWORD openT0 = GetTickCount();
    NmPanelOpen(Panel2Pull);
    DWORD openMs = GetTickCount() - openT0;
    if (openMs >= 100) UiLog("panel open: %lu ms\n", (unsigned long)openMs);
}

// ================= 温度：读 HWiNFO 共享内存（只读，零驱动） =================
// HWiNFO 勾上 Shared Memory Support 后会把传感器放进 \Global\HWiNFO_SENS_SM2。
// 代价控制：整个生命周期只 OpenFileMapping 一次，扫描一次记住"CPU Package"与每核的
// 字节偏移，之后每拍只读一个 double；HWiNFO 没开时每 15 秒才试一次，失败即静默。
// 注意：HWiNFO 自己的配置一个字都不改，只读。
#define HW_SIG 0x53695748u          // "HWiS" 小端
static HANDLE g_hwMap = NULL;
static BYTE*  g_hwBase = NULL;
static size_t g_hwPkgOff = 0;
static size_t g_hwCoreOff[16] = { 0 };
static int    g_hwNCore = 0;
static DWORD  g_hwTryAt = 0;

static DWORD HwU32(size_t off) { DWORD v; memcpy(&v, g_hwBase + off, 4); return v; }
static double HwF64(size_t off) { double v; memcpy(&v, g_hwBase + off, 8); return v; }
static const char* HwStr(size_t off) { return (const char*)(g_hwBase + off); }

static void HwClose(void)
{
    if (g_hwBase) { UnmapViewOfFile(g_hwBase); g_hwBase = NULL; }
    if (g_hwMap) { CloseHandle(g_hwMap); g_hwMap = NULL; }
    g_hwPkgOff = 0; g_hwNCore = 0;
    g_tempPkg = 0;
}

// 扫一遍：只认名称含 CPU 的那个传感器；温度单位必须是 °C。
static bool HwScan(void)
{
    if (!g_hwBase) return false;
    if (HwU32(0) != HW_SIG) return false;
    DWORD offS = HwU32(24), szS = HwU32(28), nS = HwU32(32);
    DWORD offR = HwU32(36), szR = HwU32(40), nR = HwU32(44);
    if (szS < 64 || szR < 160 || szS > 4096 || szR > 4096) return false;
    if (nS == 0 || nS > 4096 || nR == 0 || nR > 65536) return false;
    if (offS < 48 || offR < 48) return false;
    if ((size_t)offS + (size_t)szS * nS > 64u * 1024 * 1024) return false;
    if ((size_t)offR + (size_t)szR * nR > 64u * 1024 * 1024) return false;

    DWORD cpuSensor = 0xFFFFFFFFu;
    for (DWORD i = 0; i < nS; i++)
    {
        size_t b = (size_t)offS + (size_t)i * szS;
        const char* nm = HwStr(b + 8);
        if (nm[0] == 0) continue;
        if (strstr(nm, "CPU") && !strstr(nm, "GPU") && !strstr(nm, "SSD"))
        {
            cpuSensor = HwU32(b);
            break;
        }
    }
    if (cpuSensor == 0xFFFFFFFFu) return false;

    g_hwPkgOff = 0; g_hwNCore = 0;
    size_t exactPkg = 0, anyPkg = 0, anyCpu = 0, firstC = 0;
    int dbg = 0;
    for (DWORD i = 0; i < nR; i++)
    {
        size_t b = (size_t)offR + (size_t)i * szR;
        if (HwU32(b) != cpuSensor) continue;
        const char* lb = HwStr(b + 8);
        const char* un = HwStr(b + 136);
        if (dbg < 6) { UiLog("hwinfo: 样本[%d] \"%s\" 单位 \"%s\"\n", dbg, lb, un); dbg++; }
        if (!strstr(un, "C")) continue;
        size_t voff = b + szR - 32;             // 末尾四连 double：Value/Min/Max/Avg
        if (!_stricmp(lb, "CPU Package")) { if (!exactPkg) exactPkg = voff; }
        else if (strstr(lb, "Package") || !_stricmp(lb, "CPU (Tctl/Tdie)")) { if (!anyPkg) anyPkg = voff; }
        else if (!_strnicmp(lb, "Core ", 5) && lb[5] >= '0' && lb[5] <= '9') { if (g_hwNCore < 16) g_hwCoreOff[g_hwNCore++] = voff; }
        else if (strstr(lb, "CPU")) { if (!anyCpu) anyCpu = voff; }
        else if (!firstC) firstC = voff;
    }
    // 优先真·封装，其次任何带 Package 的，再次带 CPU 的，最后拿第一条 °C 兜底
    g_hwPkgOff = exactPkg ? exactPkg : (anyPkg ? anyPkg : (anyCpu ? anyCpu : firstC));
    UiLog("hwinfo: 表 %u 传感器/%u 读数 元素 %u/%u 字节，封装偏移=%llu，核心 %d 个\n",
          nS, nR, szS, szR, (unsigned long long)g_hwPkgOff, g_hwNCore);
    return g_hwPkgOff != 0;
}

// ---- 自己唤醒 HWiNFO：共享内存这条路的前提是它得在跑 ----
// 默认不替用户做决定（新装默认关，ini `[hw] wake=1` 才开）。只做三件事：
// 映射打不开、进程也不在、exe 找得到 —— 才拉起；30 分钟最多一次，每次写日志。
// 本进程是提权态，拉起来的 HWiNFO 也带管理员权限，不需要再弹 UAC。
static bool  g_hwWakeOn = false;
static bool  g_hwWokeOnce = false;   // 每次开机最多拉一次，别跟用户抢

// `[hw] wake=1` 才允许软件自己拉起 HWiNFO；默认关，不替用户决定要不要常驻一个 30 MB 的第三方。
static void HwLoadCfg(void)
{
    g_hwWakeOn = IniGet(L"hw", L"wake", 0) != 0;
    UiLog("hwinfo: wake=%d（ini [hw] wake=1 才自己拉起）\n", (int)g_hwWakeOn);
}

static bool HwProcRunning(void)
{
    DWORD pids[1024], n = 0;
    if (!EnumProcesses(pids, sizeof(pids), &n)) return false;
    int cnt = (int)(n / sizeof(DWORD));
    for (int i = 0; i < cnt; i++)
    {
        if (!pids[i]) continue;
        HANDLE hp = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pids[i]);
        if (!hp) continue;
        wchar_t img[MAX_PATH] = L"";
        DWORD sz = MAX_PATH;
        bool hit = false;
        if (QueryFullProcessImageNameW(hp, 0, img, &sz))
        {
            const wchar_t* leaf = wcsrchr(img, L'\\');
            leaf = leaf ? leaf + 1 : img;
            if (!_wcsicmp(leaf, L"HWiNFO64.exe") || !_wcsicmp(leaf, L"HWiNFO32.exe")) hit = true;
        }
        CloseHandle(hp);
        if (hit) return true;
    }
    return false;
}

static void HwWake(void)
{
    if (!g_hwWakeOn) return;
    if (g_hwWokeOnce) return;
    g_hwWokeOnce = true;

    if (HwProcRunning())
    {
        UiLog("hwinfo: 进程在跑但共享内存打不开（Shared Memory 没勾，或免费版 12 小时到点自动关）\n");
        return;
    }
    static const wchar_t* kPath[] = {
        L"C:\\Program Files\\HWiNFO64\\HWiNFO64.exe",
        L"C:\\Program Files (x86)\\HWiNFO64\\HWiNFO64.exe",
        L"C:\\Program Files\\HWiNFO\\HWiNFO64.exe",
    };
    for (size_t i = 0; i < sizeof(kPath) / sizeof(kPath[0]); i++)
    {
        if (GetFileAttributesW(kPath[i]) == INVALID_FILE_ATTRIBUTES) continue;
        INT_PTR r = (INT_PTR)ShellExecuteW(NULL, L"open", kPath[i], NULL, NULL, SW_SHOWNORMAL);
        UiLog("hwinfo: 映射不在，拉起 %ls (ret=%lld)\n", kPath[i], (long long)r);
        return;
    }
    UiLog("hwinfo: 找不到 HWiNFO64.exe，保持静默\n");
}

// 没开就隔 15 秒试一次；开了以后每拍只读一个值。
static void HwEnsure(void)
{
    if (g_hwMap) return;
    DWORD now = GetTickCount();
    if (g_hwTryAt && now - g_hwTryAt < 15000) return;
    g_hwTryAt = now;
    HANDLE h = OpenFileMappingW(FILE_MAP_READ, FALSE, L"Global\\HWiNFO_SENS_SM2");
    if (!h) h = OpenFileMappingW(FILE_MAP_READ, FALSE, L"Local\\HWiNFO_SENS_SM2");
    if (!h) { HwWake(); return; }
    BYTE* p = (BYTE*)MapViewOfFile(h, FILE_MAP_READ, 0, 0, 0);
    if (!p) { CloseHandle(h); return; }
    g_hwMap = h; g_hwBase = p;
    if (HwScan())
    {
        double v = HwF64(g_hwPkgOff);
        UiLog("hwinfo: 共享内存接上，封装 %.1f℃，%d 个核心温度可用\n", v, g_hwNCore);
    }
    else
    {
        UiLog("hwinfo: 映射在但没有 CPU 温度项（Shared Memory 未勾选？）\n");
        HwClose();
    }
}

static void HwPoll(void)
{
    if (!g_hwMap || !g_hwPkgOff) return;
    double v = HwF64(g_hwPkgOff);
    if (v > 0.0 && v < 150.0) g_tempPkg = v;
    else { g_tempPkg = 0; HwClose(); }          // 数据坏了就当断开，下一拍重连
}

// 面板要每核：只在面板可见时调，平时不多读
static int HwReadCores(double* out, int cap)
{
    if (!g_hwMap) return 0;
    int n = 0;
    for (int i = 0; i < g_hwNCore && n < cap; i++)
    {
        double v = HwF64(g_hwCoreOff[i]);
        if (v > 0.0 && v < 150.0) out[n++] = v;
    }
    return n;
}

// ---------------- 状态快照：每秒把本进程已经算好的值推一份出去 ----------------
// 为什么由界面写、外部只读：CPU 要两次采样间隔才算得准，内存/温度散在几个计数器里。
// 外部工具现采一次要 0.7–1 秒，且口径必然和条上不一致；写快照则亚毫秒可读、数字与条上同一份。
static NmShm g_nmShm = { NULL, NULL };
static DWORD g_upAt = 0;

static void NmSnapPush(void)
{
    const MemLedger ledger = LedgerRead();
    if (!g_nmShm.p)
    {
        g_nmShm = nm_shm_create();
        if (!g_nmShm.p) return;
    }
    NmStatus snapshot = {};
    NmStatus* s = &snapshot;
    // 共享映射可能由上一版进程创建；每拍更新 schema，旧 nm.exe 会安全退回现采。
    s->magic = NM_STATUS_MAGIC;
    s->ver = NM_STATUS_VER;
    DWORD now = GetTickCount();
    if (!g_upAt) g_upAt = now;
    s->tick = now ? now : 1;
    s->upSec = (now - g_upAt) / 1000;
    s->uiRunning = 1;
    s->elevated = OptElevated() ? 1u : 0u;
    s->showMode = (uint32_t)(g_showMode < 0 ? 1 : g_showMode);
    s->cpu = g_cpu;
    s->cpuEma = g_cpuEma;
    s->memTotalGB = g_memTotal;
    s->memUsedGB = g_memUsed;
    s->availMB = (g_memTotal - g_memUsed) * 1024.0;
    s->tempPkg = g_tempPkg;
    s->tempSens = g_tValid ? g_temp : 0.0;
    s->sensValid = (!g_sensStale && g_tValid) ? 1u : 0u;
    s->sensErrCode = g_sensErrCode;
    memcpy(s->sensErrReason, g_sensErrReason, sizeof(g_sensErrReason));
    s->tbDeferred = g_tbVisibilityDeferred ? 1u : 0u;
    s->sampCut = g_sampCut;
    s->hwOn = g_hwMap ? 1u : 0u;
    ZeroMemory(s->core, sizeof(s->core));
    s->hwNCore = (uint32_t)HwReadCores(s->core, NM_CORES_MAX);
    s->ledAvailMB = ledger.availMB;
    s->ledStandbyMB = ledger.standbyNormalMB + ledger.standbyReserveMB;
    s->ledFreeZeroMB = ledger.freeZeroMB;
    s->ledCommitMB = ledger.commitMB;
    s->ledCommitLimitMB = ledger.commitLimitMB;
    s->ledNonpagedMB = ledger.nonpagedMB;
    s->ledPagedMB = ledger.pagedMB;
    s->ledPagesIn = ledger.pagesInPerSec;
    s->ledAgeMs = ledger.at ? (uint32_t)(now - ledger.at) : 0xFFFFFFFFu;
    s->guardOn = g_guardOn ? 1u : 0u;
    s->guardState = !g_memoryActionsEnabled ? 2u : (g_guardOn ? 1u : 0u);
    s->cfgAvailMB = g_cfgAvailMB;
    s->cfgPagesIn = g_cfgPagesIn;
    s->cfgStandbyMB = g_cfgStandbyMB;
    s->cfgCooldownS = g_cfgCooldown / 1000;
    s->scene = (uint32_t)ScenView(); s->sceneValid = ScenValid() ? 1u : 0u;
    s->sceneTick = (DWORD)InterlockedCompareExchange(&g_scenAt, 0, 0);
    s->cpuTick = g_cpuInstAt;
    s->queue = AgentQueue(); s->queueTick = (DWORD)InterlockedCompareExchange(&g_queueAt, 0, 0);
    s->uiResponseMs = g_response.last; s->uiResponseTick = g_response.lastAt;
    s->uiPendingTick = NmResponsePending(g_response);
    DWORD maxResponse = 0;
    s->uiResponseN = NmResponseWindow(g_response, now, &maxResponse);
    s->uiResponseMax = maxResponse;
    s->samplerTick = g_sampBeat; s->samplerWorkMs = g_sampLastMs;

    // 句柄账：每秒读两次计数是白送的开销，10 秒取一次就够看出趋势。
    // 5.10.4：GetGuiResources 要枚举整张句柄表，压力下单次实测 2.1 秒，所以只留在这条采样线程里，
    // 结果另存一份全局供面板取用（面板原来自己现采，正是同一个坑）。
    {
        static DWORD at = 0;
        if (!at || now - at >= 10000)
        {
            at = now;
            g_gdiObj  = GetGuiResources(GetCurrentProcess(), GR_GDIOBJECTS);
            g_userObj = GetGuiResources(GetCurrentProcess(), GR_USEROBJECTS);
        }
        s->gdiObj  = g_gdiObj;
        s->userObj = g_userObj;
    }
    nm_shm_write(&g_nmShm, &snapshot);
}

// ================= 任务栏条（两段数字） =================
// 两种挂法：embed = SetParent 进 Shell_TrayWnd（跟随自动隐藏，最像系统自带）；
//           overlay = 独立置顶窗贴在通知区左侧（Explorer 重启也不怕）。
// 任何一步失败自动退回 overlay，不弹窗，只在 ui.log 里留一行原因。
#define CLS_TB   L"NotchMonTaskBar"

static HFONT g_tbFont = NULL;
static int   g_tbW = 0, g_tbH = 26;
static int   g_tbEmbed = 1;          // 1=嵌进任务栏 0=独立贴窗
static bool  g_tbFellBack = false;
static UINT  g_tbTaskbarMsg = 0;
static COLORREF g_tbBg = RGB(31, 31, 31), g_tbFg = RGB(238, 238, 238);
// 上一次真正落到窗口上的布局。1 秒一拍里绝大多数时候位置/尺寸没变，
// 无条件 SetWindowPos(HWND_TOPMOST) 等于每秒叫醒一次外壳与 DWM，纯属自己给自己添堵。
static bool  g_tbLaid = false;
static RECT  g_tbLast = { 0, 0, 0, 0 };
static HWND  g_tbLastParent = NULL;
static HINSTANCE g_tbInst = NULL;   // 重建条子窗口要用（Explorer 重启会把挂在任务栏下的子窗口一起带走）
static DWORD g_tbParkLogged = 0;    // 停靠/自愈日志节流：同一状态 60 秒只记一行
static DWORD g_tbCoverLogged = 0;
static DWORD g_tbRaiseAt = 0;         // 上一次真的去调和 z 序的时刻（5.10.4：抬价 1 秒最多一次）
static int   g_tbPaintSkipped = 0;    // 压力下跳过过重绘：压力落下后补一帧（5.10.4）

// 5.10.4：FindWindow 要沿桌面窗口表找一遍（5.10.3 之后它每秒被调两次，还夹在健康拍里）。
// Explorer 不重启时句柄一直在，缓存 10 秒足够；IsWindow 只查本进程句柄表，不跨进程。
static HWND SysTaskbar(void)
{
    static HWND cached = NULL;
    static DWORD at = 0;
    DWORD now = GetTickCount();
    if (cached && now - at < 10000 && IsWindow(cached)) return cached;
    cached = FindWindowW(L"Shell_TrayWnd", NULL);
    at = now;
    return cached;
}

static void TbPickColors(void)
{
    HKEY k = NULL;
    DWORD v = 0, sz = sizeof(v);
    bool light = false;
    if (RegOpenKeyExW(HKEY_CURRENT_USER, L"Software\\Microsoft\\Windows\\CurrentVersion\\Themes\\Personalize", 0, KEY_READ, &k) == ERROR_SUCCESS)
    {
        if (RegQueryValueExW(k, L"SystemUsesLightTheme", NULL, NULL, (LPBYTE)&v, &sz) == ERROR_SUCCESS) light = (v != 0);
        RegCloseKey(k);
    }
    if (light) { g_tbBg = RGB(243, 243, 243); g_tbFg = RGB(32, 32, 32); }
    else       { g_tbBg = RGB(31, 31, 31);   g_tbFg = RGB(238, 238, 238); }
}

// Option C：只读压力雷达（1 Hz，在外壳线程跑）。只在 commit≥90% 或 available<10% 连续 3 拍时点亮；
// 点亮后只在任务栏条与归因卡片上提示，不清内存、不发通知、不写注册表。取一次进程快照只在点亮/每 60 秒。
static void RadarTick(void)
{
    nmdiag::SysPerf sp; nmdiag::ReadSysPerf(&sp);
    int totalMB = (int)(g_memTotal * 1024.0 + 0.5);
    int availMB = AvailPhysMB();
    int availPct = (totalMB > 0 && availMB > 0) ? (availMB * 100 / totalMB) : 100;
    int commitPct = 0;
    if (sp.ok && sp.commitLimitPages > 0)
        commitPct = (int)(sp.committedPages * 100ull / sp.commitLimitPages);
    bool hot = (commitPct >= 90) || (totalMB > 0 && availPct < 10);
    LONG t = InterlockedCompareExchange(&g_radarTicks, 0, 0);
    LONG c = InterlockedCompareExchange(&g_radarCold, 0, 0);
    if (hot) { if (t < 1000) t++; c = 0; }
    else { if (c < 1000) c++; t = 0; }
    InterlockedExchange(&g_radarTicks, t);
    InterlockedExchange(&g_radarCold, c);
    // 5.10.29：UI 状态（g_radarActive）恒为 0 —— 两天 176 次点亮/176 次回落是纯噪声（alert fatigue）。
    // 判定结果只写 ui.log 的边沿日志（g_radarRaw），条带与卡片不再出现"内存真紧张"。
    int was = (int)InterlockedCompareExchange(&g_radarRaw, 0, 0);
    // 亮：连续 3 拍 hot；灭：点亮后连续 3 拍不 hot（避免单拍抖动）
    int act = (t >= 3 || (was && c < 3)) ? 1 : 0;
    if (act && (!was || GetTickCount() - g_radarRefreshAt > 60000))
    {
        g_radarRefreshAt = GetTickCount();
        wchar_t who[48] = L""; double ws = 0;
        bool got = nmdiag::QuickTopWs(who, 48, &ws);
        const wchar_t* adv = got ? nmdiag::Advise(who) : L"先关不用的程序";
        AcquireSRWLockExclusive(&g_radarLock);
        if (got && who[0]) wcscpy_s(g_radarWho, 48, who);
        else wcscpy_s(g_radarWho, 48, L"系统进程/缓存");
        wcscpy_s(g_radarAdvice, 256, adv);
        ReleaseSRWLockExclusive(&g_radarLock);
    }
    InterlockedExchange(&g_radarCommitPct, commitPct);
    InterlockedExchange(&g_radarAvailPct, availPct);
    if (act != was)
    {
        InterlockedExchange(&g_radarRaw, act);
        UiLog("radar: %s (commit=%d%% avail=%d%% hot_streak=%ld cold_streak=%ld)\n",
              act ? "memory really tight" : "memory pressure cleared", commitPct, availPct, (long)t, (long)c);
    }
    // 只读显示不被噪声打断：UI 状态永远是 0（"谁在吃"仍可从 nm.exe whoeats 手动查）
    InterlockedExchange(&g_radarActive, 0);
}

static void TbText(wchar_t* out, int cap)
{
    if (InterlockedCompareExchange(&g_radarActive, 0, 0) != 0)
    {
        wchar_t who[48] = L"";
        AcquireSRWLockShared(&g_radarLock);
        wcscpy_s(who, 48, g_radarWho);
        ReleaseSRWLockShared(&g_radarLock);
        if (who[0]) swprintf_s(out, cap, L"内存真紧张 · 谁在吃：%ls", who);
        else wcscpy_s(out, cap, L"内存真紧张 · 正在找谁在吃…");
        return;
    }
    DWORD sampleAt = g_cpuInstAt;
    DWORD sampleAge = sampleAt ? GetTickCount() - sampleAt : 0xFFFFFFFFu;
    if (sampleAge > 3000)
    {
        swprintf_s(out, cap, L"系统数据延迟 · CPU / 内存未刷新");
        return;
    }
    double availG = g_memTotal - g_memUsed;
    if (availG < 0) availG = 0;
    double memPct = (g_memTotal > 0) ? (g_memUsed / g_memTotal * 100.0) : 0.0;
    double tp = TempDisplay();
    wchar_t tps[16];
    if (tp > 0) swprintf_s(tps, 16, L"%.0f℃", tp);
    else wcscpy_s(tps, 16, L"温度暂无");
    swprintf_s(out, cap, L"CPU %.0f%% · 内存 %.0f%% · %ls · 可用 %.1fG",
               g_cpuEma, memPct, tps, availG);
}

static void TbFontMake(void)
{
    MkFont(&g_tbFont, 90, FW_NORMAL, L"Segoe UI");   // 9pt，144 DPI 下 18 px，任务栏 48 px 放得下
}

static int g_tbPillW = 0;      // 右端"优化"药丸宽度，TbMeasure 里定

// 5.10.25：条宽按“最长可能出现的一行”定死，不再跟着当前文字每秒变。
// 原来文字一变宽（CPU 9%→100%、可用 9.9G→10.0G）就重测、重排，于是外壳线程每秒
// 一次 SetWindowPos 到 Explorer 的子窗上，整机算满时那次同步调用能堵 4.7 秒
//（ui.log: slow tickbreak … layout=4750 ms）。定宽之后重排只在 DPI/字体/任务栏几何变化时发生。
static void TbMeasure(void)
{
    if (!g_tbFont) TbFontMake();
    static const wchar_t* kMax[] = {
        L"CPU 100% · 内存 100% · 100℃ · 可用 10.0G",
        L"系统数据延迟 · CPU / 内存未刷新",
        L"内存真紧张 · 谁在吃：1234567890123456",
    };
    HDC dc = GetDC(NULL);
    HGDIOBJ old = SelectObject(dc, g_tbFont);
    int maxCx = 0;
    for (int i = 0; i < 3; i++)
    {
        SIZE sz = { 0, 0 };
        GetTextExtentPoint32W(dc, kMax[i], (int)wcslen(kMax[i]), &sz);
        if (sz.cx > maxCx) maxCx = sz.cx;
    }
    SelectObject(dc, old);
    ReleaseDC(NULL, dc);
    // 5.10.29 收尾：摘掉右端「优化」药丸。它名不副实——点了只出一张只读卡片，什么都不改变，
    // 是"这软件在与不在都一样"感受的直接来源（docs/收尾-20261226-停止开发.md）。
    // 宽度置 0 后：TbRenderBar 不画药丸、TbMeasure 不预留位置、点击判定 pt.x>=rc.right 永不成立。
    g_tbPillW = 0;
    g_tbW = maxCx + PX(20) + g_tbPillW;
    if (g_tbW < PX(150)) g_tbW = PX(150);
}

// 任务栏条的双槽离屏帧（5.10.24 R4）：渲染整个搬到外壳线程，界面线程的 WM_PAINT 只做一次 BitBlt。
// R1–R3 把 DrawTextW 留在 UI 线程：宿主 100% CPU 时一次渲染实测 2125–4765 ms
// （ui.log: taskbar: paint stages total=4734 render=4734 blit=0 → slow msg 0x000F 4734 ms），
// 这就是夜间 5 次 ui stall 的全部来源（0x000F 是 WM_PAINT，不是 WM_TIMER；WM_TIMER 是 0x0113）。
// 两个槽位交替：外壳线程只往“未发布”的槽里画，画完原子发布；界面线程只读已发布槽做 BitBlt；
// 仅当界面正在 BitBlt 时外壳线程才跳过这一拍的重画（下一秒再来）。
struct TbFrame { HDC dc; HBITMAP bm; HGDIOBJ old; int w, h; };
static TbFrame g_tbFrame[2] = {};
static volatile LONG g_tbPub = -1;          // 已发布槽位 -1 / 0 / 1
static volatile LONG g_tbBlitActive = 0;    // 界面线程正在 BitBlt
static volatile LONG g_tbFontDirty = 0, g_tbColorDirty = 0;   // 界面线程置位、外壳线程处理
static wchar_t  g_tbFrameText[80] = L"";    // 外壳线程自用：上一帧渲染的文字/配色/尺寸
static COLORREF g_tbFrameBg = 0, g_tbFrameFg = 0;
static int      g_tbFrameW = 0, g_tbFrameH = 0;
static ULONGLONG g_tbPaintSlowUntil = 0;    // 慢画冷却：在此之前 WM_PAINT 只清更新区不重画
static DWORD g_tbLkMs = 0, g_tbSpMs = 0;    // TbLayout 分段探针：取任务栏/托盘几何 vs SetWindowPos

static void TbFrameFree(TbFrame* f)
{
    if (f->dc && f->old) { SelectObject(f->dc, f->old); f->old = NULL; }
    if (f->bm) { DeleteObject(f->bm); f->bm = NULL; }
    if (f->dc) { DeleteDC(f->dc); f->dc = NULL; }
    f->w = 0; f->h = 0;
}

static void TbCacheReset(void)
{
    InterlockedExchange(&g_tbPub, -1);
    TbFrameFree(&g_tbFrame[0]);
    TbFrameFree(&g_tbFrame[1]);
    g_tbFrameText[0] = 0; g_tbFrameW = 0; g_tbFrameH = 0;
    g_tbFrameBg = 0; g_tbFrameFg = 0;
}

// 把整条任务栏条画进任意 DC（缓存 DC 或真实的窗口 DC）：底色 + 数字文字 + 右端“优化”药丸。
static void TbRenderBar(HDC dc, int w, int h, const wchar_t* t)
{
    RECT rc = { 0, 0, w, h };
    HBRUSH br = CreateSolidBrush(g_tbBg);
    FillRect(dc, &rc, br);
    DeleteObject(br);
    SetBkMode(dc, TRANSPARENT);
    SetTextColor(dc, g_tbFg);
    HGDIOBJ old = SelectObject(dc, g_tbFont ? g_tbFont : GetStockObject(DEFAULT_GUI_FONT));
    RECT rcT = rc; rcT.right -= g_tbPillW;
    DrawTextW(dc, t, -1, &rcT, DT_CENTER | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX | DT_END_ELLIPSIS);

    // 右端药丸：点它直接跑优化，点左边开管理页（5.10.29 起宽度为 0，整块跳过）
    if (g_tbPillW > 0)
    {
        RECT rp = { rc.right - g_tbPillW + PX(2), rc.top + PX(5), rc.right - PX(4), rc.bottom - PX(5) };
        bool light = (GetRValue(g_tbBg) > 128);
        HBRUSH pb = CreateSolidBrush(light ? RGB(226, 232, 242) : RGB(56, 62, 72));
        HGDIOBJ ob = SelectObject(dc, pb);
        HGDIOBJ op = SelectObject(dc, GetStockObject(NULL_PEN));
        RoundRect(dc, rp.left, rp.top, rp.right, rp.bottom, PX(8), PX(8));
        SelectObject(dc, ob); SelectObject(dc, op);
        DeleteObject(pb);
        SetTextColor(dc, light ? RGB(40, 84, 160) : RGB(150, 196, 255));
        DrawTextW(dc, L"优化", -1, &rp, DT_CENTER | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX);
    }
    SelectObject(dc, old);
}

// 外壳线程：把这一帧画进“未发布”的槽并原子发布。返回 true 表示有新帧可显示（调用方 InvalidateRect）。
static bool TbPublishFrame(int w, int h, const wchar_t* t)
{
    if (w <= 0 || h <= 0) return false;
    // 界面线程正在从某个槽 BitBlt 时不去动任何槽；等一小会儿，等不到就这一拍不画（下一秒再来）。
    for (int i = 0; i < 100 && InterlockedCompareExchange(&g_tbBlitActive, 0, 0); i++) Sleep(1);
    if (InterlockedCompareExchange(&g_tbBlitActive, 0, 0)) return false;
    int cur = (int)InterlockedCompareExchange(&g_tbPub, 0, 0);
    int work = (cur == 0) ? 1 : 0;
    TbFrame* f = &g_tbFrame[work];
    if (!f->dc || f->w != w || f->h != h)
    {
        TbFrameFree(f);
        HDC sdc = GetDC(NULL);
        if (sdc)
        {
            f->dc = CreateCompatibleDC(sdc);
            if (f->dc)
            {
                f->bm = CreateCompatibleBitmap(sdc, w, h);
                if (f->bm) { f->old = (HGDIOBJ)SelectObject(f->dc, f->bm); f->w = w; f->h = h; }
                else { DeleteDC(f->dc); f->dc = NULL; }
            }
            ReleaseDC(NULL, sdc);
        }
    }
    if (!f->dc) return false;
    const ULONGLONG r0 = GetTickCount64();
    TbRenderBar(f->dc, w, h, t);
    const ULONGLONG rms = GetTickCount64() - r0;
    if (rms >= 100) UiLog("taskbar: shell render %llu ms (%dx%d)\n", (unsigned long long)rms, w, h);
    wcscpy_s(g_tbFrameText, 80, t);
    g_tbFrameBg = g_tbBg; g_tbFrameFg = g_tbFg; g_tbFrameW = w; g_tbFrameH = h;
    InterlockedExchange(&g_tbPub, work);
    return true;
}

static void TbPaint(void)
{
    if (!g_tb) return;
    const ULONGLONG paintStart = GetTickCount64();
    // 压力闸（5.10.4）：条子是 Shell_TrayWnd 的子窗，它的重绘要跟 Explorer 的窗口管理打交道。
    // 实测整机算满时这一支 WM_PAINT 吃掉 7125 ms（ui.log: slow msg 0x000F 7125 ms NotchMonTaskBar）。
    // CPU 到 85% 起就不画；判据过期（5.10.24 R3）也按压力算；慢画冷却期内（R4）同样不画：
    // 只清更新区（ValidateRect，不取 DC）。少一格数字换不掉一次停顿——这正是这套工具的定义。
    if (CpuPressed() || GetTickCount64() < g_tbPaintSlowUntil)
    {
        ValidateRect(g_tb, NULL);
        if (!g_tbPaintSkipped) UiLog("taskbar: paint skipped under pressure; previous frame may be stale\n");
        g_tbPaintSkipped = 1;
        return;
    }
    if (g_tbPaintSkipped)
    {
        g_tbPaintSkipped = 0;
        UiLog("taskbar: paint resumed after pressure\n");
    }

    // 界面线程只做一件事：把外壳线程发布的帧 BitBlt 到窗口 DC。不再有 DrawTextW、不再有字体排版。
    PAINTSTRUCT ps; HDC dc = BeginPaint(g_tb, &ps);
    const int idx = (int)InterlockedCompareExchange(&g_tbPub, 0, 0);
    int bw = 0, bh = 0;
    const ULONGLONG blitStart = GetTickCount64();
    if ((idx == 0 || idx == 1) && g_tbFrame[idx].dc)
    {
        TbFrame* f = &g_tbFrame[idx];
        InterlockedExchange(&g_tbBlitActive, 1);
        bw = f->w; bh = f->h;
        BitBlt(dc, 0, 0, bw, bh, f->dc, 0, 0, SRCCOPY);
        InterlockedExchange(&g_tbBlitActive, 0);
    }
    const ULONGLONG blitMs = GetTickCount64() - blitStart;
    EndPaint(g_tb, &ps);
    const ULONGLONG paintMs = GetTickCount64() - paintStart;
    if (paintMs >= 100)
        UiLog("taskbar: paint stages total=%llu blit=%llu ms frame=%d (%dx%d)\n",
              (unsigned long long)paintMs, (unsigned long long)blitMs, idx, bw, bh);
    if (paintMs >= 250)
    {
        ULONGLONG cool = paintMs * 6;
        if (cool < 2000) cool = 2000;
        if (cool > 30000) cool = 30000;
        g_tbPaintSlowUntil = GetTickCount64() + cool;
        UiLog("taskbar: slow paint %llu ms, back off %llu ms\n", (unsigned long long)paintMs, (unsigned long long)cool);
    }
}

// 算出该在哪、要不要挂到任务栏上；返回 false 表示任务栏当前不可见（自动隐藏/全屏）
static bool TbLayout(void)
{
    // 任务栏条也只有一个可见性判据：用户选择任务栏形态且没有手动隐藏。
    // 文本变化、DPI、Explorer 重启等路径都会经过这里，不能让 SWP_SHOWWINDOW
    // 把 ToggleVisible() 隐藏的条子重新拉出来。
    if (g_showMode != 1 || !g_visible)
    {
        if (g_tb && IsWindowVisible(g_tb)) ShowWindow(g_tb, SW_HIDE);
        return false;
    }
    const DWORD lk0 = GetTickCount();
    HWND tk = SysTaskbar();
    if (!tk || !IsWindowVisible(tk)) return false;

    RECT rcBar; GetWindowRect(tk, &rcBar);
    RECT rcTray = rcBar;
    HWND tray = FindWindowExW(tk, NULL, L"TrayNotifyWnd", NULL);
    if (tray) GetWindowRect(tray, &rcTray);
    g_tbLkMs = GetTickCount() - lk0;

    int barH = rcBar.bottom - rcBar.top;
    if (barH <= 0) barH = g_tbH;
    g_tbH = barH;

    int x = rcTray.left - g_tbW - PX(6);
    if (x < rcBar.left + PX(2)) x = rcBar.left + PX(2);   // 托盘被挤到最左：贴住任务栏左缘，不要整条消失

    bool embedded = false;
    if (g_tbEmbed && !g_tbFellBack)
    {
        if (GetParent(g_tb) != tk)
        {
            if (SetParent(g_tb, tk))
            {
                LONG st = GetWindowLongW(g_tb, GWL_STYLE);
                SetWindowLongW(g_tb, GWL_STYLE, (st | WS_CHILD) & ~WS_POPUP);
                UiLog("taskbar: embedded into Shell_TrayWnd\n");
            }
            else
            {
                g_tbFellBack = true;
                UiLog("taskbar: SetParent failed err=%lu, fallback to overlay\n", GetLastError());
            }
        }
        embedded = (GetParent(g_tb) == tk);
    }

    if (embedded)
    {
        POINT pt = { x, rcBar.top };
        ScreenToClient(tk, &pt);
        RECT want = { pt.x, pt.y, pt.x + g_tbW, pt.y + g_tbH };
        if (!g_tbLaid || g_tbLastParent != tk || !EqualRect(&want, &g_tbLast) || !IsWindowVisible(g_tb))
        {
            const DWORD sp0 = GetTickCount();
            SetWindowPos(g_tb, HWND_TOP, pt.x, pt.y, g_tbW, g_tbH, SWP_NOACTIVATE | SWP_SHOWWINDOW);
            g_tbSpMs = GetTickCount() - sp0;
            g_tbLast = want; g_tbLastParent = tk; g_tbLaid = true;
        }
    }
    else
    {
        if (GetParent(g_tb) != NULL)
        {
            SetParent(g_tb, NULL);
            LONG st = GetWindowLongW(g_tb, GWL_STYLE);
            SetWindowLongW(g_tb, GWL_STYLE, (st | WS_POPUP) & ~WS_CHILD);
            UiLog("taskbar: detached, overlay mode\n");
        }
        // 独立贴窗：按任务栏朝向算位置（底/顶/左/右都跟得住），高度贴满任务栏，
        // 视觉上和系统自带的一致；Explorer 重启、换边、改缩放都走 WM_SETTINGCHANGE 重排。
        bool horiz = (rcBar.right - rcBar.left) >= barH;
        int px = 0, py = 0, pw = g_tbW, ph = g_tbH;
        if (horiz)
        {
            px = rcTray.left - g_tbW - PX(6);
            if (rcTray.left <= rcBar.left + g_tbW) px = rcBar.left + PX(2);   // 托盘被挤到左边时兜底
            py = rcBar.top;
        }
        else
        {
            px = rcBar.left;
            py = rcTray.top - g_tbH - PX(6);
            if (py <= rcBar.top) py = rcBar.top + PX(2);
            pw = rcBar.right - rcBar.left;
        }
        RECT want = { px, py, px + pw, py + ph };
        if (!g_tbLaid || g_tbLastParent != NULL || !EqualRect(&want, &g_tbLast) || !IsWindowVisible(g_tb))
        {
            const DWORD sp0 = GetTickCount();
            SetWindowPos(g_tb, HWND_TOPMOST, px, py, pw, ph,
                         SWP_NOACTIVATE | SWP_SHOWWINDOW);
            g_tbSpMs = GetTickCount() - sp0;
            g_tbLast = want; g_tbLastParent = NULL; g_tbLaid = true;
        }
    }
    return true;
}

static void TbShow(void)
{
    if (!g_tb) return;
    if (g_showMode != 1 || !g_visible)
    {
        ShowWindow(g_tb, SW_HIDE);
        return;
    }
    TbPickColors();
    TbFontMake();
    TbMeasure();
    if (TbLayout())
    {
        ShowWindow(g_tb, SW_SHOWNOACTIVATE);
        InvalidateRect(g_tb, NULL, FALSE);
    }
    else ShowWindow(g_tb, SW_HIDE);
}

static void TbHide(void) { if (g_tb) ShowWindow(g_tb, SW_HIDE); }

// 建条子窗口。启动时建一次，之后窗口没了（Explorer 重启带走 / 被别的东西 DestroyWindow）
// 还要能照同一套参数再建出来，所以单独抽成一个函数。
static HWND TbMake(void)
{
    HWND tk = SysTaskbar();
    HWND h = NULL;
    if (g_tbEmbed && !g_tbFellBack && tk)
        h = CreateWindowExW(0, CLS_TB, L"NotchMonTaskBar", WS_CHILD,
                            0, 0, 10, 10, tk, NULL, g_tbInst, NULL);
    if (!h)
        h = CreateWindowExW(WS_EX_TOOLWINDOW | WS_EX_TOPMOST | WS_EX_NOACTIVATE,
                            CLS_TB, L"NotchMonTaskBar", WS_POPUP,
                            0, 0, 10, 10, NULL, NULL, g_tbInst, NULL);
    return h;
}

// 自愈第一步：窗口还在不在。原来只在 WinMain 里建一次，一旦句柄失效，
// 后面无数个 if (!g_tb) return; 就变成永久静默 —— 条子再也不会回来。
static bool TbEnsure(void)
{
    if (g_tb && IsWindow(g_tb)) return true;
    if (!g_tbInst) return false;
    g_tb = TbMake();
    g_tbLaid = false;
    g_tbLastParent = NULL;
    if (!g_tb)
    {
        UiLog("taskbar: recreate failed err=%lu\n", GetLastError());
        return false;
    }
    UiLog("taskbar: bar window recreated (hwnd=%p)\n", (void*)g_tb);
    if (g_showMode == 1) TbShow();
    return true;
}

// 自愈第二步：z 序。条子是独立置顶窗，正好压在任务栏那块；任务栏自己也是置顶窗，
// 它一被抬到最顶（点任务栏、托盘溢出面板、通知弹出、退出全屏）就会把条子整个盖住。
// 这时 IsWindowVisible 仍然是 1，人却什么都看不见 —— 之前只在每 10 拍才重申一次置顶，
// 于是"有时在、有时没了"，观感就是不稳定。
static bool TbCoveredBy(void)
{
    RECT me;
    if (!g_tb || !GetWindowRect(g_tb, &me)) return false;
    POINT mid = { (me.left + me.right) / 2, (me.top + me.bottom) / 2 };
    int n = 0;
    // 沿 z 序往上走：比我们更靠前的窗口才可能真盖住我们；普通（非置顶）窗口不可能排在这里
    for (HWND w = GetWindow(g_tb, GW_HWNDPREV); w && n < 16; w = GetWindow(w, GW_HWNDPREV), n++)
    {
        if (!IsWindowVisible(w) || IsIconic(w)) continue;
        RECT r;
        if (!GetWindowRect(w, &r)) continue;
        if (!PtInRect(&r, mid)) continue;
        wchar_t cls[64] = L"";
        GetClassNameW(w, cls, 64);
        // 自家窗口（刘海条、卡片、面板、消息窗……）不算遮挡：面板开着时它本来就压在条子上方，
        // 跟它抢 z 序只会把条子画到面板脸上
        if (wcsncmp(cls, L"NotchMon", 8) == 0) continue;
        return true;
    }
    return false;
}

static void TbRaise(bool underPressure = false)
{
    if (!g_tb || !IsWindowVisible(g_tb)) return;
    // 压力闸（5.10.4）：这一段要沿 z 序问十几个窗口（其中不少属于 Explorer 进程），
    // 探到被盖住后那句 SetWindowPos 是同步跨进程调用——整机算满时会让我们等好几秒。
    // 实测 5.10.3 之后的残留那次 5250 ms 停摆就落在 1 Hz 健康拍上（ui.log: slow timer12）。
    // 条子被盖住只是这一秒看不到数字；为了它赌一次停顿，正是这个工具要消灭的东西。
    // 压力闸保护的是 z 序遍历（会查询 Explorer 窗口）与布局。
    // 低内存/高 CPU 时不遍历窗口，只把本进程 overlay 以 1 Hz 上限重申为 topmost，
    // 防止 Shell_TrayWnd 盖住条窗后，昂贵的遮挡检查又被压力闸永久跳过。
    if (underPressure)
    {
        DWORD now = GetTickCount();
        if (g_tbRaiseAt && now - g_tbRaiseAt < 1000) return;
        g_tbRaiseAt = now ? now : 1;
        SetWindowPos(g_tb, HWND_TOPMOST, 0, 0, 0, 0,
                     SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE | SWP_NOOWNERZORDER);
        return;
    }
    if (CpuPressed()) return;
    DWORD now = GetTickCount();
    if (g_tbRaiseAt && now - g_tbRaiseAt < 1000) return;   // 1 秒最多调和一次（150 ms 守卫不必每拍都真去抬）
    g_tbRaiseAt = now ? now : 1;
    if (!TbCoveredBy()) return;
    if (!g_tbCoverLogged || now - g_tbCoverLogged > 60000)
    {
        UiLog("taskbar: covered by a topmost window, raise again\n");
        g_tbCoverLogged = now;
    }
    SetWindowPos(g_tb, HWND_TOPMOST, 0, 0, 0, 0,
                 SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE | SWP_NOOWNERZORDER);
}

// 1 Hz 健康拍。挂在常驻的消息窗上，不挂在条子自己身上 ——
// 挂在条子上时，条子一没，定时器跟着没，自愈逻辑永远等不到下一次机会。
static void TbTick(void)
{
    // HwEnsure/HwPoll 已归采样线程（5.10.4）：MSR 驱动 IOCTL 在压力下也要几百毫秒，
    // 那一拍叫“健康拍”，卡住的是同一条界面线程，照样弹“未响应”。
    //
    // 压力闸（5.10.4）：这一拍里的 TbEnsure / ShowWindow / TbRaise / TbLayout 都在跟 Explorer
    // 的窗口打交道（条子是 Shell_TrayWnd 的子窗），其中 SetWindowPos 是同步调用。
    // 实测整机算满时这一拍吃到 5250 ms（ui.log: slow timer12 … slow msg 0x0113 5250 ms）。
    // 所以压力上到 85% 起就只更数字、不碰窗口；等压力落下去的那一拍自己会补齐
    // （这些复位逻辑本来就是每秒重跑一遍，跳过几次不会留下永久错位）。
    int availMB = AvailPhysMB();
    RadarTick();
    bool pressed = CpuPressed();
    bool deferShell = OptPressureGate(pressed, availMB); // 复用同一压力判据，低内存时不碰 Explorer 窗口
    g_tbLkMs = 0; g_tbSpMs = 0;
    DWORD tk0 = GetTickCount();      // 分段探针（5.10.4）：闸门是开的那一拍要能说出卡在哪一句
    DWORD tkEnsure = 0, tkTaskbar = 0, tkRaise = 0, tkLayout = 0;
    if (deferShell && !g_tbVisibilityDeferred)
        UiLog("taskbar: visibility checks deferred (cpu=%d avail_mb=%d)\n", pressed ? 1 : 0, availMB);
    if (!deferShell && g_tbVisibilityDeferred)
    {
        g_tbVisibilityDeferred = false;
        UiLog("taskbar: visibility checks resumed after pressure\n");
        if (g_tb) InvalidateRect(g_tb, NULL, FALSE);
    }
    if (deferShell) g_tbVisibilityDeferred = true;
    // 5.10.28：压力闸原来连"建窗 + 出数字"一起挡掉。本机 CPU 常年 100%，结果就是
    // 升级后任务栏那条数字整夜不出现，ui.log 里只剩一句 visibility checks deferred。
    // 压力下补两条保底通道：窗口没了就重建并显示（10 s 一次），窗口在就只更新文字
    // （2 s 一次）。遮挡遍历、改位置尺寸这些跨进程 Explorer 调用仍留给压力解除后的那一拍。
    if (deferShell && g_showMode == 1 && g_visible)
    {
        static DWORD stressEnsureAt = 0, stressPaintAt = 0;
        DWORD nowT = GetTickCount();
        if (!g_tb || !IsWindow(g_tb))
        {
            if (!stressEnsureAt || nowT - stressEnsureAt > 10000)
            {
                stressEnsureAt = nowT ? nowT : 1;
                DWORD t0e = GetTickCount();
                if (TbEnsure()) { g_tbLaid = false; TbShow(); }
                UiLog("taskbar: bar ensured under pressure (%lu ms hwnd=%p)\n",
                      (unsigned long)(GetTickCount() - t0e), (void*)g_tb);
            }
        }
        else if (IsWindowVisible(g_tb))
        {
            if (!stressPaintAt || nowT - stressPaintAt > 2000)
            {
                stressPaintAt = nowT ? nowT : 1;
                RECT rc; GetClientRect(g_tb, &rc);
                wchar_t t2[80]; TbText(t2, 80);
                const int w2 = rc.right - rc.left, h2 = rc.bottom - rc.top;
                if (w2 > 0 && h2 > 0 && w2 == g_tbFrameW && h2 == g_tbFrameH
                    && wcscmp(t2, g_tbFrameText) != 0 && TbPublishFrame(w2, h2, t2))
                    InvalidateRect(g_tb, NULL, FALSE);
            }
        }
    }
    // 低内存/高 CPU 时仍保留便宜的遮挡恢复：只在用户选择任务栏形态且条窗
    // 已存在、当前可见时沿 z 序检查；不查询 Shell_TrayWnd、不重排尺寸或位置。
    // 这能让被任务栏盖住的 overlay 自己回到前面，同时保留慢的 Explorer 访问闸。
    if (deferShell && g_showMode == 1 && g_visible && g_tb && IsWindowVisible(g_tb))
        TbRaise(true);
    if (!deferShell)
    {
        // 5.10.24 R4：DPI/配色变化的字体重建、定宽测量与重排都放到这条外壳线程里做，
        // 界面线程的 WM_DPICHANGED / WM_SETTINGCHANGE 只置位，不再在里面 GetDC(NULL)/SetWindowPos。
        if (InterlockedCompareExchange(&g_tbFontDirty, 0, 0))
        {
            InterlockedExchange(&g_tbFontDirty, 0);
            TbFontMake(); TbMeasure(); g_tbLaid = false;
        }
        if (InterlockedCompareExchange(&g_tbColorDirty, 0, 0))
        {
            InterlockedExchange(&g_tbColorDirty, 0);
            TbPickColors();
        }
        if (!TbEnsure()) return;
        tkEnsure = GetTickCount() - tk0;

        DWORD tk1 = GetTickCount();
        HWND tk = SysTaskbar();
        bool tkVis = (tk && IsWindowVisible(tk));
        tkTaskbar = GetTickCount() - tk1;
        if (g_showMode == 1)
        {
            if (!tkVis)
            {
                DWORD now = GetTickCount();
                if (!g_tbParkLogged || now - g_tbParkLogged > 60000)
                {
                    UiLog("taskbar: shell tray absent/hidden (tk=%p), bar park\n", (void*)tk);
                    g_tbParkLogged = now;
                }
                ShowWindow(g_tb, SW_HIDE);
                return;
            }
            g_tbParkLogged = 0;
            if (!IsWindowVisible(g_tb))
            {
                UiLog("taskbar: bar was hidden, re-show\n");
                TbShow();
                return;
            }
            DWORD tk2 = GetTickCount();
            TbRaise();          // 每一拍都查一次有没有被压住，不做无脑 SetWindowPos
            tkRaise = GetTickCount() - tk2;

            DWORD tk3 = GetTickCount();
            TbLayout();
            tkLayout = GetTickCount() - tk3;
        }
    }
    wchar_t t[80]; TbText(t, 80);
    if (!deferShell && g_tb && g_showMode == 1)
    {
        // 5.10.24 R4：外壳线程负责把这一帧画进离屏槽（界面线程里不再有 DrawTextW）。
        // 文字/尺寸/配色与上一帧一致就不重画；有变化才重画并通知界面线程来取这一帧。
        RECT rc; GetClientRect(g_tb, &rc);
        const int w = rc.right - rc.left, h = rc.bottom - rc.top;
        const int pub = (int)InterlockedCompareExchange(&g_tbPub, 0, 0);
        const bool need = pub < 0 || w != g_tbFrameW || h != g_tbFrameH
                          || wcscmp(t, g_tbFrameText) != 0 || g_tbBg != g_tbFrameBg || g_tbFg != g_tbFrameFg;
        if (need && w > 0 && h > 0 && TbPublishFrame(w, h, t))
            InvalidateRect(g_tb, NULL, FALSE);
    }
    DWORD tkAll = GetTickCount() - tk0;
    if (tkAll >= 200)
        UiLog("slow tickbreak %lu ms（ensure=%lu taskbar=%lu raise=%lu layout=%lu lk=%lu setpos=%lu pressed=%d）\n",
              (unsigned long)tkAll, (unsigned long)tkEnsure, (unsigned long)tkTaskbar,
              (unsigned long)tkRaise, (unsigned long)tkLayout, (unsigned long)g_tbLkMs,
              (unsigned long)g_tbSpMs, pressed ? 1 : 0);
}

// 任务栏外壳线程：TbTick 里的 TbEnsure/SysTaskbar/遮挡遍历/SetWindowPos 都是跨进程 Explorer 调用，
// 压在界面消息循环上就是“未响应”。这里以 BELOW_NORMAL 跑健康拍，界面线程只收事件、只重绘。
static DWORD WINAPI TbShellProc(LPVOID)
{
    SetThreadPriority(GetCurrentThread(), THREAD_PRIORITY_BELOW_NORMAL);
    for (;;)
    {
        if (InterlockedCompareExchange(&g_tbShellQuit, 0, 0)) break;
        WaitForSingleObject(g_evTbShell, 1000);
        if (InterlockedCompareExchange(&g_tbShellQuit, 0, 0)) break;
        DWORD t0 = GetTickCount();
        TbTick();
        DWORD d = GetTickCount() - t0;
        if (d >= 200) UiLog("slow timer12 %lu ms（健康拍在外壳线程）\n", d);
    }
    return 0;
}

static void TbShellStart(void)
{
    if (g_thTbShell) return;
    g_evTbShell = CreateEventW(NULL, FALSE, FALSE, NULL);
    if (!g_evTbShell) { UiLog("tb shell: event create failed err=%lu\n", GetLastError()); return; }
    InterlockedExchange(&g_tbShellQuit, 0);
    g_thTbShell = CreateThread(NULL, 0, TbShellProc, NULL, 0, NULL);
    if (!g_thTbShell)
    {
        UiLog("tb shell: create failed err=%lu\n", GetLastError());
        CloseHandle(g_evTbShell); g_evTbShell = NULL;
        return;
    }
}

static bool TbShellStop(void)
{
    if (!g_thTbShell) return true;
    InterlockedExchange(&g_tbShellQuit, 1);
    if (g_evTbShell) SetEvent(g_evTbShell);
    if (!JoinOwned(g_thTbShell, "tb-shell")) return false;
    if (g_evTbShell) { CloseHandle(g_evTbShell); g_evTbShell = NULL; }
    return true;
}

static LRESULT CALLBACK TbProc(HWND h, UINT m, WPARAM w, LPARAM l)
{
    if (g_tbTaskbarMsg && m == g_tbTaskbarMsg)
    {
        // Explorer 重启：原来的父窗口没了，重新找、重新挂
        g_tbFellBack = false;
        UiLog("taskbar: TaskbarCreated received, re-attach\n");
        TbShow();
        return 0;
    }
    switch (m)
    {
    case WM_TIMER:
        return 0;                       // 采样/自愈/刷新都搬到消息窗的 1 Hz 健康拍上了，这里不再接活
    case WM_PAINT: TbPaint(); return 0;
    case WM_ERASEBKGND: return 1;
    case WM_LBUTTONDOWN:
        UiLog("taskbar: down at %d,%d\n", (int)(short)LOWORD(l), (int)(short)HIWORD(l));
        return 0;
    case WM_LBUTTONUP:
        {
            POINT pt; pt.x = (int)(short)LOWORD(l); pt.y = (int)(short)HIWORD(l);
            RECT rc; GetClientRect(h, &rc);
            if (pt.x >= rc.right - g_tbPillW)
            {
                UiLog("taskbar: 药丸按下，只读卡顿归因\n");
                DoOptimize();
                return 0;
            }
            Pan2Open();
            return 0;
        }
    case WM_RBUTTONUP: ShowTrayMenu(); return 0;
    case WM_MOUSEACTIVATE: return MA_NOACTIVATE;
    case WM_DPICHANGED:
        g_dpi = (int)HIWORD(w);
        if (g_dpi < 96) g_dpi = 96;
        // 5.10.24 R4：界面线程只置位。字体重建、定宽测量与 SetWindowPos 都在外壳线程里做
        //（以前这一支在 UI 线程直接 GetDC(NULL)+GetTextExtent+SetWindowPos，满负载时可被拖数秒）。
        InterlockedExchange(&g_tbFontDirty, 1);
        return 0;
    case WM_DISPLAYCHANGE:
        UiLog("taskbar: display change %dx%d, relay\n", (int)LOWORD(l), (int)HIWORD(l));
        g_tbLaid = false;
        TbShow();
        return 0;
    case WM_SETTINGCHANGE:
        InterlockedExchange(&g_tbColorDirty, 1);
        return 0;
    case WM_DESTROY:
        return 0;
    }
    return DefWindowProcW(h, m, w, l);
}

static void SetShowMode(int mode, bool save)
{
    g_showMode = mode;
    if (save && P_INI[0]) WritePrivateProfileStringW(L"ui", L"mode", mode == 1 ? L"taskbar" : (mode == 0 ? L"notch" : L"off"), P_INI);
    if (!g_note) return;
    g_visible = true;            // 手切形态 = “我要看见它”，顺便把全屏自动藏的标记复位
    g_autoHidden = false;
    if (mode != 1) TbHide();
    NoteApply();
    if (mode == 1) TbShow();
    UiLog("show mode -> %d\n", mode);
}

// 一轮优化真正收尾时只走这一处：算可用内存增量、判 100 MB 噪声线、落账、记日志，然后清基线。
// 脚本进程路径与计划任务路径都必须经过它 —— 两条路各写一份的话，数字迟早会分家。
static void FinishOptimizeAccounting(const wchar_t* how)
{
    const MemLedger ledger = LedgerRead();
    if (!(g_expReady && g_optBaseMB >= 0))
    {
        g_optBaseMB = -1; g_optBaseSb = -1; g_optBaseFz = -1;
        return;
    }
    int avNow = AvailPhysMB();
    int sb0 = g_optBaseSb, fz0 = g_optBaseFz;
    int sbNow = (int)(ledger.standbyNormalMB + ledger.standbyReserveMB);
    int fzNow = OptFzNow();
    int d = (fz0 >= 0 && fzNow >= 0) ? (fzNow - fz0) : ((avNow >= 0) ? (avNow - g_optBaseMB) : 0);
    int cut = (sb0 >= 0 && fz0 >= 0 && fzNow >= 0) ? ((sb0 + fz0) - (sbNow + fzNow)) : 0;
    // ok=-1 是“等硬缺页后窗”，不是失败；联合成功判据只在 ExpActFinalize 里落地。
    IoAccQueue(d, cut, -1, how);
    g_optBaseMB = -1; g_optBaseSb = -1; g_optBaseFz = -1;
}

static LRESULT CALLBACK NoteProc(HWND h, UINT m, WPARAM w, LPARAM l)
{
    switch (m)
    {
    case WM_NCHITTEST:
        {   // 只有右端那颗长药丸可点，其余整条照旧穿透
            POINT pt; pt.x = (int)(short)LOWORD(l); pt.y = (int)(short)HIWORD(l);
            ScreenToClient(h, &pt);
            if (PtInRect(&g_gearRect, pt)) return HTCLIENT;
            return HTTRANSPARENT;
        }
    case WM_MOUSEMOVE:
        {
            POINT pt = { (int)(short)LOWORD(l), (int)(short)HIWORD(l) };
            bool in = PtInRect(&g_gearRect, pt) ? true : false;
            if (in && !g_trackLeave)               // 收 WM_MOUSELEAVE 必须每次重新挂
            {
                TRACKMOUSEEVENT tme; ZeroMemory(&tme, sizeof(tme));
                tme.cbSize = sizeof(tme);
                tme.dwFlags = TME_LEAVE;
                tme.hwndTrack = h;
                TrackMouseEvent(&tme);
                g_trackLeave = true;
            }
            if (in != g_hoverIn)
            {
                g_hoverIn = in;
                StartVisual();
            }
            return 0;
        }
    case WM_MOUSELEAVE:
        g_trackLeave = false;
        if (g_hoverIn) { g_hoverIn = false; StartVisual(); }
        return 0;
    case WM_LBUTTONDOWN:
        {   // 自己判双击：不依赖 CS_DBLCLKS（NOACTIVATE 窗口上系统双击消息并不可靠）
            DWORD now = GetTickCount();
            if (g_btnLastDown && (now - g_btnLastDown) <= 450)
            {
                g_btnLastDown = 0;
                UiLog("pill double-click\n");
                g_flash = true; g_flashStart = now;
                StartVisual();
                DoOptimize();                      // 直接跑，不再弹菜单
            }
            else g_btnLastDown = now;
            return 0;
        }
    case WM_LBUTTONDBLCLK:                         // 真收到系统的双击消息也走同一条路
        UiLog("pill dblclk msg\n");
        g_flash = true; g_flashStart = GetTickCount();
        StartVisual();
        DoOptimize();
        return 0;
    case WM_MOUSEACTIVATE:
        return MA_NOACTIVATE;
    case WM_ERASEBKGND:
        return 1;
    case WM_PAINT:
        { PAINTSTRUCT ps; ZeroMemory(&ps, sizeof(ps)); BeginPaint(h, &ps); EndPaint(h, &ps); }
        return 0;
    case WM_NM_LABHINT:
        TrayHintText(L"策略窗口已满", g_labHint);
        return 0;
    case WM_NM_DEEPDONE:
        g_optViaTask = g_deepViaTask;
        if (g_optViaTask) g_optTaskAt = g_deepTaskAt;
        if (g_deepProc) { g_proc = g_deepProc; g_deepProc = NULL; }
        InterlockedExchange(&g_deepPending, 0);
        if (g_deepStatus == 0)
        {
            g_runState = 0;
            wcsncpy_s(g_optNote, 96, g_deepMsg, _TRUNCATE);
            g_optNoteAt = GetTickCount();
            PanToast(g_deepMsg);
            if (g_cardMode == 1 && g_card)
            {
                g_cardMode = 2;
                wcsncpy_s(g_cTitleR, 48, L"未启动", _TRUNCATE);
                wcsncpy_s(g_cSub, 120, g_deepMsg, _TRUNCATE);
                g_cdLeft = 20; g_cdTicks = 0;
                CardPaint();
            }
        }
        else if (g_deepStatus == 2 && g_cardMode == 1 && g_card)
        {
            wcsncpy_s(g_cSub, 120, g_deepMsg, _TRUNCATE);
            CardPaint();
        }
        NmPanelRefresh();
        return 0;
    case WM_NM_CARDIO:
        // w=0：新结果弹卡；w=1：同一动作 75 秒窗回填，只补 CPU 行，不重写回执/倒计时。
        if (CardLoad())
        {
            if (w) CardPaint();
            else CardShow();
        }
        return 0;
    case WM_TIMER:
        g_uiTimer = (LONG)w;            // 停摆时日志能指到具体是哪一拍（1 / 2 / 3 / 4 / 12 / 13）
        if (w == 1)
        {
            // 分段计时（取证用，常驻）：这一拍里每一步都记一下，慢拍时把“是哪一段吃的”写进日志。
            // 之前只报总时长，知道“卡了 2 秒”却不知道“卡在哪”，修完靠猜——所以探针留着，别删。
            DWORD _t0 = GetTickCount();
            DWORD _mD = _t0, _mE = _t0, _mF = _t0, _mG = _t0, _mH = _t0;
            // 5.10.4：CPU/内存/温度/HWiNFO/快照这五件全是“向内核要一次全系统统计”，
            // 已整体交给 SampleThreadProc（1 Hz，BELOW_NORMAL）。界面这一拍不再碰任何系统查询：
            // 实测那一对调用在 8 核满载时单次要 14.7 秒（ui.log: slow timer1 …cpu=14782…），
            // 界面线程撞上就是“应用程序没有响应”。
            // 5.10.3：动作账回填、futile 记账、结果卡轮询（stat + 读文件）、进度读取这四件
            // 全部搬进落盘线程（IoThreadProc）。界面这一拍里再也不开任何文件句柄，
            // 也不进账本临界区 ActCs —— 原来这里正是"点优化就未响应"的正面战场。
            // 结果卡：落盘线程读到新文件后会 PostMessage(WM_NM_CARDIO) 叫界面来解析与弹卡。
            // 进行中卡片每秒刷一次秒表：点了之后马上有东西在动，不用干等两三分钟
            if (g_cardMode == 1 && g_card && IsWindowVisible(g_card))
            {
                DWORD el = (g_runStart && GetTickCount() > g_runStart) ? (GetTickCount() - g_runStart) / 1000 : 0;
                // 只要进度文件还在刷新，就说明脚本活着、只是慢（这一轮的真实情况就是慢），别急着判超时
                bool stillAlive = false;
                {
                    NmProgInfo pi; ProgGet(&pi);       // 内存副本，不再开文件
                    if (pi.ok && pi.age <= 20) stillAlive = true;
                }
                if (el > (stillAlive ? 900u : 300u))
                {
                    g_cardMode = 2;
                    IoKillTask();                        // 复位交给落盘线程：起 schtasks 并等 1.5 s 是它的活
                    wcsncpy_s(g_cTitleR, 48, L"超时", _TRUNCATE);
                    wcsncpy_s(g_cSub, 120, stillAlive ? L"脚本还在跑，但已经超过 15 分钟" : L"进度停了，脚本那边没动静", _TRUNCATE);
                    wcsncpy_s(g_cMute, 180, L"已把这场任务复位（/end），可以再点一次；点看日志能看到停在哪一步", _TRUNCATE);
                    g_cdLeft = 25; g_cdTicks = 0;
                    CardPaint();
                }
                else
                {
                    CardRunText();
                    CardPaint();
                }
            }
            _mD = GetTickCount();

            // 优化脚本进程收尾：只记退出码、放掉句柄，动画自己走完（2.4 秒固定）
            if (g_proc && WaitForSingleObject(g_proc, 0) == WAIT_OBJECT_0)
            {
                DWORD rc = 0;
                GetExitCodeProcess(g_proc, &rc);
                CloseHandle(g_proc);
                g_proc = NULL;
                UiLog("optimize done rc=%lu\n", (unsigned long)rc);

                // 真回收记账：起跑前后的可用内存差，并且必须越过噪声线（≥100 MB）才算"真救"。
                // 5.9.1 之前只判 d>0：脚本刚退出时 ±几十 MB 的抖动都会被记成一次成功，
                // trueSave 一路虚高；反过来真正有效的清理只要当刻可用没收上来，就白干了。
                // 具体算式只在 FinishOptimizeAccounting 里写一份（任务路径共用）。
                FinishOptimizeAccounting(L"脚本进程");

                // 脚本退了但卡片还停在“进行中”：说明它没写出结果（早期报错），说清楚，别让进度牌一直转
                if (g_cardMode == 1 && g_card && IsWindowVisible(g_card))
                {
                    g_cardMode = 2;
                    wcsncpy_s(g_cTitleR, 48, L"已结束", _TRUNCATE);
                    wcsncpy_s(g_cSub, 120, L"脚本已退出，但没有写出结果（多半是中途报错）", _TRUNCATE);
                    wcsncpy_s(g_cMute, 180, L"点看日志能看到卡在哪一步；修好后重跑一次即可", _TRUNCATE);
                    g_cdLeft = 20; g_cdTicks = 0;
                    CardPaint();
                }
            }
            _mE = GetTickCount();

            // 计划任务路径：没有进程句柄可等。脚本收尾的唯一硬信号是它重写了 optimize_result.txt。
            // 15 分钟没等到就当超时（和脚本路径的上限一致），复位任务并把这一轮按 ok=0 落账，不虚报。
            if (g_optViaTask)
            {
                DWORD el = (GetTickCount() - g_optTaskAt) / 1000;

                // 第一关：脚本到底进门没有。任务卡着旧实例时这里会一直是 false，
                // 等到 30 秒就判定"根本没跑"（脚本进门第一件事就是写 state，1 秒内就有），
                // 收掉任务、改走直跑，绝不干等 15 分钟。
                if (!g_optStarted && OptStateFresh())
                {
                    g_optStarted = true;
                    UiLog("optimize task started: state written\n");
                }
                if (!g_optStarted && el > 30)
                {
                    UiLog("optimize task never started in %lu s: fallback to direct script\n", (unsigned long)el);
                    g_optViaTask = false;
                    IoKillTask();                       // 复位（schtasks /end）交给落盘线程，界面不等它
                    // 那一行"开头已写"的待回填行撤掉：这一轮根本没跑，不该在账本里留个永远填不上的空行。
                    // 基线不丢：StartScriptDirect 会按同一口径重新记一次，收尾照旧算内存前后差。
                    IoAbortPending();
                    InterlockedExchange(&g_deepPending, 1);
                    if (!DeepQueue(1)) InterlockedExchange(&g_deepPending, 0);
                    if (g_cardMode == 1 && g_card && IsWindowVisible(g_card))
                    {
                        wcsncpy_s(g_cSub, 120, L"计划任务没起来，直跑请求已交给后台", _TRUNCATE);
                        CardPaint();
                    }
                }
                else if (OptResultFresh())
                {
                    UiLog("optimize task done: result rewritten\n");
                    g_optViaTask = false;
                    FinishOptimizeAccounting(L"计划任务");
                    if (g_cardMode == 1 && g_card && IsWindowVisible(g_card))
                    {
                        g_cardMode = 2;
                        wcsncpy_s(g_cTitleR, 48, L"已结束", _TRUNCATE);
                        wcsncpy_s(g_cSub, 120, L"资源变化已记入动作账；前台响应效果未知", _TRUNCATE);
                        wcsncpy_s(g_cMute, 180, L"要看明细：专业面板的账本卡或 diag\\actions.csv", _TRUNCATE);
                        g_cdLeft = 20; g_cdTicks = 0;
                        CardPaint();
                    }
                    NmPanelRefresh();                    // 面板立刻取到新行，不用等下一拍
                }
                else if (el > 900)
                {
                    UiLog("optimize task timeout %lu s\n", (unsigned long)el);
                    g_optViaTask = false;
                    IoKillTask();                        // 同上：复位动作挪到落盘线程
                    FinishOptimizeAccounting(L"计划任务超时");
                    if (g_cardMode == 1 && g_card && IsWindowVisible(g_card))
                    {
                        g_cardMode = 2;
                        wcsncpy_s(g_cTitleR, 48, L"超时", _TRUNCATE);
                        wcsncpy_s(g_cSub, 120, L"计划任务 15 分钟没写出结果", _TRUNCATE);
                        wcsncpy_s(g_cMute, 180, L"任务已复位（/end），这一轮按未成功落账", _TRUNCATE);
                        g_cdLeft = 25; g_cdTicks = 0;
                        CardPaint();
                    }
                }
            }

            // 全屏自动隐藏只对刘海形态有意义：任务栏条长在任务栏里，全屏时自己就看不见了。
            // 以前这里不判形态，任务栏模式下每次“全屏→退出”都会把刘海条重新 Show 出来。
            if (g_showMode == 0)
            {
                bool fs = IsFullscreenForeground();
                if (fs && g_visible && !g_autoHidden)
                {
                    g_autoHidden = true;
                    UiLog("auto hide: fullscreen\n");
                    NoteApply();
                }
                else if (!fs && g_autoHidden)
                {
                    g_autoHidden = false;
                    UiLog("auto show: fullscreen exit\n");
                    NoteApply();
                }
            }
            else if (g_autoHidden) g_autoHidden = false;
            _mF = GetTickCount();

            if (g_showMode == 0 && !g_autoHidden && g_visible)
            {
                Refresh();                     // HWiNFO 与温度环已在 1 Hz 心跳里统一推进，这里只画

                // 自愈：该显示却不显示（被外部 SW_HIDE、被系统收走、被全屏判定误杀），一拍内拉回来并记账。
                // 任务栏条早就有这条；刘海条以前没有，于是“条没了”只能靠重开程序。
                if (!CpuPressed())
                {
                    if (!IsWindowVisible(h))
                    {
                        NoteApply();
                        UiLog("note: bar was hidden, re-show\n");
                    }
                    static int n = 0;
                    if (++n % 10 == 0)           // 每 10 秒重申置顶，压力拍不调外壳
                        SetWindowPos(h, HWND_TOPMOST, 0, 0, 0, 0,
                                     SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE);
                }
            }
            _mG = GetTickCount();

            // 快照推送（NmSnapPush，含 HwReadCores 与 GetGuiResources）也已搬到采样线程：
            // 句柄计数要枚举整张句柄表，压力下单次实测 2125 ms（slow timer1 里 snap=2125）。
            _mH = GetTickCount();

            // 慢拍才写日志（UiLog 已是异步队列，这里不会再把盘拖进界面线程）。
            // 分段与代码顺序一一对应：哪一段近似等于总时长，就说明卡在那一步。
            {
                DWORD _tot = _mH - _t0;
                if (_tot >= 300)
                    UiLog("slow timer1 %lu ms（card=%lu proc=%lu taskfs=%lu paint=%lu）\n",
                          (unsigned long)_tot,
                          (unsigned long)(_mD - _t0), (unsigned long)(_mE - _mD),
                          (unsigned long)(_mF - _mE), (unsigned long)(_mG - _mF));
            }
        }
        else if (w == 2) AnimStep();
        else if (w == 3) AnimHover();
        else if (w == 4)
        {
            // 5.9.1：采样（IdleSample / ExpSample）已经搬到工作线程，这里只剩轻活——
            // 到点提醒、7 天体检、并发提示。它们只读文件与发布面快照，正常都是个位数毫秒。
            // 仍留一条探针：万一哪天又有东西塞进来，ui.log 会照实写出来，不会悄悄变卡。
            DWORD _t4 = GetTickCount();
            // 实验台文件与进程工作已归 IoThread；这里只保留轻量提示状态。
            AgentTick();
            DWORD _d4 = GetTickCount() - _t4;
            if (_d4 >= 200) UiLog("slow timer4 %lu ms（主循环被这段卡住）\n", _d4);
        }
        return 0;
    case WM_DISPLAYCHANGE:
        g_posX = (GetSystemMetrics(SM_CXSCREEN) - g_w) / 2;
        SetWindowPos(h, HWND_TOPMOST, g_posX, 0, g_w, g_h, SWP_NOACTIVATE);
        return 0;
    case WM_DPICHANGED:
        {
            // 全套尺寸/位图/字体/排版按新 DPI 重建，位置用系统建议的矩形算
            ApplyDpi((int)LOWORD(w), (const RECT*)l);
            return 0;
        }
    case WM_DESTROY:
        PostQuitMessage(0);
        return 0;
    }
    return DefWindowProcW(h, m, w, l);
}

static LRESULT CALLBACK MsgProc(HWND h, UINT m, WPARAM w, LPARAM l)
{
    if (m == WM_NM_RESPONSE) { NmResponseAck(g_response, (DWORD)w, GetTickCount()); return 0; }
    if (m == WM_NM_OPTREQ) {
        // 脚本入口（nm.exe optimize）：与托盘/面板「优化」同一条 DoOptimize()，不新增权限或旁路。
        if (w && !NmPanelIsOpen()) Pan2Open();
        DoOptimize();
        return 0;
    }
    if (m == WM_NM_DIAG) { DiagCardShow(w != 0); return 0; }
    if (m == WM_NM_LABDONE) {
        if (InterlockedCompareExchange(&g_labRequestState, 0, 0) == 2) {
            if (g_labDoneOpenDir && g_labDoneDir[0])
                ShellExecuteW(NULL, L"open", g_labDoneDir, NULL, NULL, SW_SHOWNORMAL);
            g_labDoneOpenDir = 0; g_labDoneDir[0] = 0;
            InterlockedExchange(&g_labRequestState, 0);
        }
        return 0;
    }
    if (g_taskbarMsg && m == g_taskbarMsg)   // 资源管理器重启：托盘图标全没了，重新挂一遍
    {
        UiLog("taskbar created: re-add tray\n");
        TrayAdd();
        return 0;
    }
    switch (m)
    {
    case WM_TRAY:
        // 悬停时系统会不停回 WM_MOUSEMOVE（512），只记真正的按键，别把日志刷满
        if (LOWORD(l) == WM_RBUTTONUP || LOWORD(l) == WM_LBUTTONUP || LOWORD(l) == WM_CONTEXTMENU)
        {
            UiLog("tray cb=%d\n", (int)LOWORD(l));
            ShowTrayMenu();
        }
        return 0;
    case WM_HOTKEY:
        if (w == ID_HOTKEY) ToggleVisible();
        else if (w == ID_HOTKEY_OPT) { UiLog("hotkey optimize\n"); DoOptimize(); }
        return 0;
    case WM_COMMAND:
        switch (LOWORD(w))
        {
        case ID_M_SHOW: ToggleVisible(); return 0;
        case ID_M_OPT:  DoOptimize();    return 0;
        case ID_M_POL:  PolOpen();       return 0;
        case ID_M_PANEL:  Pan2Open();    return 0;
        case ID_M_STATUS: Pan2Open();    return 0;
        case ID_M_SENSON:  RunHidden(L"schtasks.exe /run /tn NotchMonSens");  return 0;
        case ID_M_SENSOFF: RunHidden(L"schtasks.exe /end /tn NotchMonSens");  return 0;
        case ID_M_LOG:     ShellExecuteW(NULL, L"open", P_OPT_LOG, NULL, g_root, SW_SHOWNORMAL); return 0;
        case ID_M_DEEP:
            DoOptimizeDeep();
            return 0;
        case ID_M_QUIT:
            UiLog("quit by tray\n");
            UnregisterHotKey(g_msg, ID_HOTKEY);
            UnregisterHotKey(g_msg, ID_HOTKEY_OPT);
            Shell_NotifyIconW(NIM_DELETE, &g_nid);
            DestroyWindow(g_note);
            PostQuitMessage(0);
            return 0;
        }
        return 0;
    case WM_TIMER:
        if (w == 12)
        {
            // 健康拍的跨进程外壳活全部交给外壳线程，消息窗只发事件，不在 UI 线程上等待 Explorer。
            if (g_evTbShell) SetEvent(g_evTbShell);
            return 0;
        }
        return 0;
    case WM_DESTROY:
        PostQuitMessage(0);
        return 0;
    }
    return DefWindowProcW(h, m, w, l);
}

// ================= 落盘线程（5.10.3） =================
// 只做界面线程不能做的那一类活：碰文件、进账本临界区。它慢几秒没关系——条子、托盘、
// 结果卡都不靠它推进；界面那一拍只读内存副本。
static volatile LONG g_ioQuit = 0;

static void AckWriteIo(void)
{
    HANDLE h = CreateFileW(RESULT_ACK, GENERIC_WRITE, FILE_SHARE_READ, NULL,
                           CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, NULL);
    if (h == INVALID_HANDLE_VALUE) return;
    char t[32] = "ok"; DWORD w = 0;
    WriteFile(h, t, 2, &w, NULL);
    CloseHandle(h);
}

static void OptFilesReadIo(void)
{
    OptFileStamps fs; ZeroMemory(&fs, sizeof(fs));
    fs.res = FileStampOf(P_RESULT, &fs.resAt);
    fs.state = FileStampOf(P_STATE, &fs.stateAt);
    fs.prog = FileStampOf(P_PROG, &fs.progAt);
    EnterCriticalSection(IoCs()); g_optFiles = fs; LeaveCriticalSection(IoCs());
}

static void ProgReadIo(void)
{
    NmProgInfo p; ZeroMemory(&p, sizeof(p));
    wchar_t lbl[40] = L"";
    int tot = 0; long long rem = 0; int age = 9999;
    if (CardProgress(lbl, 40, &tot, &rem, &age))
    {
        p.ok = true;
        wcsncpy_s(p.label, 40, lbl, _TRUNCATE);
        p.total = tot; p.rem = rem; p.age = age;
    }
    EnterCriticalSection(IoCs()); g_progInfo = p; LeaveCriticalSection(IoCs());
}

static void SeedWriteIo(void)
{
    wchar_t lb[40] = L"";
    int sec = 0; long long st = 0;
    EnterCriticalSection(IoCs());
    wcscpy_s(lb, 40, g_ioSeedLabel);
    sec = g_ioSeedSec; st = g_ioSeedStart;
    LeaveCriticalSection(IoCs());
    CardWriteProg(lb, sec, st);
}

static void AccFlushIo(void)
{
    int d = 0, cut = 0, ok = 0;
    wchar_t how[32] = L"?";
    EnterCriticalSection(IoCs());
    d = g_accD; cut = g_accCut; ok = g_accOk;
    wcscpy_s(how, 32, g_accHow);
    LeaveCriticalSection(IoCs());
    ExpAction("clean", "optimize", ok, d);       // 旧 ledger 只能表达“待回填”，不能提前写成联合成功
    ExpActEnd(ok, d);                            // mb 保留 signed 瞬时 FZ 差，ok 由后窗结算
    ExpActFinalize();                            // 窗口没满就先不动，之后由这一拍补
    RespWireSettle("optimize", ScenTag(), g_response.last);   // 动作结算同点：D3 合成帧判定 + 回填/存证
    GuardLog(L"账本 | optimize 收尾(%ls)：FZ/回退可用 %+d MB、待机+零页 %+d MB（%s）",
             how[0] ? how : L"?", d, cut, L"瞬时量已记，等硬缺页后窗联合判定");
}

static void LabRunRequestIo(void)
{
    if (InterlockedCompareExchange(&g_labRequestState, 0, 0) != 1) return;
    if (ShuttingDown()) { InterlockedExchange(&g_labRequestState, 0); return; }
    const int act = g_labRequestAct;
    wchar_t file[MAX_PATH] = L"";
    wcsncpy_s(file, MAX_PATH, g_labRequestFile, _TRUNCATE);
    bool ok = false;
    if (act == 2 || act == 3) {
        wchar_t dir[520] = L"";
        const int rc = ExpExport(dir, 520);
        if (rc > 0) {
            wchar_t msg[300];
            _snwprintf_s(msg, 300, _TRUNCATE, L"已导出：%s（report.md / bundle.json / samples.csv / actions.csv）", dir);
            LabMsgSet(1, msg);
            GuardLog(L"实验 | 导出四件套到 %s", dir);
            g_labDoneOpenDir = 1;
            wcsncpy_s(g_labDoneDir, 520, dir, _TRUNCATE);
            ok = true;
        } else {
            LabMsgSet(2, rc == -1 ? L"导出失败（动作账表头或列数异常）" : L"导出失败（磁盘或权限）");
        }
    } else if (act == 4) {
        wchar_t msg[200] = L"";
        ok = ExpImportFile(file, msg, 200) != 0;
        LabMsgSet(ok ? 1 : 2, msg[0] ? msg : (ok ? L"策略候选已导入" : L"导入失败"));
        if (ok) GuardLog(L"实验 | 导入候选：%s", file);
    } else if (act == 5) {
        ok = LabProbe(true);
    }
    (void)ok; // 详细成功/失败状态在实验台消息中；完成消息负责释放单槽请求。
    InterlockedExchange(&g_labRequestState, 2);
    if (!g_msg || !PostMessageW(g_msg, WM_NM_LABDONE, 0, 0))
        InterlockedExchange(&g_labRequestState, 0);
}

// 退出时不再从一个已返回的文件操作继续整轮。阶段只用于超时诊断，不增加轮询。
static volatile LONG g_ioStage = 0;
static bool IoNext(int stage)
{
    if (ShuttingDown()) return false;
    InterlockedExchange(&g_ioStage, stage);
    return true;
}

// ---- 脚本入口（G3）：nm.exe optimize 写 diag\opt_request.flag，这里每拍（约 1 秒）消费一次 ----
// 只认：普通文件（拒绝重解析点）、写入时间在 15 秒内（旧文件过期即删，防重放）、正文以 "opt=1" 开头。
// 读到即删（一次消费一次派发），然后 PostMessage 到界面线程走 WM_NM_OPTREQ —— 与点击「优化」
// 完全同一条 DoOptimize()，安全闸（NM_MEMORY_ACTIONS_ENABLED）语义不变。正文含 "panel=1" 时
// 先把面板亮出来再动手（D3 需要面板自绘 ack；不开面板的请求只走托盘优化那条路）。
static void OptRequestPollIo(void)
{
    if (!P_OPTREQ[0]) return;
    WIN32_FILE_ATTRIBUTE_DATA d;
    if (!GetFileAttributesExW(P_OPTREQ, GetFileExInfoStandard, &d)) return;
    if (d.dwFileAttributes & FILE_ATTRIBUTE_REPARSE_POINT)
    {
        DeleteFileW(P_OPTREQ);
        UiLog("opt request: reparse point rejected\n");
        return;
    }
    ULARGE_INTEGER ft, now;
    ft.LowPart = d.ftLastWriteTime.dwLowDateTime; ft.HighPart = d.ftLastWriteTime.dwHighDateTime;
    GetSystemTimeAsFileTime((FILETIME*)&now);
    unsigned long long ageMs = now.QuadPart > ft.QuadPart ? (now.QuadPart - ft.QuadPart) / 10000ULL : 0ULL;
    if (ageMs > 15000ULL)
    {
        DeleteFileW(P_OPTREQ);
        UiLog("opt request: stale flag dropped (age=%llu ms)\n", ageMs);
        return;
    }
    char buf[128] = { 0 };
    HANDLE f = CreateFileW(P_OPTREQ, GENERIC_READ, FILE_SHARE_READ, NULL, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, NULL);
    if (f == INVALID_HANDLE_VALUE) return;
    DWORD n = 0;
    BOOL rd = ReadFile(f, buf, sizeof(buf) - 1, &n, NULL);
    CloseHandle(f);
    if (!rd || n >= sizeof(buf)) n = 0;
    buf[n] = 0;
    DeleteFileW(P_OPTREQ);            // 先删再派发：一次请求只消费一次
    if (strncmp(buf, "opt=1", 5) != 0)
    {
        UiLog("opt request: bad body ignored\n");
        return;
    }
    const int panel = strstr(buf, "panel=1") != NULL ? 1 : 0;
    UiLog("opt request: consumed (panel=%d) -> WM_NM_OPTREQ\n", panel);
    if (!PostMessageW(g_msg, WM_NM_OPTREQ, (WPARAM)panel, 0))
        UiLog("opt request: post failed err=%lu\n", GetLastError());
}

static DWORD WINAPI IoThreadProc(LPVOID)
{
    SetThreadPriority(GetCurrentThread(), THREAD_PRIORITY_BELOW_NORMAL);
    if (!IoNext(1)) return 0;
    LabInit();
    if (!IoNext(2)) return 0;
    if (g_expReady)
    {
        int swept = ExpActSweepStale(60);
        if (swept) UiLog("actions: swept %d stale row(s) at startup\n", swept);
    }
    DWORD lastEst = 0;
    for (;;)
    {
        WaitForSingleObject(g_evIo, 1000);
        if (InterlockedCompareExchange(&g_ioQuit, 0, 0)) break;

        if (!IoNext(3)) break;
        LabRunRequestIo();
        OptRequestPollIo();

        // 顺序有讲究：先复位任务、再写进度种子、然后才回读进度——回读才不会读到上一轮的尾巴
        if (InterlockedExchange(&g_ioNeedKill, 0)) KillTaskInstance();
        if (InterlockedExchange(&g_ioNeedSeed, 0)) SeedWriteIo();
        if (!IoNext(4)) break;
        OptFilesReadIo();
        if (!IoNext(5)) break;
        ProgReadIo();
        if (!IoNext(6)) break;
        CardPollIo();
        if (!IoNext(7)) break;
        if (InterlockedExchange(&g_ioNeedAcc, 0)) AccFlushIo();
        if (InterlockedExchange(&g_ioNeedAck, 0)) AckWriteIo();
        if (InterlockedExchange(&g_ioNeedAbort, 0))
        {
            if (ExpActAbort()) UiLog("actions: abort pending row (task never started)\n");
        }
        if (InterlockedExchange(&g_ioNeedDeep, 0)) DeepStartIo();
        if (!IoNext(8)) break;
        LabTickIo();

        // 动作账回填 + futile 结算：原来挂在界面 1 Hz 拍上，现在归这条线程。
        // 两者自带节流（回填 5 秒一次、futile 按行判），放在这里不会把盘刷爆。
        if (!IoNext(9)) break;
        ExpActFinalize();
        if (!IoNext(10)) break;
        FutileTick();

        // 面板的“最近一条动作”：原来是 Panel2Pull 在界面线程里读 actions.csv，
        // 现在由这条线程每秒读一次、发布成缓存（5.10.4）。
        {
            if (!IoNext(11)) break;
            NmActionRow before, ar; ZeroMemory(&ar, sizeof(ar));
            int had = ActLastCache(&before);
            int ok = ExpActLast(&ar);
            ActLastPublish(&ar, ok && ar.t0 > 0);
            if (ok && ar.t1 > 0 && (!had || before.t0 != ar.t0 || before.t1 <= 0) && g_note)
                PostMessageW(g_note, WM_NM_CARDIO, 1, 0);
        }
        {
            if (!IoNext(12)) break;
            int ok = 0, mb = 0; long long ts = 0;
            int valid = ExpLastAction("clean", &ok, &mb, &ts);
            EnterCriticalSection(IoCs());
            g_legacyOk = ok; g_legacyMb = mb; g_legacyTs = ts; g_legacyValid = valid != 0;
            LeaveCriticalSection(IoCs());
        }

        // 整轮时长估计：读 idle_hist.txt，原来在点优化那一刻同步读，现在 60 秒刷一次缓存
        DWORD now = GetTickCount();
        if (!IoNext(13)) break;
        if (!lastEst || now - lastEst > 60000)
        {
            // 上一拍可能正卡在慢盘读取里（实测退出时 stage=13）；退出请求已到就不再开新的一轮读盘。
            if (InterlockedCompareExchange(&g_ioQuit, 0, 0)) break;
            lastEst = now ? now : 1;
            int est = RunEstimateSec();
            EnterCriticalSection(IoCs()); g_runEst = est; LeaveCriticalSection(IoCs());
        }
    }
    return 0;
}

static void IoThreadStart(void)
{
    if (g_thIo) return;
    g_evIo = CreateEventW(NULL, FALSE, FALSE, NULL);
    if (!g_evIo) { UiLog("io thread: event create failed err=%lu\n", GetLastError()); return; }
    g_thIo = CreateThread(NULL, 0, IoThreadProc, NULL, 0, NULL);
    if (!g_thIo)
    {
        UiLog("io thread: create failed err=%lu\n", GetLastError());
        CloseHandle(g_evIo); g_evIo = NULL;
        return;
    }
    UiLog("io thread: started (1 s cadence, below-normal; 界面线程不再落盘)\n");
}

static bool IoThreadStop(void)
{
    if (!g_thIo) return true;
    InterlockedExchange(&g_ioQuit, 1);
    if (g_evIo) SetEvent(g_evIo);
    UiLog("shutdown: io stage=%ld (1 init/2 sweep/3 request/4 stamps/5 progress/6 card/7 writes/8 lab/9 finalize/10 feedback/11 action/12 legacy/13 estimate)\n",
          (long)InterlockedCompareExchange(&g_ioStage, 0, 0));
    // io 线程在慢盘上读 idle_hist/progress 实测可卡 >3 秒；给它 8 秒预算，仍失败才走不可回收退出。
    if (!JoinOwned(g_thIo, "io", 8000)) return false;
    if (g_evIo) { CloseHandle(g_evIo); g_evIo = NULL; }
    return true;
}

// ---------------- 入口 ----------------
// ================= 系统采样线程（5.10.4） =================
// 这条线程只干一件事：把“要问内核/驱动做一次全系统统计”的调用从界面线程彻底搬走。
// 实证（diag\ui.log，8 核 100% 合成负载、点优化那一拍的分段探针）：
//   slow timer1 17547 ms（cpu=14782 hw=0 temp=0 card=2765 proc=0 taskfs=0 paint=0 snap=0）
//   slow timer1 2812 ms（cpu=203 hw=484 temp=0 card=0 proc=0 taskfs=0 paint=0 snap=2125）
// 也就是 GetSystemTimes + GlobalMemoryStatusEx 这一对单次吃掉了 14.7 秒，
// HWiNFO 共享内存读与句柄计数再吃掉 2 秒。它们都要在整机算满/内存吃紧时等内核锁，
// 界面线程撞上一次，Windows 就判“应用程序没有响应”。频率仍是 1 Hz，值仍写原来那几个全局，
// 界面只读不采——这是 5.10.3“界面零落盘”之后同一个方向的第二步：界面零系统查询。
static HANDLE g_evSamp = NULL, g_evSampReady = NULL, g_thSamp = NULL;
static LONG   g_sampQuit = 0;
static volatile LONG g_sampStage = 0;     // 退出超时时点名：1 轮询/2 系统计数/3 硬件/4 提权/5 全屏/6 温度/7 快照

static DWORD WINAPI SampleThreadProc(LPVOID)
{
    // 5.10.24 R4：BELOW_NORMAL 在宿主 100% CPU 时被饿到 3 秒以上（过夜 191 分钟里 715 条
    // slow sampler、≥3 s 184 条、最大 12985 ms）。这条线程每拍只做 1 次 GetSystemTimes/内存/
    // 共享内存读 + 一次 MSR 读，工作量不增，抬到 ABOVE_NORMAL（与界面线程/看门狗同级）
    // 只是让 1 Hz 的短活先于宿主那几千个普通优先级的忙线程拿到时间片。
    SetThreadPriority(GetCurrentThread(), THREAD_PRIORITY_ABOVE_NORMAL);
    DWORD next = GetTickCount();
    bool first = true;
    for (;;)
    {
        if (InterlockedCompareExchange(&g_sampQuit, 0, 0)) break;
        DWORD t0 = GetTickCount();
        InterlockedExchange(&g_sampStage, 1);
        NmResponsePoll(g_response, g_msg, WM_NM_RESPONSE, t0);
        InterlockedExchange(&g_sampStage, 2);
        SampleCpu(); SampleMem(); ReadSens();
        // 退出请求已到：这一拍剩下的内核查询/映射/快照不再做，别让退出白等下一轮。
        if (InterlockedCompareExchange(&g_sampQuit, 0, 0)) break;
        InterlockedExchange(&g_sampStage, 3);
        HwEnsure(); HwPoll();                      // MSR 驱动 IOCTL 与 HWiNFO 映射，别再让界面等
        if (InterlockedCompareExchange(&g_sampQuit, 0, 0)) break;
        // 测量预算：这一拍已经吃满预算就跳过其余重活，保留上一拍好值，不许一次测量拖垮整条链。
        bool over = (GetTickCount() - t0) > SAMP_BUDGET_MS;
        if (over) InterlockedIncrement(&g_sampCut);
        if (!over)
        {
            InterlockedExchange(&g_sampStage, 4);
            OptElevatedRefresh();
            // 全屏自动隐藏只服务于刘海模式；任务栏/关闭模式每秒枚举前台与桌面状态没有可见效果。
            InterlockedExchange(&g_sampStage, 5);
            InterlockedExchange(&g_fullscreenOn,
                                (g_showMode == 0 && FullscreenProbe()) ? 1 : 0);
            static DWORD cfgAt = 0;
            DWORD nowCfg = GetTickCount();
            if (!cfgAt || nowCfg - cfgAt >= 10000) { cfgAt = nowCfg; AutoStartRefresh(); }
        }
        InterlockedExchange(&g_sampStage, 6);
        {
            double tp = TempDisplay();
            if (tp > 0.0 && tp < 125.0) TempRingPush((int)(tp + 0.5));
        }
        InterlockedExchange(&g_sampStage, 7);
        NmSnapPush();                              // 含 HwReadCores 与 GetGuiResources（后者要枚举句柄表）
        InterlockedExchange(&g_sampStage, 0);
        DWORD spent = GetTickCount() - t0;
        g_sampBeat = GetTickCount();
        g_sampLastMs = spent;
        if (spent >= 300)
            UiLog("slow sampler %lu ms（采样线程被内核拖住；界面线程不受影响）\n", (unsigned long)spent);
        if (first) { first = false; if (g_evSampReady) SetEvent(g_evSampReady); }

        next += 1000;
        DWORD now = GetTickCount();
        DWORD wait = (next > now) ? (DWORD)(next - now) : 0;
        if (wait < 100) { wait = 100; next = now + 1000; }   // 真被拖过 1 秒就不再追帧，直接对齐到下一拍
        WaitForSingleObject(g_evSamp, wait);
    }
    return 0;
}

static void SampleThreadStart(void)
{
    if (g_thSamp) return;
    g_evSamp = CreateEventW(NULL, FALSE, FALSE, NULL);
    g_evSampReady = CreateEventW(NULL, FALSE, FALSE, NULL);
    if (!g_evSamp || !g_evSampReady)
    {
        UiLog("sampler: event create failed err=%lu\n", GetLastError());
        if (g_evSamp) { CloseHandle(g_evSamp); g_evSamp = NULL; }
        if (g_evSampReady) { CloseHandle(g_evSampReady); g_evSampReady = NULL; }
        return;
    }
    InterlockedExchange(&g_sampQuit, 0);
    g_thSamp = CreateThread(NULL, 0, SampleThreadProc, NULL, 0, NULL);
    if (!g_thSamp)
    {
        UiLog("sampler: create failed err=%lu\n", GetLastError());
        CloseHandle(g_evSamp); g_evSamp = NULL;
        CloseHandle(g_evSampReady); g_evSampReady = NULL;
        return;
    }
    UiLog("sampler: started (1 s cadence, above-normal; 界面线程不再做系统查询)\n");
}

static bool SampleThreadStop(void)
{
    if (!g_thSamp) return true;
    InterlockedExchange(&g_sampQuit, 1);
    if (g_evSamp) SetEvent(g_evSamp);
    // 主机 100% 负载时采样线程被内核拖住实测 1–7 秒（ui.log: slow sampler）；3 秒预算会在它
    // 自然返回前就判超时。给 8 秒有界预算，仍超时才由 AppWorkersStop 的总预算兜底。
    if (!JoinOwned(g_thSamp, "sampler", 8000)) return false;
    if (g_evSamp) { CloseHandle(g_evSamp); g_evSamp = NULL; }
    if (g_evSampReady) { CloseHandle(g_evSampReady); g_evSampReady = NULL; }
    return true;
}

// ================= 采样工作线程（5.9.1） =================
// 只做两件重活：IdleSample（枚举全表 + 写 idle_hist.txt）与 ExpSample（落 samples.csv）。
// 两者都可能被内存压力拖到 1–2 秒，放在界面线程里就是"条子/面板不动"。
// 界面侧一律通过 IdleSnap() 拿副本，采样线程持锁的时间只有一次 memcpy。
static DWORD WINAPI IdleThreadProc(LPVOID)
{
    // 原来是 LOWEST：整机被算满时采样会被饿到 6 秒才跑完一档（实测 6281 ms），
    // 曲线照样稀。改成 BELOW_NORMAL：仍排在普通用户交互之下一档，但不会被饿死。
    SetThreadPriority(GetCurrentThread(), THREAD_PRIORITY_BELOW_NORMAL);
    DWORD wait = 300;                       // 第一档立刻落（原来要等满 10 秒，启动那一下由界面代跑了）
    for (;;)
    {
        InterlockedExchange(&g_idleStage, 0);
        WaitForSingleObject(g_evIdle, wait);
        wait = 10000;                       // 之后回到 10 秒一档
        if (InterlockedCompareExchange(&g_thQuit, 0, 0)) break;
        DWORD t0 = GetTickCount();
        IdleSample();
        const MemLedger ledger = LedgerRead();
        DWORD s1 = GetTickCount() - t0;              // 这一段是"量机器"：PDH + 逐进程内存
        if (!ShuttingDown() && g_expReady && s1 < 5000 && ledger.at && GetTickCount() - ledger.at < 5000) // 慢采样或退出后不再提交新样本
        {
            g_expSampAt = GetTickCount();
            ExpSample((int)ledger.availMB,
                      (int)(ledger.standbyNormalMB + ledger.standbyReserveMB),
                      (int)ledger.freeZeroMB,
                      (ledger.pagesInPerSec >= 0 && ledger.pagesInPerSec < 500000)
                          ? (int)ledger.pagesInPerSec : -1,
                      (int)ledger.commitMB,
                      (int)(g_cpuEma + 0.5),
                      AgentQueue(), ScenTag());
        }
        DWORD d = GetTickCount() - t0;
        if (d >= 200)
            UiLog("slow sample %lu ms（量机器 %lu · 落盘 %lu；在工作线程里，界面不受影响）\n",
                  d, s1, d - s1);
    }
    InterlockedExchange(&g_idleStage, 5);
    ExpSampleFlush(); // 最后一次生产之后冲刷；耗时也属于线程 join 边界
    return 0;
}

static void IdleThreadStart(void)
{
    if (g_thIdle) return;
    g_evIdle = CreateEventW(NULL, FALSE, FALSE, NULL);
    if (!g_evIdle) { UiLog("idle thread: event create failed err=%lu\n", GetLastError()); return; }
    g_thIdle = CreateThread(NULL, 0, IdleThreadProc, NULL, 0, NULL);
    if (!g_thIdle)
    {
        UiLog("idle thread: create failed err=%lu\n", GetLastError());
        CloseHandle(g_evIdle); g_evIdle = NULL;
        return;
    }
    UiLog("idle thread: started (10 s cadence, below-normal priority)\n");
}

static bool IdleThreadStop(void)
{
    if (!g_thIdle) return true;
    InterlockedExchange(&g_thQuit, 1);
    if (g_evIdle) SetEvent(g_evIdle);
    // IdleSample performs a synchronous whole-process kernel query. Under natural system pressure it can
    // exceed the generic 3 s worker budget; give this telemetry-only owner a bounded 10 s drain window.
    if (!JoinOwned(g_thIdle, "idle", 10000)) return false;
    if (g_evIdle) { CloseHandle(g_evIdle); g_evIdle = NULL; }
    UiLog("idle thread: stopped\n");
    return true;
}

// 退出总预算：发出停止请求后，各 owner 先按自己的有界预算等一拍；若仍超时，不立刻杀进程——
// 被内核/慢盘拖住的线程实测 4.7–7 秒才返回。在总预算剩余时间内再等一次，成功就按 stop 函数
// 相同顺序收尾；总预算也耗尽才进不可回收的进程退出边界（不拆活线程依赖）。
static const ULONGLONG kExitTotalBudgetMs = 15000;

static bool JoinOwnedByDeadline(HANDLE& thread, const char* name, ULONGLONG deadline)
{
    if (!thread) return true;
    ULONGLONG now = GetTickCount64();
    if (now >= deadline) return false;
    return JoinOwned(thread, name, (DWORD)(deadline - now));
}

static void AppWorkersStop(void)
{
    InterlockedExchange(&g_shutdown, 1);
    if (g_evShutdown) SetEvent(g_evShutdown);
    InterlockedExchange(&g_sampQuit, 1); if (g_evSamp) SetEvent(g_evSamp);
    InterlockedExchange(&g_thQuit, 1); if (g_evIdle) SetEvent(g_evIdle);
    InterlockedExchange(&g_ioQuit, 1); if (g_evIo) SetEvent(g_evIo);
    const ULONGLONG pressAt = GetTickCount64();
    const ULONGLONG deadline = pressAt + kExitTotalBudgetMs;

    // 第一轮：全部 owner 已同时收到停止信号，各自用自己的有界预算等一拍。
    bool ledgerOk = JoinOwned(g_thLedger, "ledger");
    bool watchOk = JoinOwned(g_thWatch, "watch");
    // Ledger 仍活着时可能正持有 Refresh owner，不能与它并发回收该句柄。
    bool refreshOk = ledgerOk ? JoinOwned(g_thRefresh, "refresh") : (g_thRefresh == NULL);
    bool fastOk = JoinOwned(g_thFast, "fast");
    bool sampOk = SampleThreadStop();
    bool tbShellOk = TbShellStop();
    bool idleOk = IdleThreadStop();
    if (!idleOk) UiLog("shutdown: idle stage=%ld (0 wait/1 kernel/2 table/3 windows/4 history/5 flush)\n",
                       (long)InterlockedCompareExchange(&g_idleStage, 0, 0));
    bool ioOk = IoThreadStop();

    // 第二轮：第一次超时 ≠ 线程已死。在总预算剩余时间内回等未停的 owner；
    // 成功就按与各 stop 函数相同的收尾顺序释放事件句柄，不再「一超时就 TerminateProcess」。
    if (!(ledgerOk && watchOk && refreshOk && fastOk && sampOk && tbShellOk && idleOk && ioOk))
    {
        UiLog("shutdown: stage1 pending ledger=%d watch=%d refresh=%d fast=%d sampler=%d tbshell=%d idle=%d io=%d (elapsed %lu ms)\n",
              (int)!ledgerOk, (int)!watchOk, (int)!refreshOk, (int)!fastOk, (int)!sampOk, (int)!tbShellOk, (int)!idleOk, (int)!ioOk,
              (unsigned long)(GetTickCount64() - pressAt));
        if (!ledgerOk) ledgerOk = JoinOwnedByDeadline(g_thLedger, "ledger", deadline);
        if (ledgerOk && !refreshOk) refreshOk = JoinOwnedByDeadline(g_thRefresh, "refresh", deadline);
        if (!watchOk) watchOk = JoinOwnedByDeadline(g_thWatch, "watch", deadline);
        if (!fastOk) fastOk = JoinOwnedByDeadline(g_thFast, "fast", deadline);
        if (!sampOk)
        {
            sampOk = JoinOwnedByDeadline(g_thSamp, "sampler", deadline);
            if (sampOk)
            {
                if (g_evSamp) { CloseHandle(g_evSamp); g_evSamp = NULL; }
                if (g_evSampReady) { CloseHandle(g_evSampReady); g_evSampReady = NULL; }
            }
            else UiLog("shutdown: sampler stage=%ld (1 poll/2 cpu/3 hw/4 elev/5 fullscreen/6 temp/7 snap)\n",
                       (long)InterlockedCompareExchange(&g_sampStage, 0, 0));
        }
        if (!tbShellOk)
        {
            tbShellOk = JoinOwnedByDeadline(g_thTbShell, "tb-shell", deadline);
            if (tbShellOk && g_evTbShell) { CloseHandle(g_evTbShell); g_evTbShell = NULL; }
        }
        if (!idleOk)
        {
            idleOk = JoinOwnedByDeadline(g_thIdle, "idle", deadline);
            if (idleOk)
            {
                if (g_evIdle) { CloseHandle(g_evIdle); g_evIdle = NULL; }
                UiLog("idle thread: stopped\n");
            }
            else UiLog("shutdown: idle stage=%ld (0 wait/1 kernel/2 table/3 windows/4 history/5 flush)\n",
                       (long)InterlockedCompareExchange(&g_idleStage, 0, 0));
        }
        if (!ioOk)
        {
            ioOk = JoinOwnedByDeadline(g_thIo, "io", deadline);
            if (ioOk)
            {
                if (g_evIo) { CloseHandle(g_evIo); g_evIo = NULL; }
                UiLog("shutdown: io stage=%ld (late stop)\n", (long)InterlockedCompareExchange(&g_ioStage, 0, 0));
            }
        }
    }
    if (!(ledgerOk && watchOk && refreshOk && fastOk && sampOk && tbShellOk && idleOk && ioOk))
    {
        UiLog("shutdown: owner timeout (budget %lu ms, elapsed %lu ms); ending process without resource teardown; buffered data may be lost\n",
              (unsigned long)kExitTotalBudgetMs, (unsigned long)(GetTickCount64() - pressAt));
        UiLogStop();
        TerminateProcess(GetCurrentProcess(), ERROR_TIMEOUT); // 不终止单个线程，不执行 CRT/DLL 析构
        return;
    }
    UiLog("shutdown: all owners stopped in %lu ms\n", (unsigned long)(GetTickCount64() - pressAt));
    if (g_evShutdown) { CloseHandle(g_evShutdown); g_evShutdown = NULL; }
}

// Response A2 接线（nm_resp_wire）的日志出口：把待结算/ D3 判定结果落进 ui.log。
static void WireLogLine(const char* s) { UiLog("resp-wire: %s\n", s); }

int WINAPI wWinMain(HINSTANCE inst, HINSTANCE, LPWSTR, int)
{
    InitPaths();      // 先按 exe 位置把所有绝对路径算出来，后面一律不再写死
#ifndef NM_DIAGNOSTIC
    // 写入型调试入口只允许独立诊断构建，防止第二实例污染正式 data/ini/共享状态。
    if (wcsstr(GetCommandLineW(), L"--panel") || wcsstr(GetCommandLineW(), L"--derive=")) return 2;
#endif

    // 命令行旁路：/status 或 --status 打印当前状态后退出（给人和 AI 看；不建窗口、不碰单实例）
    // GUI 子系统天生没有自己的控制台：先争取附着到父进程控制台，拿不到就退回 CONOUT$，
    // 被重定向到文件/管道时直接用继承来的标准句柄。三种情况都试过才敢说“打不出来”。
    {
        LPWSTR cl0 = GetCommandLineW();
        if (cl0 && (wcsstr(cl0, L"/status") || wcsstr(cl0, L"--status")))
        {
            AttachConsole(ATTACH_PARENT_PROCESS);
            HANDLE hOut = GetStdHandle(STD_OUTPUT_HANDLE);
            DWORD ft = hOut ? GetFileType(hOut) : FILE_TYPE_UNKNOWN;
            if (!hOut || hOut == INVALID_HANDLE_VALUE || ft == FILE_TYPE_UNKNOWN)
            {
                HANDLE c = CreateFileW(L"CONOUT$", GENERIC_WRITE, FILE_SHARE_WRITE, NULL, OPEN_EXISTING, 0, NULL);
                if (c != INVALID_HANDLE_VALUE) SetStdHandle(STD_OUTPUT_HANDLE, c);
            }
            int rc = nm_run_cli(cl0);
            if (ft == FILE_TYPE_DISK) FlushFileBuffers(GetStdHandle(STD_OUTPUT_HANDLE));
            return rc;
        }
    }

    // 命令行旁路：--snap <文件> 写全表快照（判闲用），--avail <文件> 只写可用内存；
    // 做完立刻退出，不建窗口、不装托盘，也不碰单实例互斥（本来就是一次性的）
    {
        LPWSTR cl = GetCommandLineW();
        const wchar_t* s1 = cl ? wcsstr(cl, L"--snap") : NULL;
        const wchar_t* s2 = cl ? wcsstr(cl, L"--avail") : NULL;
        if (s1 || s2)
        {
            wchar_t path[MAX_PATH] = L"";
            const wchar_t* s = (s1 ? s1 + 6 : s2 + 7);
            while (*s == L' ' || *s == L'\t' || *s == L'=') s++;
            int n = 0;
            if (*s == L'"') { s++; while (*s && *s != L'"' && n < MAX_PATH - 1) path[n++] = *s++; }
            else { while (*s && *s != L' ' && *s != L'\t' && n < MAX_PATH - 1) path[n++] = *s++; }
            path[n] = 0;
            return IdleSnapOnce(path, s2 != NULL) ? 0 : 1;
        }
    }
    // PER_MONITOR_AWARE_V2，失败才回退；否则坐标被系统按 150% 再放大一次
    {
        typedef BOOL (WINAPI *fn_spdac)(HANDLE);
        HMODULE u = GetModuleHandleW(L"user32.dll");
        fn_spdac f2 = u ? (fn_spdac)(void*)GetProcAddress(u, "SetProcessDpiAwarenessContext") : NULL;
        if (!f2 || !f2((HANDLE)-4)) SetProcessDPIAware();
    }

    // 界面线程抬一档（5.10.4）：整机被别的进程占满时，同优先级线程要排队等 CPU，
    // 实测我等一条消息能等 5–7 秒（ui.log: ui stall 2109–3079 ms + recovered after 6735 ms，
    // 同一段里 watchdog delayed 3031/4391/5938 ms —— 连每 500 ms 醒一次的看门狗都晚醒）。
    // 这一档只有一点代价：界面线程醒过来插队一次，它其余时间都睡在 GetMessage 里，不占 CPU。
    // 一个 1 秒才动一下的窗口，如果连“动一下”都要排在 8 个忙等线程后面，那它迟早会被判定未响应。
    SetThreadPriority(GetCurrentThread(), THREAD_PRIORITY_ABOVE_NORMAL);
    g_evShutdown = CreateEventW(NULL, TRUE, FALSE, NULL);
    if (!g_evShutdown) return ERROR_NOT_ENOUGH_MEMORY;

    // 调试口：NotchMon.exe --panel 单独开管理页（不挂托盘、不过单实例闸门，用来截图验版式）
    // --panel2 是新版两态面板（ADR-7）：同一套初始化，只是换成 NmPanelOpen
    // --derive=<ver>：只跑一次"单键候选派生"，把结果写 ui.log 后退出（自检用，不开窗）
    if (wcsstr(GetCommandLineW(), L"--derive="))
    {
        const wchar_t* dv = wcsstr(GetCommandLineW(), L"--derive=") + 9;
        char vb[40] = { 0 };
        WideCharToMultiByte(CP_ACP, 0, dv, -1, vb, sizeof(vb), NULL, NULL);
        LabInit();
        wchar_t dm[200] = L"";
        int made = ExpDerivePair(vb, dm, 200);
        char m8[400] = { 0 };
        WideCharToMultiByte(CP_UTF8, 0, dm, -1, m8, sizeof(m8), NULL, NULL);
        UiLog("derive(%s): made=%d msg=%s\n", vb, made, m8);
        return 0;
    }
    // 调试口：--gate 只跑一次"脚本安全闸"，把结论打到控制台与 ui.log 后退出（不开窗、不碰托盘）
    // 用途：验收"往脚本里塞一条 Stop-Service 会不会被当场拒"，不用真去点深度扫描。
    if (wcsstr(GetCommandLineW(), L"--gate"))
    {
        AttachConsole(ATTACH_PARENT_PROCESS);
        HANDLE hOut = GetStdHandle(STD_OUTPUT_HANDLE);
        if (!hOut || hOut == INVALID_HANDLE_VALUE || GetFileType(hOut) == FILE_TYPE_UNKNOWN)
        {
            HANDLE c = CreateFileW(L"CONOUT$", GENERIC_WRITE, FILE_SHARE_WRITE, NULL, OPEN_EXISTING, 0, NULL);
            if (c != INVALID_HANDLE_VALUE) SetStdHandle(STD_OUTPUT_HANDLE, c);
        }
        bool ok = ScriptGateOK();
        printf("gate: %s\n", ok ? "PASS" : "REFUSED");
        FlushFileBuffers(GetStdHandle(STD_OUTPUT_HANDLE));
        return ok ? 0 : 2;
    }
    if (wcsstr(GetCommandLineW(), L"--panel"))
    {
        UiLogStart();
        HDC dc0 = GetDC(NULL);
        if (dc0) { g_dpi = GetDeviceCaps(dc0, LOGPIXELSX); ReleaseDC(NULL, dc0); }
        if (g_dpi < 96) g_dpi = 96;
        g_dcScreen = GetDC(NULL);
        IdleLoadHist();                      // 单开也把采样历史读进来，截图才是真实数字
        LoadGuardCfg();                      // 调试口没有正常启动段，这里先建参数缓存
        IdleThreadStart();                   // 单开调试口也走同一个采样线程（否则进程表永远是空的）
        SampleThreadStart();                 // 面板要的那几个数（CPU/内存/温度/句柄）也归采样线程
        IoThreadStart();                     // 实验台/最近动作缓存与深度任务都走同一后台通道
        g_thLedger = CreateThread(NULL, 0, LedgerThread, NULL, 0, NULL);
        Pan2Open();
        MSG mq;
        while (GetMessageW(&mq, NULL, 0, 0) > 0)
        {
            g_uiMsg = (LONG)mq.message; InterlockedIncrement(&g_uiBeat); g_uiBeatAt = (LONG)GetTickCount();
            TranslateMessage(&mq); DispatchMessageW(&mq);
        }
        AppWorkersStop();
        if (!UiLogStop()) TerminateProcess(GetCurrentProcess(), ERROR_TIMEOUT);
        return 0;
    }

    // 单实例：两个界面进程会各画一张卡片、各挂一个托盘图标，屏幕上看就是“几张卡叠在一起”
    {
        static HANDLE mtx = NULL;
        mtx = CreateMutexW(NULL, TRUE, NM_INSTANCE_MUTEX);
        if (mtx && GetLastError() == ERROR_ALREADY_EXISTS)
        {
            FILE* f = _wfopen(P_UI_LOG, L"a, ccs=UTF-8");
            if (f) { fwprintf(f, L"second instance blocked, exiting\n"); fclose(f); }
            // 双击第二下不再是“毫无反应”：闪一下已经在跑的那只条子。
            // 只闪，绝不代它改可见性——ShowWindow 只准走运行中进程的 NoteApply() 一道闸门
            //（5.7.8 教训；这里旧代码直接 ShowWindow 刘海条，是开机“刘海跳回来”的嫌疑通路）。
            FlashOwnWindow(CLS_TB);
            FlashOwnWindow(CLS_NOTE);
            return 0;
        }
    }

    { HDC dc = GetDC(NULL); if (dc) { g_dpi = GetDeviceCaps(dc, LOGPIXELSX); ReleaseDC(NULL, dc); } }
    if (g_dpi < 96) g_dpi = 96;

    // 调试口：NOTCHMON_FORCE_DPI=96/192 让条按指定 DPI 构建（验证缩放用，正常运行不会设置）
    {
        wchar_t buf[16];
        DWORD n = GetEnvironmentVariableW(L"NOTCHMON_FORCE_DPI", buf, 16);
        if (n > 0 && n < 16)
        {
            int v = (int)wcstol(buf, NULL, 10);
            if (v >= 96 && v <= 288) g_dpi = v;
        }
    }

    // 调试口：NOTCHMON_FORCE_HOVER=1 假装鼠标停在药丸上（自动取证用；正常运行不会设置）
    {
        wchar_t b2[8];
        DWORD m = GetEnvironmentVariableW(L"NOTCHMON_FORCE_HOVER", b2, 8);
        if (m > 0 && m < 8 && b2[0] == L'1') g_forceHover = true;
    }

    UiLogReset();
    UiLogStart();                               // 日志落盘线程：此后 UiLog 只入队，界面线程不写盘
    RespWireSetLog(WireLogLine);                // resp-wire 待结算/D3 判定摘要进 ui.log
    SetUnhandledExceptionFilter(CrashFilter);   // 崩了先在 ui.log 留一行证据，再按系统默认流程结束

    // 自动回收目前整体暂停；启动时就收紧守护开关，避免首轮账本到达前短暂显示/运行成开启。
    {
        wchar_t gv[8] = { 0 };
        bool envOff = GetEnvironmentVariableW(L"NOTCHMON_GUARD", gv, 8) == 1 && gv[0] == L'0';
        g_guardOn = g_memoryActionsEnabled && !envOff && g_guardOn;
        UiLog("guard: on=%d (ledger thread starts after window)\n", (int)g_guardOn);
    }

    // 位图与 DC 全部预建
    g_dcScreen = GetDC(NULL);
    g_dcBg = CreateCompatibleDC(g_dcScreen);
    g_dcFrame = CreateCompatibleDC(g_dcScreen);
    g_brSep = CreateSolidBrush(COL_SEP);

    ApplyDpi(g_dpi, NULL);      // 位图 / alpha 掩码 / 背景 / 字体 / 排版 / 初始位置

    // 采样线程先起，界面只等它有数可用（有上限，绝不在启动上无限等内核）。
    // 原来这里同步来一发 SampleCpu/SampleMem，压力下那一对要十几秒，等于启动就卡住。
    SampleThreadStart();

    WNDCLASSW wc; ZeroMemory(&wc, sizeof(wc));
    wc.style = CS_DBLCLKS;          // 让系统也合成 WM_LBUTTONDBLCLK（我们另有自判双击兜底）
    wc.lpfnWndProc = NoteProc;
    wc.hInstance = inst;
    wc.lpszClassName = CLS_NOTE;
    RegisterClassW(&wc);

    WNDCLASSW wm; ZeroMemory(&wm, sizeof(wm));
    wm.lpfnWndProc = MsgProc;
    wm.hInstance = inst;
    wm.lpszClassName = CLS_MSG;
    RegisterClassW(&wm);

    WNDCLASSW wcard; ZeroMemory(&wcard, sizeof(wcard));
    wcard.lpfnWndProc = CardProc;
    wcard.hInstance = inst;
    wcard.lpszClassName = CLS_CARD;
    RegisterClassW(&wcard);

    WNDCLASSW wpol; ZeroMemory(&wpol, sizeof(wpol));
    wpol.lpfnWndProc = PolProc;
    wpol.hInstance = inst;
    wpol.lpszClassName = CLS_POL;
    RegisterClassW(&wpol);

    WNDCLASSW wtb; ZeroMemory(&wtb, sizeof(wtb));
    wtb.lpfnWndProc = TbProc;
    wtb.hInstance = inst;
    wtb.lpszClassName = CLS_TB;
    RegisterClassW(&wtb);

    g_tbTaskbarMsg = RegisterWindowMessageW(L"TaskbarCreated");
    // 定制版：直接以 Shell_TrayWnd 为父窗口创建（WS_CHILD），比事后 SetParent 更稳；
    // 拿不到任务栏（Explorer 未起来）就先做成 popup，靠 TbLayout 里再挂。
    g_tbInst = inst;
    g_tbEmbed = CfgEmbed();          // 建窗之前就得知道走嵌入还是独立贴窗
    g_tb = TbMake();
    if (!g_tb) UiLog("taskbar: create failed err=%lu\n", GetLastError());

    g_msg = CreateWindowExW(0, CLS_MSG, L"NotchMonMsg", WS_POPUP, 0, 0, 0, 0, NULL, NULL, inst, NULL);

    // 结果卡预建（5.10.4）：这张卡每次点击都要立刻弹出来当第一反馈。
    // 让它第一次点击时才 CreateWindowEx，等于把一次建窗叠在最难受的那一拍上
    // （实测那一拍 card=27390 ms）。这里先建好、只不显示，点击就只剩画与显示。
    CardEnsure();
    CardWarm();

    g_posX = (GetSystemMetrics(SM_CXSCREEN) - g_w) / 2;

    g_note = CreateWindowExW(WS_EX_LAYERED | WS_EX_TOOLWINDOW | WS_EX_TOPMOST |
                             WS_EX_NOACTIVATE,
                             CLS_NOTE, L"NotchMon", WS_POPUP,
                             g_posX, 0, g_w, g_h, NULL, NULL, inst, NULL);

    // 有上限地等第一拍采样：正常几十毫秒；真被内核拖住就先用空值开场，条子不会因为等它而不出现
    if (g_evSampReady) WaitForSingleObject(g_evSampReady, 400);
    Refresh();
    // 启动阶段先保持隐藏；读取 ini 形态后统一交给 NoteApply() 决定可见性。
    // 这里直接显示会在任务栏/关闭模式下制造初帧刘海，压力闸也无法撤销已经出现的旧状态。
    SetTimer(g_note, 4, 10000, NULL);  // 并发提示读最近一档采样，10 秒刷新一次
    IdleLoadHist();                                // 先把上一份采样历史继承下来（>6 档就能直接走 6 秒快路径）
    // IdleSample 的首档改由采样线程起跑后 300 ms 内落（5.10.4）：它要枚举全表 + NtQuerySystemInformation，
    // 压力下 1–2 秒，放在界面线程就是条子出来却不动。
    // 常驻采样改由工作线程驱动（5.9.1）：原来挂在窗口定时器 4 上，内存吃紧时
    // 一次 NtQuerySystemInformation 要 1–2 秒，整条消息循环跟着停摆——采样搬家后界面不再被拖住。

    g_icon = MakeTrayIcon();
    g_taskbarMsg = RegisterWindowMessageW(L"TaskbarCreated");
    TrayAdd();
    TrayHintOnce();

    // 显示位置：默认按 ini 来（新装默认任务栏），失败留给健康拍自愈，不再一失败就降级
    EnsureDefaultIni();
    LoadGuardCfg();
    FutileLoad();                                // futile 计数：每个情境连续几次清完没降（跨重启保留）
    IdleThreadStart();                           // 采样工作线程（10 秒一档，最低优先级；界面只读发布面）
    IoThreadStart();                             // 落盘线程（5.10.3）：账本回填/卡片轮询/进度/复位全归它
    HwLoadCfg();
    // HwEnsure/HwPoll 已归采样线程（5.10.4）：开关 HWiNFO 的配置读完后，下一拍自然接上
    {
        int mode = CfgShowMode();
        if (mode != 0 && mode != 2) mode = 1;
        g_showMode = mode;
        UiLog("boot show mode=%d（ini [ui] mode）\n", mode);   // 开机取证：下次再“跳刘海”，ui.log.old 第一现场就在这行
        g_visible = true;
        g_autoHidden = false;
        if (mode == 1) TbShow();
        else TbHide();
        NoteApply();                    // 唯一闸门：任务栏/关形态下，刘海条这里就藏掉
        if (g_showMode == 1 && !IsWindowVisible(g_tb))
        {
            // 不再一失败就把形态钉死成刘海条（那会让"明明选了任务栏、却老是跑出刘海条"）：
            // 只记一笔，交给 1 Hz 健康拍继续试，任务栏一出现条子自己就回来。
            UiLog("taskbar: not visible yet, will retry on health tick\n");
        }
        SetTimer(g_msg, 12, 1000, NULL);   // 任务栏条健康拍：常驻在消息窗上，条子没了也照跳
        // TbTick 已每秒调用 TbRaise；不再另设 150 ms 重复唤醒，且层级检查共用内存/CPU 压力闸。
    }
    // 快照已由采样线程每秒推，这里不再重复一推（重复那一推就是一次 HwReadCores + GetGuiResources）

    // 主键 Win+Alt+M；被占用（1409 ERROR_HOTKEY_ALREADY_REGISTERED）则降级 Win+Alt+K
    int hkVk = 'M', hkWhich = 0, hkErr = 0;
    if (RegisterHotKey(g_msg, ID_HOTKEY, MOD_WIN | MOD_ALT, 'M')) hkWhich = 1;
    else
    {
        hkErr = (int)GetLastError();
        hkVk = 'K';
        if (RegisterHotKey(g_msg, ID_HOTKEY, MOD_WIN | MOD_ALT, 'K')) hkWhich = 2;
    }

    // 备用键：Win+Alt+O 直接跑优化（托盘图标万一被折叠/找不到也能用），被占则 Win+Alt+P
    int hkOptVk = 'O';
    if (!RegisterHotKey(g_msg, ID_HOTKEY_OPT, MOD_WIN | MOD_ALT, 'O'))
    {
        hkOptVk = 'P';
        RegisterHotKey(g_msg, ID_HOTKEY_OPT, MOD_WIN | MOD_ALT, 'P');
    }

    UiLog("start: v4 dpi=%d posX=%d size=%dx%d alpha=%d hotkey=%d(vk=%c) err=%d optkey=%c\n",
          g_dpi, g_posX, g_w, g_h, (int)LAYER_ALPHA, hkWhich, (char)hkVk, hkErr, (char)hkOptVk);

    // 账本/守护线程：窗口已经建好再起，它卡住也不影响条子和托盘
    {
        g_thLedger = CreateThread(NULL, 0, LedgerThread, NULL, 0, NULL);
        if (!g_thLedger) UiLog("ledger thread: create failed\n");
    }
    // 界面看门狗：只记日志。"未响应"再来一次时，ui.log 里就会有停摆时长与最后那条消息
    {
        g_thWatch = CreateThread(NULL, 0, UiWatchThread, NULL, 0, NULL);
        if (!g_thWatch) UiLog("ui watch thread: create failed\n");
    }
    // 任务栏外壳线程：健康拍跨进程调用在后台跑，界面消息循环不被 Explorer 卡住
    TbShellStart();

    MSG msg;
    while (GetMessageW(&msg, NULL, 0, 0) > 0)
    {
        g_uiMsg = (LONG)msg.message; InterlockedIncrement(&g_uiBeat); g_uiBeatAt = (LONG)GetTickCount();
        // 处理一条消息到底花了多久（5.10.4 取证）：定时器探针只看得到 timer 体内，
        // 消息处理里（绘制、菜单、热键）卡住的那几秒它记不到。这一行把它补上，并附窗口类名。
        DWORD _m0 = GetTickCount();
        TranslateMessage(&msg); DispatchMessageW(&msg);
        DWORD _md = GetTickCount() - _m0;
        if (_md >= 300)
        {
            wchar_t cls[64] = L"?";
            if (msg.hwnd) GetClassNameW(msg.hwnd, cls, 64);
            UiLog("slow msg 0x%04X %lu ms（%ls）\n", (unsigned)msg.message, (unsigned long)_md, cls);
        }
    }

    // 退出留证（5.9.7）：进程"悄悄没了"比"崩了"更难查——崩了有事件日志，悄悄没了什么都没有。
    // 原来 13:26 那一实例就是这样消失的：ui.log 停在半句、guard.log 断在 13:29、事件日志干净。
    // 现在收尾第一件事就把退出消息号、GetMessage 返回值、最后一条自报的 msg 写进 ui.log。
    UiLog("ui: exit (msg=0x%04X quitcode=%d last msg=0x%04X beat=%ld)\n",
          (unsigned)msg.message, (int)msg.wParam, (unsigned)g_uiMsg, (long)g_uiBeat);

    // 退出清理
    // 先关闭所有生产者入口并有界等待；超时走整个进程的退出边界，绝不拆活线程依赖。
    AppWorkersStop();
    // 再把快照标成“界面不在”，否则外部工具在 5 秒窗口内还会把旧数当实时
    if (g_nmShm.p) { NmStatus stopped = {}; nm_shm_write(&g_nmShm, &stopped); }
    KillTimer(g_note, 1);    KillTimer(g_note, 2);
    KillTimer(g_note, 3);    KillTimer(g_note, 4);
    UnregisterHotKey(g_msg, ID_HOTKEY);
    UnregisterHotKey(g_msg, ID_HOTKEY_OPT);
    Shell_NotifyIconW(NIM_DELETE, &g_nid);
    if (g_icon) DestroyIcon(g_icon);
    if (g_brSep) DeleteObject(g_brSep);
    if (g_fVal) DeleteObject(g_fVal);
    if (g_fSub) DeleteObject(g_fSub);
    if (g_fLbl) DeleteObject(g_fLbl);
    if (g_fBtn) DeleteObject(g_fBtn);
    if (g_bmBg) DeleteObject(g_bmBg);
    if (g_bmFrame) DeleteObject(g_bmFrame);
    if (g_dcBg) DeleteDC(g_dcBg);
    if (g_dcFrame) DeleteDC(g_dcFrame);
    TbCacheReset();
    if (g_dcScreen) ReleaseDC(NULL, g_dcScreen);
    if (g_proc) CloseHandle(g_proc);
    if (g_sens) UnmapViewOfFile(g_sens);
    if (g_map) CloseHandle(g_map);
    if (!UiLogStop()) TerminateProcess(GetCurrentProcess(), ERROR_TIMEOUT);
    return 0;
}


