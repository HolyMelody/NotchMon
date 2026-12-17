// resp-d3c-probe.cpp — D3 合成帧通道实机探针（只读 DWM 合成时钟，不动任何窗口）。
// 编译：g++ -O2 -Wall -Wextra -static -finput-charset=UTF-8 tools/resp-d3c-probe.cpp
//       src/nm_resp_d3c.cpp src/nm_resp_d3c_win.cpp src/nm_resp_capture.cpp
//       -o out/resp-d3c-probe.exe -ldwmapi
// 用法：
//   resp-d3c-probe.exe --status               通道可用性 + 时钟参数
//   resp-d3c-probe.exe --rate 500             采样 500 ms 的实际合成帧率
//   resp-d3c-probe.exe --measured [额外毫秒]  实测一次「自绘 -> 首帧上屏」：探针先读时钟快照，
//                                             再让自己的控制台窗口真实重画一次，取绘制返回
//                                             时刻作 ack，等 ack 之后第一帧上屏
//   resp-d3c-probe.exe --measured 8 --flush   同一次测量，先 DwmFlush 作合成屏障
//   resp-d3c-probe.exe --json                 结果压成单行 JSON，便于取证入档
// 退出码：0 通道可用且给出结论；3 DWM 通道不可用；4 结论未知（未合成/超时）。
#include <cstdio>
#include <cstring>
#include <cstdlib>
#include <string>

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>

#include "../src/nm_resp_d3c_win.h"

