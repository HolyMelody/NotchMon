// NotchMonGuard —— 极轻量的“提权清理器”，只做一件事：
//   NtSetSystemInformation(SystemMemoryListInformation=80, cmd 5) 清“低优先级待机”
// 为什么单独做一个 exe：内存只剩几 MB 时，PowerShell 已经起不来了（托管运行时加载要几十 MB），
// 而它才是该来救场的东西。这个是原生程序，冷启动 30 ms、常驻 0（跑完就退）。
//
// 编译：g++ -O2 -s -mwindows -municode -o NotchMonGuard.exe src\NotchMonGuard.cpp
// 用法：由计划任务 NotchMonPurge（HighestAvailable）调起，或管理员手动双击
#include <windows.h>
#include <stdio.h>
#include "nm_safety.h"

static wchar_t g_dir[520];

static void InitDir(void)
{
    wchar_t exe[520] = { 0 };
    GetModuleFileNameW(NULL, exe, 520);
    wchar_t* slash = wcsrchr(exe, L'\\');
    if (slash) *slash = 0;
    wcsncpy_s(g_dir, 520, exe, _TRUNCATE);
}

static wchar_t g_privMsg[200] = L"";

static bool EnablePriv(void)
{
    HANDLE tok = NULL;
    if (!OpenProcessToken(GetCurrentProcess(), TOKEN_ADJUST_PRIVILEGES | TOKEN_QUERY, &tok))
    {
        swprintf_s(g_privMsg, 200, L"OpenProcessToken err=%lu", GetLastError());
        return false;
    }
    LUID luid; ZeroMemory(&luid, sizeof(luid));
    bool ok = false;
    SetLastError(0);
    if (LookupPrivilegeValueW(NULL, L"SeProfileSingleProcessPrivilege", &luid))
    {
        TOKEN_PRIVILEGES tp; ZeroMemory(&tp, sizeof(tp));
        tp.PrivilegeCount = 1;
        tp.Privileges[0].Luid = luid;
        tp.Privileges[0].Attributes = SE_PRIVILEGE_ENABLED;
        SetLastError(ERROR_SUCCESS);
        BOOL r = AdjustTokenPrivileges(tok, FALSE, &tp, sizeof(tp), NULL, NULL);
        DWORD e = GetLastError();
        ok = (r != FALSE) && (e != ERROR_NOT_ALL_ASSIGNED);
        swprintf_s(g_privMsg, 200, L"Adjust=%d err=%lu notassigned=%d", (int)r, e, e == ERROR_NOT_ALL_ASSIGNED ? 1 : 0);
    }
    else
    {
        swprintf_s(g_privMsg, 200, L"LookupPrivilegeValue err=%lu", GetLastError());
    }
    CloseHandle(tok);
    return ok;
}

typedef long (WINAPI* PFN_NtSet)(int, void*, unsigned long);

// 清理放到独立线程跑，主线程只管等：实测在磁盘被压满、待机列表上 G 的时候，
// NtSetSystemInformation(80, 4) 会同步阻塞一分半（22:38:09 → 22:39:34 实测 85 秒）。
// 计划任务里挂这么久，界面那边会以为失败反复催。所以超时就先放手、留一条 timeout 回执。
static PFN_NtSet g_fn = NULL;
static int g_cmd = 0;
static long g_st = 0xFFFFFFFF;

static DWORD WINAPI PurgeThread(LPVOID)
{
    g_st = g_fn(80, &g_cmd, sizeof(g_cmd));
    return 0;
}

static void AppendAck(const wchar_t* fmt, ...)
{
    wchar_t buf[512];
    va_list ap; va_start(ap, fmt);
    _vsnwprintf_s(buf, 512, _TRUNCATE, fmt, ap);
    va_end(ap);

    char utf8[1024]; utf8[0] = 0;
    if (WideCharToMultiByte(CP_UTF8, 0, buf, -1, utf8, 1024, NULL, NULL) <= 0) return;

    SYSTEMTIME st; GetLocalTime(&st);
    char line[1200];
    snprintf(line, sizeof(line), "%02d:%02d:%02d  %s\n", st.wHour, st.wMinute, st.wSecond, utf8);

    wchar_t path[560];
    swprintf_s(path, 560, L"%s\\diag\\guard_ack.log", g_dir);
    HANDLE f = CreateFileW(path, GENERIC_WRITE, FILE_SHARE_READ | FILE_SHARE_WRITE,
                           NULL, OPEN_ALWAYS, 0, NULL);
    if (f == INVALID_HANDLE_VALUE) return;
    SetFilePointer(f, 0, NULL, FILE_END);
    DWORD w = 0; WriteFile(f, line, (DWORD)strlen(line), &w, NULL);
    CloseHandle(f);
}

