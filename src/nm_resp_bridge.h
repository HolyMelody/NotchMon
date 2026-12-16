// nm_resp_bridge.h — 流 A 配对层 Trial <-> 产品 28 列动作账尾部的接线适配。
//
// 口径：docs/response-a2-integration-design.md 2.4 / 4.3 / 步骤 5。
// 只做字段映射与调用产品写入入口，不承载配对判定（判定留在 nm_resp_capture 与
// ExpExport 中）；未测量字段一律写哨兵，绝不把未知写成 0 收益。
#ifndef NM_RESP_BRIDGE_H
#define NM_RESP_BRIDGE_H

#include <cstring>
#include <string>

#include "nm_exp.h"
#include "nm_resp_capture.h"

namespace respbridge {

inline void CopyTo(char* dst, std::size_t cap, const std::string& src) {
    if (!dst || cap == 0) return;
    std::size_t n = src.size();
    if (n >= cap) n = cap - 1;
    if (n) std::memcpy(dst, src.data(), n);
    dst[n] = '\0';
}

// Trial -> NmActionRow 的 9 个 resp_* 尾部字段（其余字段不动）。
inline bool TrialToActionTail(const respcap::Trial& t, NmActionRow* row) {
    if (!row) return false;
    row->respInput = t.t_input;
    row->respFg = t.t_fg;
    row->respShow = t.t_show;
    row->respDone = t.t_done;
    CopyTo(row->respLevel, sizeof(row->respLevel),
           t.done_level.empty() ? "none" : t.done_level);
    row->respProbeMs = t.probe_ms;
    CopyTo(row->respStatus, sizeof(row->respStatus), t.status);
    row->respDropped = t.dropped;
    CopyTo(row->respSource, sizeof(row->respSource),
           t.source.empty() ? "-" : t.source);
    return true;
}

// NmActionRow 的 28 列尾部 -> Trial（只还原 28 列里承载得下的字段；
// qpc_frequency / anchor_t0 / pair_trial_id / match / cpu_win_avg 不在动作账内，
// 保持 Trial 默认哨兵，不反推）。
inline void ActionTailToTrial(const NmActionRow& row, respcap::Trial* t) {
    if (!t) return;
    respcap::Trial r;
    r.t_input = row.respInput;
    r.t_fg = row.respFg;
    r.t_show = row.respShow;
    r.t_done = row.respDone;
    r.done_level = row.respLevel[0] ? row.respLevel : "none";
    r.probe_ms = row.respProbeMs;
    r.status = row.respStatus;
    r.dropped = row.respDropped;
    r.source = (row.respSource[0] && std::strcmp(row.respSource, "-") != 0)
                   ? row.respSource
                   : std::string();
    *t = r;
}

// 把 Trial 的响应字段写入 actions.csv 最后一行（产品入口 ExpActSetResponse）。
inline int AttachTrialToLastAction(const respcap::Trial& t) {
    NmActionRow row;
    std::memset(&row, 0, sizeof(row));
    TrialToActionTail(t, &row);
    return ExpActSetResponse(row.respInput, row.respFg, row.respShow, row.respDone,
                             row.respLevel, row.respProbeMs, row.respStatus,
                             row.respDropped, row.respSource);
}

// 记录一对 action/baseline Trial 的配对元数据（data\resp_pairs.csv）。
// 不做通过判定；ExpExport 只在 matched + ok + D3 + 时间有效 + 与动作账对齐时
// 才把 response_benefit 从 null 改为实测判定。
inline int RecordPair(const char* ver, const respcap::Trial& action,
                      const respcap::Trial& baseline) {
    return ExpRespRecordPair(ver, action.trial_id.c_str(),
                             baseline.trial_id.c_str(), baseline.match.c_str(),
                             action.status.c_str(), action.done_level.c_str(),
                             action.t_input, action.t_done, action.qpc_frequency,
                             action.source.c_str());
}

}  // namespace respbridge

#endif  // NM_RESP_BRIDGE_H