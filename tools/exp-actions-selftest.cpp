// 离线单测：动作账 19 列（scen + fz/hf 双指标）、表头迁移、回填不丢列、攒批采样。
// Isolated offline test: creates a unique system-temp root; never uses cwd as data root.
#include <windows.h>
#include <stdio.h>
#include <time.h>
#include <string.h>
#include "../src/nm_exp.h"
#include "test-root.h"

static bool TestPath(const wchar_t* root, const wchar_t* rel, wchar_t* out, size_t cap)
{
    if (!root || !rel || !out || cap == 0) return false;
    return _snwprintf_s(out, cap, _TRUNCATE, L"%s\\%s", root, rel) > 0;
}

static bool WriteT(const wchar_t* root, const wchar_t* rel, const char* s)
{
    wchar_t path[MAX_PATH];
    if (!TestPath(root, rel, path, MAX_PATH)) return false;
    FILE* f = _wfopen(path, L"wb");
    if (!f) { wprintf(L"open fail %ls\n", path); return false; }
    size_t n = strlen(s), wrote = fwrite(s, 1, n, f);
    bool ok = wrote == n && !ferror(f);
    fclose(f);
    return ok;
}

static bool ReadW(const wchar_t* path, char* out, size_t cap)
{
    if (!out || cap == 0) return false;
    out[0] = 0;
    FILE* f = _wfopen(path, L"rb");
    if (!f) return false;
    size_t n = fread(out, 1, cap - 1, f);
    out[n] = 0;
    bool ok = !ferror(f);
    fclose(f);
    return ok;
}

static bool ExportDirEmpty(const wchar_t* path)
{
    DWORD attr = GetFileAttributesW(path);
    if (attr == INVALID_FILE_ATTRIBUTES || !(attr & FILE_ATTRIBUTE_DIRECTORY)) return false;
    wchar_t pattern[MAX_PATH];
    _snwprintf_s(pattern, MAX_PATH, _TRUNCATE, L"%s\\*", path);
    WIN32_FIND_DATAW fd;
    HANDLE h = FindFirstFileW(pattern, &fd);
    if (h == INVALID_HANDLE_VALUE) return false;
    bool empty = true;
    do {
        if (wcscmp(fd.cFileName, L".") && wcscmp(fd.cFileName, L"..")) {
            empty = false;
            break;
        }
    } while (FindNextFileW(h, &fd));
    FindClose(h);
    return empty;
}

static int TestExportSchema(const wchar_t* testRoot)
{
    wchar_t okRoot[MAX_PATH], badRoot[MAX_PATH];
    DWORD tag = GetTickCount();
    _snwprintf_s(okRoot, MAX_PATH, _TRUNCATE, L"%s\\export_ok_%lu", testRoot, (unsigned long)tag);
    _snwprintf_s(badRoot, MAX_PATH, _TRUNCATE, L"%s\\export_bad_%lu", testRoot, (unsigned long)tag);
    if (!CreateDirectoryW(okRoot, NULL) || !CreateDirectoryW(badRoot, NULL)) {
        printf("ASSERT export scratch root creation failed\n");
        return 10;
    }

    static const char actionHeader[] =
        "t0,t1,kind,ver,avail0,sb0,avail1,sb1,cpu_b,cpu_a,cpu_pk,ok,mb,sec,scen,fz0,fz1,hf_b,hf_a";
    static const char actionCsv[] =
        "t0,t1,kind,ver,avail0,sb0,avail1,sb1,cpu_b,cpu_a,cpu_pk,ok,mb,sec,scen,fz0,fz1,hf_b,hf_a\r\n"
        "1,76,clean,test,1500,900,1400,800,20,15,30,1,200,75,heavy,100,300,500,250\r\n";
    static const char ledgerCsv[] =
        "t,kind,target,ok,mb\r\n"
        "999,legacy,wrong-source,0,777\r\n";
    if (!ExpInit(okRoot)) {
        printf("ASSERT export success root init failed\n");
        return 11;
    }
    if (!WriteT(okRoot, L"data\\actions.csv", actionCsv) ||
        !WriteT(okRoot, L"data\\ledger.csv", ledgerCsv)) {
        printf("ASSERT export success fixtures failed\n");
        return 11;
    }
    wchar_t outDir[520], outFile[560];
    if (!ExpExport(outDir, 520) || !outDir[0]) {
        printf("ASSERT valid actions export failed\n");
        return 12;
    }
    _snwprintf_s(outFile, 560, _TRUNCATE, L"%s\\actions.csv", outDir);
    char exported[2048];
    if (!ReadW(outFile, exported, sizeof(exported)) || strcmp(exported, actionCsv)) {
        printf("ASSERT exported actions.csv differs from source actions.csv\n");
        return 13;
    }
    _snwprintf_s(outFile, 560, _TRUNCATE, L"%s\\bundle.json", outDir);
    char bundle[8192];
    if (!ReadW(outFile, bundle, sizeof(bundle)) ||
        !strstr(bundle, actionHeader) ||
        strstr(bundle, "t,kind,target,ok,mb")) {
        printf("ASSERT bundle actions_csv schema/source mismatch\n");
        return 14;
    }

    if (!ExpInit(badRoot)) {
        printf("ASSERT export error root init failed\n");
        return 15;
    }
    if (!WriteT(badRoot, L"data\\actions.csv", "t,kind,target,ok,mb\r\n1,legacy,wrong,0,1\r\n")) {
        printf("ASSERT export error fixture failed\n");
        return 15;
    }
    outDir[0] = 0;
    int rc = ExpExport(outDir, 520);
    wchar_t exportRoot[MAX_PATH];
    _snwprintf_s(exportRoot, MAX_PATH, _TRUNCATE, L"%s\\data\\export", badRoot);
    if (rc != -1 || outDir[0] || !ExportDirEmpty(exportRoot)) {
        printf("ASSERT bad actions schema must return -1 without creating an export directory\n");
        return 16;
    }

    printf("PASS ExpExport actions source/schema validation\n");
    return 0;
}

