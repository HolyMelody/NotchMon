// nm_resp_capture.cpp — 配对/采集层实现（纯标准库，确定性，无 Win32 依赖）。
#include "nm_resp_capture.h"

#include <cstdlib>
#include <cstring>
#include <sstream>

namespace respcap {

namespace {

const char* kObserverHeader =
    "qpc_callback_delivery_ticks,event,hwnd,pid,object_id,child_id,x,y";
const char* kSamplesHeader =
    "t,avail,standby,free,hardfault,commit,cpu,queue,scen";
const char* kActionsHeader =
    "t0,t1,kind,ver,avail0,sb0,avail1,sb1,cpu_b,cpu_a,cpu_pk,ok,mb,sec,scen,"
    "fz0,fz1,hf_b,hf_a";

std::string Trim(const std::string& s) {
    std::size_t a = 0, b = s.size();
    while (a < b && (s[a] == ' ' || s[a] == '\t' || s[a] == '\r' || s[a] == '\n')) ++a;
    while (b > a && (s[b - 1] == ' ' || s[b - 1] == '\t' || s[b - 1] == '\r' ||
                     s[b - 1] == '\n')) --b;
    return s.substr(a, b - a);
}

void SplitCsv(const std::string& line, std::vector<std::string>& cols) {
    cols.clear();
    std::string cur;
    for (char c : line) {
        if (c == ',') { cols.push_back(cur); cur.clear(); }
        else cur.push_back(c);
    }
    cols.push_back(cur);
}

bool ParseI64(const std::string& s, std::int64_t* out) {
    if (s.empty()) return false;
    char* end = nullptr;
    const long long v = std::strtoll(s.c_str(), &end, 10);
    if (end == s.c_str() || *end != '\0') return false;
    *out = static_cast<std::int64_t>(v);
    return true;
}

bool ParseU64(const std::string& s, std::uint64_t* out) {
    if (s.empty()) return false;
    int base = 10;
    std::string v = s;
    if (v.size() > 2 && (v[0] == '0') && (v[1] == 'x' || v[1] == 'X')) base = 16;
    char* end = nullptr;
    const unsigned long long n = std::strtoull(v.c_str(), &end, base);
    if (end == v.c_str() || *end != '\0') return false;
    *out = static_cast<std::uint64_t>(n);
    return true;
}

bool ParseInt(const std::string& s, int* out) {
    std::int64_t v;
    if (!ParseI64(s, &v)) return false;
    *out = static_cast<int>(v);
    return true;
}

EventKind KindFromName(const std::string& name) {
    if (name == "mouse_down") return EventKind::MouseDown;
    if (name == "mouse_up") return EventKind::MouseUp;
    if (name == "foreground") return EventKind::Foreground;
    if (name == "object_show") return EventKind::ObjectShow;
    if (name == "queue_overflow") return EventKind::QueueOverflow;
    if (name == "wm_null_ok") return EventKind::WmNullOk;
    if (name == "wm_null_timeout") return EventKind::WmNullTimeout;
    return EventKind::Other;
}

}  // namespace

const char* EventName(EventKind kind) {
    switch (kind) {
    case EventKind::MouseDown: return "mouse_down";
    case EventKind::MouseUp: return "mouse_up";
    case EventKind::Foreground: return "foreground";
    case EventKind::ObjectShow: return "object_show";
    case EventKind::QueueOverflow: return "queue_overflow";
    case EventKind::WmNullOk: return "wm_null_ok";
    case EventKind::WmNullTimeout: return "wm_null_timeout";
    case EventKind::Other: return "other";
    }
    return "other";
}

bool ParseObserverCsv(const std::string& text, RunMeta& meta,
                      std::vector<ObserverEvent>& out, std::string* err) {
    out.clear();
    meta.clock_regressed = false;
    meta.dropped = 0;
    std::istringstream in(text);
    std::string line;
    bool header = false;
    std::int64_t lastTicks = 0;
    int lineNo = 0;
    while (std::getline(in, line)) {
        ++lineNo;
        line = Trim(line);
        if (line.empty()) continue;
        if (!header) {
            if (line != kObserverHeader) {
                if (err) *err = "observer header mismatch: " + line;
                return false;
            }
            header = true;
            continue;
        }
        std::vector<std::string> c;
        SplitCsv(line, c);
        if (c.size() != 8) {
            if (err) *err = "observer row " + std::to_string(lineNo) + " expects 8 cols";
            return false;
        }
        ObserverEvent e;
        e.line = lineNo;
        if (!ParseI64(Trim(c[0]), &e.ticks)) {
            if (err) *err = "observer row " + std::to_string(lineNo) + " bad ticks";
            return false;
        }
        e.kind = KindFromName(Trim(c[1]));
        if (!ParseU64(Trim(c[2]), &e.hwnd)) {
            if (err) *err = "observer row " + std::to_string(lineNo) + " bad hwnd";
            return false;
        }
        if (!ParseU64(Trim(c[3]), &e.pid)) {
            if (err) *err = "observer row " + std::to_string(lineNo) + " bad pid";
            return false;
        }
        if (!ParseU64(Trim(c[4]), &e.object_id)) {
            if (err) *err = "observer row " + std::to_string(lineNo) + " bad object_id";
            return false;
        }
        if (!ParseU64(Trim(c[5]), &e.child_id)) {
            if (err) *err = "observer row " + std::to_string(lineNo) + " bad child_id";
            return false;
        }
        if (!ParseI64(Trim(c[6]), &e.x) || !ParseI64(Trim(c[7]), &e.y)) {
            if (err) *err = "observer row " + std::to_string(lineNo) + " bad x/y";
            return false;
        }
        if (lineNo > 2 && e.ticks < lastTicks) meta.clock_regressed = true;
        lastTicks = e.ticks;
        if (e.kind == EventKind::QueueOverflow) meta.dropped = e.object_id;
        out.push_back(e);
    }
    if (!header) {
        if (err) *err = "observer csv missing header";
        return false;
    }
    return true;
}

bool ParseSamplesCsv(const std::string& text, std::vector<SampleRow>& out,
                     std::string* err) {
    out.clear();
    std::istringstream in(text);
    std::string line;
    bool header = false;
    int lineNo = 0;
    while (std::getline(in, line)) {
        ++lineNo;
        line = Trim(line);
        if (line.empty()) continue;
        if (!header) {
            if (line != kSamplesHeader) {
                if (err) *err = "samples header mismatch: " + line;
                return false;
            }
            header = true;
            continue;
        }
        std::vector<std::string> c;
        SplitCsv(line, c);
        if (c.size() != 9) {
            if (err) *err = "samples row " + std::to_string(lineNo) + " expects 9 cols";
            return false;
        }
        SampleRow r;
        if (!ParseI64(c[0], &r.t)) {
            if (err) *err = "samples row " + std::to_string(lineNo) + " bad t";
            return false;
        }
        ParseInt(c[1], &r.avail); ParseInt(c[2], &r.standby); ParseInt(c[3], &r.free);
        ParseInt(c[4], &r.hf); ParseInt(c[5], &r.commit); ParseInt(c[6], &r.cpu);
        ParseInt(c[7], &r.queue);
        r.scen = Trim(c[8]);
        out.push_back(r);
    }
    if (!header) {
        if (err) *err = "samples csv missing header";
        return false;
    }
    return true;
}

bool ParseActionsCsv(const std::string& text, std::vector<ActionRow>& out,
                      std::string* err) {
    out.clear();
    std::istringstream in(text);
    std::string line;
    bool header = false;
    int lineNo = 0;
    while (std::getline(in, line)) {
        ++lineNo;
        line = Trim(line);
        if (line.empty()) continue;
        if (!header) {
            // 19 列遗留表头与 28 列响应尾部表头都接受（产品 5.10.23 + 步骤 4）。
            const bool legacy19 = (line == kActionsHeader);
            const bool new28 = line.compare(0, 3, "t0,") == 0 &&
                               line.find("resp_source") != std::string::npos;
            if (!legacy19 && !new28) {
                if (err) *err = "actions header mismatch: " + line;
                return false;
            }
            header = true;
            continue;
        }
        std::vector<std::string> c;
        SplitCsv(line, c);
        if (c.size() < 14) {
            if (err) *err = "actions row " + std::to_string(lineNo) + " too few cols";
            return false;
        }
        ActionRow r;
        ParseI64(c[0], &r.t0); ParseI64(c[1], &r.t1);
        r.kind = Trim(c[2]); r.ver = Trim(c[3]);
        ParseInt(c[8], &r.cpuB); ParseInt(c[9], &r.cpuA); ParseInt(c[10], &r.cpuPeak);
        ParseInt(c[11], &r.ok); ParseInt(c[12], &r.mb); ParseInt(c[13], &r.sec);
        if (c.size() >= 15) r.scen = Trim(c[14]);
        out.push_back(r);
    }
    if (!header) {
        if (err) *err = "actions csv missing header";
        return false;
    }
    return true;
}

bool CompareMatched(const MatchInputs& a, const MatchInputs& b) {
    if (a.pid_key.empty() || b.pid_key.empty()) return false;
    if (a.pid_key != b.pid_key) return false;
    if (a.scene != b.scene) return false;
    // 供电 / 温度：两侧都有值才比较；一侧未知保守判不可比。
    if (a.power_mode.empty() != b.power_mode.empty()) return false;
    if (!a.power_mode.empty() && a.power_mode != b.power_mode) return false;
    if (a.temp_band.empty() != b.temp_band.empty()) return false;
    if (!a.temp_band.empty() && a.temp_band != b.temp_band) return false;
    if (a.cpu_avg < 0 || b.cpu_avg < 0) return false;
    if (a.cpu_avg > kCpuBaseFloor) {
        const double lo = a.cpu_avg * kCpuLoRatio;
        const double hi = a.cpu_avg * kCpuHiRatio;
        if (static_cast<double>(b.cpu_avg) < lo ||
            static_cast<double>(b.cpu_avg) > hi)
            return false;
    }
    return true;
}

int AvgCpu(const std::vector<SampleRow>& rows, std::int64_t lo, std::int64_t hi,
           int* used) {
    long long sum = 0;
    int n = 0;
    for (const SampleRow& r : rows) {
        if (r.t < lo || r.t > hi) continue;
        if (r.cpu <= 0) continue;
        sum += r.cpu;
        ++n;
    }
    if (used) *used = n;
    if (n == 0) return -1;
    return static_cast<int>(sum / n);
}

Trial MakeActionTrial(const RunMeta& meta, const std::vector<ObserverEvent>& events,
                      std::size_t down_idx, const MatchInputs& m,
                      std::int64_t external_done_ticks,
                      const std::string& pair_id) {
    Trial t;
    t.arm = "action";
    t.scene = m.scene.empty() ? "unknown" : m.scene;
    t.qpc_frequency = meta.qpc_frequency;
    t.dropped = meta.dropped;
    t.pair_trial_id = pair_id;
    std::ostringstream id;
    id << "A" << down_idx;
    t.trial_id = id.str();
    if (down_idx >= events.size()) {
        t.status = "target_lost";
        t.source = meta.source_csv;
        return t;
    }
    const ObserverEvent& down = events[down_idx];
    t.source = meta.source_csv + ":" + std::to_string(down.line);
    t.t_input = down.ticks;
    t.anchor_t0 = down.ticks;

    // 硬规则 1：时钟异常——频率缺失/为 0、tick 回退，拒绝换算，保留原始 ticks。
    const bool clockBad = meta.qpc_frequency <= 0 || meta.clock_regressed;
    if (clockBad) {
        t.status = "clock_error";
        t.probe_ms = -1;
        return t;
    }
    // 硬规则 2：目标丢失——句柄失效 / PID 取不到。
    if (down.hwnd == 0 || down.pid == 0) {
        t.status = "target_lost";
        return t;
    }

    const std::int64_t windowEnd =
        down.ticks + meta.qpc_frequency * kActionWindowSec;
    std::uint64_t probeSum = 0;
    int probeCount = 0;
    for (std::size_t j = down_idx + 1; j < events.size(); ++j) {
        const ObserverEvent& e = events[j];
        if (e.ticks > windowEnd) break;
        if (e.ticks < down.ticks) continue;  // 回退已在解析期标记，不参与配对
        if (e.kind == EventKind::Foreground && e.pid == down.pid && t.t_fg < 0) {
            t.t_fg = e.ticks;
        } else if (e.kind == EventKind::ObjectShow && e.pid == down.pid &&
                   t.t_show < 0) {
            t.t_show = e.ticks;
        } else if (e.kind == EventKind::WmNullOk ||
                   e.kind == EventKind::WmNullTimeout) {
            probeSum += e.object_id;  // 探针代理量 ticks，单列，不进完成延迟
            ++probeCount;
        }
    }

    // 派生时刻不得早于输入时刻；否则判时钟异常。
    if ((t.t_fg >= 0 && t.t_fg < t.t_input) ||
        (t.t_show >= 0 && t.t_show < t.t_input)) {
        t.status = "clock_error";
        t.probe_ms = -1;
        return t;
    }

    if (probeCount > 0) {
        const std::uint64_t avgTicks = probeSum / static_cast<std::uint64_t>(probeCount);
        t.probe_ms = static_cast<int>(avgTicks * 1000ULL /
                                       static_cast<std::uint64_t>(meta.qpc_frequency));
    } else {
        t.probe_ms = -1;
    }

    if (external_done_ticks >= 0) {
        // 独立帧/任务通道给出的完成信号，才允许记 D3 与 t_done。
        t.t_done = external_done_ticks;
        t.done_level = "D3";
        t.status = "ok";
    } else {
        // 无任务级完成信号：只保留 D1/D2 代理量，t_done 不回填。
        t.t_done = -1;
        if (t.t_show >= 0) t.done_level = "D2";
        else if (t.t_fg >= 0) t.done_level = "D1";
        else t.done_level = "none";
        t.status = "incomplete";
    }
    return t;
}

Trial MakeBaselineTrial(const RunMeta& meta, const MatchInputs& m, bool matched,
                        int cpu_win_avg, const std::string& pair_id) {
    Trial t;
    t.arm = "baseline";
    t.scene = m.scene.empty() ? "unknown" : m.scene;
    t.qpc_frequency = meta.qpc_frequency;
    t.dropped = meta.dropped;
    t.pair_trial_id = pair_id;
    t.cpu_win_avg = cpu_win_avg;
    t.match = matched ? "matched" : "unmatched";
    // 基线窗无观察器事件：时刻字段保持 -1，不回填完成时刻。
    t.t_input = -1;
    t.t_fg = -1;
    t.t_show = -1;
    t.t_done = -1;
    t.done_level = "none";
    t.probe_ms = -1;
    t.trial_id = matched ? "B" : "X";
    t.status = matched ? "incomplete" : "incomparable";
    t.source = meta.source_csv;
    return t;
}

std::int64_t ResolveD3Ticks(const D3Frame& frame) {
    if (frame.state != D3Frame::State::Acquired) return -1;
    if (frame.done_ticks < 0) return -1;
    return frame.done_ticks;
}

Trial MakeActionTrialWithD3(const RunMeta& meta, const std::vector<ObserverEvent>& events,
                            std::size_t down_idx, const MatchInputs& m,
                            const D3Frame& frame, const std::string& pair_id) {
    return MakeActionTrial(meta, events, down_idx, m, ResolveD3Ticks(frame), pair_id);
}

QpcUnixBridge MakeQpcUnixBridge(std::int64_t qpc_frequency, std::int64_t anchor_qpc,
                                std::int64_t anchor_unix) {
    QpcUnixBridge b;
    b.qpc_frequency = qpc_frequency;
    b.anchor_qpc = anchor_qpc;
    b.anchor_unix = anchor_unix;
    b.valid = qpc_frequency > 0 && anchor_qpc >= 0 && anchor_unix >= 0;
    return b;
}

bool QpcToUnixSeconds(const QpcUnixBridge& bridge, std::int64_t qpc_ticks,
                      std::int64_t* out_unix, std::int64_t* out_rem_ns) {
    if (!bridge.valid || qpc_ticks < bridge.anchor_qpc) return false;
    const std::int64_t delta = qpc_ticks - bridge.anchor_qpc;
    const std::int64_t sec = delta / bridge.qpc_frequency;
    const std::int64_t rem = delta % bridge.qpc_frequency;
    if (out_unix) *out_unix = bridge.anchor_unix + sec;
    if (out_rem_ns) *out_rem_ns = rem * 1000000000LL / bridge.qpc_frequency;
    return true;
}

bool UnixToQpcTicks(const QpcUnixBridge& bridge, std::int64_t unix_sec,
                    std::int64_t* out_qpc) {
    if (!bridge.valid || unix_sec < bridge.anchor_unix) return false;
    if (out_qpc)
        *out_qpc = bridge.anchor_qpc +
                   (unix_sec - bridge.anchor_unix) * bridge.qpc_frequency;
    return true;
}

std::vector<BaselineCandidate> FindBaselineCandidates(
    const std::vector<SampleRow>& samples, const std::vector<ActionRow>& actions,
    const MatchInputs& action_inputs, std::int64_t window_sec, int min_used) {
    std::vector<BaselineCandidate> out;
    if (samples.empty() || window_sec <= 0) return out;
    // 动作禁区：[t0-60, t0+75] 与动作回填/统计窗同口径；无动作行时不设禁区。
    std::vector<std::pair<std::int64_t, std::int64_t>> blocked;
    for (const ActionRow& a : actions) {
        if (a.t0 < 0) continue;
        blocked.push_back(std::make_pair(a.t0 - 60, a.t0 + 75));
    }
    std::int64_t cursor = samples.front().t;
    for (std::size_t i = 0; i < samples.size(); ++i) {
        const std::int64_t t0 = samples[i].t;
        if (t0 < cursor) continue;
        const std::int64_t t1 = t0 + window_sec;
        bool overlaps = false;
        for (const auto& b : blocked) {
            if (t0 <= b.second && t1 >= b.first) { overlaps = true; break; }
        }
        if (overlaps) continue;
        int used = 0;
        const int avg = AvgCpu(samples, t0, t1, &used);
        if (used == 0 && avg < 0) {
            // 区间内没有任何有效 CPU 样本：不产出候选，不把空白当基线。
            continue;
        }
        cursor = t1;  // 已接受的候选区间互不重叠
        // 场景：区间内有效场景须一致（取首个非空 scen 作为区间场景）。
        std::string scen;
        bool scene_conflict = false;
        for (const SampleRow& r : samples) {
            if (r.t < t0 || r.t > t1) continue;
            if (r.scen.empty()) continue;
            if (scen.empty()) scen = r.scen;
            else if (r.scen != scen) { scene_conflict = true; break; }
        }
        if (scen.empty()) scen = "unknown";
        BaselineCandidate c;
        c.t_start = t0;
        c.t_end = t1;
        c.scene = scen;
        c.cpu_avg = avg;
        c.cpu_used = used;
        if (used < min_used || avg < 0) {
            c.matched = false;
            c.reason = "insufficient-samples";
        } else if (scene_conflict) {
            c.matched = false;
            c.reason = "incomparable-scene";
        } else {
            MatchInputs cand = action_inputs;
            cand.scene = scen;
            cand.cpu_avg = avg;
            c.matched = CompareMatched(action_inputs, cand);
            if (c.matched) c.reason = "matched";
            else if (action_inputs.scene != cand.scene) c.reason = "incomparable-scene";
            else c.reason = "incomparable-load";
        }
        out.push_back(c);
    }
    return out;
}

}  // namespace respcap
