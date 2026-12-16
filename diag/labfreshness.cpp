#include <windows.h>
#include <stdio.h>
#include <string.h>
#include <string>
#include <time.h>
#include "../src/nm_exp.h"
#include "../tools/test-root.h"

static bool WriteFileText(const wchar_t* path, const char* text)
{
    FILE* f = _wfopen(path, L"wb");
    if (!f) return false;
    size_t n = strlen(text), wrote = fwrite(text, 1, n, f);
    fclose(f);
    return wrote == n;
}

static bool ReadFileText(const wchar_t* path, std::string* out)
{
    FILE* f = _wfopen(path, L"rb");
    if (!f) return false;
    if (_fseeki64(f, 0, SEEK_END) != 0) { fclose(f); return false; }
    long long size = _ftelli64(f);
    if (size < 0 || size > 4 * 1024 * 1024 || _fseeki64(f, 0, SEEK_SET) != 0) { fclose(f); return false; }
    out->resize((size_t)size);
    bool ok = fread(out->data(), 1, out->size(), f) == out->size();
    fclose(f);
    return ok;
}

static bool CheckExport(const char* mdNeedle, const char* jsonNeedle)
{
    wchar_t dir[MAX_PATH], path[MAX_PATH];
    if (!ExpExport(dir, MAX_PATH)) return false;
    std::string md, json;
    _snwprintf_s(path, MAX_PATH, _TRUNCATE, L"%s\\report.md", dir);
    if (!ReadFileText(path, &md)) return false;
    _snwprintf_s(path, MAX_PATH, _TRUNCATE, L"%s\\bundle.json", dir);
    if (!ReadFileText(path, &json)) return false;
    return md.find(mdNeedle) != std::string::npos && json.find(jsonNeedle) != std::string::npos;
}

