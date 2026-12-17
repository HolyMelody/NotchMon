// nm_resp_wire.cpp —— 真实动作流程到响应测量层的接线适配（口径见 nm_resp_wire.h）。
// 只做锚点记录、DWM 合成帧判定与 Trial/动作账尾部/配对存证之间的映射；
// 判定留在 nm_resp_capture / nm_resp_d3c，导出闸门在 nm_exp.cpp 内，本层不放宽。

#include "nm_resp_wire.h"

#include <windows.h>

#include <string>

#include "nm_exp.h"
#include "nm_resp_bridge.h"
#include "nm_resp_d3c.h"
#include "nm_resp_d3c_win.h"

namespace {

// 面板 ack 允许的最大年龄：超过说明本轮动作窗内没有有效自绘确认，保持未知。
const DWORD kPaintMaxAgeMs = 10000;

CRITICAL_SECTION g_wireCs;
bool g_wireInit = false;

bool g_hasBegin = false;
long long g_beginQpc = -1;
respd3c::FrameClock g_beginClock;

long long g_paintAckQpc = -1;
respd3c::FrameClock g_paintAckClock;
DWORD g_paintTick = 0;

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

}  // namespace

void RespWireBegin(const char* /*ver*/, const char* /*scen*/)
{
    EnsureInit();
    respd3c::FrameClock clock;
    std::string err;
    const bool have = respd3c::ComposeClockSample(&clock, &err);

    EnterCriticalSection(&g_wireCs);
    g_hasBegin = true;
    g_beginQpc = QpcNow();
    if (have) g_beginClock = clock;
    else g_beginClock.valid = false;
    LeaveCriticalSection(&g_wireCs);
}

void RespWirePaintAck(void)
{
    EnsureInit();
    respd3c::FrameClock clock;
    std::string err;
    const bool have = respd3c::ComposeClockSample(&clock, &err);

    EnterCriticalSection(&g_wireCs);
    g_paintAckQpc = QpcNow();
    if (have) g_paintAckClock = clock;
    else g_paintAckClock.valid = false;
    g_paintTick = GetTickCount();
    LeaveCriticalSection(&g_wireCs);
}

void RespWireSettle(const char* ver, const char* scen, int probeMs)
{
    EnsureInit();

    long long beginQpc;
    long long paintAckQpc;
    respd3c::FrameClock paintAckClock;
    DWORD paintTick;
    EnterCriticalSection(&g_wireCs);
    if (!g_hasBegin) { LeaveCriticalSection(&g_wireCs); return; }
    beginQpc = g_beginQpc;
    paintAckQpc = g_paintAckQpc;
    paintAckClock = g_paintAckClock;
    paintTick = g_paintTick;
    LeaveCriticalSection(&g_wireCs);

    // 内容侧 ack 缺失或已过期：本轮没有可取证的自绘确认，保持哨兵，不补完成时刻。
    if (paintAckQpc < 0 || !paintAckClock.valid || paintTick == 0) return;
    if (GetTickCount() - paintTick > kPaintMaxAgeMs) return;
    if (paintAckQpc < beginQpc) return;

    // 呈现侧：取当前 DWM 合成时钟，解析 ack 之后第一帧上屏时刻。
    respd3c::FrameClock observed;
    std::string err;
    if (!respd3c::ComposeClockSample(&observed, &err)) return;

    const respd3c::ComposeResolution res =
        respd3c::ResolveComposeFrame(paintAckClock, observed, paintAckQpc);

    // 仅 Acquired 且呈现时刻不早于 ack 才记 D3；NoFrame/Unavailable/Invalid 一律未知。
    if (res.state != respd3c::ComposeState::Acquired) return;
    if (res.present_ticks < paintAckQpc) return;

    respcap::Trial act;
    act.trial_id = std::string("act-") + std::to_string(beginQpc);
    act.arm = "action";
    act.scene = (scen && scen[0]) ? scen : "unknown";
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

    // 回填动作账尾部（ExpActSetResponse）；未知列保持哨兵。
    if (respbridge::AttachTrialToLastAction(act) != 1) return;

    // 配对存证（ExpRespRecordPair）：产品内无基线测量，对侧试验留空、match=n/a，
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

    respbridge::RecordPair(ver ? ver : "", act, base);
}
