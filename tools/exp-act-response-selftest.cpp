// 离线单测：动作账尾部响应列（步骤 4）——表头列数/列名、老行迁移补齐哨兵、
// Begin→End→Finalize 链路回填不丢响应列、Abort 撤行、SweepStale 自愈不覆盖响应值、
// schema 好行/坏行判定、ExpExport 对有效动作账仍返回 1。
// Isolated offline test: creates a unique system-temp root; never uses cwd as data root.
#include <windows.h>
#include <stdio.h>
#include <string.h>
#include <time.h>
#include <vector>
#include <string>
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

static std::vector<std::string> Split(const std::string& line)
{
    std::vector<std::string> c;
    size_t pos = 0;
    while (true)
    {
        size_t comma = line.find(',', pos);
        if (comma == std::string::npos) { c.push_back(line.substr(pos)); break; }
        c.push_back(line.substr(pos, comma - pos));
        pos = comma + 1;
    }
    return c;
}

static std::vector<std::string> Lines(const char* text)
{
    std::vector<std::string> out;
    size_t pos = 0;
    while (pos < strlen(text))
    {
        size_t nl = strchr(text + pos, '\n') - text;
        if (nl < pos) nl = strlen(text);
        std::string ln = std::string(text + pos, nl - pos);
        if (!ln.empty() && ln[ln.size() - 1] == '\r') ln.erase(ln.size() - 1);
        if (!ln.empty()) out.push_back(ln);
        pos = nl + 1;
    }
    return out;
}

#define CHECK(x) do { if (!(x)) { printf("FAIL line %d: %s\n", __LINE__, #x); return 1; } } while (0)

static const char* kNewHeader =
    "t0,t1,kind,ver,avail0,sb0,avail1,sb1,cpu_b,cpu_a,cpu_pk,ok,mb,sec,scen,"
    "fz0,fz1,hf_b,hf_a,resp_input,resp_fg,resp_show,resp_done,resp_level,"
    "resp_probe_ms,resp_status,resp_dropped,resp_source";

static const char* kExpectCols[28] = {
    "t0","t1","kind","ver","avail0","sb0","avail1","sb1","cpu_b","cpu_a",
    "cpu_pk","ok","mb","sec","scen","fz0","fz1","hf_b","hf_a",
    "resp_input","resp_fg","resp_show","resp_done","resp_level","resp_probe_ms",
    "resp_status","resp_dropped","resp_source"
};

// 28 列新格式行，尾部带显式响应测量值，用于解析回读校验。
static const char kFilledRow[] =
    "100,175,clean,parse,1000,500,1100,400,20,10,30,1,100,75,office,"
    "200,300,90,80,111,222,333,444,D3,12,target_lost,7,events.csv:5";

static int TestParseBack(const wchar_t* root)
{
    CHECK(WriteT(root, L"data\\actions.csv",
        (std::string(kNewHeader) + "\r\n" + kFilledRow + "\r\n").c_str()));
    NmActionRow rows[4];
    CHECK(ExpRecentActions(rows, 4) == 1);
    const NmActionRow& r = rows[0];
    CHECK(r.respInput == 111 && r.respFg == 222 && r.respShow == 333 && r.respDone == 444);
    CHECK(strcmp(r.respLevel, "D3") == 0);
    CHECK(r.respProbeMs == 12);
    CHECK(strcmp(r.respStatus, "target_lost") == 0);
    CHECK(r.respDropped == 7);
    CHECK(strcmp(r.respSource, "events.csv:5") == 0);
    printf("PASS response columns parse back to struct\n");
    return 0;
}

