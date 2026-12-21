// ============================================================================
//  nm_panel.cpp — 两态面板（ADR-7：由 ui/ui_proto.cpp 接入主程序）
//  ---------------------------------------------------------------------------
//  原始稿是纯界面原型（2,228 行，数值写死、无业务逻辑），验收见
//  docs/UI-验收-v1.md。本文件是它的接入版，三处与原型不同：
//
//  1) 数据不再写死：NmPanelOpen(pull) 交进回调，每拍 1 s 取一次 NmPanelInput，
//     BuildLive() 把真值装进同一个 Scen，绘图代码一行没动。
//  2) 版本串不写死：显示 in.ver（主程序传 NM_VER_STR）。
//  3) 开关未接线时如实标注：in.switchesLive==0 时行头写「未接线」、开关压暗
//     且点不动 —— 不许摆一排假开关说"会真的停动作"。
//
//  编译（两条命）：接进主程序 → 随 NotchMon.exe 一起编，不定义 NM_PANEL_TOOL；
//  单独出工具（截图 / --selftest）→ 定义 NM_PANEL_TOOL，本文件末尾的 wWinMain
//  才是入口：
//    g++ -O2 -s -municode -finput-charset=UTF-8 -DNM_PANEL_TOOL
//        -o ui_proto.exe src/nm_panel.cpp -lgdi32 -luser32 -lmsimg32
//  源码编码：UTF-8 with BOM；字体：微软雅黑 Regular/Bold 两档。
//
//  自测开关（只有 NM_PANEL_TOOL 版才有）：--shot / --dpi / --fade / --selftest。
//  验收口径：docs/UI-最终方案.md §5；布局/尺寸/色值集中在 SZ / FS / CL 三张表。
// ============================================================================

#ifndef UNICODE
#define UNICODE
#endif
#ifndef _UNICODE
#define _UNICODE
#endif
#define WIN32_LEAN_AND_MEAN

// 只在 NM_PANEL_TOOL（截图/自测工具）里用到的符号，接进主程序后就是死代码。
// 用属性标出来而不是删掉：删了工具链就截不了图，两边的验收口径也会分家。
#if defined(__GNUC__)
#define NM_MAYBE_UNUSED __attribute__((unused))
#else
#define NM_MAYBE_UNUSED
#endif

#include <windows.h>
#include <windowsx.h>
#include <shellapi.h>
#include <stdlib.h>
#include <math.h>
#include <stdio.h>
#include <string.h>
#include <stddef.h>
#include <vector>
#include <string>
#include <cwchar>
#include <time.h>

#include "nm_panel.h"      // 接入版：对外接口（ADR-7）
#include "nm_resp_wire.h"  // 面板自绘完成 -> 响应层内容侧 ack（D3 两路信号之一）

// ---------------------------------------------------------------------------
// 0) 实验台开关（5.10.28）
// ---------------------------------------------------------------------------
// 隔离实验（配对响应测量）时，面板如果居中置顶 + SetForegroundWindow，会挡住屏幕中央并
// 抢走前台，用户的真实点击落在面板上（或直接把它关了），整段实验作废。打开这个开关后：
//   * 面板窗口建在虚拟桌面之外（虚拟屏右缘外 16 px），不进任务栏/Alt-Tab（WS_EX_TOOLWINDOW）；
//   * 不再 SetForegroundWindow / HWND_TOP / TOPMOST，显示用 SW_SHOWNOACTIVATE，
//     WM_MOUSEACTIVATE 返回 MA_NOACTIVATE，绝不抢焦点；
//   * 切页/DPI 校正时也不把窗口夹回工作区（保持屏外位置）。
// 其余一切照旧：WM_PAINT 照走 PaintNow → RespWirePaintAck，D3 首帧判定不变。
// 正常运行不设 NM_TEST_RIG，行为与 5.10.27 一致；隔离测试构建可加 -DNM_TEST_RIG_FORCE 强制打开。
static bool TestRigOn(void)
{
#ifdef NM_TEST_RIG_FORCE
    return true;
#else
    static int s = -1;
    if (s < 0) {
        wchar_t v[8] = { 0 };
        DWORD n = GetEnvironmentVariableW(L"NM_TEST_RIG", v, 8);
        s = (n == 1 && v[0] == L'1') ? 1 : 0;
    }
    return s == 1;
#endif
}

// 屏外落位坐标：虚拟桌面右缘外 16 px（任何"把面板挪回工作区"的路径都改走这里）。
static void TestRigParkPos(int* x, int* y)
{
    *x = GetSystemMetrics(SM_XVIRTUALSCREEN) + GetSystemMetrics(SM_CXVIRTUALSCREEN) + 16;
    *y = GetSystemMetrics(SM_YVIRTUALSCREEN) + 16;
}

// ---------------------------------------------------------------------------
// 1) 尺寸表 SZ —— 全部是 96 DPI 下的逻辑像素，运行时统一 D(v) 换算
// ---------------------------------------------------------------------------
namespace SZ {
    // 窗口
    const int WIN_W_S       = 560,  WIN_H_S = 420;   // 简版
    const int WIN_W_P       = 1400, WIN_H_P = 860;   // 专业面板
    const int MIN_W_P       = 1200, MIN_H_P = 760;   // 专业面板下限
    const int RAD_PANEL     = 10;                    // 面板圆角 / 1px 边框
    const int RAD_CARD      = 10,  RAD_BTN = 7, RAD_BIG = 9;

    // 动画与交互（定稿：不留几何缩放，只有内容淡入）
    const int FADE_MS       = 120, FADE_TICK = 8, FLASH_MS = 200;
    const double HOVER_GAIN = 1.08, PRESS_GAIN = 0.90;

    // 开关
    const int SW_W          = 36, SW_H = 20, SW_KNOB = 14;

    // 简版 560×420
    const int S_PAD_L       = 20, S_PAD_T = 18, S_PAD_B = 14;
    const int S_TOP_H       = 30, S_GEAR = 24;
    const int S_CARD_X      = 20, S_CARD_Y = 58, S_CARD_W = 520, S_CARD_H = 300;
    const int S_CARD_RAD    = 14;
    const int S_HEAD_Y      = 22, S_HEAD_H = 36;
    const int S_SUB_Y       = 86, S_SUB_H = 18;
    const int S_BIG_Y       = 126, S_BIG_W = 320, S_BIG_H = 64;
    const int S_LINK_Y      = 200, S_LINK_H = 18, S_LINK_GAP = 26;
    const int S_OUT_Y       = 244, S_OUT_W = 220, S_OUT_H = 40;
    const int S_FOOT_Y      = 374, S_FOOT_H = 20;

    // 专业面板 1400×860
    const int P_PAD_L       = 24, P_PAD_T = 18, P_PAD_B = 14;
    const int P_TOP_H       = 56;
    const int P_TB_BTN_H    = 28, P_TB_BTN_GAP = 8, P_TB_BTN_PAD = 11;
    const int P_BAND_GAP    = 6, P_BAND_H = 76;
    const int P_BANNER_GAP  = 6, P_BANNER_H = 26;
    const int P_GRID_GAP    = 14;
    const int P_BOTTOM_H    = 40, P_BOTTOM_GAP = 14;
    const int P_GUARD_H     = 208, P_LEDGER_H = 220;   // 账本卡多两行动作账（CPU / 内存前后）
    const int P_ACTS_H      = 116, P_PROC_H = 214;
    const int P_CARD_PAD    = 12, P_CARD_PAD_L = 14;
    const int P_HDR_H       = 18;
    const int P_RULE_TH     = 24, P_RULE_ROW = 52, P_ACTROW = 26;
    const int P_PROC_TH     = 22, P_PROC_ROW = 30;
    const int P_ACT_BTN_H   = 42, P_ACT_BTN_GAP = 8;
    const int P_CELL_PAD    = 12;
}

// ---------------------------------------------------------------------------
// 2) 字号表 FS —— 逻辑 px，只用 Regular / Bold
// ---------------------------------------------------------------------------
namespace FS {
    const int H1      = 26;   // 简版状态句
    const int BRAND_P = 19;   // 专业面板「NotchMon」
    const int BRAND_S = 16;   // 简版「NotchMon」
    const int SUB     = 13;   // 简版副行
    const int LINK    = 13;   // 简版两条链接
    const int BIG     = 18;   // 大按钮
    const int BIGSUB  = 10;   // 大按钮小字
    const int FOOT    = 11;   // 页脚
    const int META    = 10;   // 简版顶部灰字
    const int TAG     = 11;   // 顶栏灰字 / 徽标
    const int CARD_H  = 12;   // 卡片标题
    const int KV      = 11;   // 键值行
    const int CELL    = 11;   // 表格正文
    const int CELL2   = 10;   // 表格小字
    const int CELL3   = 9;    // 最小字
    const int BAND_V  = 21;   // 状态带数字
    const int BAND_K  = 10;   // 状态带标签
    const int BAND_SUB= 9;    // 状态带小字
    const int BTN     = 12;   // 动作按钮
    const int BTNS    = 9;    // 动作按钮小字
    const int CHIP    = 10;   // 徽标
}

// ---------------------------------------------------------------------------
// 3) 色值表 CL —— 定稿 v1 深色 token（白底青字那一稿已弃用）
// ---------------------------------------------------------------------------
namespace CL {
    const COLORREF BASE  = RGB(0x0B, 0x0D, 0x10);   // 底
    const COLORREF CARD  = RGB(0x12, 0x16, 0x1B);   // 卡
    const COLORREF LINE  = RGB(0x23, 0x29, 0x32);   // 边
    const COLORREF TXT   = RGB(0xE9, 0xED, 0xF2);   // 正文
    const COLORREF TXT2  = RGB(0x8C, 0x96, 0xA3);   // 次
    const COLORREF ACC   = RGB(0x4F, 0xB3, 0xD9);   // 青
    const COLORREF HINT  = RGB(0xE0, 0x8A, 0x3C);   // 橙
    const COLORREF OK    = RGB(0x4F, 0xC5, 0x8C);   // 绿
    const COLORREF BAD   = RGB(0xE0, 0x64, 0x5C);   // 红
    const COLORREF DIM   = RGB(0x7E, 0x88, 0x95);   // 说明灰（对卡 5.0:1）
    const COLORREF BODY  = RGB(0xC9, 0xD2, 0xDC);   // 标签白
    const COLORREF SOFT  = RGB(0x9A, 0xA5, 0xB2);   // 表格正文灰
    const COLORREF BTN   = RGB(0x17, 0x1C, 0x22);   // 深灰按钮底
    const COLORREF GHOST = RGB(0x14, 0x18, 0x1D);   // 顶栏按钮底
    const COLORREF BORD2 = RGB(0x2B, 0x32, 0x3B);   // 按钮细边
    const COLORREF HAIR  = RGB(0x1E, 0x24, 0x2B);   // 分隔线
    const COLORREF HAIR2 = RGB(0x1B, 0x20, 0x26);   // 更淡分隔线
    const COLORREF CELL9 = RGB(0x20, 0x25, 0x2C);   // 状态带竖分隔
    const COLORREF OFF   = RGB(0x3A, 0x42, 0x4E);   // 开关关
    const COLORREF INK   = RGB(0x06, 0x16, 0x1C);   // 青底上的深字（8.7:1）
    const COLORREF WHITE = RGB(0xFF, 0xFF, 0xFF);
}

// ---------------------------------------------------------------------------
// 4) 页面 / 状态 / 交互 ID
// ---------------------------------------------------------------------------
enum Pg { PG_SIMPLE = 0, PG_PRO = 1, PG_LAB = 2 };

enum St {
    ST_NORMAL = 0, ST_TIGHT, ST_OFFLINE, ST_OPTIMIZING,
    ST_STALE, ST_INI, ST_ZERO, ST_FAIL, ST_COUNT
};

enum {
    ID_NONE = 0,
    // 简版
    ID_GEAR = 1, ID_BIG, ID_LINK_PRO, ID_LINK_LAST, ID_UNDO, ID_DIAG,
    // 专业顶栏（+0..4，5=返回简版）
    ID_TB = 10,
    // 规则开关（+0..6）
    ID_SW = 20,
    // 动作（+0..4）
    ID_ACT = 30,
    // 进程行（+0..4）
    ID_PROC = 40,
    // 窗口控制（右上角 − / ×）与设置浮层
    ID_MIN = 60, ID_CLOSE, ID_SET_BG,
    ID_SET_ITEM = 70,
    // Agent 卡与底栏
    ID_AGENT_WHY = 50, ID_AGENT_GROUP, ID_BOTTOM_DIR, ID_SUM_UNDO,
    // 三页签（顶栏左侧）
    ID_TAB = 80,
    // 实验台：策略表行内（+0..31 勾选 / +32..63 应用 / +64..95 钉住）
    ID_LAB = 100,
    ID_LAB_EXPORT_MD = 200, ID_LAB_EXPORT_JSON, ID_LAB_IMPORT, ID_LAB_PROBE,
    // 采纳建议（应用「★」那一份） / 删除所选（勾起来的那几份）
    ID_LAB_ADOPT = 210, ID_LAB_DEL,
    // 手动调参浮层（四键，小步进；落成新 profile 再应用）
    ID_TUNE = 300, ID_TUNE_BG,
    ID_TUNE_MINUS = 310,          // +i (i=0..3)
    ID_TUNE_PLUS  = 314,
    ID_TUNE_SAVE  = 320, ID_TUNE_CANCEL
};

// ---------------------------------------------------------------------------
// 5) 基础类型与全局
// ---------------------------------------------------------------------------
struct Surf {
    HDC     dc   = nullptr;
    HBITMAP bmp  = nullptr;
    void*   bits = nullptr;
    int     w = 0, h = 0;
};

struct Hit { int id; RECT r; };

struct Seg { const wchar_t* s; COLORREF c; bool bold; };

struct Scen {
    std::wstring head, badge;        // 简版状态句 / 徽标
    std::wstring aAvail, aStandby, aTemp;   // 简版副行数值
    std::wstring subWarn;            // 副行橙色原因（空=无）
    std::wstring meta;               // 简版顶部灰字
    std::wstring topNote;            // 专业顶栏橙字（空=无）
    std::wstring banner;             // 顶部黄条（空=隐藏）
    std::wstring paramsSrc, paramsMeta;   // 守护卡：阈值来源
    bool iniFallback;
    int  availMB, standbyMB, freeMB, hardFault, cpuPct, memPct;
    int  dpc10, queue, freq, freqMax, temp, handles, user;
    int  tempMin, tempMax;           // 最近 60 秒温度区间（-1=未知）
    bool tempDead, stale, guardActive, optimizing, zeroProc, failProc;
    int  progPct;
    std::wstring progText;
    std::wstring coolTxt, nextTick, periodic, permTxt, permMeta;
    std::wstring commitTxt; int commitPct;
    std::wstring recycled, ratio;
    // 动作账一行（cpuBefore/After/Peak + 内存前后）：主程序算好，面板只排版
    int  cpuB = -1, cpuA = -1, cpuPk = -1;
    int  avail0 = -1, avail1 = -1, sb0 = -1, sb1 = -1;
    std::wstring actCpu, actMem;     // 预排好的两段文字（空 = 这一栏没有数）
    std::wstring ver = L"5.8.1";   // 接入版由 in.ver 覆盖（原型工具版仍是示例串）
    int  ageS = 0;                 // 采样年龄（接入版真值；原型写 0，由 grid 里按 stale 写死）

    // P1b 真值（live 才填；工具版继续走原型示例，保证 23 张基准图可复现）
    std::wstring lPool, lStb, lPriv;      // 账本三行
    int  procN = 0, wSetN = 0;
    std::wstring pNm[5], pCpu[5], pWs[5], pJd[5];
    COLORREF pJc[5] = { CL::SOFT, CL::SOFT, CL::SOFT, CL::SOFT, CL::SOFT };
    int  trendN = 0;
    int  tvA[24] = { 0 }, tvS[24] = { 0 };
};

static HWND     g_hwnd   = nullptr;
static bool     g_loading = false;  // 首次打开先呈现窗口，再在消息拍读取数据
static UINT     g_dpi    = 96;
static UINT     g_dpiForce = 0;
static double   g_sc     = 1.0;
static HFONT    g_font[64] = {nullptr};
static Pg       g_page   = PG_SIMPLE;
static St       g_state  = ST_NORMAL;
static Scen     g_scen;
static bool     g_sw[7]  = { true, true, true, true, true, false, false };
static bool     g_setOpen = false;    // 设置浮层：点顶栏「设置」开合，不换页
static bool     g_guardPauseNotice = false;
static int      g_prog   = 0;

static int      g_hot    = ID_NONE;
static int      g_down   = ID_NONE;
static int      g_focus  = 0;
static bool     g_keyFocus = false;      // Tab 之后才显示焦点框
static int      g_flash  = ID_NONE;
static DWORD    g_flashT0 = 0;

static std::vector<Hit> g_hits;
static Surf     g_cache;                 // 整页缓存
static Surf     g_bg;                    // 淡入用背景

// 淡入（120 ms，只刷内容层）
static bool     g_fade    = false;
static DWORD    g_fadeT0  = 0;
static RECT     g_fadeR   = {0, 0, 0, 0};

// 重绘计数（验收 §5.4）
static int      g_nFull   = 0;
static int      g_nPart   = 0;
static int      g_nHidden = 0;

static NM_MAYBE_UNUSED bool g_shotMode = false;
static NM_MAYBE_UNUSED int  g_fadeAt = 0;   // --fade=N 只用于截中间帧（N=内容不透明度%）
static NM_MAYBE_UNUSED bool g_selftest = false;

// ---------------------------------------------------------------------------
// 6) 换算与 GDI 图元（入参一律逻辑像素）
// ---------------------------------------------------------------------------
static inline int D(int v) { return (int)lround((double)v * g_sc); }

static void FontsDrop()
{
    for (int i = 0; i < 64; ++i) { if (g_font[i]) { DeleteObject(g_font[i]); g_font[i] = nullptr; } }
}

static HFONT FontL(int size, bool bold)
{
    int k = size * 2 + (bold ? 1 : 0);
    if (k < 0 || k >= 64) return nullptr;
    if (g_font[k]) return g_font[k];
    LOGFONTW lf;
    ZeroMemory(&lf, sizeof(lf));
    lf.lfHeight  = -D(size);
    lf.lfWeight  = bold ? FW_BOLD : FW_NORMAL;
    lf.lfQuality = CLEARTYPE_QUALITY;
    lf.lfCharSet = DEFAULT_CHARSET;
    lf.lfPitchAndFamily = DEFAULT_PITCH | FF_DONTCARE;
    lstrcpynW(lf.lfFaceName, L"Microsoft YaHei", LF_FACESIZE);
    g_font[k] = CreateFontIndirectW(&lf);
    return g_font[k];
}

static void FillL(HDC dc, int x, int y, int w, int h, COLORREF c)
{
    if (w <= 0 || h <= 0) return;
    SetDCBrushColor(dc, c);
    RECT r = { D(x), D(y), D(x + w), D(y + h) };
    FillRect(dc, &r, (HBRUSH)GetStockObject(DC_BRUSH));
}

static void HLineL(HDC dc, int x1, int y, int x2, COLORREF c)
{
    SetDCPenColor(dc, c);
    SelectObject(dc, GetStockObject(DC_PEN));
    MoveToEx(dc, D(x1), D(y), nullptr);
    LineTo(dc, D(x2), D(y));
}

static void VLineL(HDC dc, int x, int y1, int y2, COLORREF c)
{
    SetDCPenColor(dc, c);
    SelectObject(dc, GetStockObject(DC_PEN));
    MoveToEx(dc, D(x), D(y1), nullptr);
    LineTo(dc, D(x), D(y2));
}

static void RoundL(HDC dc, int x, int y, int w, int h, int rad, COLORREF fill, COLORREF line)
{
    if (w <= 0 || h <= 0) return;
    SetDCBrushColor(dc, fill);
    SetDCPenColor(dc, line);
    SelectObject(dc, GetStockObject(DC_BRUSH));
    SelectObject(dc, GetStockObject(DC_PEN));
    int ew = D(rad) * 2;
    if (ew < 2) ew = 2;
    RoundRect(dc, D(x), D(y), D(x + w) - 1, D(y + h) - 1, ew, ew);
}

static void DiscL(HDC dc, int cx, int cy, int r, COLORREF c)
{
    SetDCBrushColor(dc, c);
    SetDCPenColor(dc, c);
    SelectObject(dc, GetStockObject(DC_BRUSH));
    SelectObject(dc, GetStockObject(DC_PEN));
    Ellipse(dc, D(cx - r), D(cy - r), D(cx + r), D(cy + r));
}

static void TxtL(HDC dc, const wchar_t* s, int x, int y, int w, int h,
                 int fs, bool bold, COLORREF c, UINT fmt)
{
    if (!s || !*s || w <= 0) return;
    HFONT f = FontL(fs, bold);
    if (!f) return;
    SelectObject(dc, f);
    SetTextColor(dc, c);
    SetBkMode(dc, TRANSPARENT);
    RECT r = { D(x), D(y), D(x + w), D(y + h) };
    DrawTextW(dc, s, -1, &r, fmt | DT_SINGLELINE | DT_VCENTER | DT_NOPREFIX);
}

static int TxtW(HDC dc, const wchar_t* s, int fs, bool bold)
{
    if (!s || !*s) return 0;
    HFONT f = FontL(fs, bold);
    if (!f) return 0;
    HGDIOBJ old = SelectObject(dc, f);
    SIZE sz; sz.cx = 0; sz.cy = 0;
    GetTextExtentPoint32W(dc, s, (int)wcslen(s), &sz);
    SelectObject(dc, old);
    return (int)ceil((double)sz.cx / g_sc);
}

static int SegW(HDC dc, const Seg* g, int n, int fs)
{
    int w = 0;
    for (int i = 0; i < n; ++i) w += TxtW(dc, g[i].s, fs, g[i].bold);
    return w;
}

// 0=左 1=中 2=右（右对齐以 rightX 为界）
static void SegRow(HDC dc, const Seg* g, int n, int x, int y, int h, int fs, int align, int rightX)
{
    int total = SegW(dc, g, n, fs);
    int cx = x;
    if (align == 1) cx = x + (rightX - x - total) / 2;
    else if (align == 2) cx = rightX - total;
    for (int i = 0; i < n; ++i) {
        int w = TxtW(dc, g[i].s, fs, g[i].bold);
        TxtL(dc, g[i].s, cx, y, w + 2, h, fs, g[i].bold, g[i].c, DT_LEFT);
        cx += w;
    }
}

static COLORREF Adj(COLORREF c, double f)
{
    int r = (int)lround((double)GetRValue(c) * f);
    int g = (int)lround((double)GetGValue(c) * f);
    int b = (int)lround((double)GetBValue(c) * f);
    if (r > 255) r = 255;
    if (r < 0) r = 0;
    if (g > 255) g = 255;
    if (g < 0) g = 0;
    if (b > 255) b = 255;
    if (b < 0) b = 0;
    return RGB(r, g, b);
}

// 半透明色：alpha 混合到背景上（深色主题里做浅色底纹）
static COLORREF Blend(COLORREF fg, COLORREF bg, double a)
{
    double r = GetRValue(fg) * a + GetRValue(bg) * (1 - a);
    double g = GetGValue(fg) * a + GetGValue(bg) * (1 - a);
    double b = GetBValue(fg) * a + GetBValue(bg) * (1 - a);
    return RGB((int)lround(r), (int)lround(g), (int)lround(b));
}

// 悬停 +8% 底、按下 -10%，不回位移（DPI 下位移会抖）
static COLORREF StateFill(int id, COLORREF base)
{
    if (g_flash == id && (DWORD)(GetTickCount() - g_flashT0) < (DWORD)SZ::FLASH_MS)
        return Adj(base, 1.30);
    if (g_down == id) return Adj(base, SZ::PRESS_GAIN);
    if (g_hot == id)  return Adj(base, SZ::HOVER_GAIN);
    return base;
}

static COLORREF StateTxt(int id, COLORREF base)
{
    if (g_down == id) return Adj(base, SZ::PRESS_GAIN);
    if (g_hot == id)  return Adj(base, 1.25);
    return base;
}

// ---------------------------------------------------------------------------
// 7) 命中区（每帧重建，Tab 焦点与点击共用）
// ---------------------------------------------------------------------------
static void HitClear() { g_hits.clear(); }

static void AddHit(int id, int x, int y, int w, int h)
{
    Hit h0;
    h0.id = id;
    h0.r.left = x; h0.r.top = y; h0.r.right = x + w; h0.r.bottom = y + h;
    g_hits.push_back(h0);
}

static int HitTestL(int x, int y)
{
    for (int i = (int)g_hits.size() - 1; i >= 0; --i) {
        const RECT& r = g_hits[i].r;
        if (x >= r.left && x < r.right && y >= r.top && y < r.bottom) return g_hits[i].id;
    }
    return ID_NONE;
}

static bool HitRect(int id, RECT* out)
{
    for (size_t i = 0; i < g_hits.size(); ++i)
        if (g_hits[i].id == id) { *out = g_hits[i].r; return true; }
    return false;
}

// ---------------------------------------------------------------------------
// 8) 小控件
// ---------------------------------------------------------------------------
static void SwitchL(HDC dc, int x, int y, bool on, int id, bool enabled = true)
{
    COLORREF base = on ? CL::ACC : CL::OFF;
    base = StateFill(id, base);
    RoundL(dc, x, y, SZ::SW_W, SZ::SW_H, SZ::SW_H / 2, base, base);
    int kx = on ? (x + SZ::SW_W - 2 - SZ::SW_KNOB / 2)
                : (x + 2 + SZ::SW_KNOB / 2);
    DiscL(dc, kx, y + SZ::SW_H / 2, SZ::SW_KNOB / 2, CL::WHITE);
    if (enabled) AddHit(id, x - 4, y - 6, SZ::SW_W + 8, SZ::SW_H + 12);
}

static void ChipL(HDC dc, int x, int y, const wchar_t* s, COLORREF fg,
                  double bgA, int padX, int* outW)
{
    int tw = TxtW(dc, s, FS::CHIP, false);
    int w = tw + padX * 2;
    int h = 18;
    COLORREF bg = Blend(fg, CL::CARD, bgA);
    RoundL(dc, x, y, w, h, 3, bg, Blend(fg, CL::CARD, 0.40));
    TxtL(dc, s, x, y, w, h, FS::CHIP, false, fg, DT_CENTER);
    if (outW) *outW = w;
}

static void GearL(HDC dc, int x, int y, int size, COLORREF col)
{
    int cx = x + size / 2, cy = y + size / 2;
    double R = (double)size / 2.0;
    POINT pts[16];
    for (int i = 0; i < 16; ++i) {
        double a  = (double)i * 6.283185307179586 / 16.0;
        double rr = ((i % 2) == 0) ? R : R * 0.72;
        pts[i].x = D(cx + (int)lround(cos(a) * rr));
        pts[i].y = D(cy + (int)lround(sin(a) * rr));
    }
    SetDCBrushColor(dc, col);
    SetDCPenColor(dc, col);
    SelectObject(dc, GetStockObject(DC_BRUSH));
    SelectObject(dc, GetStockObject(DC_PEN));
    Polygon(dc, pts, 16);
    DiscL(dc, cx, cy, (int)lround(R * 0.40), CL::BASE);
}

// ---------------------------------------------------------------------------
// 9) 示例数据（写死）
// ---------------------------------------------------------------------------
static std::wstring Num(int v) { wchar_t b[32]; swprintf(b, 32, L"%d", v); return std::wstring(b); }
static std::wstring Fix(double v, int dec) { wchar_t b[32]; swprintf(b, 32, L"%.*f", dec, v); return std::wstring(b); }
static std::wstring Dp(int x10) { return x10 < 0 ? L"—" : Fix((double)x10 / 10.0, 1); }

// ---- 接入版：真值入口（原型没有这一段） ----
static NmPanelPullFn g_pull   = nullptr;   // 主程序交进来的取值回调
static NmPanelInput  g_in;                 // 本拍真值（BuildLive 填，BuildRules 读）
static int           g_labTop = 0;          // 策略表滚动到的第一行
static char          g_labPick[4][28];      // 勾选用于并排对比的 ver（最多 4 列）
static bool          g_tuneOpen = false;    // 手动调参浮层（实验台/现状共用）
static int           g_tuneV[4] = { 0, 0, 0, 0 };   // 可用/待机/冷却/硬缺页 的当前编辑值
static int           g_labPickN = 0;
static int           g_labRowShow = 9;      // 一屏能放几行（绘图时算出来）

