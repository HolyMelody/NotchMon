// Build with src/nm_exp.cpp, then run. All fixtures live in a new temporary root.
#include <windows.h>
#include <stdio.h>
#include <string.h>
#include <time.h>
#include "../src/nm_exp.h"

static bool Put(const wchar_t* path, const char* text)
{
    FILE* f = _wfopen(path, L"wb");
    if (!f) return false;
    size_t n = strlen(text); bool ok = fwrite(text, 1, n, f) == n;
    fclose(f); return ok;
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
    long long now = (long long)time(NULL);
    CHECK(ExpProfilesUpdatedAt() >= now - 1);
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
    puts("PASS recent actions, legacy columns, pending state, live sample timestamp and curve, profile timestamp, restart");
    wprintf(L"Fixture root %ls\n", root);
    return 0;
}
