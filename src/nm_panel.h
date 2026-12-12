// ============================================================================
//  nm_panel.h —— 两态面板（简版 560×420 / 专业 1400×860）的对外接口
//  ---------------------------------------------------------------------------
//  分工：面板只管画与记开关，一个字节都不采集、不落盘；所有数字由主程序填。
//  主程序在 NmPanelOpen() 里交进来一个 pull 回调，面板每拍（1 s）调一次，
//  拿到的 NmPanelInput 就是全部输入。这样面板可单独编译、可单独截图，
//  主 .cpp 也只留一个回调加几行调用（ARCHITECTURE.md §4 / ADR-7）。
//
//  为什么用回调而不是共享全局：主程序的数据是文件级 static（g_led、g_sens、
//  g_cfg*），拆成另一个编译单元后拿不到；回调是唯一不破坏封装又能取到真值的路。
// ============================================================================
#ifndef NM_PANEL_H
#define NM_PANEL_H

#include <windows.h>

#if defined(__GNUC__)
#define NM_PANEL_EXPORT extern "C" __attribute__((visibility("default")))
#endif

// 面板要吃到的全部输入。字段全是"已经算好的值"，面板不再二次推导。
struct NmPanelInput
{
    // 身份与口径
    const wchar_t* ver;             // L"5.8.2"（复用 NM_VER_STR，不许在面板里写死）
    int      admin;                 // 1=管理员
    int      iniFallback;           // 参数来自 NotchMon.ini 而不是 params.json
    const wchar_t* paramsMeta;      // L"16 项 · 10 秒前" / L"7 项 · 3 天前"

    // 状态带 12 格
    int      cpuPct, memPct;
    int      availMB, standbyMB, freeMB;
    int      hardFaultPerSec;
    int      dpc10;                 // DPC % ×10
    int      queue;
    int      freqMHz, freqMaxMHz;
    int      tempC;                 // <0 表示通道断
    int      gdiHandles, userHandles;
    int      sampleAgeSec;

    // 账本三行（-1 = 这一项还不知道，面板写「—」，不拿旧数凑）
    int      poolPagedMB, poolNonpagedMB, privMB;

    // 进程判定：按 WS 降序前 5；tag 0=在算·W 1=可降速 2=un-touchable 3=有声会话
    int      procN;                 // 0..5
    int      wSetCount;             // W 集合个数（WS ≥ 80 MB）
    wchar_t  procNm[5][32];
    int      procCpuCs[5];          // 10 秒窗口内的 CPU 秒数 ×100
    int      procWsMB[5];
    int      procTag[5];

    // 近 6 小时趋势：内存内环形，每 10 s 记一档；不足 2 档面板写「未记录」
    int      trendN;
    int      trendAvailMB[24];
    int      trendStandbyMB[24];

    // 台账 / 提交量
    int      commitMB, commitLimitMB;
    int      recycledMB;
    int      trueSave, rebound;

    // 阈值（params.json / ini 渲染出来的那套；面板只显示，不改判据）
    int      availLowMB, standbyPurgeMB, pagesHighPerSec, cooldownNormalSec, cooldownDangerSec;
    int      queueFactor, logicalCores, freqFloorPct, dpcHighPct;
    int      trimIdleSec, trimWsMB, trimMaxPerRound;

    // 实时动作态
    int      cooldownLeftSec;       // 冷却还剩几秒
    int      optimizing, progPct;
    const wchar_t* progText;        // L"收页 3/5 · 剩 4 s"
    int      guardOn, guardActive;
    int      zeroProc, failProc;
    int      stale;                 // 采样过期
    int      streamsActive;         // agent：在算进程数（≥1% 单核且 WS≥80MB）
    int      switchesLive;          // 1=开关已接到真实路径（P2 前恒 0）
    int      swOn[7];               // 7 行规则的真实开关位：1/0；-1 = 这一行还没接线
    int    (*onSwitch)(int idx, int on);   // 点开关 → 主程序落 ini 并改判据；返回新状态

    // 动作面：真跑起来才算 actionLive；nil / 0 时按钮只闪一下，不摆假进度
    int      actionLive;            // 1=动作按钮已接真实入口（P2b）
    int    (*onOpt)(void);          // 一键优化；返回 1=已启动 / 0=没起来（上一轮在跑、任务起不来）

    // 窗口控制与设置（P2c）：最小化到托盘 / 关闭面板；nil 时对应按钮置灰不响应
    int    (*onMinimize)(void);     // 收起面板（退回托盘），返回 1=已收
    int    (*onClose)(void);        // 关面板，返回 1=已关
    // 设置项真开关：0=任务栏条 1=开机自启 2=守护；-1 = 未接线
    int      cfgLive;
    int      cfgOn[3];
    int      barVisible;            // 任务栏条此刻是否真在屏上（判据来自主程序，不猜）
    int    (*onToggle)(int idx, int on);   // 返回改后的真实状态；<0 表示这一项改不动
};

typedef void (*NmPanelPullFn)(NmPanelInput* in);

// 打开/关掉面板。pull 不许为空；重复调用只是把已有窗口抬到前面。
NM_PANEL_EXPORT void NmPanelOpen(NmPanelPullFn pull);
NM_PANEL_EXPORT void NmPanelClose(void);
NM_PANEL_EXPORT void NmPanelHide(void);   // 收到托盘：只藏窗口，不销毁（再开秒出）
NM_PANEL_EXPORT void NmPanelMinimize(void);  // 系统最小化：任务栏按钮留着，点回来复原
NM_PANEL_EXPORT int  NmPanelIsOpen(void);
// 外部显式刷新（托盘/守护刚干完活时用；平时靠面板自己的 1 s 定时器）
NM_PANEL_EXPORT void NmPanelRefresh(void);

#endif // NM_PANEL_H