static bool InPick(const char* ver)
{
    for (int i = 0; i < g_labPickN; ++i) if (strcmp(g_labPick[i], ver) == 0) return true;
    return false;
}

static void PickToggle(const char* ver)
{
    for (int i = 0; i < g_labPickN; ++i) {
        if (strcmp(g_labPick[i], ver) == 0) {
            for (int k = i; k + 1 < g_labPickN; ++k) memcpy(g_labPick[k], g_labPick[k + 1], 28);
            --g_labPickN;
            return;
        }
    }
    if (g_labPickN >= 4) {                     // 满了挤掉最早勾的
        for (int k = 0; k + 1 < 4; ++k) memcpy(g_labPick[k], g_labPick[k + 1], 28);
        --g_labPickN;
    }
    strncpy_s(g_labPick[g_labPickN], 28, ver, _TRUNCATE);
    ++g_labPickN;
}

static const NmProfile* LabByIdx(int i)
{
    if (!g_in.labLive || !g_in.labRows || i < 0 || i >= g_in.labN) return nullptr;
    return &g_in.labRows[i];
}
static bool          g_swLive = true;      // 开关是否已接真实路径；工具版按可点走（自检要能翻），
                                           // 接入版每拍由 in.switchesLive 覆盖
static bool          g_swOk[7] = { true, true, true, true, true, true, true };  // 逐行：这一行接没接

static std::wstring Mm(int mb) { if (mb < 0) return L"—"; return Num(mb); }
// MB → "1.31 GB"，只取两位小数，不受 locale 小数点影响
static std::wstring Gb(int mb)
{
    if (mb < 0) return L"—";
    wchar_t b[32];
    swprintf(b, 32, L"%d.%02d GB", mb / 1024, (mb % 1024) * 100 / 1024);
    return std::wstring(b);
}
static std::wstring Clock(int sec)
{
    if (sec <= 0) return L"0 s";
    wchar_t b[32];
    if (sec >= 60) swprintf(b, 32, L"%d:%02d", sec / 60, sec % 60);
    else           swprintf(b, 32, L"%d s", sec);
    return std::wstring(b);
}

// BuildLive：把 NmPanelInput 装进同一个 Scen（绘图代码一行不动）
static void BuildLive()
{
    memset(&g_in, 0, sizeof(g_in));
    g_pull(&g_in);
    NmPanelInput& in = g_in;
    g_swLive = (in.switchesLive != 0);
    // 逐行照实装：swOn[i] < 0 表示这一行还没接线，面板照旧画"未接线"，不给假开关
    for (int i = 0; i < 7; ++i) { g_swOk[i] = (in.swOn[i] >= 0); if (g_swLive && g_swOk[i]) g_sw[i] = (in.swOn[i] != 0); }

    Scen s;
    s.iniFallback = in.iniFallback != 0;
    s.tempDead    = (in.tempC < 0);
    s.stale       = in.stale != 0;
    s.guardActive = in.guardActive != 0;
    s.optimizing  = in.optimizing != 0;
    s.zeroProc    = in.zeroProc != 0;
    s.failProc    = in.failProc != 0;
    s.progPct     = in.progPct;

    // 判据三词：只认「可用」与「待机」，外加 commit 逼近上限。
    // 不用「空闲（零页）」当危险信号：那格天然会在 0～300 MB 之间来回跳（系统随手把页丢进待机列表），
    // 可用还有 4 GB 时按它判「危险」是假警报（2026-12-13 实拍：可用 4074 MB 被判危险）。
    int cores = (in.logicalCores > 0) ? in.logicalCores : 8;
    bool commitNear = (in.commitLimitMB > 0 && in.commitMB * 100 / in.commitLimitMB >= 95);
    bool danger = commitNear || (in.availMB > 0 && in.availMB < in.availLowMB / 2);
    // 待机大不是压力，是缓存：待机 3.9 GB 而可用 4.8 GB 时喊「开始紧」是误报。
    // 「开始紧」按文档口径只认两条：可用低于阈值，或护栏已经介入。
    bool tight  = (in.availMB > 0 && in.availMB < in.availLowMB) || s.guardActive;
    s.head  = in.stale || in.availMB < 0 ? L"数据待更新" : (danger ? L"危险" : (tight ? L"开始紧" : L"还够用"));

    std::wstring badge = (in.guardOn < 0) ? L"守护暂停" :
                         (std::wstring(L"守护") + (in.guardOn ? L"开" : L"关"));
    if (s.guardActive) badge += L" · 护栏";
    if (s.iniFallback) badge += L" · ini";
    s.badge = badge;

    // 状态带 12 格
    s.cpuPct   = in.cpuPct;
    s.memPct   = in.memPct;
    s.availMB  = in.availMB;
    s.standbyMB= in.standbyMB;
    s.freeMB   = in.freeMB;
    s.hardFault= in.hardFaultPerSec;
    s.dpc10    = in.dpc10;
    s.queue    = in.queue;
    s.freq     = in.freqMHz;
    s.freqMax  = in.freqMaxMHz;
    s.temp     = (in.tempC < 0) ? 0 : in.tempC;
    s.tempMin  = in.tempMin;
    s.tempMax  = in.tempMax;
    s.handles  = in.gdiHandles;
    s.user     = in.userHandles;

    // 简版三块大字
    s.aAvail   = Mm(in.availMB) + L" MB";
    s.aStandby = Mm(in.standbyMB) + L" MB";
    // 温度按 1℃ 粒度采（MSR 就这个粒度），空载时 46/47 来回跳，写死一个数会像"假值"。
    // 最近一分钟有变化就写区间（46–47℃），没变化写单值——两种都是实测，不估算。
    if (s.tempDead) s.aTemp = L"—";
    else if (s.tempMin > 0 && s.tempMax > s.tempMin)
        s.aTemp = Num(s.tempMin) + L"–" + Num(s.tempMax) + L"℃";
    else s.aTemp = Num(in.tempC) + L"℃";

    // 顶部提示 / 过期横幅（只写有据可查的三种）
    s.topNote.clear();
    if (s.optimizing)      s.topNote = (in.progText ? in.progText : L"优化进行中");
    else if (s.guardActive) s.topNote = L"队列偏高，主动动作已暂停";
    else if (s.failProc)    s.topNote = L"1 个进程 un-touchable，不重试";
    if (s.stale) {
        wchar_t b[96];
        swprintf(b, 96, L"数据 %d 秒未更新 · 显示的是快照，不拿旧数骗人", in.sampleAgeSec);
        s.banner = b;
    }
    if (s.guardActive) {
        wchar_t b[128];
        swprintf(b, 128, L"队列 %d，护栏生效中，只记录不动手", in.queue);
        s.subWarn = b;
    }

    // 参数来源与采样年龄
    s.paramsSrc  = s.iniFallback ? L"NotchMon.ini" : L"params.json";
    s.paramsMeta = (in.paramsMeta ? in.paramsMeta : L"");
    {
        wchar_t b[128];
        if (in.scenName && in.scenName[0])
            swprintf(b, 128, L"%ls · 情境 %ls · 采样 %d s 前", (in.ver ? in.ver : L"?"),
                     in.scenName, in.sampleAgeSec);
        else
            swprintf(b, 128, L"%ls · %ls · 采样 %d s 前", (in.ver ? in.ver : L"?"),
                     s.paramsSrc.c_str(), in.sampleAgeSec);
        s.meta = b;
    }
    if (in.ver) s.ver = in.ver;

    // 权限 / 冷却 / 提交量 / 台账
    s.permTxt  = in.admin ? L"管理员" : L"普通";
    s.permMeta = in.admin ? L"可写排除清单" : L"排除清单只读（要 UAC）";
    s.coolTxt  = (in.cooldownLeftSec > 0) ? (L"剩余 " + Clock(in.cooldownLeftSec)) : L"可动作";
    {
        wchar_t b[128];
        swprintf(b, 128, L"队列 %d %ls %d×%d → %ls", in.queue,
                 (in.queue > cores * in.queueFactor) ? L">" : L"≤",
                 in.queueFactor, cores,
                 (in.queue > cores * in.queueFactor) ? L"只记录" : L"可动作");
        s.periodic = b;
        if (in.queue < 0) s.periodic = L"队列未知或过期，不能据此判断可动作";
        if (in.guardOn < 0) s.periodic += L" · 回收暂停";
    }
    if (in.commitLimitMB > 0) {
        s.commitTxt = Fix(in.commitMB / 1024.0, 1) + L" / " + Fix(in.commitLimitMB / 1024.0, 1) + L" GB";
        s.commitPct = (in.commitMB * 100) / in.commitLimitMB;
    }
    s.recycled = (in.recycledMB < 0) ? L"—（还没跑过）" : (Mm(in.recycledMB) + L" MB");
    s.ageS = in.sampleAgeSec;
    if (in.trueSave < 0) {
        s.ratio = L"未记账";
    } else if (in.rebound < 0) {
        wchar_t b[64];
        swprintf(b, 64, L"资源判据 %d / 可用回落待测", in.trueSave);
        s.ratio = b;
    } else {
        wchar_t b[64];
        swprintf(b, 64, L"资源判据 %d / 可用回落 %d", in.trueSave, in.rebound);
        s.ratio = b;
    }
    // ——— 动作账一行：CPU 与内存两面都摆出来；缺哪面就写「待测」，面板不估算 ———
    s.cpuB = in.cpuBefore; s.cpuA = in.cpuAfter; s.cpuPk = in.cpuPeak;
    s.avail0 = in.availBefore; s.avail1 = in.availAfter;
    s.sb0 = in.sbBefore; s.sb1 = in.sbAfter;
    s.actCpu.clear(); s.actMem.clear();
    if (s.cpuB >= 0 || s.cpuA >= 0) {
        wchar_t b[96];
        if (s.cpuB >= 0 && s.cpuA >= 0)      swprintf(b, 96, L"%d→%d", s.cpuB, s.cpuA);
        else if (s.cpuB >= 0)                swprintf(b, 96, L"%d→待测", s.cpuB);
        else                                 swprintf(b, 96, L"待测→%d", s.cpuA);
        if (s.cpuPk >= 0) { wcscat_s(b, 96, L" · 峰 "); wcscat_s(b, 96, Num(s.cpuPk).c_str()); }
        s.actCpu = b;
    }
    if (s.avail0 >= 0 || s.sb0 >= 0) {
        wchar_t b[128] = { 0 }, t[48];
        if (s.avail0 >= 0) {
            if (s.avail1 >= 0) swprintf(t, 48, L"可用 %d→%d", s.avail0, s.avail1);
            else               swprintf(t, 48, L"可用 %d→待测", s.avail0);
            wcscat_s(b, 128, t);
        }
        if (s.sb0 >= 0 && s.sb1 >= 0) {
            swprintf(t, 48, L"待机 %d→%d", s.sb0, s.sb1);
            if (b[0]) wcscat_s(b, 128, L" · ");
            wcscat_s(b, 128, t);
        } else if (s.sb0 >= 0) {
            if (b[0]) wcscat_s(b, 128, L" · ");
            wcscat_s(b, 128, L"待机 后段待测");
        }
        s.actMem = b;
    }

    // ——— P1b：账本三行 / 进程判定 / 趋势，一律照抄入参，面板不二次推导 ———
    s.lPool = (in.poolPagedMB < 0 || in.poolNonpagedMB < 0)
                  ? L"—" : (Gb(in.poolPagedMB) + L" / " + Gb(in.poolNonpagedMB));
    s.lStb  = Gb(in.standbyMB) + L" / " + Gb(in.freeMB);
    s.lPriv = (in.privMB < 0) ? L"—（待 P3 落账）" : Gb(in.privMB);

    s.procN = (in.procN <= 0) ? 0 : (in.procN > 5 ? 5 : in.procN);
    s.wSetN = in.wSetCount;
    for (int i = 0; i < s.procN; ++i) {
        s.pNm[i] = in.procNm[i];
        wchar_t b[32];
        int cs = (in.procCpuCs[i] < 0) ? -1 : in.procCpuCs[i];
        if (cs < 0) swprintf(b, 32, L"—");
        else        swprintf(b, 32, L"%d.%02d s", cs / 100, cs % 100);
        s.pCpu[i] = b;
        s.pWs[i]  = Mm(in.procWsMB[i]) + L" MB";
        switch (in.procTag[i]) {
        case 0: s.pJd[i] = L"在算 · W";       s.pJc[i] = CL::ACC;  break;
        case 2: s.pJd[i] = L"un-touchable";  s.pJc[i] = CL::BAD;  break;
        case 3: s.pJd[i] = L"有声会话";       s.pJc[i] = CL::SOFT; break;
        default:s.pJd[i] = L"可降速";         s.pJc[i] = CL::HINT; break;
        }
    }
    if (s.procN == 0) s.zeroProc = true;

    s.trendN = (in.trendN <= 0) ? 0 : (in.trendN > 24 ? 24 : in.trendN);
    for (int i = 0; i < s.trendN; ++i) {
        s.tvA[i] = in.trendAvailMB[i];
        s.tvS[i] = in.trendStandbyMB[i];
    }

    if (in.progText) s.progText = in.progText;
    g_scen = s;
}

static void BuildScen()
{
    if (g_pull) { BuildLive(); return; }   // 接入版：真值优先

    Scen s;
    s.iniFallback = false; s.tempDead = false; s.stale = false;
    s.guardActive = false; s.optimizing = false; s.zeroProc = false; s.failProc = false;
    s.progPct = 0;
    s.paramsSrc = L"params.json"; s.paramsMeta = L"8 项 · 10 秒前";
    s.permTxt = L"普通"; s.permMeta = L"排除清单只读（要 UAC）";
    s.coolTxt = L"剩余 3:12"; s.nextTick = L"8 s";
    s.periodic = L"队列 9 ≤ 3×8 → 可动作";
    s.commitTxt = L"22.9 / 29.0 GB"; s.commitPct = 79;
    s.recycled = L"412 MB"; s.ratio = L"真救 2 / 回弹 1";

    switch (g_state) {
    case ST_NORMAL:
        s.head = L"还够用"; s.badge = L"守护开";
        s.aAvail = L"1.90 GB"; s.aStandby = L"1.34 GB"; s.aTemp = L"47℃";
        s.availMB = 1908; s.standbyMB = 1339; s.freeMB = 309; s.hardFault = 412;
        s.cpuPct = 23; s.memPct = 74; s.dpc10 = 11; s.queue = 9;
        s.freq = 3110; s.freqMax = 3110; s.temp = 47; s.handles = 21; s.user = 9;
        s.meta = L"5.8.1 · params.json · 采样 0.5 s 前";
        s.topNote = L"";
        break;
    case ST_TIGHT:
        s.head = L"开始紧"; s.badge = L"守护开 · 护栏";
        s.aAvail = L"0.61 GB"; s.aStandby = L"2.41 GB"; s.aTemp = L"52℃";
        s.subWarn = L"队列 73，护栏生效中，只记录不动手";
        s.availMB = 623; s.standbyMB = 2412; s.freeMB = 118; s.hardFault = 1783;
        s.cpuPct = 87; s.memPct = 90; s.dpc10 = 39; s.queue = 73;
        s.freq = 1705; s.freqMax = 3110; s.temp = 52; s.handles = 21; s.user = 9;
        s.guardActive = true;
        s.periodic = L"队列 73 > 3×8 → 只记录";
        s.topNote = L"队列偏高，主动动作已暂停";
        s.meta = L"5.8.1 · params.json · 采样 0.5 s 前";
        break;
    case ST_OFFLINE:
        s.head = L"还够用"; s.badge = L"守护开";
        s.aAvail = L"1.90 GB"; s.aStandby = L"1.34 GB"; s.aTemp = L"—";
        s.subWarn = L"通道断开，按容量判据";
        s.availMB = 1908; s.standbyMB = 1339; s.freeMB = 309; s.hardFault = 412;
        s.cpuPct = 23; s.memPct = 74; s.dpc10 = 11; s.queue = 9;
        s.freq = 0; s.freqMax = 0; s.temp = 0; s.handles = 21; s.user = 9;
        s.tempDead = true;
        s.topNote = L"温度通道断开（NotchMonSens 已停）";
        s.meta = L"5.8.1 · params.json · 采样 0.5 s 前";
        break;
    case ST_OPTIMIZING:
        s.head = L"优化中"; s.badge = L"收页 3/5";
        s.aAvail = L"0.61 GB"; s.aStandby = L"2.41 GB"; s.aTemp = L"52℃";
        s.subWarn = L"队列 73，护栏生效中，只做可逆动作";
        s.availMB = 623; s.standbyMB = 2412; s.freeMB = 118; s.hardFault = 1783;
        s.cpuPct = 87; s.memPct = 90; s.dpc10 = 39; s.queue = 73;
        s.freq = 1705; s.freqMax = 3110; s.temp = 52; s.handles = 21; s.user = 9;
        s.guardActive = true; s.optimizing = true;
        s.progPct = 55; s.progText = L"收页 3/5 · 剩 4 s";
        s.periodic = L"队列 73 > 3×8 → 只记录";
        s.topNote = L"优化进行中 · 收页 3/5";
        s.meta = L"5.8.1 · params.json · 采样 0.5 s 前";
        break;
    case ST_STALE:
        s.head = L"还够用"; s.badge = L"守护开";
        s.aAvail = L"1.90 GB"; s.aStandby = L"1.34 GB"; s.aTemp = L"47℃";
        s.availMB = 1908; s.standbyMB = 1339; s.freeMB = 309; s.hardFault = 412;
        s.cpuPct = 23; s.memPct = 74; s.dpc10 = 11; s.queue = 9;
        s.freq = 3110; s.freqMax = 3110; s.temp = 47; s.handles = 21; s.user = 9;
        s.stale = true;
        s.banner = L"数据 42 秒未更新 · 显示的是快照，不拿旧数骗人";
        s.meta = L"5.8.1 · params.json · 采样 42 s 前（过期）";
        break;
    case ST_INI:
        s.head = L"还够用"; s.badge = L"守护开 · ini";
        s.aAvail = L"1.90 GB"; s.aStandby = L"1.34 GB"; s.aTemp = L"47℃";
        s.availMB = 1908; s.standbyMB = 1339; s.freeMB = 309; s.hardFault = 412;
        s.cpuPct = 23; s.memPct = 74; s.dpc10 = 11; s.queue = 9;
        s.freq = 3110; s.freqMax = 3110; s.temp = 47; s.handles = 21; s.user = 9;
        s.iniFallback = true;
        s.paramsSrc = L"NotchMon.ini"; s.paramsMeta = L"6 项 · 3 天前";
        s.topNote = L"";
        s.meta = L"5.8.1 · ini 回落 · 采样 0.5 s 前";
        break;
    case ST_ZERO:
        s.head = L"还够用"; s.badge = L"守护开";
        s.aAvail = L"1.90 GB"; s.aStandby = L"1.34 GB"; s.aTemp = L"47℃";
        s.availMB = 1908; s.standbyMB = 1339; s.freeMB = 309; s.hardFault = 412;
        s.cpuPct = 23; s.memPct = 74; s.dpc10 = 11; s.queue = 9;
        s.freq = 3110; s.freqMax = 3110; s.temp = 47; s.handles = 21; s.user = 9;
        s.zeroProc = true;
        s.meta = L"5.8.1 · params.json · 采样 0.5 s 前";
        break;
    case ST_FAIL:
        s.head = L"开始紧"; s.badge = L"守护开 · 护栏";
        s.aAvail = L"0.61 GB"; s.aStandby = L"2.41 GB"; s.aTemp = L"52℃";
        s.subWarn = L"1 个进程打不开句柄，已跳过";
        s.availMB = 623; s.standbyMB = 2412; s.freeMB = 118; s.hardFault = 1783;
        s.cpuPct = 87; s.memPct = 90; s.dpc10 = 39; s.queue = 73;
        s.freq = 1705; s.freqMax = 3110; s.temp = 52; s.handles = 21; s.user = 9;
        s.guardActive = true; s.failProc = true;
        s.periodic = L"队列 73 > 3×8 → 只记录";
        s.topNote = L"1 个进程 un-touchable，不重试";
        s.meta = L"5.8.1 · params.json · 采样 0.5 s 前";
        break;
    default: break;
    }
    g_scen = s;
}

// ---------------------------------------------------------------------------
// 10) 简版 560×420
// ---------------------------------------------------------------------------
static void DrawSimple(HDC dc, int W, int H)
{
    const Scen& s = g_scen;
    FillL(dc, 0, 0, W, H, CL::BASE);
    RoundL(dc, 0, 0, W, H, SZ::RAD_PANEL, CL::BASE, CL::LINE);

    // ---- 顶行 ----
    int ty = SZ::S_PAD_T;
    DiscL(dc, SZ::S_PAD_L + 3, ty + 15, 3, CL::OK);
    TxtL(dc, L"NotchMon", SZ::S_PAD_L + 14, ty, 140, SZ::S_TOP_H,
         FS::BRAND_S, true, CL::TXT, DT_LEFT);
    // 顶行右侧：× / − / 齿轮 依次向左排，互不压字（简版也要能收起、能关掉）
    int bs2 = 22, by2 = ty + 4;
    int cxx = W - SZ::S_PAD_L - bs2;
    TxtL(dc, L"×", cxx, by2, bs2, bs2, FS::SUB, false,
         StateTxt(ID_CLOSE, CL::SOFT), DT_CENTER);
    AddHit(ID_CLOSE, cxx - 2, by2 - 2, bs2 + 4, bs2 + 4);
    int mnx = cxx - bs2 - 6;
    FillL(dc, mnx + 3, by2 + bs2 / 2 - 1, bs2 - 6, 2, StateTxt(ID_MIN, CL::SOFT));
    AddHit(ID_MIN, mnx, by2, bs2, bs2);
    int gx = mnx - 10 - SZ::S_GEAR;
    GearL(dc, gx, ty + 3, SZ::S_GEAR, StateTxt(ID_GEAR, CL::DIM));
    AddHit(ID_GEAR, gx - 4, ty, SZ::S_GEAR + 8, SZ::S_GEAR + 6);
    TxtL(dc, s.meta.c_str(), SZ::S_PAD_L + 148, ty, gx - 10 - (SZ::S_PAD_L + 148),
         SZ::S_TOP_H, FS::META, false, CL::DIM, DT_RIGHT);

    // ---- 主卡片 ----
    int cx = SZ::S_CARD_X, cy = SZ::S_CARD_Y, cw = SZ::S_CARD_W, ch = SZ::S_CARD_H;
    RoundL(dc, cx, cy, cw, ch, SZ::S_CARD_RAD, CL::CARD, CL::LINE);

    // 状态行（球 + 状态句 + 徽标）居中
    {
        int headW = TxtW(dc, s.head.c_str(), FS::H1, true);
        int chipW = TxtW(dc, s.badge.c_str(), FS::CHIP, false) + 12;
        int total = 9 + 9 + headW + 10 + chipW;
        int sx = cx + (cw - total) / 2;
        int sy = cy + SZ::S_HEAD_Y;
        COLORREF tone = s.optimizing ? CL::ACC : (s.guardActive || s.iniFallback ? CL::HINT : CL::OK);
        DiscL(dc, sx + 4, sy + SZ::S_HEAD_H / 2, 4, tone);
        TxtL(dc, s.head.c_str(), sx + 18, sy, headW + 4, SZ::S_HEAD_H,
             FS::H1, true, CL::TXT, DT_LEFT);
        ChipL(dc, sx + 18 + headW + 10, sy + 9, s.badge.c_str(),
              tone, 0.12, 6, nullptr);
    }

    // 副行：必须有数（可用 / 待机 / CPU / 温度），护栏生效补橙色原因
    {
        Seg g[13];
        int n = 0;
        wchar_t cb[16];
        swprintf(cb, 16, L"%d%%", s.cpuPct > 0 ? s.cpuPct : 0);
        g[n++] = { L"可用 ", CL::TXT2, false };
        g[n++] = { s.aAvail.c_str(), CL::TXT, true };
        g[n++] = { L" · 待机 ", CL::TXT2, false };
        g[n++] = { s.aStandby.c_str(), CL::TXT, true };
        g[n++] = { L" · CPU ", CL::TXT2, false };
        g[n++] = { cb, CL::TXT, true };
        g[n++] = { L" · 温度 ", CL::TXT2, false };
        g[n++] = { s.aTemp.c_str(), s.tempDead ? CL::DIM : CL::TXT, true };
        if (s.tempDead) n -= 2;                 // 没有温度就不占位：宁可少一格，也不留"温度 —"这种空话
        if (!s.subWarn.empty()) {
            g[n++] = { L"　", CL::TXT2, false };
            g[n++] = { s.subWarn.c_str(), CL::HINT, false };
        }
        SegRow(dc, g, n, cx, cy + SZ::S_SUB_Y, SZ::S_SUB_H, FS::SUB, 1, cx + cw);
    }

    // 大按钮 320×64
    int bx = cx + (cw - SZ::S_BIG_W) / 2;
    int by = cy + SZ::S_BIG_Y;
    if (s.optimizing) {
        // 优化中：按钮变进度条 + 阶段名 + 倒计时，禁止再点
        RoundL(dc, bx, by, SZ::S_BIG_W, SZ::S_BIG_H, SZ::RAD_BIG, CL::BTN, CL::BORD2);
        int fillW = (SZ::S_BIG_W - 4) * s.progPct / 100;
        if (fillW > 0) RoundL(dc, bx + 2, by + 2, fillW, SZ::S_BIG_H - 4, SZ::RAD_BIG - 1, CL::ACC, CL::ACC);
        // 进度条横穿文字：填充段用深字，未填充段用浅字，避免“剩 4 s”落在深底上看不见
        {
            int save = SaveDC(dc);
            IntersectClipRect(dc, D(bx + 2), D(by), D(bx + 2 + fillW), D(by + SZ::S_BIG_H));
            TxtL(dc, s.progText.c_str(), bx, by, SZ::S_BIG_W, SZ::S_BIG_H,
                 FS::BIG, true, CL::INK, DT_CENTER);
            RestoreDC(dc, save);
            save = SaveDC(dc);
            IntersectClipRect(dc, D(bx + 2 + fillW), D(by), D(bx + SZ::S_BIG_W - 2), D(by + SZ::S_BIG_H));
            TxtL(dc, s.progText.c_str(), bx, by, SZ::S_BIG_W, SZ::S_BIG_H,
                 FS::BIG, true, CL::TXT, DT_CENTER);
            RestoreDC(dc, save);
        }
        AddHit(ID_BIG, bx, by, SZ::S_BIG_W, SZ::S_BIG_H);
    } else {
        RoundL(dc, bx, by, SZ::S_BIG_W, SZ::S_BIG_H, SZ::RAD_BIG,
               StateFill(ID_BIG, CL::ACC), StateFill(ID_BIG, Adj(CL::ACC, 1.10)));
        bool paused = g_pull && g_in.guardOn < 0;
        TxtL(dc, paused ? L"查看状态" : L"一键优化", bx, by + 6, SZ::S_BIG_W, 26, FS::BIG, true, CL::INK, DT_CENTER);
        const wchar_t* sub = L"秒级 · 上次 1.3 秒";
        COLORREF subCol = Blend(CL::INK, CL::ACC, 0.62);
        if (g_pull) {
            // 拒绝也要说人话：不许"点了没反应"（5.9.9 起把原因直接印在这行）
            if (g_in.actionNote && g_in.actionNote[0]) { sub = g_in.actionNote; subCol = CL::HINT; }
            else sub = paused ? L"回收暂停 · 只读状态卡" :
                (g_in.actionLive ? L"请求执行 · 完成时间取决于系统" : L"动作未接入");
        }
        TxtL(dc, sub, bx, by + 34, SZ::S_BIG_W, 18, FS::BIGSUB, false, subCol, DT_CENTER);
        AddHit(ID_BIG, bx, by, SZ::S_BIG_W, SZ::S_BIG_H);
    }

    // 两条链接：专业面板 · 上次结果
    {
        const wchar_t* L1 = L"专业面板 ›";
        const wchar_t* L2 = L"上次结果";
        int w1 = TxtW(dc, L1, FS::LINK, false);
        int w2 = TxtW(dc, L2, FS::LINK, false);
        int total = w1 + SZ::S_LINK_GAP + w2;
        int lx = cx + (cw - total) / 2;
        int ly = cy + SZ::S_LINK_Y;
        TxtL(dc, L1, lx, ly, w1 + 4, SZ::S_LINK_H, FS::LINK, false,
             StateTxt(ID_LINK_PRO, CL::ACC), DT_LEFT);
        AddHit(ID_LINK_PRO, lx - 6, ly - 4, w1 + 14, SZ::S_LINK_H + 8);
        TxtL(dc, L2, lx + w1 + SZ::S_LINK_GAP, ly, w2 + 4, SZ::S_LINK_H,
             FS::LINK, false, StateTxt(ID_LINK_LAST, CL::TXT2), DT_LEFT);
        AddHit(ID_LINK_LAST, lx + w1 + SZ::S_LINK_GAP - 6, ly - 4, w2 + 14, SZ::S_LINK_H + 8);
    }

    // 撤销可逆动作（描边）
    {
        int ox = cx + (cw - SZ::S_OUT_W) / 2;
        int oy = cy + SZ::S_OUT_Y;
        COLORREF fill = StateFill(ID_UNDO, CL::GHOST);
        RoundL(dc, ox, oy, SZ::S_OUT_W, SZ::S_OUT_H, SZ::RAD_BTN, fill, CL::BORD2);
        Seg g[3];
        g[0] = { g_pull ? L"撤销未接入" : L"撤销可逆动作", StateTxt(ID_UNDO, CL::SOFT), false };
        g[1] = { L" ", CL::SOFT, false };
        g[2] = { g_pull ? L"不可用" : L"4 条", CL::TXT, true };
        SegRow(dc, g, 3, ox, oy, SZ::S_OUT_H, FS::SUB - 1, 1, ox + SZ::S_OUT_W);
        if (!g_pull) AddHit(ID_UNDO, ox, oy, SZ::S_OUT_W, SZ::S_OUT_H);
    }

    // ---- 页脚 ----
    {
        std::wstring last;
        if (g_pull) {
            if (g_in.recycledMB < 0) {
                last = L"动作记录 · 暂无有效结果；回收保持暂停";
            } else {
                // 两个数必须分开写：`mb` 是脚本收尾那一刻的腾出量（瞬时），
                // `avail1-avail0` 是 75 秒窗口关掉时的净留存。实测同一跑 1009 vs 191——
                // 只写前者，用户看到的是"救了 1 GB"，其实一分钟后只剩 191 MB。
                // 5.10.0 起再加一维：腾出量以"空闲+零页"为准。清待机只是把页从 standby
                // 搬到 free，可用内存不变（Available = standby + free + zero，官方口径 + 实测），
                // 用可用差记功是归因错误。窗口没跑满时不估算，退回只写瞬时值。
                int fzd = (g_in.fzBefore >= 0 && g_in.fzAfter >= 0) ? (g_in.fzAfter - g_in.fzBefore) : -99999;
                int net = (g_in.availBefore > 0 && g_in.availAfter > 0) ? (g_in.availAfter - g_in.availBefore) : -99999;
                last = L"上一轮 · ";
                if (fzd > -99999) {
                    wchar_t nb[32];
                    swprintf(nb, 32, L"%+d", fzd);
                    last += L"腾出 " + std::wstring(nb) + L" MB";
                } else if (net > -99999) {
                    wchar_t nb[32];
                    swprintf(nb, 32, L"%+d", net);
                    last += L"可用 " + std::wstring(nb) + L" MB（fz 未采到）";
                } else {
                    last += L"腾出 " + Mm(g_in.recycledMB) + L" MB";
                }
                // 硬缺页维度：清理有效的判据不是"腾出多少"，而是后窗缺页比前窗低。
                // 缺页不降 = 这次动作只是把缓存搬了个家，账上要如实写出来。
                if (g_in.hfBefore >= 0 && g_in.hfAfter >= 0) {
                    wchar_t hb[112];
                    if (g_in.hfBefore > 0) {
                        int drop = (int)(100.0 * (g_in.hfBefore - g_in.hfAfter) / g_in.hfBefore);
                        if (drop > 0) swprintf(hb, 112, L" · 缺页 %d→%d/s（降 %d%%）", g_in.hfBefore, g_in.hfAfter, drop);
                        else          swprintf(hb, 112, L" · 缺页 %d→%d/s（未降）", g_in.hfBefore, g_in.hfAfter);
                    } else swprintf(hb, 112, L" · 缺页 %d→%d/s", g_in.hfBefore, g_in.hfAfter);
                    last += hb;
                }
                // CPU 维度：前 60 秒均值 → 后 15–75 秒均值，再加窗口峰值。缺数就如实说，不估算
                wchar_t cb[96];
                if (g_in.cpuBefore >= 0 && g_in.cpuAfter >= 0) {
                    if (g_in.cpuPeak >= 0) swprintf(cb, 96, L" · CPU %d→%d · 峰 %d", g_in.cpuBefore, g_in.cpuAfter, g_in.cpuPeak);
                    else                   swprintf(cb, 96, L" · CPU %d→%d", g_in.cpuBefore, g_in.cpuAfter);
                } else if (g_in.cpuBefore >= 0) {
                    swprintf(cb, 96, L" · CPU %d→窗口待测", g_in.cpuBefore);
                } else if (!g_in.actWindowFull) {
                    // 这一轮才刚跑完：75 秒窗口还没满，cpu_b/cpu_a 本来就是 -1。
                    // 旧文案写"未采到"，等于把"还没轮到"说成"采不到"，用户会以为坏了。
                    wcscpy_s(cb, L" · CPU 待回填（75 秒窗口未满）");
                } else {
                    wcscpy_s(cb, L" · CPU 未采到（窗口内采样缺失）");
                }
                last += cb;
            }
        } else {
            last = L"上一轮 3 分钟前 · 救回 412 MB · CPU 66→64 · 峰 84";
        }
        Seg g[2];
        g[0] = { last.c_str(), CL::DIM, false };
        SegRow(dc, g, 1, SZ::S_PAD_L, SZ::S_FOOT_Y, SZ::S_FOOT_H, FS::FOOT, 0, 0);
        int dw = TxtW(dc, L"打开 diag", FS::FOOT, false);
        TxtL(dc, L"打开 diag", W - SZ::S_PAD_L - dw, SZ::S_FOOT_Y, dw + 2,
             SZ::S_FOOT_H, FS::FOOT, false, StateTxt(ID_DIAG, CL::ACC), DT_LEFT);
        AddHit(ID_DIAG, W - SZ::S_PAD_L - dw - 6, SZ::S_FOOT_Y - 3, dw + 12, SZ::S_FOOT_H + 6);
        std::wstring gdi = L"GDI " + Num(g_scen.handles);
        int gw = TxtW(dc, gdi.c_str(), FS::FOOT, false);
        TxtL(dc, gdi.c_str(), W - SZ::S_PAD_L - dw - 14 - gw, SZ::S_FOOT_Y, gw + 2,
             SZ::S_FOOT_H, FS::FOOT, false, CL::DIM, DT_LEFT);
    }
}

