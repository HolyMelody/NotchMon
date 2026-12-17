// ============================================================================
//  nm_exp.cpp —— 策略实验闭环的落盘层（实现见 nm_exp.h 顶部说明）
//  ---------------------------------------------------------------------------
//  取舍：不引 JSON 库（exe 每 KB 都要算），只认本机自己产出的定长键；
//  不用 std::filesystem（MinGW 版本差异大），路径全走 Win32 + 宽字符。
// ============================================================================
#include "nm_exp.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <math.h>
#include <time.h>
#include <string>
#include <vector>
#include <algorithm>

// ---------------------------------------------------------------------------
// 路径与文件小工具
// ---------------------------------------------------------------------------
static wchar_t s_root[260] = { 0 };
static bool    s_ready = false;
static long long s_actT0 = 0;        // 本进程最近一次 ExpActBegin 开出的那一行的 t0（收尾只认它）

static void P(wchar_t* b, int cap, const wchar_t* rel)
{
    _snwprintf_s(b, cap, _TRUNCATE, L"%s\\%s", s_root, rel);
}

static bool Exists(const wchar_t* p)
{
    return GetFileAttributesW(p) != INVALID_FILE_ATTRIBUTES;
}

// 本机 MinGW 的宽格式里 %s 只吃宽串，窄串得自己转
static void Wz(const char* s, wchar_t* out, int cap)
{
    int i = 0;
    if (cap <= 0) return;
    while (s && s[i] && i < cap - 1) { out[i] = (wchar_t)(unsigned char)s[i]; ++i; }
    out[i] = 0;
}

static void MkDir(const wchar_t* rel)
{
    wchar_t p[520];
    P(p, 520, rel);
    CreateDirectoryW(p, NULL);
}

static long long FileSize(const wchar_t* p)
{
    WIN32_FILE_ATTRIBUTE_DATA d;
    if (!GetFileAttributesExW(p, GetFileExInfoStandard, &d)) return 0;
    LARGE_INTEGER li; li.LowPart = d.nFileSizeLow; li.HighPart = d.nFileSizeHigh;
    return li.QuadPart;
}

static bool ReadAll(const wchar_t* path, std::string* out, long long maxBytes = -1)
{
    HANDLE f = CreateFileW(path, GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE,
                           NULL, OPEN_EXISTING, 0, NULL);
    if (f == INVALID_HANDLE_VALUE) return false;
    DWORD n = 0;
    out->clear();
    char buf[4096];
    bool ok = true;
    for (;;)
    {
        DWORD take = sizeof(buf);
        if (maxBytes >= 0)
        {
            if ((long long)out->size() >= maxBytes) break;
            take = (DWORD)std::min<long long>(take, maxBytes - (long long)out->size());
        }
        if (!ReadFile(f, buf, take, &n, NULL)) { ok = false; break; }
        if (!n) break;
        out->append(buf, n);
    }
    CloseHandle(f);
    if (!ok) { out->clear(); return false; }
    // 外部编辑器（PowerShell / 记事本）写出的 CSV 可能带 UTF-8 BOM，
    // 不剥掉的话首行表头会被当成一条版本记录，表里多出「﻿ver」这种假行
    if (out->size() >= 3 && (unsigned char)out->at(0) == 0xEF &&
        (unsigned char)out->at(1) == 0xBB && (unsigned char)out->at(2) == 0xBF)
        out->erase(0, 3);
    return true;
}

static bool WriteAll(const wchar_t* path, const std::string& s, bool durable = false)
{
    wchar_t tmp[520];
    _snwprintf_s(tmp, 520, _TRUNCATE, L"%s.tmp", path);
    HANDLE f = CreateFileW(tmp, GENERIC_WRITE, 0, NULL, CREATE_ALWAYS, 0, NULL);
    if (f == INVALID_HANDLE_VALUE) return false;
    size_t offset = 0; bool ok = true;
    while (offset < s.size())
    {
        DWORD chunk = (DWORD)std::min<size_t>(s.size() - offset, 0x7ffff000u), n = 0;
        if (!WriteFile(f, s.data() + offset, chunk, &n, NULL) || !n || n > chunk)
        { ok = false; break; }
        offset += n;
    }
    if (ok && durable) ok = FlushFileBuffers(f) != 0;
    if (!CloseHandle(f)) ok = false;
    if (ok) ok = MoveFileExW(tmp, path, MOVEFILE_REPLACE_EXISTING) != 0;
    if (!ok) DeleteFileW(tmp);
    return ok;
}

static void AppendLine(const wchar_t* path, const std::string& s, long long capBytes)
{
    if (capBytes > 0 && FileSize(path) > capBytes) return;   // 超限就不再长，靠导出取走
    FILE* f = _wfopen(path, L"ab");
    if (!f) return;
    fwrite(s.data(), 1, s.size(), f);
    fclose(f);
}

static long long Now()
{
    return (long long)time(NULL);
}

// "p20261213123000" → 本地时间；失败返回 0
static long long VerTime(const char* ver)
{
    if (!ver || ver[0] != 'p' || strlen(ver) < 15) return 0;
    struct tm tmv; ZeroMemory(&tmv, sizeof(tmv));
    const char* s = ver + 1;
    tmv.tm_year = atoi(std::string(s, 4).c_str()) - 1900;
    tmv.tm_mon  = atoi(std::string(s + 4, 2).c_str()) - 1;
    tmv.tm_mday = atoi(std::string(s + 6, 2).c_str());
    tmv.tm_hour = atoi(std::string(s + 8, 2).c_str());
    tmv.tm_min  = atoi(std::string(s + 10, 2).c_str());
    tmv.tm_sec  = atoi(std::string(s + 12, 2).c_str());
    tmv.tm_isdst = -1;
    time_t v = mktime(&tmv);
    return (v > 0) ? (long long)v : 0;
}

static void FmtTime(long long t, const char* fmt, char* out, int cap)
{
    time_t tt = (time_t)t;
    struct tm* m = localtime(&tt);
    if (!m) { if (cap > 0) out[0] = 0; return; }
    strftime(out, (size_t)cap, fmt, m);
}

// ---------------------------------------------------------------------------
// JSON：只认本机自己的定长键（"key": <int>）
// ---------------------------------------------------------------------------
static bool JInt(const std::string& js, const char* key, int* out)
{
    std::string pat = std::string("\"") + key + "\":";
    size_t q = js.find(pat);
    if (q == std::string::npos) return false;
    q += pat.size();
    while (q < js.size() && (js[q] == ' ' || js[q] == '\t')) ++q;
    if (q >= js.size()) return false;
    *out = atoi(js.c_str() + q);
    return true;
}

static bool JNum(const std::string& js, const char* key, double* out)
{
    std::string pat = std::string("\"") + key + "\":";
    size_t q = js.find(pat);
    if (q == std::string::npos) return false;
    q += pat.size();
    while (q < js.size() && (js[q] == ' ' || js[q] == '\t')) ++q;
    if (q >= js.size()) return false;
    *out = atof(js.c_str() + q);
    return true;
}

// 老版本快照只写 standby_purge_pct，没有 mb 键：应用前补一个，
// 免得 LoadGuardCfg 取不到值只能回落到 ini
static void EnsureStandbyMb(std::string* js)
{
    if (js->find("\"standby_purge_mb\":") != std::string::npos) return;
    double pct = 0; int ram = 0, v = 0;
    if (!JNum(*js, "standby_purge_pct", &pct)) return;
    if (!JInt(*js, "ram_mb", &ram) || ram <= 0) return;
    v = (int)lround(pct * ram);
    if (v < 50) v = 50;
    if (v > 8000) v = 8000;
    js->insert(js->find("\"cooldown_normal_s\":"), std::string("\"standby_purge_mb\":") + std::to_string(v) + ",\r\n                ");
}

static bool JSet(std::string* js, const char* key, int v)
{
    std::string pat = std::string("\"") + key + "\":";
    size_t q = js->find(pat);
    if (q == std::string::npos) return false;
    size_t a = q + pat.size();
    while (a < js->size() && (js->at(a) == ' ' || js->at(a) == '\t')) ++a;
    size_t b = a;
    if (b < js->size() && (js->at(b) == '-' || js->at(b) == '+')) ++b;
    while (b < js->size() && js->at(b) >= '0' && js->at(b) <= '9') ++b;
    if (b == a) return false;
    char nb[24]; _snprintf_s(nb, sizeof(nb), _TRUNCATE, "%d", v);
    js->replace(a, b - a, nb);
    return true;
}

// ---------------------------------------------------------------------------
// profiles.csv：ver,src,when,pinned,note
// ---------------------------------------------------------------------------
struct Row
{
    char ver[28];
    char src[10];
    char when[24];
    char note[40];
    long long created;
    int pinned;
};

static void SplitCSV(const std::string& line, std::vector<std::string>* out)
{
    out->clear();
    std::string cur;
    for (size_t i = 0; i < line.size(); ++i) {
        char c = line[i];
        if (c == ',') { out->push_back(cur); cur.clear(); }
        else if (c != '\r' && c != '\n') cur.push_back(c);
    }
    out->push_back(cur);
}

static int LoadProfiles(Row* rows, int cap)
{
    wchar_t p[520]; P(p, 520, L"data\\profiles.csv");
    std::string js;
    int n = 0;
    if (ReadAll(p, &js)) {
        size_t pos = 0;
        bool head = true;
        while (pos < js.size() && n < cap) {
            size_t e = js.find('\n', pos);
            if (e == std::string::npos) e = js.size();
            std::string line = js.substr(pos, e - pos);
            pos = e + 1;
            if (head) { head = false; if (line.find("ver,") == 0) continue; }
            if (line.size() < 8) continue;
            std::vector<std::string> c;
            SplitCSV(line, &c);
            if (c.size() < 4) continue;
            Row& r = rows[n];
            ZeroMemory(&r, sizeof(r));
            strncpy_s(r.ver, sizeof(r.ver), c[0].c_str(), _TRUNCATE);
            strncpy_s(r.src, sizeof(r.src), c[1].c_str(), _TRUNCATE);
            strncpy_s(r.when, sizeof(r.when), c[2].c_str(), _TRUNCATE);
            r.pinned = atoi(c[3].c_str());
            if (c.size() > 4) strncpy_s(r.note, sizeof(r.note), c[4].c_str(), _TRUNCATE);
            r.created = VerTime(r.ver);
            ++n;
        }
    }
    return n;
}

static void SaveProfiles(Row* rows, int n)
{
    std::string s = "ver,src,when,pinned,note\r\n";
    for (int i = 0; i < n; ++i) {
        char line[160];
        _snprintf_s(line, sizeof(line), _TRUNCATE, "%s,%s,%s,%d,%s\r\n",
                    rows[i].ver, rows[i].src, rows[i].when, rows[i].pinned, rows[i].note);
        s += line;
    }
    wchar_t p[520]; P(p, 520, L"data\\profiles.csv");
    WriteAll(p, s);
}

static int FindRow(Row* rows, int n, const char* ver)
{
    for (int i = 0; i < n; ++i) if (_stricmp(rows[i].ver, ver) == 0) return i;
    return -1;
}

// 扫描 data\params_*.json，补进 profiles.csv（老的体检产物也进策略库）
static void ScanProfiles(Row* rows, int* nIn)
{
    int n = *nIn;
    wchar_t pat[520]; P(pat, 520, L"data\\params_*.json");
    WIN32_FIND_DATAW fd;
    HANDLE h = FindFirstFileW(pat, &fd);
    if (h == INVALID_HANDLE_VALUE) return;
    do {
        if (fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) continue;
        const wchar_t* nm = fd.cFileName;
        char ver[28] = { 0 };
        // params_p2026....json / params_imp_2026....json
        const wchar_t* u = wcsstr(nm, L"params_");
        if (!u) continue;
        u += 7;
        int k = 0;
        while (*u && *u != L'.' && k < 27) {
            if (*u < 128) ver[k++] = (char)*u;   // 文件名原样保留（imp_ 是小写）
            ++u;
        }
        ver[k] = 0;
        if (k < 4) continue;
        if (FindRow(rows, n, ver) >= 0) continue;
        if (n >= EXP_PROF_MAX) continue;
        Row& r = rows[n];
        ZeroMemory(&r, sizeof(r));
        strncpy_s(r.ver, sizeof(r.ver), ver, _TRUNCATE);
        strncpy_s(r.src, sizeof(r.src), (strncmp(ver, "IMP", 3) == 0) ? "import" : "probe", _TRUNCATE);
        long long t = VerTime(ver);
        r.created = t;
        if (t > 0) FmtTime(t, "%Y-%m-%d %H:%M", r.when, (int)sizeof(r.when));
        r.pinned = 0;
        ++n;
    } while (FindNextFileW(h, &fd));
    FindClose(h);
    *nIn = n;
}

// 保留：最近 50 份 + 钉住永久。删的是 params 文件，不动 runs.csv（历史不灭）。
int ExpRetention(void)
{
    Row rows[EXP_PROF_MAX + 16];
    int n = LoadProfiles(rows, EXP_PROF_MAX + 16);
    ScanProfiles(rows, &n);
    if (n <= 50) return 0;
    std::vector<int> idx;
    for (int i = 0; i < n; ++i) if (!rows[i].pinned) idx.push_back(i);
    std::sort(idx.begin(), idx.end(), [&](int a, int b) { return rows[a].created < rows[b].created; });
    int kill = (int)idx.size() - 50;
    int done = 0;
    for (int i = 0; i < kill && i < (int)idx.size(); ++i) {
        wchar_t p[520], vw[40];
        Wz(rows[idx[i]].ver, vw, 40);
        _snwprintf_s(p, 520, _TRUNCATE, L"%s\\data\\params_%s.json", s_root, vw);
        if (Exists(p) && DeleteFileW(p)) ++done;
    }
    return done;
}

// ---------------------------------------------------------------------------
// runs.csv：run,applied_at,ver,prev
// ---------------------------------------------------------------------------
struct Run
{
    char ver[28];
    char prev[28];
    long long t;
};

static int LoadRuns(Run* out, int cap, char* cur, int curCap)
{
    wchar_t p[520]; P(p, 520, L"data\\runs.csv");
    std::string js;
    int n = 0;
    if (cur && curCap > 0) cur[0] = 0;
    if (!ReadAll(p, &js)) return 0;
    size_t pos = 0;
    bool head = true;
    while (pos < js.size()) {
        size_t e = js.find('\n', pos);
        if (e == std::string::npos) e = js.size();
        std::string line = js.substr(pos, e - pos);
        pos = e + 1;
        if (head) { head = false; if (line.find("run,") == 0) continue; }
        if (line.size() < 8) continue;
        std::vector<std::string> c;
        SplitCSV(line, &c);
        if (c.size() < 4) continue;
        if (n < cap) {
            ZeroMemory(&out[n], sizeof(out[n]));
            strncpy_s(out[n].ver, sizeof(out[n].ver), c[2].c_str(), _TRUNCATE);
            strncpy_s(out[n].prev, sizeof(out[n].prev), c[3].c_str(), _TRUNCATE);
            out[n].t = _atoi64(c[1].c_str());
            ++n;
        }
        if (cur && curCap > 0) strncpy_s(cur, (size_t)curCap, c[2].c_str(), _TRUNCATE);
    }
    return n;
}

// ---------------------------------------------------------------------------
// 采样：t,avail,standby,free,hardfault,commit,cpu,queue
// ---------------------------------------------------------------------------
struct Samp
{
    long long t;
    int avail, standby, free, hf, commit, cpu, queue;
};

#ifdef NM_EXP_SELFTEST
// Test-only rendezvous points; hooks execute outside sample/cache locks.
static void (*s_expListCacheTestHook)(int stage, ULONGLONG epoch, int stable, int count) = NULL;
#define NM_EXP_LIST_TEST_HOOK(stage, epoch, stable, count) do { if (s_expListCacheTestHook) s_expListCacheTestHook((stage), (epoch), (stable), (count)); } while (0)
#else
#define NM_EXP_LIST_TEST_HOOK(stage, epoch, stable, count) ((void)0)
#endif

static CRITICAL_SECTION* SampCs(void)
{
    static CRITICAL_SECTION cs;
    static bool once = (InitializeCriticalSection(&cs), true);
    (void)once;
    return &cs;
}

