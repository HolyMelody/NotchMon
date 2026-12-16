// ============================================================================
//  nm_exp.h —— 策略实验闭环的落盘层（profile / run / ledger / samples / 导出）
//  ---------------------------------------------------------------------------
//  只做文件 IO，不认识窗口、不认识守护：主程序把每 10 s 的采样交给它，
//  面板通过主程序拿到资源读数对照；它不代表前台响应收益。这样这一层可以单独编译、单独跑测试。
//
//  文件（都在 <root>\data 下，UTF-8，CRLF）：
//    params_<ver>.json   一份策略（体检/导入各生成一份，永不覆盖）
//    profiles.csv        ver,src,when,pinned,note —— 元数据（src=probe|hand|import）
//    runs.csv            run,applied_at,ver,prev —— 每次「应用」一行，追加
//    samples.csv         t,avail,standby,free,hardfault,commit,cpu,queue,scen —— 10 s 一档
//    ledger.csv          t,kind,target,ok,mb —— 动作台账（应用/优化/清理）
//  纪律：窗口只做等长资源对照；样本不足报「观察中」，负载差太多报「不可比」，不生成响应收益推荐。
// ============================================================================
#ifndef NM_EXP_H
#define NM_EXP_H

#include <windows.h>

// 观察窗长度：应用后至少 30 分钟才出结论（《内存优化分析》口径）
#define EXP_WIN_SEC   1800
#define EXP_WIN_MIN   30
#define EXP_PROF_MAX  32
#define EXP_ROWS_MAX  8      // 面板一次只显示最近 8 条，全量走导出

struct NmProfile
{
    char ver[28];
    char src[10];            // probe / hand / import
    char when[24];           // 2026-12-13 01:14
    long long created;
    int  pinned;
    int  aAvail, aStandby, aCooldown;   // 关键三数，面板一行显示
    int  applied;                       // 1 = 当前生效
    int  winSec;                        // 观察窗已跑秒（0 = 未应用）
    int  classify;                      // 0=观察中 3=不可比 5=数据不足 6=仅资源对照；1/2/4 历史值不再生成
    int  hasBase;
    int  availGainMB;                   // 可用低点差（诊断读数，不代表响应收益）
    int  standbyCutMB;                  // 待机峰值下降
    int  hfDeltaPct;                    // 硬缺页变化百分比
    int  hfDeltaValid;                  // 基准硬缺页均值足够大，百分比可比较
    int  trueSave, rebound;             // 窗口内的真救/回弹次数
    int  samples;                       // 窗口内样本数
};

// 初始化：建目录、扫描 params_*.json、补 profiles.csv。返回 1=可用
int  ExpInit(const wchar_t* root);

// 列表：按时间倒序（新的在前）；返回条数
int  ExpList(NmProfile* out, int cap);

// 当前生效的 ver（从 runs.csv 最后一行取；没有则取 params.json 的 param_version）
int  ExpCurrent(char* verOut, int cap);

// 应用：把 params_<ver>.json 复制成 params.json，并追加 runs.csv。
// 返回 1=已应用；0=失败（msg 里写原因）
int  ExpApply(const char* ver, wchar_t* msg, int cap);

// 钉住：只改 profiles.csv 的 pinned 位；保留策略：最近 50 份 + 钉住永久
int  ExpPin(const char* ver, int on);
int  ExpRetention(void);

// 删除一份实验：不能删正在生效的那份；params_<ver>.json 一并删，账本记一行 del
int  ExpDel(const char* ver, wchar_t* msg, int cap);

// 最近一次硬件基线检查或 probe 策略时间（unix 秒；0=从未检查）。给 7 天节流使用
long long ExpLastProbeAt(void);

// 导入：吃固定 schema（含 avail_low_mb / standby_purge_mb / cooldown_normal_s /
// hardfault_high_s 四键即可，其余保留本机现值），只生成候选，不自动应用。
int  ExpImportFile(const wchar_t* path, wchar_t* msg, int cap);

// 手动调参：以当前 params.json 为底稿写出新版本（src=manual），不自动应用；
// 由调用方再走 ExpApply，保证"应用"只有一条路径。verOut 回填新 ver。
int  ExpMakeManual(int avail, int standby, int cooldown, int hf,
                   char* verOut, int cap, wchar_t* msg, int msgCap);

// 单键候选派生：以某份策略为底稿，把"可用触底"上下各走一格（±128 MB）生成两份候选。
// 只进策略库，不排队、不自动应用。返回生成份数（0/1/2）。
int  ExpDerivePair(const char* baseVer, wchar_t* msg, int cap);

// 导出：report.md / bundle.json / samples.csv / actions.csv 四件套，落到 data\export\ 下
// 返回 1=成功，0=IO/目录失败，-1=动作账 schema 错误；成功时 outDir 里给出目录
int  ExpExport(wchar_t* outDir, int cap);