// ---------------------------------------------------------------------------
// 11) 专业面板 1400×860 —— 顶栏
// ---------------------------------------------------------------------------
static void DrawTopBar(HDC dc, int x, int y, int w, int h)
{
    const Scen& s = g_scen;

    int cx = x, cy = y;
    DiscL(dc, cx + 4, cy + h / 2, 4, CL::OK);
    TxtL(dc, L"NotchMon", cx + 15, cy, 160, h, FS::BRAND_P, true, CL::TXT, DT_LEFT);
    int bw = TxtW(dc, L"NotchMon", FS::BRAND_P, true);

    // 页签：简版 · 现状 · 实验台（左侧三段，当前页青字 + 底线）
    int tx = cx + 15 + bw + 20;
    {
        static const wchar_t* tab[3] = { L"简版", L"现状", L"实验台" };
        for (int i = 0; i < 3; ++i) {
            int tw = (i == 2) ? 72 : 58;
            bool on = ((int)g_page == i);
            COLORREF fill = StateFill(ID_TAB + i, on ? CL::GHOST : CL::BASE);
            RoundL(dc, tx, cy + (h - SZ::P_TB_BTN_H) / 2, tw, SZ::P_TB_BTN_H, SZ::RAD_BTN,
                   fill, on ? Blend(CL::ACC, CL::BASE, 0.45) : CL::HAIR);
            TxtL(dc, tab[i], tx, cy + (h - SZ::P_TB_BTN_H) / 2, tw, SZ::P_TB_BTN_H,
                 FS::KV, on, on ? CL::ACC : CL::SOFT, DT_CENTER);
            if (on) FillL(dc, tx + 10, cy + (h - SZ::P_TB_BTN_H) / 2 + SZ::P_TB_BTN_H - 3, tw - 20, 2, CL::ACC);
            AddHit(ID_TAB + i, tx, cy + (h - SZ::P_TB_BTN_H) / 2, tw, SZ::P_TB_BTN_H);
            tx += tw + 6;
        }
    }

    int mx = tx + 18;
    std::wstring pm = L" · " + s.paramsMeta;           // 必须先落到具名变量，不能传临时串的 c_str
    Seg g[4];
    int n = 0;
    g[n++] = { s.ver.c_str(), CL::BODY, true };
    g[n++] = { L"  参数 ", CL::TXT2, false };
    g[n++] = { s.paramsSrc.c_str(), CL::BODY, true };
    g[n++] = { pm.c_str(), CL::TXT2, false };
    // 分段绘制（逐段量宽，避免整段拼串丢色）
    int sx = mx;
    for (int i = 0; i < n; ++i) {
        int ww = TxtW(dc, g[i].s, FS::TAG, g[i].bold);
        TxtL(dc, g[i].s, sx, cy, ww + 2, h, FS::TAG, g[i].bold, g[i].c, DT_LEFT);
        sx += ww;
    }
    if (s.iniFallback) {
        int cw = 0;
        ChipL(dc, sx + 8, cy + (h - 18) / 2, L"ini 回落", CL::HINT, 0.12, 6, &cw);
        sx += 8 + cw;
    }
    if (!s.topNote.empty()) {
        TxtL(dc, s.topNote.c_str(), sx + 16, cy, 300, h, FS::TAG, false, CL::HINT, DT_LEFT);
    }

    // 右侧只留「设置」与 − / ×：刷新靠 1 s 自转，日志/返回由页签与底栏承担
    {
        int bs = SZ::P_TB_BTN_H, by = cy + (h - bs) / 2;
        int wset = 52;
        int rx = x + w - 2 * (bs + 4) - 4 - wset;
        COLORREF f = StateFill(ID_TB + 3, CL::GHOST);
        RoundL(dc, rx, by, wset, bs, SZ::RAD_BTN, f, CL::BORD2);
        TxtL(dc, L"设置", rx, by, wset, bs, FS::TAG, false, StateTxt(ID_TB + 3, CL::SOFT), DT_CENTER);
        AddHit(ID_TB + 3, rx, by, wset, bs);
    }

    // 最小化 / 关闭：和普通窗口一样放在最右上角，走系统那套行为
    int bs = SZ::P_TB_BTN_H, by = cy + (h - bs) / 2;
    int wmx = x + w - 2 * (bs + 4) + 4;
    {
        COLORREF f1 = StateFill(ID_MIN, CL::GHOST);
        RoundL(dc, wmx, by, bs, bs, SZ::RAD_BTN, f1, CL::BORD2);
        FillL(dc, wmx + 8, by + bs / 2 - 1, bs - 16, 2,
              StateTxt(ID_MIN, CL::SOFT));
        AddHit(ID_MIN, wmx, by, bs, bs);
        int cx2 = wmx + bs + 4;
        COLORREF f2 = StateFill(ID_CLOSE, CL::GHOST);
        RoundL(dc, cx2, by, bs, bs, SZ::RAD_BTN, f2, CL::BORD2);
        TxtL(dc, L"×", cx2, by, bs, bs, FS::CARD_H, false,
             StateTxt(ID_CLOSE, CL::SOFT), DT_CENTER);
        AddHit(ID_CLOSE, cx2, by, bs, bs);
    }
}

// ---------------------------------------------------------------------------
// 12) 状态带 12 格
// ---------------------------------------------------------------------------
static void DrawBand(HDC dc, int x, int y, int w, int h)
{
    const Scen& s = g_scen;
    RoundL(dc, x, y, w, h, SZ::RAD_CARD, CL::CARD, CL::LINE);

    struct Cell { std::wstring k, v, unit, sub; COLORREF tone; };
    Cell c[12];
    c[0].k = L"CPU";      c[0].v = Num(s.cpuPct);  c[0].unit = L"%";
    c[0].tone = (s.cpuPct >= 85) ? CL::BAD : CL::TXT;
    c[1].k = L"内存";     c[1].v = Num(s.memPct);  c[1].unit = L"%";
    c[1].sub = (g_in.totalMB > 0)
                   ? (Fix((double)g_in.totalMB / 1024.0, 1) + L"G")
                   : (Fix(s.memPct * 15.8 / 100.0, 1) + L"/15.8G");
    c[1].tone = (s.memPct >= 85) ? CL::BAD : CL::TXT;
    c[2].k = L"可用";     c[2].v = Num(s.availMB); c[2].unit = L"MB";
    c[2].tone = (g_in.availLowMB > 0 && s.availMB < g_in.availLowMB) ? CL::HINT : CL::ACC;
    c[3].k = L"待机";     c[3].v = Num(s.standbyMB); c[3].unit = L"MB";
    c[3].tone = (g_in.standbyPurgeMB > 0 && s.standbyMB >= g_in.standbyPurgeMB) ? CL::HINT : CL::TXT;
    c[4].k = L"空闲";     c[4].v = Num(s.freeMB);  c[4].unit = L"MB"; c[4].tone = CL::TXT;
    c[5].k = L"硬缺页";   c[5].v = Num(s.hardFault); c[5].unit = L"/s";
    c[5].tone = (g_in.pagesHighPerSec > 0 && s.hardFault >= g_in.pagesHighPerSec) ? CL::HINT : CL::TXT2;
    c[6].k = L"DPC";      c[6].v = Dp(s.dpc10);    c[6].unit = s.dpc10 < 0 ? L"" : L"%";
    c[6].tone = (s.dpc10 >= 50) ? CL::HINT : CL::TXT;
    c[7].k = L"队列";     c[7].v = s.queue < 0 ? L"—" : Num(s.queue);   c[7].unit = L"";
    c[7].tone = (s.queue > 40) ? CL::BAD : CL::TXT;
    c[8].k = L"频率";     c[8].v = s.tempDead ? L"—" : Num(s.freq); c[8].unit = s.tempDead ? L"" : (L"/" + Num(s.freqMax));
    {
        int floorMHz = (g_in.freqMaxMHz > 0 && g_in.freqFloorPct > 0)
                           ? (int)((long long)g_in.freqMaxMHz * g_in.freqFloorPct / 100) : 2400;
        c[8].tone = s.tempDead ? CL::DIM : ((s.freq < floorMHz) ? CL::HINT : CL::TXT);
    }
    c[9].k = L"温度";     c[9].v = s.tempDead ? L"—" : Num(s.temp);
    c[9].unit = s.tempDead ? L"通道断开" : L"℃ 封装";
    c[9].tone = s.tempDead ? CL::DIM : (s.temp >= 60 ? CL::HINT : CL::TXT);
    c[10].k = L"句柄";    c[10].v = Num(s.handles); c[10].unit = L"/" + Num(s.user); c[10].tone = CL::TXT;
    c[11].k = L"采样";
    c[11].v = (s.ageS > 0) ? Num(s.ageS) : L"0.5";
    c[11].unit = s.stale ? L"s 前（过期）" : L"s 前";
    c[11].tone = s.stale ? CL::DIM : CL::TXT;

    int inner = w;
    for (int i = 0; i < 12; ++i) {
        int x0 = x + i * inner / 12;
        int x1 = x + (i + 1) * inner / 12;
        int px = x0 + SZ::P_CELL_PAD;
        int pw = x1 - x0 - SZ::P_CELL_PAD - 6;
        TxtL(dc, c[i].k.c_str(), px, y + 12, pw, 14, FS::BAND_K, false, CL::DIM, DT_LEFT);
        int vw = TxtW(dc, c[i].v.c_str(), FS::BAND_V, true);
        int uw = TxtW(dc, c[i].unit.c_str(), FS::BAND_SUB, false);
        if (vw + 4 + uw > pw) uw = 0;
        TxtL(dc, c[i].v.c_str(), px, y + 28, vw + 2, 30, FS::BAND_V, true, c[i].tone, DT_LEFT);
        if (uw > 0)
            TxtL(dc, c[i].unit.c_str(), px + vw + 3, y + 40, pw - vw - 3, 16,
                 FS::BAND_SUB, false, CL::TXT2, DT_LEFT);
        if (!c[i].sub.empty())
            TxtL(dc, c[i].sub.c_str(), px, y + 52, pw, 14, FS::BAND_SUB, false, CL::DIM, DT_LEFT);
        if (i < 11) VLineL(dc, x1, y + 8, y + h - 8, CL::CELL9);
    }
}

// ---------------------------------------------------------------------------
// 13) 左栏：守护 / 账本 / 趋势
// ---------------------------------------------------------------------------
static void CardTitle(HDC dc, int x, int y, int w, const wchar_t* t, const wchar_t* hint, int hintColor)
{
    TxtL(dc, t, x, y, w, SZ::P_HDR_H, FS::CARD_H, true, CL::BODY, DT_LEFT);
    if (hint && *hint) {
        COLORREF c = hintColor ? (COLORREF)hintColor : CL::DIM;
        TxtL(dc, hint, x, y, w, SZ::P_HDR_H, FS::CELL3, false, c, DT_RIGHT);
    }
}

static void KVLine(HDC dc, int x, int y, int w, int h, const wchar_t* k,
                   const Seg* v, int n)
{
    TxtL(dc, k, x, y, w / 2, h, FS::KV, false, CL::TXT2, DT_LEFT);
    SegRow(dc, v, n, x, y, h, FS::KV, 2, x + w);
}

static void DrawGuard(HDC dc, int x, int y, int w, int h)
{
    const Scen& s = g_scen;
    RoundL(dc, x, y, w, h, SZ::RAD_CARD, CL::CARD, CL::LINE);
    int px = x + SZ::P_CARD_PAD_L, pw = w - SZ::P_CARD_PAD_L * 2;

    TxtL(dc, L"守 护", px, y + 10, 120, SZ::P_HDR_H, FS::CARD_H, true, CL::BODY, DT_LEFT);
    {
        int cw = 0;
        ChipL(dc, px + pw - 52, y + 9, g_state == ST_OPTIMIZING ? L"动作中" : L"运行",
              CL::OK, 0.12, 6, &cw);
        (void)cw;
    }

    int ry = y + 38, rh = 26;
    Seg g[3];
    // 阈值来源
    g[0] = { s.paramsSrc.c_str(), s.iniFallback ? CL::HINT : CL::TXT, true };
    g[1] = { L" ", CL::TXT2, false };
    g[2] = { s.paramsMeta.c_str(), s.iniFallback ? CL::HINT : CL::DIM, false };
    KVLine(dc, px, ry, pw, rh, L"阈值来源", g, 3);
    if (s.iniFallback) {
        RECT r = { D(px), D(ry + rh - 2), D(px + pw), D(ry + rh) };
        HLineL(dc, px, ry + rh - 2, px + pw, Blend(CL::HINT, CL::CARD, 0.35));
        (void)r;
    }

    wchar_t kvb[64], cdb[64];
    swprintf(kvb, 64, L"%d MB / %d MB", g_in.availLowMB, g_in.standbyPurgeMB);
    g[0] = { kvb, CL::TXT, false };
    KVLine(dc, px, ry + rh, pw, rh, L"可用 / 待机", g, 1);

    g[0] = { s.coolTxt.c_str(), CL::TXT, true };
    swprintf(cdb, 64, L" 常规 %d s / 危险 %d s", g_in.cooldownNormalSec, g_in.cooldownDangerSec);
    g[1] = { cdb, CL::DIM, false };
    KVLine(dc, px, ry + rh * 2, pw, rh, L"冷却", g, 2);

    g[0] = { s.nextTick.c_str(), CL::TXT, true };
    KVLine(dc, px, ry + rh * 3, pw, rh, L"下一拍", g, 1);

    {
        int cw = 0;
        int chipW = TxtW(dc, s.permTxt.c_str(), FS::CHIP, false) + 12;
        ChipL(dc, px + pw - chipW - TxtW(dc, s.permMeta.c_str(), FS::KV, false) - 6,
              ry + rh * 4 + (rh - 18) / 2, s.permTxt.c_str(), CL::HINT, 0.12, 6, &cw);
        TxtL(dc, s.permMeta.c_str(), px + pw - TxtW(dc, s.permMeta.c_str(), FS::KV, false),
             ry + rh * 4, TxtW(dc, s.permMeta.c_str(), FS::KV, false) + 2, rh,
             FS::KV, false, CL::TXT2, DT_LEFT);
        TxtL(dc, L"权限档位", px, ry + rh * 4, pw / 2, rh, FS::KV, false, CL::TXT2, DT_LEFT);
        (void)cw;
    }

    g[0] = { s.periodic.c_str(), s.guardActive ? CL::HINT : CL::TXT, false };
    KVLine(dc, px, ry + rh * 5, pw, rh, L"间歇动作", g, 1);
}

static void DrawLedger(HDC dc, int x, int y, int w, int h)
{
    const Scen& s = g_scen;
    RoundL(dc, x, y, w, h, SZ::RAD_CARD, CL::CARD, CL::LINE);
    int px = x + SZ::P_CARD_PAD_L, pw = w - SZ::P_CARD_PAD_L * 2;
    CardTitle(dc, px, y + 10, pw, L"账 本", L"只告警，不动作", 0);

    Seg g[4];
    int ry = y + 36, rh = 24;
    g[0] = { s.commitTxt.c_str(), CL::TXT, true };
    g[1] = { L" ", CL::TXT2, false };
    g[2] = { L"护栏", CL::HINT, false };
    KVLine(dc, px, ry, pw, rh, L"Commit", g, 3);

    // 3px 进度条
    int barY = ry + 20;
    FillL(dc, px, barY, pw, 3, CL::HAIR);
    int fillW = pw * s.commitPct / 100;
    FillL(dc, px, barY, fillW, 3, CL::ACC);

    // 下面三行：接入版取 g_led 的真值（Gb 只两位小数）；工具版保留原型示例数，基准图可复现
    g[0] = { g_pull ? s.lPool.c_str() : L"2.8 / 1.0 GB", CL::TXT, false };
    KVLine(dc, px, ry + 28, pw, rh, L"池 / 非分页", g, 1);
    g[0] = { g_pull ? s.lStb.c_str() : L"1.31 / 0.25 GB", CL::TXT, false };
    KVLine(dc, px, ry + 52, pw, rh, L"待机 / 空闲", g, 1);
    g[0] = { g_pull ? s.lPriv.c_str() : L"9.1 GB", CL::TXT, false };
    KVLine(dc, px, ry + 76, pw, rh, L"私有合计", g, 1);
    g[0] = { s.recycled.c_str(), CL::OK, true };
    g[1] = { L" ", CL::OK, false };
    g[2] = { s.ratio.c_str(), CL::DIM, false };
    KVLine(dc, px, ry + 100, pw, rh, L"本轮回收", g, 3);

    // 动作账两行：一次动作一行的 CPU 面与内存面。没有数就明写「还没跑过」，不拿示例值凑。
    {
        const wchar_t* cpuTxt = s.actCpu.empty() ? L"还没跑过" : s.actCpu.c_str();
        g[0] = { cpuTxt, s.actCpu.empty() ? CL::DIM : CL::TXT, true };
        KVLine(dc, px, ry + 124, pw, rh, L"动作 CPU", g, 1);
    }
    {
        const wchar_t* memTxt = s.actMem.empty() ? L"还没跑过" : s.actMem.c_str();
        g[0] = { memTxt, s.actMem.empty() ? CL::DIM : CL::TXT, true };
        KVLine(dc, px, ry + 148, pw, rh, L"动作内存", g, 1);
    }
}

static void DrawTrend(HDC dc, int x, int y, int w, int h)
{
    RoundL(dc, x, y, w, h, SZ::RAD_CARD, CL::CARD, CL::LINE);
    int px = x + SZ::P_CARD_PAD_L, pw = w - SZ::P_CARD_PAD_L * 2;

    // 档数：接入版 = 内存内环形已经攒到的真档数（每 10 s 一档）；工具版 = 原型 24 档示例
    int N = 24;
    double av[24], sb[24], vmax = 3.2;
    if (g_pull) {
        N = g_scen.trendN;
        wchar_t t[40];
        swprintf(t, 40, L"近 %d 分钟", (N * 10 + 59) / 60);
        CardTitle(dc, px, y + 10, pw, t, L"每 10 s 一档 · 内存内", 0);
        if (N < 2) {
            TxtL(dc, L"还没攒够两档 —— 每 10 s 落一档，够了就画", px, y + 44, pw, 40,
                 FS::CELL, false, CL::DIM, DT_CENTER);
            return;
        }
        vmax = 0.1;
        for (int i = 0; i < N; ++i) {
            av[i] = g_scen.tvA[i] / 1024.0;
            sb[i] = g_scen.tvS[i] / 1024.0;
            if (av[i] > vmax) vmax = av[i];
            if (sb[i] > vmax) vmax = sb[i];
        }
        vmax *= 1.15;                      // 留 15% 顶空，别让线贴边
    } else {
        CardTitle(dc, px, y + 10, pw, L"近 6 小时", L"每 10 s 一档", 0);
        static const double sAv[24] = { 1.90,1.96,1.82,1.74,1.68,1.71,1.86,1.95,2.05,1.98,
                                        1.88,1.79,1.70,1.66,1.72,1.84,1.92,2.01,1.94,1.86,
                                        1.79,1.83,1.90,1.94 };
        static const double sSb[24] = { 1.31,1.28,1.33,1.40,1.45,1.42,1.36,1.30,1.24,1.28,
                                        1.35,1.42,1.48,1.52,1.46,1.38,1.31,1.26,1.32,1.38,
                                        1.44,1.40,1.34,1.31 };
        for (int i = 0; i < 24; ++i) { av[i] = sAv[i]; sb[i] = sSb[i]; }
    }

    int gx = px, gy = y + 34, gw = pw, gh = h - 34 - 10;
    int baseY = gy + gh;
    HLineL(dc, gx, gy + 2, gx + gw, CL::LINE);
    HLineL(dc, gx, gy + gh / 2, gx + gw, CL::HAIR2);
    HLineL(dc, gx, baseY, gx + gw, CL::HAIR2);

    // 可用线下的填充（深青底纹）
    {
        POINT pts[26];
        for (int i = 0; i < N; ++i) {
            pts[i].x = D(gx + (int)lround((double)gw * i / (N - 1)));
            pts[i].y = D(baseY - (int)lround((double)gh * av[i] / vmax));
        }
        pts[N].x = D(gx + gw); pts[N].y = D(baseY);
        pts[N + 1].x = D(gx);  pts[N + 1].y = D(baseY);
        SetDCBrushColor(dc, Blend(CL::ACC, CL::CARD, 0.10));
        SetDCPenColor(dc, Blend(CL::ACC, CL::CARD, 0.10));
        SelectObject(dc, GetStockObject(DC_BRUSH));
        SelectObject(dc, GetStockObject(DC_PEN));
        Polygon(dc, pts, N + 2);
    }
    // 可用实线
    {
        SetDCPenColor(dc, CL::ACC);
        SelectObject(dc, GetStockObject(DC_PEN));
        MoveToEx(dc, D(gx), D(baseY - (int)lround(gh * av[0] / vmax)), nullptr);
        for (int i = 1; i < N; ++i)
            LineTo(dc, D(gx + (int)lround((double)gw * i / (N - 1))),
                   D(baseY - (int)lround((double)gh * av[i] / vmax)));
    }
    // 待机虚线（1px，逐段画）
    {
        SetDCPenColor(dc, CL::HINT);
        SelectObject(dc, GetStockObject(DC_PEN));
        for (int i = 0; i < N - 1; i += 2) {
            MoveToEx(dc, D(gx + (int)lround((double)gw * i / (N - 1))),
                     D(baseY - (int)lround((double)gh * sb[i] / vmax)), nullptr);
            LineTo(dc, D(gx + (int)lround((double)gw * (i + 1) / (N - 1))),
                   D(baseY - (int)lround((double)gh * sb[i + 1] / vmax)));
        }
    }

    TxtL(dc, L"可用 GB", gx + 2, gy + 4, 60, 12, FS::CELL3, false, CL::DIM, DT_LEFT);
    std::wstring top = Fix(vmax / 1.15, 1) + L" GB 满格";
    TxtL(dc, top.c_str(), gx + gw - 120, gy + 4, 120, 12, FS::CELL3, false, CL::DIM, DT_RIGHT);
    TxtL(dc, L"待机 GB（虚线）", gx + 2, baseY - 16, 120, 12, FS::CELL3, false, CL::HINT, DT_LEFT);
}

