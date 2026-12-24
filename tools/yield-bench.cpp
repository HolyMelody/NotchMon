// Option B 受控微基准：后台让路（BELOW_NORMAL + EcoQoS）对「正常优先级探测线程」响应的影响。
// 只使用自己 spawn 的 dummy 子进程（CREATE_NO_WINDOW），不动前台/系统/音频进程；结束全部回收。
// 用法：yield-bench.exe --pairs 10 --reps 30 --hogs 8 --out out.json
// 设计：ABBA × 10 对；A = hogs NORMAL（基线），B = hogs BELOW_NORMAL + EcoQoS(EXECUTION_SPEED)。
//       主进程/探测线程始终保持 NORMAL，不提升自身优先级、不改系统电源计划。
#define _WIN32_WINNT 0x0A00
#include <windows.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <vector>
#include <algorithm>
#include <string>

static volatile LONG g_stopHog = 0;

static int HogMain(DWORD parentPid)
{
    HANDLE parent = OpenProcess(SYNCHRONIZE, FALSE, parentPid);
    if (!parent) return 1;
    unsigned long long x = 88172645463325252ull;
    while (!g_stopHog)
    {
        for (int i = 0; i < 2000000; i++) x = x * 6364136223846793005ull + 1442695040888963407ull;
        if (WaitForSingleObject(parent, 0) == WAIT_OBJECT_0) break;
    }
    if (x == 0x123456789abcdef0ull) printf("never\n");
    CloseHandle(parent);
    return 0;
}

static double NowMs(void)
{
    static LARGE_INTEGER freq = {};
    if (!freq.QuadPart) QueryPerformanceFrequency(&freq);
    LARGE_INTEGER t; QueryPerformanceCounter(&t);
    return (double)t.QuadPart * 1000.0 / (double)freq.QuadPart;
}

static int SetHogMode(HANDLE h, int eco)
{
    if (!SetPriorityClass(h, eco ? BELOW_NORMAL_PRIORITY_CLASS : NORMAL_PRIORITY_CLASS)) return 0;
    PROCESS_POWER_THROTTLING_STATE st;
    memset(&st, 0, sizeof(st));
    st.Version = PROCESS_POWER_THROTTLING_CURRENT_VERSION;
    st.ControlMask = PROCESS_POWER_THROTTLING_EXECUTION_SPEED;
    st.StateMask = eco ? PROCESS_POWER_THROTTLING_EXECUTION_SPEED : 0;
    BOOL ok = SetProcessInformation(h, ProcessPowerThrottling, &st, sizeof(st));
    (void)ok; // 老系统可能不支持 EcoQoS；优先级设置仍算成功；返回值单独记录
    return ok ? 1 : 2;
}

struct Trial
{
    int pair;
    const char* label; // A1/B1/B2/A2
    int eco;
    double wakeMean, wakeMed, wakeP95, workMean, workMed;
    DWORD prio;
    int apiOk;
};

struct Summary
{
    int pairs;
    double aWakeMean, bWakeMean, wakeImpPct;
    double aWorkMean, bWorkMean, workImpPct;
    double wakeMedGainMs, workMedGainMs;
    int wakeBetterPairs, workBetterPairs;
};

static double Median(std::vector<double> v)
{
    if (v.empty()) return 0;
    std::sort(v.begin(), v.end());
    size_t n = v.size();
    return (n & 1) ? v[n / 2] : (v[n / 2 - 1] + v[n / 2]) / 2.0;
}

static double P95(std::vector<double> v)
{
    if (v.empty()) return 0;
    std::sort(v.begin(), v.end());
    size_t idx = (size_t)((v.size() - 1) * 0.95 + 0.5);
    if (idx >= v.size()) idx = v.size() - 1;
    return v[idx];
}

