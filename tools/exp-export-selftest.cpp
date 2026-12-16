// Isolated production-path regression. No user root or external application.
// Build this single translation unit only (it includes nm_exp.cpp).
#define NM_EXP_SELFTEST
#include <windows.h>
#include <stdio.h>
#include <set>
#include <string>
#include "test-root.h"
#include "../src/nm_exp.cpp"

#define CHECK(x) do { if (!(x)) { printf("FAIL line %d: %s\n", __LINE__, #x); return 1; } } while (0)
static bool Put(const wchar_t* p, const std::string& text)
{
    FILE* f = _wfopen(p, L"wb"); if (!f) return false;
    bool ok = fwrite(text.data(), 1, text.size(), f) == text.size();
    return fclose(f) == 0 && ok;
}
static bool ExportDirs(const wchar_t* root, std::set<std::wstring>* out)
{
    out->clear(); wchar_t p[520];
    _snwprintf_s(p, 520, _TRUNCATE, L"%s\\data\\export\\*", root);
    WIN32_FIND_DATAW fd; HANDLE f = FindFirstFileW(p, &fd);
    if (f == INVALID_HANDLE_VALUE) {
        DWORD e = GetLastError(); return e == ERROR_FILE_NOT_FOUND || e == ERROR_PATH_NOT_FOUND;
    }
    do {
        if ((fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) && wcscmp(fd.cFileName, L".") && wcscmp(fd.cFileName, L".."))
            out->insert(fd.cFileName);
    } while (FindNextFileW(f, &fd));
    DWORD e = GetLastError(); return FindClose(f) != 0 && e == ERROR_NO_MORE_FILES;
}
static bool ExactlySix(const std::string& csv, int base)
{
    const std::string header = std::string(SAMP_HEADER) + "\r\n";
    if (csv.compare(0, header.size(), header) != 0) return false;
    size_t pos = header.size();
    for (int i = 0; i < 6; ++i) {
        size_t end = csv.find("\r\n", pos); if (end == std::string::npos) return false;
        std::vector<std::string> cols; SplitCSV(csv.substr(pos, end - pos), &cols);
        if (cols.size() != 9 || cols[1] != std::to_string(base + i) || cols[8] != "office") return false;
        pos = end + 2;
    }
    return pos == csv.size();
}
static void AddSix(int base)
{
    for (int i = 0; i < 6; ++i) ExpSample(base + i, 500, 100, 90, 3000, 20, 1, "office");
}
static int FailureRecovery()
{
    wchar_t root[MAX_PATH], csv[520], out[520], p[1040];
    CHECK(NmTestRoot(L"export_recovery", root, MAX_PATH) && ExpInit(root));
    _snwprintf_s(csv, 520, _TRUNCATE, L"%s\\data\\samples.csv", root);
    CHECK(CreateDirectoryW(csv, NULL)); AddSix(1700);
    std::string pending = s_sampPend; ULONGLONG generation = s_sampGeneration;
    std::set<std::wstring> before, after; CHECK(ExportDirs(root, &before));
    wcscpy_s(out, 520, L"must-clear");
    CHECK(ExpExport(out, 520) == 0 && out[0] == 0);
    CHECK(ExportDirs(root, &after) && after == before);
    CHECK(s_sampN == 6 && pending == s_sampPend && generation == s_sampGeneration);
    CHECK(RemoveDirectoryW(csv));
    std::string committed, copied, bundle;
    for (int repeat = 0; repeat < 2; ++repeat) {
        CHECK(ExpExport(out, 520) == 1 && out[0]);
        CHECK(ReadAll(csv, &committed) && ExactlySix(committed, 1700));
        const wchar_t* files[] = {L"report.md", L"bundle.json", L"samples.csv", L"actions.csv"};
        for (const wchar_t* file : files) {
            _snwprintf_s(p, 1040, _TRUNCATE, L"%s\\%s", out, file);
            CHECK(ReadAll(p, &copied));
            if (wcscmp(file, L"samples.csv") == 0) CHECK(copied == committed);
            if (wcscmp(file, L"bundle.json") == 0) bundle = copied;
        }
        CHECK(bundle.find("\"curve_avail\": [1700,1701,1702,1703,1704,1705]") != std::string::npos);
        CHECK(s_sampN == 0 && s_sampPend.empty());
    }
    puts("PASS export open failure rejects without directory; recovery drains exactly once");
    return 0;
}

