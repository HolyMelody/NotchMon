// NotchMon —— 顶部刘海监控条（界面进程，普通权限，不弹 UAC）
// 单行三项：CPU% / 内存 百分比 + 剩余 GB / 温度 °C
// 频率那项已删除：本机 PROCTHROTTLEMAX=60%、PROCFREQMAX=1800MHz，MSR 0x198 恒 1700MHz，静态数字没有信息量。
// 温度来自 NotchMonSens.exe（计划任务 HighestAvailable）写入的共享内存。
// 鼠标穿透，只有右端那颗长药丸可点（双击 = 跑优化，悬停 = 淡入“优化”两字）。
// 逃生口 = 托盘三项 + 全局热键 Win+Alt+K（显示/隐藏）、Win+Alt+O（优化）。
//
// v4 相对 v3 的改动：
//   1) 全尺寸按 DPI 缩放（基线 144dpi），并处理 WM_DPICHANGED —— 改系统缩放后条会按比例重排
//   2) 内存改成 “74%” 大字 + “/4.2G free” 小字，先给结论再给余量
//   3) CPU 显示 3 秒 EMA，不再每秒乱跳；胶囊也跟 EMA 走
//   4) 前台全屏（游戏/全屏视频/演示）时自动隐藏，退出全屏自动回来
//   5) TEMP 增加心跳判据：reader 超过 15 秒没写 stamp 才显示 off，能区分“还没采到”和“进程死了”
//
// 编译：g++ -O2 -s -mwindows -municode -o NotchMon.exe NotchMon.cpp -lgdi32 -luser32 -lshell32
#include <windows.h>
#include <shellapi.h>
#include <stdint.h>
#include <stdio.h>
#include <stdarg.h>
#include <stdlib.h>
#include <math.h>

// ---------------- 共享内存布局（与 NotchMonSens.cpp 必须逐字节一致） ----------------
#define SENS_MAP_NAME L"Local\\MiniMonSens_v1"
#define SENS_MAGIC    0x4D4D5331u   // 'MMS1'

struct SensData
{
    double   tempC;
    double   freqMHz;
    uint32_t valid;
    uint32_t stamp;
    uint32_t magic;
};

// ---------------- 常量（全部是 144dpi 下的物理像素，实际值走 PX() 缩放） ----------------
#define CLS_NOTE L"MiniMonCpp"        // 不许改
#define CLS_MSG  L"MiniMonCppMsg"     // 托盘/热键用的隐藏消息窗
#define WM_TRAY  (WM_APP + 1)
#define ID_TRAY  1
#define ID_HOTKEY 1
#define ID_HOTKEY_OPT 2        // 直接跑优化，不用找托盘
#define ID_M_SHOW 1001
#define ID_M_OPT  1002
#define ID_M_QUIT 1003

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
static const COLORREF COL_DEAD    = RGB(96, 102, 116);    // reader 心跳断了用的更暗色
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
static double g_temp = 0, g_freq = 0;
static bool   g_tValid = false, g_fValid = false;
static ULONG64 g_pIdle = 0, g_pKern = 0, g_pUser = 0;
static bool   g_hasPrev = false;
static HANDLE g_map = NULL;
static SensData* g_sens = NULL;

// reader 心跳（stamp 每秒 +1；超过 15 秒没变 = 进程不在或共享内存失效）
static uint32_t g_stampSeen = 0;
static DWORD    g_stampChangeAt = 0;
static bool     g_sensStale = false;

// 排版
static int   g_pt10 = 120;            // 字号（0.1pt），实测自适应
static int   g_slotX[3] = { 0 }, g_slotW[3] = { 0 }, g_sepX[2] = { 0 };
static int   g_boxX[3] = { 0 }, g_boxW[3] = { 0 };          // 每项整体（含胶囊）
static int   g_lblW[3] = { 0 }, g_valW[3] = { 0 }, g_subW = 0;
static bool  g_gauge[3] = { true, true, false };            // 只有 CPU/MEM 套胶囊
static const wchar_t* g_lbl[3] = { L"CPU", L"MEM", L"TEMP" };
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
static bool   g_forceHover = false;         // 调试口 NOTCHMON_FORCE_HOVER=1：假装鼠标停在药丸上
static DWORD  g_runStart = 0;               // 扫光起点
static double g_runPhase = 0;               // 0..1，扫光相位，1.2 秒一轮
static DWORD  g_doneStart = 0;              // 结束对勾的起点（0 = 不显示）
static HANDLE g_proc = NULL;                // 优化脚本进程句柄，只用来挡重复双击 + 记退出码

