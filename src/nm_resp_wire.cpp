// nm_resp_wire.cpp —— 真实动作流程到响应测量层的接线适配（口径见 nm_resp_wire.h）。
// 只做锚点记录、DWM 合成帧判定与 Trial/动作账尾部/配对存证之间的映射；
// 判定留在 nm_resp_capture / nm_resp_d3c，导出闸门在 nm_exp.cpp 内，本层不放宽。
//
// 5.10.25：结算不再只有「动作结束那一瞬」一个时点。
//   RespWireSettle 时若还没有可接受的面板自绘 ack（产品内快车道/收尾跑在工作线程，
//   面板重绘通常晚于它），登记一笔待结算；随后 RespWirePaintAck（面板把结果画到
//   屏幕上的那一次 WM_PAINT）按 AckAcceptedForD3 规则接受后，当场等 DWM 首帧并回填
//   t_done。超出 kAckWindowMs 仍无可用帧则丢弃待结算，保持哨兵，不补完成时刻。

#include "nm_resp_wire.h"

#include <windows.h>

#include <cstdarg>
#include <cstdio>
#include <string>

#include "nm_exp.h"
#include "nm_resp_bridge.h"
#include "nm_resp_d3c.h"
#include "nm_resp_d3c_win.h"

namespace {

// 面板 ack 允许的最大年龄：超过说明本轮动作窗内没有有效自绘确认，保持未知。
const DWORD kPaintMaxAgeMs = 10000;
// 动作开始后等待「结果帧级」面板重绘的上限（含动作本身耗时）。
const unsigned long long kAckWindowMs = 10000;
// 在面板 WM_PAINT 返回处等 DWM 合成首帧的最长轮询（≤9 帧@60Hz）；超时记未知。
const int kComposeWaitMs = 150;

CRITICAL_SECTION g_wireCs;
bool g_wireInit = false;

bool g_hasBegin = false;
long long g_beginQpc = -1;
DWORD g_beginTick = 0;
respd3c::FrameClock g_beginClock;

long long g_paintAckQpc = -1;
respd3c::FrameClock g_paintAckClock;
DWORD g_paintAckTick = 0;

// 待结算：动作已结束，等动作开始后的第一次可接受面板 ack 来做 D3 判定。
struct PendingSettle {
    bool active = false;
    std::string ver;
    std::string scen;
    int probeMs = -1;
    long long beginQpc = -1;
    DWORD beginTick = 0;
};
PendingSettle g_pending;

void (*g_logFn)(const char*) = nullptr;

void WireLog(const char* fmt, ...)
{
    if (!g_logFn) return;
    char buf[240];
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(buf, sizeof(buf), fmt, ap);
    va_end(ap);
    buf[sizeof(buf) - 1] = 0;
    g_logFn(buf);
}

void EnsureInit(void)
{
    if (!g_wireInit)
    {
        InitializeCriticalSection(&g_wireCs);
        g_wireInit = true;
    }
}

long long QpcNow(void)
{
    LARGE_INTEGER v;
    QueryPerformanceCounter(&v);
    return static_cast<long long>(v.QuadPart);
}

long long QpcFreq(void)
{
    LARGE_INTEGER v;
    QueryPerformanceFrequency(&v);
    return static_cast<long long>(v.QuadPart);
}

// 把已解析的 D3 首帧写入动作账尾部（ExpActSetResponse）与配对存证（ExpRespRecordPair）。
// 仅 Acquired 才调用；返回是否成功挂到动作行。
bool FinalizeD3(const std::string& ver, const std::string& scen, int probeMs,
                long long beginQpc, const respd3c::ComposeResolution& res)
{
    respcap::Trial act;
    act.trial_id = std::string("act-") + std::to_string(beginQpc);
    act.arm = "action";
    act.scene = scen.empty() ? "unknown" : scen;
    act.t_input = -1;                 // 观察器事件来自独立外部会话，产品内无该来源
    act.t_fg = -1;
    act.t_show = -1;
    act.t_done = res.present_ticks;
    act.done_level = "D3";
    act.probe_ms = probeMs;
    act.status = "ok";
    act.dropped = 0;
    act.source = std::string("dwm-compose:") + res.detail;
    act.qpc_frequency = QpcFreq();
    act.anchor_t0 = beginQpc;
    act.pair_trial_id.clear();
    act.match = "n/a";
    act.cpu_win_avg = -1;

    if (respbridge::AttachTrialToLastAction(act) != 1)
    {
        WireLog("D3 resolved but attach to action row failed (t_done=%lld)",
                (long long)act.t_done);
        return false;
    }

    // 配对存证：产品内无基线测量，对侧试验留空、match=n/a，
    // 配对是否通过仍由 ExpExport 按 matched+ok+D3+对齐硬门槛判定，本层不预判。
    respcap::Trial base;
    base.trial_id.clear();
    base.arm = "baseline";
    base.scene = "unknown";
    base.t_input = -1;
    base.t_fg = -1;
    base.t_show = -1;
    base.t_done = -1;
    base.done_level = "none";
    base.probe_ms = -1;
    base.status = "incomplete";
    base.dropped = 0;
    base.source.clear();
    base.qpc_frequency = 0;
    base.anchor_t0 = -1;
    base.pair_trial_id = act.trial_id;
    base.match = "n/a";
    base.cpu_win_avg = -1;
    respbridge::RecordPair(ver.c_str(), act, base);

    WireLog("D3 t_done=%lld (level=D3 status=ok src=dwm-compose:%s)",
            (long long)act.t_done, res.detail.c_str());
    return true;
}

// 以某次面板 ack 为内容信号，等 DWM 首帧并（成功时）回填。
// 返回 true = 已回填（Acquired）；false = 这一拍未成（NoFrame/Unavailable/Invalid）。
bool TryResolveFromAck(const std::string& ver, const std::string& scen, int probeMs,
                       long long beginQpc, const respd3c::FrameClock& ackClock,
                       long long ackQpc)
{
    if (!ackClock.valid) return false;
    const respd3c::ComposeResolution res =
        respd3c::WaitComposeAfterAck(ackClock, ackQpc, kComposeWaitMs, false);
    if (res.state != respd3c::ComposeState::Acquired) return false;
    if (res.present_ticks < ackQpc) return false;
    return FinalizeD3(ver, scen, probeMs, beginQpc, res);
}

}  // namespace

