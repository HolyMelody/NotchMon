// NotchMon —— 顶部刘海监控条（界面进程，普通权限，不弹 UAC）
// 单行四项：CPU% / 内存 已用/总量 GB / 频率 MHz / 温度 °C
// 温度与频率来自 NotchMonSens.exe（计划任务 HighestAvailable）写入的共享内存。
// 完全鼠标穿透、无拖动、无右键菜单；逃生口 = 托盘三项 + 全局热键 Win+Alt+M。
//
// 编译：g++ -O2 -s -mwindows -municode -o NotchMon.exe NotchMon.cpp -lgdi32 -luser32 -lshell32
#include <windows.h>
#include <shellapi.h>
#include <stdint.h>
#include <stdio.h>
#include <stdarg.h>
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

// ---------------- 常量 ----------------
#define CLS_NOTE L"MiniMonCpp"        // 不许改
#define CLS_MSG  L"MiniMonCppMsg"     // 托盘/热键用的隐藏消息窗
#define WM_TRAY  (WM_APP + 1)
#define ID_TRAY  1
#define ID_HOTKEY 1
#define ID_HOTKEY_OPT 2        // 直接跑优化，不用找托盘
#define ID_M_SHOW 1001
#define ID_M_OPT  1002
#define ID_M_QUIT 1003

static const int WIN_W = 600;         // 物理像素（原 460，按"可以长一点"加宽 140px）
static const int WIN_H = 34;
static const int RAD   = 16;
static const int PAD_X = 10;
static const int SEP_GAP = 8;         // 分隔线两侧留白
static const BYTE LAYER_ALPHA = 244;

// 颜色
static const COLORREF COL_BG      = RGB(20, 22, 27);
static const COLORREF COL_EDGE_TOP= RGB(52, 58, 70);
static const COLORREF COL_EDGE_BOT= RGB(12, 13, 16);
static const COLORREF COL_EDGE_LR = RGB(38, 42, 52);
static const COLORREF COL_SEP     = RGB(44, 50, 62);
static const COLORREF COL_CPU     = RGB(232, 238, 245);
static const COLORREF COL_MEM     = RGB(110, 205, 240);
static const COLORREF COL_FREQ    = RGB(250, 190, 110);
static const COLORREF COL_TEMP    = RGB(245, 138, 138);
static const COLORREF COL_MUTED   = RGB(110, 118, 132);

// ---------------- 全局 ----------------
static HWND  g_note = NULL, g_msg = NULL;
static HDC   g_dcBg = NULL, g_dcFrame = NULL, g_dcScreen = NULL;
static HBITMAP g_bmBg = NULL, g_bmFrame = NULL;
static void* g_bitsBg = NULL;
static void* g_bitsFrame = NULL;
static BYTE  g_alpha[WIN_W * WIN_H];

static HFONT g_fVal = NULL;
static HBRUSH g_brSep = NULL;

static HICON g_icon = NULL;
static NOTIFYICONDATAW g_nid;
static bool  g_visible = true;
static int   g_posX = 0;
static int   g_dpi = 96;

// 数据
static double g_cpu = 0, g_memUsed = 0, g_memTotal = 0;
static double g_temp = 0, g_freq = 0;
static bool   g_tValid = false, g_fValid = false;
static ULONG64 g_pIdle = 0, g_pKern = 0, g_pUser = 0;
static bool   g_hasPrev = false;
static HANDLE g_map = NULL;
static SensData* g_sens = NULL;

// 排版
static int   g_pt10 = 120;            // 字号（0.1pt），实测自适应
static int   g_slotX[4] = { 0 }, g_slotW[4] = { 0 }, g_sepX[3] = { 0 };
static wchar_t g_sCpu[16], g_sMem[24], g_sFreq[16], g_sTemp[16];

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
    if (!g_sens) { g_tValid = false; g_fValid = false; return; }

    SensData s = *g_sens;                 // 单次拷贝，避免撕裂
    if (s.magic != SENS_MAGIC) { g_tValid = false; g_fValid = false; return; }

    g_tValid = (s.valid == 1 && s.tempC > 1.0 && s.tempC < 125.0);
    g_temp   = s.tempC;
    g_fValid = (s.freqMHz >= 300.0 && s.freqMHz <= 6000.0);
    g_freq   = s.freqMHz;
}

