// nm_resp_d3c_win.h — D3 合成帧通道的 Win32 采样端。
//
// 只做三件事：读 DWM 合成时钟、把「ack 之后第一帧」等出来、报通道可用性。
// 不装钩子、不抓屏、不碰任何窗口、不写产品账本；可选 DwmFlush 仅作一次合成屏障。

#ifndef NM_RESP_D3C_WIN_H
#define NM_RESP_D3C_WIN_H

#include <string>

#include "nm_resp_d3c.h"

namespace respd3c {

// 读一次合成时钟。DWM 不在（会话 0/组合被关）或字段缺失返回 false 并写原因。
bool ComposeClockSample(FrameClock* out, std::string* err);

// 通道可用性（一次采样即可判定）；不可用时 err 给出原因。
bool ComposeChannelAvailable(std::string* err);

// 等 ack 之后第一帧上屏。at_ack 必须是 ack 时刻采到的快照（调用方在得知自绘
// 确认的同一段代码里采样）。flush_barrier=true 时先 DwmFlush 一次，把在途合成
// 压完再开始轮询（成本：阻塞到下一次合成，仅测量期用）。
// 超时（timeout_ms）仍未见该帧时返回 NoFrame —— 未知，不判完成。
ComposeResolution WaitComposeAfterAck(const FrameClock& at_ack, std::int64_t ack_ticks,
                                      int timeout_ms, bool flush_barrier);

}  // namespace respd3c

#endif  // NM_RESP_D3C_WIN_H
