// nm.exe —— NotchMon 状态取数口（控制台子系统，供人和 AI 直接调用）
// 用法：
//   nm status [--json]
//   nm whoeats [--json] [--top N] [--sample-ms 毫秒]
//   nm optimize [--wait [秒]] [--open-panel] [--root 目录]
// 说明：status 优先读界面进程写好的快照（与条上数字完全一致）；界面没跑就现采，温度读不到写 none，不猜。
//       whoeats 是只读诊断（卡顿归因）：内存（工作集/提交）+ CPU + 进程 IO + 磁盘/硬缺页，一句
//       「谁在吃、该关谁」+ 三张榜；不调用任何清理动作。
//       optimize 是脚本入口（G3）：往 <root>\diag\opt_request.flag 写一份文件请求，界面落盘线程约 1 秒内
//       消费，界面线程走与点「优化」同一条 DoOptimize()。--wait 等 diag\ui.log 出现本轮新的
//       "resp-wire: D3 t_done=" 行并回显 actions.csv / resp_pairs.csv 末行（需界面排队落盘）。
#include <windows.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "nm_status.h"

static void LineText(const char* base, const char* hit, wchar_t* out, int cap)
{
    const char* ls = hit;
    while (ls > base && ls[-1] != '\n' && ls[-1] != '\r') ls--;
    const char* le = hit;
    while (*le && *le != '\n' && *le != '\r') le++;
    int n = (int)(le - ls);
    if (n > cap - 1) n = cap - 1;
    int w = MultiByteToWideChar(CP_UTF8, 0, ls, n, out, cap - 1);
    out[w > 0 ? w : 0] = 0;
}

static void LastFileLine(const wchar_t* path, wchar_t* out, int cap)
{
    out[0] = 0;
    HANDLE h = CreateFileW(path, GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
                           NULL, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, NULL);
    if (h == INVALID_HANDLE_VALUE) return;
    LARGE_INTEGER sz; sz.QuadPart = 0;
    if (!GetFileSizeEx(h, &sz) || sz.QuadPart <= 0) { CloseHandle(h); return; }
    long long take = sz.QuadPart > 8192 ? 8192 : sz.QuadPart;
    LARGE_INTEGER pos; pos.QuadPart = sz.QuadPart - take;
    char* buf = (char*)HeapAlloc(GetProcessHeap(), 0, (SIZE_T)take + 1);
    if (buf)
    {
        DWORD got = 0;
        if (SetFilePointerEx(h, pos, NULL, FILE_BEGIN) && ReadFile(h, buf, (DWORD)take, &got, NULL) && got > 0)
        {
            buf[got] = 0;
            char* le = buf + got;
            while (le > buf && (le[-1] == '\n' || le[-1] == '\r' || le[-1] == ' ')) le--;
            *le = 0;
            char* ls = le;
            while (ls > buf && ls[-1] != '\n' && ls[-1] != '\r') ls--;
            MultiByteToWideChar(CP_UTF8, 0, ls, -1, out, cap - 1);
            out[cap - 1] = 0;
        }
        HeapFree(GetProcessHeap(), 0, buf);
    }
    CloseHandle(h);
}

static int nm_request_optimize(int argc, wchar_t** argv)
{
    wchar_t root[260] = L"";
    int waitSec = 0, openPanel = 0;
    for (int i = 0; i < argc; i++)
    {
        if (!_wcsicmp(argv[i], L"--wait"))
        {
            waitSec = 15;
            if (i + 1 < argc && argv[i + 1][0] != L'-') waitSec = _wtoi(argv[++i]);
            if (waitSec < 1) waitSec = 15;
        }
        else if (!_wcsicmp(argv[i], L"--open-panel")) openPanel = 1;
        else if (!_wcsicmp(argv[i], L"--root") && i + 1 < argc) wcsncpy_s(root, 260, argv[++i], _TRUNCATE);
        else
        {
            nm_emit(L"用法：nm optimize [--wait [秒]] [--open-panel] [--root 目录]\n");
            return 2;
        }
    }
    if (!root[0])
    {
        GetModuleFileNameW(NULL, root, 260);
        wchar_t* s = wcsrchr(root, L'\\');
        if (s) *s = 0;
    }
    wchar_t exe[520], flag[520], tmp[520], diag[520], logPath[520];
    swprintf_s(exe, 520, L"%s\\NotchMon.exe", root);
    swprintf_s(diag, 520, L"%s\\diag", root);
    swprintf_s(flag, 520, L"%s\\opt_request.flag", diag);
    swprintf_s(tmp, 520, L"%s\\opt_request.tmp", diag);
    swprintf_s(logPath, 520, L"%s\\ui.log", diag);
    if (GetFileAttributesW(exe) == INVALID_FILE_ATTRIBUTES || GetFileAttributesW(diag) == INVALID_FILE_ATTRIBUTES)
    {
        wchar_t m[700];
        swprintf_s(m, 700, L"error: 不是 NotchMon 目录（缺 NotchMon.exe 或 diag\\）：%s\n", root);
        nm_emit(m);
        return 2;
    }
    NmStatus st;
    int have = nm_shm_read(&st);
    if (!have || !st.uiRunning || !nm_fresh(&st, 5000))
    {
        nm_emit(L"error: NotchMon 界面没在运行（状态快照不可读或已过期），请求未写\n");
        return 3;
    }

    // 先记 ui.log 当前长度：--wait 只认这份偏移之后追加的行
    unsigned long long logBefore = 0;
    {
        WIN32_FILE_ATTRIBUTE_DATA a;
        if (GetFileAttributesExW(logPath, GetFileExInfoStandard, &a))
            logBefore = ((unsigned long long)a.nFileSizeHigh << 32) | a.nFileSizeLow;
    }

    char body[64];
    int bl = snprintf(body, sizeof(body), "opt=1\npanel=%d\n", openPanel ? 1 : 0);
    HANDLE f = CreateFileW(tmp, GENERIC_WRITE, 0, NULL, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, NULL);
    if (f == INVALID_HANDLE_VALUE)
    {
        wchar_t m[700];
        swprintf_s(m, 700, L"error: 写不了请求文件 err=%lu：%s\n", GetLastError(), tmp);
        nm_emit(m);
        return 5;
    }
    DWORD wr = 0;
    WriteFile(f, body, (DWORD)bl, &wr, NULL);
    CloseHandle(f);
    if (!MoveFileExW(tmp, flag, MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH))
    {
        wchar_t m[700];
        swprintf_s(m, 700, L"error: 落请求文件失败 err=%lu：%s\n", GetLastError(), flag);
        nm_emit(m);
        return 5;
    }
    {
        wchar_t m[700];
        swprintf_s(m, 700, L"request: diag\\opt_request.flag written (panel=%d, root=%s)\n", openPanel ? 1 : 0, root);
        nm_emit(m);
    }
    if (waitSec <= 0) return 0;

    // --wait：等 ui.log 追加出本次请求的消费行与新的 D3 行
    DWORD t0 = GetTickCount();
    wchar_t consumed[512] = L"", fastline[512] = L"", d3line[512] = L"";
    int gotConsumed = 0, gotD3 = 0;
    while (GetTickCount() - t0 < (DWORD)waitSec * 1000u)
    {
        WIN32_FILE_ATTRIBUTE_DATA a;
        if (GetFileAttributesExW(logPath, GetFileExInfoStandard, &a))
        {
            unsigned long long nowSz = ((unsigned long long)a.nFileSizeHigh << 32) | a.nFileSizeLow;
            if (nowSz > logBefore)
            {
                unsigned long long from = logBefore;
                if (nowSz - from > (1u << 20)) from = nowSz - (1u << 20);
                SIZE_T len = (SIZE_T)(nowSz - from);
                char* buf = (char*)HeapAlloc(GetProcessHeap(), 0, len + 1);
                if (buf)
                {
                    HANDLE h = CreateFileW(logPath, GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
                                           NULL, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, NULL);
                    DWORD got = 0;
                    if (h != INVALID_HANDLE_VALUE)
                    {
                        LARGE_INTEGER pos; pos.QuadPart = (LONGLONG)from;
                        if (SetFilePointerEx(h, pos, NULL, FILE_BEGIN) && ReadFile(h, buf, (DWORD)len, &got, NULL) && got > 0)
                        {
                            buf[got] = 0;
                            const char* c = strstr(buf, "opt request: consumed");
                            if (c) { gotConsumed = 1; LineText(buf, c, consumed, 512); }
                            const char* d = NULL, *p = buf;
                            while ((p = strstr(p, "resp-wire: D3 t_done=")) != NULL) { d = p; p++; }
                            if (d && gotConsumed) { gotD3 = 1; LineText(buf, d, d3line, 512); }
                            const char* fl = NULL; p = buf;
                            while ((p = strstr(p, "fast lane:")) != NULL) { fl = p; p++; }
                            if (fl && gotConsumed) LineText(buf, fl, fastline, 512);
                        }
                        CloseHandle(h);
                    }
                    HeapFree(GetProcessHeap(), 0, buf);
                }
            }
        }
        if (gotD3) break;
        Sleep(100);
    }
    wchar_t out[4096] = L"";
    if (gotD3)
    {
        wchar_t a[1024] = L"", b[1024] = L"";
        wchar_t actPath[520], pairPath[520];
        swprintf_s(actPath, 520, L"%s\\data\\actions.csv", root);
        swprintf_s(pairPath, 520, L"%s\\data\\resp_pairs.csv", root);
        LastFileLine(actPath, a, 1024);
        LastFileLine(pairPath, b, 1024);
        swprintf_s(out, 4096, L"ui.log: %s\nui.log: %s\nui.log: %s\nactions.csv last: %s\nresp_pairs.csv last: %s\n",
                   consumed, fastline[0] ? fastline : L"(no fast lane line)", d3line, a, b);
        nm_emit(out);
        return 0;
    }
    swprintf_s(out, 4096, L"timeout: %ds 内没有看到本次请求的 resp-wire D3 行（consumed=%d，fast=%d）\n",
               waitSec, gotConsumed, fastline[0] ? 1 : 0);
    nm_emit(out);
    if (gotConsumed && fastline[0])
    {
        nm_emit(L"hint: 快车道跑了但 D3 要面板自绘 ack（10 秒窗口）；面板没亮时加 --open-panel\n");
    }
    return 4;
}

