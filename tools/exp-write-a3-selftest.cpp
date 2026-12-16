#define NM_EXP_SELFTEST
#include <windows.h>
#include <stdio.h>
#include <string.h>
#include <string>
#include "test-root.h"
#include "../src/nm_exp.cpp"

static bool Put(const wchar_t* path, const char* text)
{
    FILE* f = _wfopen(path, L"wb");
    if (!f) return false;
    size_t n = strlen(text);
    bool ok = fwrite(text, 1, n, f) == n;
    if (fclose(f) != 0) ok = false;
    return ok;
}

static bool Read(const wchar_t* path, std::string* out)
{
    FILE* f = _wfopen(path, L"rb");
    if (!f) return false;
    out->clear(); char buf[4096]; size_t n = 0;
    while ((n = fread(buf, 1, sizeof(buf), f)) != 0) out->append(buf, n);
    bool ok = !ferror(f);
    if (fclose(f) != 0) ok = false;
    return ok;
}

static bool MakeSamples(const wchar_t* label, wchar_t* root, wchar_t* csv, size_t cap)
{
    if (!NmTestRoot(label, root, cap) || !ExpInit(root)) return false;
    _snwprintf_s(csv, cap, _TRUNCATE, L"%s\\data\\samples.csv", root);
    return Put(csv, "t,avail,standby,free,hardfault,commit,cpu,queue,scen\r\n");
}

static bool AddSix(int base)
{
    for (int i = 0; i < 6; ++i) ExpSample(base + i, 500, 100, 90, 3000, 20, 1, "office");
    return true;
}

static int CurveSamples(void)
{
    int values[32] = {}; int apply = -1; long long ts[32] = {};
    return ExpCurve(values, ts, 32, &apply);
}

static int CountValue(const std::string& text, const char* value)
{
    int n = 0; size_t pos = 0;
    while ((pos = text.find(value, pos)) != std::string::npos) { ++n; pos += strlen(value); }
    return n;
}

#define CHECK(x) do { if (!(x)) { printf("FAIL line %d: %s\n", __LINE__, #x); return 1; } } while (0)