static int targetStage = 0, injectionCount = 0;
static void InjectGeneration(int stage)
{
    if (stage == targetStage && !injectionCount) {
        ++injectionCount; ExpSample(27183, 509, 107, 97, 3011, 23, 2, "gen_marker");
    }
}
static int GenerationStages()
{
    for (int stage = 1; stage <= 4; ++stage) {
        wchar_t root[MAX_PATH], out[520], csv[520], path[1040];
        CHECK(NmTestRoot(L"export_generation", root, MAX_PATH) && ExpInit(root));
        AddSix(2000); CHECK(s_sampN == 0);
        _snwprintf_s(csv, 520, _TRUNCATE, L"%s\\data\\samples.csv", root);
        std::set<std::wstring> before, after; CHECK(ExportDirs(root, &before));
        targetStage = stage; injectionCount = 0; s_expExportTestHook = InjectGeneration;
        wcscpy_s(out, 520, L"must-clear"); int rc = ExpExport(out, 520);
        s_expExportTestHook = NULL;
        CHECK(injectionCount == 1 && ExportDirs(root, &after));
        if (stage < 4) CHECK(rc == 0 && out[0] == 0 && before == after);
        else {
            CHECK(rc == 1 && out[0] && after.size() == before.size() + 1);
            for (const wchar_t* name : {L"report.md", L"bundle.json", L"samples.csv", L"actions.csv"}) {
                std::string text; _snwprintf_s(path, 1040, _TRUNCATE, L"%s\\%s", out, name);
                CHECK(ReadAll(path, &text) && text.find("gen_marker") == std::string::npos);
                if (wcscmp(name, L"samples.csv") == 0) CHECK(ExactlySix(text, 2000));
            }
        }
        CHECK(s_sampN == 1 && s_sampPend.find("gen_marker") != std::string::npos);
        ExpSampleFlush(); std::string live; CHECK(s_sampN == 0 && ReadAll(csv, &live));
        size_t marker = live.find("gen_marker");
        CHECK(marker != std::string::npos && live.find("gen_marker", marker + 1) == std::string::npos);
    }
    puts("PASS export stages 1/2/3 reject and cleanup; stage 4 is a valid checkpoint");
    return 0;
}

// Two actual ExpList readers pause at deterministic, lock-free rendezvous.
// No sampling, root switch, profile write or expiry transition during a trial.
static thread_local int raceRole = -1;
static thread_local int raceHookState = 0;
struct RaceCall {
    HANDLE epochReady, compute, candidateReady, publish;
    ULONGLONG epoch; int stable, candidateCount, listCount, sampleCount, rc;
    bool exportCall; wchar_t out[520];
};
static RaceCall race[2];
static volatile LONG raceFailed = 0;
static void CacheRendezvous(int stage, ULONGLONG epoch, int stable, int count)
{
    if (raceRole < 0 || raceRole > 1) return;
    RaceCall& r = race[raceRole];
    if (stage == 0) {
        if (raceHookState != 0) return;
        raceHookState = 1;
        r.epoch = epoch; SetEvent(r.epochReady);
        if (WaitForSingleObject(r.compute, 5000) != WAIT_OBJECT_0) InterlockedExchange(&raceFailed, 1);
    } else {
        if (raceHookState != 1) return;
        raceHookState = 2;
        r.stable = stable; r.candidateCount = count; SetEvent(r.candidateReady);
        if (WaitForSingleObject(r.publish, 5000) != WAIT_OBJECT_0) InterlockedExchange(&raceFailed, 1);
    }
}
static DWORD WINAPI ReadWorker(void* param)
{
    int role = (int)(INT_PTR)param; raceRole = role; raceHookState = 0;
    if (race[role].exportCall) race[role].rc = ExpExport(race[role].out, 520);
    else {
        NmProfile ps[EXP_PROF_MAX]; race[role].listCount = ExpList(ps, EXP_PROF_MAX);
        race[role].sampleCount = race[role].listCount ? ps[0].samples : -1;
    }
    raceRole = -1; return 0;
}
static int CachePublicationRace(bool exportCaller, int firstEpoch, int firstPublisher)
{
    wchar_t root[MAX_PATH], path[520];
    CHECK(NmTestRoot(L"export_cache_race", root, MAX_PATH) && ExpInit(root));
    long long applied = Now() - 3600;
    std::string csv = std::string(SAMP_HEADER) + "\r\n";
    for (int i = 0; i < 6; ++i) csv += std::to_string(applied + 10 + i) + ",800,500,100,90,3000,20,1,office\r\n";
    _snwprintf_s(path, 520, _TRUNCATE, L"%s\\data\\samples.csv", root); CHECK(Put(path, csv));
    _snwprintf_s(path, 520, _TRUNCATE, L"%s\\data\\params_cache.json", root);
    CHECK(Put(path, "{\"param_version\":\"cache\",\"avail_low_mb\":800,\"standby_purge_mb\":1000,\"cooldown_normal_s\":120}"));
    _snwprintf_s(path, 520, _TRUNCATE, L"%s\\data\\runs.csv", root);
    CHECK(Put(path, "run,applied_at,ver,prev\r\n1," + std::to_string(applied) + ",cache,-\r\n"));
    CHECK(ExpInit(root)); ULONGLONG generation = s_sampGeneration;
    ZeroMemory(race, sizeof(race)); InterlockedExchange(&raceFailed, 0);
    for (int i = 0; i < 2; ++i) {
        race[i].epochReady = CreateEventW(NULL, TRUE, FALSE, NULL);
        race[i].compute = CreateEventW(NULL, TRUE, FALSE, NULL);
        race[i].candidateReady = CreateEventW(NULL, TRUE, FALSE, NULL);
        race[i].publish = CreateEventW(NULL, TRUE, FALSE, NULL);
        CHECK(race[i].epochReady && race[i].compute && race[i].candidateReady && race[i].publish);
    }
    race[0].exportCall = exportCaller; s_expListCacheTestHook = CacheRendezvous;
    HANDLE workers[2] = {};
    workers[firstEpoch] = CreateThread(NULL, 0, ReadWorker, (void*)(INT_PTR)firstEpoch, 0, NULL);
    bool ok = workers[firstEpoch] && WaitForSingleObject(race[firstEpoch].epochReady, 5000) == WAIT_OBJECT_0;
    int secondEpoch = 1 - firstEpoch;
    if (ok) workers[secondEpoch] = CreateThread(NULL, 0, ReadWorker, (void*)(INT_PTR)secondEpoch, 0, NULL);
    ok = ok && workers[secondEpoch] && WaitForSingleObject(race[secondEpoch].epochReady, 5000) == WAIT_OBJECT_0;
    SetEvent(race[0].compute); SetEvent(race[1].compute);
    ok = ok && WaitForSingleObject(race[0].candidateReady, 5000) == WAIT_OBJECT_0 &&
        WaitForSingleObject(race[1].candidateReady, 5000) == WAIT_OBJECT_0;
    SetEvent(race[firstPublisher].publish);
    if (workers[firstPublisher]) ok = WaitForSingleObject(workers[firstPublisher], 5000) == WAIT_OBJECT_0 && ok;
    SetEvent(race[1 - firstPublisher].publish);
    bool joined = true;
    for (int i = 0; i < 2; ++i) if (workers[i]) joined = WaitForSingleObject(workers[i], 10000) == WAIT_OBJECT_0 && joined;
    CHECK(joined); s_expListCacheTestHook = NULL;
    for (int i = 0; i < 2; ++i) {
        if (workers[i]) CloseHandle(workers[i]);
        CloseHandle(race[i].epochReady); CloseHandle(race[i].compute);
        CloseHandle(race[i].candidateReady); CloseHandle(race[i].publish);
    }
    CHECK(ok && raceFailed == 0 && generation == s_sampGeneration && s_sampN == 0);
    CHECK(race[firstEpoch].epoch < race[secondEpoch].epoch && race[0].stable && race[1].stable);
    CHECK(race[0].candidateCount == 6 && race[1].candidateCount == 6);
    CHECK(race[1].listCount == 1 && race[1].sampleCount == 6);
    if (!exportCaller) CHECK(race[0].listCount == 1 && race[0].sampleCount == 6);
    else {
        CHECK(race[0].rc == 1 && race[0].out[0]);
        std::string report, bundle;
        _snwprintf_s(path, 520, _TRUNCATE, L"%s\\report.md", race[0].out); CHECK(ReadAll(path, &report));
        _snwprintf_s(path, 520, _TRUNCATE, L"%s\\bundle.json", race[0].out); CHECK(ReadAll(path, &bundle));
        CHECK(report.find("| 30 | 6 |") != std::string::npos);
        CHECK(bundle.find("\"samples\":6,") != std::string::npos);
    }
    puts(exportCaller ? "PASS real Export/ExpList cache publication race" : "PASS two real ExpList cache publication race");
    return 0;
}

