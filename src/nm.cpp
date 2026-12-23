// nm.exe —— NotchMon 状态取数口（控制台子系统，供人和 AI 直接调用）
// 用法：
//   nm status [--json]
//   nm whoeats [--json] [--top N] [--sample-ms 毫秒]
//   nm optimize [--wait [秒]] [--open-panel] [--root 目录]
// 说明：status 优先读界面进程写好的快照（与条上数字完全一致）；界面没跑就现采，温度读不到写 none，不猜。
//       whoeats 是只读诊断：内存紧不紧 + 谁在吃内存 / CPU，两份排行 + 一句判据结论；不调用任何清理动作。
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
// whoeats —— 只读诊断「到底谁在吃内存 / CPU」（R9 产品化，替代一次性脚本 who-eats.ps1）
//
// 为什么要它：“按判据不清待机”这个结论本身不解决用户的疑问——用户真正想知道的是
//   “那到底是谁在占”。所以产品必须能回答两件事：内存紧不紧（要不要清），谁在吃（清了也白清的话）。
//
// 硬约束（改了会破安全边界，别随手改）：
//   1. 纯只读：只调 GlobalMemoryStatusEx / GetPerformanceInfo / EnumProcesses+GetProcessTimes /
//      GetProcessMemoryInfo / PDH 计数器。不清任何内存、不裁工作集、不写任何文件、不建任何窗口。
//   2. 结论口径必须与产品闸门一致：可用 <1200 MB 或 提交 ≥85% 才算“紧”，低优先级待机 ≥300 MB 才算“有料”，
//      CPU 忙（整机 ≥85%）时不清待机。三处数字都来自同一条 GetPerformanceInfo/GlobalMemoryStatusEx。
//   3. 读不到就写不到（-1 / null），不猜、不填 0 冒充。
//
// CPU 口径：单核归一。cpu% = Δ(内核+用户时间) / 采样窗口 × 100，1 个逻辑核满载 = 100%，
//   多核满载会超过 100%；“整机占比”= 各进程 cpu% 之和 / 逻辑核数。
//   （旧脚本 who-eats.ps1 用的是整机归一，同一个进程在两个工具里会差一个核数因子，别混着比。）
// ============================================================================
#include <pdh.h>
#include <pdhmsg.h>

#define WE_MAXPROC 1024
#define WE_MAXTOP  20

typedef struct WeSnap
{
    DWORD pid;
    unsigned long long cpu100ns;   // 内核+用户累计（100ns）
    unsigned long long wsB;        // 工作集（字节）
    unsigned long long privB;      // 私有提交（字节）
} WeSnap;

typedef struct WeRow
{
    wchar_t name[48];
    DWORD pid;
    double wsMB, privMB, cpuPct;
} WeRow;

static int WeCores(void)
{
    SYSTEM_INFO si; GetSystemInfo(&si);
    return si.dwNumberOfProcessors > 0 ? (int)si.dwNumberOfProcessors : 1;
}

static unsigned long long WeFt(const FILETIME* f)
{
    return ((unsigned long long)f->dwHighDateTime << 32) | f->dwLowDateTime;
}

// 进程叶名：QueryFullProcessImageNameW 只要 PROCESS_QUERY_LIMITED_INFORMATION，
// 对系统进程和提权进程都不必开 PROCESS_VM_READ，权限面最小。
static void WeLeafName(HANDLE h, DWORD pid, wchar_t* out, int cap)
{
    wchar_t full[520] = L"";
    DWORD n = 520;
    if (h && QueryFullProcessImageNameW(h, 0, full, &n) && n > 0)
    {
        const wchar_t* leaf = full;
        for (const wchar_t* p = full; *p; p++) if (*p == L'\\' || *p == L'/') leaf = p + 1;
        wcsncpy_s(out, cap, leaf, _TRUNCATE);
        return;
    }
    swprintf_s(out, cap, L"(pid %lu)", (unsigned long)pid);
}