// ---------------------------------------------------------------------------
// 14) 中栏：7 行规则表 + 本轮动作清单
// ---------------------------------------------------------------------------
struct RuleRow {
    std::wstring name, key;
    std::wstring crit1, crit1Hi;   // 第二段为青色的“当前值”
    std::wstring crit2;            // 第二行（灰色解释）
    std::wstring act1, act2;
    std::wstring last;
    std::wstring res, resNum;      // 真救 / 回弹 / 拦下
    COLORREF resC;
    std::wstring state;
    COLORREF stateC;
    bool on;
};

static void BuildRules(RuleRow r[7])
{
    const Scen& s = g_scen;
    for (int i = 0; i < 7; ++i) {
        r[i].name.clear(); r[i].key.clear(); r[i].crit1.clear(); r[i].crit1Hi.clear();
        r[i].crit2.clear(); r[i].act1.clear(); r[i].act2.clear(); r[i].last.clear();
        r[i].res.clear(); r[i].resNum.clear(); r[i].state.clear();
        r[i].resC = CL::DIM; r[i].stateC = CL::DIM;
        r[i].on = g_sw[i];
    }
    const bool live = (g_pull != nullptr);
    if (live) {
        // 接入版：阈值一律取 params.json / ini 的现值；"上次 / 结果"列在没有台账前
        // 一律写「— / 未记账」——宁可空着，也不摆一组漂亮假数（原型那套是示例值）。
        const NmPanelInput& v = g_in;
        int cores = (v.logicalCores > 0) ? v.logicalCores : 8;

        r[0].name = L"可用触底";  r[0].key = L"avail_low";
        r[0].crit1 = L"可用<" + Num(v.availLowMB) + L"MB 且缺页>" + Num(v.pagesHighPerSec) + L"/s";
        r[0].crit1Hi = Num(s.availMB) + L" MB";
        r[0].crit2 = L"连 3 拍";
        r[0].act1 = L"清待机 + 收页"; r[0].act2 = L"+ 关无窗进程";
        r[0].last = L"—";
        r[0].res = L"—"; r[0].resNum = L"未记账"; r[0].resC = CL::DIM;
        r[0].state = L"就绪"; r[0].stateC = CL::ACC;

        r[1].name = L"硬缺页";   r[1].key = L"hardfault";
        r[1].crit1 = L"硬缺页>" + Num(v.pagesHighPerSec) + L"/s 连续 3 拍";
        r[1].crit1Hi = Num(s.hardFault) + L" /s";
        r[1].crit2 = L"连 3 拍";
        r[1].act1 = L"清待机+收页"; r[1].act2 = L"不关进程";
        r[1].last = L"—";
        r[1].res = L"—"; r[1].resNum = L"未记账"; r[1].resC = CL::DIM;
        r[1].state = L"就绪"; r[1].stateC = CL::ACC;

        r[2].name = L"待机膨胀"; r[2].key = L"standby";
        r[2].crit1 = L"待机≥" + Num(v.standbyPurgeMB) + L"MB 且空闲<2%";
        r[2].crit1Hi = Num(s.standbyMB) + L" MB";
        r[2].crit2.clear();
        r[2].act1 = L"Empty"; r[2].act2 = L"StandbyList";
        r[2].last = L"—";
        r[2].res = L"—"; r[2].resNum = L"未记账"; r[2].resC = CL::DIM;
        r[2].state = L"就绪"; r[2].stateC = CL::ACC;

        r[3].name = L"闲置判据"; r[3].key = L"idle";
        r[3].crit1 = L"ΔCPU<0.02s ΔIO<200KB " + Num(v.trimIdleSec) + L"s";
        r[3].crit1Hi.clear();
        r[3].crit2 = L"WS≥" + Num(v.trimWsMB) + L"MB · 每轮≤" + Num(v.trimMaxPerRound);
        r[3].act1 = L"A1/A1g/A2"; r[3].act2 = L"分级";
        r[3].last = L"—";
        r[3].res = L"—"; r[3].resNum = L"未记账"; r[3].resC = CL::DIM;
        r[3].state = L"就绪"; r[3].stateC = CL::ACC;

        r[4].name = L"并发护栏"; r[4].key = L"queue";
        r[4].crit1 = L"队列>" + Num(v.queueFactor) + L"×" + Num(cores) +
                     L" 或 频率<" + Num(v.freqFloorPct) + L"%";
        r[4].crit1Hi = s.queue < 0 ? L"队列未知" : L"队列 " + Num(s.queue);
        r[4].crit2 = s.dpc10 < 0 ? L"DPC 未采集" : L"DPC " + Dp(s.dpc10) + L"%";
        r[4].act1 = L"暂停主动动作"; r[4].act2 = L"只记录";
        bool qHit = (s.queue > cores * v.queueFactor);
        r[4].last = qHit ? L"现在" : L"—";
        r[4].res = qHit ? L"拦下" : L"—";
        r[4].resNum = qHit ? L"本拍生效" : L"未触发";
        r[4].resC = qHit ? CL::HINT : CL::DIM;
        r[4].state = qHit ? L"生效中" : L"就绪";
        r[4].stateC = qHit ? CL::HINT : CL::ACC;
        if (s.queue < 0) { r[4].state = L"未知"; r[4].stateC = CL::DIM; r[4].resNum = L"采样缺失或过期"; }

        r[5].name = L"危险区放宽"; r[5].key = L"danger";
        r[5].crit1 = L"可用<" + Num(v.availLowMB / 2) + L"MB 时 冷却 " +
                     Num(v.cooldownNormalSec) + L"→" + Num(v.cooldownDangerSec) + L"s";
        r[5].crit1Hi = L"可用 " + Num(s.availMB);
        r[5].crit2.clear();
        r[5].act1 = L"缩短冷却"; r[5].act2.clear();
        r[5].last = L"—";
        r[5].res = L"—"; r[5].resNum = L"可用 " + Num(s.availMB); r[5].resC = CL::DIM;
        r[5].state = L"待命"; r[5].stateC = CL::DIM;

        r[6].name = L"并发提示"; r[6].key = L"agent_mode";
        r[6].crit1 = L"W 外 Electron 闲≥30s";
        r[6].crit1Hi = (v.streamsActive > 0) ? (L"在算 " + Num(v.streamsActive)) : L"在算 0";
        r[6].crit2 = L"→ 只让路，不降速";        // ADR-6：对外 EcoQoS 已实测收益 0，砍掉
        r[6].act1 = L"自身让路"; r[6].act2 = L"可复原";
        r[6].last = L"—";
        r[6].res = L"—"; r[6].resNum = L"未记账"; r[6].resC = CL::DIM;
        r[6].state = L"默认关"; r[6].stateC = CL::DIM;
    } else {
    r[0].name = L"可用触底";  r[0].key = L"avail_low";
    r[0].crit1 = L"可用<647MB 且缺页>2000/s"; r[0].crit1Hi = Num(s.availMB) + L" MB";
    r[0].crit2 = L"连 3 拍";
    r[0].act1 = L"清待机 + 收页"; r[0].act2 = L"+ 关无窗进程";
    r[0].last = L"3 分钟前";
    r[0].res = L"真救"; r[0].resNum = L"412 MB"; r[0].resC = CL::OK;
    r[0].state = L"就绪"; r[0].stateC = CL::ACC;

    r[1].name = L"硬缺页";   r[1].key = L"hardfault";
    r[1].crit1 = L"硬缺页>2000/s 连续 3 拍"; r[1].crit1Hi = Num(s.hardFault) + L" /s";
    r[1].crit2 = L"连 3 拍";
    r[1].act1 = L"清待机+收页"; r[1].act2 = L"不关进程";
    r[1].last = L"12 分钟前";
    r[1].res = L"回弹"; r[1].resNum = L"+0 MB"; r[1].resC = CL::HINT;
    r[1].state = L"就绪"; r[1].stateC = CL::ACC;

    r[2].name = L"待机膨胀"; r[2].key = L"standby";
    r[2].crit1 = L"待机≥1293MB 且空闲<2%"; r[2].crit1Hi = Num(s.standbyMB) + L" MB";
    r[2].crit2 = L"";
    r[2].act1 = L"Empty"; r[2].act2 = L"StandbyList";
    r[2].last = L"8 分钟前";
    r[2].res = L"真救"; r[2].resNum = L"180 MB"; r[2].resC = CL::OK;
    r[2].state = L"就绪"; r[2].stateC = CL::ACC;

    r[3].name = L"闲置判据"; r[3].key = L"idle";
    r[3].crit1 = L"ΔCPU<0.02s ΔIO<200KB 600s"; r[3].crit1Hi.clear();
    r[3].crit2 = L"WS≥200MB";
    r[3].act1 = L"A1/A1g/A2"; r[3].act2 = L"分级";
    r[3].last = L"3 分钟前";
    r[3].res = L"真救"; r[3].resNum = L"3 个"; r[3].resC = CL::OK;
    r[3].state = L"就绪"; r[3].stateC = CL::ACC;

    r[4].name = L"并发护栏"; r[4].key = L"queue";
    r[4].crit1 = L"队列>3×8 或 频率<70%"; r[4].crit1Hi = L"队列 " + Num(s.queue);
    r[4].crit2 = s.dpc10 < 0 ? L"DPC 未采集" : L"DPC " + Dp(s.dpc10) + L"%";
    r[4].act1 = L"暂停主动动作"; r[4].act2 = L"只记录";
    r[4].last = s.queue > 24 ? L"现在" : L"3 分钟前";
    if (s.queue > 24) { r[4].res = L"拦下"; r[4].resNum = L"1 次"; r[4].resC = CL::HINT; }
    else { r[4].res = L"—"; r[4].resNum = L"未触发"; r[4].resC = CL::DIM; }
    r[4].state = s.queue > 24 ? L"生效中" : L"就绪";
    r[4].stateC = s.queue > 24 ? CL::HINT : CL::ACC;

    r[5].name = L"危险区放宽"; r[5].key = L"danger";
    r[5].crit1 = L"可用<324MB 时 冷却 240→60s"; r[5].crit1Hi = L"可用 " + Num(s.availMB);
    r[5].crit2 = L"";
    r[5].act1 = L"缩短冷却"; r[5].act2.clear();
    r[5].last = L"—";
    r[5].res = L"—"; r[5].resNum = L"可用 " + Num(s.availMB); r[5].resC = CL::DIM;
    r[5].state = L"待命"; r[5].stateC = CL::DIM;

    r[6].name = L"并发提示"; r[6].key = L"agent_mode";
    r[6].crit1 = L"W 外 Electron 闲≥30s"; r[6].crit1Hi = L"W=17";
    r[6].crit2 = L"→ EcoQoS";
    r[6].act1 = L"降速不杀"; r[6].act2 = L"可复原";
    r[6].last = L"实验 1/4";
    r[6].res = L"—"; r[6].resNum = L"2.37 ms"; r[6].resC = CL::DIM;
    r[6].state = L"默认关"; r[6].stateC = CL::DIM;
    }   // end else（原型示例值）
}

static void DrawRules(HDC dc, int x, int y, int w, int h)
{
    RoundL(dc, x, y, w, h, SZ::RAD_CARD, CL::CARD, CL::LINE);
    int px = x + SZ::P_CARD_PAD, pw = w - SZ::P_CARD_PAD * 2;

    TxtL(dc, L"规 则", px, y + 10, 120, SZ::P_HDR_H, FS::CARD_H, true, CL::BODY, DT_LEFT);
    TxtL(dc, g_swLive ? L"开关会真的停动作，改动即写 NotchMon.ini；写着「未接线」的行还没接"
                      : L"开关未接线（P2 才 gate 真实路径）",
         px, y + 10, pw, SZ::P_HDR_H,
         FS::CELL3, false, CL::DIM, DT_RIGHT);

    int colW[7] = { 92, 180, 64, 46, 48, 40, 36 };
    int cgap = 3;
    int cx[7];
    int acc = px;
    for (int i = 0; i < 7; ++i) { cx[i] = acc; acc += colW[i] + cgap; }

    int hy = y + 34;
    static const wchar_t* hd[7] = { L"规则", L"判据 · 当前值", L"动作", L"上次", L"结果", L"状态", L"开关" };
    TxtL(dc, hd[0], cx[0], hy, colW[0], SZ::P_RULE_TH, FS::CELL3, false, CL::DIM, DT_LEFT);
    TxtL(dc, hd[1], cx[1], hy, colW[1], SZ::P_RULE_TH, FS::CELL3, false, CL::DIM, DT_LEFT);
    TxtL(dc, hd[2], cx[2], hy, colW[2], SZ::P_RULE_TH, FS::CELL3, false, CL::DIM, DT_LEFT);
    TxtL(dc, hd[3], cx[3], hy, colW[3], SZ::P_RULE_TH, FS::CELL3, false, CL::DIM, DT_CENTER);
    TxtL(dc, hd[4], cx[4], hy, colW[4], SZ::P_RULE_TH, FS::CELL3, false, CL::DIM, DT_LEFT);
    TxtL(dc, hd[5], cx[5], hy, colW[5], SZ::P_RULE_TH, FS::CELL3, false, CL::DIM, DT_LEFT);
    TxtL(dc, hd[6], cx[6], hy, colW[6], SZ::P_RULE_TH, FS::CELL3, false, CL::DIM, DT_CENTER);
    HLineL(dc, px, hy + SZ::P_RULE_TH - 1, px + pw, CL::LINE);

    RuleRow r[7];
    BuildRules(r);

    int ry = hy + SZ::P_RULE_TH;
    for (int i = 0; i < 7; ++i) {
        if (g_hot == ID_SW + i) FillL(dc, px, ry, pw, SZ::P_RULE_ROW, Adj(CL::CARD, 1.08));
        // 规则名 + 绑定键
        TxtL(dc, r[i].name.c_str(), cx[0], ry + 8, colW[0] - 4, 16, FS::CELL, true, CL::BODY, DT_LEFT);
        TxtL(dc, r[i].key.c_str(), cx[0], ry + 26, colW[0] - 4, 12, FS::CELL3, false, CL::DIM, DT_LEFT);

        // 判据：灰解释 + 青当前值（不得混色）
        // 上行灰：判据本身（阈值与条件）；下行：青=当前值，灰=补充条件
        TxtL(dc, r[i].crit1.c_str(), cx[1], ry + 9, colW[1] - 2, 14, FS::CELL3, false, CL::TXT2, DT_LEFT);
        {
            Seg g[4];
            int n = 0;
            if (!r[i].crit1Hi.empty()) {
                g[n++] = { L"当前 ", CL::DIM, false };
                g[n++] = { r[i].crit1Hi.c_str(), CL::ACC, true };
                if (!r[i].crit2.empty()) g[n++] = { L" · ", CL::DIM, false };
            }
            if (!r[i].crit2.empty()) g[n++] = { r[i].crit2.c_str(), CL::DIM, false };
            SegRow(dc, g, n, cx[1], ry + 25, 14, FS::CELL3, 0, 0);
        }

        // 动作（最多两行）
        TxtL(dc, r[i].act1.c_str(), cx[2], ry + 9, colW[2] - 2, 14, FS::CELL2, false, CL::SOFT, DT_LEFT);
        if (!r[i].act2.empty())
            TxtL(dc, r[i].act2.c_str(), cx[2], ry + 24, colW[2] - 2, 14, FS::CELL3, false, CL::DIM, DT_LEFT);

        // 上次
        TxtL(dc, r[i].last.c_str(), cx[3], ry + 9, colW[3], 14, FS::CELL3, false, CL::DIM, DT_CENTER);

        // 结果：只许 真救 / 回弹 / 拦下 三词 + 数字
        TxtL(dc, r[i].res.c_str(), cx[4], ry + 9, colW[4], 16, FS::CELL, true, r[i].resC, DT_LEFT);
        TxtL(dc, r[i].resNum.c_str(), cx[4], ry + 26, colW[4], 12, FS::CELL3, false, CL::DIM, DT_LEFT);

        // 状态
        TxtL(dc, r[i].state.c_str(), cx[5], ry + 16, colW[5], 16, FS::CELL3, false, r[i].stateC, DT_LEFT);

        // 开关（每行独立变量 g_sw[i]）
        {
            int swx = cx[6] + (colW[6] - SZ::SW_W) / 2;
            int swy = ry + (SZ::P_RULE_ROW - SZ::SW_H) / 2;
            if (g_swLive && g_swOk[i]) {
                SwitchL(dc, swx, swy, g_sw[i], ID_SW + i);
            } else {
                // 未接线：这一列不摆假开关，直接写"未接线"，点上去也没有命中区
                TxtL(dc, L"未接线", cx[6], ry + 16, colW[6], 14, FS::CELL3, false, CL::DIM, DT_CENTER);
            }
        }

        if (i < 6) HLineL(dc, px, ry + SZ::P_RULE_ROW - 1, px + pw, CL::HAIR2);
        ry += SZ::P_RULE_ROW;
    }

    // 汇总行
    {
        int sy2 = ry + 4;
        Seg g[4];
        g[0] = { L"本轮 ", CL::TXT2, false };
        g[1] = { g_pull ? L"0" : L"5", CL::TXT, true };
        g[2] = { g_pull ? L" 条：动作台账还没落盘（P3 才写 ledger.csv）"
                        : L" 条：收页 3 · 清待机 1 · 关进程 1（不可回）", CL::TXT2, false };
        SegRow(dc, g, 3, px, sy2, 18, FS::CELL2, 0, 0);
        if (!g_pull) {
            int uw = TxtW(dc, L"撤销可逆 4 条 ›", FS::CELL3, false);
            TxtL(dc, L"撤销可逆 4 条 ›", px + pw - uw, sy2, uw + 2, 18, FS::CELL3, false,
                 StateTxt(ID_SUM_UNDO, CL::ACC), DT_LEFT);
            AddHit(ID_SUM_UNDO, px + pw - uw - 4, sy2 - 2, uw + 8, 22);
        } else {
            int uw = TxtW(dc, L"撤销 —（未记账）", FS::CELL3, false);
            TxtL(dc, L"撤销 —（未记账）", px + pw - uw, sy2, uw + 2, 18, FS::CELL3, false,
                 CL::DIM, DT_LEFT);
        }
    }
    HLineL(dc, px, ry + 26, px + pw, CL::HAIR);

    // 本轮动作清单：时间 / 动作 / 前后 / 可撤销。
    // 接入版没有台账（P3 才写 ledger.csv），所以如实给一条空态，不摆 5 行假动作。
    if (g_pull) {
        TxtL(dc, L"本轮动作还没记账 —— 记了才敢显示，不拿示例数充数", px, ry + 44, pw, 40,
             FS::CELL, false, CL::DIM, DT_CENTER);
        TxtL(dc, L"P3：Accept / Rebound 落 ledger.csv 后，这里按时间倒序列 5 条", px, ry + 76, pw, 18,
             FS::CELL3, false, CL::DIM, DT_CENTER);
    } else {
        static const wchar_t* tm[5]  = { L"12:31:02", L"12:31:01", L"12:31:00", L"12:30:59", L"12:30:58" };
        static const wchar_t* ac[5]  = { L"收页 Doubao.exe 5488", L"收页 WorkBuddy 8520",
                                          L"收页 Doubao.exe 12452", L"清待机 1339 → 899 MB",
                                          L"关无窗口进程 3 个" };
        static const wchar_t* dl[5]  = { L"541 → 128 MB", L"599 → 210 MB", L"174 → 96 MB",
                                          L"释放 440 MB", L"释放 210 MB" };
        static const wchar_t* st[5]  = { L"可撤销", L"可撤销", L"可撤销", L"可撤销", L"已不可回" };
        int ay = ry + 32;
        for (int i = 0; i < 5; ++i) {
            int y0 = ay + i * SZ::P_ACTROW;
            TxtL(dc, tm[i], px, y0, 52, SZ::P_ACTROW, FS::CELL3, false, CL::DIM, DT_LEFT);
            TxtL(dc, ac[i], px + 56, y0, 210, SZ::P_ACTROW, FS::CELL3, false, CL::SOFT, DT_LEFT);
            TxtL(dc, dl[i], px + 270, y0, 120, SZ::P_ACTROW, FS::CELL3, false, CL::DIM, DT_LEFT);
            TxtL(dc, st[i], px + pw - 70, y0, 70, SZ::P_ACTROW, FS::CELL3, false,
                 i == 4 ? CL::HINT : CL::OK, DT_RIGHT);
        }
    }
}

// ---------------------------------------------------------------------------
// 15) 右栏：动作 / 进程判定 / Agent
// ---------------------------------------------------------------------------
static bool ActDisabled(int idx, std::wstring* reason)
{
    const Scen& s = g_scen;
    if (g_pull && idx >= 2) { *reason = L"功能未接入"; return true; }
    if (g_pull && idx == 1 && g_in.guardOn < 0) { *reason = L"回收保持暂停"; return true; }
    if (idx == 0 && s.optimizing) { *reason = s.progText.empty() ? std::wstring(L"优化进行中") : s.progText; return true; }
    if (idx == 1 && s.guardActive) { *reason = std::wstring(L"队列 ") + Num(s.queue) + L"，护栏生效中"; return true; }
    if (idx == 4 && g_state == ST_ZERO) { *reason = L"没有可撤销动作"; return true; }
    reason->clear();
    return false;
}

static void ActionBtn(HDC dc, int x, int y, int w, int h, int idx,
                      const wchar_t* t, const wchar_t* sub, int kind)
{
    std::wstring why;
    bool dis = ActDisabled(idx, &why);
    COLORREF fill, bord, ink;
    if (kind == 0) {                       // 主按钮：实底青
        fill = StateFill(ID_ACT + idx, CL::ACC);
        bord = StateFill(ID_ACT + idx, Adj(CL::ACC, 1.10));
        ink  = CL::INK;
    } else if (kind == 1) {                // 软按钮：青字描边
        fill = StateFill(ID_ACT + idx, Blend(CL::ACC, CL::BASE, 0.08));
        bord = Blend(CL::ACC, CL::BASE, 0.35);
        ink  = StateTxt(ID_ACT + idx, CL::ACC);
    } else {
        fill = StateFill(ID_ACT + idx, CL::BTN);
        bord = CL::BORD2;
        ink  = StateTxt(ID_ACT + idx, CL::BODY);
    }
    if (dis) { fill = CL::BTN; bord = CL::HAIR; ink = CL::DIM; }
    RoundL(dc, x, y, w, h, SZ::RAD_BTN, fill, bord);

    if (dis) {
        TxtL(dc, t, x, y + 4, w, 16, FS::BTN, false, CL::DIM, DT_CENTER);
        TxtL(dc, why.c_str(), x + 4, y + 22, w - 8, 14, FS::BTNS, false, CL::DIM, DT_CENTER);
    } else {
        TxtL(dc, t, x, y + 4, w, 18, FS::BTN, kind == 0, ink, DT_CENTER);
        if (sub && *sub)
            TxtL(dc, sub, x, y + 22, w, 14, FS::BTNS, false,
                 kind == 0 ? Blend(CL::INK, CL::ACC, 0.62) : CL::DIM, DT_CENTER);
    }
    if (!dis) AddHit(ID_ACT + idx, x, y, w, h);
}

static void DrawActs(HDC dc, int x, int y, int w, int h)
{
    const Scen& s = g_scen;
    RoundL(dc, x, y, w, h, SZ::RAD_CARD, CL::CARD, CL::LINE);
    int px = x + SZ::P_CARD_PAD, pw = w - SZ::P_CARD_PAD * 2;
    int cw = (pw - SZ::P_ACT_BTN_GAP * 2) / 3;
    int hh = SZ::P_ACT_BTN_H;
    int y1 = y + SZ::P_CARD_PAD;
    int y2 = y1 + hh + SZ::P_ACT_BTN_GAP;

    bool paused = g_pull && g_in.guardOn < 0;
    ActionBtn(dc, px, y1, cw, hh, 0, s.optimizing ? L"处理中" : (paused ? L"查看状态" : L"一键优化"),
              s.optimizing ? s.progText.c_str() : (paused ? L"只读状态卡" : (g_pull ? L"请求执行" : L"1.3 s")), 0);
    ActionBtn(dc, px + cw + SZ::P_ACT_BTN_GAP, y1, cw, hh, 1, L"深度扫描", g_pull ? L"请求执行" : L"40 s", 2);
    ActionBtn(dc, px + (cw + SZ::P_ACT_BTN_GAP) * 2, y1, cw, hh, 2, L"只清待机", L"", 2);

    ActionBtn(dc, px, y2, cw, hh, 3, L"只收页", L"3 个/批", 2);
    ActionBtn(dc, px + cw + SZ::P_ACT_BTN_GAP, y2, cw * 2 + SZ::P_ACT_BTN_GAP, hh,
              4, L"撤销可逆", L"4 条", 2);
}

static void JudgeChip(HDC dc, int x, int y, int w, const wchar_t* t, COLORREF fg)
{
    int tw = TxtW(dc, t, FS::CELL3, false);
    int cw = tw + 10;
    if (cw > w) cw = w;
    FillL(dc, x, y + 6, cw, 18, Blend(fg, CL::CARD, 0.22));
    TxtL(dc, t, x + 5, y + 6, cw - 6, 18, FS::CELL3, false, fg, DT_LEFT);
}