// Under SampCs: an uncertain append must not be read again beside pending.
static long long s_sampReadLimit = -1;
static int LoadSamples(Samp* out, int cap, bool* readStable = NULL)
{
    if (readStable) *readStable = false;
    wchar_t p[520]; P(p, 520, L"data\\samples.csv");
    if (!out || cap <= 0) return 0;
    // LabTickIo asks for ExpList and ExpCurve in the same refresh. Keep one
    // bounded decoded tail so those readers do not parse the full CSV twice.
    // The key includes the data root, byte size, and NTFS last-write time;
    // cache publication is skipped if the file changes while it is read.
    CRITICAL_SECTION* cs = SampCs();
    static std::vector<Samp> cache;
    static wchar_t cachePath[520] = { 0 };
    static ULONGLONG cacheSize = 0;
    static FILETIME cacheWrite = {};
    static bool cacheValid = false;
    static long long cacheReadLimit = -1;

    EnterCriticalSection(cs);
    WIN32_FILE_ATTRIBUTE_DATA before = {};
    if (!GetFileAttributesExW(p, GetFileExInfoStandard, &before))
    {
        DWORD error = GetLastError();
        if (readStable) *readStable = error == ERROR_FILE_NOT_FOUND || error == ERROR_PATH_NOT_FOUND;
        cacheValid = false;
        cache.clear();
        LeaveCriticalSection(cs);
        return 0;
    }
    ULONGLONG size = ((ULONGLONG)before.nFileSizeHigh << 32) | before.nFileSizeLow;
    bool sameKey = cacheValid && cacheReadLimit == s_sampReadLimit && _wcsicmp(cachePath, p) == 0 &&
        cacheSize == size && cacheWrite.dwLowDateTime == before.ftLastWriteTime.dwLowDateTime &&
        cacheWrite.dwHighDateTime == before.ftLastWriteTime.dwHighDateTime;
    if (sameKey)
    {
        if (readStable) *readStable = true;
        int n = (int)cache.size();
        int take = (n < cap) ? n : cap;
        if (take > 0) memcpy(out, cache.data() + (n - take), (size_t)take * sizeof(Samp));
        LeaveCriticalSection(cs);
        return take;
    }

    std::string js;
    if (!ReadAll(p, &js, s_sampReadLimit))
    {
        cacheValid = false;
        cache.clear();
        LeaveCriticalSection(cs);
        return 0;
    }
    // Parse at most the last 20,000 physical rows. Include an unterminated
    // final row in the count so cap=1 always selects the actual newest row.
    const int keep = 20000;
    std::vector<Samp> decoded;
    int total = 0;
    for (size_t i = 0; i < js.size(); ++i) if (js[i] == '\n') ++total;
    if (!js.empty() && js.back() != '\n') ++total;
    int skip = (total > keep) ? total - keep : 0;
    size_t pos = 0; int seen = 0;
    bool head = true;
    while (pos < js.size()) {
        size_t e = js.find('\n', pos);
        if (e == std::string::npos) e = js.size();
        std::string line = js.substr(pos, e - pos);
        pos = e + 1;
        ++seen;
        if (head) { head = false; if (line.find("t,") == 0) continue; }
        if (seen <= skip) continue;
        if (line.size() < 8) continue;
        std::vector<std::string> c;
        SplitCSV(line, &c);
        if (c.size() < 8) continue;
        Samp s = {};
        s.t = _atoi64(c[0].c_str());
        s.avail = atoi(c[1].c_str());
        s.standby = atoi(c[2].c_str());
        s.free = atoi(c[3].c_str());
        s.hf = atoi(c[4].c_str());
        s.commit = atoi(c[5].c_str());
        s.cpu = atoi(c[6].c_str());
        s.queue = atoi(c[7].c_str());
        decoded.push_back(s);
    }
    WIN32_FILE_ATTRIBUTE_DATA after = {};
    bool stable = GetFileAttributesExW(p, GetFileExInfoStandard, &after) &&
        before.nFileSizeLow == after.nFileSizeLow && before.nFileSizeHigh == after.nFileSizeHigh &&
        before.ftLastWriteTime.dwLowDateTime == after.ftLastWriteTime.dwLowDateTime &&
        before.ftLastWriteTime.dwHighDateTime == after.ftLastWriteTime.dwHighDateTime;
    int result = stable ? (int)decoded.size() : 0;
    if (readStable) *readStable = stable;
    if (stable)
    {
        cache.swap(decoded);
        wcsncpy_s(cachePath, 520, p, _TRUNCATE);
        cacheSize = size;
        cacheReadLimit = s_sampReadLimit;
        cacheWrite = after.ftLastWriteTime;
        cacheValid = true;
    }
    else cacheValid = false;
    int take = (result < cap) ? result : cap;
    if (take > 0) memcpy(out, cache.data() + (result - take), (size_t)take * sizeof(Samp));
    LeaveCriticalSection(cs);
    return take;
}

static const char* SAMP_HEADER = "t,avail,standby,free,hardfault,commit,cpu,queue,scen";
// 动作账表头：前 19 列维持 5.10.23 口径不变；尾部 9 列为步骤 4 冻结的响应测量列。
// 列序：…,hf_a,resp_input,resp_fg,resp_show,resp_done,resp_level,resp_probe_ms,resp_status,resp_dropped,resp_source
static const char* ACT_HEADER = "t0,t1,kind,ver,avail0,sb0,avail1,sb1,cpu_b,cpu_a,cpu_pk,ok,mb,sec,scen,fz0,fz1,hf_b,hf_a,resp_input,resp_fg,resp_show,resp_done,resp_level,resp_probe_ms,resp_status,resp_dropped,resp_source";
static const int ACT_COLS_OLD = 19;   // 5.10.23 老表头列数（老数据迁移兼容）
static const int ACT_COLS = 28;       // 当前表头列数（19 + 9 响应列）

static bool ActHeaderOld(const std::string& head);
static bool s_sampWriteBlocked = false; // SampCs() owns writes and pending state
static wchar_t s_sampSchemaRoot[260] = { 0 };

#ifdef NM_EXP_SELFTEST
static LONG s_testShortWriteAfter = -1;
static bool s_testFailFlushOnce = false;
static bool s_testFailCloseOnce = false;
static bool s_testFailRollbackOnce = false;
#endif

static bool SampleWrite(HANDLE f, const void* data, DWORD size, DWORD* written)
{
#ifdef NM_EXP_SELFTEST
    if (s_testShortWriteAfter >= 0)
    {
        if (s_testShortWriteAfter == 0)
        {
            s_testShortWriteAfter = -1;
            *written = 0; SetLastError(ERROR_DISK_FULL); return false;
        }
        DWORD take = (DWORD)s_testShortWriteAfter < size ? (DWORD)s_testShortWriteAfter : size;
        BOOL ok = WriteFile(f, data, take, written, NULL);
        if (ok) s_testShortWriteAfter -= (LONG)*written;
        return ok != 0;
    }
#endif
    return WriteFile(f, data, size, written, NULL) != 0;
}

static bool SampleFlush(HANDLE f)
{
#ifdef NM_EXP_SELFTEST
    if (s_testFailFlushOnce)
    {
        s_testFailFlushOnce = false; SetLastError(ERROR_WRITE_FAULT); return false;
    }
#endif
    return FlushFileBuffers(f) != 0;
}

static bool SampleClose(HANDLE f)
{
    bool ok = CloseHandle(f) != 0;
#ifdef NM_EXP_SELFTEST
    if (s_testFailCloseOnce)
    {
        s_testFailCloseOnce = false; SetLastError(ERROR_WRITE_FAULT); return false;
    }
#endif
    return ok;
}

static bool SampleRollback(HANDLE f, const LARGE_INTEGER& originalSize)
{
#ifdef NM_EXP_SELFTEST
    if (s_testFailRollbackOnce)
    {
        s_testFailRollbackOnce = false; SetLastError(ERROR_WRITE_FAULT); return false;
    }
#endif
    LARGE_INTEGER pos = originalSize;
    return SetFilePointerEx(f, pos, NULL, FILE_BEGIN) && SetEndOfFile(f) && SampleFlush(f);
}

#ifdef NM_EXP_SELFTEST
extern "C" void NmExpTestFailWriteAfter(LONG bytes) { s_testShortWriteAfter = bytes; }
extern "C" void NmExpTestFailFlushOnce(void) { s_testFailFlushOnce = true; }
extern "C" void NmExpTestFailCloseOnce(void) { s_testFailCloseOnce = true; }
extern "C" void NmExpTestFailRollbackOnce(void) { s_testFailRollbackOnce = true; }
#endif

// One writer owns samples.csv. Keep the batch pending unless the whole append
// was flushed and the handle closed. A failed partial append is truncated back
// to its original EOF; if that cannot be confirmed, fail closed to avoid retry
// duplicates while still exposing the pending rows to ExpCurve.
static bool AppendSamplesTransactional(const wchar_t* path, const std::string& data, long long capBytes)
{
    if (s_sampWriteBlocked || data.empty()) return false;
    HANDLE f = CreateFileW(path, GENERIC_READ | GENERIC_WRITE, FILE_SHARE_READ, NULL,
                           OPEN_ALWAYS, FILE_ATTRIBUTE_NORMAL, NULL);
    if (f == INVALID_HANDLE_VALUE) return false;
    LARGE_INTEGER original = {};
    if (!GetFileSizeEx(f, &original) || (capBytes > 0 && original.QuadPart > capBytes))
    {
        if (!SampleClose(f)) s_sampWriteBlocked = true;
        return false;
    }
    LARGE_INTEGER end = original;
    if (!SetFilePointerEx(f, end, NULL, FILE_BEGIN))
    {
        if (!SampleClose(f)) s_sampWriteBlocked = true;
        return false;
    }
    // Header and first batch share the same handle and rollback boundary. This
    // also handles a file removed/truncated after schema validation.
    std::string firstBatch;
    if (!original.QuadPart) firstBatch = std::string(SAMP_HEADER) + "\r\n" + data;
    const std::string& bytes = original.QuadPart ? data : firstBatch;
    size_t offset = 0;
    bool ok = true;
    while (offset < bytes.size())
    {
        DWORD chunk = (DWORD)((bytes.size() - offset) > 0x7ffff000u ? 0x7ffff000u : bytes.size() - offset);
        DWORD written = 0;
        if (!SampleWrite(f, bytes.data() + offset, chunk, &written) || written == 0 || written > chunk)
        { ok = false; break; }
        offset += written;
    }
    if (ok) ok = SampleFlush(f);
    if (!ok)
    {
        bool rolledBack = SampleRollback(f, original);
        bool closed = SampleClose(f);
        if (!rolledBack || !closed) { s_sampWriteBlocked = true; s_sampReadLimit = original.QuadPart; }
        return false;
    }
    if (!SampleClose(f))
    {
        // Close failure leaves commit status ambiguous. Reopen exclusively and
        // roll back if possible; otherwise block retries to prevent duplicates.
        HANDLE repair = CreateFileW(path, GENERIC_READ | GENERIC_WRITE, FILE_SHARE_READ, NULL,
                                    OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, NULL);
        bool rolledBack = false, closed = false;
        if (repair != INVALID_HANDLE_VALUE)
        {
            rolledBack = SampleRollback(repair, original);
            closed = SampleClose(repair);
        }
        if (!rolledBack || !closed) { s_sampWriteBlocked = true; s_sampReadLimit = original.QuadPart; }
        return false;
    }
    return true;
}

static bool ActionCsvSchemaOk(const std::string& text)
{
    size_t pos = 0;
    bool hasHeader = false;
    while (pos < text.size())
    {
        size_t e = text.find('\n', pos);
        if (e == std::string::npos) e = text.size();
        std::string line = text.substr(pos, e - pos);
        if (!line.empty() && line[line.size() - 1] == '\r') line.erase(line.size() - 1);
        pos = (e < text.size()) ? e + 1 : text.size();
        if (line.empty()) continue;
        if (!hasHeader)
        {
            // 表头必须是当前表；5.10.23 的 19 列老表头仍判通过（读入口就地迁移补齐尾部哨兵）。
            if (line != ACT_HEADER && !ActHeaderOld(line)) return false;
            hasHeader = true;
            continue;
        }
        std::vector<std::string> c;
        SplitCSV(line, &c);
        // 新行必须 28 列；老行（19 列）作为遗留格式容忍，导出原样保留，不反推测量值。
        if (c.size() != ACT_COLS && c.size() != ACT_COLS_OLD) return false;
    }
    return hasHeader;
}

static bool ExpExportCleanup(const wchar_t* dir)
{
    static const wchar_t* files[] = {
        L"actions.csv", L"report.md", L"bundle.json", L"samples.csv",
        L"actions.csv.tmp", L"report.md.tmp", L"bundle.json.tmp", L"samples.csv.tmp"
    };
    bool ok = true;
    for (size_t i = 0; i < sizeof(files) / sizeof(files[0]); ++i)
    {
        wchar_t p[560];
        _snwprintf_s(p, 560, _TRUNCATE, L"%s\\%s", dir, files[i]);
        if (!DeleteFileW(p)) {
            DWORD error = GetLastError();
            if (error != ERROR_FILE_NOT_FOUND && error != ERROR_PATH_NOT_FOUND) ok = false;
        }
    }
    if (!RemoveDirectoryW(dir)) {
        DWORD error = GetLastError();
        if (error != ERROR_FILE_NOT_FOUND && error != ERROR_PATH_NOT_FOUND) ok = false;
    }
    if (!ok) OutputDebugStringW(L"NotchMon: ExpExport cleanup left a partial export directory\n");
    return ok;
}

// 第 9 列只追加情境；旧行没有前台证据，补 "-"，绝不反推 office。
static bool SamplesSchema(void)
{
    static bool once = false;
    if (!s_ready) return false;
    wchar_t p[520]; P(p, 520, L"data\\samples.csv");
    if (once && _wcsicmp(s_sampSchemaRoot, s_root) == 0) return true;
    // New/empty files get their header with the first batch transaction.
    if (!Exists(p) || FileSize(p) == 0) return true;
    std::string text;
    if (!ReadAll(p, &text)) return false;
    size_t he = text.find('\n');
    std::string head = text.substr(0, he);
    if (head.find("scen") != std::string::npos) { once = true; wcsncpy_s(s_sampSchemaRoot, 260, s_root, _TRUNCATE); return true; }

    std::string out = std::string(SAMP_HEADER) + "\r\n";
    size_t pos = (he == std::string::npos) ? text.size() : he + 1;
    while (pos < text.size())
    {
        size_t e = text.find('\n', pos);
        if (e == std::string::npos) e = text.size();
        std::string line = text.substr(pos, e - pos);
        if (!line.empty() && line[line.size() - 1] == '\r') line.erase(line.size() - 1);
        if (!line.empty())
        {
            std::vector<std::string> c; SplitCSV(line, &c);
            if (c.size() < 8) return false;       // 畸形行不删、不猜，整份保留到下次人工核查
            while (c.size() < 9) c.push_back("-");
            if (c.size() != 9) return false;      // 加列断言：不允许静默写出两种行宽
            for (size_t i = 0; i < c.size(); ++i) { if (i) out += ","; out += c[i]; }
            out += "\r\n";
        }
        pos = e + 1;
    }
    bool ok = WriteAll(p, out, true);
    if (ok) { once = true; wcsncpy_s(s_sampSchemaRoot, 260, s_root, _TRUNCATE); }
    return ok;
}

// 采样缓冲（文件级静态：ExpSample 攒、ExpSampleFlush 落，两者共用同一份）
static std::string s_sampPend;
static int         s_sampN = 0;
static long long   s_sampAt = 0;
static volatile LONG64 s_latestSampleAt = 0;
// Changes whenever pending samples are added or drained. Unlike the timestamp,
// this also distinguishes multiple samples recorded in the same second.
static ULONGLONG s_sampGeneration = 0; // protected by SampCs()
static bool SamplesSchema(void);
static bool AppendSamplesTransactional(const wchar_t* path, const std::string& data, long long capBytes);

static bool ExpSampleFlushImpl(void)
{
    if (!s_ready) return false;
    if (s_sampN == 0) return true;
    if (s_sampWriteBlocked || !SamplesSchema()) return false;
    wchar_t p[520]; P(p, 520, L"data\\samples.csv");
    if (!AppendSamplesTransactional(p, s_sampPend, 16LL * 1024 * 1024)) return false;
    s_sampPend.clear();
    s_sampN = 0;
    s_sampAt = Now();
    ++s_sampGeneration;
    return true;
}