int wmain()
{
    wchar_t root[MAX_PATH], data[MAX_PATH], path[MAX_PATH];
    if (!NmTestRoot(L"freshness", root, MAX_PATH)) return 9;
    _snwprintf_s(data, MAX_PATH, _TRUNCATE, L"%s\\data", root);
    if (!CreateDirectoryW(data, NULL)) return 10;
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
        fprintf(f, "%lld,1000,500,100,200,12000,30,1,-\r\n", applied - EXP_WIN_SEC + 20LL * i);
    for (int i = 0; i < 89; ++i)
        fprintf(f, "%lld,1000,500,100,%d,12000,30,1,-\r\n", applied + 20LL * i, i < 60 ? 100 : -1);
    fclose(f);

    // 第 90 个当前窗样本仍在攒批缓冲，ExpList 必须纳入它，且未知硬缺页不能当 0。
    ExpSample(1000, 500, 100, 100, 12000, 30, 1, "-");
    NmProfile profiles[EXP_PROF_MAX] = {};
    int n = ExpList(profiles, EXP_PROF_MAX);
    for (int i = 0; i < n; ++i) {
        if (strcmp(profiles[i].ver, ver)) continue;
        if (profiles[i].samples != 90 || profiles[i].classify != 6 ||
            profiles[i].hfDeltaPct != -50 || !profiles[i].hfDeltaValid) {
            printf("FAIL samples=%d classify=%d hfDeltaPct=%d\n", profiles[i].samples,
                   profiles[i].classify, profiles[i].hfDeltaPct);
            return 7;
        }
        printf("PASS full window: pending sample included, valid negative hard-fault delta=%d%%\n",
               profiles[i].hfDeltaPct);
        if (!CheckExport("-50%", R"("hf_delta_pct":-50)")) {
            puts("FAIL export lost valid negative hard-fault delta");
            return 18;
        }
        puts("PASS export retains valid negative hard-fault delta");
        break;
    }
    bool found = false;
    for (int i = 0; i < n; ++i) if (strcmp(profiles[i].ver, ver) == 0) found = true;
    if (!found) { puts("FAIL generated profile missing"); return 8; }

    // A near-zero baseline makes a percent change unstable and must stay unknown.
    applied = now - EXP_WIN_SEC;
    _snwprintf_s(path, MAX_PATH, _TRUNCATE, L"%s\\runs.csv", data);
    _snprintf_s(runs, sizeof(runs), _TRUNCATE, "run,applied_at,ver,prev\r\n1,%lld,%s,-\r\n", applied, ver);
    if (!WriteFileText(path, runs)) return 15;
    _snwprintf_s(path, MAX_PATH, _TRUNCATE, L"%s\\samples.csv", data);
    f = _wfopen(path, L"wb"); if (!f) return 16;
    fputs("t,avail,standby,free,hardfault,commit,cpu,queue,scen\r\n", f);
    for (int i = 0; i < 90; ++i)
        fprintf(f, "%lld,1000,500,100,1,12000,30,1,-\r\n", applied - EXP_WIN_SEC + 20LL * i);
    for (int i = 0; i < 90; ++i)
        fprintf(f, "%lld,1000,500,100,100,12000,30,1,-\r\n", applied + 10LL * i);
    fclose(f);
    memset(profiles, 0, sizeof(profiles));
    n = ExpList(profiles, EXP_PROF_MAX);
    for (int i = 0; i < n; ++i) if (strcmp(profiles[i].ver, ver) == 0) {
        if (profiles[i].hfDeltaValid || profiles[i].hfDeltaPct != -1) {
            printf("FAIL low baseline marked valid: valid=%d pct=%d\n",
                   profiles[i].hfDeltaValid, profiles[i].hfDeltaPct);
            return 17;
        }
        puts("PASS near-zero hard-fault baseline remains unknown");
        if (!CheckExport("| 仅资源对照 | +0 MB | +0 MB | — |", R"("gain":{"avail_gain_mb":0,"standby_cut_mb":0,"hf_delta_pct":null)")) {
            puts("FAIL export presents invalid hard-fault baseline as a value");
            return 19;
        }
        if (!CheckExport("资源读数对照", R"("response_benefit":null,"recommended":false)")) {
            puts("FAIL export implies response benefit or recommendation");
            return 26;
        }
        puts("PASS export labels resource-only observations and keeps response benefit unknown");
        break;
    }

    // Enough samples must still remain unknown while the current window is shorter than 30 minutes.
    applied = now - EXP_WIN_SEC / 2;
    _snwprintf_s(path, MAX_PATH, _TRUNCATE, L"%s\\params_unapplied.json", data);
    if (!WriteFileText(path, "{\"param_version\":\"unapplied\",\"avail_low_mb\":728,\"standby_purge_mb\":500,\"cooldown_normal_s\":240,\"hardfault_high_s\":2000}\r\n")) return 21;
    _snwprintf_s(path, MAX_PATH, _TRUNCATE, L"%s\\runs.csv", data);
    _snprintf_s(runs, sizeof(runs), _TRUNCATE, "run,applied_at,ver,prev\r\n1,%lld,%s,-\r\n", applied, ver);
    if (!WriteFileText(path, runs)) return 11;
    _snwprintf_s(path, MAX_PATH, _TRUNCATE, L"%s\\samples.csv", data);
    f = _wfopen(path, L"wb"); if (!f) return 12;
    fputs("t,avail,standby,free,hardfault,commit,cpu,queue,scen\r\n", f);
    for (int i = 0; i < 90; ++i)
        fprintf(f, "%lld,1000,500,100,100,12000,30,1,-\r\n", applied - EXP_WIN_SEC + 20LL * i);
    for (int i = 0; i < 89; ++i)
        fprintf(f, "%lld,1000,500,100,100,12000,30,1,-\r\n", applied + 10LL * i);
    fclose(f);
    memset(profiles, 0, sizeof(profiles));
    n = ExpList(profiles, EXP_PROF_MAX);
    for (int i = 0; i < n; ++i) {
        if (strcmp(profiles[i].ver, ver)) continue;
        NmProfile& p = profiles[i];
        if (p.samples != 89 || p.winSec >= EXP_WIN_SEC || p.classify != 0 || p.hasBase ||
            p.availGainMB != -1 || p.standbyCutMB != -1 || p.hfDeltaPct != -1) {
            printf("FAIL partial window: samples=%d winSec=%d classify=%d hasBase=%d gain=%d/%d hf=%d\n",
                   p.samples, p.winSec, p.classify, p.hasBase, p.availGainMB, p.standbyCutMB, p.hfDeltaPct);
            return 13;
        }
        puts("PASS partial window keeps result unknown");
        if (!CheckExport("| 观察中 | — | — | — |", R"("state":"观察中","evaluation_scope":"resource_observation","response_benefit":null,"recommended":false,"gain":{"avail_gain_mb":null)")) {
            puts("FAIL export partial window state/gain");
            return 20;
        }
        puts("PASS export marks partial window as observing with null gains");
        if (!CheckExport("| 未应用 |", R"("state":"未应用")")) {
            puts("FAIL export missing un-applied state");
            return 22;
        }
        puts("PASS export distinguishes un-applied candidate");

        // A full window with a >25% CPU mean shift must expose no gain fields.
        applied = now - EXP_WIN_SEC;
        _snwprintf_s(path, MAX_PATH, _TRUNCATE, L"%s\\runs.csv", data);
        _snprintf_s(runs, sizeof(runs), _TRUNCATE, "run,applied_at,ver,prev\r\n1,%lld,%s,-\r\n", applied, ver);
        if (!WriteFileText(path, runs)) return 23;
        _snwprintf_s(path, MAX_PATH, _TRUNCATE, L"%s\\samples.csv", data);
        f = _wfopen(path, L"wb"); if (!f) return 24;
        fputs("t,avail,standby,free,hardfault,commit,cpu,queue,scen\r\n", f);
        for (int i = 0; i < 90; ++i)
            fprintf(f, "%lld,1200,600,100,100,12000,30,1,-\r\n", applied - EXP_WIN_SEC + 20LL * i);
        for (int i = 0; i < 90; ++i)
            fprintf(f, "%lld,800,300,100,150,12000,60,1,-\r\n", applied + 10LL * i);
        fclose(f);
        memset(profiles, 0, sizeof(profiles));
        n = ExpList(profiles, EXP_PROF_MAX);
        bool incomparable = false;
        for (int i = 0; i < n; ++i) if (strcmp(profiles[i].ver, ver) == 0) {
            NmProfile& p = profiles[i];
            incomparable = p.classify == 3 && !p.hasBase && p.availGainMB == -1 &&
                           p.standbyCutMB == -1 && p.hfDeltaPct == -1 && !p.hfDeltaValid;
        }
        if (!incomparable || !CheckExport("| 不可比 | — | — | — |", R"("state":"不可比","evaluation_scope":"resource_observation","response_benefit":null,"recommended":false,"gain":{"avail_gain_mb":null)")) {
            puts("FAIL incomparable profile/export leaks gain values");
            return 25;
        }
        puts("PASS incomparable result and export keep gains unknown");
        return 0;
    }
    puts("FAIL generated profile missing after partial-window check");
    return 14;
}