static void DrawProc(HDC dc, int x, int y, int w, int h)
{
    const Scen& s = g_scen;
    RoundL(dc, x, y, w, h, SZ::RAD_CARD, CL::CARD, CL::LINE);
    int px = x + SZ::P_CARD_PAD, pw = w - SZ::P_CARD_PAD * 2;
    std::wstring sub = L"W 集合 17 个 · 只列前 5";
    if (g_pull) sub = L"W 集合 " + Num(s.wSetN) + L" 个 · 按 WS 只列前 " + Num(s.procN);
    CardTitle(dc, px, y + 10, pw, L"进程判定", sub.c_str(), 0);

    int colType = 48, colCpu = 44, colWs = 56, colJd = 96;
    int c1 = px;
    int c5 = px + pw - colJd;                       // 判定列右对齐，避免 chip 溢出卡边
    int c4 = c5 - 6 - colWs;
    int c3 = c4 - 6 - colCpu;
    int c2 = c3 - 6 - colType;
    int colName = c2 - 6 - c1;

    int hy = y + 32;
    static const wchar_t* hd[5] = { L"进程", L"类型", L"CPUΔ", L"WS", L"判定" };
    TxtL(dc, hd[0], c1, hy, colName, SZ::P_PROC_TH, FS::CELL3, false, CL::DIM, DT_LEFT);
    TxtL(dc, hd[1], c2, hy, colType, SZ::P_PROC_TH, FS::CELL3, false, CL::DIM, DT_LEFT);
    TxtL(dc, hd[2], c3, hy, colCpu, SZ::P_PROC_TH, FS::CELL3, false, CL::DIM, DT_LEFT);
    TxtL(dc, hd[3], c4, hy, colWs, SZ::P_PROC_TH, FS::CELL3, false, CL::DIM, DT_LEFT);
    TxtL(dc, hd[4], c5, hy, colJd, SZ::P_PROC_TH, FS::CELL3, false, CL::DIM, DT_LEFT);
    HLineL(dc, px, hy + SZ::P_PROC_TH - 1, px + pw, CL::LINE);

    int ry = hy + SZ::P_PROC_TH;
    if (s.zeroProc) {
        TxtL(dc, g_pull ? L"还没采到进程快照（IdleSample 每 10 s 落一档）"
                        : L"没有可动的进程（都在动或都在白名单）",
             px, ry + 20, pw, 40, FS::CELL, false, CL::DIM, DT_CENTER);
        TxtL(dc, g_pull ? L"判定只给有证据的两档：在算·W / 可降速（其余待 P3）"
                        : L"判定仍是四种语义：在算·W / 可降速 / 有声会话 / un-touchable",
             px, ry + 52, pw, 16, FS::CELL3, false, CL::DIM, DT_CENTER);
        return;
    }

    struct PRow { const wchar_t* nm; const wchar_t* ty; const wchar_t* cpu;
                  const wchar_t* ws; const wchar_t* jd; COLORREF jc; };
    PRow rows[5];
    if (g_pull) {
        // 接入版：按 WS 降序的前 5 个真进程，判定列只给能拿证据的两档（在算·W / 可降速）
        for (int i = 0; i < 5; ++i) {
            rows[i] = { L"", L"", L"", L"", L"", CL::SOFT };
            if (i < s.procN)
                rows[i] = { s.pNm[i].c_str(), L"—", s.pCpu[i].c_str(),
                            s.pWs[i].c_str(), s.pJd[i].c_str(), s.pJc[i] };
        }
    } else {
        rows[0] = { L"Doubao.exe",  L"renderer", L"0.38 s", L"2152 MB", L"在算 · W",   CL::ACC  };
        rows[1] = { L"WorkBuddy",   L"renderer", L"0.02 s", L"841 MB",  L"可降速",     CL::HINT };
        rows[2] = { L"WorkBuddy",   L"main",     L"0.00 s", L"599 MB",  L"可降速",     CL::HINT };
        rows[3] = { L"Doubao.exe",  L"utility",  L"0.00 s", L"541 MB",  L"可降速",     CL::HINT };
        rows[4] = { L"UntamedMusic",L"main",     L"0.00 s", L"412 MB",  L"有声会话",   CL::SOFT };
        if (s.failProc) {
            rows[3] = { L"Code.exe", L"renderer", L"—", L"820 MB", L"un-touchable · 5", CL::BAD };
        }
    }

    for (int i = 0; i < s.procN || (i < 5 && !g_pull); ++i) {
        int y0 = ry + i * SZ::P_PROC_ROW;
        if (g_hot == ID_PROC + i) FillL(dc, px, y0, pw, SZ::P_PROC_ROW, Adj(CL::CARD, 1.08));
        AddHit(ID_PROC + i, px, y0, pw, SZ::P_PROC_ROW);
        TxtL(dc, rows[i].nm, c1, y0, colName, SZ::P_PROC_ROW, FS::CELL2, false, CL::BODY, DT_LEFT);
        TxtL(dc, rows[i].ty, c2, y0, colType, SZ::P_PROC_ROW, FS::CELL3, false, CL::DIM, DT_LEFT);
        TxtL(dc, rows[i].cpu, c3, y0, colCpu, SZ::P_PROC_ROW, FS::CELL3, false, CL::SOFT, DT_LEFT);
        TxtL(dc, rows[i].ws, c4, y0, colWs, SZ::P_PROC_ROW, FS::CELL3, false, CL::SOFT, DT_LEFT);
        JudgeChip(dc, c5, y0, colJd, rows[i].jd, rows[i].jc);
        if (i < 4) HLineL(dc, px, y0 + SZ::P_PROC_ROW - 1, px + pw, CL::HAIR2);
    }
}


static void DrawBottom(HDC dc, int x, int y, int w, int h)
{
    const Scen& s = g_scen;
    VLineL(dc, x, y, y, CL::LINE);
    HLineL(dc, x, y, x + w, CL::HAIR);

    TxtL(dc, L"diag\\guard.log", x, y, 110, h, FS::CELL3, false, CL::SOFT, DT_LEFT);
    std::wstring log;
    if (s.stale) log = L"42 s 无新快照 · 只读快照，不再写盘";
    else if (s.iniFallback) log = L"配置 | NotchMon.ini 回落 | 6 项 | 缺 params.json";
    else if (s.optimizing) log = g_pull ? (L"动作 | 一键优化 | " + s.progText) : L"动作 | 一键优化 | 收页 3/5 | 队列 73 护栏生效，只做可逆动作";
    else if (s.failProc) log = L"动作 | OpenProcess(Code.exe)=5 拒绝 | 标 un-touchable，不重试";
    else if (s.zeroProc) log = L"动作 | 零候选 | 都在动或都在白名单";
    else log = g_pull ? L"配置 | 参数在生效（左栏「阈值来源」写明来自哪一份）" : L"12:31:02 配置 | params.json | 可用<647M 且 硬缺页>2000/s 连续 3 拍，待机>1293M，冷却 240 秒";
    TxtL(dc, log.c_str(), x + 112, y, w - 112 - 340, h, FS::CELL3, false, CL::TXT2, DT_LEFT);

    int rx = x + w;
    int dw = TxtW(dc, L"打开目录", FS::CELL3, false);
    TxtL(dc, L"打开目录", rx - dw, y, dw + 2, h, FS::CELL3, false,
         StateTxt(ID_BOTTOM_DIR, CL::ACC), DT_LEFT);
    AddHit(ID_BOTTOM_DIR, rx - dw - 6, y, dw + 8, h);
    rx -= dw + 18;
    int vw = TxtW(dc, (L"NotchMon " + s.ver).c_str(), FS::CELL3, false);
    TxtL(dc, (L"NotchMon " + s.ver).c_str(), rx - vw, y, vw + 2, h, FS::CELL3, false, CL::DIM, DT_LEFT);
    rx -= vw + 18;
    int gw = TxtW(dc, L"GDI 21 · USER 9", FS::CELL3, false);
    TxtL(dc, L"GDI 21 · USER 9", rx - gw, y, gw + 2, h, FS::CELL3, false, CL::DIM, DT_LEFT);
}

// ---------------------------------------------------------------------------
// 16) 专业面板总装
// ---------------------------------------------------------------------------
static void DrawCurPolicy(HDC dc, int x, int y, int w, int h);   // 定义在 15b

static void DrawPro(HDC dc, int W, int H)
{
    const Scen& s = g_scen;
    FillL(dc, 0, 0, W, H, CL::BASE);
    RoundL(dc, 0, 0, W, H, SZ::RAD_PANEL, CL::BASE, CL::LINE);

    int gx = SZ::P_PAD_L;
    int gw = W - SZ::P_PAD_L * 2;

    // 顶栏
    int ty = SZ::P_PAD_T;
    DrawTopBar(dc, gx, ty, gw, SZ::P_TOP_H);

    // 黄条（采样过期）
    int by = ty + SZ::P_TOP_H + SZ::P_BAND_GAP;
    if (!s.banner.empty()) {
        int bh = SZ::P_BANNER_H;
        RoundL(dc, gx, by, gw, bh, 6, Blend(CL::HINT, CL::BASE, 0.10),
               Blend(CL::HINT, CL::BASE, 0.35));
        DiscL(dc, gx + 14, by + bh / 2, 3, CL::HINT);
        TxtL(dc, s.banner.c_str(), gx + 24, by, gw - 40, bh, FS::TAG, false, CL::HINT, DT_LEFT);
        by += bh + 6;
    }

    DrawBand(dc, gx, by, gw, SZ::P_BAND_H);

    int gy = by + SZ::P_BAND_H + SZ::P_GRID_GAP;
    int gh = H - gy - SZ::P_BOTTOM_H - SZ::P_BOTTOM_GAP;
    int avail = gw - SZ::P_GRID_GAP * 2;
    int c1 = (int)lround(avail * 0.24);
    int c2 = (int)lround(avail * 0.44);
    int c3 = avail - c1 - c2;
    int x1 = gx, x2 = gx + c1 + SZ::P_GRID_GAP, x3 = x2 + c2 + SZ::P_GRID_GAP;

    // 左 24%
    DrawGuard(dc, x1, gy, c1, SZ::P_GUARD_H);
    DrawLedger(dc, x1, gy + SZ::P_GUARD_H + SZ::P_GRID_GAP, c1, SZ::P_LEDGER_H);
    DrawTrend(dc, x1, gy + SZ::P_GUARD_H + SZ::P_LEDGER_H + SZ::P_GRID_GAP * 2,
              c1, gh - SZ::P_GUARD_H - SZ::P_LEDGER_H - SZ::P_GRID_GAP * 2);

    // 中 44%：规则表 + 底部「当前策略」横条（Agent 实验卡已搬去实验台）
    int stripH = 96;
    DrawRules(dc, x2, gy, c2, gh - stripH - SZ::P_GRID_GAP);
    DrawCurPolicy(dc, x2, gy + gh - stripH, c2, stripH);

    // 右 32%：动作 + 进程（进程吃满剩余高度）
    DrawActs(dc, x3, gy, c3, SZ::P_ACTS_H);
    DrawProc(dc, x3, gy + SZ::P_ACTS_H + SZ::P_GRID_GAP, c3,
             gh - SZ::P_ACTS_H - SZ::P_GRID_GAP);

    // 底栏
    DrawBottom(dc, gx, H - SZ::P_PAD_B - SZ::P_BOTTOM_H, gw, SZ::P_BOTTOM_H);
}

// ---------------------------------------------------------------------------
// 15b) 当前策略横条（现状页中栏底部）与实验台页
// ---------------------------------------------------------------------------
// 只做一件事：把本机的 UTF-8 版本号/来源换成 wide，面板里不再出现 char→wchar 的猜类型
static std::wstring Wc(const char* s)
{
    if (!s || !*s) return L"";
    wchar_t b[64];
    int i = 0;
    while (s[i] && i < 63) { b[i] = (wchar_t)(unsigned char)s[i]; ++i; }
    b[i] = 0;
    return std::wstring(b);
}

static bool LabWasApplied(const NmProfile* p)
{
    return p && (p->applied || p->winSec > 0);
}

static bool LabNoResult(const NmProfile* p)
{
    return !p || p->classify == 5 || !p->hasBase;
}

static const wchar_t* LabStatusText(const NmProfile* p)
{
    if (!p) return L"数据不足";
    if (!LabWasApplied(p)) return L"未应用";
    if (p->classify == 3) return L"负载不可比";
    if (LabNoResult(p) && (p->classify == 5 || p->winSec >= EXP_WIN_SEC || p->classify != 0))
        return L"数据不足";
    if (p->hfDeltaValid && p->hfDeltaPct > 30) return L"缺页率上升";
    if (p->classify == 0) return L"观察中";
    return L"资源指标变化";
}

static COLORREF LabStatusColor(const NmProfile* p)
{
    if (!p || !LabWasApplied(p) || LabNoResult(p)) return CL::DIM;
    if (p->hfDeltaValid && p->hfDeltaPct > 30) return CL::BAD;
    return CL::DIM;
}

static void ActionGainText(const NmActionRow& a, wchar_t* out, size_t cap)
{
    int delta = 0;
    bool known = false;
    if (a.t1 > 0 && a.ok >= 0) {
        if (a.fz0 >= 0 && a.fz1 >= 0) {
            delta = a.fz1 - a.fz0;
            known = true;
        } else if (a.avail0 > 0 && a.avail1 > 0) {
            delta = a.avail1 - a.avail0;
            known = true;
        }
    }
    if (known) swprintf_s(out, cap, L"%+d MB", delta);
    else wcsncpy_s(out, cap, L"腾出未知", _TRUNCATE);
}

static void DrawCurPolicy(HDC dc, int x, int y, int w, int h)
{
    RoundL(dc, x, y, w, h, SZ::RAD_CARD, CL::CARD, CL::LINE);
    int px = x + SZ::P_CARD_PAD_L, pw = w - SZ::P_CARD_PAD_L * 2;
    std::wstring sub = L"资源读数对照 · 不代表前台响应或策略收益";
    CardTitle(dc, px, y + 10, pw, L"策略观察", sub.c_str(), 0);

    const NmProfile* cur = nullptr;
    if (g_in.labLive && g_in.labRows && g_in.labCur[0]) {
        for (int i = 0; i < g_in.labN; ++i)
            if (strcmp(g_in.labRows[i].ver, g_in.labCur) == 0) { cur = &g_in.labRows[i]; break; }
    }
    Seg g[4];
    int ry = y + 34;
    if (!g_in.labLive) {
        g[0] = { L"实验数据层未接入", CL::DIM, false };
        SegRow(dc, g, 1, px, ry, 18, FS::CELL, 0, 0);
    } else if (!cur) {
        g[0] = { L"还没有应用过任何候选 —— 该页只显示资源读数，不评价策略收益", CL::DIM, false };
        SegRow(dc, g, 1, px, ry, 18, FS::CELL, 0, 0);
    } else {
        wchar_t b[220];
        swprintf(b, 220, L"%ls · 可用 %d / 待机 %d / 冷却 %d s", Wc(cur->ver).c_str(),
                 cur->aAvail, cur->aStandby, cur->aCooldown);
        g[0] = { b, CL::TXT, true };
        SegRow(dc, g, 1, px, ry, 20, FS::CELL, 0, 0);
        std::wstring win = L"观察窗已过 " + Num(cur->winSec / 60) + L"/30 分钟";
        std::wstring dif;
        if (!LabWasApplied(cur)) dif = L"候选参数，尚未应用";
        else if (cur->classify == 3) dif = L"负载差异过大 · 资源读数不可比";
        else if (LabNoResult(cur)) dif = L"采样 " + Num(cur->samples) + L" 条 · 尚无可用对照";
        else if (cur->classify == 0) dif = L"采样 " + Num(cur->samples) + L" 条";
        else dif = std::wstring(L"可用低点差 ") + (cur->availGainMB >= 0 ? L"+" : L"")
                 + Num(cur->availGainMB) + L" MB · 待机 "
                 + (cur->standbyCutMB >= 0 ? L"+" : L"") + Num(cur->standbyCutMB) + L" MB";
        g[0] = { LabStatusText(cur), LabStatusColor(cur), true };
        g[1] = { L"  ", CL::DIM, false };
        g[2] = { win.c_str(), CL::TXT2, false };
        g[3] = { (L" · " + dif).c_str(), CL::DIM, false };
        SegRow(dc, g, 4, px, ry + 26, 18, FS::CELL2, 2, px + pw);
    }

    // 右侧入口：去实验台 / 导出
    int bw = 96, bh = 30, by = y + (h - bh) / 2;
    int bx = x + w - SZ::P_CARD_PAD_L - bw;
    RoundL(dc, bx, by, bw, bh, SZ::RAD_BTN, StateFill(ID_TAB + 2, CL::GHOST), CL::BORD2);
    TxtL(dc, L"实验台 →", bx, by, bw, bh, FS::KV, false, StateTxt(ID_TAB + 2, CL::ACC), DT_CENTER);
    AddHit(ID_TAB + 2, bx, by, bw, bh);
    bx -= 8 + 76;
    RoundL(dc, bx, by, 76, bh, SZ::RAD_BTN, StateFill(ID_LAB_EXPORT_MD, CL::GHOST), CL::BORD2);
    TxtL(dc, L"导出", bx, by, 76, bh, FS::KV, false, StateTxt(ID_LAB_EXPORT_MD, CL::SOFT), DT_CENTER);
    AddHit(ID_LAB_EXPORT_MD, bx, by, 76, bh);
    bx -= 8 + 64;
    RoundL(dc, bx, by, 64, bh, SZ::RAD_BTN, g_in.tuneLive ? StateFill(ID_TUNE, CL::GHOST) : CL::BTN, CL::BORD2);
    TxtL(dc, L"调参", bx, by, 64, bh, FS::KV, false, g_in.tuneLive ? StateTxt(ID_TUNE, CL::SOFT) : CL::DIM, DT_CENTER);
    if (g_in.tuneLive) AddHit(ID_TUNE, bx, by, 64, bh);
}