// ============================================================================
// whoeats v3 —— 只读诊断「现在谁在吃资源、该关谁」（卡顿归因；2026-12-24 换方向）
//
// 设计（2026-12-24 调研判决后的首选 A：把「清待机」换成「谁在吃」）：
//   1. 纯只读：只调 NtQuerySystemInformation(SystemProcessInformation=5 /
//      SystemPerformanceInformation=2 / SystemMemoryListInformation=80) +
//      GlobalMemoryStatusEx。不写文件、不建窗口、不清内存、
//      不裁工作集、不开进程句柄、不调任何 Set* / Purge* 接口。
//   2. 四维归因：内存（工作集 + 私有提交 + 近窗提交增量）、CPU（单核归一）、
//      进程 IO 增量（读/写 MB/s）、硬缺页增量（进程 HardFaultCount/s + 系统 Pages Read/s）。
//   3. 顶部一句话回答「现在谁在吃、该关谁」；只给建议，不执行任何动作。
//   4. 标签口径：进程优先级 0–5 的待机页 = PDH 的 Standby Cache Normal Priority + Reserve
//      （本机 Win10 19045 实测 Reserve = prio 0–4、Normal = prio 5、Core = prio 6–7），
//      不是「低优先级待机」；cmd5 真正清的 prio 0 用 PageCountByPriority[0] 直读，单独出一行。
//   5. 为什么不用 PDH：本机 PdhAddEnglishCounterW 解析英文计数器名一次要 ~6.7 s，
//      自身开销指标（<1% 单核）根本过不了；内存分桶改走 SystemMemoryListInformation
//      （~16 ms），速率改走 SystemPerformanceInformation 前后差分（单次查询 1–3 ms）。
//      代价是拿不到 % Disk Time / 磁盘队列，磁盘维度用「系统 IO 吞吐 + 系统硬缺页/秒」。
//
// CPU 口径：单核归一。cpu% = Δ(内核+用户时间) / 采样窗口 × 100，1 个逻辑核满载 = 100%，
//   多核满载会超过 100%；“整机占比”= 各进程 cpu% 之和 / 逻辑核数。
// IO / 硬缺页口径：Δ(ReadTransferCount+WriteTransferCount) 与 ΔHardFaultCount ÷ 窗口秒数；
//   采样窗口内才出现的进程记 null/-1（不猜）。取不到的计数器记 -1，不填 0 冒充。
// ============================================================================
#define WE_MAXPROC 1024
#define WE_MAXTOP  20
#define WE_UNKNOWN (-1e9)
#define WE_BUF_INIT (2 * 1024 * 1024)

typedef LONG (NTAPI *WeNtQueryFn)(ULONG, PVOID, ULONG, PULONG);

static WeNtQueryFn WeNtQ(void)
{
    static WeNtQueryFn fn = NULL;
    static int tried = 0;
    if (!tried)
    {
        tried = 1;
        HMODULE nt = GetModuleHandleW(L"ntdll.dll");
        if (nt) fn = reinterpret_cast<WeNtQueryFn>(reinterpret_cast<void*>(GetProcAddress(nt, "NtQuerySystemInformation")));
    }
    return fn;
}

// 固定偏移读（x64 SYSTEM_PROCESS_INFORMATION 布局，与 NotchMon.cpp 的 IdleSnapOnce 同源）：
//   0 NextEntryOffset | 16 HardFaultCount(4) | 32 CreateTime | 40 UserTime | 48 KernelTime
//   56 ImageName.Length(2) / 64 Buffer | 80 UniqueProcessId | 144 WorkingSetSize
//   200 PrivatePageCount（私有提交）| 232 ReadTransferCount | 240 WriteTransferCount
static unsigned long long WeRd64(const unsigned char* b, int off) { unsigned long long v; memcpy(&v, b + off, 8); return v; }
static unsigned WeRd32(const unsigned char* b, int off) { unsigned v; memcpy(&v, b + off, 4); return v; }

typedef struct WeSnap
{
    wchar_t name[48];
    DWORD pid;
    unsigned long long cpu100ns;   // 内核+用户累计（100ns）
    unsigned long long wsB;        // 工作集（字节）
    unsigned long long privB;      // 私有提交（字节）
    unsigned long long ioReadB;    // 累计读字节
    unsigned long long ioWriteB;   // 累计写字节
    unsigned long long hardFaults; // 累计硬缺页数
} WeSnap;

