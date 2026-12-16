// resp-capture-selftest.cpp — 配对/采集层独立自测（纯标准库，不依赖 Win32 GUI）。
// 编译：g++ -O2 -Wall -Wextra -finput-charset=UTF-8
//   tools/resp-capture-selftest.cpp src/nm_resp_capture.cpp -o out/resp-capture-selftest.exe
// 任一用例失败退出码非 0；逐用例打印 PASS/FAIL。
#include <cstdio>
#include <cstdlib>
#include <string>
#include "../src/nm_resp_capture.h"

using namespace respcap;

namespace {

int g_failures = 0;

#define CHECK(cond, msg)                                                    \
    do {                                                                    \
        if (!(cond)) {                                                      \
            std::printf("  FAIL line %d: %s\n", __LINE__, msg);             \
            ++g_failures;                                                   \
        }                                                                   \
    } while (0)

const char* kHeader =
    "qpc_callback_delivery_ticks,event,hwnd,pid,object_id,child_id,x,y";

// 可配：动作 + 基线成对，匹配通过；动作带独立完成信号 → ok/D3。
bool CasePairedMatched() {
    std::printf("Case paired-matched: action+baseline pair, decidable result\n");
    const std::string csv =
        std::string(kHeader) + "\n" +
        "1000000,mouse_down,0x100,8192,0,0,1920,540\n"
        "1001000,foreground,0x100,8192,2147483648,0,0,0\n"
        "1002000,object_show,0x100,8192,32768,0,0,0\n"
        "1003000,wm_null_ok,0x100,8192,5000,0,0,0\n"
        "1004000,queue_overflow,0x0,0,0,0,0,0\n";
    RunMeta meta;
    meta.qpc_frequency = 1000000;
    meta.source_csv = "events.csv";
    std::vector<ObserverEvent> ev;
    std::string err;
    CHECK(ParseObserverCsv(csv, meta, ev, &err), err.c_str());
    CHECK(ev.size() == 5, "event count");
    CHECK(meta.dropped == 0, "dropped passthrough zero");
    CHECK(!meta.clock_regressed, "no regression");

    MatchInputs a;
    a.pid_key = "8192"; a.power_mode = "ac"; a.temp_band = "warm";
    a.scene = "office"; a.cpu_avg = 20;
    MatchInputs b = a; b.cpu_avg = 22;

    CHECK(CompareMatched(a, b), "baseline load within 25% band");
    Trial act = MakeActionTrial(meta, ev, 0, a, 1004000, "B0");
    Trial base = MakeBaselineTrial(meta, b, true, 22, "A0");

    CHECK(act.status == "ok", "action ok with independent completion signal");
    CHECK(act.done_level == "D3", "D3 only from independent frame channel");
    CHECK(act.t_done == 1004000, "t_done kept from independent signal");
    CHECK(act.t_input == 1000000 && act.t_fg == 1001000 && act.t_show == 1002000,
          "proxy timestamps paired");
    CHECK(act.probe_ms == 5, "probe proxy converted to ms, kept separate");
    CHECK(act.dropped == 0, "action dropped passthrough");
    CHECK(act.arm == "action", "arm action");
    CHECK(base.arm == "baseline", "arm baseline");
    CHECK(base.match == "matched", "baseline matched");
    CHECK(base.status == "incomplete", "baseline carries no completion event");
    CHECK(base.t_done == -1 && base.t_fg == -1 && base.t_show == -1,
          "baseline timestamps not backfilled");
    CHECK(base.probe_ms == -1, "baseline probe off");
    CHECK(base.cpu_win_avg == 22, "baseline window cpu recorded");
    // 记录结构不提供 benefit / 差值字段：编译期事实，运行期仅核对状态不为伪造收益。
    CHECK(act.pair_trial_id == "B0" && base.pair_trial_id == "A0", "pair anchors");
    return g_failures == 0;
}

// 不可配：负载超出 25% 带宽 → incomparable，不出差值。
bool CaseIncomparableLoad() {
    std::printf("Case incomparable: load gap >25%% -> incomparable, no diff\n");
    MatchInputs a;
    a.pid_key = "8192"; a.power_mode = "ac"; a.temp_band = "warm";
    a.scene = "office"; a.cpu_avg = 20;
    MatchInputs b = a; b.cpu_avg = 60;
    CHECK(!CompareMatched(a, b), "cpu 60 outside [15,25] band");
    RunMeta meta; meta.qpc_frequency = 1000000; meta.source_csv = "events.csv";
    Trial base = MakeBaselineTrial(meta, b, false, 60, "A0");
    CHECK(base.status == "incomparable", "baseline incomparable");
    CHECK(base.match == "unmatched", "match unmatched");
    CHECK(base.t_done == -1, "no backfilled completion");
    return g_failures == 0;
}

// 不可配：场景不匹配 → incomparable。
bool CaseIncomparableScene() {
    std::printf("Case incomparable: scene mismatch -> incomparable\n");
    MatchInputs a;
    a.pid_key = "8192"; a.power_mode = "ac"; a.temp_band = "warm";
    a.scene = "office"; a.cpu_avg = 20;
    MatchInputs b = a; b.scene = "heavy";
    CHECK(!CompareMatched(a, b), "scene office != heavy");
    RunMeta meta; meta.qpc_frequency = 1000000;
    Trial base = MakeBaselineTrial(meta, b, false, 21, "A0");
    CHECK(base.status == "incomparable", "scene mismatch incomparable");
    return g_failures == 0;
}

// 缺失：窗内无完成事件 → t_done=-1、incomplete、不回填、无收益。
bool CaseMissingCompletion() {
    std::printf("Case missing: no completion event -> t_done=-1, incomplete\n");
    const std::string csv =
        std::string(kHeader) + "\n" +
        "2000000,mouse_down,0x200,4096,0,0,100,200\n"
        "2001000,queue_overflow,0x0,0,0,0,0,0\n";
    RunMeta meta; meta.qpc_frequency = 1000000; meta.source_csv = "events.csv";
    std::vector<ObserverEvent> ev; std::string err;
    CHECK(ParseObserverCsv(csv, meta, ev, &err), err.c_str());
    MatchInputs m; m.pid_key = "4096"; m.scene = "other"; m.cpu_avg = 12;
    Trial t = MakeActionTrial(meta, ev, 0, m, -1, "");
    CHECK(t.status == "incomplete", "incomplete without completion signal");
    CHECK(t.t_done == -1, "t_done not backfilled");
    CHECK(t.t_fg == -1 && t.t_show == -1, "proxy events absent stay -1");
    CHECK(t.done_level == "none", "done_level none");
    CHECK(t.probe_ms == -1, "probe off -> -1");
    return g_failures == 0;
}

// 时钟异常：频率为 0。
bool CaseClockZeroFrequency() {
    std::printf("Case clock-error: frequency 0 -> clock_error, raw ticks kept\n");
    const std::string csv =
        std::string(kHeader) + "\n" +
        "3000000,mouse_down,0x300,512,0,0,1,2\n";
    RunMeta meta; meta.qpc_frequency = 0; meta.source_csv = "events.csv";
    std::vector<ObserverEvent> ev; std::string err;
    CHECK(ParseObserverCsv(csv, meta, ev, &err), err.c_str());
    MatchInputs m; m.pid_key = "512"; m.scene = "other";
    Trial t = MakeActionTrial(meta, ev, 0, m, -1, "");
    CHECK(t.status == "clock_error", "zero frequency clock_error");
    CHECK(t.t_input == 3000000, "raw ticks retained");
    CHECK(t.probe_ms == -1, "no conversion on clock error");
    CHECK(t.t_done == -1, "no completion on clock error");
    return g_failures == 0;
}

// 时钟异常：tick 回退。
bool CaseClockRegression() {
    std::printf("Case clock-error: tick regression -> clock_error\n");
    const std::string csv =
        std::string(kHeader) + "\n" +
        "4000000,mouse_down,0x400,512,0,0,1,2\n"
        "3000000,foreground,0x400,512,0,0,0,0\n";
    RunMeta meta; meta.qpc_frequency = 1000000; meta.source_csv = "events.csv";
    std::vector<ObserverEvent> ev; std::string err;
    CHECK(ParseObserverCsv(csv, meta, ev, &err), err.c_str());
    CHECK(meta.clock_regressed, "regression flagged at parse");
    MatchInputs m; m.pid_key = "512"; m.scene = "other";
    Trial t = MakeActionTrial(meta, ev, 0, m, -1, "");
    CHECK(t.status == "clock_error", "regression clock_error");
    return g_failures == 0;
}

// 目标丢失：hwnd 0 / pid 0。
bool CaseTargetLost() {
    std::printf("Case target-lost: hwnd 0 and pid 0 -> target_lost\n");
    RunMeta meta; meta.qpc_frequency = 1000000; meta.source_csv = "events.csv";
    MatchInputs m; m.scene = "other";
    {
        const std::string csv =
            std::string(kHeader) + "\n" +
            "5000000,mouse_down,0x0,512,0,0,1,2\n";
        std::vector<ObserverEvent> ev; std::string err;
        CHECK(ParseObserverCsv(csv, meta, ev, &err), err.c_str());
        Trial t = MakeActionTrial(meta, ev, 0, m, -1, "");
        CHECK(t.status == "target_lost", "hwnd 0 target_lost");
    }
    {
        const std::string csv =
            std::string(kHeader) + "\n" +
            "5100000,mouse_down,0x500,0,0,0,1,2\n";
        std::vector<ObserverEvent> ev; std::string err;
        CHECK(ParseObserverCsv(csv, meta, ev, &err), err.c_str());
        Trial t = MakeActionTrial(meta, ev, 0, m, -1, "");
        CHECK(t.status == "target_lost", "pid 0 target_lost");
    }
    return g_failures == 0;
}

// dropped 透传：汇总行 object_id = 丢弃条数。
bool CaseDroppedPassthrough() {
    std::printf("Case dropped: summary row object_id -> dropped\n");
    const std::string csv =
        std::string(kHeader) + "\n" +
        "6000000,mouse_down,0x600,777,0,0,1,2\n"
        "6001000,queue_overflow,0x0,0,7,0,0,0\n";
    RunMeta meta; meta.qpc_frequency = 1000000; meta.source_csv = "events.csv";
    std::vector<ObserverEvent> ev; std::string err;
    CHECK(ParseObserverCsv(csv, meta, ev, &err), err.c_str());
    CHECK(meta.dropped == 7, "dropped = 7 from summary row");
    MatchInputs m; m.pid_key = "777"; m.scene = "other";
    Trial t = MakeActionTrial(meta, ev, 0, m, -1, "");
    CHECK(t.dropped == 7, "record dropped passthrough");
    return g_failures == 0;
}

// 探针代理量：probe_ms 单列，不与延迟混算；无完成信号时不得记 D3。
bool CaseProbeProxyOnly() {
    std::printf("Case probe: probe_ms separate, never mixed into completion\n");
    const std::string csv =
        std::string(kHeader) + "\n" +
        "7000000,mouse_down,0x700,888,0,0,1,2\n"
        "7001000,wm_null_ok,0x700,888,2500,0,0,0\n"
        "7002000,wm_null_timeout,0x700,888,7500,0,0,0\n"
        "7003000,queue_overflow,0x0,0,0,0,0,0\n";
    RunMeta meta; meta.qpc_frequency = 1000000; meta.source_csv = "events.csv";
    std::vector<ObserverEvent> ev; std::string err;
    CHECK(ParseObserverCsv(csv, meta, ev, &err), err.c_str());
    MatchInputs m; m.pid_key = "888"; m.scene = "other";
    Trial t = MakeActionTrial(meta, ev, 0, m, -1, "");
    // 平均往返 ticks = (2500+7500)/2 = 5000 → 5 ms。
    CHECK(t.probe_ms == 5, "probe avg ms proxy only");
    CHECK(t.t_done == -1, "probe row never becomes completion");
    CHECK(t.done_level != "D3", "probe cannot raise D3");
    CHECK(t.status == "incomplete", "probe-only run incomplete");
    return g_failures == 0;
}

// 产品 samples.csv / actions.csv 只读解析与窗口 CPU 均值。
bool CaseProductCsvReadonly() {
    std::printf("Case product csv: samples/actions parsed read-only, window avg\n");
    const std::string samples =
        "t,avail,standby,free,hardfault,commit,cpu,queue,scen\n"
        "1000,1000,500,400,0,3000,20,1,office\n"
        "1010,1000,500,400,0,3000,22,1,office\n"
        "1020,1000,500,400,0,3000,-1,1,office\n";
    std::vector<SampleRow> sr; std::string err;
    CHECK(ParseSamplesCsv(samples, sr, &err), err.c_str());
    CHECK(sr.size() == 3, "sample rows");
    int used = 0;
    const int avg = AvgCpu(sr, 1000, 1010, &used);
    CHECK(avg == 21 && used == 2, "cpu avg over segment, missing cpu skipped");
    CHECK(AvgCpu(sr, 2000, 2010, &used) == -1 && used == 0, "empty segment -1");

    const std::string actions =
        "t0,t1,kind,ver,avail0,sb0,avail1,sb1,cpu_b,cpu_a,cpu_pk,ok,mb,sec,scen,"
        "fz0,fz1,hf_b,hf_a\n"
        "1000,1075,clean,p1,1000,500,1100,400,20,18,30,1,100,75,office,200,-1,90,-1\n";
    std::vector<ActionRow> ar;
    CHECK(ParseActionsCsv(actions, ar, &err), err.c_str());
    CHECK(ar.size() == 1, "action row");
    CHECK(ar[0].t0 == 1000 && ar[0].cpuB == 20 && ar[0].cpuA == 18, "action fields");
    CHECK(ar[0].scen == "office", "action scen");
    return g_failures == 0;
}

}  // namespace

int main() {
    bool (*cases[])() = {
        CasePairedMatched,    CaseIncomparableLoad, CaseIncomparableScene,
        CaseMissingCompletion, CaseClockZeroFrequency, CaseClockRegression,
        CaseTargetLost,       CaseDroppedPassthrough, CaseProbeProxyOnly,
        CaseProductCsvReadonly,
    };
    const char* names[] = {
        "paired-matched",   "incomparable-load", "incomparable-scene",
        "missing-completion", "clock-zero-freq", "clock-regression",
        "target-lost",      "dropped-passthrough", "probe-proxy-only",
        "product-csv-readonly",
    };
    const int n = static_cast<int>(sizeof(cases) / sizeof(cases[0]));
    int passed = 0;
    for (int i = 0; i < n; ++i) {
        const int before = g_failures;
        const bool ok = cases[i]();
        if (ok && g_failures == before) {
            std::printf("PASS %s\n", names[i]);
            ++passed;
        } else {
            std::printf("FAIL %s\n", names[i]);
        }
    }
    std::printf("---- summary: %d/%d passed, %d failures ----\n", passed, n, g_failures);
    return g_failures == 0 ? 0 : 1;
}
