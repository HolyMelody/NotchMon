// ============================================================================
//  nm_resp_wire.h —— 真实动作流程到响应测量层的接线适配。
//  ---------------------------------------------------------------------------
//  触发时机（与动作账同点，不另起一套时钟）：
//    · RespWireBegin   动作开始（ExpActBegin 同点）：记 QPC 锚点并采样 DWM 合成时钟。
//    · RespWirePaintAck 面板自绘完成（WM_PAINT 返回处）：记内容侧 ack QPC 与同刻时钟快照。
//    · RespWireSettle  动作结算（ExpActEnd/Finalize 同点）：按 ack 解析其后第一帧上屏
//                      时刻；实测成立（Acquired）才把响应字段回填动作账尾部并存证配对，
//                      其余状态一律保持哨兵，不补完成时刻、不写半成品。
//
//  口径纪律（与 nm_exp.h / nm_resp_capture.h 一致）：
//    · 观察器事件（t_input/t_fg/t_show）来自独立外部会话，产品内没有该来源时保持 -1。
//    · 本层不放宽导出闸门：response_benefit 仍只由 matched + ok + D3 且与动作账对齐时填。
//    · 不读共享内存、不改旧字段语义；DWM 不可用/帧未合成/计数回退均给未知。
// ============================================================================
#ifndef NM_RESP_WIRE_H
#define NM_RESP_WIRE_H

// 动作开始：记响应通道锚点 + DWM 合成时钟快照。ver/scen 用于配对存证（可为空）。
void RespWireBegin(const char* ver, const char* scen);

// 面板自绘完成：记内容侧 ack QPC 与同刻 DWM 时钟快照（D3 两路信号之一）。
void RespWirePaintAck(void);

// 动作结算：解析 ack 之后第一帧上屏；仅 Acquired 回填动作账尾部并写 resp_pairs.csv。
// probeMs 为本程序消息泵探针往返时长（-1=未测）；ver/scen 对齐动作账行。
void RespWireSettle(const char* ver, const char* scen, int probeMs);

#endif // NM_RESP_WIRE_H