static int TestHeaderAndLegacyMigration(const wchar_t* root)
{
    // 19 列老表头 + 两行老数据（一行 19 列、一行 15 列），Begin 触发就地迁移。
    const char* oldCsv =
        "t0,t1,kind,ver,avail0,sb0,avail1,sb1,cpu_b,cpu_a,cpu_pk,ok,mb,sec,scen,fz0,fz1,hf_b,hf_a\r\n"
        "100,175,clean,old1,1000,500,1100,400,20,10,30,1,100,75,office,200,300,90,80\r\n"
        "200,275,clean,old2,1000,500,-1,-1,-1,-1,-1,-1,512,0,heavy,200,-1,90,-1\r\n";
    CHECK(WriteT(root, L"data\\actions.csv", oldCsv));
    CHECK(ExpActBegin("clean", "mig", 1000, 800, 50, "office") == 1);

    char buf[4096] = { 0 };
    wchar_t p[MAX_PATH];
    CHECK(TestPath(root, L"data\\actions.csv", p, MAX_PATH));
    CHECK(ReadW(p, buf, sizeof(buf)));
    std::vector<std::string> lines = Lines(buf);
    CHECK(lines.size() == 4);                       // 表头 + 2 老行 + 1 新行
    CHECK(lines[0] == kNewHeader);
    std::vector<std::string> head = Split(lines[0]);
    CHECK(head.size() == 28);
    for (int k = 0; k < 28; ++k) CHECK(head[k] == kExpectCols[k]);

    // 第一行老数据：前 19 列原样保留，尾部 9 列按哨兵补齐。
    std::vector<std::string> c1 = Split(lines[1]);
    CHECK(c1.size() == 28);
    CHECK(c1[0] == "100" && c1[3] == "old1" && c1[14] == "office");
    CHECK(c1[19] == "-1" && c1[20] == "-1" && c1[21] == "-1" && c1[22] == "-1");
    CHECK(c1[23] == "none" && c1[24] == "-1" && c1[25] == "" && c1[26] == "0" && c1[27] == "-");
    // 第二行老数据（15 列升级上来）同样补齐，不反推测量值。
    std::vector<std::string> c2 = Split(lines[2]);
    CHECK(c2.size() == 28);
    CHECK(c2[3] == "old2" && c2[19] == "-1" && c2[23] == "none" && c2[27] == "-");
    // 新开的一行：28 列，响应列默认哨兵。
    std::vector<std::string> c3 = Split(lines[3]);
    CHECK(c3.size() == 28);
    CHECK(c3[19] == "-1" && c3[23] == "none" && c3[25] == "" && c3[26] == "0" && c3[27] == "-");
    printf("PASS legacy 19/15-col rows migrate with sentinel tail, old positions kept\n");
    return 0;
}

static int TestBeginEndFinalizeChain(const wchar_t* root)
{
    CHECK(WriteT(root, L"data\\actions.csv", ""));
    CHECK(ExpActBegin("clean", "chain", 1000, 800, 50, "heavy") == 1);

    char buf[4096] = { 0 };
    wchar_t p[MAX_PATH];
    CHECK(TestPath(root, L"data\\actions.csv", p, MAX_PATH));
    CHECK(ReadW(p, buf, sizeof(buf)));
    std::vector<std::string> lines = Lines(buf);
    CHECK(lines.size() == 2);
    std::vector<std::string> c = Split(lines[1]);
    CHECK(c.size() == 28);
    CHECK(c[19] == "-1" && c[23] == "none" && c[25] == "" && c[26] == "0" && c[27] == "-");

    CHECK(ExpActEnd(1, 120) == 1);
    CHECK(ReadW(p, buf, sizeof(buf)));
    lines = Lines(buf);
    c = Split(lines[1]);
    CHECK(c.size() == 28);
    CHECK(atoi(c[11].c_str()) == 1 && atoi(c[12].c_str()) == 120);
    // End 回填既有结论列后，响应列哨兵原样保留。
    CHECK(c[19] == "-1" && c[23] == "none" && c[25] == "" && c[26] == "0" && c[27] == "-");

    // Finalize 回填资源列；响应列不得被覆盖或截断。
    for (int i = 0; i < 8; ++i) ExpSample(1000 + i, 800, 40, 0, 12000, 55, 3, "heavy");
    ExpSampleFlush();
    ExpActFinalize();
    CHECK(ReadW(p, buf, sizeof(buf)));
    lines = Lines(buf);
    c = Split(lines[1]);
    CHECK(c.size() == 28);
    CHECK(c[19] == "-1" && c[23] == "none" && c[25] == "" && c[26] == "0" && c[27] == "-");
    printf("PASS Begin/End/Finalize keep 28 cols and response sentinels intact\n");
    return 0;
}

static int TestAbortRemovesRow(const wchar_t* root)
{
    CHECK(WriteT(root, L"data\\actions.csv", ""));
    CHECK(ExpActBegin("clean", "abort", 1000, 800, 50, "heavy") == 1);
    CHECK(ExpActAbort() == 1);
    char buf[2048] = { 0 };
    wchar_t p[MAX_PATH];
    CHECK(TestPath(root, L"data\\actions.csv", p, MAX_PATH));
    CHECK(ReadW(p, buf, sizeof(buf)));
    std::vector<std::string> lines = Lines(buf);
    CHECK(lines.size() == 1);                      // 只剩表头，整行撤掉
    CHECK(lines[0] == kNewHeader);
    printf("PASS Abort drops the whole pending row\n");
    return 0;
}

