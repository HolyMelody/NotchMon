// nm_resp_d3c.h — D3 合成帧通道（原型）：把 DWM 合成时钟接成设计文档要求的
// 「独立帧通道」，为 respcap::D3Frame 提供可复现、可取证的呈现时刻。
//
// 为什么需要这一层（docs/response-a2-integration-design.md 第 53 行）：
// 观察器只拿得到钩子回调，读不到面板像素；D1（前台变化）/D2（窗口显示）都是代理量。
// 要升 D3，必须有一条与产品账本同源（QPC ticks）、又不靠产品自报毫秒数的帧通道。
//
// 通道口径（两路信号取交集，缺一路即未知）：
//   1. 内容信号：面板自绘完成的确认时刻（产品侧 NmResponseAck 的 QPC 化时刻），
//      由调用方按 ack_ticks 传入；本模块不读共享内存、不猜、不补。
//   2. 合成/呈现信号：DWM 合成时钟快照（cFrame 计数、qpcCompose、qpcVBlank、
//      qpcRefreshPeriod）。ack 之后第一个被真正合成、并在 vblank 上呈现的帧，
//      其呈现时刻即 t_done。
// 两路都成立才记 D3；DWM 不可用、计数回退、帧还没合成出来，一律未知，
// 绝不用「大概几毫秒」补一个完成时刻。
//
// 判据（ResolveComposeFrame）：
//   - at_ack 快照 = ack 时刻读到的 DWM 时钟：第 cFrame 帧已在 qpcCompose 合成完，
//     将在 qpcVBlank 呈现。
//   - 认定第 k 帧（绝对序号 frame_index = at_ack.c_frame + k），
//     k = 使该帧**合成时刻不早于 ack** 的最小非负整数 —— 合成早于 ack 的帧不可能
//     含这次自绘：
//         ack <= qpcCompose   -> k = 0（在途这一帧还赶得上）
//         ack >  qpcCompose   -> k = ceil((ack - qpcCompose) / refresh)
//     呈现时刻 present_ticks = qpcVBlank + k * refresh。
//   - observed 快照必须已合成到第 k 帧（observed.c_frame >= frame_index），
//     否则 NoFrame：这一帧还没合成出来，继续轮询，不判完成、不给时刻。
//
// DWM 按需合成：画面不变时 cFrame 不前进。所以「等不到新帧」本身就是结论——
// 这次自绘没有产生可上屏的变化，只能记未知，不能拿静止的帧顶成 D3。
//
// 口径边界（不越界的三条）：
//   - present_ticks 是「这一帧上屏」的时刻，不证明帧里画的正是面板像素；
//     内容由 ack（面板自绘确认）保证，两路缺一不记 D3。
//   - 合成间期用 refresh 周期外推，只在「同一合成时钟、无计数回退」时成立；
//     计数回退（DWM 重启/换显示模式）判 Invalid，不做插值。
//   - 本层不写产品账本、不读共享内存、不改任何窗口；纯读时钟 + 可选 DwmFlush 屏障。

#ifndef NM_RESP_D3C_H
#define NM_RESP_D3C_H

#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

#include "nm_resp_capture.h"

namespace respd3c {

// DWM 合成时钟的一次快照（QPC 域，与观察器/产品账本同源同频）。
struct FrameClock {
    std::int64_t c_frame = -1;       // 已合成帧计数（DWM_TIMING_INFO.cFrame）
    std::int64_t qpc_compose = -1;   // 最近一帧合成完成时刻（qpcCompose）
    std::int64_t qpc_vblank = -1;    // 下一次呈现的 vblank 时刻（qpcVBlank）
    std::int64_t refresh_ticks = 0;  // 一帧刷新周期（qpcRefreshPeriod）
    bool valid = false;
};

enum class ComposeState : int {
    Unavailable = 0,  // 通道不可用（无 DWM / 时钟字段缺失）：未知
    Acquired = 1,     // 已认定某一帧的呈现时刻，可升 D3
    NoFrame = 2,      // 认定帧还没合成出来：继续轮询，暂不判完成
    Invalid = 3       // 计数回退/时钟次序/ack 过期：未知，禁止插值
};

struct ComposeResolution {
    ComposeState state = ComposeState::Unavailable;
    std::int64_t ack_ticks = -1;     // 输入的内容信号时刻（QPC）
    std::int64_t frame_index = -1;   // 认定帧的绝对序号 at_ack.c_frame + k
    std::int64_t present_ticks = -1; // 该帧呈现时刻；仅 Acquired 有效
    std::int64_t frames_after = 0;   // k：ack 之后要等的帧数
    std::string detail;              // ASCII 取证串（状态原因/帧号/周期）
};

const char* ComposeStateName(ComposeState state);

// 主判定：传入 ack 时刻的时钟快照与（轮询得到的）最新快照，
// 给出「ack 之后第一帧呈现」的时刻或明确的未知原因。
ComposeResolution ResolveComposeFrame(const FrameClock& at_ack, const FrameClock& observed,
                                      std::int64_t ack_ticks);

// 合成帧率（Hz）：两次快照之间（以 qpcCompose 为分母）实际合成速率；未知返回 0。
// 用途：证明通道确实在动，而不是读到一个静止的时钟。
double ComposeFrameRate(const FrameClock& a, const FrameClock& b, std::int64_t qpc_freq);

// 桥接到配对层：Acquired -> D3Frame{Acquired, present_ticks}；
// 其余状态一律 D3Frame{Unavailable, -1}，detail 带原因。
respcap::D3Frame MakeD3Frame(const ComposeResolution& resolution);

// 一条链：ResolveComposeFrame 已在 resolution 里，先转 D3Frame 再走
// MakeActionTrialWithD3。额外守一条：present 早于 t_input 视为不可能，
// 降级为未知（不拿错帧顶成 D3）。
respcap::Trial MakeActionTrialWithCompose(const respcap::RunMeta& meta,
                                          const std::vector<respcap::ObserverEvent>& events,
                                          std::size_t down_idx, const respcap::MatchInputs& m,
                                          const ComposeResolution& resolution,
                                          const std::string& pair_id);

}  // namespace respd3c

#endif  // NM_RESP_D3C_H
