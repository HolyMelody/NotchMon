// nm_diag.h —— 只读四维卡顿归因（内存 / CPU / 进程 IO / 硬缺页）
// 与 nm.cpp 的 whoeats v3 同一套取数与判据；NotchMon.exe 点「优化」药丸时直接调用，
// 不启子进程、不弹控制台、不写文件。极简版：Top 2–3、采样 2 秒。
#ifndef NM_DIAG_H
#define NM_DIAG_H

#include <windows.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <math.h>

namespace nmdiag {

#define DIAG_MAXPROC 1024
#define DIAG_TOPCAP 4
#define DIAG_UNKNOWN (-1e9)
#define DIAG_BUF_INIT (2 * 1024 * 1024)

typedef LONG (NTAPI *NtQueryFn)(ULONG, PVOID, ULONG, PULONG);

static NtQueryFn NtQ(void)
{
    static NtQueryFn fn = NULL;
    static int tried = 0;
    if (!tried)
    {
        tried = 1;
        HMODULE nt = GetModuleHandleW(L"ntdll.dll");
        if (nt) fn = reinterpret_cast<NtQueryFn>(reinterpret_cast<void*>(GetProcAddress(nt, "NtQuerySystemInformation")));
    }
    return fn;
}

static unsigned long long Rd64(const unsigned char* b, int off) { unsigned long long v; memcpy(&v, b + off, 8); return v; }
static unsigned Rd32(const unsigned char* b, int off) { unsigned v; memcpy(&v, b + off, 4); return v; }

struct Snap
{
    wchar_t name[48];
    DWORD pid;
    unsigned long long cpu100ns, wsB, privB, ioReadB, ioWriteB, hardFaults;
};

struct Row
{
    wchar_t name[48];
    DWORD pid;
    double wsMB, privMB, cpuPct, commitDeltaMB, ioMBps, hfps;
};

struct Result
{
    int ok;
    SYSTEMTIME st;
    int sampleMs, cores, procs;
    int totalMB, availMB, usedMB, commitMB, commitLimitMB, commitPct;
    double standbyNRMB, prio0MB, freeZeroMB, hfSys, sysIoMBps, machinePct, sumPct;
    wchar_t code[32], level[16], gist[1024], advice[512], culprit[48], culpritMetric[32];
    DWORD culpritPid;
    double culpritValue;
    int culpritSys;
    Row ws[DIAG_TOPCAP], cpu[DIAG_TOPCAP], io[DIAG_TOPCAP], hf[DIAG_TOPCAP];
    int nws, ncpu, nio, nhf;
};

struct MemSys { int ok; double standbyNR_MB, prio0_MB, freeZero_MB, prioMB[8]; };

static void ReadMemSys(MemSys* m)
{
    ZeroMemory(m, sizeof(*m));
    m->standbyNR_MB = m->prio0_MB = m->freeZero_MB = -1.0;
    NtQueryFn fn = NtQ();
    if (!fn) return;
    ULONG_PTR buf[64]; ZeroMemory(buf, sizeof(buf));
    ULONG ret = 0;
    if (fn(80, buf, (ULONG)sizeof(buf), &ret) != 0) return;
    SYSTEM_INFO si; GetSystemInfo(&si);
    double ps = (double)(si.dwPageSize ? si.dwPageSize : 4096u) / 1048576.0;
    m->freeZero_MB = (double)((unsigned long long)buf[0] + (unsigned long long)buf[1]) * ps;
    for (int k = 0; k < 8; k++) m->prioMB[k] = (double)(unsigned long long)buf[5 + k] * ps;
    double sum = 0.0;
    for (int k = 0; k <= 5; k++) sum += m->prioMB[k];
    m->standbyNR_MB = sum;
    m->prio0_MB = m->prioMB[0];
    m->ok = 1;
}

struct SysPerf
{
    int ok;
    unsigned long long ioReadB, ioWriteB, pageReadCount;
    unsigned long long availablePages, committedPages, commitLimitPages;
};

static void ReadSysPerf(SysPerf* sp)
{
    ZeroMemory(sp, sizeof(*sp));
    NtQueryFn fn = NtQ();
    if (!fn) return;
    unsigned char buf[1024]; ZeroMemory(buf, sizeof(buf));
    ULONG ret = 0;
    if (fn(2, buf, (ULONG)sizeof(buf), &ret) != 0) return;
    sp->ioReadB = Rd64(buf, 8);
    sp->ioWriteB = Rd64(buf, 16);
    sp->availablePages = (unsigned long long)Rd32(buf, 44);
    sp->committedPages = (unsigned long long)Rd32(buf, 48);
    sp->commitLimitPages = (unsigned long long)Rd32(buf, 52);
    sp->pageReadCount = (unsigned long long)Rd32(buf, 80);
    sp->ok = 1;
}

static unsigned char* g_buf = NULL;
static int g_bufLen = 0;
static SRWLOCK g_grabLock = SRWLOCK_INIT;

static int GrabRaw(Snap* out, int cap)
{
    NtQueryFn fn = NtQ();
    if (!fn) return 0;
    if (!g_buf)
    {
        g_bufLen = DIAG_BUF_INIT;
        g_buf = (unsigned char*)malloc(g_bufLen);
        if (!g_buf) return 0;
    }
    ULONG need = 0;
    LONG st = 0;
    for (int attempt = 0; attempt < 4; attempt++)
    {
        need = 0;
        st = fn(5, g_buf, (ULONG)g_bufLen, &need);
        if (st == 0) break;
        if (need <= (ULONG)g_bufLen || need >= 64u * 1024 * 1024) return 0;
        int want = (int)(need + need / 4 + 65536);
        if (want > 64 * 1024 * 1024) want = 64 * 1024 * 1024;
        unsigned char* nb = (unsigned char*)realloc(g_buf, (size_t)want);
        if (!nb) return 0;
        g_buf = nb; g_bufLen = want;
    }
    if (st != 0) return 0;
    int c = 0;
    const unsigned char* p = g_buf;
    while (p && c < cap)
    {
        DWORD pid = (DWORD)Rd64(p, 80);
        out[c].pid = pid;
        out[c].cpu100ns = Rd64(p, 40) + Rd64(p, 48);
        out[c].wsB = Rd64(p, 144);
        out[c].privB = Rd64(p, 200);
        out[c].hardFaults = (unsigned long long)Rd32(p, 16);
        out[c].ioReadB = Rd64(p, 232);
        out[c].ioWriteB = Rd64(p, 240);
        wchar_t leaf[48] = L"";
        unsigned short nlen = (unsigned short)Rd32(p, 56);
        unsigned long long nptr = Rd64(p, 64);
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
        ULONG next = Rd32(p, 0);
        if (!next) break;
        p += next;
    }
    return c;
}

// 线程安全包装：采样线程与 1 Hz 雷达（压力时才取一次）共用同一块 g_buf
static int Grab(Snap* out, int cap)
{
    AcquireSRWLockExclusive(&g_grabLock);
    int n = GrabRaw(out, cap);
    ReleaseSRWLockExclusive(&g_grabLock);
    return n;
}

// 只读压力雷达用：单次快照找工作集最大的进程（不 Sleep、不写盘，只在雷达激活/每 60s 调一次）
static bool QuickTopWs(wchar_t* out, int cap, double* wsMB)
{
    static Snap s[DIAG_MAXPROC];
    int n = Grab(s, DIAG_MAXPROC);
    if (n <= 0) return false;
    int best = -1;
    unsigned long long bw = 0;
    for (int i = 0; i < n; i++)
    {
        if (s[i].pid == 0) continue;
        if (s[i].wsB > bw) { bw = s[i].wsB; best = i; }
    }
    if (best < 0 || bw < 32ull * 1024 * 1024) return false;
    if (out && cap > 0) wcsncpy_s(out, (size_t)cap, s[best].name, _TRUNCATE);
    if (wsMB) *wsMB = (double)bw / 1048576.0;
    return true;
}

static double RowKey(const Row& r, int key)
{
    if (key == 1) return r.cpuPct;
    if (key == 2) return r.ioMBps;
    if (key == 3) return r.hfps;
    return r.wsMB;
}

static void Push(Row* top, int cap, int* cnt, const Row& r, int key)
{
    int pos = *cnt;
    double mine = RowKey(r, key);
    if (pos < cap) (*cnt)++;
    else
    {
        if (mine <= RowKey(top[cap - 1], key)) return;
        pos = cap - 1;
    }
    while (pos > 0 && RowKey(top[pos - 1], key) < mine)
    {
        top[pos] = top[pos - 1];
        pos--;
    }
    top[pos] = r;
}

static int IsSystemName(const wchar_t* name)
{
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
    for (int k = 0; sys[k]; k++) if (!_wcsicmp(name, sys[k])) return 1;
    return 0;
}

static const wchar_t* Advise(const wchar_t* name)
{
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
    for (int k = 0; sys[k]; k++) if (!_wcsicmp(name, sys[k]))
        return L"系统/安全进程，别结束；等它跑完（扫描/更新/索引）或把它的计划错开，拿不准就什么都别做";
    for (int k = 0; dev[k]; k++) if (!_wcsicmp(name, dev[k]))
        return L"像是在编译/跑脚本：等它跑完，或在任务管理器里给它开『效率模式』/降优先级，别直接结束";
    for (int k = 0; browser[k]; k++) if (!_wcsicmp(name, browser[k]))
        return L"浏览器：先关不用的标签页/标签组，或对非前台窗口开『效率模式』";
    for (int k = 0; chat[k]; k++) if (!_wcsicmp(name, chat[k]))
        return L"可先退出它（托盘退出/关窗口），或给它开『效率模式』；它在前台时别动它";
    return L"可以关掉或重启它（会丢未保存内容）；拿不准就先别结束，先看它是否在前台";
}

// 采样一次并给出判据。sampleMs 建议 2000；topN = 2（卡片每榜两行）。
static bool Sample(Result* out, int sampleMs, int topN)
{
    if (!out) return false;
    ZeroMemory(out, sizeof(*out));
    if (topN < 1) topN = 1;
    if (topN > DIAG_TOPCAP) topN = DIAG_TOPCAP;
    if (sampleMs < 200) sampleMs = 200;
    if (sampleMs > 5000) sampleMs = 5000;

    MEMORYSTATUSEX ms; ZeroMemory(&ms, sizeof(ms)); ms.dwLength = sizeof(ms);
    if (!GlobalMemoryStatusEx(&ms)) return false;
    int totalMB = (int)(ms.ullTotalPhys / (1024 * 1024));
    int availMB = (int)(ms.ullAvailPhys / (1024 * 1024));
    MemSys mem; ReadMemSys(&mem);

    static Snap a[DIAG_MAXPROC], b[DIAG_MAXPROC];
    SysPerf spA, spB; ReadSysPerf(&spA);
    unsigned long long t0 = GetTickCount64();
    int na = Grab(a, DIAG_MAXPROC);
    Sleep((DWORD)sampleMs);
    ReadSysPerf(&spB);
    int nb = Grab(b, DIAG_MAXPROC);
    unsigned long long t1 = GetTickCount64();
    unsigned long long win100ns = (t1 > t0) ? (t1 - t0) * 10000ull : 0;
    double winSec = (t1 > t0) ? (double)(t1 - t0) / 1000.0 : 0.0;
    SYSTEM_INFO si; GetSystemInfo(&si);
    int cores = si.dwNumberOfProcessors > 0 ? (int)si.dwNumberOfProcessors : 1;

    double hfSys = -1.0, sysIoMBps = -1.0;
    if (spA.ok && spB.ok && winSec > 0.0)
    {
        if (spB.pageReadCount >= spA.pageReadCount)
            hfSys = (double)(spB.pageReadCount - spA.pageReadCount) / winSec;
        if (spB.ioReadB >= spA.ioReadB && spB.ioWriteB >= spA.ioWriteB)
            sysIoMBps = (double)((spB.ioReadB - spA.ioReadB) + (spB.ioWriteB - spA.ioWriteB)) / 1048576.0 / winSec;
    }

    int commitMB = -1, commitLimitMB = -1, commitPct = -1;
    if (spB.ok && spB.commitLimitPages > 0)
    {
        unsigned long long ps = si.dwPageSize ? (unsigned long long)si.dwPageSize : 4096ull;
        commitMB = (int)(spB.committedPages * ps / 1048576ull);
        commitLimitMB = (int)(spB.commitLimitPages * ps / 1048576ull);
        commitPct = (int)(spB.committedPages * 100ull / spB.commitLimitPages);
    }

    Row byWs[DIAG_TOPCAP], byCpu[DIAG_TOPCAP], byIo[DIAG_TOPCAP], byHf[DIAG_TOPCAP];
    ZeroMemory(byWs, sizeof(byWs)); ZeroMemory(byCpu, sizeof(byCpu));
    ZeroMemory(byIo, sizeof(byIo)); ZeroMemory(byHf, sizeof(byHf));
    int nWs = 0, nCpu = 0, nIo = 0, nHf = 0, uproc = 0;
    double sumPct = 0.0;
    Row topDelta; ZeroMemory(&topDelta, sizeof(topDelta)); topDelta.commitDeltaMB = DIAG_UNKNOWN;
    for (int i = 0; i < nb; i++)
    {
        const Snap& s2 = b[i];
        int j = -1;
        for (int k = 0; k < na; k++) if (a[k].pid == s2.pid) { j = k; break; }
        Row r; ZeroMemory(&r, sizeof(r));
        wcscpy_s(r.name, 48, s2.name);
        r.pid = s2.pid;
        r.wsMB = (double)s2.wsB / 1048576.0;
        r.privMB = (double)s2.privB / 1048576.0;
        r.cpuPct = -1.0;
        r.commitDeltaMB = DIAG_UNKNOWN;
        r.ioMBps = -1.0;
        r.hfps = -1.0;
        if (j >= 0 && win100ns > 0 && s2.cpu100ns >= a[j].cpu100ns)
            r.cpuPct = (double)(s2.cpu100ns - a[j].cpu100ns) * 100.0 / (double)win100ns;
        if (j >= 0) r.commitDeltaMB = ((double)s2.privB - (double)a[j].privB) / 1048576.0;
        if (j >= 0 && winSec > 0.0 && s2.ioReadB >= a[j].ioReadB && s2.ioWriteB >= a[j].ioWriteB)
            r.ioMBps = (double)((s2.ioReadB - a[j].ioReadB) + (s2.ioWriteB - a[j].ioWriteB)) / 1048576.0 / winSec;
        if (j >= 0 && winSec > 0.0 && s2.hardFaults >= a[j].hardFaults)
            r.hfps = (double)(s2.hardFaults - a[j].hardFaults) / winSec;
        uproc++;
        if (r.cpuPct > 0) sumPct += r.cpuPct;
        Push(byWs, topN, &nWs, r, 0);
        if (r.cpuPct >= 0) Push(byCpu, topN, &nCpu, r, 1);
        if (r.ioMBps > 0.0) Push(byIo, topN, &nIo, r, 2);
        if (r.hfps > 0.0) Push(byHf, topN, &nHf, r, 3);
        if (r.commitDeltaMB > topDelta.commitDeltaMB) topDelta = r;
    }

    double machinePct = cores > 0 ? sumPct / (double)cores : sumPct;
    int memTight = (availMB < 1200) || (commitPct >= 85 && commitPct > 0);
    int cpuBusy = (machinePct >= 85.0);
    int hfRawHigh = (hfSys >= 2000.0);
    int diskHigh = hfRawHigh && (sysIoMBps < 0.0 || sysIoMBps >= 20.0 || (nHf > 0 && byHf[0].hfps >= 50.0));
    int cpuHot = (nCpu > 0 && byCpu[0].cpuPct >= 40.0);
    int ioHot = (nIo > 0 && byIo[0].ioMBps >= 5.0);
    int hfHot = (nHf > 0 && byHf[0].hfps >= 50.0);
    double deltaHotMB = 64.0 * (winSec > 0.0 ? winSec : 1.0);

    out->ok = 1;
    GetLocalTime(&out->st);
    out->sampleMs = (int)(t1 - t0);
    out->cores = cores;
    out->procs = uproc;
    out->totalMB = totalMB; out->availMB = availMB; out->usedMB = totalMB - availMB;
    out->commitMB = commitMB; out->commitLimitMB = commitLimitMB; out->commitPct = commitPct;
    out->standbyNRMB = mem.standbyNR_MB; out->prio0MB = mem.prio0_MB; out->freeZeroMB = mem.freeZero_MB;
    out->hfSys = hfSys; out->sysIoMBps = sysIoMBps;
    out->machinePct = machinePct; out->sumPct = sumPct;
    out->nws = nWs; out->ncpu = nCpu; out->nio = nIo; out->nhf = nHf;
    for (int i = 0; i < nWs && i < DIAG_TOPCAP; i++) out->ws[i] = byWs[i];
    for (int i = 0; i < nCpu && i < DIAG_TOPCAP; i++) out->cpu[i] = byCpu[i];
    for (int i = 0; i < nIo && i < DIAG_TOPCAP; i++) out->io[i] = byIo[i];
    for (int i = 0; i < nHf && i < DIAG_TOPCAP; i++) out->hf[i] = byHf[i];

    wchar_t gist[1024] = L"", advice[512] = L"";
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
        wcscpy_s(advice, 512, Advise(byCpu[0].name));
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
        const Row* c = (nWs > 0) ? &byWs[0] : NULL;
        if (c)
        {
            wcscpy_s(culpritName, 48, c->name); culpritPid = c->pid;
            culpritMetric = L"ws_mb"; culpritValue = c->wsMB;
            wcscpy_s(advice, 512, Advise(c->name));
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
            wcscpy_s(advice, 512, Advise(byHf[0].name));
            swprintf_s(gist, 1024, L"硬缺页 %ls（系统在从磁盘往回读页）、系统 IO %ls：%ls 触发了 %.0f/s（还在读写 %.1f MB/s）→ %ls",
                       hfStr, ioStr, byHf[0].name, byHf[0].hfps, byHf[0].ioMBps < 0 ? 0.0 : byHf[0].ioMBps, advice);
        }
        else if (nIo > 0 && byIo[0].ioMBps >= 1.0)
        {
            wcscpy_s(culpritName, 48, byIo[0].name); culpritPid = byIo[0].pid;
            culpritMetric = L"io_mbps"; culpritValue = byIo[0].ioMBps;
            wcscpy_s(advice, 512, Advise(byIo[0].name));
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
        wcscpy_s(advice, 512, Advise(byCpu[0].name));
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
        wcscpy_s(advice, 512, Advise(byIo[0].name));
        swprintf_s(gist, 1024, L"整机未到压力线；%ls 在读写磁盘 %.1f MB/s → %ls",
                   byIo[0].name, byIo[0].ioMBps, advice);
    }
    else if (hfHot)
    {
        code = L"hf_active"; level = L"mild"; dim = L"disk";
        wcscpy_s(culpritName, 48, byHf[0].name); culpritPid = byHf[0].pid;
        culpritMetric = L"hard_faults_per_sec"; culpritValue = byHf[0].hfps;
        wcscpy_s(advice, 512, Advise(byHf[0].name));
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

    wcscpy_s(out->code, 32, code);
    wcscpy_s(out->level, 16, level);
    wcscpy_s(out->gist, 1024, gist);
    wcscpy_s(out->advice, 512, advice);
    wcscpy_s(out->culprit, 48, culpritName);
    wcscpy_s(out->culpritMetric, 32, culpritMetric);
    out->culpritPid = culpritPid;
    out->culpritValue = culpritValue;
    out->culpritSys = culpritName[0] ? IsSystemName(culpritName) : 0;
    (void)dim;
    return true;
}

} // namespace nmdiag

#endif // NM_DIAG_H