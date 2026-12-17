// nm_resp_d3c.cpp — D3 合成帧通道的纯逻辑核心（不依赖 Win32，可在自测里全量覆盖）。
// 口径见 nm_resp_d3c.h 头注释与 docs/response-a2-d3-compose-channel.md。

#include "nm_resp_d3c.h"

#include <sstream>

namespace respd3c {

namespace {

// ack 之后最多追这么多帧（120 Hz 下约 8 s）。超过说明 ack 与快照不同批，
// 不是「等一帧」而是窗口错位，判 Invalid，不追、不插值。
const std::int64_t kMaxFramesAfterAck = 1000;

std::string Join(const char* a, std::int64_t v) {
    std::ostringstream os;
    os << a << v;
    return os.str();
}

}  // namespace

const char* ComposeStateName(ComposeState state) {
    switch (state) {
        case ComposeState::Unavailable: return "unavailable";
        case ComposeState::Acquired: return "acquired";
        case ComposeState::NoFrame: return "no-frame";
        case ComposeState::Invalid: return "invalid";
    }
    return "unknown";
}

ComposeResolution ResolveComposeFrame(const FrameClock& at_ack, const FrameClock& observed,
                                      std::int64_t ack_ticks) {
    ComposeResolution r;
    r.ack_ticks = ack_ticks;

    // 1. 通道可用性：字段缺一即未知，绝不补。
    if (!at_ack.valid || !observed.valid) {
        r.state = ComposeState::Unavailable;
        r.detail = "clock-invalid";
        return r;
    }
    if (at_ack.refresh_ticks <= 0 || observed.refresh_ticks <= 0) {
        r.state = ComposeState::Unavailable;
        r.detail = "refresh-nonpositive";
        return r;
    }
    if (ack_ticks < 0) {
        r.state = ComposeState::Unavailable;
        r.detail = "ack-missing";
        return r;
    }
    if (at_ack.c_frame < 0 || at_ack.qpc_compose < 0 || at_ack.qpc_vblank <= 0) {
        r.state = ComposeState::Unavailable;
        r.detail = "timing-field-missing";
        return r;
    }

    // 2. 时钟次序：合成必须在呈现之前，否则这一快照不可用于外推。
    if (at_ack.qpc_compose > at_ack.qpc_vblank) {
        r.state = ComposeState::Invalid;
        r.detail = "clock-order";
        return r;
    }

    // 3. 计数回退：DWM 重启/换显示模式会重置 cFrame，不做插值。
    if (observed.c_frame < at_ack.c_frame) {
        r.state = ComposeState::Invalid;
        r.detail = "counter-reset" + Join(":before=", at_ack.c_frame) +
                   Join(":after=", observed.c_frame);
        return r;
    }

    // 4. 认定帧号：合成时刻不早于 ack 的最早一帧（合成早于 ack 的帧不含这次自绘）。
    std::int64_t k = 0;
    if (ack_ticks > at_ack.qpc_compose) {
        const std::int64_t over = ack_ticks - at_ack.qpc_compose;
        k = (over + at_ack.refresh_ticks - 1) / at_ack.refresh_ticks;  // ceil
    }
    if (k > kMaxFramesAfterAck) {
        r.state = ComposeState::Invalid;
        r.detail = "ack-too-old" + Join(":k=", k);
        return r;
    }

    r.frames_after = k;
    r.frame_index = at_ack.c_frame + k;
    const std::int64_t present = at_ack.qpc_vblank + k * at_ack.refresh_ticks;
    if (present < ack_ticks) {  // 理论不可达；防溢出/抖动，宁可未知
        r.state = ComposeState::Invalid;
        r.detail = "present-before-ack" + Join(":present=", present);
        return r;
    }

    // 5. 帧是否已经合成出来：没到就继续等，不提前给时刻。
    if (observed.c_frame < r.frame_index) {
        r.state = ComposeState::NoFrame;
        r.detail = "not-composed" + Join(":need=", r.frame_index) +
                   Join(":seen=", observed.c_frame);
        return r;
    }

    r.state = ComposeState::Acquired;
    r.present_ticks = present;
    r.detail = "frame=" + std::to_string(r.frame_index) + Join(":k=", k) +
               Join(":refresh=", at_ack.refresh_ticks);
    return r;
}

double ComposeFrameRate(const FrameClock& a, const FrameClock& b, std::int64_t qpc_freq) {
    if (!a.valid || !b.valid || qpc_freq <= 0) return 0.0;
    const std::int64_t dt = b.qpc_compose - a.qpc_compose;
    const std::int64_t df = b.c_frame - a.c_frame;
    if (dt <= 0 || df < 0) return 0.0;
    return static_cast<double>(df) * static_cast<double>(qpc_freq) /
           static_cast<double>(dt);
}

respcap::D3Frame MakeD3Frame(const ComposeResolution& resolution) {
    respcap::D3Frame frame;
    if (resolution.state == ComposeState::Acquired && resolution.present_ticks >= 0) {
        frame.state = respcap::D3Frame::State::Acquired;
        frame.done_ticks = resolution.present_ticks;
        frame.detail = "dwm-compose:" + resolution.detail;
        return frame;
    }
    frame.state = respcap::D3Frame::State::Unavailable;
    frame.done_ticks = -1;
    frame.detail = std::string("dwm-compose:") + ComposeStateName(resolution.state) + ":" +
                   resolution.detail;
    return frame;
}

respcap::Trial MakeActionTrialWithCompose(const respcap::RunMeta& meta,
                                          const std::vector<respcap::ObserverEvent>& events,
                                          std::size_t down_idx, const respcap::MatchInputs& m,
                                          const ComposeResolution& resolution,
                                          const std::string& pair_id) {
    respcap::D3Frame frame = MakeD3Frame(resolution);
    // 呈现时刻不得早于输入时刻：早于输入说明认定到了动作之前的那一帧，
    // 属于窗口错位，降级为未知，不冒充 D3。
    if (frame.state == respcap::D3Frame::State::Acquired && down_idx < events.size() &&
        frame.done_ticks < events[down_idx].ticks) {
        frame.state = respcap::D3Frame::State::Unavailable;
        frame.done_ticks = -1;
        frame.detail = "dwm-compose:present-before-input";
    }
    return respcap::MakeActionTrialWithD3(meta, events, down_idx, m, frame, pair_id);
}

}  // namespace respd3c