typedef struct WeRow
{
    wchar_t name[48];
    DWORD pid;
    double wsMB, privMB, cpuPct;
    double commitDeltaMB;                    // 近窗私有提交变化（MB）；WE_UNKNOWN=未知
    double ioMBps, ioReadMBps, ioWriteMBps;  // 近窗平均吞吐；-1=未知
    double hfps;                             // 近窗硬缺页/秒；-1=未知
} WeRow;

// 待机分桶：系统一次查询给出零页/空闲/优先级 0–7 的页数（只读、未文档化查询；
// 布局来自本机 Win10 19045 实测 out\v4\lowprio-probe-20261224.txt）。
typedef struct WeMemSys
{
    int ok;
    double standbyNR_MB;   // 优先级 0–5 之和（= Normal+Reserve，按本机实测）
    double prio0_MB;       // 优先级 0（cmd5 真正会清的那一条）
    double freeZero_MB;    // 零页 + 空闲页
    double prioMB[8];
} WeMemSys;

static void WeReadMemSys(WeMemSys* m)
{
    ZeroMemory(m, sizeof(*m));
    m->standbyNR_MB = -1.0; m->prio0_MB = -1.0; m->freeZero_MB = -1.0;
    WeNtQueryFn fn = WeNtQ();
    if (!fn) return;
    ULONG_PTR buf[64]; ZeroMemory(buf, sizeof(buf));
    ULONG ret = 0;
    LONG st = fn(80 /* SystemMemoryListInformation */, buf, (ULONG)sizeof(buf), &ret);
    if (st != 0) return;
    SYSTEM_INFO si; GetSystemInfo(&si);
    double ps = (double)(si.dwPageSize ? si.dwPageSize : 4096u) / 1048576.0;
    // [0]=零页 [1]=空闲 [2]=已修改 [3]=已修改不写 [4]=坏页 [5..12]=PageCountByPriority[0..7]
    m->freeZero_MB = (double)((unsigned long long)buf[0] + (unsigned long long)buf[1]) * ps;
    for (int k = 0; k < 8; k++) m->prioMB[k] = (double)(unsigned long long)buf[5 + k] * ps;
    double sum = 0.0;
    for (int k = 0; k <= 5; k++) sum += m->prioMB[k];
    m->standbyNR_MB = sum;
    m->prio0_MB = m->prioMB[0];
    m->ok = 1;
}

// 系统性能信息（只读前 96 字节，字段按 x64 固定偏移）：
//   8/16 = 累计 IoRead/IoWriteTransferCount（字节）；44/48/52 = Available/Committed/CommitLimit 页数；
//   80 = PageReadCount（累计从盘读入页数）
typedef struct WeSysPerf
{
    int ok;
    unsigned long long ioReadB, ioWriteB;
    unsigned long long pageReadCount;
    unsigned long long availablePages, committedPages, commitLimitPages;
} WeSysPerf;

static void WeReadSysPerf(WeSysPerf* sp)
{
    ZeroMemory(sp, sizeof(*sp));
    WeNtQueryFn fn = WeNtQ();
    if (!fn) return;
    unsigned char buf[1024]; ZeroMemory(buf, sizeof(buf));
    ULONG ret = 0;
    LONG st = fn(2 /* SystemPerformanceInformation */, buf, (ULONG)sizeof(buf), &ret);
    if (st != 0) return;
    sp->ioReadB = WeRd64(buf, 8);
    sp->ioWriteB = WeRd64(buf, 16);
    sp->availablePages = (unsigned long long)WeRd32(buf, 44);
    sp->committedPages = (unsigned long long)WeRd32(buf, 48);
    sp->commitLimitPages = (unsigned long long)WeRd32(buf, 52);
    sp->pageReadCount = (unsigned long long)WeRd32(buf, 80);
    sp->ok = 1;
}

// 一次全表快照：单次 NtQuerySystemInformation(5)，不逐个 OpenProcess（1–3 ms）。
// 打不开的进程不存在这个问题；pid 0（Idle）与无名字的内核进程给占位名。
static unsigned char* g_weBuf = NULL;
static int g_weBufLen = 0;

static int WeGrab(WeSnap* out, int cap)
{
    WeNtQueryFn fn = WeNtQ();
    if (!fn) return 0;
    if (!g_weBuf)
    {
        g_weBufLen = WE_BUF_INIT;
        g_weBuf = (unsigned char*)malloc(g_weBufLen);
        if (!g_weBuf) return 0;
    }
    ULONG need = 0;
    LONG st = 0;
    for (int attempt = 0; attempt < 4; attempt++)
    {
        need = 0;
        st = fn(5 /* SystemProcessInformation */, g_weBuf, (ULONG)g_weBufLen, &need);
        if (st == 0) break;
        // 进程/线程在两次调用之间变多会再次长度不足：多留 25% + 64KB 余量重试，最多 4 次
        if (need <= (ULONG)g_weBufLen || need >= 64u * 1024 * 1024) return 0;
        int want = (int)(need + need / 4 + 65536);
        if (want > 64 * 1024 * 1024) want = 64 * 1024 * 1024;
        unsigned char* nb = (unsigned char*)realloc(g_weBuf, (size_t)want);
        if (!nb) return 0;
        g_weBuf = nb; g_weBufLen = want;
    }
    if (st != 0) return 0;
    int c = 0;
    const unsigned char* p = g_weBuf;
    while (p && c < cap)
    {
        DWORD pid = (DWORD)WeRd64(p, 80);
        out[c].pid = pid;
        out[c].cpu100ns = WeRd64(p, 40) + WeRd64(p, 48);
        out[c].wsB = WeRd64(p, 144);
        out[c].privB = WeRd64(p, 200);
        out[c].hardFaults = (unsigned long long)WeRd32(p, 16);
        out[c].ioReadB = WeRd64(p, 232);
        out[c].ioWriteB = WeRd64(p, 240);
        wchar_t leaf[48] = L"";
        unsigned short nlen = (unsigned short)WeRd32(p, 56);
        unsigned long long nptr = WeRd64(p, 64);
        if (nptr && nlen)
        {
            const wchar_t* full = (const wchar_t*)(size_t)nptr;
            int chars = (int)(nlen / 2); if (chars > 300) chars = 300;
            int start = chars;
            while (start > 0 && full[start - 1] != L'\\' && full[start - 1] != L'/') start--;
            int n = chars - start; if (n > 47) n = 47;
            memcpy(leaf, full + start, (size_t)n * sizeof(wchar_t));
            leaf[n] = 0;
        }
        if (!leaf[0])
        {
            if (pid == 0) wcscpy_s(leaf, 48, L"System Idle Process");
            else swprintf_s(leaf, 48, L"(pid %lu)", (unsigned long)pid);
        }
        wcscpy_s(out[c].name, 48, leaf);
        c++;
        ULONG next = WeRd32(p, 0);
        if (!next) break;
        p += next;
    }
    return c;
}

// 只留 Top N（同值稳定：先到的在前）。key：0=工作集，1=CPU%，2=IO MB/s，3=硬缺页/秒。
static double WeRowKey(const WeRow& r, int key)
{
    if (key == 1) return r.cpuPct;
    if (key == 2) return r.ioMBps;
    if (key == 3) return r.hfps;
    return r.wsMB;
}

