// nm_resp_capture.h — Response A2 配对/采集层（纯逻辑、确定性、不依赖 Win32 GUI/钩子）。
//
// 口径来源：docs/response-a2-integration-design.md 第 1–4、6.2 节；观察器 CSV 口径
// 见 diag/response-a2-observe.cpp（只读参考）。本模块只读解析观察器 CSV 与产品
// samples.csv / actions.csv，不回写产品账本表。
//
// 时钟纪律（设计 1.2、6.2）：
//   - 观察器事件时刻为 QPC ticks，与产品账本 unix 秒不同源，禁止跨时钟相减；
//     本模块不提供任何 QPC↔unix 换算函数。
//   - 探针（wm_null_ok / wm_null_timeout）object_id 是往返 ticks，仅作消息泵
//     代理量，单列 probe_ms，绝不写成完成延迟。
//   - D1/D2 是代理量；D3 首帧可见需独立桌面/帧通道，观察器自身不可测。
//     无任务级完成信号时不出响应收益结论；本结构体不提供 benefit / 差值字段。
//
// 试验记录 schema 冻结清单（步骤 2，与 samples.csv 9 列、actions.csv 19 列不冲突）：
//
//   字段            类型        单位/时钟          含义                          缺失哨兵
//   -------------   ---------   ----------------   ---------------------------    ------------
//   trial_id        string      —                  运行内唯一试验号              —（必有）
//   arm             enum string —                  action / baseline             —（必有）
//   scene           enum string —                  other/office/heavy/unknown    unknown
//   t_input         int64       QPC ticks          输入事件时刻（mouse_down）    -1
//   t_fg            int64       QPC ticks          前台变化时刻（foreground）     -1
//   t_show          int64       QPC ticks          窗口显示时刻（object_show）    -1
//   t_done          int64       QPC ticks          任务级可见完成时刻            -1
//   done_level      enum string —                  D1 / D2 / D3 / none           none
//   probe_ms        int32       ms（探针代理量）    探针往返时长；未开启 -1        -1
//   status          enum string —                  ok/incomplete/target_lost/
//                                                 incomparable/clock_error       —（必有）
//   dropped         uint64      条                  本次运行丢弃条数（汇总行）     0
//   source          string      —                  观察器 CSV 路径 + 行号         —（必有）
//
// 闭合语义补充字段（不改 2.4 已有字段名，不并入 samples/actions 既有列）：
//
//   qpc_frequency   int64       ticks/s            QPC 频率；0 = 缺失/不可用       0
//   anchor_t0       int64       QPC ticks          配对锚点（动作窗=mouse_down）  -1
//   pair_trial_id   string      —                  配对对侧试验号；未配对为空串   ""
//   match           enum string —                  matched / unmatched / n/a      n/a
//   cpu_win_avg     int32       %（资源读数）        窗内 samples.csv CPU 均值      -1
//
// 状态优先级（硬规则，自上而下命中即定）：
//   clock_error > target_lost > incomparable > incomplete > ok。

#ifndef NM_RESP_CAPTURE_H
#define NM_RESP_CAPTURE_H

#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