static int LoadPendingSamples(Samp* out, int cap)
{
    if (!out || cap <= 0 || s_sampPend.empty()) return 0;
    std::vector<Samp> tail;
    tail.reserve((size_t)cap);
    size_t ring = 0, pos = 0;
    while (pos < s_sampPend.size()) {
        size_t e = s_sampPend.find('\n', pos);
        if (e == std::string::npos) e = s_sampPend.size();
        std::string line = s_sampPend.substr(pos, e - pos);
        pos = (e < s_sampPend.size()) ? e + 1 : e;
        if (!line.empty() && line[line.size() - 1] == '\r') line.erase(line.size() - 1);
        if (line.empty()) continue;
        std::vector<std::string> c; SplitCSV(line, &c);
        if (c.size() < 8 || _atoi64(c[0].c_str()) <= 0) continue;
        Samp s = {};
        s.t = _atoi64(c[0].c_str()); s.avail = atoi(c[1].c_str());
        s.standby = atoi(c[2].c_str()); s.free = atoi(c[3].c_str());
        s.hf = atoi(c[4].c_str()); s.commit = atoi(c[5].c_str());
        s.cpu = atoi(c[6].c_str()); s.queue = atoi(c[7].c_str());
        if (tail.size() < (size_t)cap) tail.push_back(s);
        else { tail[ring] = s; ring = (ring + 1) % (size_t)cap; }
    }
    const size_t n = tail.size();
    if (!n) return 0;
    const size_t first = n < (size_t)cap ? 0 : ring;
    for (size_t i = 0; i < n; ++i) out[i] = tail[(first + i) % n];
    return (int)n;
}

long long ExpLatestSampleAt(void)
{
    return InterlockedCompareExchange64(&s_latestSampleAt, 0, 0);
}

long long ExpProfilesUpdatedAt(void)
{
    if (!s_ready) return 0;
    wchar_t p[520]; P(p, 520, L"data\\profiles.csv");
    WIN32_FILE_ATTRIBUTE_DATA d; ULARGE_INTEGER latest; latest.QuadPart = 0;
    if (GetFileAttributesExW(p, GetFileExInfoStandard, &d)) {
        latest.LowPart = d.ftLastWriteTime.dwLowDateTime;
        latest.HighPart = d.ftLastWriteTime.dwHighDateTime;
    }
    P(p, 520, L"data\\params_*.json");
    WIN32_FIND_DATAW fd; HANDLE h = FindFirstFileW(p, &fd);
    if (h != INVALID_HANDLE_VALUE) {
        do {
            if (fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) continue;
            ULARGE_INTEGER t; t.LowPart = fd.ftLastWriteTime.dwLowDateTime;
            t.HighPart = fd.ftLastWriteTime.dwHighDateTime;
            if (t.QuadPart > latest.QuadPart) latest = t;
        } while (FindNextFileW(h, &fd));
        FindClose(h);
    }
    P(p, 520, L"data\\probe_last_check.txt");
    if (GetFileAttributesExW(p, GetFileExInfoStandard, &d)) {
        ULARGE_INTEGER t; t.LowPart = d.ftLastWriteTime.dwLowDateTime; t.HighPart = d.ftLastWriteTime.dwHighDateTime;
        if (t.QuadPart > latest.QuadPart) latest = t;
    }
    const ULONGLONG epoch = 116444736000000000ULL;
    return latest.QuadPart > epoch ? (long long)((latest.QuadPart - epoch) / 10000000) : 0;
}

void ExpSampleFlush(void)
{
    CRITICAL_SECTION* cs = SampCs(); EnterCriticalSection(cs);
    ExpSampleFlushImpl();
    LeaveCriticalSection(cs);
}

void ExpSample(int availMB, int standbyMB, int freeMB, int hardfault,
               int commitMB, int cpuPct, int queue, const char* scen)
{
    if (!s_ready) return;
    CRITICAL_SECTION* cs = SampCs(); EnterCriticalSection(cs);
    long long sampleAt = Now();
    InterlockedExchange64(&s_latestSampleAt, sampleAt);
    // 攒批：10 s 一档、攒满 6 档（≈1 分钟）或超过 60 秒才开关一次文件。
    // 代价：进程被硬杀时最多丢 60 秒；动作账的前窗只要 6 档，召回不受影响。
    char line[160];
    _snprintf_s(line, sizeof(line), _TRUNCATE, "%lld,%d,%d,%d,%d,%d,%d,%d,%s\r\n",
                sampleAt, availMB, standbyMB, freeMB, hardfault, commitMB, cpuPct, queue,
                (scen && scen[0]) ? scen : "-");
    if (s_sampN == 0) s_sampAt = Now();
    s_sampPend += line;
    ++s_sampN;
    ++s_sampGeneration;
    if (s_sampN >= 6 || Now() - s_sampAt >= 60) ExpSampleFlushImpl();
    LeaveCriticalSection(cs);
}

void ExpAction(const char* kind, const char* target, int ok, int mb)
{
    if (!s_ready) return;
    wchar_t p[520]; P(p, 520, L"data\\ledger.csv");
    if (!Exists(p)) {
        std::string h = "t,kind,target,ok,mb\r\n";
        WriteAll(p, h);
    }
    char line[160];
    _snprintf_s(line, sizeof(line), _TRUNCATE, "%lld,%s,%s,%d,%d\r\n",
                Now(), kind ? kind : "act", target ? target : "-", ok, mb);
    AppendLine(p, line, 8LL * 1024 * 1024);
}

// 台账里最后一条同 kind 的记录——面板的"本轮回收"就照抄它，不再写死 -1。
// 读整表（正常只有几 KB），按「大小 + 修改时间」缓存：1 秒一调不会变成每秒读盘。
int ExpLastAction(const char* kind, int* ok, int* mb, long long* ts)
{
    if (!s_ready || !kind) return 0;
    static std::string s_buf;
    static long long s_size = -1, s_wt = -1;
    wchar_t p[520]; P(p, 520, L"data\\ledger.csv");
    long long sz = FileSize(p), wt = 0;
    {
        WIN32_FILE_ATTRIBUTE_DATA d;
        if (GetFileAttributesExW(p, GetFileExInfoStandard, &d))
        {
            LARGE_INTEGER li;
            li.LowPart = d.ftLastWriteTime.dwLowDateTime;
            li.HighPart = d.ftLastWriteTime.dwHighDateTime;
            wt = li.QuadPart;
        }
    }
    if (sz != s_size || wt != s_wt)
    {
        s_buf.clear();
        ReadAll(p, &s_buf);        // 读不到就当空表：调用方拿 0，面板照旧写空态
        s_size = sz; s_wt = wt;
    }
    if (s_buf.empty()) return 0;

    // 从尾部往前切行，命中 kind 就返回（表的最后一行可能没有换行）
    size_t end = s_buf.size();
    while (end > 0)
    {
        size_t nl = s_buf.rfind('\n', end - 1);
        size_t b = (nl == std::string::npos) ? 0 : nl + 1;
        std::string ln = s_buf.substr(b, end - b);
        if (!ln.empty() && ln[ln.size() - 1] == '\r') ln.erase(ln.size() - 1);
        if (!ln.empty())
        {
            std::vector<std::string> c;
            SplitCSV(ln, &c);
            if (c.size() >= 5 && c[1] == kind)
            {
                if (ok) *ok = atoi(c[3].c_str());
                if (mb) *mb = atoi(c[4].c_str());
                if (ts) *ts = _atoi64(c[0].c_str());
                return 1;
            }
        }
        if (nl == std::string::npos) break;   // 第一行之前没有换行：npos 不是 0，写 !nl 会回卷成死循环
        end = nl;
    }
    return 0;
}

int ExpCurve(int* out, long long* ts, int cap, int* applyIdx)
{
    if (applyIdx) *applyIdx = -1;
    if (!s_ready || !out) return 0;
    int maxN = (cap > 0) ? cap : 0;
    if (maxN <= 0) return 0;
    std::vector<Samp> v((size_t)maxN * 3 + 6);
    CRITICAL_SECTION* cs = SampCs(); EnterCriticalSection(cs);
    int n = LoadSamples(v.data(), maxN * 2);
    n += LoadPendingSamples(v.data() + n, maxN);
    LeaveCriticalSection(cs);
    if (n <= 0) return 0;
    std::stable_sort(v.begin(), v.begin() + n, [](const Samp& a, const Samp& b) { return a.t < b.t; });
    int start = (n > maxN) ? (n - maxN) : 0;
    int k = 0;
    for (int i = start; i < n; ++i) {
        out[k] = v[(size_t)i].avail;
        if (ts) ts[k] = v[(size_t)i].t;
        ++k;
    }
    long long ap = ExpAppliedAt();
    if (applyIdx && ap > 0) {
        for (int i = start; i < n; ++i) {
            if (v[(size_t)i].t >= ap) { *applyIdx = i - start; break; }
        }
    }
    return k;
}

long long ExpAppliedAt(void)
{
    char cur[28];
    Run runs[64];
    int n = LoadRuns(runs, 64, cur, 28);
    return (n > 0) ? runs[n - 1].t : 0;
}

int ExpCurrent(char* verOut, int cap)
{
    char cur[28] = { 0 };
    Run runs[64];
    LoadRuns(runs, 64, cur, 28);
    if (!cur[0]) {
        wchar_t p[520]; P(p, 520, L"data\\params.json");
        std::string js;
        if (ReadAll(p, &js)) {
            size_t q = js.find("\"param_version\":");
            if (q != std::string::npos) {
                size_t a = js.find('"', q + 16);
                size_t b = js.find('"', a + 1);
                if (a != std::string::npos && b != std::string::npos && b > a)
                    strncpy_s(cur, 28, js.substr(a + 1, b - a - 1).c_str(), _TRUNCATE);
            }
        }
    }
    if (verOut && cap > 0) strncpy_s(verOut, (size_t)cap, cur, _TRUNCATE);
    return cur[0] ? 1 : 0;
}

int ExpInit(const wchar_t* root)
{
    if (!root || !root[0]) return 0;
    // Lifecycle API: initialization/root switching requires no concurrent
    // Exp* calls. SampCs below owns pending transfer, not all module paths.
    // A process can reinitialize this module with another fixture/data root.
    // Drain the old root's pending rows before changing s_root so they can
    // never be appended to the new root. Keep root selection and sampling
    // serialized with the same lock that owns the pending buffer.
    CRITICAL_SECTION* cs = SampCs(); EnterCriticalSection(cs);
    bool switchedRoot = s_ready && _wcsicmp(s_root, root) != 0;
    if (switchedRoot && !ExpSampleFlushImpl())
    {
        LeaveCriticalSection(cs);
        return 0; // retain the old root while its pending samples are uncommitted
    }
    wcsncpy_s(s_root, 260, root, _TRUNCATE);
    LeaveCriticalSection(cs);
    MkDir(L"data");
    MkDir(L"data\\export");
    MkDir(L"data\\import");

    Row rows[EXP_PROF_MAX + 16];
    int n = LoadProfiles(rows, EXP_PROF_MAX + 16);
    int before = n;
    ScanProfiles(rows, &n);
    if (n != before) SaveProfiles(rows, n);

    wchar_t p[520]; P(p, 520, L"data\\runs.csv");
    if (!Exists(p)) WriteAll(p, std::string("run,applied_at,ver,prev\r\n"));

    s_ready = true;
    Samp latest; int sampleN = LoadSamples(&latest, 1);
    long long latestAt = sampleN ? latest.t : 0;
    if (!switchedRoot && s_sampN > 0) latestAt = std::max(latestAt, ExpLatestSampleAt());
    InterlockedExchange64(&s_latestSampleAt, latestAt);
    ExpRetention();
    return 1;
}

