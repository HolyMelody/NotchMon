#include <windows.h>
#include <stdio.h>
#include <string.h>
#include <time.h>
#include "../src/nm_exp.h"

static bool WriteFileText(const wchar_t* path, const char* text)
{
    FILE* f = _wfopen(path, L"wb");
    if (!f) return false;
    size_t n = strlen(text), wrote = fwrite(text, 1, n, f);
    fclose(f);
    return wrote == n;
}

int wmain()
{
    wchar_t cwd[MAX_PATH], root[MAX_PATH], data[MAX_PATH], path[MAX_PATH];
    GetCurrentDirectoryW(MAX_PATH, cwd);
    _snwprintf_s(root, MAX_PATH, _TRUNCATE, L"%s\\diag\\labfreshness-%lu", cwd, GetTickCount());
    CreateDirectoryW(root, NULL);
    _snwprintf_s(data, MAX_PATH, _TRUNCATE, L"%s\\data", root);
    CreateDirectoryW(data, NULL);
    _snwprintf_s(path, MAX_PATH, _TRUNCATE, L"%s\\params.json", data);
    if (!WriteFileText(path, "{\"param_version\":\"test\",\"avail_low_mb\":600,\"standby_purge_mb\":500,\"cooldown_normal_s\":240,\"hardfault_high_s\":2000}\r\n")) return 1;
    if (!ExpInit(root)) return 2;

    char ver[28] = { 0 }; wchar_t msg[200] = { 0 };
    if (!ExpMakeManual(600, 500, 240, 2000, ver, sizeof(ver), msg, 200)) return 3;
    if (!ExpApply(ver, msg, 200)) return 4;
    long long now = (long long)time(NULL), applied = now - EXP_WIN_SEC;
    _snwprintf_s(path, MAX_PATH, _TRUNCATE, L"%s\\runs.csv", data);
    char runs[160];
    _snprintf_s(runs, sizeof(runs), _TRUNCATE, "run,applied_at,ver,prev\r\n1,%lld,%s,-\r\n", applied, ver);
    if (!WriteFileText(path, runs)) return 5;

    _snwprintf_s(path, MAX_PATH, _TRUNCATE, L"%s\\samples.csv", data);
    FILE* f = _wfopen(path, L"wb"); if (!f) return 6;
    fputs("t,avail,standby,free,hardfault,commit,cpu,queue,scen\r\n", f);
    for (int i = 0; i < 90; ++i)
        fprintf(f, "%lld,1000,500,100,100,12000,30,1,-\r\n", applied - EXP_WIN_SEC + 20LL * i);
    for (int i = 0; i < 89; ++i)
        fprintf(f, "%lld,1000,500,100,%d,12000,30,1,-\r\n", applied + 20LL * i, i < 60 ? 100 : -1);
    fclose(f);

    // 第 90 个当前窗样本仍在攒批缓冲，ExpList 必须纳入它，且未知硬缺页不能当 0。
    ExpSample(1000, 500, 100, 100, 12000, 30, 1, "-");
    NmProfile profiles[EXP_PROF_MAX] = {};
    int n = ExpList(profiles, EXP_PROF_MAX);
    for (int i = 0; i < n; ++i) {
        if (strcmp(profiles[i].ver, ver)) continue;
        if (profiles[i].samples != 90 || profiles[i].classify != 4 || profiles[i].hfDeltaPct != 0) {
            printf("FAIL samples=%d classify=%d hfDeltaPct=%d\n", profiles[i].samples,
                   profiles[i].classify, profiles[i].hfDeltaPct);
            return 7;
        }
        printf("PASS pending sample included, unknown hard-fault excluded, classify=%d\n", profiles[i].classify);
        return 0;
    }
    puts("FAIL generated profile missing");
    return 8;
}