// 按 DPI 缩放（基线 144）
static inline int PX(int base) { return MulDiv(base, g_dpi, BASE_DPI); }

// ---------------- 诊断日志（追加写，启动时先清空） ----------------
static void UiLogReset(void)
{
    HANDLE f = CreateFileW(L"D:\\Wu\\NotchMon\\diag\\ui.log", GENERIC_WRITE,
                           FILE_SHARE_READ | FILE_SHARE_WRITE, NULL, CREATE_ALWAYS, 0, NULL);
    if (f != INVALID_HANDLE_VALUE) CloseHandle(f);
}

static void UiLog(const char* fmt, ...)
{
    HANDLE f = CreateFileW(L"D:\\Wu\\NotchMon\\diag\\ui.log", GENERIC_WRITE,
                           FILE_SHARE_READ | FILE_SHARE_WRITE, NULL, OPEN_ALWAYS, 0, NULL);
    if (f == INVALID_HANDLE_VALUE) return;
    SetFilePointer(f, 0, NULL, FILE_END);
    char buf[512];
    va_list ap; va_start(ap, fmt);
    int n = vsnprintf(buf, sizeof(buf), fmt, ap);
    va_end(ap);
    if (n > 0) { DWORD w = 0; WriteFile(f, buf, (DWORD)n, &w, NULL); }
    CloseHandle(f);
}

// ---------------- 采样 ----------------
static void SampleCpu(void)
{
    ULONG64 i = 0, k = 0, u = 0;
    GetSystemTimes((FILETIME*)&i, (FILETIME*)&k, (FILETIME*)&u);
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

static void CreateValueFont(int pt10)
{
    if (g_fVal) { DeleteObject(g_fVal); g_fVal = NULL; }
    int h = -MulDiv(pt10, g_dpi, 720);        // pt10/10 pt → 像素
    if (h > -8) h = -8;
    g_fVal = CreateFontW(h, 0, 0, 0, FW_BOLD, 0, 0, 0, DEFAULT_CHARSET,
                         OUT_TT_PRECIS, CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY, 0, L"Consolas");
}

static void CreateSubFont(void)
{
    if (g_fSub) { DeleteObject(g_fSub); g_fSub = NULL; }
    int h = -MulDiv(90, g_dpi, 720);          // 9pt，比主数字矮一档
    if (h > -6) h = -6;
    g_fSub = CreateFontW(h, 0, 0, 0, FW_NORMAL, 0, 0, 0, DEFAULT_CHARSET,
                         OUT_TT_PRECIS, CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY, 0, L"Consolas");
}

static void CreateLabelFont(int pt10)
{
    if (g_fLbl) { DeleteObject(g_fLbl); g_fLbl = NULL; }
    int h = -MulDiv(pt10, g_dpi, 720);
    g_fLbl = CreateFontW(h, 0, 0, 0, FW_SEMIBOLD, 0, 0, 0, DEFAULT_CHARSET,
                         OUT_TT_PRECIS, CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY, 0, L"Segoe UI");
}

// 药丸键上的“优化”两字：中文必须用中文字体，Segoe UI 靠字体链接也能显示但位置会跳
static void CreateButtonFont(void)
{
    if (g_fBtn) { DeleteObject(g_fBtn); g_fBtn = NULL; }
    int h = -MulDiv(95, g_dpi, 720);           // 9.5pt
    g_fBtn = CreateFontW(h, 0, 0, 0, FW_MEDIUM, 0, 0, 0, DEFAULT_CHARSET,
                         OUT_TT_PRECIS, CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY, 0, L"Microsoft YaHei UI");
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
// 双击 = 直接跑优化（不再弹菜单）；触发后描边亮 700ms 作为反馈。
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
            COLORREF c = g_tValid ? COL_TEMP : (g_sensStale ? COL_DEAD : COL_MUTED);
            DrawRight(g_dcFrame, g_fVal, right, g_sTemp, c);
        }
    }

    // 3) 右端长药丸
    DrawPillButton(g_dcFrame);

    Premultiply();
}

static void PushLayer(void)
{
    POINT pt = { g_posX, 0 };
    SIZE  sz = { g_w, g_h };
    POINT src = { 0, 0 };
    BLENDFUNCTION bf = { AC_SRC_OVER, 0, 255, AC_SRC_ALPHA };
    UpdateLayeredWindow(g_note, g_dcScreen, &pt, &sz, g_dcFrame, &src, 0, &bf, ULW_ALPHA);
}