// ---------------------------------------------------------------------------
// 列表：给面板
// ---------------------------------------------------------------------------
int ExpList(NmProfile* out, int cap)
{
    if (!s_ready || !out || cap <= 0) return 0;
    Row rows[EXP_PROF_MAX + 16];
    int rn = LoadProfiles(rows, EXP_PROF_MAX + 16);
    ScanProfiles(rows, &rn);
    if (rn > EXP_PROF_MAX + 16) rn = EXP_PROF_MAX + 16;

    Run runs[64];
    char cur[28];
    int runN = LoadRuns(runs, 64, cur, 28);

    // ExpList is called both by LabTickIo and synchronously by UI export.
    // Protect only the shared cache key/publication/snapshot copy; CSV and
    // profile file I/O must stay outside this lock.
    static CRITICAL_SECTION cacheCs;
    static bool cacheCsOnce = (InitializeCriticalSection(&cacheCs), true);
    (void)cacheCsOnce;
    static std::vector<Samp> cacheSamples;
    static ULONGLONG cacheSize = 0;
    static ULONGLONG cacheGeneration = 0;
    static long long cacheLatestAt = 0;
    static FILETIME cacheWrite = {};
    static bool cacheReady = false;
    static ULONGLONG cacheEpoch = 0;
    static wchar_t cacheRoot[260] = { 0 };
    std::vector<Samp> smp; // private immutable snapshot used by this ExpList call
    wchar_t sp[520]; P(sp, 520, L"data\\samples.csv");
    WIN32_FILE_ATTRIBUTE_DATA sd = {};
    bool hasFile = GetFileAttributesExW(sp, GetFileExInfoStandard, &sd) != 0;
    ULONGLONG sz = hasFile ? (((ULONGLONG)sd.nFileSizeHigh << 32) | sd.nFileSizeLow) : 0;
    FILETIME sw = hasFile ? sd.ftLastWriteTime : FILETIME{};
    wchar_t rootSnapshot[260] = { 0 };
    wcsncpy_s(rootSnapshot, 260, s_root, _TRUNCATE);
    long long latestAt = 0; ULONGLONG generation = 0;
    CRITICAL_SECTION* sampCs = SampCs(); EnterCriticalSection(sampCs);
    latestAt = ExpLatestSampleAt(); generation = s_sampGeneration;
    LeaveCriticalSection(sampCs);

    EnterCriticalSection(&cacheCs);
    bool sameKey = cacheReady && _wcsicmp(cacheRoot, rootSnapshot) == 0 &&
        sz == cacheSize && sw.dwLowDateTime == cacheWrite.dwLowDateTime &&
        sw.dwHighDateTime == cacheWrite.dwHighDateTime &&
        latestAt == cacheLatestAt && generation == cacheGeneration;
    ULONGLONG myEpoch = cacheEpoch;
    if (sameKey) smp = cacheSamples;
    else myEpoch = ++cacheEpoch;
    LeaveCriticalSection(&cacheCs);

    if (!sameKey) {
        NM_EXP_LIST_TEST_HOOK(0, myEpoch, 0, 0);
        std::vector<Samp> candidate(40000);
        bool samplesStable = false;
        int sn = LoadSamples(candidate.data(), 20000, &samplesStable);
        sampCs = SampCs(); EnterCriticalSection(sampCs);
        sn += LoadPendingSamples(candidate.data() + sn, 20000);
        long long latestAfter = ExpLatestSampleAt();
        ULONGLONG generationAfter = s_sampGeneration;
        LeaveCriticalSection(sampCs);
        std::stable_sort(candidate.begin(), candidate.begin() + sn, [](const Samp& a, const Samp& b) { return a.t < b.t; });
        if (sn > 20000) {
            std::move(candidate.begin() + (sn - 20000), candidate.begin() + sn, candidate.begin());
            sn = 20000;
        }
        candidate.resize((size_t)sn);

        WIN32_FILE_ATTRIBUTE_DATA after = {};
        bool hasAfter = GetFileAttributesExW(sp, GetFileExInfoStandard, &after) != 0;
        ULONGLONG sizeAfter = hasAfter ? (((ULONGLONG)after.nFileSizeHigh << 32) | after.nFileSizeLow) : 0;
        bool stable = samplesStable && hasFile == hasAfter && sz == sizeAfter &&
            sw.dwLowDateTime == after.ftLastWriteTime.dwLowDateTime &&
            sw.dwHighDateTime == after.ftLastWriteTime.dwHighDateTime;
        if (stable) {
            ULONGLONG generationNow = 0; long long latestNow = 0;
            sampCs = SampCs(); EnterCriticalSection(sampCs);
            latestNow = ExpLatestSampleAt(); generationNow = s_sampGeneration;
            LeaveCriticalSection(sampCs);
            stable = generationAfter == generationNow && latestAfter == latestNow;
        }
        NM_EXP_LIST_TEST_HOOK(1, myEpoch, stable ? 1 : 0, sn);
        if (stable) {
            // A later cache miss may supersede our publication epoch without
            // invalidating this call's own stable snapshot. Keep the local
            // result independent; only shared-cache replacement is epoch-gated.
            smp = candidate;
            EnterCriticalSection(&cacheCs);
            if (myEpoch == cacheEpoch) {
                cacheSamples.swap(candidate);
                cacheSize = sizeAfter; cacheWrite = after.ftLastWriteTime;
                cacheLatestAt = latestAfter; cacheGeneration = generationAfter;
                wcsncpy_s(cacheRoot, 260, rootSnapshot, _TRUNCATE);
                cacheReady = true;
            }
            LeaveCriticalSection(&cacheCs);
        }
    }

    // 按创建时间倒序
    std::vector<int> order;
    for (int i = 0; i < rn; ++i) order.push_back(i);
    std::sort(order.begin(), order.end(), [&](int a, int b) { return rows[a].created > rows[b].created; });

    int n = 0;
    for (size_t oi = 0; oi < order.size() && n < cap; ++oi) {
        Row& r = rows[order[oi]];
        NmProfile& p = out[n];
        ZeroMemory(&p, sizeof(p));
        p.availGainMB = -1; p.standbyCutMB = -1; p.hfDeltaPct = -1; p.hfDeltaValid = 0;
        strncpy_s(p.ver, sizeof(p.ver), r.ver, _TRUNCATE);
        strncpy_s(p.src, sizeof(p.src), r.src, _TRUNCATE);
        strncpy_s(p.when, sizeof(p.when), r.when, _TRUNCATE);
        p.created = r.created;
        p.pinned = r.pinned;

        wchar_t fp[520], vw[40];
        Wz(r.ver, vw, 40);
        _snwprintf_s(fp, 520, _TRUNCATE, L"%s\\data\\params_%s.json", s_root, vw);
        std::string js;
        if (ReadAll(fp, &js)) {
            JInt(js, "avail_low_mb", &p.aAvail);
            JInt(js, "standby_purge_mb", &p.aStandby);
            JInt(js, "cooldown_normal_s", &p.aCooldown);
            if (p.aStandby <= 0) {   // 老快照只有比例，按 RAM 折算回来
                double pct = 0; int ram = 0;
                if (JNum(js, "standby_purge_pct", &pct) && JInt(js, "ram_mb", &ram) && ram > 0)
                    p.aStandby = (int)lround(pct * ram);
            }
        }

        p.applied = (cur[0] && _stricmp(cur, r.ver) == 0) ? 1 : 0;
        for (int k = runN - 1; k >= 0; --k) {
            if (_stricmp(runs[k].ver, r.ver) != 0) continue;
            p.winSec = (int)((Now() - runs[k].t) > 0 ? (Now() - runs[k].t) : 0);
            if (p.winSec > EXP_WIN_SEC) p.winSec = EXP_WIN_SEC;
            if (smp.empty() && p.winSec >= EXP_WIN_SEC) p.classify = 5;
            if (!smp.empty()) {
                // 基准窗：应用前同样长度；当前窗：应用后
                long long t0 = runs[k].t, W = EXP_WIN_SEC;
                double bAv = 1e18, bSt = -1, bHf = 0; int bHn = 0, bCpu = 0, bN = 0, zB = 0;
                double cAv = 1e18, cSt = -1, cHf = 0; int cHn = 0, cCpu = 0, cN = 0, zC = 0;
                for (size_t i = 0; i < smp.size(); ++i) {
                    const Samp& s = smp[i];
                    if (s.t >= t0 - W && s.t < t0) {
                        bAv = (std::min)(bAv, (double)s.avail);
                        bSt = (std::max)(bSt, (double)s.standby);
                        if (s.hf >= 0) { bHf += s.hf; ++bHn; }
                        bCpu += s.cpu; ++bN; if (s.cpu <= 0) ++zB;
                    } else if (s.t >= t0 && s.t <= t0 + W) {
                        cAv = (std::min)(cAv, (double)s.avail);
                        cSt = (std::max)(cSt, (double)s.standby);
                        if (s.hf >= 0) { cHf += s.hf; ++cHn; }
                        cCpu += s.cpu; ++cN; if (s.cpu <= 0) ++zC;
                    }
                }
                p.samples = cN;
                if (p.winSec < EXP_WIN_SEC) {
                    // 前后窗长度不同，仍在观察期内；差值与结论都保持未知。
                    p.classify = 0;
                    p.hasBase = 0;
                    p.availGainMB = -1; p.standbyCutMB = -1; p.hfDeltaPct = -1; p.hfDeltaValid = 0;
                } else if (bN >= 30 && cN >= 30 && bHn >= 30 && cHn >= 30) {
                    p.hasBase = 1;
                    p.availGainMB = (int)(cAv - bAv);
                    p.standbyCutMB = (int)(bSt - cSt);
                    double bH = bHn ? bHf / bHn : 0, cH = cHn ? cHf / cHn : 0;
                    p.hfDeltaValid = bH > 1.0;
                    p.hfDeltaPct = p.hfDeltaValid ? (int)lround((cH - bH) * 100.0 / bH) : -1;
                    int bC = bCpu / bN, cC = cCpu / cN;
                    // 两窗各应有 180 档（30 分钟 / 10 秒）。窗口满了却少于 90 档，
                    // 或三分之一以上档 cpu<=0（那一拍 CPU 没采到），都只能记「数据不足」，
                    // 不能拿来做负载比较、更不能给收益。
                    bool thin = (bN < 90 || cN < 90);
                    bool cpuGap = (zB * 3 >= bN) || (zC * 3 >= cN);
                    bool loadDiff = (bC > 5 && (cC > bC * 1.25 || cC < bC * 0.75));
                    if (thin || cpuGap) {
                        p.classify = 5;     // 数据不足：窗口满了但采样缺，收益不算
                        p.hasBase = 0;
                        // 数据不足时差值未知；保留 -1 让导出和其它消费者也不会把缺数据画成 0。
                        p.availGainMB = -1; p.standbyCutMB = -1; p.hfDeltaPct = -1; p.hfDeltaValid = 0;
                    } else if (loadDiff) {
                        p.classify = 3;
                        // Samples exist, but unlike workloads cannot support a gain comparison.
                        p.hasBase = 0;
                        p.availGainMB = -1; p.standbyCutMB = -1;
                        p.hfDeltaPct = -1; p.hfDeltaValid = 0;
                    }
                    else {
                        // 资源读数不是被控输出。没有前台响应与动作对照，不能产出策略奖惩。
                        p.classify = 6;
                    }
                } else if (p.winSec >= EXP_WIN_SEC) {
                    p.classify = 5;         // 窗口跑满但样本不够：记数据不足，不说不可比
                }
                // 台账：窗口内的清理动作次数
                {
                    wchar_t lp[520]; P(lp, 520, L"data\\ledger.csv");
                    std::string lg;
                    if (ReadAll(lp, &lg)) {
                        size_t q = 0; bool hd = true;
                        while (q < lg.size()) {
                            size_t e = lg.find('\n', q);
                            if (e == std::string::npos) e = lg.size();
                            std::string line = lg.substr(q, e - q);
                            q = e + 1;
                            if (hd) { hd = false; if (line.find("t,") == 0) continue; }
                            std::vector<std::string> c;
                            SplitCSV(line, &c);
                            if (c.size() < 5) continue;
                            long long tt = _atoi64(c[0].c_str());
                            if (tt < t0 || tt > t0 + W) continue;
                            if (c[1] == "clean" && atoi(c[3].c_str()) == 1) {
                                ++p.trueSave;
                                // 回弹判定：清理后 5 分钟内可用内存又掉回回收量一半以上 → 这次是"虚回收"
                                int mb = atoi(c[4].c_str());
                                if (mb >= 100) {
                                    double a0 = -1, mn = 1e18;
                                    long long until = tt + 300;
                                    for (size_t i = 0; i < smp.size(); ++i) {
                                        const Samp& s = smp[i];
                                        if (s.t < tt) continue;
                                        if (s.t > until) break;
                                        if (a0 < 0) a0 = s.avail;
                                        if (s.avail < mn) mn = s.avail;
                                    }
                                    if (a0 > 0 && mn < 1e18 && (a0 - mn) > mb * 0.5) ++p.rebound;
                                }
                            } else if (c[1] == "rebound") {
                                ++p.rebound;      // 脚本侧直接记的回弹也算
                            }
                        }
                    }
                }
            }
            break;
        }
        ++n;
    }
    return n;
}

// ---------------------------------------------------------------------------
// 应用 / 钉住 / 导入 / 导出
// ---------------------------------------------------------------------------
int ExpApply(const char* ver, wchar_t* msg, int cap)
{
    if (msg && cap > 0) msg[0] = 0;
    if (!s_ready || !ver || !ver[0]) return 0;
    wchar_t fp[520], vw[40];
    Wz(ver, vw, 40);
    _snwprintf_s(fp, 520, _TRUNCATE, L"%s\\data\\params_%s.json", s_root, vw);
    std::string js;
    if (!ReadAll(fp, &js)) {
        if (msg && cap > 0) _snwprintf_s(msg, (size_t)cap, _TRUNCATE, L"找不到 params_%s.json", vw);
        return 0;
    }
    EnsureStandbyMb(&js);
    wchar_t dp[520]; P(dp, 520, L"data\\params.json");
    // 换稿前留一版：params.json 是所有判据的唯一权威，写坏一次整套阈值就回落 ini。
    // 只留一版 .bak（不做版本链——历史版本是 params_<ver>.json 的职责），
    // 并且只在旧稿"像一份完整 JSON"时才覆盖，免得把唯一的好备份写成坏稿。
    {
        std::string old;
        if (ReadAll(dp, &old) && old.size() > 10 &&
            old.find("\"param_version\"") != std::string::npos)
        {
            wchar_t bp[520]; P(bp, 520, L"data\\params.json.bak");
            WriteAll(bp, old);
        }
    }
    if (!WriteAll(dp, js)) {
        if (msg && cap > 0) _snwprintf_s(msg, (size_t)cap, _TRUNCATE, L"写 params.json 失败");
        return 0;
    }
    char prev[28] = { 0 };
    Run runs[64];
    LoadRuns(runs, 64, prev, 28);
    wchar_t rp[520]; P(rp, 520, L"data\\runs.csv");
    char line[128];
    _snprintf_s(line, sizeof(line), _TRUNCATE, "%lld,%lld,%s,%s\r\n",
                Now(), Now(), ver, prev[0] ? prev : "-");
    AppendLine(rp, line, 0);
    ExpAction("apply", ver, 1, 0);
    return 1;
}

int ExpPin(const char* ver, int on)
{
    if (!s_ready || !ver) return 0;
    Row rows[EXP_PROF_MAX + 16];
    int n = LoadProfiles(rows, EXP_PROF_MAX + 16);
    ScanProfiles(rows, &n);
    int i = FindRow(rows, n, ver);
    if (i < 0) return 0;
    rows[i].pinned = on ? 1 : 0;
    SaveProfiles(rows, n);
    return 1;
}

int ExpDel(const char* ver, wchar_t* msg, int cap)
{
    if (msg && cap > 0) msg[0] = 0;
    if (!s_ready || !ver || !ver[0]) return 0;
    char cur[28] = { 0 };
    ExpCurrent(cur, 28);
    if (cur[0] && _stricmp(cur, ver) == 0) {
        if (msg && cap > 0) _snwprintf_s(msg, (size_t)cap, _TRUNCATE,
                                         L"这份正在生效：先应用别的策略，再删它");
        return 0;
    }
    Row rows[EXP_PROF_MAX + 16];
    int n = LoadProfiles(rows, EXP_PROF_MAX + 16);
    ScanProfiles(rows, &n);
    int hit = FindRow(rows, n, ver);
    if (hit < 0) {
        if (msg && cap > 0) _snwprintf_s(msg, (size_t)cap, _TRUNCATE, L"策略库里没有这一份");
        return 0;
    }
    for (int i = hit; i + 1 < n; ++i) rows[i] = rows[i + 1];
    --n;
    SaveProfiles(rows, n);
    wchar_t fp[520], vw[40];
    Wz(ver, vw, 40);
    _snwprintf_s(fp, 520, _TRUNCATE, L"%s\\data\\params_%s.json", s_root, vw);
    DeleteFileW(fp);
    ExpAction("del", ver, 1, 0);
    return 1;
}

long long ExpLastProbeAt(void)
{
    if (!s_ready) return 0;
    Row rows[EXP_PROF_MAX + 16];
    int n = LoadProfiles(rows, EXP_PROF_MAX + 16);
    long long mx = 0;
    for (int i = 0; i < n; ++i)
        if (_stricmp(rows[i].src, "probe") == 0 && rows[i].created > mx) mx = rows[i].created;
// 体检发现参数未变时不重复堆候选；用检查文件更新时间避免 7 天后重启又立即重复检查。
    wchar_t p[520]; P(p, 520, L"data\\probe_last_check.txt");
    WIN32_FILE_ATTRIBUTE_DATA d;
    if (GetFileAttributesExW(p, GetFileExInfoStandard, &d)) {
        ULARGE_INTEGER t; t.LowPart = d.ftLastWriteTime.dwLowDateTime; t.HighPart = d.ftLastWriteTime.dwHighDateTime;
        const ULONGLONG epoch = 116444736000000000ULL;
        long long checked = t.QuadPart > epoch ? (long long)((t.QuadPart - epoch) / 10000000) : 0;
        if (checked > mx) mx = checked;
    }
    return mx;
}

int ExpImportFile(const wchar_t* path, wchar_t* msg, int cap)
{
    if (msg && cap > 0) msg[0] = 0;
    if (!s_ready || !path) return 0;
    std::string in;
    if (!ReadAll(path, &in)) {
        if (msg && cap > 0) _snwprintf_s(msg, (size_t)cap, _TRUNCATE, L"读不了这个文件");
        return 0;
    }
    int av = 0, st = 0, cd = 0, hf = 0;
    bool okAv = JInt(in, "avail_low_mb", &av);
    bool okSt = JInt(in, "standby_purge_mb", &st);
    bool okCd = JInt(in, "cooldown_normal_s", &cd);
    bool okHf = JInt(in, "hardfault_high_s", &hf);
    if (!okAv && !okSt && !okCd && !okHf) {
        if (msg && cap > 0) _snwprintf_s(msg, (size_t)cap, _TRUNCATE, L"schema 不认：缺 avail_low_mb 等键");
        return 0;
    }
    // 钳位：AI 给离谱数也不让守护变成怪兽
    if (okAv) av = (av < 200) ? 200 : ((av > 8000) ? 8000 : av);
    if (okSt) st = (st < 50) ? 50 : ((st > 8000) ? 8000 : st);
    if (okCd) cd = (cd < 60) ? 60 : ((cd > 3600) ? 3600 : cd);
    if (okHf) hf = (hf < 100) ? 100 : ((hf > 100000) ? 100000 : hf);

    // 以当前 params.json 为底稿，只替换这四键；缺底稿就造一份最小 JSON
    wchar_t dp[520]; P(dp, 520, L"data\\params.json");
    std::string js;
    if (!ReadAll(dp, &js)) {
        js = "{\"param_version\":\"p0\",\"mem\":{\"avail_low_mb\":647,\"hardfault_high_s\":2000,"
             "\"standby_purge_mb\":1293,\"cooldown_normal_s\":240}}\r\n";
    }
    if (okAv) JSet(&js, "avail_low_mb", av);
    if (okSt) JSet(&js, "standby_purge_mb", st);
    if (okCd) JSet(&js, "cooldown_normal_s", cd);
    if (okHf) JSet(&js, "hardfault_high_s", hf);

    char ver[28];
    {
        char ts[24];
        FmtTime(Now(), "%Y%m%d%H%M%S", ts, (int)sizeof(ts));
        _snprintf_s(ver, sizeof(ver), _TRUNCATE, "imp_%s", ts);
    }
    // param_version 是字符串，JSet 只认整数：按字符串替换
    {
        size_t q = js.find("\"param_version\":");
        if (q != std::string::npos) {
            size_t a = js.find('"', q + 16), b = js.find('"', a + 1);
            if (a != std::string::npos && b != std::string::npos) js.replace(a + 1, b - a - 1, ver);
        }
    }

    wchar_t fp[520], vw[40];
    Wz(ver, vw, 40);
    _snwprintf_s(fp, 520, _TRUNCATE, L"%s\\data\\params_%s.json", s_root, vw);
    if (!WriteAll(fp, js)) {
        if (msg && cap > 0) _snwprintf_s(msg, (size_t)cap, _TRUNCATE, L"写候选失败（磁盘？）");
        return 0;
    }
    Row rows[EXP_PROF_MAX + 16];
    int n = LoadProfiles(rows, EXP_PROF_MAX + 16);
    ScanProfiles(rows, &n);
    int hit = FindRow(rows, n, ver);
    if (hit >= 0) {
        // 扫描已经把这枚文件补进库了：只改来源与备注，不重复加行
        strncpy_s(rows[hit].src, sizeof(rows[hit].src), "import", _TRUNCATE);
        FmtTime(Now(), "%Y-%m-%d %H:%M", rows[hit].when, (int)sizeof(rows[hit].when));
        strncpy_s(rows[hit].note, sizeof(rows[hit].note), "AI 候选", _TRUNCATE);
        SaveProfiles(rows, n);
    } else if (n < EXP_PROF_MAX + 16) {
        Row& r = rows[n];
        ZeroMemory(&r, sizeof(r));
        strncpy_s(r.ver, sizeof(r.ver), ver, _TRUNCATE);
        strncpy_s(r.src, sizeof(r.src), "import", _TRUNCATE);
        FmtTime(Now(), "%Y-%m-%d %H:%M", r.when, (int)sizeof(r.when));
        r.created = Now();
        r.pinned = 0;
        strncpy_s(r.note, sizeof(r.note), "AI 候选", _TRUNCATE);
        SaveProfiles(rows, n + 1);
    }
    ExpAction("import", ver, 1, 0);
    if (msg && cap > 0) _snwprintf_s(msg, (size_t)cap, _TRUNCATE, L"已生成本机候选 %s（未应用）", vw);
    return 1;
}

