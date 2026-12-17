// NotchMonSens —— 读数进程（计划任务 NotchMonSens 以 HIGHEST 启动）
// 读 PawnIO + IntelMSR.bin（全程只读，不写任何寄存器）：
//   0x1A2  TEMP_TARGET            取 Tjmax（bits 16:23）
//   0x1B1  IA32_PACKAGE_THERM_STATUS  封装温度（bits 22:16 = 距 Tjmax 偏移，1°C 粒度）
//   0xCE   MSR_PLATFORM_INFO      非睿频最大倍频（仅日志）
//   0x198  IA32_PERF_STATUS       倍频比（诊断，UI 不显示）
// 写入共享内存 Local\NotchMonSens_v1，UI 进程只读。
// 失败不再静默：errCode/errReason 随心跳一起发布，界面能看出"传感器活着但读不到"。
#include <windows.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define SENS_MAP_NAME L"Local\\NotchMonSens_v1"
#define SENS_MAGIC    0x4D4D5331u    // 'MMS1'，两边校验用

// 与界面进程 NotchMon.cpp 必须完全一致
struct SensData
{
    double   tempC;      // 摄氏度，1°C 粒度
    double   freqMHz;    // 当前倍频换算频率
    uint32_t valid;      // 1 = 温度有效
    uint32_t stamp;      // 心跳序号
    uint32_t magic;      // == SENS_MAGIC
    uint32_t errCode;    // 0=ok；1 dll；2 exports；3 open；4 blob missing；5 blob bad；6 load rc；7 read fail
    char     errReason[64];
};

typedef long (__stdcall *fn_open)(HANDLE*);
typedef long (__stdcall *fn_load)(HANDLE, const unsigned char*, size_t);
typedef long (__stdcall *fn_exec)(HANDLE, const char*, const uint64_t*, size_t, uint64_t*, size_t, size_t*);
typedef long (__stdcall *fn_close)(HANDLE);

static fn_open  p_open  = NULL;
static fn_load  p_load  = NULL;
static fn_exec  p_exec  = NULL;
static fn_close p_close = NULL;

static SensData*  g_sens = NULL;
static HANDLE     g_h    = NULL;
static HMODULE    g_lib  = NULL;
static bool       g_conn = false;
static DWORD      g_lastTry = 0;
static unsigned   g_tjmax = 0;          // 100
static unsigned   g_ratioNominal = 0;   // 非睿频最大倍频，例如 31
static wchar_t    g_exeDir[MAX_PATH] = { 0 };

// ---------------- 诊断日志（只在启动写一次，10 行以内） ----------------
static HANDLE g_log = INVALID_HANDLE_VALUE;

static void LogOpen(void)
{
    wchar_t p[MAX_PATH], d[MAX_PATH];
    swprintf_s(p, MAX_PATH, L"%s\\diag\\reader.log", g_exeDir);
    swprintf_s(d, MAX_PATH, L"%s\\diag", g_exeDir);
    CreateDirectoryW(d, NULL);
    g_log = CreateFileW(p, GENERIC_WRITE, FILE_SHARE_READ | FILE_SHARE_WRITE, NULL, CREATE_ALWAYS, 0, NULL);
}

static void Log(const char* fmt, ...)
{
    if (g_log == INVALID_HANDLE_VALUE) return;
    char buf[256];
    va_list ap; va_start(ap, fmt);
    int n = vsnprintf(buf, sizeof(buf), fmt, ap);
    va_end(ap);
    if (n <= 0) return;
    if (n > (int)sizeof(buf) - 2) n = (int)sizeof(buf) - 2;
    buf[n] = '\n'; buf[n + 1] = 0;
    DWORD w = 0; WriteFile(g_log, buf, (DWORD)(n + 1), &w, NULL);
}

static void SetErr(uint32_t code, const char* fmt, ...)
{
    if (!g_sens) return;
    g_sens->errCode = code;
    va_list ap; va_start(ap, fmt);
    vsnprintf(g_sens->errReason, sizeof(g_sens->errReason), fmt, ap);
    va_end(ap);
    g_sens->errReason[sizeof(g_sens->errReason) - 1] = 0;
}

