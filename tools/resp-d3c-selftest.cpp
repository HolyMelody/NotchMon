// resp-d3c-selftest.cpp — D3 合成帧通道纯逻辑自测（不依赖 DWM、不依赖 GUI）。
// 编译：g++ -O2 -Wall -Wextra -finput-charset=UTF-8 tools/resp-d3c-selftest.cpp
//       src/nm_resp_d3c.cpp src/nm_resp_capture.cpp -o out/resp-d3c-selftest.exe
// 任一用例失败退出码非 0；逐用例打印 PASS/FAIL。
#include <cstdio>
#include <string>
#include <vector>

#include "../src/nm_resp_d3c.h"

using namespace respd3c;

namespace {

int g_failures = 0;

#define CHECK(cond, msg)                                                    \
    do {                                                                    \
        if (!(cond)) {                                                      \
            std::printf("  FAIL line %d: %s\n", __LINE__, msg);             \
            ++g_failures;                                                   \
        }                                                                   \
    } while (0)

// 60 Hz 一档：refresh = 166666 ticks @ 10 MHz QPC。
const std::int64_t kRefresh = 166666;

FrameClock BaseClock() {
    FrameClock c;
    c.c_frame = 1000;
    c.qpc_compose = 1000000000;
    c.qpc_vblank = 1000100000;
    c.refresh_ticks = kRefresh;
    c.valid = true;
    return c;
}

FrameClock WithFrame(std::int64_t c_frame) {
    FrameClock c = BaseClock();
    c.c_frame = c_frame;
    c.qpc_compose = 1000000000 + (c_frame - 1000) * kRefresh;
    return c;
}

std::vector<respcap::ObserverEvent> DownEvents(std::int64_t t_input) {
    respcap::ObserverEvent e;
    e.ticks = t_input;
    e.kind = respcap::EventKind::MouseDown;
    e.hwnd = 0x100;
    e.pid = 8192;
    e.line = 2;
    return std::vector<respcap::ObserverEvent>(1, e);
}

respcap::RunMeta Meta() {
    respcap::RunMeta m;
    m.qpc_frequency = 10000000;
    m.source_csv = "events.csv";
    return m;
}

respcap::MatchInputs Inputs() {
    respcap::MatchInputs m;
    m.pid_key = "8192";
    m.power_mode = "ac";
    m.temp_band = "warm";
    m.scene = "office";
    m.cpu_avg = 20;
    return m;
}

// 1. 通道不可用：字段缺失 -> Unavailable，绝不给时刻。
bool CaseUnavailable() {
    std::printf("Case clock-invalid: missing channel stays unknown\n");
    FrameClock bad;
    const ComposeResolution r = ResolveComposeFrame(bad, BaseClock(), 1000050000);
    CHECK(r.state == ComposeState::Unavailable, "state unavailable");
    CHECK(r.present_ticks == -1, "no present ticks");
    CHECK(r.detail == "clock-invalid", "detail clock-invalid");
    const respcap::D3Frame f = MakeD3Frame(r);
    CHECK(f.state == respcap::D3Frame::State::Unavailable, "d3 frame unavailable");
    CHECK(respcap::ResolveD3Ticks(f) == -1, "no D3 ticks");
    return true;
}

// 2. ack 早于最近一次合成：在途的这一帧还赶得上（k=0）。
bool CaseNextVblank() {
    std::printf("Case ack-before-compose: in-flight frame still catches paint (k=0)\n");
    const std::int64_t ack = 999950000;  // 早于 qpcCompose=1000000000
    const ComposeResolution r = ResolveComposeFrame(BaseClock(), WithFrame(1000), ack);
    CHECK(r.state == ComposeState::Acquired, "acquired");
    CHECK(r.frames_after == 0, "k=0");
    CHECK(r.frame_index == 1000, "frame index 1000");
    CHECK(r.present_ticks == 1000100000, "present = qpcVBlank");
    CHECK(r.present_ticks >= ack, "present not earlier than ack");
    return true;
}

// 3. ack 晚于最近一次合成：合成早于 ack 的帧不含这次自绘，要等 ceil() 帧。
bool CaseWaitFrames() {
    std::printf("Case wait-k-frames: ack past compose -> ceil() frames\n");
    const std::int64_t ack = 1000000001;  // 比 qpcCompose 晚 1 tick
    const ComposeResolution r1 = ResolveComposeFrame(BaseClock(), WithFrame(1001), ack);
    CHECK(r1.state == ComposeState::Acquired, "acquired k=1");
    CHECK(r1.frames_after == 1, "k=1");
    CHECK(r1.frame_index == 1001, "frame index 1001");
    CHECK(r1.present_ticks == 1000100000 + kRefresh, "present = vblank + refresh");
    CHECK(r1.present_ticks >= ack, "present not earlier than ack");

    const std::int64_t ack3 = 1000000000 + 2 * kRefresh + 1;  // 刚过第 2 帧的合成点
    const ComposeResolution r3 = ResolveComposeFrame(BaseClock(), WithFrame(1003), ack3);
    CHECK(r3.state == ComposeState::Acquired, "acquired k=3");
    CHECK(r3.frames_after == 3, "k=3");
    CHECK(r3.frame_index == 1003, "frame index 1003");
    CHECK(r3.present_ticks == 1000100000 + 3 * kRefresh, "present = vblank + 3*refresh");
    CHECK(r3.present_ticks >= ack3, "present not earlier than ack");
    return true;
}

// 4. 帧还没合成出来：不判完成、不给时刻。
bool CaseNotComposed() {
    std::printf("Case not-composed: frame not yet composed -> unknown\n");
    const std::int64_t ack = 1000000000 + 2 * kRefresh + 1;  // k=3，认定 1003
    const ComposeResolution r = ResolveComposeFrame(BaseClock(), WithFrame(1002), ack);
    CHECK(r.state == ComposeState::NoFrame, "state no-frame");
    CHECK(r.present_ticks == -1, "no present ticks before composition");
    CHECK(r.frame_index == 1003, "need frame index still reported");
    const respcap::D3Frame f = MakeD3Frame(r);
    CHECK(f.state == respcap::D3Frame::State::Unavailable, "no D3 before frame exists");
    return true;
}

// 5. 计数回退：DWM 重启/换模式，不做插值。
bool CaseCounterReset() {
    std::printf("Case counter-reset: cFrame rolls back -> invalid\n");
    const ComposeResolution r = ResolveComposeFrame(BaseClock(), WithFrame(900), 1000050000);
    CHECK(r.state == ComposeState::Invalid, "state invalid");
    CHECK(r.detail.find("counter-reset") == 0, "detail counter-reset");
    CHECK(MakeD3Frame(r).state == respcap::D3Frame::State::Unavailable, "no D3");
    return true;
}

// 6. ack 过期：远超等待窗口判 Invalid，不追帧。
bool CaseAckTooOld() {
    std::printf("Case ack-too-old: ack far behind snapshot -> invalid\n");
    const std::int64_t ack = 1000100000 + 1001 * kRefresh;
    const ComposeResolution r = ResolveComposeFrame(BaseClock(), WithFrame(1000), ack);
    CHECK(r.state == ComposeState::Invalid, "state invalid");
    CHECK(r.detail.find("ack-too-old") == 0, "detail ack-too-old");
    CHECK(r.present_ticks == -1, "no present ticks");
    return true;
}

// 7. 时钟次序错乱：合成晚于呈现 -> Invalid。
bool CaseClockOrder() {
    std::printf("Case clock-order: compose after vblank -> invalid\n");
    FrameClock c = BaseClock();
    c.qpc_compose = c.qpc_vblank + 1;
    const ComposeResolution r = ResolveComposeFrame(c, WithFrame(1001), 1000050000);
    CHECK(r.state == ComposeState::Invalid, "state invalid");
    CHECK(r.detail == "clock-order", "detail clock-order");
    return true;
}

// 8. refresh 缺失：无法外推，判不可用。
bool CaseZeroRefresh() {
    std::printf("Case zero-refresh: refresh=0 -> unavailable\n");
    FrameClock c = BaseClock();
    c.refresh_ticks = 0;
    const ComposeResolution r = ResolveComposeFrame(c, WithFrame(1001), 1000050000);
    CHECK(r.state == ComposeState::Unavailable, "state unavailable");
    CHECK(r.detail == "refresh-nonpositive", "detail refresh-nonpositive");
    return true;
}

// 9. 桥接：Acquired 才升 D3；NoFrame/Unavailable 保持 incomplete。
bool CaseBridgeToTrial() {
    std::printf("Case bridge: acquired -> D3 ok, unknown -> incomplete\n");
    const std::int64_t ack = 999950000;  // 早于合成点：k=0，present=qpcVBlank
    const ComposeResolution ok = ResolveComposeFrame(BaseClock(), WithFrame(1000), ack);
    const respcap::D3Frame f = MakeD3Frame(ok);
    CHECK(f.state == respcap::D3Frame::State::Acquired, "d3 acquired");
    CHECK(f.done_ticks == 1000100000, "done ticks = present");
    CHECK(respcap::ResolveD3Ticks(f) == 1000100000, "resolved d3 ticks");

    const respcap::Trial t = MakeActionTrialWithCompose(Meta(), DownEvents(1000000000), 0, Inputs(),
                                                        ok, "B0");
    CHECK(t.done_level == "D3", "done level D3");
    CHECK(t.status == "ok", "status ok");
    CHECK(t.t_done == 1000100000, "t_done = present ticks");
    CHECK(t.t_input == 1000000000, "t_input kept");

    // 认定帧 1001 还没合成出来（观察只到 1000）-> NoFrame -> 不升 D3。
    const ComposeResolution unknown =
        ResolveComposeFrame(BaseClock(), WithFrame(1000), 1000000001);
    const respcap::Trial u = MakeActionTrialWithCompose(Meta(), DownEvents(1000000000), 0, Inputs(),
                                                        unknown, "B0");
    CHECK(u.done_level != "D3", "unknown never D3");
    CHECK(u.status == "incomplete", "unknown incomplete");
    CHECK(u.t_done == -1, "no t_done fabricated");
    return true;
}

// 10. 呈现早于输入：窗口错位，降级为未知。
bool CasePresentBeforeInput() {
    std::printf("Case present-before-input: demote to unknown\n");
    const ComposeResolution r = ResolveComposeFrame(BaseClock(), WithFrame(1001), 1000050000);
    CHECK(r.state == ComposeState::Acquired, "precondition acquired");
    // present = qpcVBlank + refresh = 1000266666；把输入放到它之后，构成窗口错位。
    const respcap::Trial t = MakeActionTrialWithCompose(Meta(), DownEvents(1000300000), 0, Inputs(),
                                                        r, "B0");
    CHECK(t.done_level != "D3", "demoted from D3");
    CHECK(t.t_done == -1, "no t_done");
    CHECK(t.status == "incomplete", "incomplete");
    return true;
}

// 11. 合成帧率：证明通道在动；退化输入返回 0。
bool CaseFrameRate() {
    std::printf("Case frame-rate: composed fps from two snapshots\n");
    FrameClock a;
    a.c_frame = 100;
    a.qpc_compose = 1000000000;
    a.valid = true;
    FrameClock b;
    b.c_frame = 160;
    b.qpc_compose = 2000000000;
    b.valid = true;
    const double hz = ComposeFrameRate(a, b, 1000000000);
    CHECK(hz > 59.9 && hz < 60.1, "60 frames in 1 s = 60 Hz");
    CHECK(ComposeFrameRate(a, a, 1000000000) == 0.0, "zero interval -> 0");
    CHECK(ComposeFrameRate(a, b, 0) == 0.0, "zero freq -> 0");
    return true;
}

// 12. observed 快照本身无效：不拿旧快照凑结论。
bool CaseObservedInvalid() {
    std::printf("Case observed-invalid: second snapshot bad -> unknown\n");
    FrameClock bad;
    const ComposeResolution r = ResolveComposeFrame(BaseClock(), bad, 1000050000);
    CHECK(r.state == ComposeState::Unavailable, "state unavailable");
    CHECK(r.detail == "clock-invalid", "detail clock-invalid");
    return true;
}

}  // namespace

int main() {
    bool (*cases[])() = {
        CaseUnavailable,  CaseNextVblank,     CaseWaitFrames,     CaseNotComposed,
        CaseCounterReset, CaseAckTooOld,      CaseClockOrder,     CaseZeroRefresh,
        CaseBridgeToTrial, CasePresentBeforeInput, CaseFrameRate, CaseObservedInvalid,
    };
    const char* names[] = {
        "clock-invalid",     "ack-before-compose",  "wait-k-frames",   "not-composed",
        "counter-reset",     "ack-too-old",        "clock-order",     "zero-refresh",
        "bridge-to-trial",   "present-before-input", "frame-rate",    "observed-invalid",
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
