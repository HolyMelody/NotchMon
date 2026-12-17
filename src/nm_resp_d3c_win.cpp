// nm_resp_d3c_win.cpp — D3 合成帧通道的 Win32 采样端实现。
// 口径见 nm_resp_d3c.h；实机数字见 docs/response-a2-d3-compose-channel.md。

#include "nm_resp_d3c_win.h"

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#include <dwmapi.h>

#include <cstdio>

namespace respd3c {

namespace {

std::string HexHr(long hr) {
    char buf[32];
    std::snprintf(buf, sizeof(buf), "0x%08lx", static_cast<unsigned long>(hr));
    return std::string(buf);
}

}  // namespace

bool ComposeClockSample(FrameClock* out, std::string* err) {
    if (!out) return false;
    DWM_TIMING_INFO ti;
    ZeroMemory(&ti, sizeof(ti));
    ti.cbSize = sizeof(ti);

    // 传 NULL：读桌面窗口管理器的全局合成时钟。
    const HRESULT hr = DwmGetCompositionTimingInfo(nullptr, &ti);
    if (FAILED(hr)) {
        if (err) *err = "dwm-timing-failed:hr=" + HexHr(static_cast<long>(hr));
        return false;
    }

    FrameClock c;
    c.c_frame = static_cast<std::int64_t>(ti.cFrame);
    c.qpc_compose = static_cast<std::int64_t>(ti.qpcCompose);
    c.qpc_vblank = static_cast<std::int64_t>(ti.qpcVBlank);
    c.refresh_ticks = static_cast<std::int64_t>(ti.qpcRefreshPeriod);
    c.valid = c.c_frame > 0 && c.refresh_ticks > 0 && c.qpc_vblank > 0;
    if (!c.valid) {
        if (err) *err = "timing-field-missing";
        return false;
    }
    *out = c;
    return true;
}

bool ComposeChannelAvailable(std::string* err) {
    FrameClock c;
    if (!ComposeClockSample(&c, err)) return false;
    // 第二拍：确认计数在动（静止的时钟不算可用通道）。
    const DWORD start = GetTickCount();
    while (GetTickCount() - start < 60) {
        FrameClock d;
        if (ComposeClockSample(&d, err) && d.c_frame > c.c_frame) return true;
        Sleep(1);
    }
    if (err) *err = "counter-stalled";
    return false;
}

ComposeResolution WaitComposeAfterAck(const FrameClock& at_ack, std::int64_t ack_ticks,
                                      int timeout_ms, bool flush_barrier) {
    ComposeResolution last;
    last.ack_ticks = ack_ticks;

    if (flush_barrier) {
        // 把在途合成压完：返回时上一批合成都已落盘，随后采样必然看到新计数。
        DwmFlush();
    }

    const DWORD start = GetTickCount();
    for (;;) {
        FrameClock now;
        std::string err;
        if (!ComposeClockSample(&now, &err)) {
            last.state = ComposeState::Unavailable;
            last.detail = err;
            return last;
        }
        last = ResolveComposeFrame(at_ack, now, ack_ticks);
        if (last.state != ComposeState::NoFrame) return last;
        if (timeout_ms > 0 && (GetTickCount() - start) >= static_cast<DWORD>(timeout_ms)) {
            return last;  // 仍是 NoFrame：未知，不判完成
        }
        Sleep(1);
    }
}

}  // namespace respd3c
