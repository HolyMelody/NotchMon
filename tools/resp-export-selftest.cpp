// resp-export-selftest.cpp — 步骤 5 响应接线与导出对接自测（隔离临时根）。
// 覆盖：Trial <-> 28 列 resp_* 双向映射、ExpActSetResponse 接线、ExpRespRecordPair 存证、
// ExpExport 仅配对通过填 response_benefit（否则 null）、recommended=false、report.md 口径段。
#include <windows.h>
#include <stdio.h>
#include <string.h>
#include <string>
#include <vector>
#include "../src/nm_exp.h"
#include "../src/nm_resp_capture.h"
#include "../src/nm_resp_bridge.h"
#include "test-root.h"

#define CHECK(x) do { if (!(x)) { printf("FAIL line %d: %s\n", __LINE__, #x); return 1; } } while (0)

static bool WriteT(const wchar_t* root, const wchar_t* rel, const std::string& s)
{
    wchar_t path[MAX_PATH];
    if (_snwprintf_s(path, MAX_PATH, _TRUNCATE, L"%s\\%s", root, rel) <= 0) return false;
    FILE* f = _wfopen(path, L"wb");
    if (!f) return false;
    size_t n = fwrite(s.data(), 1, s.size(), f);
    bool ok = n == s.size() && !ferror(f);
    fclose(f);
    return ok;
}

static std::string ReadT(const wchar_t* path)
{
    std::string s;
    FILE* f = _wfopen(path, L"rb");
    if (!f) return s;
    char buf[4096];
    size_t n;
    while ((n = fread(buf, 1, sizeof(buf), f)) > 0) s.append(buf, n);
    fclose(f);
    return s;
}

static respcap::Trial MakeAction()
{
    respcap::Trial t;
    t.trial_id = "A0"; t.arm = "action"; t.scene = "office";
    t.t_input = 1000000; t.t_fg = 1001000; t.t_show = 1002000;
    t.t_done = 1004000; t.done_level = "D3";
    t.probe_ms = 5; t.status = "ok"; t.dropped = 0;
    t.source = "events.csv:2"; t.qpc_frequency = 1000000;
    t.anchor_t0 = 1000000; t.pair_trial_id = "B0"; t.match = "n/a";
    t.cpu_win_avg = 20;
    return t;
}

static respcap::Trial MakeBase(const char* match)
{
    respcap::Trial b;
    b.trial_id = "B0"; b.arm = "baseline"; b.scene = "office";
    b.match = match; b.pair_trial_id = "A0"; b.status = "incomplete";
    b.cpu_win_avg = 21;
    return b;
}