namespace respcap {

// 观察器事件全集（对齐设计 2.2）。
enum class EventKind : int {
    MouseDown,
    MouseUp,
    Foreground,
    ObjectShow,
    QueueOverflow,
    WmNullOk,
    WmNullTimeout,
    Other
};

// 观察器 CSV 单行（表头：qpc_callback_delivery_ticks,event,hwnd,pid,object_id,
// child_id,x,y）。
struct ObserverEvent {
    std::int64_t ticks = -1;
    EventKind kind = EventKind::Other;
    std::uint64_t hwnd = 0;
    std::uint64_t pid = 0;
    std::uint64_t object_id = 0;
    std::uint64_t child_id = 0;
    std::int64_t x = 0;
    std::int64_t y = 0;
    int line = 0;  // CSV 行号（1 起，表头记为 1）
};

// 一次观察运行的元数据。频率来自启动元数据（设计 2.3），不在 CSV 列内。
struct RunMeta {
    std::int64_t qpc_frequency = 0;  // ticks/s；<=0 视为缺失/异常
    std::string source_csv;
    bool clock_regressed = false;     // 解析期发现 tick 回退
    std::uint64_t dropped = 0;        // queue_overflow 汇总行 object_id
};

// 产品 samples.csv 行（只读，9 列：t,avail,standby,free,hardfault,commit,cpu,queue,scen）。
struct SampleRow {
    std::int64_t t = -1;  // unix 秒，与 QPC 不同源
    int avail = -1, standby = -1, free = -1, hf = -1, commit = -1;
    int cpu = -1, queue = -1;
    std::string scen;
};

// 产品 actions.csv 行（只读，19 列；本层只取配对需要的字段）。
struct ActionRow {
    std::int64_t t0 = -1, t1 = -1;
    std::string kind, ver, scen;
    int cpuB = -1, cpuA = -1, cpuPeak = -1, ok = -1, mb = -1, sec = -1;
};

// 配对匹配输入（3.2：同一前台程序、同一供电模式、温度区间相近、系统负载相近）。
struct MatchInputs {
    std::string pid_key;     // 前台程序标识（pid 或归一化进程名，调用方提供）
    std::string power_mode;  // 供电模式；空串 = 未知
    std::string temp_band;   // 温度区间标签；空串 = 未知
    std::string scene;       // other/office/heavy/unknown
    int cpu_avg = -1;        // 窗内 CPU 均值 %；-1 = 缺失
};

// 试验记录（冻结 schema，见头注释）。本结构体刻意不含 benefit / 差值字段。
struct Trial {
    std::string trial_id;
    std::string arm;            // action / baseline
    std::string scene = "unknown";
    std::int64_t t_input = -1;
    std::int64_t t_fg = -1;
    std::int64_t t_show = -1;
    std::int64_t t_done = -1;
    std::string done_level = "none";
    int probe_ms = -1;
    std::string status = "ok";
    std::uint64_t dropped = 0;
    std::string source;