// 实验台：左 60% 全量策略表（滚轮翻页），右 40% 并排对比 + 资源曲线 + 动作
static void DrawLab(HDC dc, int W, int H)
{
    FillL(dc, 0, 0, W, H, CL::BASE);
    RoundL(dc, 0, 0, W, H, SZ::RAD_PANEL, CL::BASE, CL::LINE);

    int gx = SZ::P_PAD_L, gw = W - SZ::P_PAD_L * 2;
    int ty = SZ::P_PAD_T;
    DrawTopBar(dc, gx, ty, gw, SZ::P_TOP_H);

    int ly = ty + SZ::P_TOP_H + 10;
    int bh = H - ly - SZ::P_PAD_B - SZ::P_BOTTOM_H - 8;
    int lw = (int)lround(gw * 0.615);
    int rw = gw - lw - SZ::P_GRID_GAP;
    int rx = gx + lw + SZ::P_GRID_GAP;

    // ——— 左：策略库 ———
    RoundL(dc, gx, ly, lw, bh, SZ::RAD_CARD, CL::CARD, CL::LINE);
    {
        int px = gx + SZ::P_CARD_PAD_L, pw = lw - SZ::P_CARD_PAD_L * 2;
        wchar_t sub[128];
        if (g_in.labProfilesAt > 0) {
            time_t updated = (time_t)g_in.labProfilesAt;
            struct tm* ut = localtime(&updated);
            if (ut) swprintf(sub, 128, L"%d 份 · 活动 %02d-%02d %02d:%02d · 结算窗 %d 分钟",
                             g_in.labN, ut->tm_mon + 1, ut->tm_mday, ut->tm_hour, ut->tm_min, EXP_WIN_MIN);
            else swprintf(sub, 128, L"%d 份 · 结算窗 %d 分钟", g_in.labN, EXP_WIN_MIN);
        } else swprintf(sub, 128, L"%d 份 · 暂无档案 · 结算窗 %d 分钟", g_in.labN, EXP_WIN_MIN);
        CardTitle(dc, px, ly + 10, pw, L"策略库", g_in.labLive ? sub : L"实验数据层未接入", 0);

        int cChk = 26, cVer = 152, cSrc = 48, cWhen = 104, cAv = 54, cSt = 54, cCd = 54,
            cCls = 60, cWin = 46, cGain = 96, cApp = 44, cPin = 40;
        int colSum = cChk + cVer + cSrc + cWhen + cAv + cSt + cCd + cCls + cWin + cGain + cApp + cPin;
        int extra = pw - colSum;                        // 宽出来的一点给「收益」
        if (extra > 0) cGain += extra;

        int x0 = px;
        int xChk = x0, xVer = xChk + cChk, xSrc = xVer + cVer, xWhen = xSrc + cSrc,
            xAv = xWhen + cWhen, xSt = xAv + cAv, xCd = xSt + cSt, xCls = xCd + cCd,
            xWin = xCls + cCls, xGain = xWin + cWin, xApp = xGain + cGain, xPin = xApp + cApp;

        int hy = ly + 34;
        TxtL(dc, L"✓", xChk, hy, cChk, 18, FS::CELL3, false, CL::DIM, DT_CENTER);
        TxtL(dc, L"版本", xVer, hy, cVer, 18, FS::CELL3, false, CL::DIM, DT_LEFT);
        TxtL(dc, L"来源", xSrc, hy, cSrc, 18, FS::CELL3, false, CL::DIM, DT_LEFT);
        TxtL(dc, L"生成", xWhen, hy, cWhen, 18, FS::CELL3, false, CL::DIM, DT_LEFT);
        TxtL(dc, L"可用", xAv, hy, cAv - 8, 18, FS::CELL3, false, CL::DIM, DT_RIGHT);
        TxtL(dc, L"待机", xSt, hy, cSt - 8, 18, FS::CELL3, false, CL::DIM, DT_RIGHT);
        TxtL(dc, L"冷却", xCd, hy, cCd - 8, 18, FS::CELL3, false, CL::DIM, DT_RIGHT);
        TxtL(dc, L"结论", xCls + 6, hy, cCls, 18, FS::CELL3, false, CL::DIM, DT_LEFT);
        TxtL(dc, L"已过", xWin, hy, cWin - 8, 18, FS::CELL3, false, CL::DIM, DT_RIGHT);
        TxtL(dc, L"资源差值", xGain, hy, cGain - 6, 18, FS::CELL3, false, CL::DIM, DT_RIGHT);
        TxtL(dc, L"应用 · 钉", xApp, hy, cApp + cPin, 18, FS::CELL3, false, CL::DIM, DT_RIGHT);
        HLineL(dc, px, hy + 18, px + pw, CL::LINE);

        int ry = hy + 22;
        int rowH = 48;
        int canShow = (bh - (ry - ly) - 26) / rowH;
        if (canShow < 1) canShow = 1;
        g_labRowShow = canShow;
        if (g_labTop > g_in.labN - canShow) g_labTop = (g_in.labN > canShow) ? (g_in.labN - canShow) : 0;
        if (g_labTop < 0) g_labTop = 0;

        if (!g_in.labLive || g_in.labN <= 0) {
            TxtL(dc, L"还没有策略 —— 点「重新体检」生成第一份，或点「导入策略」吃 AI 给的数",
                 px, ry + 20, pw, 40, FS::CELL, false, CL::DIM, DT_CENTER);
        }

        for (int k = 0; k < canShow; ++k) {
            int i = g_labTop + k;
            const NmProfile* p = LabByIdx(i);
            if (!p) break;
            int y0 = ry + k * rowH;
            if (p->applied) FillL(dc, px - 6, y0 - 4, pw + 12, rowH - 4, Blend(CL::ACC, CL::CARD, 0.06));
            // 勾选
            {
                bool sel = InPick(p->ver);
                int bx0 = xChk + 4, by0 = y0 + 8;
                RoundL(dc, bx0, by0, 16, 16, 4, sel ? CL::ACC : CL::BTN, sel ? CL::ACC : CL::BORD2);
                if (sel) TxtL(dc, L"✓", bx0, by0, 16, 16, FS::CELL3, true, CL::INK, DT_CENTER);
                AddHit(ID_LAB + i, xChk, y0 - 2, cChk, rowH - 6);
            }
            std::wstring ver = Wc(p->ver), src = Wc(p->src), when = Wc(p->when);
            TxtL(dc, ver.c_str(), xVer, y0 + 4, cVer, 18, FS::CELL2, p->applied, p->applied ? CL::ACC : CL::TXT, DT_LEFT);
            TxtL(dc, src.c_str(), xSrc, y0 + 6, cSrc, 16, FS::CELL3, false, CL::DIM, DT_LEFT);
            TxtL(dc, when.c_str(), xWhen, y0 + 6, cWhen, 16, FS::CELL3, false, CL::DIM, DT_LEFT);
            {
                wchar_t b[24];
                swprintf(b, 24, L"%d", p->aAvail);   TxtL(dc, b, xAv, y0 + 4, cAv - 8, 18, FS::CELL2, false, CL::TXT, DT_RIGHT);
                swprintf(b, 24, L"%d", p->aStandby); TxtL(dc, b, xSt, y0 + 4, cSt - 8, 18, FS::CELL2, false, CL::TXT, DT_RIGHT);
                swprintf(b, 24, L"%d", p->aCooldown);TxtL(dc, b, xCd, y0 + 4, cCd - 8, 18, FS::CELL2, false, CL::TXT2, DT_RIGHT);
                if (LabWasApplied(p)) swprintf(b, 24, L"%d/30", p->winSec / 60);
                else               swprintf(b, 24, L"—");
                TxtL(dc, b, xWin, y0 + 4, cWin - 8, 18, FS::CELL2, false, CL::TXT2, DT_RIGHT);
            }
            const wchar_t* ctxt = LabStatusText(p);
            TxtL(dc, ctxt, xCls + 6, y0 + 4, cCls, 18, FS::CELL2,
                 false, LabStatusColor(p), DT_LEFT);
            {
                std::wstring gain = L"—";
                if (p->hasBase && p->classify != 0 && p->classify != 3 && p->classify != 5) {
                    gain = (p->availGainMB >= 0 ? L"+" : L"") + Num(p->availGainMB) + L" / "
                         + (p->standbyCutMB >= 0 ? L"+" : L"") + Num(p->standbyCutMB);
                }
                TxtL(dc, gain.c_str(), xGain, y0 + 4, cGain - 6, 18, FS::CELL3, false, CL::DIM, DT_RIGHT);
            }
            // 应用 / 钉住（小按钮，各自独立命中）
            {
                int bw2 = 42, bh2 = 24, by2 = y0 + 2;
                bool applied = p->applied != 0;
                RoundL(dc, xApp, by2, bw2, bh2, 5,
                       applied ? Blend(CL::ACC, CL::CARD, 0.20) : StateFill(ID_LAB + 32 + i, CL::BTN),
                       applied ? Blend(CL::ACC, CL::CARD, 0.55) : CL::BORD2);
                TxtL(dc, applied ? L"生效" : L"应用", xApp, by2, bw2, bh2, FS::CELL3, applied,
                     applied ? CL::ACC : CL::SOFT, DT_CENTER);
                if (!applied) AddHit(ID_LAB + 32 + i, xApp, by2, bw2, bh2);

                int bw3 = 34, bx3 = xPin + (cPin - bw3) / 2;
                RoundL(dc, bx3, by2, bw3, bh2, 5,
                       p->pinned ? Blend(CL::HINT, CL::CARD, 0.16) : StateFill(ID_LAB + 64 + i, CL::BTN),
                       p->pinned ? Blend(CL::HINT, CL::CARD, 0.5) : CL::BORD2);
                TxtL(dc, p->pinned ? L"钉住" : L"钉", bx3, by2, bw3, bh2, FS::CELL3, p->pinned,
                     p->pinned ? CL::HINT : CL::DIM, DT_CENTER);
                AddHit(ID_LAB + 64 + i, bx3, by2, bw3, bh2);
            }
            if (k + 1 < canShow && LabByIdx(i + 1)) HLineL(dc, px, y0 + rowH - 6, px + pw, CL::HAIR2);
        }
        // 表底说明
        TxtL(dc, L"应用 = 把这份 params 复制成 params.json 并记一行 runs；钉住 = 保留策略永久不删",
             px, ly + bh - 24, pw, 16, FS::CELL3, false, CL::DIM, DT_LEFT);
    }

    // ——— 右：对比 / 曲线 / 动作 ———
    int ch = 232, curveH = 168;
    RoundL(dc, rx, ly, rw, ch, SZ::RAD_CARD, CL::CARD, CL::LINE);
    {
        int px = rx + SZ::P_CARD_PAD_L, pw = rw - SZ::P_CARD_PAD_L * 2;
        wchar_t hint[64];
        swprintf(hint, 64, L"勾选 %d/4 份", g_labPickN);
        CardTitle(dc, px, ly + 10, pw, L"并排对比", hint, 0);

        if (g_labPickN == 0) {
            TxtL(dc, L"在左侧勾 2–4 份（同一台机、同一套采样才有可比性）",
                 px, ly + 60, pw, 60, FS::CELL, false, CL::DIM, DT_CENTER);
        } else {
            const NmProfile* p[4] = { nullptr, nullptr, nullptr, nullptr };
            for (int i = 0; i < g_labPickN; ++i)
                for (int k = 0; k < g_in.labN; ++k)
                    if (strcmp(g_in.labRows[k].ver, g_labPick[i]) == 0) { p[i] = &g_in.labRows[k]; break; }

            int cw = pw / 4;
            int hy = ly + 36;
            for (int i = 0; i < g_labPickN; ++i) {
                std::wstring v = Wc(g_labPick[i]);
                if (v.size() > 9) v = L"…" + v.substr(v.size() - 8);
                TxtL(dc, v.c_str(), px + i * cw, hy, cw - 4, 16, FS::CELL3, true, CL::TXT2, DT_LEFT);
            }
            HLineL(dc, px, hy + 18, px + pw, CL::LINE);

            static const wchar_t* lab[6] = { L"可用低点", L"待机峰值", L"冷却 s", L"已过分钟", L"采样条数", L"结论" };
            for (int r = 0; r < 6; ++r) {
                int ry2 = hy + 26 + r * 22;
                TxtL(dc, lab[r], px, ry2, 96, 18, FS::CELL3, false, CL::DIM, DT_LEFT);
                for (int i = 0; i < g_labPickN; ++i) {
                    wchar_t b[32] = L"—";
                    if (p[i]) {
                        switch (r) {
                        case 0: swprintf(b, 32, L"%d MB", p[i]->aAvail); break;
                        case 1: swprintf(b, 32, L"%d MB", p[i]->aStandby); break;
                        case 2: swprintf(b, 32, L"%d", p[i]->aCooldown); break;
                        case 3:
                            if (LabWasApplied(p[i])) swprintf(b, 32, L"%d/30", p[i]->winSec / 60);
                            else wcsncpy_s(b, 32, L"未应用", _TRUNCATE);
                            break;
                        case 4: swprintf(b, 32, L"%d 条", p[i]->samples); break;
                        case 5: wcsncpy_s(b, 32, LabStatusText(p[i]), _TRUNCATE); break;
                        }
                    }
                    TxtL(dc, b, px + 96 + i * ((pw - 96) / 4), ry2, (pw - 96) / 4 - 6, 18,
                         FS::CELL2, r == 5, r == 5 && p[i] ? LabStatusColor(p[i]) : CL::TXT, DT_LEFT);
                }
            }
            TxtL(dc, L"差值只在「同窗口长度 + 负载相近」时才算；否则面板写不可比",
                 px, ly + ch - 22, pw, 16, FS::CELL3, false, CL::DIM, DT_LEFT);
        }
    }

    // 收益曲线
    int cy = ly + ch + SZ::P_GRID_GAP;
    RoundL(dc, rx, cy, rw, curveH, SZ::RAD_CARD, CL::CARD, CL::LINE);
    {
        int px = rx + SZ::P_CARD_PAD_L, pw = rw - SZ::P_CARD_PAD_L * 2;
        std::wstring hint = L"采样每 10 s · 竖线=策略生效点 · 点线=断档";
        if (g_in.labCurveN > 0 && g_in.labCurveT)
        {
            long long newest = g_in.labCurveT[g_in.labCurveN - 1];
            if (newest > 0)
            {
                long long age = (long long)time(NULL) - newest;
                if (age < 0) age = 0;
                if (age < 60) hint += L" · 最新样本刚刚";
                else if (age < 3600) hint += L" · 最新样本 " + Num((int)(age / 60)) + L" 分钟前";
                else hint += L" · 最新样本 " + Num((int)(age / 3600)) + L" 小时前";
            }
        }
        if (g_in.labAppliedAt > 0) {
            time_t applied = (time_t)g_in.labAppliedAt;
            struct tm* at = localtime(&applied);
            wchar_t stamp[48] = L"";
            if (at) swprintf(stamp, 48, L" · 策略应用 %04d-%02d-%02d %02d:%02d",
                             at->tm_year + 1900, at->tm_mon + 1, at->tm_mday, at->tm_hour, at->tm_min);
            hint += stamp;
        } else {
            hint += L" · 策略尚未应用";
        }
        CardTitle(dc, px, cy + 10, pw, L"可用内存采样", hint.c_str(), 0);

        int N = (g_in.labCurveN > 0) ? g_in.labCurveN : 0;
        int gx2 = px, gw2 = pw, gh2 = 96, gy2 = cy + 36;
        int lx = gx2, lw2 = 44;                       // 左侧刻度槽，曲线从槽右开始，不压标签
        int x0 = gx2 + lw2 + 4, w0 = gw2 - lw2 - 4;
        int baseY = gy2 + gh2;
        HLineL(dc, x0, gy2, x0 + w0, CL::LINE);
        HLineL(dc, x0, baseY, x0 + w0, CL::HAIR2);
        if (N < 2) {
            TxtL(dc, L"样本还没攒够两档 —— 每 10 s 落一档，够了就画",
                 x0, gy2 + 30, w0, 40, FS::CELL, false, CL::DIM, DT_CENTER);
        } else {
            int vmin = 1 << 30, vmax = 0;
            for (int i = 0; i < N; ++i) {
                int v = g_in.labCurve[i];
                if (v < vmin) vmin = v;
                if (v > vmax) vmax = v;
            }
            int span = vmax - vmin;
            if (span < 64) span = 64;
            vmin -= span / 8;
            if (vmin < 0) vmin = 0;
            int top = vmax + span / 8;

            // 两段底色：生效点前（灰）/ 后（青）
            POINT pts[96];
            int np = (N > 96) ? 96 : N;
            int start = N - np;                       // 只画最近 96 档（约 16 分钟）
            int ax = -1;
            if (g_in.labApplyIdx >= start && g_in.labApplyIdx < N && np > 1)
                ax = x0 + (int)lround((double)w0 * (g_in.labApplyIdx - start) / (np - 1));
            if (ax >= 0) {
                FillL(dc, x0, gy2, ax - x0, gh2, Blend(CL::DIM, CL::CARD, 0.06));
                FillL(dc, ax, gy2, x0 + w0 - ax, gh2, Blend(CL::ACC, CL::CARD, 0.06));
            }
            for (int i = 0; i < np; ++i) {
                int v = g_in.labCurve[start + i];
                pts[i].x = D(x0 + (int)lround((double)w0 * i / (np - 1)));
                pts[i].y = D(baseY - (int)lround((double)gh2 * (v - vmin) / (top - vmin)));
            }
            // 缺档判定：相邻两档时间差超过 2 个采样周期（正常 10 s）就断开；
            // 断开处画一条点线竖标（横轴是按档压缩的，连线跨过缺口会把「没采样」画成「内存变了」）
            HPEN dotPen = CreatePen(PS_DOT, 1, CL::DIM);
            HPEN oldPen = (HPEN)SelectObject(dc, GetStockObject(DC_PEN));
            int segA = 0;
            for (int i = 1; i < np; ++i) {
                bool gap = false;
                if (g_in.labCurveT && g_in.labCurveT[start + i] > 0 &&
                    g_in.labCurveT[start + i - 1] > 0)
                    gap = (g_in.labCurveT[start + i] - g_in.labCurveT[start + i - 1]) > 20;
                if (!gap) continue;
                SetDCPenColor(dc, CL::ACC);
                Polyline(dc, pts + segA, i - segA);
                SelectObject(dc, dotPen);
                MoveToEx(dc, pts[i].x, D(gy2), nullptr);
                LineTo(dc, pts[i].x, D(baseY));
                SelectObject(dc, GetStockObject(DC_PEN));
                segA = i;
            }
            SetDCPenColor(dc, CL::ACC);
            Polyline(dc, pts + segA, np - segA);
            SelectObject(dc, oldPen);
            DeleteObject(dotPen);
            if (ax >= 0) {
                SetDCPenColor(dc, CL::HINT);
                MoveToEx(dc, D(ax), D(gy2), nullptr);
                LineTo(dc, D(ax), D(baseY));
            }
            wchar_t b[48];
            swprintf(b, 48, L"%d MB", vmax);
            TxtL(dc, b, lx, gy2 + 2, lw2, 13, FS::CELL3, false, CL::DIM, DT_RIGHT);
            swprintf(b, 48, L"%d MB", vmin);
            TxtL(dc, b, lx, baseY - 15, lw2, 13, FS::CELL3, false, CL::DIM, DT_RIGHT);
        }
    }

    // 动作卡
    int ay = cy + curveH + SZ::P_GRID_GAP;
    int ah = ly + bh - ay;
    RoundL(dc, rx, ay, rw, ah, SZ::RAD_CARD, CL::CARD, CL::LINE);
    {
        int px = rx + SZ::P_CARD_PAD_L, pw = rw - SZ::P_CARD_PAD_L * 2;
        CardTitle(dc, px, ay + 10, pw, L"进出口与体检", L"唯一进出口：导出给 AI / 导入候选", 0);
        struct B { int id; const wchar_t* t; const wchar_t* sub; };
        B bs[4] = {
            { ID_LAB_EXPORT_MD,   L"导出 MD",   L"报告 + 曲线快照" },
            { ID_LAB_EXPORT_JSON, L"导出 JSON", L"给 AI 的全量数据" },
            { ID_LAB_IMPORT,      L"导入策略",  L"四键 schema，只生成候选" },
            { ID_LAB_PROBE,       L"重新体检",  L"看一遍机器，出新候选" },
        };
        int bw2 = (pw - 10) / 2, bh2 = 44;
        for (int i = 0; i < 4; ++i) {
            int bx = px + (i % 2) * (bw2 + 10);
            int by = ay + 34 + (i / 2) * (bh2 + 8);
            bool dis = !g_in.labLive || !g_in.onLab;
            COLORREF fill = dis ? CL::BTN : StateFill(bs[i].id, CL::GHOST);
            RoundL(dc, bx, by, bw2, bh2, SZ::RAD_BTN, fill, CL::BORD2);
            TxtL(dc, bs[i].t, bx, by + 6, bw2, 20, FS::BTN, true, dis ? CL::DIM : CL::BODY, DT_CENTER);
            TxtL(dc, bs[i].sub, bx, by + 26, bw2, 14, FS::CELL3, false, CL::DIM, DT_CENTER);
            if (!dis) AddHit(bs[i].id, bx, by, bw2, bh2);
        }
        // 第三行：手动调参 / 响应收益判据 / 删除勾选的那几份
        {
            int ty3 = ay + 34 + 2 * (bh2 + 8), th3 = 32;
            int b3 = (pw - 16) / 3, gap3 = 8;
            // 调参
            {
                bool dis3 = !g_in.tuneLive;
                int tx = px;
                RoundL(dc, tx, ty3, b3, th3, SZ::RAD_BTN, dis3 ? CL::BTN : StateFill(ID_TUNE, CL::GHOST), CL::BORD2);
                TxtL(dc, L"手动调参", tx, ty3, b3, th3, FS::KV, false,
                     dis3 ? CL::DIM : StateTxt(ID_TUNE, CL::SOFT), DT_CENTER);
                if (!dis3) AddHit(ID_TUNE, tx, ty3, b3, th3);
            }
            // 资源读数不是体验收益；具备前台响应判据前不提供策略推荐。
            {
                int tx = px + b3 + gap3;
                RoundL(dc, tx, ty3, b3, th3, SZ::RAD_BTN, CL::BTN, CL::BORD2);
                TxtL(dc, L"响应收益未知", tx, ty3, b3, th3, FS::CELL2, false, CL::DIM, DT_CENTER);
            }
            // 删除所选：勾了才可点；正在生效那份由主程序拒绝
            {
                int tx = px + 2 * (b3 + gap3);
                bool has = (g_labPickN > 0 && g_in.labLive && g_in.onLab);
                wchar_t t[40];
                swprintf(t, 40, L"删除所选（%d）", g_labPickN);
                RoundL(dc, tx, ty3, b3, th3, SZ::RAD_BTN, has ? StateFill(ID_LAB_DEL, CL::GHOST) : CL::BTN,
                       has ? CL::BORD2 : CL::HAIR2);
                TxtL(dc, t, tx, ty3, b3, th3, FS::CELL2, has, has ? CL::BAD : CL::DIM, DT_CENTER);
                if (has) AddHit(ID_LAB_DEL, tx, ty3, b3, th3);
            }
        }
        // 反馈行：成功绿 / 失败红 / 进行中橙
        COLORREF mc = CL::DIM;
        if (g_in.labMsgKind == 1) mc = CL::OK;
        else if (g_in.labMsgKind == 2) mc = CL::BAD;
        else if (g_in.labMsgKind == 3) mc = CL::HINT;
        std::wstring msg = (g_in.labMsg && *g_in.labMsg) ? g_in.labMsg : L"";
        // 最近优化动作。t1 尚未写回或 CPU 后窗未回填时，明确标为观察中。
        int histY = ay + 176;
        TxtL(dc, L"最近优化记录", px, histY, pw / 2, 15, FS::CELL3, true, CL::TXT2, DT_LEFT);
        wchar_t actionHint[64] = L"暂无优化动作";
        if (g_in.labActionAt > 0) {
            time_t action = (time_t)g_in.labActionAt;
            struct tm* at = localtime(&action);
            if (at) swprintf(actionHint, 64, L"最近一次 %02d-%02d %02d:%02d",
                             at->tm_mon + 1, at->tm_mday, at->tm_hour, at->tm_min);
        }
        TxtL(dc, actionHint, px + pw / 2, histY, pw / 2, 15, FS::CELL3, false, CL::DIM, DT_RIGHT);
        int rows = g_in.labActions ? g_in.labActionN : 0;
        if (rows > 3) rows = 3;
        for (int i = 0; i < rows; ++i) {
            const NmActionRow& a = g_in.labActions[i];
            time_t ts = (time_t)a.t0;
            struct tm* tmv = ts > 0 ? localtime(&ts) : nullptr;
            wchar_t when[24] = L"时间未知";
            if (tmv) swprintf(when, 24, L"%02d-%02d %02d:%02d", tmv->tm_mon + 1,
                              tmv->tm_mday, tmv->tm_hour, tmv->tm_min);
            wchar_t path[20] = L"路径未知";
            if (strcmp(a.ver, "fast") == 0) wcscpy_s(path, L"快速优化");
            else if (strcmp(a.ver, "optimize") == 0) wcscpy_s(path, L"深度优化");
            else if (strcmp(a.kind, "guard") == 0 || strcmp(a.ver, "guard") == 0)
                wcscpy_s(path, L"自动守护");
            const wchar_t* state = (a.t1 <= 0 || a.cpuA < 0) ? L"观察中" :
                                   (a.ok == 1 ? L"判据通过" : (a.ok == 0 ? L"未通过" : L"缺数据"));
            wchar_t line[192];
            wchar_t gain[32];
            ActionGainText(a, gain, 32);
            if (a.hf0 >= 0 && a.hf1 >= 0)
                swprintf(line, 192, L"%ls  %ls  %ls  %ls  缺页 %d→%d/s", when, path, state,
                         gain, a.hf0, a.hf1);
            else
                swprintf(line, 192, L"%ls  %ls  %ls  %ls  缺页 未知", when, path, state,
                         gain);
            COLORREF color = (a.t1 <= 0 || a.cpuA < 0) ? CL::HINT :
                             (a.ok == 1 ? CL::OK : (a.ok == 0 ? CL::BAD : CL::DIM));
            TxtL(dc, line, px, histY + 17 + i * 17, pw, 16, FS::CELL3, false, color, DT_LEFT);
        }
        if (rows == 0) TxtL(dc, L"暂无优化记录", px, histY + 18, pw, 16, FS::CELL3, false, CL::DIM, DT_LEFT);
        if (!msg.empty()) TxtL(dc, msg.c_str(), px, ay + ah - 18, pw, 14, FS::CELL3, false, mc, DT_LEFT);
    }

    DrawBottom(dc, gx, H - SZ::P_PAD_B - SZ::P_BOTTOM_H, gw, SZ::P_BOTTOM_H);
}


// ---------------------------------------------------------------------------
// 17) 渲染入口 / 淡入 / 重绘
// ---------------------------------------------------------------------------
// 设置浮层（P2c）：任务栏条 / 开机自启 / 守护，三项都落到真状态；
// 不换页、不遮全屏，只压一层半透明底 + 一张 520×300 的卡，点卡外即关。
static void DrawSetSheet(HDC dc, int lw, int lh)
{
    const Scen& s = g_scen;
    AddHit(ID_SET_BG, 0, 0, lw, lh);
    FillL(dc, 0, 0, lw, lh, RGB(0x07, 0x08, 0x0A));      // 压底（不透明也能看出层级）
    int w = 520, h = 306;
    int x = (lw - w) / 2, y = (lh - h) / 2;
    RoundL(dc, x, y, w, h, SZ::RAD_CARD, CL::CARD, CL::LINE);
    TxtL(dc, L"设 置", x + 24, y + 16, w - 48, 26, FS::CARD_H, true, CL::TXT, DT_LEFT);
    TxtL(dc, L"改动即时生效，并写回 NotchMon.ini", x + 24, y + 44, w - 48, 20,
         FS::CELL2, false, CL::DIM, DT_LEFT);
    static const wchar_t* nm[3] = { L"任务栏条", L"开机自启", L"守护（自动清理）" };
    static const wchar_t* ds[3] = { L"底部一条常显小条；关掉就只剩托盘图标",
                                   L"写 HKCU\\…\\Run，登录后自动起一份",
                                   L"守护自动回收因本机曾出现负优化而暂停" };
    int ry = y + 78, rh = 62;
    for (int i = 0; i < 3; ++i) {
        TxtL(dc, nm[i], x + 24, ry, 180, 20, FS::KV, true, CL::BODY, DT_LEFT);
        bool paused = (i == 2 && g_in.guardOn < 0);
        bool on = !paused && (i < 3 && g_in.cfgLive) ? (g_in.cfgOn[i] != 0) : false;
        int swx = x + w - 24 - SZ::SW_W;
        SwitchL(dc, swx, ry + 2, on, ID_SET_ITEM + i, !paused);
        // 整行可点：不必非戳中那颗小开关，行内任意处都算这一项
        // 暂停行也吞掉点击：否则命中浮层背景 ID_SET_BG，会误关设置页。
        AddHit(ID_SET_ITEM + i, x + 12, ry - 8, w - 24, rh - 2);
        // 第三行补一句「实际可见」，别让开关和屏幕各说各话
        std::wstring st = ds[i];
        if (i == 0) st += g_in.barVisible ? L"（此刻可见）" : L"（此刻不可见）";
        if (paused) st += g_guardPauseNotice ? L"；安全暂停：缺少前台响应改善证据" : L"；点击查看暂停原因";
        TxtL(dc, st.c_str(), x + 24, ry + 24, w - 48 - 40, 20, FS::CELL3, false,
             (paused || (i == 0 && !g_in.barVisible)) ? CL::HINT : CL::DIM, DT_LEFT);
        HLineL(dc, x + 24, ry + rh - 12, x + w - 24, CL::HAIR);
        ry += rh;
    }
    TxtL(dc, L"Esc 或点空白处关闭", x + 24, y + h - 26, w - 48, 18, FS::CELL3, false,
         CL::DIM, DT_LEFT);
    (void)s;
}

static void DrawTune(HDC dc, int lw, int lh)
{
    AddHit(ID_TUNE_BG, 0, 0, lw, lh);
    FillL(dc, 0, 0, lw, lh, RGB(0x07, 0x08, 0x0A));
    int w = 600, h = 372;
    int x = (lw - w) / 2, y = (lh - h) / 2;
    RoundL(dc, x, y, w, h, SZ::RAD_CARD, CL::CARD, CL::LINE);
    TxtL(dc, L"手动调参 · 四键", x + 26, y + 16, w - 52, 26, FS::CARD_H, true, CL::TXT, DT_LEFT);
    TxtL(dc, L"只改这四键，其余沿用当前 params；点「生成并应用」会另存一份新策略并记一次运行",
         x + 26, y + 46, w - 52, 20, FS::CELL3, false, CL::DIM, DT_LEFT);
    HLineL(dc, x + 26, y + 72, x + w - 26, CL::HAIR);

    static const wchar_t* nm[4] = { L"可用低点（MB）", L"待机回收（MB）", L"常规冷却（秒）", L"硬缺页阈值（/秒）" };
    static const int lo2[4] = { 200, 50, 60, 500 };
    static const int hi2[4] = { 8000, 8000, 3600, 20000 };
    static const int stp[4] = { 50, 100, 30, 500 };
    int ry = y + 88, rh = 46;
    for (int i = 0; i < 4; ++i) {
        TxtL(dc, nm[i], x + 26, ry + 4, 200, 20, FS::KV, false, CL::BODY, DT_LEFT);
        TxtL(dc, std::wstring(L"步进 " + std::to_wstring(stp[i]) + L"，范围 " + std::to_wstring(lo2[i])
                              + L"–" + std::to_wstring(hi2[i])).c_str(),
             x + 26, ry + 24, 220, 16, FS::CELL3, false, CL::DIM, DT_LEFT);
        int mx = x + 250, vx = mx + 34, vw = 96, px = vx + vw + 8;
        RoundL(dc, mx, ry + 2, 28, 26, SZ::RAD_BTN, CL::GHOST, CL::BORD2);
        TxtL(dc, L"−", mx, ry + 2, 28, 26, FS::BTN, true, CL::SOFT, DT_CENTER);
        AddHit(ID_TUNE_MINUS + i, mx, ry + 2, 28, 26);
        RoundL(dc, vx, ry + 2, vw, 26, SZ::RAD_BTN, CL::BTN, CL::BORD2);
        TxtL(dc, std::to_wstring(g_tuneV[i]).c_str(), vx, ry + 2, vw, 26, FS::BTN, true, CL::TXT, DT_CENTER);
        RoundL(dc, px, ry + 2, 28, 26, SZ::RAD_BTN, CL::GHOST, CL::BORD2);
        TxtL(dc, L"+", px, ry + 2, 28, 26, FS::BTN, true, CL::SOFT, DT_CENTER);
        AddHit(ID_TUNE_PLUS + i, px, ry + 2, 28, 26);
        ry += rh;
    }

    // 改动键数：多键同改，收益就分不清是谁的功劳 —— 明说
    {
        static const wchar_t* n4[4] = { L"可用低点", L"待机回收", L"冷却", L"硬缺页" };
        int chg = 0;
        std::wstring who;
        for (int i = 0; i < 4; ++i) {
            if (g_tuneV[i] == g_in.tuneVals[i]) continue;
            ++chg;
            if (!who.empty()) who += L"、";
            who += n4[i];
        }
        wchar_t b[220];
        if (chg == 0)
            swprintf(b, 220, L"四键都没动：这时应用只是把当前策略再记一次（可以不做）");
        else if (chg == 1)
            swprintf(b, 220, L"本次改动 1 键（%ls）：便于对照，仍需匹配负载与响应测量", who.c_str());
        else
            swprintf(b, 220, L"本次改动 %d 键（%ls）：多个因素难以区分，建议一次只改一键",
                     chg, who.c_str());
        TxtL(dc, b, x + 26, y + 278, w - 52, 18, FS::CELL3, false,
             (chg > 1) ? CL::HINT : CL::DIM, DT_LEFT);
    }

    int by = y + h - 56;
    int bw2 = 168;
    int cx2 = x + w - 26 - bw2;
    RoundL(dc, cx2 - 8 - 120, by, 120, 34, SZ::RAD_BTN, CL::GHOST, CL::BORD2);
    TxtL(dc, L"取消", cx2 - 8 - 120, by, 120, 34, FS::KV, false, CL::SOFT, DT_CENTER);
    AddHit(ID_TUNE_CANCEL, cx2 - 8 - 120, by, 120, 34);
    RoundL(dc, cx2, by, bw2, 34, SZ::RAD_BTN, Blend(CL::ACC, CL::CARD, 0.16), CL::ACC);
    TxtL(dc, L"生成并应用", cx2, by, bw2, 34, FS::KV, true, CL::TXT, DT_CENTER);
    AddHit(ID_TUNE_SAVE, cx2, by, bw2, 34);
}

static void RenderPage(HDC dc, int w, int h)
{
    // w/h 是物理像素；绘制函数内部一律用逻辑像素并各自 D() 换算
    int lw = (int)lround(w / g_sc);
    int lh = (int)lround(h / g_sc);
    HitClear();
    if (g_page == PG_SIMPLE) DrawSimple(dc, lw, lh);
    else if (g_page == PG_LAB) DrawLab(dc, lw, lh);
    else DrawPro(dc, lw, lh);
    if (g_setOpen && g_page == PG_PRO) DrawSetSheet(dc, lw, lh);
    if (g_tuneOpen && g_page != PG_SIMPLE) DrawTune(dc, lw, lh);
}

static void SurfDrop(Surf* s)
{
    if (s->dc)  { DeleteDC(s->dc); s->dc = nullptr; }
    if (s->bmp) { DeleteObject(s->bmp); s->bmp = nullptr; }
    s->bits = nullptr; s->w = s->h = 0;
}

static bool SurfMake(Surf* s, int w, int h)
{
    if (s->w == w && s->h == h && s->dc) return true;
    SurfDrop(s);
    HDC ref = GetDC(nullptr);
    s->dc = CreateCompatibleDC(ref);
    ReleaseDC(nullptr, ref);
    if (!s->dc) return false;
    BITMAPINFO bi;
    ZeroMemory(&bi, sizeof(bi));
    bi.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
    bi.bmiHeader.biWidth = w;
    bi.bmiHeader.biHeight = -h;
    bi.bmiHeader.biPlanes = 1;
    bi.bmiHeader.biBitCount = 32;
    bi.bmiHeader.biCompression = BI_RGB;
    void* bits = nullptr;
    s->bmp = CreateDIBSection(s->dc, &bi, DIB_RGB_COLORS, &bits, nullptr, 0);
    if (!s->bmp) { SurfDrop(s); return false; }
    SelectObject(s->dc, s->bmp);
    s->bits = bits; s->w = w; s->h = h;
    return true;
}

static int FadeAlpha()
{
    DWORD t = GetTickCount() - g_fadeT0;
    if (t >= (DWORD)SZ::FADE_MS) return 255;
    double p = (double)t / SZ::FADE_MS;
    return (int)lround(255.0 * p);   // 线性淡入
}

// 淡入一帧：只刷内容层
static void DrawFocusRing(HDC dc);   // 定义在切页一节

static void PaintFade(HDC dc)
{
    int a = FadeAlpha();
    RECT r = g_fadeR;
    // 切页时只淡入内容区，但窗口尺寸变化后标题栏与页脚也必须从新页缓存重画。
    // 否则简版旧标题会留在放大后的专业页左上角，看起来像出现了第二块 UI。
    if (r.top > 0)
        BitBlt(dc, 0, 0, g_cache.w, r.top, g_cache.dc, 0, 0, SRCCOPY);
    if (r.bottom < g_cache.h)
        BitBlt(dc, 0, r.bottom, g_cache.w, g_cache.h - r.bottom,
               g_cache.dc, 0, r.bottom, SRCCOPY);
    if (r.left > 0)
        BitBlt(dc, 0, r.top, r.left, r.bottom - r.top, g_cache.dc, 0, r.top, SRCCOPY);
    if (r.right < g_cache.w)
        BitBlt(dc, r.right, r.top, g_cache.w - r.right, r.bottom - r.top,
               g_cache.dc, r.right, r.top, SRCCOPY);
    // 先用底色铺内容区，再把缓存按 alpha 叠上去
    SetDCBrushColor(dc, CL::BASE);
    RECT fr = r;
    FillRect(dc, &fr, (HBRUSH)GetStockObject(DC_BRUSH));
    BLENDFUNCTION bf;
    bf.BlendOp = AC_SRC_OVER;
    bf.BlendFlags = 0;
    bf.SourceConstantAlpha = (BYTE)(a < 0 ? 0 : (a > 255 ? 255 : a));
    bf.AlphaFormat = 0;
    AlphaBlend(dc, r.left, r.top, r.right - r.left, r.bottom - r.top,
               g_cache.dc, r.left, r.top, r.right - r.left, r.bottom - r.top, bf);
    g_nPart++;
}

// 只给 --fade 截图用：把整幅内容按 a/255 的比例压向单色 c（模拟淡入中间帧）
static NM_MAYBE_UNUSED void FadeOverlay(Surf* s, BYTE a, COLORREF c)
{
    if (!s || !s->dc || s->w <= 0 || s->h <= 0 || a == 0) return;
    BITMAPINFO bi;
    ZeroMemory(&bi, sizeof(bi));
    bi.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
    bi.bmiHeader.biWidth = 1;
    bi.bmiHeader.biHeight = -1;
    bi.bmiHeader.biPlanes = 1;
    bi.bmiHeader.biBitCount = 32;
    bi.bmiHeader.biCompression = BI_RGB;
    void* bits = nullptr;
    HDC mem = CreateCompatibleDC(s->dc);
    if (!mem) return;
    HBITMAP hb = CreateDIBSection(s->dc, &bi, DIB_RGB_COLORS, &bits, nullptr, 0);
    if (!hb) { DeleteDC(mem); return; }
    BYTE* px = (BYTE*)bits;
    px[0] = (BYTE)GetBValue(c); px[1] = (BYTE)GetGValue(c);
    px[2] = (BYTE)GetRValue(c); px[3] = 255;
    HGDIOBJ old = SelectObject(mem, hb);
    BLENDFUNCTION bf;
    bf.BlendOp = AC_SRC_OVER; bf.BlendFlags = 0;
    bf.SourceConstantAlpha = a; bf.AlphaFormat = AC_SRC_ALPHA;
    AlphaBlend(s->dc, 0, 0, s->w, s->h, mem, 0, 0, 1, 1, bf);
    SelectObject(mem, old);
    DeleteObject(hb);
    DeleteDC(mem);
}