namespace {

std::int64_t QpcNow() {
    LARGE_INTEGER v;
    QueryPerformanceCounter(&v);
    return static_cast<std::int64_t>(v.QuadPart);
}

std::int64_t QpcFreq() {
    LARGE_INTEGER v;
    QueryPerformanceFrequency(&v);
    return static_cast<std::int64_t>(v.QuadPart);
}

double MsFrom(std::int64_t ticks, std::int64_t freq) {
    if (freq <= 0) return 0.0;
    return static_cast<double>(ticks) * 1000.0 / static_cast<double>(freq);
}

void PrintClock(const char* label, const respd3c::FrameClock& c, std::int64_t freq, bool json) {
    const double refresh_ms = MsFrom(c.refresh_ticks, freq);
    const double hz = refresh_ms > 0.0 ? 1000.0 / refresh_ms : 0.0;
    if (json) {
        std::printf("{\"clock\":\"%s\",\"c_frame\":%lld,\"qpc_compose\":%lld,"
                    "\"qpc_vblank\":%lld,\"refresh_ticks\":%lld,\"refresh_ms\":%.4f,"
                    "\"hz\":%.3f}\n",
                    label, static_cast<long long>(c.c_frame),
                    static_cast<long long>(c.qpc_compose),
                    static_cast<long long>(c.qpc_vblank),
                    static_cast<long long>(c.refresh_ticks), refresh_ms, hz);
        return;
    }
    std::printf("%s: c_frame=%lld qpc_compose=%lld qpc_vblank=%lld refresh=%lld ticks (%.4f ms, %.2f Hz)\n",
                label, static_cast<long long>(c.c_frame),
                static_cast<long long>(c.qpc_compose),
                static_cast<long long>(c.qpc_vblank),
                static_cast<long long>(c.refresh_ticks), refresh_ms, hz);
}

int RunStatus(bool json) {
    const std::int64_t freq = QpcFreq();
    std::string err;
    respd3c::FrameClock c;
    const bool avail = respd3c::ComposeChannelAvailable(&err);
    const bool sampled = respd3c::ComposeClockSample(&c, &err);
    if (json) {
        std::printf("{\"cmd\":\"status\",\"qpc_freq\":%lld,\"available\":%s,\"sampled\":%s,"
                    "\"error\":\"%s\"}\n",
                    static_cast<long long>(freq), avail ? "true" : "false",
                    sampled ? "true" : "false", err.c_str());
    } else {
        std::printf("qpc_freq=%lld\n", static_cast<long long>(freq));
        std::printf("channel_available=%s error=%s\n", avail ? "true" : "false", err.c_str());
    }
    if (sampled) PrintClock("at_sample", c, freq, json);
    return avail ? 0 : 3;
}

int RunRate(int ms, bool json) {
    const std::int64_t freq = QpcFreq();
    respd3c::FrameClock a;
    std::string err;
    if (!respd3c::ComposeClockSample(&a, &err)) {
        std::printf("error=%s\n", err.c_str());
        return 3;
    }
    Sleep(static_cast<DWORD>(ms));
    respd3c::FrameClock b;
    if (!respd3c::ComposeClockSample(&b, &err)) {
        std::printf("error=%s\n", err.c_str());
        return 3;
    }
    const double hz = respd3c::ComposeFrameRate(a, b, freq);
    const std::int64_t frames = b.c_frame - a.c_frame;
    const double span_ms = MsFrom(b.qpc_compose - a.qpc_compose, freq);
    if (json) {
        std::printf("{\"cmd\":\"rate\",\"window_ms\":%d,\"frames\":%lld,\"span_ms\":%.4f,"
                    "\"composed_hz\":%.3f}\n",
                    ms, static_cast<long long>(frames), span_ms, hz);
    } else {
        PrintClock("a", a, freq, json);
        PrintClock("b", b, freq, json);
        std::printf("frames=%lld span_ms=%.4f composed_hz=%.3f\n",
                    static_cast<long long>(frames), span_ms, hz);
    }
    return frames > 0 ? 0 : 4;
}

int RunMeasured(int paint_ms, bool flush, int timeout_ms, bool json) {
    const std::int64_t freq = QpcFreq();
    // 1) ack 之前的时钟快照：必须在自绘之前取，认定帧才可能落在自绘之后。
    respd3c::FrameClock at_ack;
    std::string err;
    if (!respd3c::ComposeClockSample(&at_ack, &err)) {
        std::printf("error=%s\n", err.c_str());
        return 3;
    }

    // 2) 真实自绘：让本进程控制台窗口立即重画一次（只碰自己的窗口，
    //    不触碰任何其他进程/窗口）。绘制返回后的 QPC 就是内容侧 ack。
    const HWND self = GetConsoleWindow();
    int repainted = 0;
    if (self) {
        InvalidateRect(self, nullptr, TRUE);
        repainted = UpdateWindow(self) ? 1 : 0;
    }
    const std::int64_t ack = QpcNow();
    if (paint_ms > 0) Sleep(static_cast<DWORD>(paint_ms));

    // 3) 等 ack 之后第一帧上屏。
    const respd3c::ComposeResolution r =
        respd3c::WaitComposeAfterAck(at_ack, ack, timeout_ms, flush);
    const respcap::D3Frame f = respd3c::MakeD3Frame(r);

    const bool acquired = r.state == respd3c::ComposeState::Acquired;
    const double ack_to_present_ms =
        acquired ? MsFrom(r.present_ticks - ack, freq) : -1.0;
    // 相对 ack 快照里那次 vblank 的偏移：k 帧 × refresh，用来核对外推口径。
    const double since_vblank_ms =
        acquired ? MsFrom(r.present_ticks - at_ack.qpc_vblank, freq) : 0.0;

    if (json) {
        std::printf("{\"cmd\":\"measured\",\"repainted\":%d,\"paint_ms\":%d,\"flush\":%s,"
                    "\"ack_ticks\":%lld,\"state\":\"%s\",\"frames_after\":%lld,"
                    "\"frame_index\":%lld,\"present_ticks\":%lld,"
                    "\"ack_to_present_ms\":%.4f,\"since_vblank_ms\":%.4f,"
                    "\"d3_state\":\"%s\",\"d3_ticks\":%lld,\"detail\":\"%s\"}\n",
                    repainted, paint_ms, flush ? "true" : "false", static_cast<long long>(ack),
                    respd3c::ComposeStateName(r.state), static_cast<long long>(r.frames_after),
                    static_cast<long long>(r.frame_index),
                    static_cast<long long>(r.present_ticks), ack_to_present_ms,
                    since_vblank_ms,
                    f.state == respcap::D3Frame::State::Acquired ? "acquired" : "unavailable",
                    static_cast<long long>(f.done_ticks), f.detail.c_str());
    } else {
        std::printf("repainted=%d paint_ms=%d flush=%s timeout_ms=%d\n", repainted, paint_ms,
                    flush ? "true" : "false", timeout_ms);
        PrintClock("at_ack", at_ack, freq, json);
        std::printf("ack_ticks=%lld\n", static_cast<long long>(ack));
        std::printf("state=%s frames_after=%lld frame_index=%lld present_ticks=%lld\n",
                    respd3c::ComposeStateName(r.state),
                    static_cast<long long>(r.frames_after),
                    static_cast<long long>(r.frame_index),
                    static_cast<long long>(r.present_ticks));
        std::printf("ack_to_present_ms=%.4f (since_vblank=%.4f)\n", ack_to_present_ms,
                    since_vblank_ms);
        std::printf("d3_state=%s d3_ticks=%lld detail=%s\n",
                    f.state == respcap::D3Frame::State::Acquired ? "acquired" : "unavailable",
                    static_cast<long long>(f.done_ticks), f.detail.c_str());
    }
    return acquired ? 0 : 4;
}

}  // namespace

int main(int argc, char** argv) {
    bool json = false;
    bool flush = false;
    int rate_ms = 500;
    int paint_ms = 0;
    int timeout_ms = 250;
    bool want_status = false, want_rate = false, want_measured = false;

    for (int i = 1; i < argc; ++i) {
        if (std::strcmp(argv[i], "--json") == 0) json = true;
        else if (std::strcmp(argv[i], "--flush") == 0) flush = true;
        else if (std::strcmp(argv[i], "--status") == 0) want_status = true;
        else if (std::strcmp(argv[i], "--rate") == 0) {
            want_rate = true;
            if (i + 1 < argc) rate_ms = std::atoi(argv[++i]);
        } else if (std::strcmp(argv[i], "--measured") == 0) {
            want_measured = true;
            if (i + 1 < argc) paint_ms = std::atoi(argv[++i]);
        } else if (std::strcmp(argv[i], "--timeout") == 0) {
            if (i + 1 < argc) timeout_ms = std::atoi(argv[++i]);
        } else {
            std::printf("unknown arg: %s\n", argv[i]);
            return 2;
        }
    }

    if (want_measured) return RunMeasured(paint_ms, flush, timeout_ms, json);
    if (want_rate) return RunRate(rate_ms, json);
    (void)want_status;
    return RunStatus(json);
}