static void WePush(WeRow* top, int cap, int* cnt, const WeRow& r, int key)
{
    int pos = *cnt;
    double mine = WeRowKey(r, key);
    if (pos < cap) (*cnt)++;
    else
    {
        if (mine <= WeRowKey(top[cap - 1], key)) return;
        pos = cap - 1;
    }
    while (pos > 0 && WeRowKey(top[pos - 1], key) < mine)
    {
        top[pos] = top[pos - 1];
        pos--;
    }
    top[pos] = r;
}

// 把「该关谁」翻成人话。只给建议，绝不替用户动手。
// 分四类：系统/安全（别结束）、编译/脚本（等它跑完或降优先级）、浏览器（关标签页）、
// 常驻客户端/其它（退出或重启，可能丢未保存内容）。
static const wchar_t* WeAdvise(const wchar_t* name)
{
    wchar_t l[48]; int i = 0;
    for (; i < 47 && name[i]; i++) l[i] = (name[i] >= L'A' && name[i] <= L'Z') ? (wchar_t)(name[i] + 32) : name[i];
    l[i] = 0;
    static const wchar_t* sys[] = {
        L"system", L"registry", L"memory compression", L"smss.exe", L"csrss.exe", L"wininit.exe",
        L"services.exe", L"lsass.exe", L"winlogon.exe", L"svchost.exe", L"dwm.exe", L"explorer.exe",
        L"audiodg.exe", L"msmpeng.exe", L"mpdefendercoreservice.exe", L"nisrv.exe",
        L"securityhealthservice.exe", L"securityhealthsystray.exe", L"searchindexer.exe",
        L"searchhost.exe", L"searchprotocolhost.exe", L"searchfilterhost.exe", L"trustedinstaller.exe",
        L"tiworker.exe", L"wuauclt.exe", L"mousocoreworker.exe", L"runtimebroker.exe",
        L"microsoftedgeupdate.exe", L"msedgeupdate.exe", L"usocoreworker.exe",
        L"shellexperiencehost.exe", L"startmenuexperiencehost.exe", L"spoolsv.exe", L"fontdrvhost.exe",
        L"textinputhost.exe", L"ctfmon.exe", L"system idle process", L"system interrupts", NULL };
    static const wchar_t* dev[] = {
        L"vbcscompiler.exe", L"msbuild.exe", L"cl.exe", L"link.exe", L"cc1plus.exe", L"csc.exe",
        L"crossgen2.exe", L"dotnet.exe", L"grep.exe", L"rg.exe", L"rustc.exe", L"cargo.exe", L"pwsh.exe", L"powershell.exe", L"cmd.exe", L"node.exe",
        L"python.exe", L"python3.exe", L"pythonw.exe", L"code.exe", L"devenv.exe", L"git.exe",
        L"winget.exe", L"make.exe", L"ninja.exe", L"docker.exe", L"wsl.exe", NULL };
    static const wchar_t* browser[] = {
        L"chrome.exe", L"msedge.exe", L"firefox.exe", L"brave.exe", L"opera.exe", L"360chrome.exe", NULL };
    static const wchar_t* chat[] = {
        L"doubao.exe", L"feishu.exe", L"lark.exe", L"wechat.exe", L"weixin.exe", L"qq.exe",
        L"dingtalk.exe", L"ms-teams.exe", L"teams.exe", L"slack.exe", L"telegram.exe", L"zoom.exe",
        L"wps.exe", L"winword.exe", L"excel.exe", L"powerpnt.exe", L"onedrive.exe",
        L"baidunetdisk.exe", L"quark.exe", NULL };
    for (int k = 0; sys[k]; k++) if (!_wcsicmp(l, sys[k]))
        return L"系统/安全进程，别结束；等它跑完（扫描/更新/索引）或把它的计划错开，拿不准就什么都别做";
    for (int k = 0; dev[k]; k++) if (!_wcsicmp(l, dev[k]))
        return L"像是在编译/跑脚本：等它跑完，或在任务管理器里给它开『效率模式』/降优先级，别直接结束";
    for (int k = 0; browser[k]; k++) if (!_wcsicmp(l, browser[k]))
        return L"浏览器：先关不用的标签页/标签组，或对非前台窗口开『效率模式』";
    for (int k = 0; chat[k]; k++) if (!_wcsicmp(l, chat[k]))
        return L"可先退出它（托盘退出/关窗口），或给它开『效率模式』；它在前台时别动它";
    return L"可以关掉或重启它（会丢未保存内容）；拿不准就先别结束，先看它是否在前台";
}

// JSON 字符串转义（只处理引号/反斜杠/换行；进程名与中文建议都走这里）。
static void WeJsonSafe(const wchar_t* in, wchar_t* out, int cap)
{
    int o = 0;
    if (!out || cap <= 0) return;
    for (int i = 0; in && in[i] && o < cap - 2; i++)
    {
        wchar_t c = in[i];
        if (c == L'"' || c == L'\\') { if (o < cap - 3) { out[o++] = L'\\'; out[o++] = c; } }
        else if (c == L'\n' || c == L'\r' || c == L'\t') out[o++] = L' ';
        else out[o++] = c;
    }
    out[o] = 0;
}

static int WeCores(void)
{
    SYSTEM_INFO si; GetSystemInfo(&si);
    return si.dwNumberOfProcessors > 0 ? (int)si.dwNumberOfProcessors : 1;
}