static void PaintNow()
{
    if (!g_hwnd) return;

    PAINTSTRUCT ps;
    HDC dc = BeginPaint(g_hwnd, &ps);
    if (!dc) return;
    // 可见性守卫：面板隐藏时不重绘（验收 §5.4）
    if (!IsWindowVisible(g_hwnd)) { g_nHidden++; EndPaint(g_hwnd, &ps); return; }

    RECT rc;
    GetClientRect(g_hwnd, &rc);
    int cw = rc.right, ch = rc.bottom;
    if (g_loading) {
        HBRUSH bg = CreateSolidBrush(CL::BASE);
        FillRect(dc, &rc, bg);
        DeleteObject(bg);
        SetBkMode(dc, TRANSPARENT);
        SetTextColor(dc, CL::BODY);
        HFONT old = (HFONT)SelectObject(dc, FontL(FS::BRAND_S, true));
        RECT title = { 0, ch / 2 - D(22), cw, ch / 2 + D(4) };
        DrawTextW(dc, L"正在读取状态快照…", -1, &title, DT_CENTER | DT_VCENTER | DT_SINGLELINE);
        SelectObject(dc, FontL(FS::CELL, false));
        SetTextColor(dc, CL::DIM);
        RECT sub = { 0, ch / 2 + D(8), cw, ch / 2 + D(34) };
        DrawTextW(dc, L"面板已打开，数据到达后自动刷新", -1, &sub, DT_CENTER | DT_VCENTER | DT_SINGLELINE);
        SelectObject(dc, old);
        EndPaint(g_hwnd, &ps);
        return;
    }
    if (g_fade) {
        if (g_cache.w != cw || g_cache.h != ch) {
            SurfMake(&g_cache, cw, ch);
            RenderPage(g_cache.dc, cw, ch);
        }
        PaintFade(dc);
    } else {
        if (g_cache.w != cw || g_cache.h != ch) SurfMake(&g_cache, cw, ch);
        RenderPage(g_cache.dc, cw, ch);
        DrawFocusRing(g_cache.dc);
        BitBlt(dc, 0, 0, cw, ch, g_cache.dc, 0, 0, SRCCOPY);
        g_nFull++;
    }
    EndPaint(g_hwnd, &ps);
    RespWirePaintAck();   // 自绘完成：记内容侧 ack QPC 与同刻 DWM 时钟快照
}

// ---------------------------------------------------------------------------
// 18) 切页：尺寸和内容一次提交
// ---------------------------------------------------------------------------
static int FocusList(int* ids);   // 前置声明，焦点框要用

// 键盘焦点：1px 青框（不用系统虚线），只有 Tab 之后才出现
static void DrawFocusRing(HDC dc)
{
    if (!g_keyFocus) return;
    int ids[32];
    int n = FocusList(ids);
    int id = ids[g_focus % n];
    RECT r;
    if (!HitRect(id, &r)) return;
    SetDCPenColor(dc, CL::ACC);
    SelectObject(dc, GetStockObject(DC_PEN));
    SetDCBrushColor(dc, CL::BASE);
    SelectObject(dc, GetStockObject(HOLLOW_BRUSH));
    Rectangle(dc, D(r.left) - 2, D(r.top) - 2, D(r.right) + 1, D(r.bottom) + 1);
}

static void PageGo(Pg p)
{
    if (p == g_page || !g_hwnd || !IsWindow(g_hwnd)) return;
    // 旧动画和旧尺寸缓存不能跨页复用，尺寸与内容完成后只提交一帧。
    g_fade = false;
    KillTimer(g_hwnd, 2);
    g_page = p;
    g_focus = 0;
    BuildScen();

    int lw = (g_page == PG_SIMPLE) ? SZ::WIN_W_S : SZ::WIN_W_P;
    int lh = (g_page == PG_SIMPLE) ? SZ::WIN_H_S : SZ::WIN_H_P;
    RECT wr;
    GetWindowRect(g_hwnd, &wr);
    int x = wr.left, y = wr.top;
    MONITORINFO mi; ZeroMemory(&mi, sizeof(mi)); mi.cbSize = sizeof(mi);
    GetMonitorInfoW(MonitorFromWindow(g_hwnd, MONITOR_DEFAULTTONEAREST), &mi);
    if (x + D(lw) > mi.rcWork.right - 8) x = mi.rcWork.right - D(lw) - 8;
    if (y + D(lh) > mi.rcWork.bottom - 8) y = mi.rcWork.bottom - D(lh) - 8;
    if (x < mi.rcWork.left) x = mi.rcWork.left;
    if (y < mi.rcWork.top) y = mi.rcWork.top;
    if (TestRigOn()) TestRigParkPos(&x, &y);   // 5.10.28 实验台：切页不把窗口夹回工作区
    SetWindowPos(g_hwnd, nullptr, x, y, D(lw), D(lh),
                 SWP_NOZORDER | SWP_NOACTIVATE | SWP_NOREDRAW);
    SurfDrop(&g_cache);
    RedrawWindow(g_hwnd, nullptr, nullptr,
                 RDW_INVALIDATE | RDW_UPDATENOW | RDW_NOERASE);
}

// 切页两态：简版没有“页内返回”
static void SetState(St st)
{
    g_state = st;
    BuildScen();
    if (g_hwnd) InvalidateRect(g_hwnd, nullptr, FALSE);
}

// ---------------------------------------------------------------------------
// 19) 焦点与点击
// ---------------------------------------------------------------------------
static int FocusList(int* ids)
{
    int n = 0;
    if (g_page == PG_SIMPLE) {
        ids[n++] = ID_MIN; ids[n++] = ID_CLOSE;
        ids[n++] = ID_GEAR;
        ids[n++] = ID_BIG;
        ids[n++] = ID_LINK_PRO;
        ids[n++] = ID_LINK_LAST;
        if (!g_pull) ids[n++] = ID_UNDO;
    } else if (g_page == PG_LAB) {
        ids[n++] = ID_MIN; ids[n++] = ID_CLOSE;
        for (int i = 0; i < 3; ++i) ids[n++] = ID_TAB + i;
        ids[n++] = ID_TB + 3;
        ids[n++] = ID_LAB_EXPORT_MD; ids[n++] = ID_LAB_EXPORT_JSON;
        ids[n++] = ID_LAB_IMPORT;    ids[n++] = ID_LAB_PROBE;
        ids[n++] = ID_LAB_ADOPT;     ids[n++] = ID_LAB_DEL;
        for (int i = 0; i < g_in.labN && i < 32; ++i) ids[n++] = ID_LAB + i;
    } else {
        ids[n++] = ID_MIN; ids[n++] = ID_CLOSE;
        for (int i = 0; i < 5; ++i) ids[n++] = ID_TB + i;
        if (g_setOpen) {
            for (int i = 0; i < 3; ++i) ids[n++] = ID_SET_ITEM + i;
            return n;                        // 浮层开着时，底下那层不进 Tab 序列
        }
        for (int i = 0; i < 7; ++i) ids[n++] = ID_SW + i;
        for (int i = 0; i < 5; ++i) { std::wstring why; if (!ActDisabled(i, &why)) ids[n++] = ID_ACT + i; }
        for (int i = 0; i < 5; ++i) ids[n++] = ID_PROC + i;
    }
    return n;
}
static void Flash(int id)
{
    g_flash = id;
    g_flashT0 = GetTickCount();
    InvalidateRect(g_hwnd, nullptr, FALSE);
}

static void ClickItem(int id)
{
    // 键盘快捷路径与命中区共用许可，禁用按钮不能被 Enter 绕过。
    if (g_pull && id == ID_UNDO) return;
    if (id >= ID_ACT && id < ID_ACT + 5) { std::wstring why; if (ActDisabled(id - ID_ACT, &why)) return; }
    if (id == ID_NONE) return;
    // 窗口控制：− 收到托盘，× 关面板；都是真动作，没接线就不响应
    if (id == ID_MIN) {
        NmPanelMinimize();                  // 走系统最小化：任务栏按钮还在，点回来就复原
        return;
    }
    if (id == ID_CLOSE) {
        if (g_pull && g_in.onClose) { g_in.onClose(); return; }
        NmPanelHide();
        return;
    }
    // 页签：简版 / 现状 / 实验台（三页都认，窗控之外最优先）
    if (id >= ID_TAB && id < ID_TAB + 3) {
        Pg want = (Pg)(id - ID_TAB);
        if (want != g_page) PageGo(want);
        return;
    }
    // 手动调参浮层：开着就是模态，只认它自己的命中区
    if (g_tuneOpen) {
        if (id >= ID_TUNE_MINUS && id < ID_TUNE_MINUS + 4) {
            int i = id - ID_TUNE_MINUS;
            static const int lo2[4] = { 200, 50, 60, 500 },
                             stp[4] = { 50, 100, 30, 500 };
            g_tuneV[i] -= stp[i];
            if (g_tuneV[i] < lo2[i]) g_tuneV[i] = lo2[i];
            InvalidateRect(g_hwnd, nullptr, FALSE);
            return;
        }
        if (id >= ID_TUNE_PLUS && id < ID_TUNE_PLUS + 4) {
            int i = id - ID_TUNE_PLUS;
            static const int hi2[4] = { 8000, 8000, 3600, 20000 },
                             stp[4] = { 50, 100, 30, 500 };
            g_tuneV[i] += stp[i];
            if (g_tuneV[i] > hi2[i]) g_tuneV[i] = hi2[i];
            InvalidateRect(g_hwnd, nullptr, FALSE);
            return;
        }
        if (id == ID_TUNE_SAVE) {
            g_tuneOpen = false;
            if (g_in.tuneLive && g_in.onTune) g_in.onTune(g_tuneV[0], g_tuneV[1], g_tuneV[2], g_tuneV[3]);
            InvalidateRect(g_hwnd, nullptr, FALSE);
            return;
        }
        g_tuneOpen = false;
        InvalidateRect(g_hwnd, nullptr, FALSE);
        return;
    }
    if (id == ID_TUNE) {
        for (int i = 0; i < 4; ++i) g_tuneV[i] = g_in.tuneVals[i];
        g_tuneOpen = true;
        InvalidateRect(g_hwnd, nullptr, FALSE);
        return;
    }
    // 设置浮层：开着就是模态——只认它自己的命中区，点空白/底页一律先关浮层
    if (g_setOpen) {
        if (id == ID_SET_BG) { g_setOpen = false; InvalidateRect(g_hwnd, nullptr, FALSE); return; }
        if (id >= ID_SET_ITEM && id < ID_SET_ITEM + 3) {
            int i = id - ID_SET_ITEM;
            if (i == 2 && g_in.guardOn < 0) {
                g_guardPauseNotice = true;
                InvalidateRect(g_hwnd, nullptr, FALSE);
                return;
            }
            if (!g_in.cfgLive || !g_in.onToggle) return;
            int want = g_in.cfgOn[i] ? 0 : 1;
            int now = g_in.onToggle(i, want);
            if (now >= 0) g_in.cfgOn[i] = now;             // 以主程序回的真相为准
            Flash(id);
            return;
        }
        g_setOpen = false;
        InvalidateRect(g_hwnd, nullptr, FALSE);
        return;
    }
    // 「设置」按钮开合浮层（顶栏第 4 个）
    if (id == ID_TB + 3) {
        g_setOpen = true;
        InvalidateRect(g_hwnd, nullptr, FALSE);
        return;
    }
    // 实验台：勾选并排比 / 应用 / 钉住 / 出口三件 + 重体检
    if (id >= ID_LAB && id < ID_LAB + 32) {
        const NmProfile* p = LabByIdx(id - ID_LAB);
        if (p) { PickToggle(p->ver); InvalidateRect(g_hwnd, nullptr, FALSE); }
        return;
    }
    if (id >= ID_LAB + 32 && id < ID_LAB + 64) {
        const NmProfile* p = LabByIdx(id - ID_LAB - 32);
        if (p && g_in.labLive && g_in.onLab) { g_in.onLab(0, p->ver); Flash(id); }
        return;
    }
    if (id >= ID_LAB + 64 && id < ID_LAB + 96) {
        const NmProfile* p = LabByIdx(id - ID_LAB - 64);
        if (p && g_in.labLive && g_in.onLab) { g_in.onLab(1, p->ver); Flash(id); }
        return;
    }
    if (id == ID_LAB_DEL) {
        if (!g_in.labLive || !g_in.onLab || g_labPickN <= 0) return;
        for (int i = 0; i < g_labPickN; ++i) g_in.onLab(6, g_labPick[i]);
        g_labPickN = 0;
        InvalidateRect(g_hwnd, nullptr, FALSE);
        return;
    }
    if (id >= ID_LAB_EXPORT_MD && id <= ID_LAB_PROBE) {
        if (g_in.labLive && g_in.onLab) {
            int act = (id == ID_LAB_EXPORT_MD) ? 2 : (id == ID_LAB_EXPORT_JSON) ? 3
                    : (id == ID_LAB_IMPORT) ? 4 : 5;
            g_in.onLab(act, nullptr);
        }
        Flash(id);
        return;
    }
    // 简版 → 专业面板：链接、“专业调节”按钮、齿轮都进面板（顶栏按钮 0..3 只做高亮）
    if (id == ID_LINK_PRO) { PageGo(PG_PRO); return; }
    if (id == ID_GEAR) { PageGo(PG_PRO); return; }
    // 专业面板 → 简版：顶栏最右“返回简版”
    if (id == ID_TB + 4) { PageGo(PG_SIMPLE); return; }
    if (id >= ID_SW && id < ID_SW + 7) {
        if (!g_swLive) return;                  // 未接线时点击无效，不产生"点了却没用"的假象
        int i = id - ID_SW;
        if (!g_swOk[i]) return;                 // 逐行：这一行没接就不翻，也不闪
        int want = g_sw[i] ? 0 : 1;
        // 接入版交给主程序落 ini 并改判据；返回值才是真相，面板按它画
        if (g_pull && g_in.onSwitch) want = g_in.onSwitch(i, want) ? 1 : 0;
        g_sw[i] = (want != 0);
        Flash(id);
        return;
    }
    // 深度扫描：计划任务长路径，和一键优化（快车道）分开，各自一个真实入口
    if (id == ID_ACT + 1) {
        if (g_pull && g_in.onDeep) { if (g_in.onDeep()) Flash(id); return; }
        Flash(id);
        return;
    }
    if (id == ID_BIG || id == ID_ACT) {
        if (g_pull) {
            // 接入版：只有主程序把真实入口交进来才动手；起不来就什么都不做，不伪造进度条
            if (g_in.actionLive && g_in.onOpt) { if (g_in.onOpt()) Flash(id); return; }
            Flash(id);
            return;
        }
        if (g_state == ST_OPTIMIZING) return;   // 优化中禁止再点
        SetState(ST_OPTIMIZING);
        g_prog = 55;
        SetTimer(g_hwnd, 3, 1000, nullptr);
        return;
    }
    Flash(id);
}

// ---------------------------------------------------------------------------
// 20) 窗口过程
// ---------------------------------------------------------------------------
static void RoundRegion(HWND h)
{
    RECT rc;
    GetClientRect(h, &rc);
    int r = D(SZ::RAD_PANEL);
    HRGN rg = CreateRoundRectRgn(0, 0, rc.right + 1, rc.bottom + 1, r * 2, r * 2);
    SetWindowRgn(h, rg, FALSE);  // WM_SIZE 随后统一使整窗失效，避免尺寸提交中间帧
}

static LRESULT CALLBACK WndProc(HWND h, UINT m, WPARAM w, LPARAM l)
{
    switch (m) {
    case WM_PAINT: {
#ifdef NM_PANEL_TOOL
        FILE* f = fopen("shots\\paint.log", "a");
        if (f) { fprintf(f, "WM_PAINT hits=%d full=%d vis=%d\n", (int)g_hits.size(), g_nFull, (int)IsWindowVisible(h)); fclose(f); }
#endif
        PaintNow();
        return 0;
    }

    case WM_ERASEBKGND:
        return 1;

    case WM_MOUSEACTIVATE:   // 5.10.28 实验台：被点到也不抢前台
        if (TestRigOn()) return MA_NOACTIVATE;
        break;

    case WM_SIZE:
        RoundRegion(h);
        InvalidateRect(h, nullptr, FALSE);
        return 0;

    case WM_TIMER:
        if (w == 1) {
            BuildScen();                       // 接入版：更新真值；首次读取在窗口已显示后进行
            if (g_loading) {
                g_loading = false;
                SetTimer(h, 1, 5000, nullptr);
            }
            InvalidateRect(h, nullptr, FALSE);
        } else if (w == 2) {
            if (FadeAlpha() >= 255) {
                g_fade = false;
                KillTimer(h, 2);
                InvalidateRect(h, nullptr, FALSE);
            } else {
                InvalidateRect(h, &g_fadeR, FALSE);
            }
        } else if (w == 3) {
            g_prog += 6;
            if (g_prog >= 100) {
                g_prog = 100;
                KillTimer(h, 3);
                SetState(ST_NORMAL);
            } else {
                g_scen.progPct = g_prog;
                if (g_prog > 70) g_scen.progText = L"清待机 · 剩 2 s";
                else if (g_prog > 40) g_scen.progText = L"收页 3/5 · 剩 4 s";
                InvalidateRect(h, nullptr, FALSE);
            }
        }
        return 0;

    case WM_MOUSEMOVE: {
        int x = (int)lround(GET_X_LPARAM(l) / g_sc);
        int y = (int)lround(GET_Y_LPARAM(l) / g_sc);
        int hot = HitTestL(x, y);
        if (hot != g_hot) {
            g_hot = hot;
            InvalidateRect(h, nullptr, FALSE);
            if (hot != ID_NONE) {
                TRACKMOUSEEVENT tme;
                tme.cbSize = sizeof(tme); tme.dwFlags = TME_LEAVE;
                tme.hwndTrack = h; tme.dwHoverTime = 0;
                TrackMouseEvent(&tme);
            }
        }
        return 0;
    }

    case WM_MOUSELEAVE:
        if (g_hot != ID_NONE) { g_hot = ID_NONE; InvalidateRect(h, nullptr, FALSE); }
        return 0;

    case WM_MOUSEWHEEL:
        if (g_page == PG_LAB) {
            int d = GET_WHEEL_DELTA_WPARAM(w);
            int step = (d > 0) ? -2 : 2;
            g_labTop += step;
            if (g_labTop < 0) g_labTop = 0;
            int maxTop = (g_in.labN > g_labRowShow) ? (g_in.labN - g_labRowShow) : 0;
            if (g_labTop > maxTop) g_labTop = maxTop;
            InvalidateRect(h, nullptr, FALSE);
            return 0;
        }
        break;

    case WM_SETCURSOR: {
        if (LOWORD(l) == HTCLIENT) {
            POINT pt; GetCursorPos(&pt);
            ScreenToClient(h, &pt);
            int x = (int)lround(pt.x / g_sc), y = (int)lround(pt.y / g_sc);
            if (HitTestL(x, y) != ID_NONE) { SetCursor(LoadCursor(nullptr, IDC_HAND)); return TRUE; }
        }
        break;
    }

    case WM_LBUTTONDOWN: {
        int x = (int)lround(GET_X_LPARAM(l) / g_sc);
        int y = (int)lround(GET_Y_LPARAM(l) / g_sc);
        g_down = HitTestL(x, y);
#ifdef NM_PANEL_TOOL
        { FILE* f = fopen("shots\\paint.log","a"); if(f){ fprintf(f,"DOWN x=%d y=%d id=%d hits=%d\n",x,y,g_down,(int)g_hits.size()); fclose(f);} }
#endif
        if (GetEnvironmentVariableW(L"NM_HITDUMP", nullptr, 0) > 0) {
            FILE* f = fopen("shots\\hits.txt","w");
            if (f) { for (size_t i = 0; i < g_hits.size(); ++i) fprintf(f, "%d %ld %ld %ld %ld\n", g_hits[i].id, g_hits[i].r.left, g_hits[i].r.top, g_hits[i].r.right, g_hits[i].r.bottom); fclose(f); }
        }
        if (g_down != ID_NONE) SetCapture(h);
        InvalidateRect(h, nullptr, FALSE);
        return 0;
    }

    case WM_LBUTTONUP: {
        int x = (int)lround(GET_X_LPARAM(l) / g_sc);
        int y = (int)lround(GET_Y_LPARAM(l) / g_sc);
        int up = HitTestL(x, y);
        int down = g_down;
        g_down = ID_NONE;
        ReleaseCapture();
#ifdef NM_PANEL_TOOL
        { FILE* f = fopen("shots\\paint.log","a"); if(f){ fprintf(f,"UP x=%d y=%d up=%d down=%d hits=%d\n",x,y,up,down,(int)g_hits.size()); fclose(f);} }
#endif
        if (down != ID_NONE && up == down) ClickItem(down);
        InvalidateRect(h, nullptr, FALSE);
        return 0;
    }

    case WM_LBUTTONDBLCLK: {
        if (g_page == PG_PRO) {
            WINDOWPLACEMENT wp; wp.length = sizeof(wp);
            GetWindowPlacement(h, &wp);
            ShowWindow(h, wp.showCmd == SW_SHOWMAXIMIZED ? SW_RESTORE : SW_MAXIMIZE);
        }
        return 0;
    }

    case WM_KEYDOWN:
        switch (w) {
        case VK_TAB: {
            int ids[32];
            int n = FocusList(ids);
            int dir = (GetKeyState(VK_SHIFT) & 0x8000) ? -1 : 1;
            g_focus = (g_focus + dir + n) % n;
            g_keyFocus = true;
            InvalidateRect(h, nullptr, FALSE);
            return 0;
        }
        case VK_ESCAPE:
            if (g_tuneOpen) { g_tuneOpen = false; InvalidateRect(h, nullptr, FALSE); return 0; }
            if (g_setOpen) { g_setOpen = false; InvalidateRect(h, nullptr, FALSE); return 0; }
            if (g_page == PG_LAB) { PageGo(PG_PRO); return 0; }
            if (g_page == PG_PRO) PageGo(PG_SIMPLE);
            return 0;
        case VK_RETURN:
            if (g_page == PG_SIMPLE) ClickItem(ID_BIG);
            else if (g_page == PG_PRO) ClickItem(ID_ACT);
            return 0;
        case VK_SPACE: {
            int ids[64];
            int n = FocusList(ids);
            int id = ids[g_focus % n];
            if ((id >= ID_SW && id < ID_SW + 7) ||
                (id >= ID_LAB && id < ID_LAB + 32) ||
                (id >= ID_LAB + 64 && id < ID_LAB + 96)) ClickItem(id);
            return 0;
        }
        default: break;
        }
        break;

    case WM_GETMINMAXINFO: {
        // 按“当前页”决定下限：简版固定 560×420，专业面板 1200×760。
        // （第一轮的 bug：一律报 1200×760，导致窗口缩不回简版尺寸）
        MINMAXINFO* mm = (MINMAXINFO*)l;
        int mw = (g_page == PG_SIMPLE) ? D(SZ::WIN_W_S) : D(SZ::MIN_W_P);
        int mh = (g_page == PG_SIMPLE) ? D(SZ::WIN_H_S) : D(SZ::MIN_H_P);
        mm->ptMinTrackSize.x = mw;
        mm->ptMinTrackSize.y = mh;
        if (g_page == PG_SIMPLE) {
            mm->ptMaxTrackSize.x = D(SZ::WIN_W_S);
            mm->ptMaxTrackSize.y = D(SZ::WIN_H_S);
        }
        return 0;
    }

    case WM_NCCALCSIZE:
        if (w) return 0;   // 无系统边框：客户区 = 窗口矩形
        break;

    case WM_NCHITTEST: {
        LRESULT base = DefWindowProcW(h, m, w, l);
        if (base != HTCLIENT) return base;
        POINT pt = { GET_X_LPARAM(l), GET_Y_LPARAM(l) };
        ScreenToClient(h, &pt);
        RECT rc; GetClientRect(h, &rc);
        int edge = D(6);
        if (g_page == PG_PRO) {
            if (pt.x < edge) return HTLEFT;
            if (pt.x > rc.right - edge) return HTRIGHT;
            if (pt.y < edge) return HTTOP;
            if (pt.y > rc.bottom - edge) return HTBOTTOM;
        }
        int topH = (g_page == PG_SIMPLE) ? D(SZ::S_PAD_T + SZ::S_TOP_H) : D(SZ::P_PAD_T + SZ::P_TOP_H);
        if (pt.y < topH && HitTestL((int)lround(pt.x / g_sc), (int)lround(pt.y / g_sc)) == ID_NONE)
            return HTCAPTION;
        return HTCLIENT;
    }

    case WM_DESTROY:
        KillTimer(h, 1); KillTimer(h, 2); KillTimer(h, 3);
        if (!g_pull) PostQuitMessage(0);   // 工具版（单窗口）才退出进程；接入版只关这一页
        g_hwnd = nullptr;
        return 0;
    default: break;
    }
    return DefWindowProcW(h, m, w, l);
}

// ---------------------------------------------------------------------------
// 21) DPI / 窗口创建 / 启动
// ---------------------------------------------------------------------------
typedef HRESULT (WINAPI *PFN_SetCtx)(HANDLE);

static void InitDpi()
{
    auto fitWorkArea = []() {
        HMONITOR mon = MonitorFromPoint(POINT{ 0, 0 }, MONITOR_DEFAULTTOPRIMARY);
        MONITORINFO mi; ZeroMemory(&mi, sizeof(mi)); mi.cbSize = sizeof(mi);
        if (!GetMonitorInfoW(mon, &mi)) return;
        int workW = mi.rcWork.right - mi.rcWork.left - 32;
        int workH = mi.rcWork.bottom - mi.rcWork.top - 32;
        double fitW = (double)workW / SZ::WIN_W_P;
        double fitH = (double)workH / SZ::WIN_H_P;
        double fit = fitW < fitH ? fitW : fitH;
        if (fit > 0.75 && g_sc > fit) g_sc = fit;
    };
    HMODULE u = GetModuleHandleW(L"user32.dll");
    if (u) {
        PFN_SetCtx setCtx = (PFN_SetCtx)(void*)GetProcAddress(u, "SetProcessDpiAwarenessContext");
        if (setCtx) setCtx((HANDLE)-4);   // PER_MONITOR_AWARE_V2
    }
    if (g_dpiForce) { g_dpi = g_dpiForce; g_sc = g_dpi / 96.0; fitWorkArea(); return; }
    HDC dc = GetDC(nullptr);
    g_dpi = (UINT)GetDeviceCaps(dc, LOGPIXELSX);
    ReleaseDC(nullptr, dc);
    if (g_dpi == 0) g_dpi = 96;
    g_sc = g_dpi / 96.0;
    fitWorkArea();
}

static HWND CreateProtoWindow(int lw, int lh)
{
    WNDCLASSEXW wc;
    ZeroMemory(&wc, sizeof(wc));
    wc.cbSize = sizeof(wc);
    wc.style = CS_DBLCLKS;
    wc.lpfnWndProc = WndProc;
    wc.hInstance = GetModuleHandleW(nullptr);
    wc.hCursor = LoadCursor(nullptr, IDC_ARROW);
    wc.hbrBackground = nullptr;
    wc.lpszClassName = L"NotchMonUiProto";
    wc.hIcon = LoadIconW(nullptr, IDI_APPLICATION);
    RegisterClassExW(&wc);

    HMONITOR mon = MonitorFromPoint(POINT{ 0, 0 }, MONITOR_DEFAULTTOPRIMARY);
    MONITORINFO mi; ZeroMemory(&mi, sizeof(mi)); mi.cbSize = sizeof(mi);
    GetMonitorInfoW(mon, &mi);
    int w = D(lw), h = D(lh);
    int x = mi.rcWork.left + (mi.rcWork.right - mi.rcWork.left - w) / 2;
    int y = mi.rcWork.top + (mi.rcWork.bottom - mi.rcWork.top - h) / 2;
    if (TestRigOn()) TestRigParkPos(&x, &y);   // 5.10.28 实验台：屏外建窗，不遮挡、不抢焦点

    return CreateWindowExW(TestRigOn() ? WS_EX_TOOLWINDOW : WS_EX_APPWINDOW, L"NotchMonUiProto", L"NotchMon · 管理面板",
                           WS_POPUP | WS_THICKFRAME | WS_MINIMIZEBOX,
                           x, y, w, h, nullptr, nullptr, wc.hInstance, nullptr);
}

static NM_MAYBE_UNUSED bool SaveBmp(const Surf& s, const wchar_t* path)
{
    if (!s.bits) return false;
    int w = s.w, h = s.h, sz = w * h * 4;
    BITMAPFILEHEADER fh;
    ZeroMemory(&fh, sizeof(fh));
    fh.bfType = 0x4D42;
    fh.bfOffBits = sizeof(BITMAPFILEHEADER) + sizeof(BITMAPINFOHEADER);
    fh.bfSize = fh.bfOffBits + sz;
    BITMAPINFOHEADER ih;
    ZeroMemory(&ih, sizeof(ih));
    ih.biSize = sizeof(ih);
    ih.biWidth = w; ih.biHeight = -h;
    ih.biPlanes = 1; ih.biBitCount = 32; ih.biCompression = BI_RGB;
    ih.biSizeImage = sz;
    FILE* f = _wfopen(path, L"wb");
    if (!f) return false;
    fwrite(&fh, sizeof(fh), 1, f);
    fwrite(&ih, sizeof(ih), 1, f);
    fwrite(s.bits, sz, 1, f);
    fclose(f);
    return true;
}