// 手动调参：以当前 params.json 为底稿，写出一份新版本（src=manual），返回 ver；
// 不在这里应用，由调用方走 ExpApply，保证"应用"只有一条路径。
int ExpMakeManual(int avail, int standby, int cooldown, int hf,
                  char* verOut, int cap, wchar_t* msg, int msgCap)
{
    if (msg && msgCap > 0) msg[0] = 0;
    if (verOut && cap > 0) verOut[0] = 0;
    if (!s_ready) return 0;
    avail = (avail < 200) ? 200 : ((avail > 8000) ? 8000 : avail);
    standby = (standby < 50) ? 50 : ((standby > 8000) ? 8000 : standby);
    cooldown = (cooldown < 60) ? 60 : ((cooldown > 3600) ? 3600 : cooldown);
    hf = (hf < 500) ? 500 : ((hf > 20000) ? 20000 : hf);

    wchar_t dp[520]; P(dp, 520, L"data\\params.json");
    std::string js;
    if (!ReadAll(dp, &js)) {
        if (msg && msgCap > 0) _snwprintf_s(msg, (size_t)msgCap, _TRUNCATE, L"读不到 params.json");
        return 0;
    }
    EnsureStandbyMb(&js);
    JSet(&js, "avail_low_mb", avail);
    JSet(&js, "standby_purge_mb", standby);
    JSet(&js, "cooldown_normal_s", cooldown);
    JSet(&js, "hardfault_high_s", hf);

    char ver[28];
    {
        char ts[24];
        FmtTime(Now(), "%Y%m%d%H%M%S", ts, (int)sizeof(ts));
        _snprintf_s(ver, sizeof(ver), _TRUNCATE, "p%s", ts);
    }
    {
        size_t q = js.find("\"param_version\":");
        if (q != std::string::npos) {
            size_t a = js.find('"', q + 16), b = js.find('"', a + 1);
            if (a != std::string::npos && b != std::string::npos) js.replace(a + 1, b - a - 1, ver);
        }
    }
    wchar_t fp[520], vw[40];
    Wz(ver, vw, 40);
    _snwprintf_s(fp, 520, _TRUNCATE, L"%s\\data\\params_%s.json", s_root, vw);
    if (!WriteAll(fp, js)) {
        if (msg && msgCap > 0) _snwprintf_s(msg, (size_t)msgCap, _TRUNCATE, L"写策略失败（磁盘？）");
        return 0;
    }

    Row rows[EXP_PROF_MAX + 16];
    int n = LoadProfiles(rows, EXP_PROF_MAX + 16);
    ScanProfiles(rows, &n);
    int hit = FindRow(rows, n, ver);
    if (hit < 0 && n < EXP_PROF_MAX + 16) { hit = n; ZeroMemory(&rows[n], sizeof(rows[n])); ++n; }
    if (hit >= 0) {
        Row& r = rows[hit];
        strncpy_s(r.ver, sizeof(r.ver), ver, _TRUNCATE);
        strncpy_s(r.src, sizeof(r.src), "manual", _TRUNCATE);
        FmtTime(Now(), "%Y-%m-%d %H:%M", r.when, (int)sizeof(r.when));
        r.created = Now();
        strncpy_s(r.note, sizeof(r.note), "手动四键", _TRUNCATE);
        SaveProfiles(rows, n);
    }
    ExpAction("manual", ver, 1, 0);
    if (verOut && cap > 0) strncpy_s(verOut, (size_t)cap, ver, _TRUNCATE);
    if (msg && msgCap > 0) _snwprintf_s(msg, (size_t)msgCap, _TRUNCATE,
                                        L"已生成 %s（%d / %d / %d s / %d）", vw, avail, standby, cooldown, hf);
    return 1;
}

// 单键候选派生（论文 §6 待补第 2 条）：以某份已应用的策略为底稿，沿"可用触底"这一个
// 旋钮上下各走一格（±128 MB），生成两份候选。只进策略库、**不排队、不自动应用**——
// 一次只动一组数，才看得出是谁起的作用。
// 返回生成的份数（0/1/2）。
int ExpDerivePair(const char* baseVer, wchar_t* msg, int cap)
{
    if (msg && cap > 0) msg[0] = 0;
    if (!s_ready || !baseVer || !baseVer[0]) return 0;

    wchar_t fp[520], vw[40];
    Wz(baseVer, vw, 40);
    _snwprintf_s(fp, 520, _TRUNCATE, L"%s\\data\\params_%s.json", s_root, vw);
    std::string js;
    if (!ReadAll(fp, &js)) {
        if (msg && cap > 0) _snwprintf_s(msg, (size_t)cap, _TRUNCATE, L"找不到 params_%s.json", vw);
        return 0;
    }
    EnsureStandbyMb(&js);

    int av = 600;
    JInt(js, "avail_low_mb", &av);
    if (av < 200 || av > 8000) av = 600;

    Row rows[EXP_PROF_MAX + 16];
    int n = LoadProfiles(rows, EXP_PROF_MAX + 16);
    ScanProfiles(rows, &n);
    if (n + 2 > EXP_PROF_MAX + 16) {              // 库满：先不动，别把已有的挤掉
        if (msg && cap > 0) _snwprintf_s(msg, (size_t)cap, _TRUNCATE, L"策略库已满（%d 份），先删几份", n);
        return 0;
    }

    int made = 0;
    static const int kDelta[2] = { -128, +128 };
    static const char* kTag[2] = { "a", "b" };
    char ts[24];
    FmtTime(Now(), "%Y%m%d%H%M%S", ts, (int)sizeof(ts));

    for (int k = 0; k < 2; ++k)
    {
        int nav = av + kDelta[k];
        if (nav < 200) nav = 200;
        if (nav > 8000) nav = 8000;
        if (nav == av) continue;                   // 贴边时与底稿同值，没意义

        std::string cj = js;
        JSet(&cj, "avail_low_mb", nav);

        char ver[28];
        _snprintf_s(ver, sizeof(ver), _TRUNCATE, "d%s_%s", kTag[k], ts);
        {
            size_t q = cj.find("\"param_version\":");
            if (q != std::string::npos) {
                size_t a = cj.find('"', q + 16), b = cj.find('"', a + 1);
                if (a != std::string::npos && b != std::string::npos)
                    cj.replace(a + 1, b - a - 1, ver);
            }
        }
        wchar_t cf[520], cv[40];
        Wz(ver, cv, 40);
        _snwprintf_s(cf, 520, _TRUNCATE, L"%s\\data\\params_%s.json", s_root, cv);
        if (!WriteAll(cf, cj)) continue;

        Row& r = rows[n];
        ZeroMemory(&r, sizeof(r));
        strncpy_s(r.ver, sizeof(r.ver), ver, _TRUNCATE);
        strncpy_s(r.src, sizeof(r.src), "derive", _TRUNCATE);
        FmtTime(Now(), "%Y-%m-%d %H:%M", r.when, (int)sizeof(r.when));
        r.created = Now();
        r.pinned = 0;
        _snprintf_s(r.note, sizeof(r.note), _TRUNCATE, "派生%+d→%d/%d", kDelta[k], nav, av);
        ++n; ++made;
    }
    SaveProfiles(rows, n);
    if (made > 0) ExpAction("derive", baseVer, 1, made);
    if (msg && cap > 0)
        _snwprintf_s(msg, (size_t)cap, _TRUNCATE,
                     (made > 0) ? L"已派生 %d 份候选（未应用）" : L"派生跳过：贴着上下限", made);
    return made;
}

#ifdef NM_EXP_SELFTEST
// Deterministic sample-generation changes in isolated export regression tests.
static void (*s_expExportTestHook)(int stage) = NULL;
#define NM_EXP_EXPORT_TEST_STAGE(stage) do { if (s_expExportTestHook) s_expExportTestHook(stage); } while (0)
#else
#define NM_EXP_EXPORT_TEST_STAGE(stage) ((void)0)
#endif

// ---- 步骤 5：响应测量配对结果（data\resp_pairs.csv）只读判定 ----
// 每行一对动作/基线试验的配对元数据；ExpExport 仅对通过全部硬门槛且与
// actions.csv 尾部逐字段对得上的记录填 response_benefit，其余一律 null。
struct RespPairRec
{
    std::string ver, trialId, pairTrialId, match, status, level, source;
    long long tInput = -1, tDone = -1, qpcFrequency = 0;
};

static std::string RespCsvField(const char* s)
{
    std::string v = s ? s : "";
    for (size_t i = 0; i < v.size(); ++i)
        if (v[i] == ',' || v[i] == '\r' || v[i] == '\n') v[i] = ';';
    return v;
}

static std::string JsonEsc(const std::string& s)
{
    std::string o;
    for (size_t i = 0; i < s.size(); ++i)
    {
        char c = s[i];
        if (c == '"' || c == '\\') { o += '\\'; o += c; }
        else if (c == '\r' || c == '\n') o += ' ';
        else o += c;
    }
    return o;
}

static void LoadRespPairs(const std::string& text, std::vector<RespPairRec>* out)
{
    out->clear();
    size_t pos = 0;
    bool header = false;
    while (pos < text.size())
    {
        size_t e = text.find('\n', pos);
        if (e == std::string::npos) e = text.size();
        std::string line = text.substr(pos, e - pos);
        if (!line.empty() && line[line.size() - 1] == '\r') line.erase(line.size() - 1);
        pos = (e < text.size()) ? e + 1 : text.size();
        if (line.empty()) continue;
        if (!header)
        {
            header = true;   // 表头行跳过（已校验/空表容忍）
            continue;
        }
        std::vector<std::string> c;
        SplitCSV(line, &c);
        if (c.size() < 10) continue;
        RespPairRec r;
        r.ver = c[0]; r.trialId = c[1]; r.pairTrialId = c[2];
        r.match = c[3]; r.status = c[4]; r.level = c[5];
        r.tInput = _atoi64(c[6].c_str());
        r.tDone = _atoi64(c[7].c_str());
        r.qpcFrequency = _atoi64(c[8].c_str());
        r.source = c[9];
        out->push_back(r);
    }
}

static bool RespPairPass(const RespPairRec& r)
{
    return r.match == "matched" && r.status == "ok" && r.level == "D3" &&
           !r.pairTrialId.empty() && !r.trialId.empty() && !r.source.empty() &&
           r.source != "-" && r.tInput >= 0 && r.tDone > r.tInput &&
           r.qpcFrequency > 0;
}

// 与动作账尾部严格对齐：同一 ver、同 source、同 status/level/input/done。
static bool ActionRowMatchesPair(const std::string& actionsCsv, const RespPairRec& r)
{
    size_t pos = 0;
    bool header = false;
    while (pos < actionsCsv.size())
    {
        size_t e = actionsCsv.find('\n', pos);
        if (e == std::string::npos) e = actionsCsv.size();
        std::string line = actionsCsv.substr(pos, e - pos);
        if (!line.empty() && line[line.size() - 1] == '\r') line.erase(line.size() - 1);
        pos = (e < actionsCsv.size()) ? e + 1 : actionsCsv.size();
        if (line.empty()) continue;
        if (!header) { header = true; continue; }
        std::vector<std::string> c;
        SplitCSV(line, &c);
        if (c.size() < ACT_COLS) continue;
        if (c[3] != r.ver) continue;
        if (c[27] != r.source) continue;
        if (c[25] != r.status || c[23] != r.level) continue;
        if (_atoi64(c[19].c_str()) != r.tInput) continue;
        if (_atoi64(c[22].c_str()) != r.tDone) continue;
        return true;
    }
    return false;
}