static unsigned long long FreeZeroMB(void)
{
    // 用性能计数器太慢，这里只读一个轻量内核结构：SystemPerformanceInformation
    return 0;
}

static bool IsElevated(void)
{
    HANDLE tok = NULL;
    if (!OpenProcessToken(GetCurrentProcess(), TOKEN_QUERY, &tok)) return false;
    TOKEN_ELEVATION te; ZeroMemory(&te, sizeof(te));
    DWORD sz = 0;
    bool elev = GetTokenInformation(tok, TokenElevation, &te, sizeof(te), &sz) && te.TokenIsElevated;
    CloseHandle(tok);
    return elev;
}

static int ReadRequestedCmd(void)
{
    // 界面在 guard_request.flag 里写一行 "cmd=5" 或 "cmd=4"：
    // 5 = 只清低优先级待机（常态）；4 = 连正常优先级一起清（空闲页见底时的救急档）
    wchar_t path[560];
    swprintf_s(path, 560, L"%s\\diag\\guard_request.flag", g_dir);
    HANDLE f = CreateFileW(path, GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
                           NULL, OPEN_EXISTING, 0, NULL);
    if (f == INVALID_HANDLE_VALUE) return 5;
    char buf[256] = { 0 };
    DWORD r = 0; ReadFile(f, buf, sizeof(buf) - 1, &r, NULL);
    CloseHandle(f);
    const char* p = strstr(buf, "cmd=");
    if (!p) return 5;
    int v = atoi(p + 4);
    return (v == 4 || v == 5) ? v : 5;
}

int WINAPI wWinMain(HINSTANCE, HINSTANCE, PWSTR, int)
{
    InitDir();
    if (!NM_MEMORY_ACTIONS_ENABLED)
    {
        AppendAck(L"blocked: %ls", NM_MEMORY_ACTIONS_DISABLED_REASON);
        return 0;
    }
    // 第一行先落一个“我起来了”，任务到底有没有拉起本程序、是不是提权，一眼就能分辨
    AppendAck(L"launch pid=%lu elevated=%d", GetCurrentProcessId(), (int)IsElevated());
    // 清理前先记一次“可用物理内存”，够判断救没救回来；PDH 在这种极端状态下可能起不来，故不用
    MEMORYSTATUSEX ms; SecureZeroMemory(&ms, sizeof(ms)); ms.dwLength = sizeof(ms);
    GlobalMemoryStatusEx(&ms);
    unsigned long long freeBeforeMB = ms.ullAvailPhys / (1024ull * 1024);

    bool priv = EnablePriv();
    HMODULE ntdll = GetModuleHandleW(L"ntdll.dll");
    PFN_NtSet fn = ntdll ? (PFN_NtSet)(void*)GetProcAddress(ntdll, "NtSetSystemInformation") : NULL;

    long st = 0xFFFFFFFF;
    int cmd = ReadRequestedCmd();   // 5 = 只清低优先级待机（热缓存留着）；4 = 全部待机（救急档）
    if (priv && fn)
    {
        g_fn = fn; g_cmd = cmd;
        HANDLE th = CreateThread(NULL, 0, PurgeThread, NULL, 0, NULL);
        if (th)
        {
            DWORD w = WaitForSingleObject(th, 45000);
            if (w == WAIT_TIMEOUT)
            {
                // 别杀线程、别等它：进程直接退出，内核那边的清理由系统自己收尾
                AppendAck(L"cmd%d timeout (清了一分半还没完，先放手)", cmd);
                return 0;
            }
            CloseHandle(th);
            st = g_st;
        }
    }

    GlobalMemoryStatusEx(&ms);
    unsigned long long freeAfterMB = ms.ullAvailPhys / (1024ull * 1024);

    if (!priv)      AppendAck(L"cmd%d skipped: %ls", cmd, g_privMsg);
    else if (!fn)   AppendAck(L"cmd%d failed: 取不到 NtSetSystemInformation", cmd);
    else            AppendAck(L"cmd%d status=0x%08X  free=%lluMB -> %lluMB", cmd, (unsigned)st, freeBeforeMB, freeAfterMB);

    (void)FreeZeroMB;
    return 0;
}