static int BlockedRejectsExport()
{
    wchar_t root[MAX_PATH], csv[520], out[520];
    CHECK(NmTestRoot(L"export_blocked", root, MAX_PATH) && ExpInit(root));
    AddSix(3000); _snwprintf_s(csv, 520, _TRUNCATE, L"%s\\data\\samples.csv", root);
    std::string before; CHECK(ReadAll(csv, &before));
    NmExpTestFailWriteAfter(7); NmExpTestFailRollbackOnce(); AddSix(4000);
    CHECK(s_sampWriteBlocked && s_sampN == 6 && s_sampReadLimit == (long long)before.size());
    std::string uncertain; CHECK(ReadAll(csv, &uncertain) && uncertain.size() == before.size() + 7);
    std::string pending = s_sampPend; ULONGLONG generation = s_sampGeneration;
    std::set<std::wstring> dirs, after; CHECK(ExportDirs(root, &dirs));
    for (int i = 0; i < 2; ++i) {
        wcscpy_s(out, 520, L"must-clear"); CHECK(ExpExport(out, 520) == 0 && !out[0]);
        CHECK(ExportDirs(root, &after) && after == dirs);
        std::string text; CHECK(ReadAll(csv, &text) && text == uncertain);
        CHECK(s_sampN == 6 && s_sampPend == pending && s_sampGeneration == generation);
    }
    puts("PASS uncertain rollback blocks export and preserves original pending/disk");
    return 0;
}
int main()
{
    CHECK(FailureRecovery() == 0); CHECK(GenerationStages() == 0);
    for (int e = 0; e < 2; ++e) for (int epochOrder = 0; epochOrder < 2; ++epochOrder)
        for (int publicationOrder = 0; publicationOrder < 2; ++publicationOrder)
            CHECK(CachePublicationRace(e != 0, epochOrder, publicationOrder) == 0);
    CHECK(BlockedRejectsExport() == 0); // blocked root stays intentionally blocked
    puts("PASS all export consistency and deterministic cache races (private TEMP roots retained)");
    return 0;
}