int main()
{
    wchar_t root[MAX_PATH];
    if (!NmTestRoot(L"actions", root, MAX_PATH)) {
        puts("FAIL could not create unique system-temp root"); return 20;
    }
    if (!ExpInit(root)) { printf("init fail\n"); return 1; }

    long long now = (long long)time(NULL);

    // 1) 两个待结算动作：A 硬缺页下降必须 ok=1；B 同样 FZ 增量但缺页上升必须 ok=0。
    char old[1200];
    _snprintf_s(old, sizeof(old), _TRUNCATE,
        "t0,t1,kind,ver,avail0,sb0,avail1,sb1,cpu_b,cpu_a,cpu_pk,ok,mb,sec,scen\r\n"
        "%lld,-1,clean,optimize,1500,900,-1,-1,-1,-1,-1,-1,512,0,office\r\n"
        "%lld,-1,clean,fast,1500,900,-1,-1,-1,-1,-1,-1,512,0,heavy,200,-1,-1,-1\r\n",
        now - 200, now - 100);
    if (!WriteT(root, L"data\\actions.csv", old)) { puts("FAIL write action fixture"); return 24; }

    // 2) 两段独立窗口，最新样本越过两个 t0+75，避免误走“文件落后”分支。
    char smp[6000]; int off = 0;
    off += _snprintf_s(smp + off, sizeof(smp) - off, _TRUNCATE,
        "t,avail,standby,free,hardfault,commit,cpu,queue\r\n");
    const int dt[] = { -60, -30, 20, 40, 70, 80 };
    const int hfA[] = { 2000, 1800, 900, 800, 700, 650 };
    const int hfB[] = { 1000, 1100, 2000, 2100, 2200, 2300 };
    for (int a = 0; a < 2; ++a)
    {
        long long t0 = now - 200 + a * 100;
        for (int i = 0; i < 6; ++i)
            off += _snprintf_s(smp + off, sizeof(smp) - off, _TRUNCATE,
                "%lld,%d,%d,%d,%d,%d,%d,%d\r\n", t0 + dt[i], 1500, 800,
                dt[i] < 0 ? 200 : 720, a == 0 ? hfA[i] : hfB[i], 12000, 50, 2);
    }
    if (!WriteT(root, L"data\\samples.csv", smp)) { puts("FAIL write sample fixture"); return 25; }

    ExpActFinalize();
    printf("--- after finalize (A must ok=1, B must ok=0) ---\n");
    char actBuf[5000] = { 0 };
    wchar_t actionPath[MAX_PATH], samplePath[MAX_PATH];
    if (!TestPath(root, L"data\\actions.csv", actionPath, MAX_PATH) ||
        !TestPath(root, L"data\\samples.csv", samplePath, MAX_PATH)) {
        puts("FAIL fixture read path too long"); return 26;
    }
    FILE* f = _wfopen(actionPath, L"rb");
    if (f) { fread(actBuf, 1, sizeof(actBuf) - 1, f); fclose(f); printf("%s\n", actBuf); }
    if (!strstr(actBuf, ",1,512,75,office,") || !strstr(actBuf, ",0,512,75,heavy,"))
    { printf("ASSERT joint ok/mb failed\n"); return 2; }

    // 3) 新开一行（19 列）：Begin+End 必须写全，且 mb 口径由调用方给
    ExpActBegin("clean", "optimize", 1500, 900, 200, "heavy");
    Sleep(10);
    printf("act end=%d\n", ExpActEnd(-1, 600));
    f = _wfopen(actionPath, L"rb");
    if (f) { char b[5000] = { 0 }; fread(b, 1, sizeof(b) - 1, f); fclose(f); printf("%s\n", b); }

    for (int i = 0; i < 8; ++i) ExpSample(1000 + i, 800, 40, 0, 12000, 55, 3, "heavy");
    ExpSampleFlush();
    char sampBuf[6000] = { 0 };
    f = _wfopen(samplePath, L"rb");
    if (f) { fread(sampBuf, 1, sizeof(sampBuf) - 1, f); fclose(f); }
    if (!strstr(sampBuf, "cpu,queue,scen") || !strstr(sampBuf, ",2,-\r\n"))
    { printf("ASSERT samples scen migration failed\n"); return 3; }
    int exportRc = TestExportSchema(root);
    if (exportRc) return exportRc;
    printf("PASS joint ok/mb + samples scen migration\n");
    char rootUtf8[MAX_PATH * 4];
    if (WideCharToMultiByte(CP_UTF8, 0, root, -1, rootUtf8, sizeof(rootUtf8), NULL, NULL) > 0)
        printf("Isolated fixture root: %s\n", rootUtf8);
    return 0;
}