// 一次快照：pid + 累计 CPU 时间 + 工作集 + 私有提交。打不开的进程直接跳过（不是错误）。
static int WeGrab(WeSnap* out, int cap)
{
    DWORD pids[4096];
    DWORD need = 0;
    if (!EnumProcesses(pids, sizeof(pids), &need)) return 0;
    int n = (int)(need / sizeof(DWORD));
    if (n > 4096) n = 4096;
    int c = 0;
    for (int i = 0; i < n && c < cap; i++)
    {
        if (!pids[i]) continue;
        HANDLE h = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pids[i]);
        if (!h) continue;
        FILETIME ct, et, kt, ut;
        PROCESS_MEMORY_COUNTERS_EX pmc;
        ZeroMemory(&pmc, sizeof(pmc));
        if (GetProcessTimes(h, &ct, &et, &kt, &ut) &&
            GetProcessMemoryInfo(h, (PROCESS_MEMORY_COUNTERS*)&pmc, sizeof(pmc)))
        {
            out[c].pid = pids[i];
            out[c].cpu100ns = WeFt(&kt) + WeFt(&ut);
            out[c].wsB = pmc.WorkingSetSize;
            out[c].privB = pmc.PrivateUsage;
            c++;
        }
        CloseHandle(h);
    }
    return c;
}

// 只留 Top N（同值稳定：先到的在前）。两张榜各排一次。
static void WePush(WeRow* top, int cap, int* cnt, const WeRow& r, int byCpu)
{
    int pos = *cnt;
    if (pos < cap) (*cnt)++;
    else
    {
        double worst = byCpu ? top[cap - 1].cpuPct : top[cap - 1].wsMB;
        double mine = byCpu ? r.cpuPct : r.wsMB;
        if (mine <= worst) return;
        pos = cap - 1;
    }
    while (pos > 0)
    {
        double prev = byCpu ? top[pos - 1].cpuPct : top[pos - 1].wsMB;
        double mine = byCpu ? r.cpuPct : r.wsMB;
        if (prev >= mine) break;
        top[pos] = top[pos - 1];
        pos--;
    }
    top[pos] = r;
}

// PDH 四路只读计数器：低优先级待机（Normal+Reserve）、空闲零页、硬缺页速率。
// 独立查询、独立句柄，不碰界面进程的 s_sbq；取不到一律 -1。
typedef struct WePdh
{
    PDH_HQUERY q;
    PDH_HCOUNTER sbN, sbR, fz, pin;
    int ok;
} WePdh;

static void WePdhOpen(WePdh* p)
{
    ZeroMemory(p, sizeof(*p));
    if (PdhOpenQueryW(NULL, 0, &p->q) != ERROR_SUCCESS) { p->q = NULL; return; }
    int got = 0;
    if (PdhAddEnglishCounterW(p->q, L"\\Memory\\Standby Cache Normal Priority Bytes", 0, &p->sbN) == ERROR_SUCCESS) got++;
    if (PdhAddEnglishCounterW(p->q, L"\\Memory\\Standby Cache Reserve Bytes", 0, &p->sbR) == ERROR_SUCCESS) got++;
    if (PdhAddEnglishCounterW(p->q, L"\\Memory\\Free & Zero Page List Bytes", 0, &p->fz) == ERROR_SUCCESS) got++;
    if (PdhAddEnglishCounterW(p->q, L"\\Memory\\Pages Input/sec", 0, &p->pin) == ERROR_SUCCESS) got++;
    if (got < 4) { PdhCloseQuery(p->q); p->q = NULL; return; }
    if (PdhCollectQueryData(p->q) != ERROR_SUCCESS) { PdhCloseQuery(p->q); p->q = NULL; return; }
    p->ok = 1;   // 第一次收集只为给速率计数器立基线
}