static void Refresh(void)
{
    SampleCpu();
    SampleMem();
    ReadSens();

    swprintf_s(g_sCpu, 16, L"%.0f%%", g_cpuEma);
    double freeG = g_memTotal - g_memUsed;
    if (freeG < 0) freeG = 0;
    double pct = (g_memTotal > 0) ? (g_memUsed / g_memTotal * 100.0) : 0.0;
    swprintf_s(g_sMemPct, 8, L"%.0f%%", pct);
    swprintf_s(g_sMemSub, 24, L"/%.1fG free", freeG);
    if (g_tValid) swprintf_s(g_sTemp, 16, L"%.0f\u00B0C", g_temp);
    else          wcscpy_s(g_sTemp, 16, g_sensStale ? L"off" : L"--");

    double t0 = g_cpuEma / 100.0;
    double t1 = (g_memTotal > 0) ? (g_memUsed / g_memTotal) : 0.0;
    if (t0 < 0) t0 = 0; if (t0 > 1) t0 = 1;
    if (t1 < 0) t1 = 0; if (t1 > 1) t1 = 1;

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

    DrawFrame();
    PushLayer();
}

static void AnimStep(void)
{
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

// ---------------- 全屏检测（前台全屏就自动藏起来） ----------------
static bool IsFullscreenForeground(void)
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

static void ToggleVisible(void)
{
    if (g_visible && !g_autoHidden)
    {
        ShowWindow(g_note, SW_HIDE);
        KillTimer(g_note, 1);
        g_visible = false;
    }
    else
    {
        g_visible = true;
        g_autoHidden = false;
        ShowWindow(g_note, SW_SHOWNOACTIVATE);
        SetWindowPos(g_note, HWND_TOPMOST, g_posX, 0, g_w, g_h,
                     SWP_NOACTIVATE | SWP_SHOWWINDOW);
        SetTimer(g_note, 1, 1000, NULL);
        Refresh();
    }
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

static void TrayAdd(void)
{
    ZeroMemory(&g_nid, sizeof(g_nid));
    g_nid.cbSize = sizeof(g_nid);
    g_nid.hWnd = g_msg;
    g_nid.uID = ID_TRAY;
    g_nid.uFlags = NIF_MESSAGE | NIF_ICON | NIF_TIP;
    g_nid.uCallbackMessage = WM_TRAY;
    g_nid.hIcon = g_icon;
    wcscpy_s(g_nid.szTip, L"MiniMon 顶部监控条");
    BOOL ok = Shell_NotifyIconW(NIM_ADD, &g_nid);
    UiLog("tray add=%d\n", (int)ok);
}

// 托盘图标注册是成功的（tray add=1、GetRect 也拿得到矩形），但任务栏那块被别的
// 监控小挂件（CPU/RAM 胶囊）盖住，肉眼经常认不出来。所以启动时弹一次气泡，把三个入口写清楚。
// 嫌烦的话删掉 WinMain 里那一行 TrayHintOnce() 即可。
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

    g_nid.uFlags |= NIF_INFO;
    g_nid.dwInfoFlags = NIIF_INFO | NIIF_NOSOUND;
    wcscpy_s(g_nid.szInfoTitle, L"NotchMon 已启动");
    wcscpy_s(g_nid.szInfo, L"条子右端那颗长药丸：双击就跑优化（鼠标移上去会浮出“优化”两字）。找不到就按 Win+Alt+O。");
    BOOL ok = Shell_NotifyIconW(NIM_MODIFY, &g_nid);
    UiLog("tray hint=%d\n", (int)ok);
    g_nid.uFlags = NIF_MESSAGE | NIF_ICON | NIF_TIP;
}

// 任务二接入：拉起 Optimize.ps1 -Safe
// 改成 CreateProcess + 拿到进程句柄：药丸里的扫光以“脚本真的还在跑”为界，跑完立刻收束。
// CREATE_NO_WINDOW：不弹黑框（否则黑框会盖在脚本最后弹出的汇总框上面）
static void DoOptimize(void)
{
    static const wchar_t* kScript = L"D:\\Wu\\NotchMon\\Optimize.ps1";

    if (GetFileAttributesW(kScript) == INVALID_FILE_ATTRIBUTES)
    {
        UiLog("optimize missing script\n");
        MessageBoxW(g_msg, L"找不到 D:\\Wu\\NotchMon\\Optimize.ps1，\n优化脚本还没放到这个目录。",
                    L"MiniMon", MB_OK | MB_ICONWARNING | MB_TOPMOST);
        return;
    }

    // 先把动画点亮再拉起脚本：脚本可能几十秒才出汇总框，双击后必须先有反馈
    g_runStart = GetTickCount();
    if (!g_runStart) g_runStart = 1;
    g_runState = 1;
    g_runPhase = 0;
    g_doneStart = 0;
    StartVisual();

    if (g_proc)                                  // 上一轮还在跑：动画照给，脚本不叠第二次
    {
        UiLog("optimize already running\n");
        return;
    }

    DWORD now2 = GetTickCount();
    if (g_lastOpt && now2 - g_lastOpt < 60000)   // 一分钟内重复双击：只重放动画，不再跑脚本
    {
        UiLog("optimize cool 60s\n");
        return;
    }
    g_lastOpt = now2 ? now2 : 1;

    // 1) 优先走最高权限计划任务：任务以 Highest 运行，脚本里「重启 AudioSrv」直接生效，全程不弹 UAC。
    //    任务没装时 schtasks 返回非 0，落到下面的直跑路径。
    {
        wchar_t tcmd[160];
        wsprintfW(tcmd, L"schtasks.exe /run /tn NotchMonOptimize");
        STARTUPINFOW si; ZeroMemory(&si, sizeof(si));
        si.cb = sizeof(si);
        si.dwFlags = STARTF_USESHOWWINDOW;
        si.wShowWindow = SW_HIDE;
        PROCESS_INFORMATION pi; ZeroMemory(&pi, sizeof(pi));
        if (CreateProcessW(NULL, tcmd, NULL, NULL, FALSE, CREATE_NO_WINDOW,
                           NULL, L"D:\\Wu\\NotchMon", &si, &pi))
        {
            CloseHandle(pi.hThread);
            WaitForSingleObject(pi.hProcess, 5000);
            DWORD rc = 1;
            GetExitCodeProcess(pi.hProcess, &rc);
            CloseHandle(pi.hProcess);
            if (rc == 0)
            {
                UiLog("optimize via task\n");
                return;
            }
            UiLog("optimize task missing rc=%lu, fallback\n", (unsigned long)rc);
        }
        else UiLog("optimize schtasks spawn failed\n");
    }

    // 2) 没装任务：直跑脚本，但一定带 -NoElevate —— 需要管理员的那一步只记日志、不弹 UAC
    wchar_t cmd[600];
    wsprintfW(cmd, L"powershell.exe -NoProfile -ExecutionPolicy Bypass -File \"%s\" -Safe -Idle -NoElevate", kScript);

    STARTUPINFOW si; ZeroMemory(&si, sizeof(si));
    si.cb = sizeof(si);
    si.dwFlags = STARTF_USESHOWWINDOW;
    si.wShowWindow = SW_HIDE;
    PROCESS_INFORMATION pi; ZeroMemory(&pi, sizeof(pi));

    BOOL ok = CreateProcessW(NULL, cmd, NULL, NULL, FALSE, CREATE_NO_WINDOW,
                             NULL, L"D:\\Wu\\NotchMon", &si, &pi);
    if (!ok)
    {
        DWORD err = GetLastError();
        wchar_t msg[220];
        wsprintfW(msg, L"启动优化脚本失败（CreateProcess 错误 %lu）。", err);
        MessageBoxW(g_msg, msg, L"MiniMon", MB_OK | MB_ICONERROR | MB_TOPMOST);
        UiLog("optimize exec failed err=%lu\n", err);
        return;
    }

    CloseHandle(pi.hThread);
    g_proc = pi.hProcess;
    UiLog("optimize start pid=%lu\n", pi.dwProcessId);
}

static void ShowTrayMenu(void)
{
    HMENU mu = CreatePopupMenu();
    AppendMenuW(mu, MF_STRING, ID_M_SHOW, (g_visible && !g_autoHidden) ? L"隐藏" : L"显示");
    AppendMenuW(mu, MF_STRING, ID_M_OPT,  L"优化");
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

// ---------------- 窗口过程 ----------------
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
    case WM_TIMER:
        if (w == 1)
        {
            // 优化脚本进程收尾：只记退出码、放掉句柄，动画自己走完（2.4 秒固定）
            if (g_proc && WaitForSingleObject(g_proc, 0) == WAIT_OBJECT_0)
            {
                DWORD rc = 0;
                GetExitCodeProcess(g_proc, &rc);
                CloseHandle(g_proc);
                g_proc = NULL;
                UiLog("optimize done rc=%lu\n", (unsigned long)rc);
            }

            // 前台全屏就藏起来，退出全屏再回来（只在可见时判断）
            bool fs = IsFullscreenForeground();
            if (fs && g_visible && !g_autoHidden)
            {
                ShowWindow(h, SW_HIDE);
                g_autoHidden = true;
                UiLog("auto hide: fullscreen\n");
            }
            else if (!fs && g_autoHidden)
            {
                g_autoHidden = false;
                ShowWindow(h, SW_SHOWNOACTIVATE);
                SetWindowPos(h, HWND_TOPMOST, g_posX, 0, g_w, g_h,
                             SWP_NOACTIVATE | SWP_SHOWWINDOW);
                UiLog("auto show: fullscreen exit\n");
            }

            if (!g_autoHidden)
            {
                Refresh();
                static int n = 0;
                if (++n % 10 == 0)               // 每 10 秒重申置顶，防止被别的置顶窗口压住
                    SetWindowPos(h, HWND_TOPMOST, 0, 0, 0, 0,
                                 SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE);
            }
        }
        else if (w == 2) AnimStep();
        else if (w == 3) AnimHover();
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
    switch (m)
    {
    case WM_TRAY:
        UiLog("tray cb=%d\n", (int)LOWORD(l));
        // 左键也弹菜单：不确定点哪儿的时候，随便点一下就有三项可选
        if (LOWORD(l) == WM_RBUTTONUP || LOWORD(l) == WM_LBUTTONUP || LOWORD(l) == WM_CONTEXTMENU)
            ShowTrayMenu();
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
    case WM_DESTROY:
        PostQuitMessage(0);
        return 0;
    }
    return DefWindowProcW(h, m, w, l);
}

// ---------------- 入口 ----------------
int WINAPI wWinMain(HINSTANCE inst, HINSTANCE, LPWSTR, int)
{
    // PER_MONITOR_AWARE_V2，失败才回退；否则坐标被系统按 150% 再放大一次
    {
        typedef BOOL (WINAPI *fn_spdac)(HANDLE);
        HMODULE u = GetModuleHandleW(L"user32.dll");
        fn_spdac f2 = u ? (fn_spdac)GetProcAddress(u, "SetProcessDpiAwarenessContext") : NULL;
        if (!f2 || !f2((HANDLE)-4)) SetProcessDPIAware();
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

    // 位图与 DC 全部预建
    g_dcScreen = GetDC(NULL);
    g_dcBg = CreateCompatibleDC(g_dcScreen);
    g_dcFrame = CreateCompatibleDC(g_dcScreen);
    g_brSep = CreateSolidBrush(COL_SEP);

    ApplyDpi(g_dpi, NULL);      // 位图 / alpha 掩码 / 背景 / 字体 / 排版 / 初始位置

    SampleCpu(); SampleMem(); ReadSens();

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

    g_msg = CreateWindowExW(0, CLS_MSG, L"MiniMonMsg", WS_POPUP, 0, 0, 0, 0, NULL, NULL, inst, NULL);

    g_posX = (GetSystemMetrics(SM_CXSCREEN) - g_w) / 2;

    g_note = CreateWindowExW(WS_EX_LAYERED | WS_EX_TOOLWINDOW | WS_EX_TOPMOST |
                             WS_EX_NOACTIVATE,
                             CLS_NOTE, L"MiniMon", WS_POPUP,
                             g_posX, 0, g_w, g_h, NULL, NULL, inst, NULL);

    Refresh();
    ShowWindow(g_note, SW_SHOWNOACTIVATE);
    SetTimer(g_note, 1, 1000, NULL);

    g_icon = MakeTrayIcon();
    TrayAdd();
    TrayHintOnce();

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

    MSG msg;
    while (GetMessageW(&msg, NULL, 0, 0) > 0) { TranslateMessage(&msg); DispatchMessageW(&msg); }

    // 退出清理
    KillTimer(g_note, 1);
    KillTimer(g_note, 2);
    KillTimer(g_note, 3);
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
    if (g_dcScreen) ReleaseDC(NULL, g_dcScreen);
    if (g_proc) CloseHandle(g_proc);
    if (g_sens) UnmapViewOfFile(g_sens);
    if (g_map) CloseHandle(g_map);
    return 0;
}
