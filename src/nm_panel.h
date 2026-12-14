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
#include "nm_exp.h"      // 实验台的策略行（只读结构，面板不写盘）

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
    const wchar_t* scenName;        // L"静置" / L"办公" / L"重载"（5.9.9 起；空=未接入）

    // 状态带 12 格
    int      cpuPct, memPct;
    int      availMB, standbyMB, freeMB;
    int      totalMB;               // 物理内存总量（给"已用/总量"副行用）
    int      hardFaultPerSec;
    int      dpc10;                 // DPC % ×10
    int      queue;
    int      freqMHz, freqMaxMHz;
    int      tempC;                 // <0 表示通道断
    int      tempMin, tempMax;      // 最近 60 秒的温度区间（-1=未知）；两者相等就是"稳"，不等就画成 46–47℃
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
    int      cpuBefore, cpuAfter, cpuPeak;   // 动作账：前 60 s / 后 15–75 s 均值与峰值（-1=没采到）
    int      actWindowFull;                 // 1=动作后 75 秒窗口已满（-1 才叫"采不到"；0=还在等回填）
    // 同一条动作行的内存面：可用内存与（待机+零页）的前后值。-1 = 这一栏没采到，面板写「—」
    int      availBefore, availAfter, sbBefore, sbAfter;
    // 5.10.0：双指标。fz = 空闲+零页（"腾出"的真值：清待机只搬它，不动可用）；
    // hf = 硬缺页率前后（"回灌代价"的近似：清理若有效，后窗必须更低）。-1 = 没采到
    int      fzBefore, fzAfter, hfBefore, hfAfter;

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
    int    (*onOpt)(void);          // 一键优化（快车道）；返回 1=已启动 / 0=没起来
    int    (*onDeep)(void);         // 深度扫描（计划任务长路径）；nil = 不响应
    const wchar_t* actionNote;      // 上一次"没起来"的原因（10 秒内有效；空=没有）

    // 窗口控制与设置（P2c）：最小化到托盘 / 关闭面板；nil 时对应按钮置灰不响应
    int    (*onMinimize)(void);     // 收起面板（退回托盘），返回 1=已收
    int    (*onClose)(void);        // 关面板，返回 1=已关
    // 设置项真开关：0=任务栏条 1=开机自启 2=守护；-1 = 未接线
    int      cfgLive;
    int      cfgOn[3];
    int      barVisible;            // 任务栏条此刻是否真在屏上（判据来自主程序，不猜）
    int    (*onToggle)(int idx, int on);   // 返回改后的真实状态；<0 表示这一项改不动

    // —— 实验台（三页签第三页）：主程序每拍填一次，面板只负责摆 ——
    int          labLive;           // 1=实验数据层已接（没有就整页写「未接入」）
    const NmProfile* labRows;       // ExpList 的结果（新的在前）
    int          labN;
    char         labCur[28];        // 当前生效的 ver（空=未应用过）
    int          labAppliedMin;     // 距离上次应用几分钟（-1=从未）
    const int*   labCurve;          // ExpCurve 的可用内存序列
    const long long* labCurveT;     // 同上，每档 unix 秒（判缺档用）
    int          labCurveN;
    const NmActionRow* labActions; // 后台发布的最近优化动作
    int          labActionN;
    long long    labAppliedAt; // 策略上次应用时间
    long long    labProfilesAt; // 策略库文件最近更新时间
    long long    labActionAt;   // 最近优化动作时间（事件时间，不随采样变化）
    int          labApplyIdx;       // 生效点在曲线上的槽位（-1=不在窗口内）
    int          labMsgKind;        // 0=无 1=成功 2=失败 3=进行中
    const wchar_t* labMsg;          // 上一动作的反馈（主程序持有生命周期）
    // act: 0 应用 1 钉住切换 2 导出 MD 3 导出 JSON 4 导入策略 5 重新体检
    int        (*onLab)(int act, const char* ver);

    // 手动调参浮层：四键的小步进编辑；onTune 生成一份新策略并应用（返回 1=成功）
    int      tuneLive;              // 1=可写（主程序能写出新版本）
    int      tuneVals[4];           // 当前 params 的初值：可用/待机/冷却/硬缺页
    int    (*onTune)(int avail, int standby, int cooldown, int hf);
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