int main()
{
    wchar_t root[MAX_PATH];
    if (!NmTestRoot(L"respexport", root, MAX_PATH)) { puts("FAIL temp root"); return 20; }
    CHECK(ExpInit(root));

    // 造一份策略 p1 供 profiles 导出。
    const char* params =
        "{\"param_version\":\"p1\",\"avail_low_mb\":1000,\"standby_purge_mb\":500,"
        "\"cooldown_normal_s\":600,\"hardfault_high_s\":4000,\"free_low_pct\":5}";
    CHECK(WriteT(root, L"data\\params.json", params));
    CHECK(WriteT(root, L"data\\params_p1.json", params));
    CHECK(WriteT(root, L"data\\profiles.csv",
        "ver,src,when,pinned,note\r\np1,manual,2026-12-16 20:00,0,resp test\r\n"));

    // 动作账一行（ver=p1），接线 action Trial 到 28 列尾部。
    CHECK(ExpActBegin("clean", "p1", 1000, 800, 50, "office") == 1);
    const respcap::Trial act = MakeAction();
    const respcap::Trial base = MakeBase("matched");
    CHECK(respbridge::AttachTrialToLastAction(act) == 1);

    NmActionRow row;
    CHECK(ExpRecentActions(&row, 1) == 1);
    CHECK(row.respInput == 1000000 && row.respFg == 1001000 &&
          row.respShow == 1002000 && row.respDone == 1004000);
    CHECK(strcmp(row.respLevel, "D3") == 0 && row.respProbeMs == 5);
    CHECK(strcmp(row.respStatus, "ok") == 0 && row.respDropped == 0);
    CHECK(strcmp(row.respSource, "events.csv:2") == 0);
    respcap::Trial back;
    respbridge::ActionTailToTrial(row, &back);
    CHECK(back.t_input == act.t_input && back.t_done == act.t_done &&
          back.done_level == "D3" && back.status == "ok" &&
          back.source == act.source && back.probe_ms == 5);
    CHECK(respbridge::RecordPair("p1", act, base) == 1);
    printf("PASS Trial <-> 28-col resp_* bridge and pair record\n");

    // 第二份策略 p2：未测量（空尾部）+ 配对 unmatched → 必须保持 null。
    CHECK(ExpActBegin("clean", "p2", 1000, 800, 50, "office") == 1);
    respcap::Trial act2 = act;
    act2.trial_id = "A1"; act2.status = "incomplete"; act2.done_level = "D2";
    act2.t_done = -1; act2.source = "events.csv:9";
    respcap::Trial base2 = base;
    base2.trial_id = "B1"; base2.match = "unmatched"; base2.pair_trial_id = "A1";
    act2.pair_trial_id = "B1";
    CHECK(respbridge::AttachTrialToLastAction(act2) == 1);
    CHECK(respbridge::RecordPair("p2", act2, base2) == 1);
    CHECK(WriteT(root, L"data\\profiles.csv",
        "ver,src,when,pinned,note\r\np1,manual,2026-12-16 20:00,0,resp test\r\n"
        "p2,manual,2026-12-16 20:05,0,unpaired\r\n"));
    CHECK(WriteT(root, L"data\\params_p2.json", params));

    wchar_t outDir[520];
    CHECK(ExpExport(outDir, 520) == 1);
    const std::string bundle = ReadT((std::wstring(outDir) + L"\\bundle.json").c_str());
    const std::string report = ReadT((std::wstring(outDir) + L"\\report.md").c_str());
    CHECK(!bundle.empty() && !report.empty());
    const size_t p1 = bundle.find("\"ver\":\"p1\"");
    const size_t p2 = bundle.find("\"ver\":\"p2\"");
    CHECK(p1 != std::string::npos && p2 != std::string::npos);
    const std::string item1 = bundle.substr(p1, p2 - p1);
    const std::string item2 = bundle.substr(p2, 1200);
    CHECK(item1.find("\"response_benefit\":{\"verdict\":\"paired_ok\"") != std::string::npos);
    CHECK(item1.find("\"action_response_ms\":4.000") != std::string::npos);
    CHECK(item1.find("\"recommended\":false") != std::string::npos);
    CHECK(item2.find("\"response_benefit\":null") != std::string::npos);
    CHECK(item2.find("\"recommended\":false") != std::string::npos);
    CHECK(report.find("配对通过") != std::string::npos);
    CHECK(report.find("D3 首帧") != std::string::npos);
    CHECK(report.find("资源读数差不等于前台响应收益") != std::string::npos);
    printf("PASS ExpExport fills response_benefit only when paired pass; recommended=false\n");
    printf("PASS report.md response-measurement scope text\n");

    // 配对文件不存在时导出仍成功且全部 null（未测量不伪造）。
    wchar_t root2[MAX_PATH];
    _snwprintf_s(root2, MAX_PATH, _TRUNCATE, L"%s\\nomatch", root);
    CreateDirectoryW(root2, NULL);
    CHECK(ExpInit(root2));
    CHECK(WriteT(root2, L"data\\params.json", params));
    CHECK(WriteT(root2, L"data\\params_p1.json", params));
    CHECK(WriteT(root2, L"data\\profiles.csv",
        "ver,src,when,pinned,note\r\np1,manual,2026-12-16 20:00,0,resp test\r\n"));
    CHECK(ExpActBegin("clean", "p1", 1000, 800, 50, "office") == 1);
    CHECK(respbridge::AttachTrialToLastAction(act) == 1);
    wchar_t out2[520];
    CHECK(ExpExport(out2, 520) == 1);
    const std::string b2 = ReadT((std::wstring(out2) + L"\\bundle.json").c_str());
    CHECK(b2.find("\"response_benefit\":null") != std::string::npos);
    printf("PASS missing pair ledger stays null (unmeasured)\n");

    printf("PASS resp-export-selftest all\n");
    return 0;
}