static Trial RunTrial(int pair, const char* label, int eco, std::vector<HANDLE>& hogs, int reps)
{
    Trial tr; tr.pair = pair; tr.label = label; tr.eco = eco; tr.apiOk = 1; tr.prio = 0;
    for (size_t i = 0; i < hogs.size(); i++)
    {
        int r = SetHogMode(hogs[i], eco);
        if (r == 0) tr.apiOk = 0;
    }
    if (!hogs.empty()) tr.prio = GetPriorityClass(hogs[0]);
    Sleep(300); // settle
    std::vector<double> wakes, works;
    for (int i = 0; i < reps; i++)
    {
        double t0 = NowMs();
        Sleep(10);
        double w = NowMs() - t0 - 10.0;
        if (w < 0) w = 0;
        wakes.push_back(w);
        unsigned long long x = 1 + (unsigned)i;
        double c0 = NowMs();
        for (int j = 0; j < 1500000; j++) x = x * 6364136223846793005ull + 1442695040888963407ull;
        double c = NowMs() - c0;
        if (x == 0xdeadbeefull) printf("x\n");
        works.push_back(c);
    }
    double sumW = 0, sumC = 0;
    for (size_t i = 0; i < wakes.size(); i++) sumW += wakes[i];
    for (size_t i = 0; i < works.size(); i++) sumC += works[i];
    tr.wakeMean = sumW / wakes.size();
    tr.wakeMed = Median(wakes);
    tr.wakeP95 = P95(wakes);
    tr.workMean = sumC / works.size();
    tr.workMed = Median(works);
    return tr;
}