int main()
{
    wchar_t root1[MAX_PATH], root2[MAX_PATH], root3[MAX_PATH], root4[MAX_PATH], root5[MAX_PATH];
    wchar_t csv1[MAX_PATH], csv3[MAX_PATH], csv4[MAX_PATH], csv5[MAX_PATH];

    // A directory occupying samples.csv deterministically fails open. Pending
    // rows remain visible, and a failed root switch keeps their owning root.
    CHECK(NmTestRoot(L"exp_write_a3_open", root1, MAX_PATH));
    CHECK(NmTestRoot(L"exp_write_a3_switch", root2, MAX_PATH));
    CHECK(ExpInit(root1));
    _snwprintf_s(csv1, MAX_PATH, _TRUNCATE, L"%s\\data\\samples.csv", root1);
    CHECK(CreateDirectoryW(csv1, NULL));
    CHECK(AddSix(700));
    CHECK(CurveSamples() == 6);
    CHECK(ExpInit(root2) == 0);
    CHECK(_wcsicmp(s_root, root1) == 0 && s_sampN == 6);
    CHECK(RemoveDirectoryW(csv1));
    ExpSampleFlush();
    std::string text; CHECK(Read(csv1, &text));
    CHECK(CountValue(text, ",700,") == 1 && CountValue(text, ",705,") == 1);
    ExpSampleFlush(); CHECK(Read(csv1, &text));
    CHECK(CountValue(text, ",700,") == 1 && CountValue(text, ",705,") == 1);
    CHECK(ExpInit(root2));

    // A short write followed by an injected write error is rolled back to the
    // original EOF; retry writes the retained batch exactly once.
    CHECK(MakeSamples(L"exp_write_a3_short", root3, csv3, MAX_PATH));
    NmExpTestFailWriteAfter(10); CHECK(AddSix(800));
    CHECK(CurveSamples() == 6 && s_sampN == 6);
    CHECK(Read(csv3, &text)); CHECK(text == "t,avail,standby,free,hardfault,commit,cpu,queue,scen\r\n");
    ExpSampleFlush(); CHECK(Read(csv3, &text));
    CHECK(CountValue(text, ",800,") == 1 && CountValue(text, ",805,") == 1);

    // A flush error also rolls back the appended bytes and retains the batch.
    CHECK(MakeSamples(L"exp_write_a3_flush", root4, csv4, MAX_PATH));
    NmExpTestFailFlushOnce(); CHECK(AddSix(900));
    CHECK(CurveSamples() == 6 && s_sampN == 6);
    CHECK(Read(csv4, &text)); CHECK(text == "t,avail,standby,free,hardfault,commit,cpu,queue,scen\r\n");
    ExpSampleFlush(); CHECK(Read(csv4, &text));
    CHECK(CountValue(text, ",900,") == 1 && CountValue(text, ",905,") == 1);

    // Close failure is treated as ambiguous: rollback if possible, preserve
    // pending, then allow a clean retry only after rollback was confirmed.
    CHECK(MakeSamples(L"exp_write_a3_close", root5, csv5, MAX_PATH));
    NmExpTestFailCloseOnce(); CHECK(AddSix(1000));
    CHECK(CurveSamples() == 6 && s_sampN == 6);
    CHECK(Read(csv5, &text)); CHECK(text == "t,avail,standby,free,hardfault,commit,cpu,queue,scen\r\n");
    ExpSampleFlush(); CHECK(Read(csv5, &text));
    CHECK(CountValue(text, ",1000,") == 1 && CountValue(text, ",1005,") == 1);

    // Reinitializing the same root must not roll the published time back to
    // its older disk sample while a fresh sample is still pending.
    ExpSample(1050, 500, 100, 90, 3000, 20, 1, "office");
    long long pendingAt = ExpLatestSampleAt();
    CHECK(ExpInit(root5)); CHECK(ExpLatestSampleAt() >= pendingAt);
    ExpSampleFlush();

    // A removed file and an empty replacement both receive the header in the
    // same transaction as the batch, even after the per-root schema cache hit.
    CHECK(DeleteFileW(csv5)); CHECK(AddSix(1060));
    CHECK(Read(csv5, &text));
    CHECK(text.find("t,avail,standby,free,hardfault,commit,cpu,queue,scen\r\n") == 0);
    CHECK(CountValue(text, ",1060,") == 1 && CountValue(text, ",1065,") == 1);
    CHECK(Put(csv5, "")); CHECK(AddSix(1070)); CHECK(Read(csv5, &text));
    CHECK(text.find("t,avail,standby,free,hardfault,commit,cpu,queue,scen\r\n") == 0);
    CHECK(CountValue(text, ",1070,") == 1 && CountValue(text, ",1075,") == 1);

    // If rollback itself cannot be confirmed, writes stay blocked so another
    // append cannot duplicate a partial prefix. The rows remain in the curve.
    char firstRow[160];
    _snprintf_s(firstRow, sizeof(firstRow), _TRUNCATE, "%lld,1100,500,100,90,3000,20,1,office\r\n", Now());
    NmExpTestFailWriteAfter((LONG)strlen(firstRow) + 3);
    NmExpTestFailRollbackOnce(); CHECK(AddSix(1100));
    CHECK(s_sampWriteBlocked && CurveSamples() == 12 && s_sampN == 6);
    Samp committed[32] = {}; CHECK(LoadSamples(committed, 32) == 6);
    for (int i = 0; i < 6; ++i) CHECK(committed[i].avail == 1070 + i);
    CHECK(Read(csv5, &text)); size_t blockedSize = text.size();
    ExpSampleFlush(); CHECK(Read(csv5, &text)); CHECK(text.size() == blockedSize);

    wprintf(L"PASS open/root-switch retention, short/flush/close recovery, schema replacement, same-root freshness, ambiguous-prefix exclusion; fixture %ls\n", root1);
    wprintf(L"Additional fixtures: %ls | %ls | %ls | %ls\n", root2, root3, root4, root5);
    return 0;
}