static void ClearErr(void)
{
    if (!g_sens) return;
    g_sens->errCode = 0;
    g_sens->errReason[0] = 0;
}

// ---------------- MSR ----------------
static bool ReadMsr(uint64_t msr, uint64_t* val)
{
    if (!g_h || !p_exec) return false;
    size_t   ret = 0;
    uint64_t in[1] = { msr };
    uint64_t out[1] = { 0 };
    long rc = p_exec(g_h, "ioctl_read_msr", in, 1, out, 1, &ret);
    if (rc >= 0 && ret == 1) { *val = out[0]; return true; }
    return false;
}

static bool LoadBlob(const wchar_t* exeDir)
{
    wchar_t path[MAX_PATH];
    swprintf_s(path, MAX_PATH, L"%s\\IntelMSR.bin", exeDir);
    HANDLE f = CreateFileW(path, GENERIC_READ, FILE_SHARE_READ, NULL, OPEN_EXISTING, 0, NULL);
    if (f == INVALID_HANDLE_VALUE) { SetErr(4, "IntelMSR.bin missing (err=%lu)", GetLastError()); return false; }
    DWORD sz = GetFileSize(f, NULL);
    if (sz == 0 || sz == INVALID_FILE_SIZE) { CloseHandle(f); SetErr(5, "IntelMSR.bin empty"); return false; }
    unsigned char* blob = (unsigned char*)malloc(sz);
    if (!blob) { CloseHandle(f); SetErr(5, "blob malloc fail"); return false; }
    DWORD rd = 0;
    ReadFile(f, blob, sz, &rd, NULL);
    CloseHandle(f);
    long rc = p_load(g_h, blob, sz);
    free(blob);
    if (rc < 0) { SetErr(6, "pawnio_load rc=0x%lX", (unsigned long)rc); return false; }
    return true;
}

static void CloseDev(void)
{
    if (p_close && g_h) p_close(g_h);
    g_h = NULL;
    g_conn = false;
}

// 连接/装固件：5 秒重试一次；失败原因写进共享内存，不再只留一句模糊的 open/blob failed。
static void Connect(void)
{
    if (g_conn) return;
    DWORD now = GetTickCount();
    if (g_lastTry && now - g_lastTry < 5000) return;
    g_lastTry = now;

    if (!g_lib)
    {
        g_lib = LoadLibraryW(L"C:\\Program Files\\PawnIO\\PawnIOLib.dll");
        if (!g_lib) { SetErr(1, "PawnIOLib.dll load fail err=%lu", GetLastError()); return; }
    }
    p_open  = (fn_open)  (void*) GetProcAddress(g_lib, "pawnio_open");
    p_load  = (fn_load)  (void*) GetProcAddress(g_lib, "pawnio_load");
    p_exec  = (fn_exec)  (void*) GetProcAddress(g_lib, "pawnio_execute");
    p_close = (fn_close) (void*) GetProcAddress(g_lib, "pawnio_close");
    if (!p_open || !p_load || !p_exec || !p_close) { SetErr(2, "PawnIO exports missing"); return; }

    long rc = p_open(&g_h);
    if (rc < 0) { SetErr(3, "pawnio_open rc=0x%lX", (unsigned long)rc); g_h = NULL; return; }
    if (!LoadBlob(g_exeDir)) { CloseDev(); return; }

    uint64_t v = 0;
    if (ReadMsr(0x1A2, &v)) g_tjmax = (unsigned)((v >> 16) & 0xFF);
    if (g_tjmax == 0 || g_tjmax >= 130) g_tjmax = 100;   // 读不到就按封装默认上限，不冒充 0
    if (ReadMsr(0xCE, &v)) g_ratioNominal = (unsigned)((v >> 8) & 0xFF);
    g_conn = true;
    Log("PawnIO open + blob loaded; Tjmax=%u ratio=%u", g_tjmax, g_ratioNominal);
}

// ---------------- 频率 ----------------
// 界面从 v3 起不再显示 FREQ，这里只保留一条 0x198 的读数写进共享内存（不给 UI 用，只作诊断）。
static double  g_freqMHz = 0;
static int     g_freqMode = -1;   // 0 = 0x198 倍频, -1 = 读不到
static uint64_t g_raw198 = 0;     // 本轮 0x198 原值（诊断用）

