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

// D3 首帧通道：可用才写 t_done/D3；不可用/未知保持未知，绝不伪造。
bool CaseD3ChannelUnknown() {
    std::printf("Case d3-channel: acquired vs unavailable/unknown\n");
    const std::string csv =
        std::string(kHeader) + "\n" +
        "8100000,mouse_down,0x800,900,0,0,1,2\n"
        "8101000,foreground,0x800,900,0,0,0,0\n"
        "8102000,object_show,0x800,900,0,0,0,0\n";
    RunMeta meta; meta.qpc_frequency = 1000000; meta.source_csv = "events.csv";
    std::vector<ObserverEvent> ev; std::string err;
    CHECK(ParseObserverCsv(csv, meta, ev, &err), err.c_str());
    MatchInputs m; m.pid_key = "900"; m.power_mode = "ac"; m.temp_band = "warm";
    m.scene = "office"; m.cpu_avg = 20;
    D3Frame unavailable;
    unavailable.detail = "no-frame-channel";
    CHECK(ResolveD3Ticks(unavailable) == -1, "unavailable D3 -> -1");
    Trial t = MakeActionTrialWithD3(meta, ev, 0, m, unavailable, "B0");
    CHECK(t.t_done == -1, "D3 unavailable: t_done stays -1");
    CHECK(t.done_level == "D2", "D3 unavailable: falls back to D2 proxy");
    CHECK(t.status == "incomplete", "D3 unavailable: incomplete");
    D3Frame bad;
    bad.state = D3Frame::State::Acquired; bad.done_ticks = -1;
    CHECK(ResolveD3Ticks(bad) == -1, "acquired with invalid ticks -> unknown");
    D3Frame ok;
    ok.state = D3Frame::State::Acquired; ok.done_ticks = 8103000;
    Trial t2 = MakeActionTrialWithD3(meta, ev, 0, m, ok, "B0");
    CHECK(t2.t_done == 8103000 && t2.done_level == "D3" && t2.status == "ok",
          "D3 acquired: ok/D3 with t_done");
    return g_failures == 0;
}

// QPC <-> Unix 桥接：只用同源锚点增量换算，缺失/倒退返回 false。
bool CaseQpcUnixBridge() {
    std::printf("Case qpc-unix-bridge: anchor-relative conversion, invalid -> unknown\n");
    QpcUnixBridge b = MakeQpcUnixBridge(1000000, 5000000, 1700000000);
    CHECK(b.valid, "valid bridge");
    std::int64_t u = -1, ns = -1;
    CHECK(QpcToUnixSeconds(b, 5000000, &u, &ns) && u == 1700000000 && ns == 0,
          "anchor maps to unix anchor");
    CHECK(QpcToUnixSeconds(b, 7500000, &u, &ns) && u == 1700000002 && ns == 500000000,
          "delta 2.5s -> unix +2 + 500ms");
    CHECK(!QpcToUnixSeconds(b, 4999999, &u, &ns), "before anchor -> false");
    std::int64_t q = -1;
    CHECK(UnixToQpcTicks(b, 1700000002, &q) && q == 7000000, "unix -> qpc anchor-relative");
    CHECK(!UnixToQpcTicks(b, 1699999999, &q), "unix before anchor -> false");
    QpcUnixBridge zero = MakeQpcUnixBridge(0, 5000000, 1700000000);
    CHECK(!zero.valid && !QpcToUnixSeconds(zero, 6000000, &u, &ns),
          "zero freq invalid");
    QpcUnixBridge none = MakeQpcUnixBridge(1000000, -1, -1);
    CHECK(!none.valid, "missing anchor invalid");
    return g_failures == 0;
}

// 自动基线窗候选：避开动作窗、非重叠、场景/负载匹配判定与原因。
bool CaseBaselineCandidates() {
    std::printf("Case baseline-candidates: non-overlap windows + match verdicts\n");
    std::vector<SampleRow> s;
    // 1000..1074 无动作 office cpu 20；1200 动作禁区 [1140,1275]；1400..1474 office cpu 60
    for (int t = 1000; t <= 1074; t += 10) {
        SampleRow r; r.t = t; r.scen = "office"; r.cpu = 20; r.avail = 1000; s.push_back(r);
    }
    for (int t = 1400; t <= 1474; t += 10) {
        SampleRow r; r.t = t; r.scen = "office"; r.cpu = 60; r.avail = 1000; s.push_back(r);
    }
    std::vector<ActionRow> acts(1);
    acts[0].t0 = 1200; acts[0].t1 = 1275; acts[0].scen = "office";
    MatchInputs m; m.pid_key = "900"; m.power_mode = "ac"; m.temp_band = "warm";
    m.scene = "office"; m.cpu_avg = 20;
    std::vector<BaselineCandidate> c = FindBaselineCandidates(s, acts, m, 75, 2);
    CHECK(c.size() == 2, "two candidate windows");
    if (c.size() == 2) {
        CHECK(c[0].t_start == 1000 && c[0].t_end == 1075 && c[0].matched,
              "first window matches action load/scene");
        CHECK(c[0].reason == "matched" && c[0].cpu_avg == 20, "matched reason + cpu");
        CHECK(c[1].t_start == 1400 && !c[1].matched, "second window load mismatch");
        CHECK(c[1].reason == "incomparable-load", "incomparable-load reason");
        CHECK(c[0].t_end <= c[1].t_start, "non-overlapping windows");
    }
    MatchInputs heavy = m; heavy.scene = "heavy";
    std::vector<BaselineCandidate> c2 = FindBaselineCandidates(s, acts, heavy, 75, 2);
    CHECK(!c2.empty() && !c2[0].matched && c2[0].reason == "incomparable-scene",
          "scene mismatch reported");
    return g_failures == 0;
}

}  // namespace

int main() {
    bool (*cases[])() = {
        CasePairedMatched,    CaseIncomparableLoad, CaseIncomparableScene,
        CaseMissingCompletion, CaseClockZeroFrequency, CaseClockRegression,
        CaseTargetLost,       CaseDroppedPassthrough, CaseProbeProxyOnly,
        CaseProductCsvReadonly, CaseD3ChannelUnknown, CaseQpcUnixBridge,
        CaseBaselineCandidates,
    };
    const char* names[] = {
        "paired-matched",   "incomparable-load", "incomparable-scene",
        "missing-completion", "clock-zero-freq", "clock-regression",
        "target-lost",      "dropped-passthrough", "probe-proxy-only",
        "product-csv-readonly", "d3-channel-unknown", "qpc-unix-bridge",
        "baseline-candidates",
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