static int WePdhMB(PDH_HCOUNTER c)
{
    PDH_FMT_COUNTERVALUE v;
    ZeroMemory(&v, sizeof(v));
    if (PdhGetFormattedCounterValue(c, PDH_FMT_LARGE, NULL, &v) != ERROR_SUCCESS) return -1;
    if (v.CStatus != PDH_CSTATUS_VALID_DATA && v.CStatus != PDH_CSTATUS_NEW_DATA) return -1;
    if (v.largeValue < 0) return -1;
    return (int)((unsigned long long)v.largeValue / (1024ull * 1024ull));
}

static void WePdhClose(WePdh* p)
{
    if (p->q) PdhCloseQuery(p->q);
    p->q = NULL;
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
    if (sampleMs < 200) sampleMs = 200;      // 太短测不出 CPU 差分
    if (sampleMs > 5000) sampleMs = 5000;    // 太长就不像“看一眼”了

    // ---- 内存侧：与产品闸门同源（GlobalMemoryStatusEx / GetPerformanceInfo） ----
    MEMORYSTATUSEX ms; ZeroMemory(&ms, sizeof(ms)); ms.dwLength = sizeof(ms);
    if (!GlobalMemoryStatusEx(&ms)) { nm_emit(L"error: GlobalMemoryStatusEx failed\n"); return 5; }
    PERFORMANCE_INFORMATION pi; ZeroMemory(&pi, sizeof(pi));
    int havePi = GetPerformanceInfo(&pi, sizeof(pi)) ? 1 : 0;
    int totalMB = (int)(ms.ullTotalPhys / (1024 * 1024));
    int availMB = (int)(ms.ullAvailPhys / (1024 * 1024));
    int commitMB = -1, commitLimitMB = -1, commitPct = -1;
    if (havePi)
    {
        unsigned long long ps = pi.PageSize ? pi.PageSize : 4096ull;
        commitMB      = (int)((unsigned long long)pi.CommitTotal * ps / (1024ull * 1024ull));
        commitLimitMB = (int)((unsigned long long)pi.CommitLimit * ps / (1024ull * 1024ull));
        if (pi.CommitLimit) commitPct = (int)((unsigned long long)pi.CommitTotal * 100ull / (unsigned long long)pi.CommitLimit);
    }

    // ---- 采样：PDH 立基线 → 快照 A → 等窗口 → 快照 B → PDH 收速率 ----
    WePdh pdh; WePdhOpen(&pdh);
    static WeSnap a[WE_MAXPROC], b[WE_MAXPROC];
    unsigned long long t0 = GetTickCount64();
    int na = WeGrab(a, WE_MAXPROC);
    Sleep((DWORD)sampleMs);
    int nb = WeGrab(b, WE_MAXPROC);
    unsigned long long t1 = GetTickCount64();

    int sbLowMB = -1, freeZeroMB = -1, pagesIn = -1;
    if (pdh.ok)
    {
        if (PdhCollectQueryData(pdh.q) == ERROR_SUCCESS)
        {
            int n1 = WePdhMB(pdh.sbN), n2 = WePdhMB(pdh.sbR);
            if (n1 >= 0 && n2 >= 0) sbLowMB = n1 + n2;
            freeZeroMB = WePdhMB(pdh.fz);
            PDH_FMT_COUNTERVALUE v; ZeroMemory(&v, sizeof(v));
            if (PdhGetFormattedCounterValue(pdh.pin, PDH_FMT_LARGE | PDH_FMT_NOSCALE, NULL, &v) == ERROR_SUCCESS &&
                (v.CStatus == PDH_CSTATUS_VALID_DATA || v.CStatus == PDH_CSTATUS_NEW_DATA) && v.largeValue >= 0)
                pagesIn = (int)v.largeValue;
        }
        WePdhClose(&pdh);
    }
    unsigned long long win100ns = (t1 > t0) ? (t1 - t0) * 10000ull : 0;
    int cores = WeCores();

    // ---- 差分 + 命名 + 两张榜 ----
    static WeRow byWs[WE_MAXTOP], byCpu[WE_MAXTOP];
    int nWs = 0, nCpu = 0;
    double sumPct = 0.0, topWsSumMB = 0.0;
    int uproc = 0;
    for (int i = 0; i < nb; i++)
    {
        const WeSnap& s2 = b[i];
        int j = -1;
        for (int k = 0; k < na; k++) if (a[k].pid == s2.pid) { j = k; break; }
        WeRow r; ZeroMemory(&r, sizeof(r));
        r.pid = s2.pid;
        r.wsMB = (double)s2.wsB / 1048576.0;
        r.privMB = (double)s2.privB / 1048576.0;
        r.cpuPct = -1.0;                       // 采样窗口内才出现的进程：算不出占比，标 -1
        if (j >= 0 && win100ns > 0 && s2.cpu100ns >= a[j].cpu100ns)
            r.cpuPct = (double)(s2.cpu100ns - a[j].cpu100ns) * 100.0 / (double)win100ns;
        {
            HANDLE h = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, s2.pid);
            WeLeafName(h, s2.pid, r.name, 48);
            if (h) CloseHandle(h);
        }
        uproc++;
        if (r.cpuPct > 0) sumPct += r.cpuPct;
        WePush(byWs, topN, &nWs, r, 0);
        if (r.cpuPct >= 0) WePush(byCpu, topN, &nCpu, r, 1);
    }
    for (int i = 0; i < nWs; i++) topWsSumMB += byWs[i].wsMB;

    // ---- 判据结论：与产品闸门一字对齐 ----
    int memTight = (availMB < 1200) || (commitPct >= 85 && commitPct > 0);
    int sbHasMaterial = (sbLowMB >= 300);
    double machinePct = cores > 0 ? sumPct / (double)cores : sumPct;
    int cpuBusy = (machinePct >= 85.0);
    const wchar_t* why = L"";
    const wchar_t* code = L"";
    if (memTight && sbHasMaterial && !cpuBusy)      { why = L"内存紧且有料、CPU 不忙 → 按 R9 判据这一轮该清低优先级待机"; code = L"tight_actionable"; }
    else if (memTight && sbHasMaterial && cpuBusy)  { why = L"内存紧、有料，但 CPU 忙 → 只清待机要等 CPU 静下来（急用走收工作集）"; code = L"tight_cpu_busy"; }
    else if (memTight && !sbHasMaterial)            { why = L"内存紧，但低优先级待机不足 300 MB → 没料可清，清不到东西"; code = L"tight_no_material"; }
    else if (!memTight)                             { why = L"内存不紧（可用≥1200 MB 且 提交<85%）→ 不清待机；下面看谁在吃"; code = L"no_pressure"; }
    else                                            { why = L"判据不满足 → 不清"; code = L"not_satisfied"; }

    SYSTEMTIME st; GetLocalTime(&st);
    int usedMB = totalMB - availMB;

    if (json)
    {
        wchar_t buf[8192]; int n = 0;
#define JAPP(...) do { int _r = _snwprintf_s(buf + n, (sizeof(buf) / sizeof(wchar_t)) - (size_t)n, _TRUNCATE, __VA_ARGS__); if (_r > 0) n += _r; if (n > (int)(sizeof(buf) / sizeof(wchar_t)) - 2) n = (int)(sizeof(buf) / sizeof(wchar_t)) - 2; } while (0)
        unsigned long long wsm = (unsigned long long)(topWsSumMB / 1048576.0 * 100 + 0.5);
        JAPP(L"{\"ok\":true,\"tool\":\"nm whoeats\",\"version\":\"%s\",\"read_only\":true,", NM_VER_STR);
        JAPP(L"\"t\":\"%04d-%02d-%02d %02d:%02d:%02d\",\"sample_ms\":%d,\"cores\":%d,\"procs\":%d,",
             st.wYear, st.wMonth, st.wDay, st.wHour, st.wMinute, st.wSecond, (int)(t1 - t0), cores, uproc);
        JAPP(L"\"mem\":{\"total_mb\":%d,\"avail_mb\":%d,\"used_mb\":%d,\"standby_low_mb\":%d,"
             L"\"free_zero_mb\":%d,\"commit_mb\":%d,\"commit_limit_mb\":%d,\"commit_pct\":%d},",
             totalMB, availMB, usedMB, sbLowMB, freeZeroMB, commitMB, commitLimitMB, commitPct);
        JAPP(L"\"cpu\":{\"machine_pct\":%.1f,\"sum_pct\":%.1f},\"pages_in_per_sec\":%d,", machinePct, sumPct, pagesIn);
        JAPP(L"\"verdict\":{\"code\":\"%s\",\"mem_tight\":%d,\"sb_low_ge_300\":%d,\"cpu_busy\":%d,\"act_purge_now\":%d,\"why\":\"%s\"},",
             code, memTight, sbHasMaterial, cpuBusy, (memTight && sbHasMaterial && !cpuBusy) ? 1 : 0, why);
        (void)wsm;
        JAPP(L"\"by_ws\":[");
        for (int i = 0; i < nWs; i++)
        {
            JAPP(L"%s{\"rank\":%d,\"name\":\"%ls\",\"pid\":%lu,\"ws_mb\":%.1f,\"priv_mb\":%.1f,\"cpu_pct\":%.1f}",
                 i ? L"," : L"", i + 1, byWs[i].name, (unsigned long)byWs[i].pid,
                 byWs[i].wsMB, byWs[i].privMB, byWs[i].cpuPct);
        }
        JAPP(L"],\"by_cpu\":[");
        for (int i = 0; i < nCpu; i++)
        {
            JAPP(L"%s{\"rank\":%d,\"name\":\"%ls\",\"pid\":%lu,\"ws_mb\":%.1f,\"priv_mb\":%.1f,\"cpu_pct\":%.1f}",
                 i ? L"," : L"", i + 1, byCpu[i].name, (unsigned long)byCpu[i].pid,
                 byCpu[i].wsMB, byCpu[i].privMB, byCpu[i].cpuPct);
        }
        JAPP(L"]}\n");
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
        swprintf_s(m, 1400,
            L"[系统] 总 %.2f GB · 可用 %d MB · 低优先级待机 %d MB · 空闲零页 %d MB · 提交 %d/%d MB (%d%%) · 硬缺页 %d/s · 已用 %d MB\n",
            totalMB / 1024.0, availMB, sbLowMB, freeZeroMB, commitMB, commitLimitMB, commitPct, pagesIn, usedMB);
        nm_emit(m);
        swprintf_s(m, 1400, L"[判据] %ls\n", why);
        nm_emit(m);
        swprintf_s(m, 1400, L"[CPU ] 各进程合计 %.1f%% ÷ %d 核 = 整机 %.1f%%（采样窗口 %d ms）\n",
                   sumPct, cores, machinePct, (int)(t1 - t0));
        nm_emit(m);
        nm_emit(L"按工作集（WS）—— 谁真占着物理内存\n");
        nm_emit(L"   #  进程                                    pid      工作集      私有提交\n");
        for (int i = 0; i < nWs; i++)
        {
            swprintf_s(m, 1400, L"  %2d  %-38ls %7lu %8.1f MB  %8.1f MB\n",
                       i + 1, byWs[i].name, (unsigned long)byWs[i].pid, byWs[i].wsMB, byWs[i].privMB);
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
        nm_emit(L"[口径] 工作集=已在物理内存里的页（含可被回收的）；私有提交=进程独占的提交量；\n"
                L"       CPU=Δ(内核+用户时间)÷窗口，单核满载=100%，多核合计可超 100%。\n"
                L"[只读] 仅读 GlobalMemoryStatusEx / GetPerformanceInfo / 进程时间与内存计数 / PDH 计数器；\n"
                L"       不清内存、不裁工作集、不写文件、不建窗口、不改任何设置。\n");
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