static void SampleFreq(void)
{
    uint64_t v = 0;
    g_raw198 = 0;

    // 本机实测原始值 0x000017EB00001100，倍频落在 bits[15:8]（0x11=17 → 1700MHz），
    // 低 16 位直接乘 100 会得到 4352MHz 的荒唐值。两种编码都试，取落在合理区间的那个。
    if (ReadMsr(0x198, &v))
    {
        g_raw198 = v;
        double candA = (double)(v & 0xFFFFu) * 100.0;          // 常规编码 bits[15:0]
        double candB = (double)((v >> 8) & 0xFFu) * 100.0;      // 本机编码 bits[15:8]
        double pick = 0;
        if (candA >= 300.0 && candA <= 6000.0)      pick = candA;
        else if (candB >= 300.0 && candB <= 6000.0) pick = candB;
        if (pick > 0)
        {
            g_freqMHz = pick;
            g_freqMode = 0;
            return;
        }
    }

    g_freqMHz = 0;
    g_freqMode = -1;
}

// ---------------- 主体 ----------------
int WINAPI wWinMain(HINSTANCE, HINSTANCE, LPWSTR, int)
{
    wchar_t exePath[MAX_PATH];
    GetModuleFileNameW(NULL, exePath, MAX_PATH);
    wchar_t* slash = wcsrchr(exePath, L'\\');
    if (slash) *slash = 0;
    wcsncpy_s(g_exeDir, MAX_PATH, exePath, MAX_PATH - 1);

    LogOpen();
    Log("=== NotchMonSens start ===");

    // 单实例闸门：以前在文件管理器里多点两下就多出两个常驻，共享内存互相覆盖、温度乱跳。
    HANDLE once = CreateMutexW(NULL, FALSE, L"Local\\NotchMonSens_v1_once");
    if (once && GetLastError() == ERROR_ALREADY_EXISTS)
    {
        Log("another NotchMonSens is already running, this instance exits (pid=%lu)", GetCurrentProcessId());
        CloseHandle(once);
        return 0;
    }

    // 共享内存先建，UI 立刻能看到“等待”状态
    HANDLE map = CreateFileMappingW(INVALID_HANDLE_VALUE, NULL, PAGE_READWRITE, 0, sizeof(SensData), SENS_MAP_NAME);
    if (!map) { Log("CreateFileMapping failed %lu", GetLastError()); return 1; }
    g_sens = (SensData*)MapViewOfFile(map, FILE_MAP_ALL_ACCESS, 0, 0, sizeof(SensData));
    if (!g_sens) { Log("MapViewOfFile failed %lu", GetLastError()); return 1; }
    ZeroMemory(g_sens, sizeof(SensData));
    g_sens->magic = SENS_MAGIC;

    uint32_t tick = 0;
    static int g_logN = 0;
    while (1)
    {
        Connect();
        if (g_conn)
        {
            uint64_t therm = 0;
            bool ok = ReadMsr(0x1B1, &therm);
            if (ok)
            {
                unsigned off = (unsigned)((therm >> 16) & 0x7F);
                g_sens->tempC = (double)g_tjmax - (double)off;
                g_sens->valid = 1;
                ClearErr();
            }
            else
            {
                g_sens->valid = 0;
                SetErr(7, "therm MSR read fail");
            }
        }
        else
        {
            g_sens->valid = 0;   // 失败原因保留在 errReason，供界面展示
        }

        SampleFreq();
        g_sens->freqMHz = g_freqMHz;
        if (g_logN < 40)
        {
            g_logN++;
            Log("t%02d 198=0x%016llX lo*100=%.0f hi*100=%.0f use=%.0f mode=%d",
                g_logN, (unsigned long long)g_raw198,
                (double)(g_raw198 & 0xFFFFu) * 100.0, (double)((g_raw198 >> 8) & 0xFFu) * 100.0,
                g_freqMHz, g_freqMode);
        }
        g_sens->magic = SENS_MAGIC;
        g_sens->stamp = ++tick;

        Sleep(1000);
    }

    CloseDev();
    return 0;
}