    // 闭合语义补充字段
    std::int64_t qpc_frequency = 0;
    std::int64_t anchor_t0 = -1;
    std::string pair_trial_id;
    std::string match = "n/a";
    int cpu_win_avg = -1;
};

// 窗口口径（设计 3.1；对齐 5.10.23 快照回填窗 t0+75 s、统计段 t0+15..t0+75 s）。
constexpr std::int64_t kActionWindowSec = 75;
constexpr std::int64_t kStatsStartSec = 15;
constexpr std::int64_t kStatsEndSec = 75;
// 负载相近带宽（3.3 的 25% 口径；对齐快照 cpuB>5 且 cC 超出 [0.75,1.25] 判不可比）。
constexpr double kCpuLoRatio = 0.75;
constexpr double kCpuHiRatio = 1.25;
constexpr int kCpuBaseFloor = 5;

const char* EventName(EventKind kind);

// 解析观察器 CSV 全文。表头不符、列数错误返回 false 并写 err。
bool ParseObserverCsv(const std::string& text, RunMeta& meta,
                      std::vector<ObserverEvent>& out, std::string* err);

// 只读解析产品 samples.csv / actions.csv；不改产品写入口。
bool ParseSamplesCsv(const std::string& text, std::vector<SampleRow>& out, std::string* err);
bool ParseActionsCsv(const std::string& text, std::vector<ActionRow>& out, std::string* err);

// 配对匹配判定：两侧前台程序/供电/温度/场景/负载均相近才 matched。
// 任一关键项缺失（空串 / cpu -1）保守判 unmatched，不补配窗口。
bool CompareMatched(const MatchInputs& a, const MatchInputs& b);

// 统计段 [lo, hi]（unix 秒）内 cpu>0 的均值；used 传出参与计数的样本数。
// 无有效样本返回 -1、used=0。
int AvgCpu(const std::vector<SampleRow>& rows, std::int64_t lo, std::int64_t hi, int* used);

// 由 mouse_down 事件构建动作窗试验。external_done_ticks 为独立帧通道给出的
// 任务级完成时刻（QPC ticks）；无独立信号传 -1。pair_id 为配对基线试验号。
Trial MakeActionTrial(const RunMeta& meta, const std::vector<ObserverEvent>& events,
                      std::size_t down_idx, const MatchInputs& m,
                      std::int64_t external_done_ticks, const std::string& pair_id);

// 构建无动作（基线）窗试验。段内样本由调用方按不重叠区间筛出；matched 为
// CompareMatched 判定结果。基线窗无观察器事件，时刻字段保持 -1，不回填。
Trial MakeBaselineTrial(const RunMeta& meta, const MatchInputs& m, bool matched,
                        int cpu_win_avg, const std::string& pair_id);

// ---- 测量层缺口补齐（集成期，设计步骤 3/5） ----

// D3 首帧通道接口：观察器读不到面板像素，首帧必须由独立桌面采集/帧 trace 通道给出。
// 通道不可用或结果未知时 State=Unavailable，本层保持未知，不回填 t_done、不记 D3。
struct D3Frame {
    enum class State : int { Unavailable = 0, Acquired = 1 };
    State state = State::Unavailable;
    std::int64_t done_ticks = -1;  // 与观察器同源同频的 QPC ticks；未知为 -1
    std::string detail;            // 通道名/不可用原因，供取证
};
// 不可用/未知/非法 tick 一律返回 -1，绝不伪造完成时刻。
std::int64_t ResolveD3Ticks(const D3Frame& frame);

// 带 D3 通道的 action trial：内部先 ResolveD3Ticks，再走 MakeActionTrial。
// D3 不可用时等价于无外部完成信号：done_level<=D2、t_done=-1、status=incomplete。
Trial MakeActionTrialWithD3(const RunMeta& meta, const std::vector<ObserverEvent>& events,
                            std::size_t down_idx, const MatchInputs& m,
                            const D3Frame& frame, const std::string& pair_id);

// QPC <-> Unix 桥接。锚点必须由调用方在同一时刻成对采样（同一次函数调用里取
// QueryPerformanceCounter 与 unix 秒）。换算只做「相对锚点的 QPC 增量 / 频率」再叠加
// 锚点 unix 秒，绝不把不同源的 QPC 与 unix 原值相减。锚点无效/频率<=0/目标早于锚点
// 一律返回 false（未知），调用方不得据此造值。
struct QpcUnixBridge {
    std::int64_t qpc_frequency = 0;
    std::int64_t anchor_qpc = -1;
    std::int64_t anchor_unix = -1;
    bool valid = false;
};
QpcUnixBridge MakeQpcUnixBridge(std::int64_t qpc_frequency, std::int64_t anchor_qpc,
                                std::int64_t anchor_unix);
bool QpcToUnixSeconds(const QpcUnixBridge& bridge, std::int64_t qpc_ticks,
                      std::int64_t* out_unix, std::int64_t* out_rem_ns);
bool UnixToQpcTicks(const QpcUnixBridge& bridge, std::int64_t unix_sec,
                    std::int64_t* out_qpc);

// 自动基线窗候选：在 samples.csv 中寻找与任何动作窗 [t0-60, t0+75] 不重叠的
// 等长区间（默认 75 s），区间内场景一致、有效 CPU 档数 >= min_used；用 CompareMatched
// 对照动作的 MatchInputs 判 matched/incomparable，并给出原因。
struct BaselineCandidate {
    std::int64_t t_start = -1, t_end = -1;
    std::string scene;
    int cpu_avg = -1;
    int cpu_used = 0;
    bool matched = false;
    std::string reason;  // matched / incomparable-* / insufficient-samples
};
std::vector<BaselineCandidate> FindBaselineCandidates(
    const std::vector<SampleRow>& samples, const std::vector<ActionRow>& actions,
    const MatchInputs& action_inputs, std::int64_t window_sec = kActionWindowSec,
    int min_used = 2);

}  // namespace respcap

#endif  // NM_RESP_CAPTURE_H