int ExpExport(wchar_t* outDir, int cap)
{
    if (outDir && cap > 0) outDir[0] = 0;
    if (!s_ready) return 0;
    // Freeze one sample generation before reading anything derived from samples.
    // This assumes ExpInit/root lifecycle is single-owner; external same-size,
    // same-time file replacement is outside the in-process writer contract.
    ULONGLONG exportGeneration = 0;
    wchar_t exportRoot[260] = { 0 };
    std::vector<Samp> samps(20000);
    int nSamp = 0;
    std::string samplesCsv;
    bool sampleFileExists = false;
    WIN32_FILE_ATTRIBUTE_DATA sampleFileBefore = {};
    {
        CRITICAL_SECTION* cs = SampCs(); EnterCriticalSection(cs);
        if (!ExpSampleFlushImpl() || s_sampN != 0 || s_sampWriteBlocked)
        { LeaveCriticalSection(cs); return 0; }
        exportGeneration = s_sampGeneration;
        wcsncpy_s(exportRoot, 260, s_root, _TRUNCATE);
        wchar_t samplePath[520]; P(samplePath, 520, L"data\\samples.csv");
        sampleFileExists = GetFileAttributesExW(samplePath, GetFileExInfoStandard, &sampleFileBefore) != 0;
        if (!sampleFileExists && GetLastError() != ERROR_FILE_NOT_FOUND && GetLastError() != ERROR_PATH_NOT_FOUND)
        { LeaveCriticalSection(cs); return 0; }
        bool samplesStable = false;
        nSamp = LoadSamples(samps.data(), 20000, &samplesStable);
        if (!samplesStable)
        { LeaveCriticalSection(cs); return 0; }
        if (sampleFileExists)
        {
            if (!ReadAll(samplePath, &samplesCsv))
            { LeaveCriticalSection(cs); return 0; }
        }
        else samplesCsv = std::string(SAMP_HEADER) + "\r\n";
        WIN32_FILE_ATTRIBUTE_DATA sampleFileAfter = {};
        bool existsAfter = GetFileAttributesExW(samplePath, GetFileExInfoStandard, &sampleFileAfter) != 0;
        DWORD afterError = existsAfter ? ERROR_SUCCESS : GetLastError();
        bool fileStable = sampleFileExists == existsAfter &&
            (existsAfter || afterError == ERROR_FILE_NOT_FOUND || afterError == ERROR_PATH_NOT_FOUND) &&
            (!sampleFileExists ||
             (sampleFileBefore.nFileSizeLow == sampleFileAfter.nFileSizeLow &&
              sampleFileBefore.nFileSizeHigh == sampleFileAfter.nFileSizeHigh &&
              sampleFileBefore.ftLastWriteTime.dwLowDateTime == sampleFileAfter.ftLastWriteTime.dwLowDateTime &&
              sampleFileBefore.ftLastWriteTime.dwHighDateTime == sampleFileAfter.ftLastWriteTime.dwHighDateTime));
        if (!fileStable || s_sampGeneration != exportGeneration || s_sampN != 0 || s_sampWriteBlocked)
        { LeaveCriticalSection(cs); return 0; }
        LeaveCriticalSection(cs);
    }
    NM_EXP_EXPORT_TEST_STAGE(1);
    wchar_t actPath[520]; P(actPath, 520, L"data\\actions.csv");
    std::string actionsCsv;
    if (!ReadAll(actPath, &actionsCsv))
    {
        if (Exists(actPath)) return 0;
        actionsCsv = std::string(ACT_HEADER) + "\r\n";
    }
    else if (actionsCsv.empty()) actionsCsv = std::string(ACT_HEADER) + "\r\n";
    if (!ActionCsvSchemaOk(actionsCsv)) return -1;
    // 配对结果存证：缺失=未测量（全部 null）；存在但读失败按 IO 失败返回 0。
    std::string pairsCsv;
    {
        wchar_t ppath[520]; P(ppath, 520, L"data\\resp_pairs.csv");
        if (!ReadAll(ppath, &pairsCsv))
        {
            if (Exists(ppath)) return 0;
        }
    }
    std::vector<RespPairRec> respPairs;
    LoadRespPairs(pairsCsv, &respPairs);
    char stamp[24];
    FmtTime(Now(), "%Y%m%d-%H%M%S", stamp, (int)sizeof(stamp));
    wchar_t dir[520], sw[32], suffix[16];
    Wz(stamp, sw, 32);
    bool dirCreated = false;
    for (int i = 0; i < 1000; ++i)
    {
        if (i == 0) suffix[0] = 0;
        else _snwprintf_s(suffix, 16, _TRUNCATE, L"-%03d", i);
        _snwprintf_s(dir, 520, _TRUNCATE, L"%s\\data\\export\\%s%s", s_root, sw, suffix);
        if (CreateDirectoryW(dir, NULL)) { dirCreated = true; break; }
        if (GetLastError() != ERROR_ALREADY_EXISTS) return 0;
    }
    if (!dirCreated) return 0;
    wchar_t exportActions[520];
    _snwprintf_s(exportActions, 520, _TRUNCATE, L"%s\\actions.csv", dir);
    if (!WriteAll(exportActions, actionsCsv))
    {
        ExpExportCleanup(dir);
        return 0;
    }

    // 机器与当前状态先取一次，report 与 bundle 共用
    std::string pj;
    {
        wchar_t p[520]; P(p, 520, L"data\\params.json");
        ReadAll(p, &pj);
    }
    int mtRam = 0, mtCommit = 0, mtCores = 0, mtMhz = 0;
    JInt(pj, "ram_mb", &mtRam);
    JInt(pj, "commit_limit_mb", &mtCommit);
    JInt(pj, "logical_cores", &mtCores);
    JInt(pj, "max_mhz", &mtMhz);

    Run runs[64];
    char curVer[28] = { 0 };
    int nRuns = LoadRuns(runs, 64, curVer, 28);

    int sAvMin = 0, sAvAvg = 0, sStMax = 0, sStAvg = 0, sHfMax = 0, sCpuAvg = 0;
    long long sFirst = 0, sLast = 0;
    if (nSamp > 0) {
        sAvMin = 1 << 30; sHfMax = 0;
        long long aSum = 0, stSum = 0, cpuSum = 0;
        for (int i = 0; i < nSamp; ++i) {
            Samp& s = samps[(size_t)i];
            if (s.avail < sAvMin) sAvMin = s.avail;
            if (s.standby > sStMax) sStMax = s.standby;
            if (s.hf > sHfMax) sHfMax = s.hf;
            aSum += s.avail; stSum += s.standby; cpuSum += s.cpu;
            if (i == 0) sFirst = s.t;
            sLast = s.t;
        }
        sAvAvg = (int)(aSum / nSamp);
        sStAvg = (int)(stSum / nSamp);
        sCpuAvg = (int)(cpuSum / nSamp);
    }

    // 1) report.md
    {
        char head[64];
        FmtTime(Now(), "%Y-%m-%d %H:%M", head, (int)sizeof(head));
        std::string md = "# NotchMon 策略实验报告\r\n\r\n";
        md += std::string("导出时间：") + head + "（本机时区）\r\n\r\n";
        md += "## 口径（先看这段，再看数）\r\n\r\n";
        md += "- 资源读数仍只做**等长观测对照**（应用前后各 30 分钟）；资源读数差不等于前台响应收益。\r\n";
        md += "- 前台响应只按 Response A2 外部观察器口径记录：`mouse_down` / `foreground` / `object_show` 是回调交付时刻（QPC ticks），D1 焦点切换、D2 窗口显示只是代理量，不等于首帧可见；WM_NULL 探针往返单列代理量，不并入完成延迟。\r\n";
        md += "- 仅当动作试验与无动作基线**配对通过**（场景与负载匹配，且独立 D3 首帧/任务级完成通道给出 `t_done`）并与动作账尾部响应列逐字段对齐时，`bundle.json` 对应策略的 `response_benefit` 才给出实测判定；未测量、观察中、不可比、数据不足时一律保持 `null`，`recommended` 恒为 `false`。\r\n";
        md += "- 窗口未满 30 分钟 → 记「观察中」；窗口满后每窗至少 90 档且 CPU 有效档不少于三分之二，才参与结论；两窗 CPU 均值差超过 25% → 记「不可比」，不提供收益差值。\r\n";
        md += "- 一次只动一组数；候选来自体检或外部导入，**导入不会自动应用**。\r\n\r\n";

        char tmp[256];
        md += "## 机器\r\n\r\n";
        _snprintf_s(tmp, sizeof(tmp), _TRUNCATE, "- 物理内存 %d MB；提交上限 %d MB；逻辑核 %d；最高频率 %d MHz\r\n\r\n",
                    mtRam, mtCommit, mtCores, mtMhz);
        md += tmp;

        md += "## 当前生效\r\n\r\n";
        if (curVer[0]) {
            char tbuf[32] = { 0 };
            if (nRuns > 0) FmtTime(runs[nRuns - 1].t, "%Y-%m-%d %H:%M", tbuf, 32);
            _snprintf_s(tmp, sizeof(tmp), _TRUNCATE, "- 当前：%s（应用时间 %s，已跑 %lld 分钟）\r\n\r\n",
                        curVer, tbuf[0] ? tbuf : "未知", (long long)((Now() - ExpAppliedAt()) / 60));
            md += tmp;
        } else {
            md += "- 当前：（尚未应用任何候选，跑的是装机体检那一份）\r\n\r\n";
        }

        NmProfile ps[EXP_PROF_MAX];
        int n = ExpList(ps, EXP_PROF_MAX);
        md += "## 策略库（全量）\r\n\r\n";
        md += "| ver | 来源 | 生成 | 可用/待机/冷却 | 窗口 min | 样本 | 结论 | 可用低点差 | 待机峰值差 | 硬缺页差 | 资源判据计数 | 回弹判据计数 | 钉住 |\r\n";
        md += "|---|---|---|---|---|---|---|---|---|---|---|---|---|\r\n";
        static const char* cls[7] = { "观察中", "历史指标分类", "历史指标分类", "不可比", "历史指标分类", "数据不足", "仅资源对照" };
        for (int i = 0; i < n; ++i) {
            char line[260];
            char availDelta[32] = "—", standbyDelta[32] = "—", hfDelta[32] = "—";
            int c = (ps[i].classify >= 0 && ps[i].classify <= 6) ? ps[i].classify : 0;
            if (ps[i].hasBase && ps[i].classify != 3) {
                _snprintf_s(availDelta, sizeof(availDelta), _TRUNCATE, "%+d MB", ps[i].availGainMB);
                _snprintf_s(standbyDelta, sizeof(standbyDelta), _TRUNCATE, "%+d MB", ps[i].standbyCutMB);
            }
            if (ps[i].hfDeltaValid && ps[i].classify != 3)
                _snprintf_s(hfDelta, sizeof(hfDelta), _TRUNCATE, "%+d%%", ps[i].hfDeltaPct);
            const char* state = (!ps[i].applied && ps[i].winSec == 0) ? "未应用" : cls[c];
            _snprintf_s(line, sizeof(line), _TRUNCATE,
                        "| %s | %s | %s | %d / %d / %d | %d | %d | %s | %s | %s | %s | %d | %d | %s |\r\n",
                        ps[i].ver, ps[i].src, ps[i].when, ps[i].aAvail, ps[i].aStandby,
                        ps[i].aCooldown, ps[i].winSec / 60, ps[i].samples, state,
                        availDelta, standbyDelta, hfDelta,
                        ps[i].trueSave, ps[i].rebound, ps[i].pinned ? "是" : "");
            md += line;
        }

        md += "\r\n## 运行记录（runs.csv）\r\n\r\n";
        if (nRuns == 0) md += "（还没有应用记录）\r\n";
        else {
            md += "| 应用时刻 | ver | 上一份 |\r\n|---|---|---|\r\n";
            for (int i = 0; i < nRuns; ++i) {
                char tbuf[32] = { 0 };
                FmtTime(runs[i].t, "%Y-%m-%d %H:%M:%S", tbuf, 32);
                _snprintf_s(tmp, sizeof(tmp), _TRUNCATE, "| %s | %s | %s |\r\n", tbuf, runs[i].ver,
                            runs[i].prev[0] ? runs[i].prev : "-");
                md += tmp;
            }
        }

        md += "\r\n## 采样概况（samples.csv，10 s 一档）\r\n\r\n";
        if (nSamp == 0) md += "（samples.csv 还是空的：主程序跑满 10 s 定时后才会落档）\r\n";
        else {
            char t1[32] = { 0 }, t2[32] = { 0 };
            FmtTime(sFirst, "%m-%d %H:%M", t1, 32);
            FmtTime(sLast, "%m-%d %H:%M", t2, 32);
            _snprintf_s(tmp, sizeof(tmp), _TRUNCATE,
                        "- 档数 %d，覆盖 %s → %s\r\n- 可用：低点 %d / 均值 %d MB；待机：峰值 %d / 均值 %d MB\r\n"
                        "- 硬缺页峰值 %d/s；CPU 均值 %d%%\r\n",
                        nSamp, t1, t2, sAvMin, sAvAvg, sStMax, sStAvg, sHfMax, sCpuAvg);
            md += tmp;
        }

        md += "\r\n## 最近 60 档明细\r\n\r\n```csv\r\nt,avail,standby,free,hardfault,commit,cpu,queue\r\n";
        int st = (nSamp > 60) ? (nSamp - 60) : 0;
        for (int i = st; i < nSamp; ++i) {
            Samp& s = samps[(size_t)i];
            char line[128];
            _snprintf_s(line, sizeof(line), _TRUNCATE, "%lld,%d,%d,%d,%d,%d,%d,%d\r\n",
                        s.t, s.avail, s.standby, s.free, s.hf, s.commit, s.cpu, s.queue);
            md += line;
        }
        md += "```\r\n\r\n";

        md += "## 给 AI 的下一步\r\n\r\n";
        md += "1. 看 `bundle.json`：`profiles` 有每份的参数、可用量变化与资源判据计数；前台响应未测量，响应收益未知。`runs` 有应用时刻，`samples` 有明细统计；\r\n";
        md += "2. 一次只改一组数，输出固定 schema（`avail_low_mb` / `standby_purge_mb` / `cooldown_normal_s` / `hardfault_high_s`）；\r\n";
        md += "3. 放进 `data\\import\\` 后点「导入策略」，面板只生成候选，由人确认后再应用。\r\n";

        wchar_t fp[520];
        _snwprintf_s(fp, 520, _TRUNCATE, L"%s\\report.md", dir);
        if (!WriteAll(fp, md)) { ExpExportCleanup(dir); return 0; }
        NM_EXP_EXPORT_TEST_STAGE(2);
    }

    // 2) bundle.json：给 AI 的全量数据（机器 + 策略 + 运行 + 采样 + 动作）
    {
        std::string js = "{\r\n  \"nm_bundle\": 2,\r\n  \"schema_hint\": \"一次只改一组；四键 avail_low_mb/standby_purge_mb/cooldown_normal_s/hardfault_high_s；导入只生成候选\",\r\n";
        js += "  \"export_at\": ";
        char b[1024]; _snprintf_s(b, sizeof(b), _TRUNCATE, "%lld", Now());
        js += b; js += ",\r\n";
        _snprintf_s(b, sizeof(b), _TRUNCATE,
                    "  \"window_sec\": 1800,\r\n  \"machine\": {\"ram_mb\":%d,\"commit_limit_mb\":%d,\"logical_cores\":%d,\"max_mhz\":%d},\r\n",
                    mtRam, mtCommit, mtCores, mtMhz);
        js += b;

        js += "  \"current\": {\"ver\":\"";
        js += curVer[0] ? curVer : "";
        js += "\",\"applied_at\":";
        _snprintf_s(b, sizeof(b), _TRUNCATE, "%lld", ExpAppliedAt());
        js += b;
        js += "},\r\n";

        // 采样概况
        _snprintf_s(b, sizeof(b), _TRUNCATE,
                    "  \"samples_summary\": {\"count\":%d,\"first_t\":%lld,\"last_t\":%lld,"
                    "\"avail_min\":%d,\"avail_avg\":%d,\"standby_max\":%d,\"standby_avg\":%d,"
                    "\"hardfault_max\":%d,\"cpu_avg\":%d},\r\n",
                    nSamp, sFirst, sLast, sAvMin, sAvAvg, sStMax, sStAvg, sHfMax, sCpuAvg);
        js += b;

        // 运行记录
        js += "  \"runs\": [";
        for (int i = 0; i < nRuns; ++i) {
            _snprintf_s(b, sizeof(b), _TRUNCATE,
                        "%s\r\n    {\"t\":%lld,\"ver\":\"%s\",\"prev\":\"%s\"}",
                        i ? "," : "", runs[i].t, runs[i].ver, runs[i].prev);
            js += b;
        }
        js += nRuns ? "\r\n  ],\r\n" : "],\r\n";

        // 策略库（补每份的完整参数）
        NmProfile ps[EXP_PROF_MAX];
        int n = ExpList(ps, EXP_PROF_MAX);
        js += "  \"profiles\": [";
        for (int i = 0; i < n; ++i) {
            wchar_t vw[32], vp[520];
            Wz(ps[i].ver, vw, 32);
            _snwprintf_s(vp, 520, _TRUNCATE, L"%s\\data\\params_%s.json", s_root, vw);
            std::string pjv;
            ReadAll(vp, &pjv);
            int hf = 0, freeLow = 0, cdDanger = 0;
            JInt(pjv, "hardfault_high_s", &hf);
            JInt(pjv, "free_low_pct", &freeLow);
            JInt(pjv, "cooldown_danger_s", &cdDanger);
            double freeLowPct = 0;
            JNum(pjv, "free_low_pct", &freeLowPct);

            std::string item = i ? ",\r\n    {" : "\r\n    {";
            _snprintf_s(b, sizeof(b), _TRUNCATE,
                        "\"ver\":\"%s\",\"src\":\"%s\",\"when\":\"%s\",\"applied\":%d,\"pinned\":%d,"
                        "\"classify\":%d,\"win_sec\":%d,\"samples\":%d,",
                        ps[i].ver, ps[i].src, ps[i].when,
                        ps[i].applied, ps[i].pinned, ps[i].classify, ps[i].winSec, ps[i].samples);
            item += b;
            const char* state = (!ps[i].applied && ps[i].winSec == 0) ? "未应用" :
                (ps[i].classify == 0 ? "观察中" : ps[i].classify == 3 ? "不可比" :
                 ps[i].classify == 5 ? "数据不足" : "仅资源对照");
            item += "\"state\":\"";
            item += state;
            // 配对通过才给出 response_benefit；否则保持 null。recommended 恒为 false。
            const RespPairRec* pass = NULL;
            for (size_t r = 0; r < respPairs.size(); ++r)
            {
                const RespPairRec& pr = respPairs[r];
                if (pr.ver != ps[i].ver) continue;
                if (!RespPairPass(pr)) continue;
                if (!ActionRowMatchesPair(actionsCsv, pr)) continue;
                pass = &pr;   // 取最新一条满足条件的配对
            }
            if (pass)
            {
                char lat[64];
                const double ms = (double)(pass->tDone - pass->tInput) * 1000.0 /
                                  (double)pass->qpcFrequency;
                _snprintf_s(lat, sizeof(lat), _TRUNCATE, "%.3f", ms);
                item += "\",\"evaluation_scope\":\"resource_observation+response_measurement\",\"response_benefit\":{";
                item += "\"verdict\":\"paired_ok\",\"trial_id\":\"";
                item += JsonEsc(pass->trialId);
                item += "\",\"baseline_trial_id\":\"";
                item += JsonEsc(pass->pairTrialId);
                item += "\",\"match\":\"matched\",\"done_level\":\"D3\",\"t_input\":";
                _snprintf_s(b, sizeof(b), _TRUNCATE, "%lld", pass->tInput); item += b;
                item += ",\"t_done\":";
                _snprintf_s(b, sizeof(b), _TRUNCATE, "%lld", pass->tDone); item += b;
                item += ",\"qpc_frequency\":";
                _snprintf_s(b, sizeof(b), _TRUNCATE, "%lld", pass->qpcFrequency); item += b;
                item += ",\"action_response_ms\":";
                item += lat;
                item += ",\"source\":\"";
                item += JsonEsc(pass->source);
                item += "\"},\"recommended\":false,";
            }
            else
            {
                item += "\",\"evaluation_scope\":\"resource_observation\",\"response_benefit\":null,\"recommended\":false,";
            }
            if (ps[i].hasBase && ps[i].classify != 3)
                _snprintf_s(b, sizeof(b), _TRUNCATE,
                        "\"gain\":{\"avail_gain_mb\":%d,\"standby_cut_mb\":%d,\"hf_delta_pct\":%s},"
                        "\"params\":{\"avail_low_mb\":%d,\"standby_purge_mb\":%d,\"cooldown_normal_s\":%d,"
                        "\"cooldown_danger_s\":%d,\"hardfault_high_s\":%d,\"free_low_pct\":%.3f}",
                        ps[i].availGainMB, ps[i].standbyCutMB,
                        ps[i].hfDeltaValid ? std::to_string(ps[i].hfDeltaPct).c_str() : "null",
                        ps[i].aAvail, ps[i].aStandby, ps[i].aCooldown, cdDanger, hf, freeLowPct);
            else
                _snprintf_s(b, sizeof(b), _TRUNCATE,
                        "\"gain\":{\"avail_gain_mb\":null,\"standby_cut_mb\":null,\"hf_delta_pct\":null},"
                        "\"params\":{\"avail_low_mb\":%d,\"standby_purge_mb\":%d,\"cooldown_normal_s\":%d,"
                        "\"cooldown_danger_s\":%d,\"hardfault_high_s\":%d,\"free_low_pct\":%.3f}",
                        ps[i].aAvail, ps[i].aStandby, ps[i].aCooldown, cdDanger, hf, freeLowPct);
            item += b;
            item += "}";
            js += item;
            (void)freeLow;
        }
        js += n ? "\r\n  ],\r\n" : "],\r\n";

        // 曲线（最后 120 档可用内存）
        js += "  \"curve_avail\": [";
        int stc = (nSamp > 120) ? (nSamp - 120) : 0;
        for (int i = stc; i < nSamp; ++i) {
            _snprintf_s(b, sizeof(b), _TRUNCATE, "%s%d", (i == stc) ? "" : ",", samps[(size_t)i].avail);
            js += b;
        }
        js += "],\r\n";

        // 动作（actions.csv 原样，最多 200 行）
        js += "  \"actions_csv\": \"";
        {
            int lines = 0;
            for (size_t i = 0; i < actionsCsv.size() && lines < 200; ++i) {
                char c = actionsCsv[i];
                if (c == '\r') continue;
                if (c == '\n') { ++lines; js += "\\n"; continue; }
                if (c == '"' || c == '\\') { js += '\\'; js += c; continue; }
                js += c;
            }
        }
        js += "\"\r\n}\r\n";

        wchar_t fp[520];
        _snwprintf_s(fp, 520, _TRUNCATE, L"%s\\bundle.json", dir);
        if (!WriteAll(fp, js)) { ExpExportCleanup(dir); return 0; }
    }

    // 3) samples.csv：原样搬一份；空表也落表头，AI 才看得懂 schema。
    {
        wchar_t to[520];
        _snwprintf_s(to, 520, _TRUNCATE, L"%s\\samples.csv", dir);
        if (!WriteAll(to, samplesCsv)) { ExpExportCleanup(dir); return 0; }
    }

    NM_EXP_EXPORT_TEST_STAGE(3);
    // This is a point-in-time export: accept newer samples after this check,
    // but never publish a package assembled across two sample generations.
    {
        CRITICAL_SECTION* cs = SampCs(); EnterCriticalSection(cs);
        wchar_t samplePath[520];
        _snwprintf_s(samplePath, 520, _TRUNCATE, L"%s\\data\\samples.csv", exportRoot);
        WIN32_FILE_ATTRIBUTE_DATA finalData = {};
        bool finalExists = GetFileAttributesExW(samplePath, GetFileExInfoStandard, &finalData) != 0;
        DWORD finalError = finalExists ? ERROR_SUCCESS : GetLastError();
        bool fileStable = sampleFileExists == finalExists &&
            (finalExists || finalError == ERROR_FILE_NOT_FOUND || finalError == ERROR_PATH_NOT_FOUND) &&
            (!sampleFileExists ||
             (sampleFileBefore.nFileSizeLow == finalData.nFileSizeLow &&
              sampleFileBefore.nFileSizeHigh == finalData.nFileSizeHigh &&
              sampleFileBefore.ftLastWriteTime.dwLowDateTime == finalData.ftLastWriteTime.dwLowDateTime &&
              sampleFileBefore.ftLastWriteTime.dwHighDateTime == finalData.ftLastWriteTime.dwHighDateTime));
        bool generationStable = s_sampGeneration == exportGeneration && s_sampN == 0 && !s_sampWriteBlocked &&
            _wcsicmp(s_root, exportRoot) == 0 && fileStable;
        LeaveCriticalSection(cs);
        if (!generationStable) { ExpExportCleanup(dir); return 0; }
    }

    NM_EXP_EXPORT_TEST_STAGE(4);
    if (outDir && cap > 0) wcsncpy_s(outDir, (size_t)cap, dir, _TRUNCATE);
    return 1;
}