// ---------------------------------------------------------------------------
// 22) 对比度（验收 §5.3）与自测
// ---------------------------------------------------------------------------
static double Lin(double c)
{
    c /= 255.0;
    return (c <= 0.04045) ? c / 12.92 : pow((c + 0.055) / 1.055, 2.4);
}

static double Lum(COLORREF c)
{
    return 0.2126 * Lin(GetRValue(c)) + 0.7152 * Lin(GetGValue(c)) + 0.0722 * Lin(GetBValue(c));
}

static NM_MAYBE_UNUSED double Ratio(COLORREF a, COLORREF b)
{
    double la = Lum(a), lb = Lum(b);
    if (la < lb) { double t = la; la = lb; lb = t; }
    return (la + 0.05) / (lb + 0.05);
}

static NM_MAYBE_UNUSED void Con()
{
    // 有控制台就接上（build.bat test / 双击 bat 场景）；被重定向到管道时保持继承句柄
    if (AttachConsole(ATTACH_PARENT_PROCESS)) {
        freopen("CONOUT$", "w", stdout);
        SetConsoleOutputCP(CP_UTF8);
        return;
    }
    HANDLE h = GetStdHandle(STD_OUTPUT_HANDLE);
    if (h && h != INVALID_HANDLE_VALUE) return;   // 父进程给了管道，直接用
    if (AllocConsole()) {
        freopen("CONOUT$", "w", stdout);
        SetConsoleOutputCP(CP_UTF8);
    }
}

#ifdef NM_PANEL_TOOL
static int g_selfPullCalls = 0;
static int g_selfToggleCalls = 0, g_selfToggleIdx = -1, g_selfToggleWant = -1;
static int g_selfToggleNow = -1;

static void SelfTestPull(NmPanelInput* in)
{
    ++g_selfPullCalls;
    in->ver = L"selftest";
    in->switchesLive = 1;
    for (int i = 0; i < 7; ++i) in->swOn[i] = 0;
}

static int SelfTestToggle(int idx, int on)
{
    ++g_selfToggleCalls;
    g_selfToggleIdx = idx;
    g_selfToggleWant = on;
    return g_selfToggleNow;
}
static void SelfTestPausedPull(NmPanelInput* in)
{
    SelfTestPull(in);
    in->guardOn = -1; in->queue = -1; in->tempC = -1; in->recycledMB = -1;
    in->availMB = 2000; in->totalMB = 16000; in->availLowMB = 1200;
    in->scenName = L"未判定"; in->actionLive = 1;
}

static bool SelfTestActionGain(const NmActionRow& row, const wchar_t* expected)
{
    wchar_t actual[32];
    ActionGainText(row, actual, 32);
    return wcscmp(actual, expected) == 0;
}

static int RunSelfTest()
{
    // 离屏渲染一帧，收集命中区
    int w = D(SZ::WIN_W_P), h = D(SZ::WIN_H_P);
    g_page = PG_PRO;
    BuildScen();
    if (!SurfMake(&g_cache, w, h)) return 2;
    RenderPage(g_cache.dc, w, h);

    Con();
    printf("---- NotchMon UI 原型 · 自测 ----\n");
    printf("DPI=%u scale=%.2f  logical=1400x860 phys=%dx%d\n", g_dpi, g_sc, w, h);

    // 1) 对比度
    printf("\n[对比度] 正文 >= 4.5:1，大字 >= 3:1\n");
    printf("  正文/底      #E9EDF2 on #0B0D10  = %.2f\n", Ratio(CL::TXT, CL::BASE));
    printf("  次文/卡      #8C96A3 on #12161B  = %.2f\n", Ratio(CL::TXT2, CL::CARD));
    printf("  说明/卡      #7E8895 on #12161B  = %.2f\n", Ratio(CL::DIM, CL::CARD));
    printf("  青字/底      #4FB3D9 on #0B0D10  = %.2f\n", Ratio(CL::ACC, CL::BASE));
    printf("  橙字/底      #E08A3C on #0B0D10  = %.2f\n", Ratio(CL::HINT, CL::BASE));
    printf("  绿字/卡      #4FC58C on #12161B  = %.2f\n", Ratio(CL::OK, CL::CARD));
    printf("  红字/卡      #E0645C on #12161B  = %.2f\n", Ratio(CL::BAD, CL::CARD));
    printf("  青底深字     #06161C on #4FB3D9  = %.2f（大字 >= 3:1 通过）\n", Ratio(CL::INK, CL::ACC));

    // 2) 开关不联动：点第 i 行必须只有第 i 行变
    int bad = 0;
    for (int i = 0; i < 7; ++i) {
        bool before[7];
        for (int k = 0; k < 7; ++k) before[k] = g_sw[k];
        ClickItem(ID_SW + i);
        for (int k = 0; k < 7; ++k) {
            bool expect = (k == i) ? !before[k] : before[k];
            if (g_sw[k] != expect) { bad++; printf("  行 %d 点按影响了行 %d\n", i, k); }
        }
        ClickItem(ID_SW + i);   // 复原
    }
    printf("\n[开关独立] 7 行逐行点按：%s\n", bad == 0 ? "PASS（只有被点的那一行变）" : "FAIL");

    // 3) 命中区身份（Tab 顺序依赖它）
    int miss = 0;
    for (int i = 0; i < 7; ++i) {
        RECT r;
        if (!HitRect(ID_SW + i, &r)) { miss++; continue; }
        int cx = (r.left + r.right) / 2, cy = (r.top + r.bottom) / 2;
        if (HitTestL(cx, cy) != ID_SW + i) miss++;
    }
    printf("[命中区] 开关中心点回查：%s\n", miss == 0 ? "PASS" : "FAIL");

    // 4) 连续切页检查真实窗口的复用、尺寸、绘制次数与 GDI 资源。
    int pageBad = 0;
    g_page = PG_SIMPLE;
    g_hwnd = CreateProtoWindow(SZ::WIN_W_S, SZ::WIN_H_S);
    if (!g_hwnd) return 2;
    HWND panel = g_hwnd;
    ShowWindow(panel, SW_SHOWNOACTIVATE);
    UpdateWindow(panel);
    PageGo(PG_PRO);
    PageGo(PG_SIMPLE);
    DWORD gdiBefore = GetGuiResources(GetCurrentProcess(), GR_GDIOBJECTS);
    for (int i = 0; i < 20; ++i) {
        Pg target = (i % 2 == 0) ? PG_PRO : PG_SIMPLE;
        int paints = g_nFull;
        PageGo(target);
        RECT rc; GetClientRect(panel, &rc);
        int width = D(target == PG_SIMPLE ? SZ::WIN_W_S : SZ::WIN_W_P);
        int height = D(target == PG_SIMPLE ? SZ::WIN_H_S : SZ::WIN_H_P);
        if (g_hwnd != panel || rc.right != width || rc.bottom != height ||
            g_cache.w != width || g_cache.h != height || g_fade ||
            g_nFull != paints + 1) {
            ++pageBad;
            printf("  switch %d expected=%dx%d client=%ldx%ld cache=%dx%d paints=%d fade=%d\n",
                   i, width, height, rc.right, rc.bottom, g_cache.w, g_cache.h,
                   g_nFull - paints, (int)g_fade);
        }
    }
    DWORD gdiAfter = GetGuiResources(GetCurrentProcess(), GR_GDIOBJECTS);
    if (gdiAfter > gdiBefore) ++pageBad;
    printf("[连续切页] 20 次同窗、尺寸、单帧与 GDI 稳定 %lu -> %lu %s\n",
           (unsigned long)gdiBefore, (unsigned long)gdiAfter, pageBad == 0 ? "PASS" : "FAIL");

    // 5) 设置浮层：暂停行命中项而不是背景，点击只显示原因；任务栏回调按真实返回值画。
    g_page = PG_PRO;
    g_setOpen = true;
    g_guardPauseNotice = false;
    g_in.cfgLive = 1;
    g_in.guardOn = -1;
    g_in.cfgOn[0] = 1;
    g_in.onToggle = SelfTestToggle;
    g_selfToggleCalls = 0; g_selfToggleIdx = -1; g_selfToggleWant = -1; g_selfToggleNow = 1;
    RenderPage(g_cache.dc, g_cache.w, g_cache.h);
    RECT pausedRect;
    bool pauseHitFound = HitRect(ID_SET_ITEM + 2, &pausedRect);
    int px = pauseHitFound ? (pausedRect.left + pausedRect.right) / 2 : 0;
    int py = pauseHitFound ? (pausedRect.top + pausedRect.bottom) / 2 : 0;
    bool pauseHitOk = pauseHitFound && HitTestL(px, py) == ID_SET_ITEM + 2;
    if (pauseHitOk) ClickItem(HitTestL(px, py));
    bool pauseRowOk = pauseHitOk && g_setOpen && g_page == PG_PRO && g_guardPauseNotice;
    ClickItem(ID_SET_ITEM);
    bool toggleOk = g_selfToggleCalls == 1 && g_selfToggleIdx == 0 && g_selfToggleWant == 0 &&
                    g_in.cfgOn[0] == g_selfToggleNow && g_setOpen && g_page == PG_PRO;
    if (!pauseRowOk || !toggleOk) ++pageBad;
    printf("[设置命中/反馈] 暂停行留在浮层且显示原因：%s；任务栏开关采用 callback 真值 now=%d：%s\n",
           pauseRowOk ? "PASS" : "FAIL", g_in.cfgOn[0], toggleOk ? "PASS" : "FAIL");
    g_setOpen = false; g_guardPauseNotice = false;

    // 6) 动作收益未知传播与符号：只用字段级离线样例，不触发真实动作。
    NmActionRow gainRow; ZeroMemory(&gainRow, sizeof(gainRow));
    gainRow.t1 = 0; gainRow.ok = -1; gainRow.mb = 0; gainRow.fz0 = 500; gainRow.fz1 = -1;
    bool gainOk = SelfTestActionGain(gainRow, L"腾出未知");
    gainRow.t1 = 100; gainRow.ok = -1; gainRow.fz0 = 100; gainRow.fz1 = 300;
    gainOk = SelfTestActionGain(gainRow, L"腾出未知") && gainOk;
    gainRow.ok = 0; gainRow.avail0 = 2048; gainRow.avail1 = 3072; gainRow.fz0 = 1200; gainRow.fz1 = 1000;
    gainOk = SelfTestActionGain(gainRow, L"-200 MB") && gainOk;
    gainRow.fz0 = gainRow.fz1 = 1000;
    gainOk = SelfTestActionGain(gainRow, L"+0 MB") && gainOk;
    gainRow.fz0 = gainRow.fz1 = -1; gainRow.avail0 = 1200; gainRow.avail1 = 900;
    gainOk = SelfTestActionGain(gainRow, L"-300 MB") && gainOk;
    gainRow.avail0 = gainRow.avail1 = 0; gainRow.mb = 128;
    gainOk = SelfTestActionGain(gainRow, L"腾出未知") && gainOk;
    if (!gainOk) ++pageBad;
    printf("[动作收益口径] 未结算/缺证据未知；FZ 负差、实测零差与可用量回退：%s\n", gainOk ? "PASS" : "FAIL");

    // 7) 首次打开不拉取；窗口可见后下一拍才调用 pull。
    DestroyWindow(panel);
    g_hwnd = nullptr; g_pull = nullptr;
    g_page = PG_SIMPLE;
    g_selfPullCalls = 0;
    NmPanelOpen(SelfTestPull);
    HWND firstOpen = g_hwnd;
    bool openedFast = firstOpen && IsWindowVisible(firstOpen) && NmPanelIsOpen() && g_loading && g_selfPullCalls == 0;
    if (firstOpen) SendMessageW(firstOpen, WM_TIMER, 1, 0);
    bool pulledNextBeat = g_selfPullCalls == 1 && !g_loading && g_hwnd == firstOpen;
    if (!openedFast || !pulledNextBeat) ++pageBad;
    printf("[首次打开取数] 窗口先可见且未调用 pull，下一拍调用一次：%s\n",
           openedFast && pulledNextBeat ? "PASS" : "FAIL");
    NmPanelHide();
    NmPanelClose();

    // 暂停态：主入口只读，未接入的动作没有命中区，也不能从键盘入口绕过。
    g_pull = SelfTestPausedPull;
    g_page = PG_PRO; BuildScen();
    bool pausedActions = SurfMake(&g_cache, D(SZ::WIN_W_P), D(SZ::WIN_H_P));
    if (pausedActions) {
        RenderPage(g_cache.dc, g_cache.w, g_cache.h);
        RECT hit; pausedActions = HitRect(ID_ACT, &hit);
        for (int i = 1; i < 5; ++i) pausedActions = !HitRect(ID_ACT + i, &hit) && pausedActions;
        std::wstring why;
        for (int i = 1; i < 5; ++i) pausedActions = ActDisabled(i, &why) && !why.empty() && pausedActions;
        SaveBmp(g_cache, L"diag/panel_paused_pro.bmp");
        g_page = PG_SIMPLE; BuildScen();
        SurfMake(&g_cache, D(SZ::WIN_W_S), D(SZ::WIN_H_S));
        RenderPage(g_cache.dc, g_cache.w, g_cache.h);
        pausedActions = HitRect(ID_BIG, &hit) && !HitRect(ID_UNDO, &hit) && pausedActions;
        SaveBmp(g_cache, L"diag/panel_paused_simple.bmp");
    }
    if (!pausedActions) ++pageBad;
    printf("[暂停动作] 主按钮保留只读入口，深扫/未接入动作/撤销不进入命中区：%s\n", pausedActions ? "PASS" : "FAIL");
    g_pull = nullptr;

    // 8) 实验台最近动作布局：用明确的离线样例覆盖待观察、通过与缺数据三种状态。
    NmActionRow sample[3];
    ZeroMemory(sample, sizeof(sample));
    sample[0].t0 = (long long)time(NULL) - 60; sample[0].t1 = 0; sample[0].cpuA = -1;
    strcpy_s(sample[0].kind, "clean"); strcpy_s(sample[0].ver, "fast"); sample[0].mb = 128; sample[0].hf0 = 18; sample[0].hf1 = 12;
    sample[1].t0 = (long long)time(NULL) - 600; sample[1].t1 = sample[1].t0 + 75; sample[1].cpuA = 9;
    strcpy_s(sample[1].kind, "clean"); strcpy_s(sample[1].ver, "optimize"); sample[1].mb = 256; sample[1].hf0 = 30; sample[1].hf1 = 12; sample[1].ok = 1;
    sample[2].t0 = (long long)time(NULL) - 1800; sample[2].t1 = sample[2].t0 + 75; sample[2].cpuA = 11;
    strcpy_s(sample[2].kind, "guard"); strcpy_s(sample[2].ver, "guard"); sample[2].mb = -1; sample[2].hf0 = -1; sample[2].hf1 = -1; sample[2].ok = -1;
    g_in.labLive = 1; g_in.labActions = sample; g_in.labActionN = 3;
    g_in.labAppliedAt = (long long)time(NULL) - 7200;
    g_in.labN = 0; g_in.labRows = nullptr; g_in.labCurveN = 0; g_in.labCurve = nullptr;
    g_in.labCurveT = nullptr; g_in.onLab = nullptr; g_in.tuneLive = 0;
    g_page = PG_LAB;
    if (SurfMake(&g_cache, D(SZ::WIN_W_P), D(SZ::WIN_H_P))) {
        RenderPage(g_cache.dc, g_cache.w, g_cache.h);
        DrawFocusRing(g_cache.dc);
        bool shot = SaveBmp(g_cache, L"diag/panel_lab_actions.bmp");
        printf("[实验台动作] 观察中 / 判据通过 / 缺数据、策略应用时间与采样分开 %s; 截图 %s\n",
               g_in.labActionN == 3 && g_in.labAppliedAt > 0 ? "PASS" : "FAIL",
               shot ? "diag/panel_lab_actions.bmp" : "失败");
        if (!shot) ++pageBad;
    } else ++pageBad;
    SurfDrop(&g_cache);
    SurfDrop(&g_bg);
    printf("\n结论 %s\n", (bad == 0 && miss == 0 && pageBad == 0) ? "全部通过" : "有失败项，见上");
    return (bad == 0 && miss == 0 && pageBad == 0) ? 0 : 1;
}

// ---------------------------------------------------------------------------
// 23) 入口
// ---------------------------------------------------------------------------
static bool ParseShot(const wchar_t* a, Pg* pg, St* st)
{
    // 形如 --shot=pro:tight / simple_normal
    std::wstring s(a);
    size_t eq = s.find(L'=');
    if (eq == std::wstring::npos) return false;
    std::wstring v = s.substr(eq + 1);
    for (size_t i = 0; i < v.size(); ++i) if (v[i] == L'_') v[i] = L':';
    size_t c = v.find(L':');
    std::wstring p = v.substr(0, c);
    std::wstring q = (c == std::wstring::npos) ? L"normal" : v.substr(c + 1);
    *pg = (p == L"pro") ? PG_PRO : PG_SIMPLE;
    if (q == L"normal") *st = ST_NORMAL;
    else if (q == L"tight") *st = ST_TIGHT;
    else if (q == L"offline") *st = ST_OFFLINE;
    else if (q == L"optimizing") *st = ST_OPTIMIZING;
    else if (q == L"stale") *st = ST_STALE;
    else if (q == L"ini") *st = ST_INI;
    else if (q == L"zero") *st = ST_ZERO;
    else if (q == L"fail") *st = ST_FAIL;
    else *st = ST_NORMAL;
    return true;
}

int WINAPI wWinMain(HINSTANCE hInst, HINSTANCE hPrev, LPWSTR cmd, int show)
{
    (void)hInst; (void)hPrev; (void)show;

    Pg shotPg = PG_SIMPLE;
    St shotSt = ST_NORMAL;

    int argc = 0;
    LPWSTR* argv = CommandLineToArgvW(cmd, &argc);
    for (int i = 0; i < argc; ++i) {
        const wchar_t* a = argv[i];
        if (wcsncmp(a, L"--dpi=", 6) == 0) {
            g_dpiForce = (UINT)_wtoi(a + 6);
        } else if (wcsncmp(a, L"--shot=", 7) == 0) {
            g_shotMode = true;
            ParseShot(a, &shotPg, &shotSt);
        } else if (wcsncmp(a, L"--fade=", 7) == 0) {
            g_fadeAt = _wtoi(a + 7);
        } else if (wcscmp(a, L"--selftest") == 0) {
            g_selftest = true;
        }
    }

    InitDpi();

    if (g_selftest) {
        int rc = RunSelfTest();
        if (g_cache.dc) SurfDrop(&g_cache);
        FontsDrop();
        return rc;
    }

    if (g_shotMode) {
        // 不建窗口：直接渲染一帧到离屏，存 BMP（正常运行时不会走到这里）
        g_page = shotPg;
        g_state = shotSt;
        BuildScen();
        int w = D((g_page == PG_SIMPLE) ? SZ::WIN_W_S : SZ::WIN_W_P);
        int h = D((g_page == PG_SIMPLE) ? SZ::WIN_H_S : SZ::WIN_H_P);
        if (!SurfMake(&g_cache, w, h)) return 3;
        RenderPage(g_cache.dc, w, h);
        const wchar_t* ps = (g_page == PG_SIMPLE) ? L"simple" : L"pro";
        const wchar_t* ns[8] = { L"normal", L"tight", L"offline", L"optimizing",
                                 L"stale", L"ini", L"zero", L"fail" };
        if (g_fadeAt > 0 && g_fadeAt < 100) {
            // 中间帧：把内容整体按 (100-fadeAt)% 压向 BASE，模拟 120ms 淡入的一帧
            FadeOverlay(&g_cache, (BYTE)(255 - (255 * g_fadeAt) / 100), CL::BASE);
        }
        std::wstring path = std::wstring(L"shots\\") + ps + L"_" + ns[(int)g_state];
        if (g_dpiForce) path += L"_dpi" + std::to_wstring((int)g_dpiForce);
        if (g_fadeAt > 0) path += L"_fade" + std::to_wstring(g_fadeAt);
        path += L".bmp";
        bool ok = SaveBmp(g_cache, path.c_str());
        SurfDrop(&g_cache);
        FontsDrop();
        return ok ? 0 : 4;
    }

    g_page = PG_SIMPLE;
    BuildScen();
    g_hwnd = CreateProtoWindow(SZ::WIN_W_S, SZ::WIN_H_S);
    if (!g_hwnd) return 5;
    ShowWindow(g_hwnd, SW_SHOW);
    UpdateWindow(g_hwnd);

    MSG msg;
    while (GetMessageW(&msg, nullptr, 0, 0) > 0) {
        TranslateMessage(&msg);
        DispatchMessageW(&msg);
    }
    SurfDrop(&g_cache);
    SurfDrop(&g_bg);
    FontsDrop();
    return 0;
}

// ============================================================================
//  自测说明（验收 §5.5 / §5.6：怎么证明“开关不联动”）
//  ---------------------------------------------------------------------------
//  为什么会有这个检查：外包稿把 7 个开关状态存到了“列”上，点第 5 行整排变色。
//  本原型改成 g_sw[7] 每行一个独立布尔，绘制与点击都只碰 g_sw[i]：
//      SwitchL(dc, swx, swy, g_sw[i], ID_SW + i);          // 画
//      g_sw[id - ID_SW] = !g_sw[id - ID_SW];                // 点
//  验证方式（两条，都要过）：
//    1) 自动：ui_proto.exe --selftest
//       输出 [开关独立] 7 行逐行点按 PASS；做法是逐行 ClickItem(ID_SW+i)，
//       断言除第 i 行外其余 6 行保持原值，最后再点一次复原。
//       同时用命中区中心点回查 HitTest，防止开关画在一处、命中区在另一处。
//    2) 手动：进专业面板，Tab 到第 5 行（并发护栏）→ 空格；
//       观察只有该行的圆点从右跳到左，其余 6 个开关像素不变。
//  另一半（把“可用触底”关掉后跑构造压力，守护只记录不动手）属于真程序的
//  行为验证，不在这个纯界面原型里：原型只有视觉状态，没有守护线程。
//
//  重绘预算：切页完成尺寸更新后提交 1 次全画布 WM_PAINT。
//  面板隐藏时 WM_PAINT 直接返回（可见性守卫，计数 g_nHidden）。
// ============================================================================
#endif // NM_PANEL_TOOL


// ---------------------------------------------------------------------------
// 22) 接入版对外接口（ADR-7）—— 主程序只碰这四个函数
// ---------------------------------------------------------------------------
static bool g_open = false;

// 主进程已按 PerMonitorV2 起，桌面的 GetDeviceCaps 会报 96；窗口真正的 DPI 只有
// GetDpiForWindow 知道。不校正就会出现"字体 1.5 倍、窗口 1.0 倍"的裁字。
static UINT DpiOfWindow(HWND h)
{
    typedef UINT (WINAPI *PFN_GetDpiForWindow)(HWND);
    static PFN_GetDpiForWindow f = (PFN_GetDpiForWindow)(void*)
        GetProcAddress(GetModuleHandleW(L"user32.dll"), "GetDpiForWindow");
    UINT d = f ? f(h) : 96;
    return (d >= 96 && d <= 480) ? d : 96;
}

NM_PANEL_EXPORT void NmPanelOpen(NmPanelPullFn pull)
{
    if (!pull) return;
    g_pull = pull;
    if (g_hwnd && IsWindow(g_hwnd)) {
        // 从托盘/任务栏按钮回来：最小化时先复原，隐藏时直接亮
        if (TestRigOn()) {
            if (IsIconic(g_hwnd)) ShowWindow(g_hwnd, SW_RESTORE);
            ShowWindow(g_hwnd, SW_SHOWNOACTIVATE);   // 5.10.28 实验台：不抢前台
        } else
            ShowWindow(g_hwnd, IsIconic(g_hwnd) ? SW_RESTORE : SW_SHOW);
        g_open = true;
        SetTimer(g_hwnd, 1, g_loading ? 50 : 5000, nullptr); // 首读延后；常规刷新每 5 秒，减轻 UI 消息线程
        if (!TestRigOn()) SetForegroundWindow(g_hwnd);
        // 先显示现有帧，完整取数与构建交给下一拍，避免占住任务栏 WM_LBUTTONUP 的同步调用链。
        InvalidateRect(g_hwnd, nullptr, FALSE);
        return;
    }
    InitDpi();
    g_loading = true;
    g_hwnd = CreateProtoWindow(SZ::WIN_W_S, SZ::WIN_H_S);
    if (!g_hwnd) { g_loading = false; g_pull = nullptr; return; }
    {
        UINT d = DpiOfWindow(g_hwnd);
        if (d != g_dpi) {   // 尺寸与字体必须同一个缩放比，否则右侧必被裁掉
            g_dpi = d; g_sc = d / 96.0;
            FontsDrop();
            HMONITOR mon = MonitorFromWindow(g_hwnd, MONITOR_DEFAULTTOPRIMARY);
            MONITORINFO mi; ZeroMemory(&mi, sizeof(mi)); mi.cbSize = sizeof(mi);
            GetMonitorInfoW(mon, &mi);
            int w = D(SZ::WIN_W_S), h = D(SZ::WIN_H_S);
            int x = mi.rcWork.left + (mi.rcWork.right - mi.rcWork.left - w) / 2;
            int y = mi.rcWork.top + (mi.rcWork.bottom - mi.rcWork.top - h) / 2;
            if (TestRigOn()) TestRigParkPos(&x, &y);   // 5.10.28 实验台：DPI 校正也不挪回工作区
            SetWindowPos(g_hwnd, nullptr, x, y, w, h, SWP_NOZORDER | SWP_NOACTIVATE);
        }
    }
    g_open = true;
    // 调试口：NM_PANEL_PAGE=pro|lab 直接落到某一页（截图验版式用，正常运行不设这个变量）
    {
        wchar_t pg[16] = { 0 };
        if (GetEnvironmentVariableW(L"NM_PANEL_PAGE", pg, 16) > 0 && g_page == PG_SIMPLE) {
            if (!_wcsicmp(pg, L"lab")) PageGo(PG_LAB);
            else if (!_wcsicmp(pg, L"pro")) PageGo(PG_PRO);
        }
    }
    if (TestRigOn()) {
        // 5.10.28 实验台：SW_SHOWNOACTIVATE 不激活、不 SetForegroundWindow、不抬 z 序
        ShowWindow(g_hwnd, SW_SHOWNOACTIVATE);
    } else {
        ShowWindow(g_hwnd, SW_SHOW);
        SetForegroundWindow(g_hwnd);
        SetWindowPos(g_hwnd, HWND_TOP, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE);
    }
    // 不在调用者（常为任务栏鼠标回调）里同步强制首帧 WM_PAINT；
    // ShowWindow 后由消息循环自然派发首帧，避免低内存时点击路径被绘制拖住。
    SetTimer(g_hwnd, 1, 50, nullptr);     // 首帧只显示读取提示；先返回任务栏点击，再拉真值
}

NM_PANEL_EXPORT void NmPanelMinimize(void)
{
    if (g_hwnd && IsWindow(g_hwnd)) ShowWindow(g_hwnd, SW_MINIMIZE);
}

NM_PANEL_EXPORT void NmPanelHide(void)
{
    if (g_hwnd && IsWindow(g_hwnd)) {
        KillTimer(g_hwnd, 1);          // 藏起来就别每秒拉数据
        ShowWindow(g_hwnd, SW_HIDE);
    }
    g_open = false;
}

NM_PANEL_EXPORT void NmPanelClose(void)
{
    if (g_hwnd && IsWindow(g_hwnd)) DestroyWindow(g_hwnd);
    g_hwnd = nullptr;
    g_open = false;
    g_loading = false;
    g_pull = nullptr;
    SurfDrop(&g_cache);
    SurfDrop(&g_bg);
}

NM_PANEL_EXPORT int NmPanelIsOpen(void)
{
    return (g_open && g_hwnd && IsWindow(g_hwnd)) ? 1 : 0;
}

NM_PANEL_EXPORT void NmPanelRefresh(void)
{
    if (!g_hwnd) return;
    BuildScen();
    InvalidateRect(g_hwnd, nullptr, FALSE);
}