// ---------------- 形状（alpha 掩码，一次性） ----------------
static void BuildAlpha(void)
{
    const int SS = 4;
    for (int y = 0; y < WIN_H; y++)
    {
        for (int x = 0; x < WIN_W; x++)
        {
            int cov = 0;
            for (int sy = 0; sy < SS; sy++)
            {
                for (int sx = 0; sx < SS; sx++)
                {
                    double px = x + (sx + 0.5) / SS;
                    double py = y + (sy + 0.5) / SS;
                    bool in = true;
                    if (py >= WIN_H - RAD)
                    {
                        double cy = WIN_H - RAD;
                        if (px < RAD)
                        {
                            double dx = px - RAD, dy = py - cy;
                            if (dx * dx + dy * dy > (double)RAD * RAD) in = false;
                        }
                        else if (px > WIN_W - RAD)
                        {
                            double dx = px - (WIN_W - RAD), dy = py - cy;
                            if (dx * dx + dy * dy > (double)RAD * RAD) in = false;
                        }
                    }
                    if (in) cov++;
                }
            }
            g_alpha[y * WIN_W + x] = (BYTE)((cov * LAYER_ALPHA) / (SS * SS));
        }
    }
}

// ---------------- 背景（4 倍超采样后降采样，得到抗锯齿的圆角与 1px 描边） ----------------
static void BuildBackground(void)
{
    const int S = 4;
    int bw = WIN_W * S, bh = WIN_H * S;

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

    HBRUSH bgb = CreateSolidBrush(COL_BG);
    RECT all = { 0, 0, bw, bh };
    FillRect(dc4, &all, bgb);
    DeleteObject(bgb);

    HPEN pen = CreatePen(PS_SOLID, S, COL_EDGE_LR);
    HGDIOBJ oldPen = SelectObject(dc4, pen);
    HGDIOBJ oldBr  = SelectObject(dc4, GetStockObject(HOLLOW_BRUSH));
    RoundRect(dc4, S / 2, S / 2, bw - S / 2, bh - S / 2, RAD * 2 * S, RAD * 2 * S);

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
    for (int y = 0; y < WIN_H; y++)
    {
        for (int x = 0; x < WIN_W; x++)
        {
            int r = 0, g = 0, b = 0;
            for (int j = 0; j < S; j++)
                for (int i = 0; i < S; i++)
                {
                    unsigned char* p = s4 + ((size_t)(y * S + j) * bw + (x * S + i)) * 4;
                    b += p[0]; g += p[1]; r += p[2];
                }
            unsigned char* q = d1 + ((size_t)y * WIN_W + x) * 4;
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

static void Layout(void)
{
    // 用“最宽可能值”占位，保证数字变化时位置不跳
    static const wchar_t* TPL[4] = { L"100%", L"88.8/15.8G", L"8888M", L"88\u00B0C" };
    int avail = WIN_W - 2 * PAD_X;

    for (g_pt10 = 135; g_pt10 >= 95; g_pt10 -= 5)   // 从 13.5pt 往下试，取能装下的最大字号（14pt 在 34px 高度下会切字形）
    {
        CreateValueFont(g_pt10);
        SelectObject(g_dcFrame, g_fVal);

        int total = 0;
        for (int i = 0; i < 4; i++) g_slotW[i] = TextW(g_dcFrame, TPL[i]) + 2;
        for (int i = 0; i < 4; i++) total += g_slotW[i];
        total += 3 * (SEP_GAP * 2 + 1);
        if (total <= avail) break;
    }

    int sumSlots = 0;
    for (int i = 0; i < 4; i++) sumSlots += g_slotW[i];

    // 条加宽后，剩余宽度平均分给三个间隔，让四项铺满整条而不是挤在中间
    int gapW = SEP_GAP * 2 + 1;
    int leftover = avail - sumSlots;
    if (leftover / 3 > gapW) gapW = leftover / 3;

    int x = PAD_X;
    for (int i = 0; i < 4; i++)
    {
        g_slotX[i] = x;
        x += g_slotW[i];
        if (i < 3) { g_sepX[i] = x + (gapW - 1) / 2; x += gapW; }
    }

    UiLog("layout: font=%d.%dpt slot=%d,%d,%d,%d sum=%d gap=%d avail=%d\n",
          g_pt10 / 10, g_pt10 % 10, g_slotW[0], g_slotW[1], g_slotW[2], g_slotW[3], sumSlots, gapW, avail);
}

// ---------------- 绘制 ----------------
static void DrawTextIn(HDC dc, int x, int w, const wchar_t* s, COLORREF c)
{
    SelectObject(dc, g_fVal);
    SetTextColor(dc, c);
    SetBkMode(dc, TRANSPARENT);
    RECT r = { x, 0, x + w, WIN_H };
    DrawTextW(dc, s, -1, &r, DT_RIGHT | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX);
}

static void Premultiply(void)
{
    unsigned char* p = (unsigned char*)g_bitsFrame;
    for (int i = 0; i < WIN_W * WIN_H; i++)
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
    BitBlt(g_dcFrame, 0, 0, WIN_W, WIN_H, g_dcBg, 0, 0, SRCCOPY);

    DrawTextIn(g_dcFrame, g_slotX[0], g_slotW[0], g_sCpu,  g_tValid ? COL_CPU  : COL_CPU);
    DrawTextIn(g_dcFrame, g_slotX[1], g_slotW[1], g_sMem,  COL_MEM);
    DrawTextIn(g_dcFrame, g_slotX[2], g_slotW[2], g_sFreq, g_fValid ? COL_FREQ : COL_MUTED);
    DrawTextIn(g_dcFrame, g_slotX[3], g_slotW[3], g_sTemp, g_tValid ? COL_TEMP : COL_MUTED);

    for (int i = 0; i < 3; i++)
    {
        RECT r = { g_sepX[i], 6, g_sepX[i] + 1, WIN_H - 6 };
        FillRect(g_dcFrame, &r, g_brSep);
    }

    Premultiply();
}

static void PushLayer(void)
{
    POINT pt = { g_posX, 0 };
    SIZE  sz = { WIN_W, WIN_H };
    POINT src = { 0, 0 };
    BLENDFUNCTION bf = { AC_SRC_OVER, 0, 255, AC_SRC_ALPHA };
    UpdateLayeredWindow(g_note, g_dcScreen, &pt, &sz, g_dcFrame, &src, 0, &bf, ULW_ALPHA);
}

static void Refresh(void)
{
    SampleCpu();
    SampleMem();
    ReadSens();

    swprintf_s(g_sCpu, 16, L"%.0f%%", g_cpu);
    swprintf_s(g_sMem, 24, L"%.1f/%.1fG", g_memUsed, g_memTotal);
    if (g_fValid) swprintf_s(g_sFreq, 16, L"%.0fM", g_freq);
    else          wcscpy_s(g_sFreq, 16, L"--");
    if (g_tValid) swprintf_s(g_sTemp, 16, L"%.0f\u00B0C", g_temp);
    else          wcscpy_s(g_sTemp, 16, L"--");

    DrawFrame();
    PushLayer();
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
    wcscpy_s(g_nid.szInfo, L"入口：任务栏通知区那个带三根彩条的小方块，左键/右键都弹同一个菜单。找不到就按 Win+Alt+O 直接优化，或双击桌面“一键优化.bat”。");
    BOOL ok = Shell_NotifyIconW(NIM_MODIFY, &g_nid);
    UiLog("tray hint=%d\n", (int)ok);
    g_nid.uFlags = NIF_MESSAGE | NIF_ICON | NIF_TIP;
}

static void ToggleVisible(void)
{
    if (g_visible)
    {
        ShowWindow(g_note, SW_HIDE);
        KillTimer(g_note, 1);
        g_visible = false;
    }
    else
    {
        ShowWindow(g_note, SW_SHOWNOACTIVATE);
        SetWindowPos(g_note, HWND_TOPMOST, g_posX, 0, WIN_W, WIN_H,
                     SWP_NOACTIVATE | SWP_SHOWWINDOW);
        SetTimer(g_note, 1, 1000, NULL);
        g_visible = true;
        Refresh();
    }
}

// 任务二接入：用 ShellExecuteW 拉起 Optimize.ps1 -Safe
// 控制台以 SW_HIDE 启动 —— 否则黑框会盖在脚本最后弹出的汇总框上面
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

    wchar_t args[520];
    wsprintfW(args, L"-NoProfile -ExecutionPolicy Bypass -File \"%s\" -Safe", kScript);

    HINSTANCE h = ShellExecuteW(NULL, L"open", L"powershell.exe", args,
                                L"D:\\Wu\\NotchMon", SW_HIDE);
    INT_PTR rc = (INT_PTR)h;
    UiLog("optimize exec rc=%d\n", (int)rc);

    if (rc <= 32)                       // ShellExecute 约定：<=32 即失败
    {
        wchar_t msg[220];
        wsprintfW(msg, L"启动优化脚本失败（ShellExecute 返回 %d）。", (int)rc);
        MessageBoxW(g_msg, msg, L"MiniMon", MB_OK | MB_ICONERROR | MB_TOPMOST);
    }
}

static void ShowTrayMenu(void)
{
    HMENU mu = CreatePopupMenu();
    AppendMenuW(mu, MF_STRING, ID_M_SHOW, g_visible ? L"隐藏" : L"显示");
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

// ---------------- 窗口过程 ----------------
static LRESULT CALLBACK NoteProc(HWND h, UINT m, WPARAM w, LPARAM l)
{
    switch (m)
    {
    case WM_NCHITTEST:
        return HTTRANSPARENT;                 // 一律穿透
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
            Refresh();
            static int n = 0;
            if (++n % 10 == 0)               // 每 10 秒重申置顶，防止被别的置顶窗口压住
                SetWindowPos(h, HWND_TOPMOST, 0, 0, 0, 0,
                             SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE);
        }
        return 0;
    case WM_DISPLAYCHANGE:
        g_posX = (GetSystemMetrics(SM_CXSCREEN) - WIN_W) / 2;
        SetWindowPos(h, HWND_TOPMOST, g_posX, 0, WIN_W, WIN_H, SWP_NOACTIVATE);
        return 0;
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

    UiLogReset();

    // 位图与 DC 全部预建
    g_dcScreen = GetDC(NULL);
    g_dcBg = CreateCompatibleDC(g_dcScreen);
    g_dcFrame = CreateCompatibleDC(g_dcScreen);
    {
        BITMAPINFO bi; ZeroMemory(&bi, sizeof(bi));
        bi.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
        bi.bmiHeader.biWidth = WIN_W;
        bi.bmiHeader.biHeight = -WIN_H;
        bi.bmiHeader.biPlanes = 1;
        bi.bmiHeader.biBitCount = 32;
        bi.bmiHeader.biCompression = BI_RGB;
        g_bmBg = CreateDIBSection(g_dcBg, &bi, DIB_RGB_COLORS, &g_bitsBg, NULL, 0);
        g_bmFrame = CreateDIBSection(g_dcFrame, &bi, DIB_RGB_COLORS, &g_bitsFrame, NULL, 0);
        if (g_bmBg) SelectObject(g_dcBg, g_bmBg);
        if (g_bmFrame) SelectObject(g_dcFrame, g_bmFrame);
    }
    g_brSep = CreateSolidBrush(COL_SEP);

    BuildAlpha();
    BuildBackground();
    Layout();

    SampleCpu(); SampleMem(); ReadSens();

    WNDCLASSW wc; ZeroMemory(&wc, sizeof(wc));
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

    g_posX = (GetSystemMetrics(SM_CXSCREEN) - WIN_W) / 2;

    g_note = CreateWindowExW(WS_EX_LAYERED | WS_EX_TOOLWINDOW | WS_EX_TOPMOST |
                             WS_EX_TRANSPARENT | WS_EX_NOACTIVATE,
                             CLS_NOTE, L"MiniMon", WS_POPUP,
                             g_posX, 0, WIN_W, WIN_H, NULL, NULL, inst, NULL);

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

    UiLog("start: dpi=%d posX=%d size=%dx%d alpha=%d hotkey=%d(vk=%c) err=%d optkey=%c\n",
          g_dpi, g_posX, WIN_W, WIN_H, (int)LAYER_ALPHA, hkWhich, (char)hkVk, hkErr, (char)hkOptVk);

    MSG msg;
    while (GetMessageW(&msg, NULL, 0, 0) > 0) { TranslateMessage(&msg); DispatchMessageW(&msg); }

    // 退出清理
    KillTimer(g_note, 1);
    UnregisterHotKey(g_msg, ID_HOTKEY);
    UnregisterHotKey(g_msg, ID_HOTKEY_OPT);
    Shell_NotifyIconW(NIM_DELETE, &g_nid);
    if (g_icon) DestroyIcon(g_icon);
    if (g_brSep) DeleteObject(g_brSep);
    if (g_fVal) DeleteObject(g_fVal);
    if (g_bmBg) DeleteObject(g_bmBg);
    if (g_bmFrame) DeleteObject(g_bmFrame);
    if (g_dcBg) DeleteDC(g_dcBg);
    if (g_dcFrame) DeleteDC(g_dcFrame);
    if (g_dcScreen) ReleaseDC(NULL, g_dcScreen);
    if (g_sens) UnmapViewOfFile(g_sens);
    if (g_map) CloseHandle(g_map);
    return 0;
}