// ---------------------------------------------------------------------------
// 动作账 data\actions.csv —— 一行一次动作，内存与 CPU 落在同一行
// 列（前 19 列）：t0,t1,kind,ver,avail0,sb0,avail1,sb1,cpu_b,cpu_a,cpu_pk,ok,mb,sec,scen,fz0,fz1,hf_b,hf_a
// 尾部响应列（步骤 4 冻结，只追加，老行位置不变）：
//   resp_input,resp_fg,resp_show,resp_done = 输入/前台/显示/完成时刻 QPC ticks（-1=未测量）
//   resp_level = D1/D2/D3 完成判据级别（none=未测量）；resp_probe_ms = 探针往返 ms（-1=未开/未测）
//   resp_status = ok/incomplete/target_lost/incomparable/clock_error（空串=未测量）
//   resp_dropped = 本次运行丢弃条数（0=无记录）；resp_source = 观察器 CSV 路径:行号（-=无来源）
//
// 为什么要有这张表：采样是连续的（samples.csv，10 s 一档），动作是离散的；
// 只报"可用涨了多少"会漏掉最大的收益维度（CPU），而且脱离窗口就是拿曲线肉眼猜。
// 这里给每次动作一个主键 t0，前 60 秒 / 后 60 秒的 CPU 均值与峰值都按 t0 去 samples 里切。
//
// 5.10.0 起补两对列（只追加在尾部，老行的位置不变）：
//   fz0/fz1 = 空闲+零页的前后值。清待机只把页从 standby 搬到 free，Available 不变；
//             要看这次到底"腾出多少立刻能给出去的内存"，只能看这一对。
//   hf_b/hf_a = 硬缺页率（次/秒）。清理如果有效，后窗的硬缺页必须比前窗低；
//             没有这一对，任何"收益"都只是读数差，不是收益。
// 写法：动作开始先落一行（后段填 -1）；t0+75 s 之后用 samples 回填。进程中途退出也能在下次启动补上。
// ---------------------------------------------------------------------------
static void ActSplitAll(const std::string& text, std::vector<std::string>* out)
{
    out->clear();
    size_t pos = 0;
    while (pos < text.size())
    {
        size_t e = text.find('\n', pos);
        if (e == std::string::npos) e = text.size();
        std::string ln = text.substr(pos, e - pos);
        if (!ln.empty() && ln[ln.size() - 1] == '\r') ln.erase(ln.size() - 1);
        out->push_back(ln);
        pos = e + 1;
    }
}

static std::string ActJoinAll(const std::vector<std::string>& lines)
{
    std::string s;
    for (size_t i = 0; i < lines.size(); ++i) { s += lines[i]; s += "\r\n"; }
    return s;
}

// 表头迁移：老表（14 / 15 / 19 列）就地换成当前表头。判据用最新尾部列名，
// 因为以后还会加列——判 "hf_a" 只能升到 5.10.23，永远追不上。
static bool ActHeaderOld(const std::string& head)
{
    return head.find("t0,") == 0 && head.find("resp_source") == std::string::npos;
}

// 字段级改写：只动指定列，其余原样保留。
// 为什么不用 printf 重排整行：5.9.9 的回填重排漏掉了 scen（15 列变 14 列），
// 而现场没人发现——因为没有任何一处校验列数。以后再加列也不能靠"记得写全"。
static void ActSet(std::vector<std::string>* c, size_t idx, const char* v)
{
    while (c->size() <= idx) c->push_back("-1");
    (*c)[idx] = (v && v[0]) ? v : "-1";
}

static void ActSetInt(std::vector<std::string>* c, size_t idx, int v)
{
    char b[24];
    _snprintf_s(b, sizeof(b), _TRUNCATE, "%d", v);
    ActSet(c, idx, b);
}

static std::string ActRowOf(const std::vector<std::string>& c)
{
    std::string s;
    for (size_t i = 0; i < c.size(); ++i) { if (i) s += ","; s += c[i]; }
    return s;
}

// 老行补齐到当前列数：尾部 9 个响应列按各自哨兵补，不反推任何测量值（6.2 纪律：
// 未测量保持哨兵，绝不把未知写成 0 收益）。已有尾部值原样保留，只补缺的槽位。
static void ActPadRow(std::vector<std::string>* c)
{
    static const char* tail[ACT_COLS - ACT_COLS_OLD] = {
        "-1", "-1", "-1", "-1", "none", "-1", "", "0", "-"
    };
    while (c->size() < ACT_COLS_OLD) c->push_back("-1");
    for (size_t j = 0; j < sizeof(tail) / sizeof(tail[0]); ++j)
        if (c->size() <= ACT_COLS_OLD + j) c->push_back(tail[j]);
}

// 硬缺页窗口均值：只算 >0 的档（-1 是"这一拍没采到"，0 是"确实没有缺页"——
// 后者要算进去，否则空闲期的低缺页会被自己的缺失值抬成高缺页）
static int ActHfAvg(const Samp* sp, int n, long long a, long long b, int* used)
{
    long long sum = 0; int cnt = 0;
    for (int i = 0; i < n; ++i)
    {
        if (sp[i].t < a || sp[i].t > b) continue;
        if (sp[i].hf < 0) continue;
        sum += sp[i].hf; ++cnt;
    }
    if (used) *used = cnt;
    return cnt ? (int)(sum / cnt) : -1;
}

static int ActCpuAvg(const Samp* sp, int n, long long a, long long b, int* used)
{
    long long sum = 0; int cnt = 0;
    for (int i = 0; i < n; ++i)
    {
        if (sp[i].t < a || sp[i].t > b) continue;
        if (sp[i].cpu <= 0) continue;
        sum += sp[i].cpu; ++cnt;
    }
    if (used) *used = cnt;
    return cnt ? (int)(sum / cnt) : -1;
}

static int ExpActBeginImpl(const char* kind, const char* ver, int availMB, int sbMB, int fzMB, const char* scen)
{
    if (!s_ready) return 0;
    wchar_t p[520]; P(p, 520, L"data\\actions.csv");
    std::string text; ReadAll(p, &text);
    std::vector<std::string> lines; ActSplitAll(text, &lines);
    if (lines.empty() || lines[0].find("t0,") != 0) lines.insert(lines.begin(), std::string(ACT_HEADER));
    else if (ActHeaderOld(lines[0]))
    {
        lines[0] = ACT_HEADER;   // 老表头就地迁移
        // 老数据行补齐到当前列数：既有尾部补 -1，响应列按各自哨兵补（不反推测量值）。
        // 不补的话，同一张表里"表头 28 列、数据 14 列"，任何按列号取值的脚本都会在
        // 最后几列拿到空字符串，错得悄无声息。
        for (size_t i = 1; i < lines.size(); ++i)
        {
            std::vector<std::string> c; SplitCSV(lines[i], &c);
            if (c.size() < 14) continue;
            ActPadRow(&c);
            lines[i] = ActRowOf(c);
        }
    }

    long long t0 = Now();
    // 前 19 列口径不变；尾部 9 个响应列先落默认哨兵，等待配对/观察层回填。
    char row[320];
    _snprintf_s(row, sizeof(row), _TRUNCATE,
        "%lld,-1,%s,%s,%d,%d,-1,-1,-1,-1,-1,-1,0,0,%s,%d,-1,-1,-1,-1,-1,-1,-1,none,-1,,0,-",
        t0, kind ? kind : "act", ver ? ver : "-", availMB, sbMB,
        (scen && scen[0]) ? scen : "-", fzMB);
    lines.push_back(row);
    if (lines.size() > 260) lines.erase(lines.begin() + 1, lines.begin() + (int)(lines.size() - 260));
    WriteAll(p, ActJoinAll(lines));
    s_actT0 = t0;                        // 记住"这一行是本进程开的"，收尾只认这一行
    return 1;
}

static int ExpActEndImpl(int ok, int mb)
{
    if (!s_ready) return 0;
    wchar_t p[520]; P(p, 520, L"data\\actions.csv");
    std::string text; if (!ReadAll(p, &text)) return 0;
    std::vector<std::string> lines; ActSplitAll(text, &lines);
    for (size_t i = lines.size(); i > 1; --i)
    {
        std::vector<std::string> c;
        SplitCSV(lines[i - 1], &c);
        if (c.size() >= 14 && atoi(c[11].c_str()) < 0)
        {
            // 只收自己开的那一行。重启前留下的空行、别人开的行都不许被这一轮的结论覆盖，
            // 否则「13:00 那一跑」的收益会被写到「12:57 那一跑」头上，账本看起来有数、其实错配。
            if (s_actT0 > 0 && _atoi64(c[0].c_str()) != s_actT0) return 0;
            ActSetInt(&c, 11, ok);
            ActSetInt(&c, 12, mb);
            ActPadRow(&c);   // 补齐老行缺失的响应列哨兵；新列已有值原样保留
            lines[i - 1] = ActRowOf(c);
            WriteAll(p, ActJoinAll(lines));
            s_actT0 = 0;
            return 1;
        }
    }
    return 0;
}

// 撤行：只撤最后一行且必须还是「未收尾」状态（ok<0）。已经收尾的行不许撤。
static int ExpActAbortImpl(void)
{
    if (!s_ready) return 0;
    wchar_t p[520]; P(p, 520, L"data\\actions.csv");
    std::string text; if (!ReadAll(p, &text)) return 0;
    std::vector<std::string> lines; ActSplitAll(text, &lines);
    if (lines.size() < 2) return 0;
    std::vector<std::string> c;
    SplitCSV(lines.back(), &c);
    if (c.size() < 14 || atoi(c[11].c_str()) >= 0) return 0;
    lines.pop_back();
    WriteAll(p, ActJoinAll(lines));
    s_actT0 = 0;
    return 1;
}

// 自愈：把「上一轮开了头、但本进程（或上一个进程）没来得及收尾」的行按已有数据结掉。
// 只碰 t1 已经回填（窗口跑满）、ok 还是 -1、并且已经过了 minAge 秒的行：
// 判据和 FinishOptimizeAccounting 完全一致（可用增量 ≥100 MB 才算真救），不另立标准。
static int ExpActSweepStaleImpl(int minAge)
{
    if (!s_ready) return 0;
    wchar_t p[520]; P(p, 520, L"data\\actions.csv");
    std::string text; if (!ReadAll(p, &text)) return 0;
    std::vector<std::string> lines; ActSplitAll(text, &lines);
    if (lines.size() < 2) return 0;
    long long now = Now();
    int fixed = 0;
    for (size_t i = 1; i < lines.size(); ++i)
    {
        std::vector<std::string> c;
        SplitCSV(lines[i], &c);
        if (c.size() < 14) continue;
        if (atoi(c[11].c_str()) >= 0) continue;                  // 已收尾
        long long t1 = _atoi64(c[1].c_str());
        if (t1 <= 0) continue;                                   // 窗口还没跑满：交给回填
        if (now - t1 < minAge) continue;
        int a0 = atoi(c[4].c_str()), a1 = atoi(c[6].c_str());
        // 有 fz 前后值就以 fz 为准（清待机时可用不涨，只有 fz 涨）；没有才退回可用差
        int fz0 = (c.size() >= 17) ? atoi(c[15].c_str()) : -1;
        int fz1 = (c.size() >= 17) ? atoi(c[16].c_str()) : -1;
        int d = -1;
        if (fz0 >= 0 && fz1 >= 0) d = fz1 - fz0;
        else if (a0 > 0 && a1 > 0) d = a1 - a0;
        int hf0 = (c.size() >= 19) ? atoi(c[17].c_str()) : -1;
        int hf1 = (c.size() >= 19) ? atoi(c[18].c_str()) : -1;
        int ok = (d >= 100 && hf0 >= 0 && hf1 >= 0 && hf1 < hf0) ? 1 : 0;
        ActSetInt(&c, 11, ok);
        ActSetInt(&c, 12, d);
        ActPadRow(&c);   // 自愈只结既有结论列，响应列已有值不覆盖、不截断
        lines[i] = ActRowOf(c);
        ++fixed;
    }
    if (fixed) WriteAll(p, ActJoinAll(lines));
    return fixed;
}