void RespWireSetLog(void (*fn)(const char* line))
{
    g_logFn = fn;
}

void RespWireBegin(const char* /*ver*/, const char* /*scen*/)
{
    EnsureInit();
    respd3c::FrameClock clock;
    std::string err;
    const bool have = respd3c::ComposeClockSample(&clock, &err);

    EnterCriticalSection(&g_wireCs);
    g_hasBegin = true;
    g_beginQpc = QpcNow();
    g_beginTick = GetTickCount();
    if (g_beginTick == 0) g_beginTick = 1;
    if (have) g_beginClock = clock;
    else g_beginClock.valid = false;
    // 新动作开始：上一轮的 ack / 待结算都作废（过期结果绝不串台）。
    g_paintAckQpc = -1;
    g_paintAckClock.valid = false;
    g_paintAckTick = 0;
    g_pending.active = false;
    LeaveCriticalSection(&g_wireCs);
}

void RespWirePaintAck(void)
{
    EnsureInit();
    respd3c::FrameClock clock;
    std::string err;
    const bool have = respd3c::ComposeClockSample(&clock, &err);
    const long long qpc = QpcNow();
    const DWORD tick = GetTickCount();

    bool doResolve = false;
    std::string ver, scen;
    int probeMs = -1;
    long long beginQpc = -1;
    respd3c::FrameClock ackClock;
    long long ackQpc = -1;

    EnterCriticalSection(&g_wireCs);
    g_paintAckQpc = qpc;
    g_paintAckTick = tick ? tick : 1;
    if (have) g_paintAckClock = clock;
    else g_paintAckClock.valid = false;

    if (g_pending.active && have)
    {
        if (respwire::AckAcceptedForD3(g_pending.beginQpc, qpc, g_pending.beginTick,
                                       g_paintAckTick, kAckWindowMs))
        {
            doResolve = true;
            ver = g_pending.ver;
            scen = g_pending.scen;
            probeMs = g_pending.probeMs;
            beginQpc = g_pending.beginQpc;
            ackClock = clock;
            ackQpc = qpc;
        }
        else if (g_paintAckTick - g_pending.beginTick > kAckWindowMs)
        {
            g_pending.active = false;
            LeaveCriticalSection(&g_wireCs);
            WireLog("pending settle expired without usable paint ack (%lums)",
                    (unsigned long)kAckWindowMs);
            return;
        }
    }
    LeaveCriticalSection(&g_wireCs);

    if (doResolve)
    {
        const bool done = TryResolveFromAck(ver, scen, probeMs, beginQpc, ackClock, ackQpc);
        EnterCriticalSection(&g_wireCs);
        if (done)
            g_pending.active = false;      // 已回填，待结算到此为止
        else if (g_paintAckTick - g_pending.beginTick > kAckWindowMs)
            g_pending.active = false;      // 过了窗口仍拿不到首帧：保持未知，不补时刻
        LeaveCriticalSection(&g_wireCs);
        if (!done)
            WireLog("paint ack seen but DWM first frame unresolved; t_done stays -1");
    }
}

void RespWireSettle(const char* ver, const char* scen, int probeMs)
{
    EnsureInit();

    long long beginQpc;
    DWORD beginTick;
    long long paintAckQpc;
    respd3c::FrameClock paintAckClock;
    DWORD paintTick;
    EnterCriticalSection(&g_wireCs);
    if (!g_hasBegin) { LeaveCriticalSection(&g_wireCs); return; }
    beginQpc = g_beginQpc;
    beginTick = g_beginTick;
    paintAckQpc = g_paintAckQpc;
    paintAckClock = g_paintAckClock;
    paintTick = g_paintAckTick;
    LeaveCriticalSection(&g_wireCs);

    const std::string vs = ver ? ver : "";
    const std::string ss = scen ? scen : "";

    // 快路径：结算同点已有可接受的面板 ack（例如面板自绘先于动作结算完成）。
    if (paintAckQpc >= 0 && paintAckClock.valid && paintTick != 0 &&
        (GetTickCount() - paintTick) <= kPaintMaxAgeMs &&
        respwire::AckAcceptedForD3(beginQpc, paintAckQpc, beginTick, paintTick, kAckWindowMs))
    {
        if (TryResolveFromAck(vs, ss, probeMs, beginQpc, paintAckClock, paintAckQpc)) return;
        WireLog("settle: immediate ack unresolved; defer to next paint ack");
    }

    // 慢路径：登记待结算，等动作结束后第一次可接受的面板重绘（≤ kAckWindowMs）。
    EnterCriticalSection(&g_wireCs);
    g_pending.active = true;
    g_pending.ver = vs;
    g_pending.scen = ss;
    g_pending.probeMs = probeMs;
    g_pending.beginQpc = beginQpc;
    g_pending.beginTick = beginTick;
    LeaveCriticalSection(&g_wireCs);
    WireLog("settle pending: waiting paint ack within %lums", (unsigned long)kAckWindowMs);
}