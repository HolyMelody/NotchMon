// NotchMonSens —— 读数进程（计划任务 NotchMonSens 以 HighestAvailable 启动）
// 读 PawnIO + IntelMSR.bin（全程只读，不写任何寄存器）：
//   0x1A2  TEMP_TARGET            取 Tjmax
//   0x1B1  IA32_PACKAGE_THERM_STATUS  取温度（bits[22:16] = 距 Tjmax 的偏移，1°C 粒度）
//   0x198  IA32_PERF_STATUS       取倍频比 bits[15:0]，频率 MHz = ratio * 100
//   0xCE   MSR_PLATFORM_INFO      取非睿频最大倍频（仅用于降级算法）
//   0xE7/0xE8  IA32_APERF/MPERF   0x198 不可读时的等效频率降级方案
// 写入共享内存 Local\MiniMonSens_v1，UI 进程只读。
// 编译：g++ -O2 -s -mwindows -municode -o NotchMonSens.exe NotchMonSens.cpp -ladvapi32
#include <windows.h>
#include <stdint.h>
#include <stdio.h>

#define SENS_MAP_NAME L"Local\\MiniMonSens_v1"
#define SENS_MAGIC    0x4D4D5331u    // 'MMS1'，两边校验用

// 与界面进程 NotchMon.cpp 必须完全一致
struct SensData
{
    double   tempC;      // 摄氏度，1°C 粒度
    double   freqMHz;    // 当前倍频换算频率
    uint32_t valid;      // 1 = 温度有效
    uint32_t stamp;      // 心跳序号
    uint32_t magic;      // == SENS_MAGIC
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
static unsigned   g_tjmax = 0;          // 100
static unsigned   g_ratioNominal = 0;   // 非睿频最大倍频，例如 31
static wchar_t    g_exeDir[MAX_PATH] = { 0 };

// ---------------- 诊断日志（只在启动写一次，10 行以内） ----------------
static HANDLE g_log = INVALID_HANDLE_VALUE;

static void LogOpen(void)
{
    wchar_t p[MAX_PATH];
    swprintf_s(p, MAX_PATH, L"%s\\diag\\reader.log", g_exeDir);
    CreateDirectoryW(L"D:\\Wu\\NotchMon\\diag", NULL);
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
    if (f == INVALID_HANDLE_VALUE) return false;
    DWORD sz = GetFileSize(f, NULL);
    if (sz == 0 || sz == INVALID_FILE_SIZE) { CloseHandle(f); return false; }
    unsigned char* blob = (unsigned char*)malloc(sz);
    if (!blob) { CloseHandle(f); return false; }
    DWORD rd = 0;
    ReadFile(f, blob, sz, &rd, NULL);
    CloseHandle(f);
    long rc = p_load(g_h, blob, sz);
    free(blob);
    return rc >= 0;
}

// ---------------- 频率 ----------------
static double  g_freqMHz = 0;
static int     g_freqMode = -1;   // 0 = 0x198 倍频, 1 = APERF/MPERF 降级, -1 = 无
static uint64_t g_prevAperf = 0, g_prevMperf = 0;
static uint64_t g_raw198 = 0;     // 本轮 0x198 原值（诊断用）
static double  g_aperfMHz = 0;    // 本轮 APERF/MPERF 换算值（诊断用）

static void SampleFreq(void)
{
    uint64_t v = 0;
    g_raw198 = 0;

    // ---- APERF/MPERF：先算一遍，既作降级值也作 0x198 编码的对照基准 ----
    {
        uint64_t a = 0, m = 0;
        g_aperfMHz = 0;
        if (ReadMsr(0xE7, &a) && ReadMsr(0xE8, &m))
        {
            if (g_prevAperf && g_prevMperf && a > g_prevAperf && m > g_prevMperf && g_ratioNominal > 0)
            {
                double r = (double)(a - g_prevAperf) / (double)(m - g_prevMperf);
                if (r > 0.05 && r < 2.0) g_aperfMHz = r * 100.0 * (double)g_ratioNominal;
            }
            g_prevAperf = a; g_prevMperf = m;
        }
    }

    // ---- 0x198：本机实测原始值 0x000017EB00001100，倍频落在 bits[15:8]（0x11=17 → 1700MHz），
    //      低 16 位直接乘 100 会得到 4352MHz 的荒唐值。两种编码都试，取落在合理区间的那个。 ----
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

    if (g_aperfMHz > 0) { g_freqMHz = g_aperfMHz; g_freqMode = 1; return; }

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

    // 共享内存先建，UI 立刻能看到“等待”状态
    HANDLE map = CreateFileMappingW(INVALID_HANDLE_VALUE, NULL, PAGE_READWRITE, 0, sizeof(SensData), SENS_MAP_NAME);
    if (!map) { Log("CreateFileMapping failed %lu", GetLastError()); return 1; }
    g_sens = (SensData*)MapViewOfFile(map, FILE_MAP_ALL_ACCESS, 0, 0, sizeof(SensData));
    if (!g_sens) { Log("MapViewOfFile failed %lu", GetLastError()); return 1; }
    ZeroMemory(g_sens, sizeof(SensData));
    g_sens->magic = SENS_MAGIC;

    HMODULE lib = LoadLibraryW(L"C:\\Program Files\\PawnIO\\PawnIOLib.dll");
    if (!lib) { Log("LoadLibrary PawnIOLib failed %lu", GetLastError()); return 2; }
    p_open  = (fn_open) GetProcAddress(lib, "pawnio_open");
    p_load  = (fn_load) GetProcAddress(lib, "pawnio_load");
    p_exec  = (fn_exec) GetProcAddress(lib, "pawnio_execute");
    p_close = (fn_close)GetProcAddress(lib, "pawnio_close");

    if (p_open && p_load && p_exec)
    {
        if (p_open(&g_h) >= 0 && LoadBlob(g_exeDir))
        {
            Log("PawnIO open + blob loaded");
            uint64_t v = 0;
            if (ReadMsr(0x1A2, &v)) { g_tjmax = (unsigned)((v >> 16) & 0xFF); }
            Log("0x1A2 Tjmax = %u", g_tjmax);
            if (ReadMsr(0xCE, &v)) { g_ratioNominal = (unsigned)((v >> 8) & 0xFF); }
            Log("0xCE nominal ratio = %u  (base %u MHz)", g_ratioNominal, g_ratioNominal * 100);

            uint64_t m198 = 0;
            bool ok198 = ReadMsr(0x198, &m198);
            Log("0x198 readable=%d raw=0x%016llX ratio=%u", (int)ok198, (unsigned long long)m198,
                (unsigned)(m198 & 0xFFFF));
            uint64_t t19C = 0, t1B1 = 0;
            if (ReadMsr(0x19C, &t19C)) Log("0x19C raw=0x%016llX off=%u",
                (unsigned long long)t19C, (unsigned)((t19C >> 16) & 0x7F));
            if (ReadMsr(0x1B1, &t1B1)) Log("0x1B1 raw=0x%016llX off=%u",
                (unsigned long long)t1B1, (unsigned)((t1B1 >> 16) & 0x7F));
        }
        else { Log("PawnIO open/blob failed"); }
    }
    else { Log("PawnIO exports missing"); }

    uint32_t tick = 0;
    static int g_logN = 0;
    while (1)
    {
        uint64_t therm = 0;
        bool ok = (g_h && g_tjmax > 0 && g_tjmax < 130 && ReadMsr(0x1B1, &therm));
        if (ok)
        {
            unsigned off = (unsigned)((therm >> 16) & 0x7F);
            g_sens->tempC = (double)g_tjmax - (double)off;
            g_sens->valid = 1;
        }
        else
        {
            g_sens->valid = 0;
        }

        SampleFreq();
        g_sens->freqMHz = g_freqMHz;
        if (g_logN < 40)
        {
            g_logN++;
            Log("t%02d 198=0x%016llX lo*100=%.0f hi*100=%.0f use=%.0f mode=%d aperf=%.0f",
                g_logN, (unsigned long long)g_raw198,
                (double)(g_raw198 & 0xFFFFu) * 100.0, (double)((g_raw198 >> 8) & 0xFFu) * 100.0,
                g_freqMHz, g_freqMode, g_aperfMHz);
        }
        g_sens->magic = SENS_MAGIC;
        g_sens->stamp = ++tick;

        Sleep(1000);
    }

    if (p_close && g_h) p_close(g_h);
    return 0;
}
