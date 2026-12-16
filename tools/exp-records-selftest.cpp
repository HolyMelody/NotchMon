// Build with src/nm_exp.cpp, then run. All fixtures live in a new temporary root.
#include <windows.h>
#include <stdio.h>
#include <string.h>
#include <string>
#include <time.h>
#include "../src/nm_exp.h"

static bool Put(const wchar_t* path, const char* text)
{
    FILE* f = _wfopen(path, L"wb");
    if (!f) return false;
    size_t n = strlen(text); bool ok = fwrite(text, 1, n, f) == n;
    fclose(f); return ok;
}
static bool Contains(const wchar_t* path, const char* needle)
{
    FILE* f = _wfopen(path, L"rb");
    if (!f) return false;
    std::string text; char buf[4096]; size_t n;
    while ((n = fread(buf, 1, sizeof(buf), f)) != 0) text.append(buf, n);
    fclose(f);
    return text.find(needle) != std::string::npos;
}
static volatile LONG g_listFailed = 0;
static DWORD WINAPI ListWorker(void*)
{
    for (int i = 0; i < 1200; ++i) {
        NmProfile rows[EXP_PROF_MAX];
        int n = ExpList(rows, EXP_PROF_MAX);
        if (n != 1 || strcmp(rows[0].ver, "cache") != 0 ||
            rows[0].samples < 0 || rows[0].samples > 1801 ||
            (rows[0].classify != 5 && rows[0].classify != 6))
            InterlockedExchange(&g_listFailed, 1);
    }
    return 0;
}
#define CHECK(x) do { if (!(x)) { printf("FAIL line %d: %s\n", __LINE__, #x); return 1; } } while (0)
int main()
{
    wchar_t temp[MAX_PATH], root[MAX_PATH], p[MAX_PATH];
    CHECK(GetTempPathW(MAX_PATH, temp));
    _snwprintf_s(root, MAX_PATH, _TRUNCATE, L"%sNotchMon_records_%lu_%lu", temp,
                 (unsigned long)GetCurrentProcessId(), (unsigned long)GetTickCount());
    CHECK(CreateDirectoryW(root, NULL));
    CHECK(ExpInit(root));
    CHECK(ExpLatestSampleAt() == 0);
    _snwprintf_s(p, MAX_PATH, _TRUNCATE, L"%s\\data\\actions.csv", root);
    CHECK(Put(p,
        "t0,t1,kind,ver,avail0,sb0,avail1,sb1,cpu_b,cpu_a,cpu_pk,ok,mb,sec,scen,fz0,fz1,hf_b,hf_a\r\n"
        "100,175,clean,old,1000,500,1100,400,20,10,30,1,100,75\r\n"
        "200,275,clean,middle,1000,500,1100,400,20,10,30,0,100,75,office\r\n"
        "300,-1,clean,new,1000,500,-1,-1,-1,-1,-1,-1,100,0,heavy,200,-1,90,-1\r\n"
        "garbage\r\n"));
    NmActionRow rows[5], last;
    CHECK(ExpRecentActions(rows, 5) == 3);
    CHECK(rows[0].t0 == 300 && rows[0].ok == -1 && rows[0].fz0 == 200 && rows[0].hf0 == 90);
    CHECK(rows[1].t0 == 200 && !strcmp(rows[1].scen, "office") && rows[1].fz0 == -1);
    CHECK(rows[2].t0 == 100 && rows[2].scen[0] == 0 && rows[2].hf1 == -1);
    CHECK(ExpRecentActions(rows, 1) == 1 && rows[0].t0 == 300);
    CHECK(ExpRecentActions(NULL, 1) == 0 && ExpRecentActions(rows, 0) == 0);
    CHECK(ExpActLast(&last) == 1 && last.t0 == rows[0].t0 && last.ok == -1);
    _snwprintf_s(p, MAX_PATH, _TRUNCATE, L"%s\\data\\params_test.json", root);
    CHECK(Put(p, "{}"));
    _snwprintf_s(p, MAX_PATH, _TRUNCATE, L"%s\\data\\probe_last_check.txt", root);
    CHECK(Put(p, "2026-12-15T10:00:00+08:00\r\n"));
    long long now = (long long)time(NULL);
    CHECK(ExpProfilesUpdatedAt() >= now - 1);
    CHECK(ExpLastProbeAt() >= now - 1);
    ExpSample(1234, 500, 100, 90, 3000, 20, 1, "office");
    CHECK(ExpLatestSampleAt() >= now);
    long long sampled = ExpLatestSampleAt();
    int curve[2], apply; long long curveTime[2];
    CHECK(ExpCurve(curve, curveTime, 2, &apply) == 1);
    CHECK(curve[0] == 1234 && curveTime[0] == sampled && apply == -1);
    CHECK(ExpCurve(NULL, curveTime, 2, &apply) == 0);
    ExpSampleFlush();
    ExpSample(2345, 500, 100, 90, 3000, 20, 1, "office");
    CHECK(ExpCurve(curve, curveTime, 2, &apply) == 2);
    CHECK(curve[0] == 1234 && curve[1] == 2345);
    long long latestSampled = ExpLatestSampleAt();
    CHECK(ExpCurve(curve, curveTime, 1, &apply) == 1 && curve[0] == 2345);
    ExpSampleFlush();
    CHECK(ExpInit(root));
    CHECK(ExpLatestSampleAt() == latestSampled && latestSampled == curveTime[1]);
    // The disk cache must invalidate on replacement/truncation and never bleed
    // across ExpInit data roots. Everything stays under private temp roots.
    _snwprintf_s(p, MAX_PATH, _TRUNCATE, L"%s\\data\\samples.csv", root);
    CHECK(Put(p, "t,avail,standby,free,hardfault,commit,cpu,queue,scen\r\n9000,321,10,2,3,4,5,6,-\r\n"));
    CHECK(ExpInit(root));
    CHECK(ExpCurve(curve, curveTime, 2, &apply) == 1 && curve[0] == 321 && curveTime[0] == 9000);
    CHECK(Put(p, "t,avail,standby,free,hardfault,commit,cpu,queue,scen\r\n9001,654,10,2,3,4,5,6,-\r\n"));
    HANDLE sf = CreateFileW(p, FILE_WRITE_ATTRIBUTES, FILE_SHARE_READ | FILE_SHARE_WRITE,
                            NULL, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, NULL);
    CHECK(sf != INVALID_HANDLE_VALUE);
    FILETIME future; GetSystemTimeAsFileTime(&future);
    ULARGE_INTEGER ft; ft.LowPart = future.dwLowDateTime; ft.HighPart = future.dwHighDateTime;
    ft.QuadPart += 2ULL * 10000000ULL; future.dwLowDateTime = ft.LowPart; future.dwHighDateTime = ft.HighPart;
    CHECK(SetFileTime(sf, NULL, NULL, &future)); CloseHandle(sf);
    CHECK(ExpCurve(curve, curveTime, 2, &apply) == 1 && curve[0] == 654 && curveTime[0] == 9001);
    CHECK(Put(p, "t,avail,standby,free,hardfault,commit,cpu,queue,scen\r\n9002,7,10,2,3,4,5,6,-\r\n"));
    sf = CreateFileW(p, FILE_WRITE_ATTRIBUTES, FILE_SHARE_READ | FILE_SHARE_WRITE,
                     NULL, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, NULL);
    CHECK(sf != INVALID_HANDLE_VALUE); GetSystemTimeAsFileTime(&future); CHECK(SetFileTime(sf, NULL, NULL, &future)); CloseHandle(sf);
    CHECK(ExpCurve(curve, curveTime, 2, &apply) == 1 && curve[0] == 7 && curveTime[0] == 9002);

    wchar_t root2[MAX_PATH];
    _snwprintf_s(root2, MAX_PATH, _TRUNCATE, L"%s_NotchMon_records_second_%lu_%lu", temp,
                 (unsigned long)GetCurrentProcessId(), (unsigned long)GetTickCount());
    CHECK(CreateDirectoryW(root2, NULL)); CHECK(ExpInit(root2));
    _snwprintf_s(p, MAX_PATH, _TRUNCATE, L"%s\\data\\samples.csv", root2);
    CHECK(Put(p, "t,avail,standby,free,hardfault,commit,cpu,queue,scen\r\n9100,888,10,2,3,4,5,6,-\r\n"));
    CHECK(ExpCurve(curve, curveTime, 2, &apply) == 1 && curve[0] == 888 && curveTime[0] == 9100);

    // Switching roots with an unflushed batch must drain it to its owning root.
    ExpSample(777, 500, 100, 90, 3000, 20, 1, "office");
    wchar_t root3[MAX_PATH];
    _snwprintf_s(root3, MAX_PATH, _TRUNCATE, L"%s_NotchMon_records_third_%lu_%lu", temp,
                 (unsigned long)GetCurrentProcessId(), (unsigned long)GetTickCount());
    CHECK(CreateDirectoryW(root3, NULL)); CHECK(ExpInit(root3));
    _snwprintf_s(p, MAX_PATH, _TRUNCATE, L"%s\\data\\samples.csv", root2);
    CHECK(Contains(p, ",777,"));
    _snwprintf_s(p, MAX_PATH, _TRUNCATE, L"%s\\data\\samples.csv", root3);
    CHECK(!Contains(p, ",777,"));

    // Exercise simultaneous periodic list refresh and UI-style export while
    // sample generation and disk metadata change. This uses only root3.
    std::string bulk = "t,avail,standby,free,hardfault,commit,cpu,queue,scen\r\n";
    for (int i = 0; i < 10000; ++i) {
        char row[96]; _snprintf_s(row, sizeof(row), _TRUNCATE, "%d,800,10,2,3,4,5,6,-\r\n", 20000 + i);
        bulk += row;
    }
    CHECK(Put(p, bulk.c_str()));
    _snwprintf_s(p, MAX_PATH, _TRUNCATE, L"%s\\data\\params_cache.json", root3);
    CHECK(Put(p, "{\"param_version\":\"cache\",\"avail_low_mb\":800,\"standby_purge_mb\":1000,\"cooldown_normal_s\":120}"));
    _snwprintf_s(p, MAX_PATH, _TRUNCATE, L"%s\\data\\runs.csv", root3);
    CHECK(Put(p, "run,applied_at,ver,prev\r\n1,22000,cache,-\r\n"));
    CHECK(ExpInit(root3));
    // A transient sharing violation must not publish an empty merged cache.
    // Change the metadata once, then hold the file exclusively for one read;
    // releasing the handle is the only change before the recovery read.
    _snwprintf_s(p, MAX_PATH, _TRUNCATE, L"%s\\data\\samples.csv", root3);
    bulk += "30000,801,10,2,3,4,5,6,-\r\n";
    CHECK(Put(p, bulk.c_str()));
    HANDLE lockedSamples = CreateFileW(p, GENERIC_READ, 0, NULL, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, NULL);
    CHECK(lockedSamples != INVALID_HANDLE_VALUE);
    NmProfile lockedRows[EXP_PROF_MAX];
    CHECK(ExpList(lockedRows, EXP_PROF_MAX) == 1 && lockedRows[0].samples == 0 && lockedRows[0].classify == 5);
    CloseHandle(lockedSamples);
    CHECK(ExpList(lockedRows, EXP_PROF_MAX) == 1 && lockedRows[0].samples == 1801 && lockedRows[0].classify == 6);
    HANDLE worker = CreateThread(NULL, 0, ListWorker, NULL, 0, NULL);
    CHECK(worker != NULL);
    for (int i = 0; i < 72; ++i) {
        ExpSample(700 + i, 500, 100, 90, 3000, 20, 1, "office");
        if (i % 6 == 5) ExpSampleFlush();
        if (i % 9 == 0) { wchar_t dir[520] = L""; CHECK(ExpExport(dir, 520) == 1); }
    }
    CHECK(WaitForSingleObject(worker, 30000) == WAIT_OBJECT_0);
    CloseHandle(worker);
    CHECK(InterlockedCompareExchange(&g_listFailed, 0, 0) == 0);
    puts("PASS recent actions, pending samples, cache replacement/truncation/root invalidation, root-owned pending flush, transient read recovery, concurrent list/export refresh, curve and restart");
    wprintf(L"Fixture root %ls\n", root);
    return 0;
}