// 采样与台账（主程序按拍调用；内部按文件大小轮转，不无限长）
// 采样默认"攒一批再落盘"：1 拍 1 行、6 行或 60 秒落一次，代价从"每拍一次开关文件"降到"每分钟一次"。
// 代价要付的：进程被硬杀时最多丢 60 秒样本（动作账的窗口仍然够用，因为 60 s 前窗只需 6 档）。
void ExpSample(int availMB, int standbyMB, int freeMB, int hardfault,
               int commitMB, int cpuPct, int queue, const char* scen);
void ExpSampleFlush(void);      // 导出/退出前强制把攒着的行写掉
// 最新采样时间（unix 秒，包含尚未落盘的采样）；0=从未采样。
long long ExpLatestSampleAt(void);
// 策略库文件最近更新时间（unix 秒）；0=尚无策略文件。
long long ExpProfilesUpdatedAt(void);
void ExpAction(const char* kind, const char* target, int ok, int mb);
int  ExpLastAction(const char* kind, int* ok, int* mb, long long* ts);   // 1 = 找到该 kind 的最后一条

// 动作账（data\actions.csv）：一次动作一行，内存 + CPU 双维度 + 情境
struct NmActionRow {
    long long t0, t1;                  // t0 = 动作时刻；t1 = 窗口末尾（t0+75）
    char kind[16], ver[24], scen[12];  // scen = idle / office / heavy（5.9.9 起；老行是空）
    int avail0, sb0, avail1, sb1;      // 可用 / 待机（MB）
    int cpuB, cpuA, cpuPeak;           // 前 60 s 均值 / 后 15–75 s 均值 / 窗口峰值（%，-1=没采到）
    int ok, mb, sec;
    // 5.10.0 起：把"清了多少"换成两个真指标 —— 空闲+零页（立刻能给出去的）与硬缺页率（在等盘的）
    int fz0, fz1;                     // 空闲+零页 前 / 后 15–75 s（MB，-1=没采到）
    int hf0, hf1;                     // 硬缺页 前 60 s / 后 15–75 s 均值（次/秒，-1=没采到）
    // 步骤 4 起：动作账尾部响应测量列（观察器配对口径，见 docs/response-a2-integration-design.md 2.4 / 6.2）。
    // 未测量一律保持哨兵，绝不写成 0 收益；回填/撤行/自愈不得覆盖这些列的已有值。
    long long respInput, respFg, respShow, respDone; // QPC ticks（-1=未测量）
    char respLevel[8];                 // 完成判据级别 D1/D2/D3（none=未测量）
    int  respProbeMs;                  // 探针往返时长 ms（-1=探针未开启/未测）
    char respStatus[20];               // ok/incomplete/target_lost/incomparable/clock_error（空串=未测量）
    unsigned long long respDropped;    // 本次运行丢弃条数（0=无丢弃记录）
    char respSource[120];              // 观察器 CSV 路径:行号（-=无来源）
};
int  ExpActBegin(const char* kind, const char* ver, int availMB, int sbMB, int fzMB, const char* scen);
int  ExpActEnd(int ok, int mb);
// 步骤 5 响应接线：把配对层 Trial 的 9 个响应字段写入 actions.csv 最后一行尾部
// （老行先补哨兵；不触碰前 19 列）。返回 1=写入，0=无行/失败。
int  ExpActSetResponse(long long inputTicks, long long fgTicks, long long showTicks,
                       long long doneTicks, const char* level, int probeMs,
                       const char* status, unsigned long long dropped, const char* source);
// 配对结果存证 data\resp_pairs.csv（一行一对动作/基线试验）。ExpExport 只对
// 配对通过（matched + ok + D3 + 同源 QPC 频率有效）且与动作账尾部对得上的记录
// 填 response_benefit；否则保持 null。返回 1=追加成功。
int  ExpRespRecordPair(const char* ver, const char* trialId, const char* pairTrialId,
                       const char* match, const char* status, const char* level,
                       long long tInput, long long tDone, long long qpcFrequency,
                       const char* source);
// 撤掉最后一行的「开头已写、但这一轮压根没跑起来」的待回填行：
// 计划任务没起来改走直跑时用它，不然账本里会留一条永远填不上的空行。
int  ExpActAbort(void);
// 自愈：启动时把「开了头没来得及收尾」的行按已有数据结掉。
// 5.10.5 起 ok=1 必须同时满足瞬时 FZ 增量 ≥100 MB 与后窗硬缺页下降；缺数据不判成功。
// 只碰窗口已跑满、ok 仍为 -1、且已过 minAgeSec 的行。
int  ExpActSweepStale(int minAgeSec);
void ExpActFinalize(void);
int  ExpActLast(NmActionRow* out);
// 最近 cap 条动作，按时间倒序（最新在前）；返回实际条数。
// state 复用动作账 ok 列：1=通过联合判据，0=未通过，-1=观察窗尚未结算。
int  ExpRecentActions(NmActionRow* out, int cap);

// 曲线：最近 cap 档可用内存，包含尚未落盘的缓冲；ts 回填每档的 unix 秒（可为 nullptr）；
// applyIdx 回填「生效点」所在槽（-1=不在窗口内）
int  ExpCurve(int* out, long long* ts, int cap, int* applyIdx);

// 最近一次应用的 unix 秒（0=从未应用）
long long ExpAppliedAt(void);

#endif // NM_EXP_H