static int nm_whoweats(int argc, wchar_t** argv)
{
    int json = 0, topN = 8, sampleMs = 1000;
    for (int i = 0; i < argc; i++)
    {
        if (!_wcsicmp(argv[i], L"--json")) json = 1;
        else if (!_wcsicmp(argv[i], L"--top") && i + 1 < argc) topN = _wtoi(argv[++i]);
        else if (!_wcsicmp(argv[i], L"--sample-ms") && i + 1 < argc) sampleMs = _wtoi(argv[++i]);
        else
        {
            nm_emit(L"用法：nm whoeats [--json] [--top N] [--sample-ms 毫秒]\n");
            return 2;
        }
    }
    if (topN < 1) topN = 1;
    if (topN > WE_MAXTOP) topN = WE_MAXTOP;
    if (sampleMs < 200) sampleMs = 200;      // 太短测不出 CPU/IO 差分
    if (sampleMs > 5000) sampleMs = 5000;    // 太长就不像“看一眼”了

    // ---- 内存侧：GlobalMemoryStatusEx（总量/可用）+ SystemMemoryListInformation（待机分桶） ----
    // 提交量/提交上限不调 GetPerformanceInfo（忙时要 ~46 ms），改从 SystemPerformanceInformation 读页数换算。
    MEMORYSTATUSEX ms; ZeroMemory(&ms, sizeof(ms)); ms.dwLength = sizeof(ms);
    if (!GlobalMemoryStatusEx(&ms)) { nm_emit(L"error: GlobalMemoryStatusEx failed\n"); return 5; }
    int totalMB = (int)(ms.ullTotalPhys / (1024 * 1024));
    int availMB = (int)(ms.ullAvailPhys / (1024 * 1024));
    WeMemSys mem; WeReadMemSys(&mem);
    double sbLowMB = mem.standbyNR_MB;    // 优先级 0–5，-1=取不到
    double prio0MB = mem.prio0_MB;        // 优先级 0，-1=取不到
    double freeZeroMB = mem.freeZero_MB;  // 零页+空闲页，-1=取不到

    // ---- 采样：系统性能 A → 进程全表 A → 等窗口 → 系统性能 B → 进程全表 B ----
    static WeSnap a[WE_MAXPROC], b[WE_MAXPROC];
    WeSysPerf spA, spB; WeReadSysPerf(&spA);
    unsigned long long t0 = GetTickCount64();
    int na = WeGrab(a, WE_MAXPROC);
    Sleep((DWORD)sampleMs);
    WeReadSysPerf(&spB);
    int nb = WeGrab(b, WE_MAXPROC);
    unsigned long long t1 = GetTickCount64();
    unsigned long long win100ns = (t1 > t0) ? (t1 - t0) * 10000ull : 0;
    double winSec = (t1 > t0) ? (double)(t1 - t0) / 1000.0 : 0.0;
    int cores = WeCores();

    // 系统硬缺页/秒（PageReadCount 差分）与系统 IO 吞吐（IO 管理器字节差分）
    double hfSys = -1.0, sysIoMBps = -1.0;
    if (spA.ok && spB.ok && winSec > 0.0)
    {
        if (spB.pageReadCount >= spA.pageReadCount)
            hfSys = (double)(spB.pageReadCount - spA.pageReadCount) / winSec;
        if (spB.ioReadB >= spA.ioReadB && spB.ioWriteB >= spA.ioWriteB)
            sysIoMBps = (double)((spB.ioReadB - spA.ioReadB) + (spB.ioWriteB - spA.ioWriteB)) / 1048576.0 / winSec;
    }

    // 提交量 / 提交上限 / 提交百分比（来自 SystemPerformanceInformation 的页数）
    int commitMB = -1, commitLimitMB = -1, commitPct = -1;
    if (spB.ok && spB.commitLimitPages > 0)
    {
        SYSTEM_INFO psi; GetSystemInfo(&psi);
        unsigned long long ps = psi.dwPageSize ? (unsigned long long)psi.dwPageSize : 4096ull;
        commitMB      = (int)(spB.committedPages * ps / 1048576ull);
        commitLimitMB = (int)(spB.commitLimitPages * ps / 1048576ull);
        commitPct     = (int)(spB.committedPages * 100ull / spB.commitLimitPages);
    }

    // ---- 差分 + 四张榜 ----
    static WeRow byWs[WE_MAXTOP], byCpu[WE_MAXTOP], byIo[WE_MAXTOP], byHf[WE_MAXTOP];
    int nWs = 0, nCpu = 0, nIo = 0, nHf = 0;
    double sumPct = 0.0, topWsSumMB = 0.0;
    int uproc = 0;
    WeRow topDelta; ZeroMemory(&topDelta, sizeof(topDelta));
    topDelta.commitDeltaMB = WE_UNKNOWN;
    for (int i = 0; i < nb; i++)
    {
        const WeSnap& s2 = b[i];
        int j = -1;
        for (int k = 0; k < na; k++) if (a[k].pid == s2.pid) { j = k; break; }
        WeRow r; ZeroMemory(&r, sizeof(r));
        wcscpy_s(r.name, 48, s2.name);
        r.pid = s2.pid;
        r.wsMB = (double)s2.wsB / 1048576.0;
        r.privMB = (double)s2.privB / 1048576.0;
        r.cpuPct = -1.0;                       // 采样窗口内才出现的进程：算不出占比，标 -1
        r.commitDeltaMB = WE_UNKNOWN;
        r.ioMBps = r.ioReadMBps = r.ioWriteMBps = -1.0;
        r.hfps = -1.0;
        if (j >= 0 && win100ns > 0 && s2.cpu100ns >= a[j].cpu100ns)
            r.cpuPct = (double)(s2.cpu100ns - a[j].cpu100ns) * 100.0 / (double)win100ns;
        if (j >= 0)
            r.commitDeltaMB = ((double)s2.privB - (double)a[j].privB) / 1048576.0;   // 可为负
        if (j >= 0 && winSec > 0.0 && s2.ioReadB >= a[j].ioReadB && s2.ioWriteB >= a[j].ioWriteB)
        {
            r.ioReadMBps  = (double)(s2.ioReadB - a[j].ioReadB) / 1048576.0 / winSec;
            r.ioWriteMBps = (double)(s2.ioWriteB - a[j].ioWriteB) / 1048576.0 / winSec;
            r.ioMBps = r.ioReadMBps + r.ioWriteMBps;
        }
        if (j >= 0 && winSec > 0.0 && s2.hardFaults >= a[j].hardFaults)
            r.hfps = (double)(s2.hardFaults - a[j].hardFaults) / winSec;
        uproc++;
        if (r.cpuPct > 0) sumPct += r.cpuPct;
        WePush(byWs, topN, &nWs, r, 0);
        if (r.cpuPct >= 0) WePush(byCpu, topN, &nCpu, r, 1);
        if (r.ioMBps > 0.0) WePush(byIo, topN, &nIo, r, 2);
        if (r.hfps > 0.0) WePush(byHf, topN, &nHf, r, 3);
        if (r.commitDeltaMB > topDelta.commitDeltaMB) topDelta = r;
    }
    for (int i = 0; i < nWs; i++) topWsSumMB += byWs[i].wsMB;

    // ---- 判据 / 一句话「谁在吃、该关谁」（只给建议，不做动作） ----
    double machinePct = cores > 0 ? sumPct / (double)cores : sumPct;
    int memTight = (availMB < 1200) || (commitPct >= 85 && commitPct > 0);
    int cpuBusy = (machinePct >= 85.0);
    int hfRawHigh = (hfSys >= 2000.0);
    // 只看硬缺页会误报：单次读盘突发（更新/杀软/预读）可达 1–2 万/s 而系统 IO 才十几 MB/s。
    // 磁盘压力要两条同时成立：硬缺页 ≥2000/s，且有旁证（系统 IO ≥20 MB/s 或单一进程硬缺页 ≥50/s）。
    int diskHigh = hfRawHigh && (sysIoMBps < 0.0 || sysIoMBps >= 20.0 || (nHf > 0 && byHf[0].hfps >= 50.0));
    int cpuHot = (nCpu > 0 && byCpu[0].cpuPct >= 40.0);
    int ioHot = (nIo > 0 && byIo[0].ioMBps >= 5.0);
    int hfHot = (nHf > 0 && byHf[0].hfps >= 50.0);
    double deltaHotMB = 64.0 * (winSec > 0.0 ? winSec : 1.0);

    wchar_t gist[1024] = L"";
    wchar_t advice[512] = L"";
    wchar_t why[1024] = L"";
    const wchar_t* code = L"no_pressure";
    const wchar_t* level = L"ok";
    const wchar_t* dim = L"none";
    wchar_t culpritName[48] = L"";
    DWORD culpritPid = 0;
    double culpritValue = 0.0;
    const wchar_t* culpritMetric = L"";

    wchar_t ioStr[32], hfStr[32];
    if (sysIoMBps >= 0.0) swprintf_s(ioStr, 32, L"%.1f MB/s", sysIoMBps); else wcscpy_s(ioStr, 32, L"n/a");
    if (hfSys >= 0.0) swprintf_s(hfStr, 32, L"%.0f/s", hfSys); else wcscpy_s(hfStr, 32, L"n/a");

    // CPU 榜前 3 名（≥25% 单核才点名），给「一句话」用
    wchar_t cpus[256] = L"";
    {
        int cn = 0;
        for (int k = 0; k < nCpu && cn < 3; k++)
        {
            if (byCpu[k].cpuPct < 25.0) break;
            wchar_t one[96];
            swprintf_s(one, 96, L"%ls %.0f%%", byCpu[k].name, byCpu[k].cpuPct);
            if (cn) wcscat_s(cpus, 256, L"、");
            wcscat_s(cpus, 256, one);
            cn++;
        }
    }

    if (cpuBusy && nCpu > 0 && byCpu[0].cpuPct >= 40.0)
    {
        code = L"cpu_pressure"; level = L"high"; dim = L"cpu";
        wcscpy_s(culpritName, 48, byCpu[0].name); culpritPid = byCpu[0].pid;
        culpritMetric = L"cpu_pct_single_core"; culpritValue = byCpu[0].cpuPct;
        wcscpy_s(advice, 512, WeAdvise(byCpu[0].name));
        if (cpus[0])
            swprintf_s(gist, 1024, L"CPU 整机 %.0f%% 被多进程吃满（单核：%ls）→ 先处理 %ls：%ls",
                       machinePct, cpus, byCpu[0].name, advice);
        else
            swprintf_s(gist, 1024, L"CPU 被 %ls 吃满（单核 %.0f%%、整机 %.0f%%）→ 先处理它：%ls",
                       byCpu[0].name, byCpu[0].cpuPct, machinePct, advice);
    }
    else if (cpuBusy)
    {
        code = L"cpu_pressure"; level = L"high"; dim = L"cpu";
        swprintf_s(gist, 1024, L"CPU 整机 %.0f%% 被多个进程摊满（最高 %ls %.0f%%）→ 关掉不用的程序；别清内存",
                   machinePct, nCpu > 0 ? byCpu[0].name : L"?", nCpu > 0 ? byCpu[0].cpuPct : 0.0);
        wcscpy_s(advice, 512, L"CPU 被多个进程摊满：按上面 CPU 榜逐个关不用的程序");
    }
    else if (memTight)
    {
        code = L"mem_pressure"; level = L"high"; dim = L"mem";
        const WeRow* c = (nWs > 0) ? &byWs[0] : NULL;
        if (c)
        {
            wcscpy_s(culpritName, 48, c->name); culpritPid = c->pid;
            culpritMetric = L"ws_mb"; culpritValue = c->wsMB;
            wcscpy_s(advice, 512, WeAdvise(c->name));
            if (topDelta.commitDeltaMB >= deltaHotMB && topDelta.pid != c->pid)
                swprintf_s(gist, 1024, L"内存紧（可用 %d MB / 提交 %d%%）：%ls 占得最多（工作集 %.0f MB、提交 %.0f MB），但近 %.1f s 涨得最快的是 %ls（%+.0f MB）→ %ls",
                           availMB, commitPct, c->name, c->wsMB, c->privMB, winSec,
                           topDelta.name, topDelta.commitDeltaMB, advice);
            else
                swprintf_s(gist, 1024, L"内存紧（可用 %d MB / 提交 %d%%）：%ls 占得最多（工作集 %.0f MB、提交 %.0f MB，近 %.1f s %+.0f MB）→ %ls",
                           availMB, commitPct, c->name, c->wsMB, c->privMB, winSec, c->commitDeltaMB, advice);
        }
        else
        {
            swprintf_s(gist, 1024, L"内存紧（可用 %d MB / 提交 %d%%），但进程榜取不到 → 先关不用的程序 / 查泄漏，别清内存", availMB, commitPct);
            wcscpy_s(advice, 512, L"内存紧：关不用的程序，长期紧张考虑加内存");
        }
    }
    else if (diskHigh)
    {
        code = L"disk_pressure"; level = L"high"; dim = L"disk";
        if (nHf > 0 && byHf[0].hfps >= 50.0)
        {
            wcscpy_s(culpritName, 48, byHf[0].name); culpritPid = byHf[0].pid;
            culpritMetric = L"hard_faults_per_sec"; culpritValue = byHf[0].hfps;
            wcscpy_s(advice, 512, WeAdvise(byHf[0].name));
            swprintf_s(gist, 1024, L"硬缺页 %ls（系统在从磁盘往回读页）、系统 IO %ls：%ls 触发了 %.0f/s（还在读写 %.1f MB/s）→ %ls",
                       hfStr, ioStr, byHf[0].name, byHf[0].hfps, byHf[0].ioMBps < 0 ? 0.0 : byHf[0].ioMBps, advice);
        }
        else if (nIo > 0 && byIo[0].ioMBps >= 1.0)
        {
            wcscpy_s(culpritName, 48, byIo[0].name); culpritPid = byIo[0].pid;
            culpritMetric = L"io_mbps"; culpritValue = byIo[0].ioMBps;
            wcscpy_s(advice, 512, WeAdvise(byIo[0].name));
            swprintf_s(gist, 1024, L"硬缺页 %ls、系统 IO %ls：读写最多的是 %ls（%.1f MB/s）→ %ls",
                       hfStr, ioStr, byIo[0].name, byIo[0].ioMBps, advice);
        }
        else
        {
            swprintf_s(gist, 1024, L"硬缺页 %ls、系统 IO %ls，但归因不到单一进程（多为系统/杀软/更新在读盘）→ 先等它跑完，别清内存",
                       hfStr, ioStr);
            wcscpy_s(advice, 512, L"硬缺页高：先看是谁在扫描/更新，等它跑完；别清内存");
        }
    }
    else if (cpuHot)
    {
        code = L"cpu_single_core"; level = L"mild"; dim = L"cpu";
        wcscpy_s(culpritName, 48, byCpu[0].name); culpritPid = byCpu[0].pid;
        culpritMetric = L"cpu_pct_single_core"; culpritValue = byCpu[0].cpuPct;
        wcscpy_s(advice, 512, WeAdvise(byCpu[0].name));
        if (nWs > 0 && byWs[0].wsMB >= 300.0 && byWs[0].pid != byCpu[0].pid)
            swprintf_s(gist, 1024, L"整机未到压力线（CPU %.0f%%、内存不紧、硬缺页 %ls），但 %ls 占了单核 %.0f%%；内存最大是 %ls（%.0f MB）→ %ls",
                       machinePct, hfStr, byCpu[0].name, byCpu[0].cpuPct, byWs[0].name, byWs[0].wsMB, advice);
        else
            swprintf_s(gist, 1024, L"整机未到压力线（CPU %.0f%%、内存不紧、硬缺页 %ls），但 %ls 占了单核 %.0f%% → %ls",
                       machinePct, hfStr, byCpu[0].name, byCpu[0].cpuPct, advice);
    }
    else if (ioHot)
    {
        code = L"io_active"; level = L"mild"; dim = L"io";
        wcscpy_s(culpritName, 48, byIo[0].name); culpritPid = byIo[0].pid;
        culpritMetric = L"io_mbps"; culpritValue = byIo[0].ioMBps;
        wcscpy_s(advice, 512, WeAdvise(byIo[0].name));
        swprintf_s(gist, 1024, L"整机未到压力线；%ls 在读写磁盘 %.1f MB/s（读 %.1f / 写 %.1f）→ %ls",
                   byIo[0].name, byIo[0].ioMBps, byIo[0].ioReadMBps, byIo[0].ioWriteMBps, advice);
    }
    else if (hfHot)
    {
        code = L"hf_active"; level = L"mild"; dim = L"disk";
        wcscpy_s(culpritName, 48, byHf[0].name); culpritPid = byHf[0].pid;
        culpritMetric = L"hard_faults_per_sec"; culpritValue = byHf[0].hfps;
        wcscpy_s(advice, 512, WeAdvise(byHf[0].name));
        swprintf_s(gist, 1024, L"整机不忙；硬缺页 %.0f/s 里 %ls 占了 %.0f/s → %ls",
                   hfSys, byHf[0].name, byHf[0].hfps, advice);
    }
    else if (hfRawHigh)
    {
        code = L"hf_burst"; level = L"mild"; dim = L"disk";
        swprintf_s(gist, 1024, L"硬缺页 %ls 但系统 IO 仅 %ls、也没有单一进程硬缺页 → 只是瞬时读盘（预读/扫描/更新），不算磁盘压力；真卡就隔几秒再采一次",
                   hfStr, ioStr);
        wcscpy_s(advice, 512, L"硬缺页瞬时高但系统 IO 不高：多半是预读/扫描，先不用动");
    }
    else
    {
        code = L"no_pressure"; level = L"ok"; dim = L"none";
        swprintf_s(gist, 1024, L"现在没人猛吃（CPU 整机 %.0f%%、内存不紧（可用 %d MB / 提交 %d%%）、硬缺页 %ls、系统 IO %ls）→ 不用清内存；卡的话记下这一刻再看",
                   machinePct, availMB, commitPct, hfStr, ioStr);
        wcscpy_s(advice, 512, L"现在没人猛吃：不用关谁，也不用清内存");
    }

    // [判据] 一行：把四个维度是否过线写清（阈值可调，文档同步）
    swprintf_s(why, 1024,
               L"%ls；CPU 整机 %.0f%%（≥85%% 为忙 → %ls）；硬缺页 %ls（≥2000 且系统 IO≥20 MB/s 才算磁盘压力 → %ls）；系统 IO %ls；待机缓存是正常缓存、已计入可用 → 不提供『清内存』建议",
               memTight ? L"内存紧（可用<1200 MB 或 提交≥85%）" : L"内存不紧（可用≥1200 MB 且 提交<85%）",
               machinePct, cpuBusy ? L"忙" : L"不忙", hfStr, diskHigh ? L"磁盘压力" : L"未到压力", ioStr);

    SYSTEMTIME st; GetLocalTime(&st);
    int usedMB = totalMB - availMB;

    wchar_t gistJ[1536], adviceJ[768], culpritJ[96];
    WeJsonSafe(gist, gistJ, 1536);
    WeJsonSafe(advice, adviceJ, 768);
    WeJsonSafe(culpritName, culpritJ, 96);

    if (json)
    {
        static wchar_t buf[28672]; int n = 0;
#define JAPP(...) do { int _r = _snwprintf_s(buf + n, (sizeof(buf) / sizeof(wchar_t)) - (size_t)n, _TRUNCATE, __VA_ARGS__); if (_r > 0) n += _r; if (n > (int)(sizeof(buf) / sizeof(wchar_t)) - 2) n = (int)(sizeof(buf) / sizeof(wchar_t)) - 2; } while (0)
        JAPP(L"{\"ok\":true,\"tool\":\"nm whoeats\",\"schema\":3,\"version\":\"%s\",\"read_only\":true,", NM_VER_STR);
        JAPP(L"\"t\":\"%04d-%02d-%02d %02d:%02d:%02d\",\"sample_ms\":%d,\"cores\":%d,\"procs\":%d,",
             st.wYear, st.wMonth, st.wDay, st.wHour, st.wMinute, st.wSecond, (int)(t1 - t0), cores, uproc);
        JAPP(L"\"mem\":{\"total_mb\":%d,\"avail_mb\":%d,\"used_mb\":%d,\"standby_normal_reserve_mb\":%.1f,"
             L"\"standby_prio0_mb\":%.1f,\"free_zero_mb\":%.1f,\"commit_mb\":%d,\"commit_limit_mb\":%d,\"commit_pct\":%d},",
             totalMB, availMB, usedMB, sbLowMB, prio0MB, freeZeroMB, commitMB, commitLimitMB, commitPct);
        JAPP(L"\"cpu\":{\"machine_pct\":%.1f,\"sum_pct\":%.1f},\"hard_faults_per_sec\":%.0f,\"sys_io_mbps\":%.2f,",
             machinePct, sumPct, hfSys, sysIoMBps);
        JAPP(L"\"verdict\":{\"code\":\"%s\",\"level\":\"%s\",\"mem_tight\":%d,\"cpu_busy\":%d,\"hf_high\":%d,"
             L"\"culprit\":{\"dim\":\"%s\",\"name\":\"%ls\",\"pid\":%lu,\"metric\":\"%ls\",\"value\":%.2f},"
             L"\"gist\":\"%ls\",\"advice\":\"%ls\"},",
             code, level, memTight, cpuBusy, diskHigh, dim, culpritJ, (unsigned long)culpritPid,
             culpritMetric, culpritValue, gistJ, adviceJ);

#define WEROW(r, i) do { \
            wchar_t _nj[96], _cd[24], _cpu[24], _io[24], _ior[24], _iow[24], _hf[24]; \
            WeJsonSafe((r).name, _nj, 96); \
            if ((r).commitDeltaMB <= WE_UNKNOWN / 2) wcscpy_s(_cd, 24, L"null"); else swprintf_s(_cd, 24, L"%.1f", (r).commitDeltaMB); \
            if ((r).cpuPct < 0) wcscpy_s(_cpu, 24, L"null"); else swprintf_s(_cpu, 24, L"%.1f", (r).cpuPct); \
            if ((r).ioMBps < 0) wcscpy_s(_io, 24, L"null"); else swprintf_s(_io, 24, L"%.2f", (r).ioMBps); \
            if ((r).ioReadMBps < 0) wcscpy_s(_ior, 24, L"null"); else swprintf_s(_ior, 24, L"%.2f", (r).ioReadMBps); \
            if ((r).ioWriteMBps < 0) wcscpy_s(_iow, 24, L"null"); else swprintf_s(_iow, 24, L"%.2f", (r).ioWriteMBps); \
            if ((r).hfps < 0) wcscpy_s(_hf, 24, L"null"); else swprintf_s(_hf, 24, L"%.0f", (r).hfps); \
            JAPP(L"%s{\"rank\":%d,\"name\":\"%ls\",\"pid\":%lu,\"ws_mb\":%.1f,\"priv_mb\":%.1f," \
                 L"\"commit_delta_mb\":%ls,\"cpu_pct\":%ls,\"io_mbps\":%ls,\"io_read_mbps\":%ls,\"io_write_mbps\":%ls,\"hfps\":%ls}", \
                 (i) ? L"," : L"", (i) + 1, _nj, (unsigned long)(r).pid, (r).wsMB, (r).privMB, \
                 _cd, _cpu, _io, _ior, _iow, _hf); \
        } while (0)

        JAPP(L"\"by_ws\":["); for (int i = 0; i < nWs; i++) WEROW(byWs[i], i); JAPP(L"],");
        JAPP(L"\"by_cpu\":["); for (int i = 0; i < nCpu; i++) WEROW(byCpu[i], i); JAPP(L"],");
        JAPP(L"\"by_io\":["); for (int i = 0; i < nIo; i++) WEROW(byIo[i], i); JAPP(L"],");
        JAPP(L"\"by_hf\":["); for (int i = 0; i < nHf; i++) WEROW(byHf[i], i); JAPP(L"]}\n");
#undef WEROW
#undef JAPP
        nm_emit(buf);
        return 0;
    }

    // ---- 文本版（给人看） ----
    {
        wchar_t m[1400];
        swprintf_s(m, 1400,
            L"=== nm whoeats —— 只读诊断（不做任何清理） %04d-%02d-%02d %02d:%02d:%02d  v%s ===\n",
            st.wYear, st.wMonth, st.wDay, st.wHour, st.wMinute, st.wSecond, NM_VER_STR);
        nm_emit(m);
        swprintf_s(m, 1400, L"[一句话] %ls\n", gist);
        nm_emit(m);

        wchar_t sb[48], pri0[32], fz[32];
        if (sbLowMB >= 0.0) swprintf_s(sb, 48, L"%.0f MB", sbLowMB); else wcscpy_s(sb, 48, L"n/a");
        if (prio0MB >= 0.0) swprintf_s(pri0, 32, L"%.1f MB", prio0MB); else wcscpy_s(pri0, 32, L"n/a");
        if (freeZeroMB >= 0.0) swprintf_s(fz, 32, L"%.0f MB", freeZeroMB); else wcscpy_s(fz, 32, L"n/a");
        swprintf_s(m, 1400,
            L"[系统] 总 %.2f GB · 可用 %d MB · 待机（Normal+Reserve，优先级 0–5）%ls · 待机 prio0 直读 %ls · 空闲零页 %ls · 提交 %d/%d MB (%d%%) · 硬缺页 %ls · 系统 IO %ls · 已用 %d MB\n",
            totalMB / 1024.0, availMB, sb, pri0, fz, commitMB, commitLimitMB, commitPct, hfStr, ioStr, usedMB);
        nm_emit(m);
        swprintf_s(m, 1400, L"[判据] %ls\n", why);
        nm_emit(m);
        swprintf_s(m, 1400, L"[CPU ] 各进程合计 %.1f%% ÷ %d 核 = 整机 %.1f%%（采样窗口 %d ms）\n",
                   sumPct, cores, machinePct, (int)(t1 - t0));
        nm_emit(m);

        nm_emit(L"按工作集（WS）—— 谁真占着物理内存（含近窗私有提交变化）\n");
        nm_emit(L"   #  进程                                    pid      工作集      私有提交     近窗提交Δ\n");
        for (int i = 0; i < nWs; i++)
        {
            wchar_t d[32];
            if (byWs[i].commitDeltaMB <= WE_UNKNOWN / 2) wcscpy_s(d, 32, L"n/a");
            else swprintf_s(d, 32, L"%+.1f MB", byWs[i].commitDeltaMB);
            swprintf_s(m, 1400, L"  %2d  %-38ls %7lu %8.1f MB  %8.1f MB  %10ls\n",
                       i + 1, byWs[i].name, (unsigned long)byWs[i].pid, byWs[i].wsMB, byWs[i].privMB, d);
            nm_emit(m);
        }
        swprintf_s(m, 1400, L"  小计 Top %d = %.2f GB（占已用 %d MB 的 %d%%）\n",
                   nWs, topWsSumMB / 1024.0, usedMB,
                   usedMB > 0 ? (int)(topWsSumMB * 100.0 / (double)usedMB + 0.5) : 0);
        nm_emit(m);

        nm_emit(L"按 CPU% —— 谁在占处理器（单核归一：1 核满载=100%）\n");
        nm_emit(L"   #  进程                                    pid        CPU%    整机占比\n");
        for (int i = 0; i < nCpu; i++)
        {
            swprintf_s(m, 1400, L"  %2d  %-38ls %7lu %9.1f%% %9.1f%%\n",
                       i + 1, byCpu[i].name, (unsigned long)byCpu[i].pid, byCpu[i].cpuPct,
                       cores > 0 ? byCpu[i].cpuPct / (double)cores : byCpu[i].cpuPct);
            nm_emit(m);
        }

        nm_emit(L"按 IO —— 谁在读写磁盘（采样窗口内平均，MB/s）\n");
        nm_emit(L"   #  进程                                    pid     合计MB/s        读        写   硬缺页/s\n");
        for (int i = 0; i < nIo; i++)
        {
            swprintf_s(m, 1400, L"  %2d  %-38ls %7lu %10.2f %10.2f %10.2f %8.0f\n",
                       i + 1, byIo[i].name, (unsigned long)byIo[i].pid, byIo[i].ioMBps, byIo[i].ioReadMBps, byIo[i].ioWriteMBps,
                       byIo[i].hfps < 0 ? 0.0 : byIo[i].hfps);
            nm_emit(m);
        }
        if (nIo == 0) nm_emit(L"  （采样窗口内没有进程产生 IO 增量）\n");

        nm_emit(L"按硬缺页 —— 谁在把页从磁盘往回读（HardFaultCount 增量/秒）\n");
        nm_emit(L"   #  进程                                    pid    硬缺页/s      工作集\n");
        for (int i = 0; i < nHf; i++)
        {
            swprintf_s(m, 1400, L"  %2d  %-38ls %7lu %9.0f %8.1f MB\n",
                       i + 1, byHf[i].name, (unsigned long)byHf[i].pid, byHf[i].hfps, byHf[i].wsMB);
            nm_emit(m);
        }
        if (nHf == 0) nm_emit(L"  （采样窗口内没有进程产生硬缺页）\n");

        nm_emit(L"[口径] 工作集=已在物理内存里的页（含可被回收的）；私有提交=进程独占的提交量；\n"
                L"       CPU=Δ(内核+用户时间)÷窗口，单核满载=100%，多核合计可超 100%；\n"
                L"       IO=Δ(读+写字节)÷窗口秒数；硬缺页=ΔHardFaultCount÷窗口秒数（系统行=ΔPageReadCount÷窗口秒数）；\n"
                L"       数据全部来自 NtQuerySystemInformation(SystemProcessInformation=5 / SystemPerformanceInformation=2 /\n"
                L"       SystemMemoryListInformation=80) + GlobalMemoryStatusEx，不用 PDH（英文计数器解析太慢）。\n"
                L"[只读] 不清内存、不裁工作集、不开进程句柄、不写文件、不建窗口、不改任何设置。\n");
    }
    return 0;
}
int wmain(int argc, wchar_t** argv)
{
    if (argc > 1 && (!_wcsicmp(argv[1], L"whoeats") || !_wcsicmp(argv[1], L"we")))
        return nm_whoweats(argc - 2, argv + 2);
    if (argc > 1 && (!_wcsicmp(argv[1], L"optimize") || !_wcsicmp(argv[1], L"opt")))
        return nm_request_optimize(argc - 2, argv + 2);
    wchar_t args[256] = L"";
    int i0 = 1;
    if (argc > 1 && (!_wcsicmp(argv[1], L"status") || !_wcsicmp(argv[1], L"st"))) i0 = 2;
    else if (argc > 1 && argv[1][0] != L'-')
    {
        nm_emit(L"用法：nm status [--json] | nm whoeats [--json] [--top N] [--sample-ms 毫秒]\n"
                L"      nm optimize [--wait [秒]] [--open-panel] [--root 目录]\n");
        return 2;
    }
    for (int i = i0; i < argc; i++)
    {
        wcscat_s(args, 256, argv[i]);
        wcscat_s(args, 256, L" ");
    }
    return nm_run_cli(args);
}