static int TestSweepKeepsResponse(const wchar_t* root)
{
    long long now = (long long)time(NULL);
    char old[1024];
    _snprintf_s(old, sizeof(old), _TRUNCATE,
        "t0,t1,kind,ver,avail0,sb0,avail1,sb1,cpu_b,cpu_a,cpu_pk,ok,mb,sec,scen,"
        "fz0,fz1,hf_b,hf_a,resp_input,resp_fg,resp_show,resp_done,resp_level,"
        "resp_probe_ms,resp_status,resp_dropped,resp_source\r\n"
        "%lld,%lld,clean,stale,1500,900,1400,800,20,15,30,-1,0,75,office,"
        "100,300,500,200,111,987654321,333,444,D2,12,incomplete,3,events.csv:12\r\n",
        now - 200, now - 100);
    CHECK(WriteT(root, L"data\\actions.csv", old));
    CHECK(ExpActSweepStale(0) == 1);

    char buf[2048] = { 0 };
    wchar_t p[MAX_PATH];
    CHECK(TestPath(root, L"data\\actions.csv", p, MAX_PATH));
    CHECK(ReadW(p, buf, sizeof(buf)));
    std::vector<std::string> lines = Lines(buf);
    CHECK(lines.size() == 2);
    std::vector<std::string> c = Split(lines[1]);
    CHECK(c.size() == 28);
    CHECK(atoi(c[11].c_str()) == 1);               // 自愈结出 ok=1
    // 响应测量值原样保留，未被自愈回填覆盖或截断。
    CHECK(c[20] == "987654321" && c[23] == "D2" && c[25] == "incomplete");
    CHECK(c[26] == "3" && c[27] == "events.csv:12");
    printf("PASS SweepStale settles legacy verdict columns without touching response tail\n");
    return 0;
}

static int TestSchemaViaExport(const wchar_t* root)
{
    // 有效 28 列动作账：导出成功。
    CHECK(ExpInit(root));
    CHECK(WriteT(root, L"data\\actions.csv",
        (std::string(kNewHeader) + "\r\n" + kFilledRow + "\r\n").c_str()));
    wchar_t outDir[520];
    CHECK(ExpExport(outDir, 520) == 1);

    // 20 列坏行：schema 错误，导出返回 -1。
    wchar_t badRoot[MAX_PATH];
    _snwprintf_s(badRoot, MAX_PATH, _TRUNCATE, L"%s\\schema_bad", root);
    CreateDirectoryW(badRoot, NULL);
    CHECK(ExpInit(badRoot));
    CHECK(WriteT(badRoot, L"data\\actions.csv",
        (std::string(kNewHeader) + "\r\n"
        "1,76,clean,bad,1500,900,1400,800,20,15,30,1,200,75,heavy,100,300,500,250,extra\r\n").c_str()));
    outDir[0] = 0;
    CHECK(ExpExport(outDir, 520) == -1);

    // 19 列老格式动作账：仍可读、导出成功（遗留格式容忍，不反推）。
    wchar_t oldRoot[MAX_PATH];
    _snwprintf_s(oldRoot, MAX_PATH, _TRUNCATE, L"%s\\schema_old", root);
    CreateDirectoryW(oldRoot, NULL);
    CHECK(ExpInit(oldRoot));
    CHECK(WriteT(oldRoot, L"data\\actions.csv",
        "t0,t1,kind,ver,avail0,sb0,avail1,sb1,cpu_b,cpu_a,cpu_pk,ok,mb,sec,scen,fz0,fz1,hf_b,hf_a\r\n"
        "1,76,clean,legacy,1500,900,1400,800,20,15,30,1,200,75,heavy,100,300,500,250\r\n"));
    outDir[0] = 0;
    CHECK(ExpExport(outDir, 520) == 1);
    printf("PASS export accepts 28-col good and 19-col legacy, rejects 20-col bad row\n");
    return 0;
}

int main()
{
    wchar_t root[MAX_PATH];
    if (!NmTestRoot(L"resp", root, MAX_PATH)) {
        puts("FAIL could not create unique system-temp root"); return 20;
    }
    CHECK(ExpInit(root));

    int rc;
    if ((rc = TestParseBack(root))) return rc;
    if ((rc = TestHeaderAndLegacyMigration(root))) return rc;
    if ((rc = TestBeginEndFinalizeChain(root))) return rc;
    if ((rc = TestAbortRemovesRow(root))) return rc;
    if ((rc = TestSweepKeepsResponse(root))) return rc;
    if ((rc = TestSchemaViaExport(root))) return rc;

    puts("PASS action-ledger response tail: header, migration, chain, abort, sweep, schema, export");
    wprintf(L"Fixture root %ls\n", root);
    return 0;
}