// 回填窗口：动作后段 15–75 秒的平均与峰值。5 秒节流，没有待回填行就直接返回（不读 samples）。
static void ExpActFinalizeImpl(void)
{
    if (!s_ready) return;
    static long long lastChk = 0;
    long long now = Now();
    if (now - lastChk < 5) return;
    lastChk = now;

    wchar_t p[520]; P(p, 520, L"data\\actions.csv");
    std::string text; if (!ReadAll(p, &text)) return;
    std::vector<std::string> lines; ActSplitAll(text, &lines);
    if (lines.size() < 2) return;

    bool pending = false;
    for (size_t i = 1; i < lines.size(); ++i)
    {
        std::vector<std::string> c;
        SplitCSV(lines[i], &c);
        if (c.size() >= 14 && atoi(c[9].c_str()) < 0) { pending = true; break; }
    }
    if (!pending) return;

    static std::vector<Samp> smp;
    if (smp.size() != 4096) smp.resize(4096);
    int sn = LoadSamples(smp.data(), (int)smp.size());
    // 文件里最新一档的时间：回填读的就是这份落盘文件，攒 6 档才写一次，
    // 所以"窗口跑满 t0+75"不等于"文件已经有 t0+75 那一档"。
    long long tLastSamp = 0;
    for (int k = 0; k < sn; ++k)
    {
        if (smp[k].t > tLastSamp) tLastSamp = smp[k].t;
    }

    bool dirty = false;
    for (size_t i = 1; i < lines.size(); ++i)
    {
        std::vector<std::string> c;
        SplitCSV(lines[i], &c);
        if (c.size() < 14) continue;
        if (atoi(c[9].c_str()) >= 0) continue;                 // 已回填
        long long t0 = _atoi64(c[0].c_str());
        if (t0 <= 0) continue;
        if (now < t0 + 75) continue;                            // 窗口还没跑满
        // 文件还没越过窗口末端就不结算。判据用"文件最新一档 >= t0+75"，不用档数：
        // 慢拍会把 60 秒窗压成 3 档，按档数卡会把正常行也拖住；而截断的真身是"文件落后"。
        // 现场证据（#8 行 18:42:37）：hf_a 记 6144，按文件 6 档应是 4132；cpu_a 记 83（4 档）
        // 对 81（6 档）。到 t0+300 仍落后才按现有档结算，不让行永远悬空。
        if (tLastSamp < t0 + 75 && now < t0 + 300) continue;

        int ub = 0, ua = 0;
        int cpuB = ActCpuAvg(smp.data(), sn, t0 - 60, t0, &ub);
        int cpuA = ActCpuAvg(smp.data(), sn, t0 + 15, t0 + 75, &ua);
        int peak = -1;
        for (int k = 0; k < sn; ++k)
        {
            if (smp[k].t < t0 || smp[k].t > t0 + 75) continue;
            if (smp[k].cpu > peak) peak = smp[k].cpu;
        }
        // 后段的内存读数取窗口末尾最近的一档；空闲+零页同样取最近一档
        int avail1 = -1, sb1 = -1, fz1 = -1;
        long long bestT = -1;
        for (int k = 0; k < sn; ++k)
        {
            if (smp[k].t > t0 + 75) continue;
            if (smp[k].t <= bestT) continue;
            bestT = smp[k].t;
            avail1 = smp[k].avail; sb1 = smp[k].standby; fz1 = smp[k].free;
        }
        // fz0 由 Begin 落；老行（15 列升级上来的）没有，用 t0 之前最近一档补
        int fz0 = (c.size() >= 17) ? atoi(c[15].c_str()) : -1;
        if (fz0 < 0)
        {
            long long best0 = -1;
            for (int k = 0; k < sn; ++k)
            {
                if (smp[k].t > t0 || smp[k].t < t0 - 120) continue;
                if (smp[k].t <= best0) continue;
                best0 = smp[k].t; fz0 = smp[k].free;
            }
        }
        int hfB = ActHfAvg(smp.data(), sn, t0 - 60, t0, NULL);
        int hfA = ActHfAvg(smp.data(), sn, t0 + 15, t0 + 75, NULL);
        if (atoi(c[11].c_str()) < 0)
        {
            int mb = atoi(c[12].c_str());
            int ok = (mb >= 100 && hfB >= 0 && hfA >= 0 && hfA < hfB) ? 1 : 0;
            ActSetInt(&c, 11, ok);              // FZ 达标但停顿没变差，仍然不算成功
        }

        ActSetInt(&c, 1, (int)(t0 + 75));
        ActSetInt(&c, 6, avail1);
        ActSetInt(&c, 7, sb1);
        ActSetInt(&c, 8, cpuB);
        ActSetInt(&c, 9, cpuA);
        ActSetInt(&c, 10, peak);
        ActSetInt(&c, 13, 75);
        ActSetInt(&c, 15, fz0);
        ActSetInt(&c, 16, fz1);
        ActSetInt(&c, 17, hfB);
        ActSetInt(&c, 18, hfA);
        ActPadRow(&c);   // 回填只更新既有资源列；响应列已有值不覆盖、不截断
        lines[i] = ActRowOf(c);
        dirty = true;
    }
    if (dirty)
    {
        // 老表头也要跟着迁移：回填会往行尾追加 fz/hf，表头不换就会"列数比表头多 4"
        if (!lines.empty() && ActHeaderOld(lines[0])) lines[0] = ACT_HEADER;
        WriteAll(p, ActJoinAll(lines));
    }
}

static void ExpActionRowParse(const std::vector<std::string>& c, NmActionRow* out)
{
    memset(out, 0, sizeof(*out));
    out->t0 = _atoi64(c[0].c_str()); out->t1 = _atoi64(c[1].c_str());
    strncpy_s(out->kind, sizeof(out->kind), c[2].c_str(), _TRUNCATE);
    strncpy_s(out->ver, sizeof(out->ver), c[3].c_str(), _TRUNCATE);
    out->avail0 = atoi(c[4].c_str()); out->sb0 = atoi(c[5].c_str());
    out->avail1 = atoi(c[6].c_str()); out->sb1 = atoi(c[7].c_str());
    out->cpuB = atoi(c[8].c_str()); out->cpuA = atoi(c[9].c_str());
    out->cpuPeak = atoi(c[10].c_str()); out->ok = atoi(c[11].c_str());
    out->mb = atoi(c[12].c_str()); out->sec = atoi(c[13].c_str());
    out->fz0 = out->fz1 = out->hf0 = out->hf1 = -1;
    if (c.size() >= 17) { out->fz0 = atoi(c[15].c_str()); out->fz1 = atoi(c[16].c_str()); }
    if (c.size() >= 19) { out->hf0 = atoi(c[17].c_str()); out->hf1 = atoi(c[18].c_str()); }
    out->scen[0] = 0;
    if (c.size() >= 15) strncpy_s(out->scen, sizeof(out->scen), c[14].c_str(), _TRUNCATE);
    // 响应测量列：老行/缺列一律落哨兵，不反推任何测量值。
    out->respInput = out->respFg = out->respShow = out->respDone = -1;
    out->respProbeMs = -1;
    out->respDropped = 0;
    strncpy_s(out->respLevel, sizeof(out->respLevel), "none", _TRUNCATE);
    out->respStatus[0] = 0;
    strncpy_s(out->respSource, sizeof(out->respSource), "-", _TRUNCATE);
    if (c.size() > 19) out->respInput = _atoi64(c[19].c_str());
    if (c.size() > 20) out->respFg = _atoi64(c[20].c_str());
    if (c.size() > 21) out->respShow = _atoi64(c[21].c_str());
    if (c.size() > 22) out->respDone = _atoi64(c[22].c_str());
    if (c.size() > 23) strncpy_s(out->respLevel, sizeof(out->respLevel), c[23].c_str(), _TRUNCATE);
    if (c.size() > 24) out->respProbeMs = atoi(c[24].c_str());
    if (c.size() > 25) strncpy_s(out->respStatus, sizeof(out->respStatus), c[25].c_str(), _TRUNCATE);
    if (c.size() > 26) out->respDropped = (unsigned long long)_atoi64(c[26].c_str());
    if (c.size() > 27) strncpy_s(out->respSource, sizeof(out->respSource), c[27].c_str(), _TRUNCATE);
}

static int ExpRecentActionsImpl(NmActionRow* out, int cap)
{
    if (!s_ready || !out || cap <= 0) return 0;
    wchar_t p[520]; P(p, 520, L"data\\actions.csv");
    // 与 ExpLastAction 同一套“大小 + 修改时间”缓存：io 线程每秒两调（面板末条动作 +
    // futile 结算），文件没变时不再整表重读。缓存未命中才 ReadAll，解析口径不变。
    static std::string s_text;
    static long long s_size = -1, s_wt = -1;
    long long sz = FileSize(p), wt = 0;
    {
        WIN32_FILE_ATTRIBUTE_DATA d;
        if (GetFileAttributesExW(p, GetFileExInfoStandard, &d))
        {
            LARGE_INTEGER li;
            li.LowPart = d.ftLastWriteTime.dwLowDateTime; li.HighPart = d.ftLastWriteTime.dwHighDateTime;
            wt = li.QuadPart;
        }
    }
    if (sz != s_size || wt != s_wt)
    {
        s_text.clear();
        ReadAll(p, &s_text);
        s_size = sz; s_wt = wt;
    }
    if (s_text.empty()) return 0;
    std::vector<std::string> lines; ActSplitAll(s_text, &lines);
    int n = 0;
    for (size_t i = lines.size(); i > 1 && n < cap; --i)
    {
        std::vector<std::string> c; SplitCSV(lines[i - 1], &c);
        if (c.size() < 14 || _atoi64(c[0].c_str()) <= 0) continue;
        ExpActionRowParse(c, &out[n++]);
    }
    return n;
}

// 一把临界区：这两张表是"界面 1 Hz 回填"与"快车道线程写行"共用的，不能各写各的
static CRITICAL_SECTION* ActCs(void)
{
    static CRITICAL_SECTION cs;
    static bool once = (InitializeCriticalSection(&cs), true);
    (void)once;
    return &cs;
}

int ExpActBegin(const char* kind, const char* ver, int availMB, int sbMB, int fzMB, const char* scen)
{
    CRITICAL_SECTION* cs = ActCs(); EnterCriticalSection(cs);
    int r = ExpActBeginImpl(kind, ver, availMB, sbMB, fzMB, scen);
    LeaveCriticalSection(cs); return r;
}

int ExpActEnd(int ok, int mb)
{
    CRITICAL_SECTION* cs = ActCs(); EnterCriticalSection(cs);
    int r = ExpActEndImpl(ok, mb);
    LeaveCriticalSection(cs); return r;
}

void ExpActFinalize(void)
{
    CRITICAL_SECTION* cs = ActCs(); EnterCriticalSection(cs);
    ExpActFinalizeImpl();
    LeaveCriticalSection(cs);
}

int ExpActLast(NmActionRow* out)
{
    CRITICAL_SECTION* cs = ActCs(); EnterCriticalSection(cs);
    int r = ExpRecentActionsImpl(out, 1);
    LeaveCriticalSection(cs); return r;
}

int ExpRecentActions(NmActionRow* out, int cap)
{
    CRITICAL_SECTION* cs = ActCs(); EnterCriticalSection(cs);
    int r = ExpRecentActionsImpl(out, cap);
    LeaveCriticalSection(cs); return r;
}

int ExpActAbort(void)
{
    CRITICAL_SECTION* cs = ActCs(); EnterCriticalSection(cs);
    int r = ExpActAbortImpl();
    LeaveCriticalSection(cs); return r;
}

int ExpActSweepStale(int minAgeSec)
{
    CRITICAL_SECTION* cs = ActCs(); EnterCriticalSection(cs);
    int r = ExpActSweepStaleImpl(minAgeSec);
    LeaveCriticalSection(cs); return r;
}

// 步骤 5：写入 actions.csv 最后一行的尾部响应列（9 列）。前 19 列不动；老行先补哨兵。
int ExpActSetResponse(long long inputTicks, long long fgTicks, long long showTicks,
                      long long doneTicks, const char* level, int probeMs,
                      const char* status, unsigned long long dropped, const char* source)
{
    if (!s_ready) return 0;
    CRITICAL_SECTION* cs = ActCs(); EnterCriticalSection(cs);
    wchar_t p[520]; P(p, 520, L"data\\actions.csv");
    std::string text;
    if (!ReadAll(p, &text)) { LeaveCriticalSection(cs); return 0; }
    std::vector<std::string> lines; ActSplitAll(text, &lines);
    if (lines.size() < 2) { LeaveCriticalSection(cs); return 0; }
    std::vector<std::string> c; SplitCSV(lines.back(), &c);
    if (c.size() < 14 || _atoi64(c[0].c_str()) <= 0) { LeaveCriticalSection(cs); return 0; }
    ActPadRow(&c);
    char b[64];
    _snprintf_s(b, sizeof(b), _TRUNCATE, "%lld", inputTicks); c[19] = b;
    _snprintf_s(b, sizeof(b), _TRUNCATE, "%lld", fgTicks); c[20] = b;
    _snprintf_s(b, sizeof(b), _TRUNCATE, "%lld", showTicks); c[21] = b;
    _snprintf_s(b, sizeof(b), _TRUNCATE, "%lld", doneTicks); c[22] = b;
    c[23] = (level && level[0]) ? RespCsvField(level) : "none";
    _snprintf_s(b, sizeof(b), _TRUNCATE, "%d", probeMs); c[24] = b;
    c[25] = (status && status[0]) ? RespCsvField(status) : "";
    _snprintf_s(b, sizeof(b), _TRUNCATE, "%llu", dropped); c[26] = b;
    c[27] = (source && source[0]) ? RespCsvField(source) : "-";
    lines.back() = ActRowOf(c);
    bool ok = WriteAll(p, ActJoinAll(lines));
    LeaveCriticalSection(cs);
    return ok ? 1 : 0;
}

// 步骤 5：配对结果存证 data\resp_pairs.csv（追加）。
// 列：ver,trial_id,pair_trial_id,match,status,level,t_input,t_done,qpc_frequency,source
int ExpRespRecordPair(const char* ver, const char* trialId, const char* pairTrialId,
                      const char* match, const char* status, const char* level,
                      long long tInput, long long tDone, long long qpcFrequency,
                      const char* source)
{
    if (!s_ready) return 0;
    CRITICAL_SECTION* cs = ActCs(); EnterCriticalSection(cs);
    wchar_t p[520]; P(p, 520, L"data\\resp_pairs.csv");
    std::string text;
    static const char* kPairHeader =
        "ver,trial_id,pair_trial_id,match,status,level,t_input,t_done,qpc_frequency,source";
    if (!ReadAll(p, &text) || text.empty())
        text = std::string(kPairHeader) + "\r\n";
    char b[64];
    std::string row;
    row += RespCsvField(ver);
    row += ","; row += RespCsvField(trialId);
    row += ","; row += RespCsvField(pairTrialId);
    row += ","; row += RespCsvField(match);
    row += ","; row += RespCsvField(status);
    row += ","; row += RespCsvField(level);
    _snprintf_s(b, sizeof(b), _TRUNCATE, "%lld", tInput); row += ","; row += b;
    _snprintf_s(b, sizeof(b), _TRUNCATE, "%lld", tDone); row += ","; row += b;
    _snprintf_s(b, sizeof(b), _TRUNCATE, "%lld", qpcFrequency); row += ","; row += b;
    row += ","; row += RespCsvField(source);
    row += "\r\n";
    if (text.size() >= 512 * 1024)
    {
        // 上限轮转：只保留表头，避免无界增长（与动作账 260 行口径的保守近似）。
        text = std::string(kPairHeader) + "\r\n";
    }
    text += row;
    bool ok = WriteAll(p, text);
    LeaveCriticalSection(cs);
    return ok ? 1 : 0;
}