int wmain(int argc, wchar_t** argv)
{
    // 子进程：--hog <parentPid>
    for (int i = 1; i < argc; i++)
    {
        if (wcscmp(argv[i], L"--hog") == 0 && i + 1 < argc)
            return HogMain((DWORD)_wtoi(argv[i + 1]));
    }
    int pairs = 10, reps = 30, nhogs = 8;
    std::wstring out = L"yield-bench.json";
    for (int i = 1; i < argc; i++)
    {
        if (wcscmp(argv[i], L"--pairs") == 0 && i + 1 < argc) pairs = _wtoi(argv[++i]);
        else if (wcscmp(argv[i], L"--reps") == 0 && i + 1 < argc) reps = _wtoi(argv[++i]);
        else if (wcscmp(argv[i], L"--hogs") == 0 && i + 1 < argc) nhogs = _wtoi(argv[++i]);
        else if (wcscmp(argv[i], L"--out") == 0 && i + 1 < argc) out = argv[++i];
    }
    SYSTEM_INFO si; GetSystemInfo(&si);
    wchar_t self[MAX_PATH] = L"";
    GetModuleFileNameW(NULL, self, MAX_PATH);
    DWORD myPid = GetCurrentProcessId();

    std::vector<HANDLE> hogs;
    for (int i = 0; i < nhogs; i++)
    {
        wchar_t cmd[MAX_PATH + 64];
        swprintf_s(cmd, MAX_PATH + 64, L"\"%ls\" --hog %lu", self, (unsigned long)myPid);
        STARTUPINFOW siw; memset(&siw, 0, sizeof(siw)); siw.cb = sizeof(siw);
        PROCESS_INFORMATION pi; memset(&pi, 0, sizeof(pi));
        if (!CreateProcessW(self, cmd, NULL, NULL, FALSE, CREATE_NO_WINDOW, NULL, NULL, &siw, &pi))
        {
            fwprintf(stderr, L"spawn hog failed err=%lu\n", GetLastError());
            break;
        }
        CloseHandle(pi.hThread);
        // 等 hog 初始化
        WaitForSingleObject(pi.hProcess, 200);
        hogs.push_back(pi.hProcess);
    }
    if (hogs.empty()) { fwprintf(stderr, L"no hogs spawned\n"); return 2; }

    std::vector<Trial> trials;
    for (int p = 0; p < pairs; p++)
    {
        trials.push_back(RunTrial(p, "A1", 0, hogs, reps));
        trials.push_back(RunTrial(p, "B1", 1, hogs, reps));
        trials.push_back(RunTrial(p, "B2", 1, hogs, reps));
        trials.push_back(RunTrial(p, "A2", 0, hogs, reps));
        fwprintf(stderr, L"pair %d/%d done\n", p + 1, pairs);
    }
    for (size_t i = 0; i < hogs.size(); i++)
    {
        SetHogMode(hogs[i], 0);
        TerminateProcess(hogs[i], 0);
        WaitForSingleObject(hogs[i], 1000);
        CloseHandle(hogs[i]);
    }

    // 汇总每对 ABBA
    std::vector<double> impW, impC, aw, bw, ac, bc;
    int wb = 0, cb = 0;
    for (int p = 0; p < pairs; p++)
    {
        double awm = 0, bwm = 0, acm = 0, bcm = 0; int nA = 0, nB = 0;
        for (size_t i = 0; i < trials.size(); i++)
        {
            const Trial& t = trials[i];
            if (t.pair != p) continue;
            if (t.eco == 0) { awm += t.wakeMean; acm += t.workMean; nA++; }
            else { bwm += t.wakeMean; bcm += t.workMean; nB++; }
        }
        awm /= nA; bwm /= nB; acm /= nA; bcm /= nB;
        aw.push_back(awm); bw.push_back(bwm); ac.push_back(acm); bc.push_back(bcm);
        double iw = (awm > 0) ? (awm - bwm) / awm * 100.0 : 0.0;
        double ic = (acm > 0) ? (acm - bcm) / acm * 100.0 : 0.0;
        impW.push_back(iw); impC.push_back(ic);
        if (bwm < awm) wb++;
        if (bcm < acm) cb++;
    }
    Summary s;
    s.pairs = pairs; s.wakeBetterPairs = wb; s.workBetterPairs = cb;
    s.aWakeMean = Median(aw); s.bWakeMean = Median(bw); s.wakeImpPct = Median(impW);
    s.aWorkMean = Median(ac); s.bWorkMean = Median(bc); s.workImpPct = Median(impC);
    s.wakeMedGainMs = s.aWakeMean - s.bWakeMean;
    s.workMedGainMs = s.aWorkMean - s.bWorkMean;

    // 写 JSON
    FILE* f = NULL;
    _wfopen_s(&f, out.c_str(), L"wb");
    if (f)
    {
        fprintf(f, "{\n  \"experiment\": \"option-b-background-yield-abba\",\n");
        fprintf(f, "  \"time\": \"%s\",\n", "2026-12-25");
        fprintf(f, "  \"logical_cores\": %lu,\n  \"hogs\": %d,\n  \"pairs\": %d,\n  \"reps_per_trial\": %d,\n",
                (unsigned long)si.dwNumberOfProcessors, (int)hogs.size(), pairs, reps);
        fprintf(f, "  \"condition_A\": \"hogs NORMAL_PRIORITY_CLASS, EcoQoS off\",\n");
        fprintf(f, "  \"condition_B\": \"hogs BELOW_NORMAL_PRIORITY_CLASS + EcoQoS EXECUTION_SPEED\",\n");
        fprintf(f, "  \"probe\": \"orchestrator thread NORMAL; Sleep(10) wake extra ms + 1.5M mul chunk ms\",\n");
        fprintf(f, "  \"summary\": {\"a_wake_mean_ms\": %.4f, \"b_wake_mean_ms\": %.4f, \"wake_improve_pct\": %.2f, \"wake_better_pairs\": %d, \"a_work_mean_ms\": %.4f, \"b_work_mean_ms\": %.4f, \"work_improve_pct\": %.2f, \"work_better_pairs\": %d},\n",
                s.aWakeMean, s.bWakeMean, s.wakeImpPct, s.wakeBetterPairs,
                s.aWorkMean, s.bWorkMean, s.workImpPct, s.workBetterPairs);
        fprintf(f, "  \"trials\": [\n");
        for (size_t i = 0; i < trials.size(); i++)
        {
            const Trial& t = trials[i];
            fprintf(f, "    {\"pair\": %d, \"label\": \"%s\", \"eco\": %d, \"prio\": %lu, \"api_ok\": %d, \"wake_mean\": %.4f, \"wake_med\": %.4f, \"wake_p95\": %.4f, \"work_mean\": %.4f, \"work_med\": %.4f}%s\n",
                    t.pair, t.label, t.eco, (unsigned long)t.prio, t.apiOk, t.wakeMean, t.wakeMed, t.wakeP95, t.workMean, t.workMed,
                    (i + 1 < trials.size()) ? "," : "");
        }
        fprintf(f, "  ]\n}\n");
        fclose(f);
    }
    wprintf(L"=== Option B ABBA (%d pairs, %d hogs, %d reps) ===\n", pairs, (int)hogs.size(), reps);
    wprintf(L"wake extra ms  : A(median) %.3f  B %.3f  -> improve %.1f%% (%d/%d pairs B better)\n",
            s.aWakeMean, s.bWakeMean, s.wakeImpPct, s.wakeBetterPairs, pairs);
    wprintf(L"work chunk ms  : A(median) %.3f  B %.3f  -> improve %.1f%% (%d/%d pairs B better)\n",
            s.aWorkMean, s.bWorkMean, s.workImpPct, s.workBetterPairs, pairs);
    wprintf(L"out: %ls\n", out.c_str());
    return 0;
}