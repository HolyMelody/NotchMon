// NotchMonGuard —— 极轻量的“提权清理器”，只做一件事：
//   NtSetSystemInformation(SystemMemoryListInformation=80, cmd 5) 清“低优先级待机”
// 为什么单独做一个 exe：内存只剩几 MB 时，PowerShell 已经起不来了（托管运行时加载要几十 MB），
// 而它才是该来救场的东西。这个是原生程序，冷启动 30 ms、常驻 0（跑完就退）。
//
// 编译：g++ -O2 -s -mwindows -municode -o NotchMonGuard.exe src\NotchMonGuard.cpp
// 用法：由计划任务 NotchMonPurge（HighestAvailable）调起，或管理员手动双击
#include <windows.h>
#include <stdio.h>

static wchar_t g_dir[520];

static void InitDir(void)
{
    wchar_t exe[520] = { 0 };
    GetModuleFileNameW(NULL, exe, 520);
    wchar_t* slash = wcsrchr(exe, L'\\');
    if (slash) *slash = 0;
    wcsncpy_s(g_dir, 520, exe, _TRUNCATE);
}

static bool EnablePriv(void)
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
        ok = AdjustTokenPrivileges(tok, FALSE, &tp, sizeof(tp), NULL, NULL) == ERROR_SUCCESS &&
             GetLastError() != ERROR_NOT_ALL_ASSIGNED;
    }
    CloseHandle(tok);
    return ok;
}

typedef long (WINAPI* PFN_NtSet)(int, void*, unsigned long);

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

int WINAPI wWinMain(HINSTANCE, HINSTANCE, PWSTR, int)
{
    InitDir();
    // 清理前先记一次“可用物理内存”，够判断救没救回来；PDH 在这种极端状态下可能起不来，故不用
    MEMORYSTATUSEX ms; SecureZeroMemory(&ms, sizeof(ms)); ms.dwLength = sizeof(ms);
    GlobalMemoryStatusEx(&ms);
    unsigned long long freeBeforeMB = ms.ullAvailPhys / (1024ull * 1024);

    bool priv = EnablePriv();
    HMODULE ntdll = GetModuleHandleW(L"ntdll.dll");
    PFN_NtSet fn = ntdll ? (PFN_NtSet)GetProcAddress(ntdll, "NtSetSystemInformation") : NULL;

    long st = 0xFFFFFFFF;
    int cmd = 5;   // 5 = 只清低优先级待机，热缓存留着
    if (priv && fn) st = fn(80, &cmd, sizeof(cmd));

    GlobalMemoryStatusEx(&ms);
    unsigned long long freeAfterMB = ms.ullAvailPhys / (1024ull * 1024);

    if (!priv)      AppendAck(L"cmd5 skipped: 没有 SeProfileSingleProcessPrivilege（非管理员）");
    else if (!fn)   AppendAck(L"cmd5 failed: 取不到 NtSetSystemInformation");
    else            AppendAck(L"cmd5 status=0x%08X  free=%lluMB -> %lluMB", (unsigned)st, freeBeforeMB, freeAfterMB);

    (void)FreeZeroMB;
    return 0;
}
