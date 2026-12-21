// resp-wire-selftest.cpp —— 5.10.25 面板 ack 触发 D3 回填的纯函数自测（不依赖 DWM/窗口）。
//
// 验的是 respwire::AckAcceptedForD3：一次面板自绘 ack 能不能算作本次动作的 D3 内容信号。
// 覆盖：正常（事后 1 帧内/窗口上限内）、过旧（超窗）、早于动作开始（QPC/tick 各自）、
// 哨兵/非法值（负数、0）以及边界（恰等于 maxAgeMs 接受，超过 1ms 拒绝）。
//
// 构建：g++ -O2 -Wall -Wextra -finput-charset=UTF-8 -I src tools/resp-wire-selftest.cpp -o resp-wire-selftest.exe
#include <cstdio>

#include "nm_resp_wire.h"

static int g_fail = 0;

static void Check(const char* name, bool got, bool want)
{
    std::printf("%s %s got=%d want=%d\n", got == want ? "PASS" : "FAIL", name, (int)got, (int)want);
    if (got != want) g_fail++;
}

int main()
{
    const unsigned long long W = 10000;

    // 正常：动作开始后 120 ms 面板把结果画上屏。
    Check("normal_within_window", respwire::AckAcceptedForD3(1000, 2000, 500, 620, W), true);
    // 边界：恰等于窗口上限接受；多 1 ms 拒绝。
    Check("boundary_equal_max", respwire::AckAcceptedForD3(1000, 2000, 500, 500 + W, W), true);
    Check("boundary_over_by_1ms", respwire::AckAcceptedForD3(1000, 2000, 500, 500 + W + 1, W), false);
    // 旧 ack（动作开始前的面板重绘，例如上一轮遗留）不算。
    Check("stale_ack_qpc_earlier", respwire::AckAcceptedForD3(1000, 999, 500, 620, W), false);
    Check("stale_ack_tick_earlier", respwire::AckAcceptedForD3(1000, 2000, 500, 499, W), false);
    // 同一刻（ack 就在 begin 同一 QPC/tick）按当前规则接受，但绝不能是负哨兵。
    Check("same_instant", respwire::AckAcceptedForD3(1000, 1000, 500, 500, W), true);
    // 哨兵/非法：QPC 未记（-1）、tick 未记（0）一律拒绝。
    Check("sentinel_begin_qpc", respwire::AckAcceptedForD3(-1, 2000, 500, 620, W), false);
    Check("sentinel_ack_qpc", respwire::AckAcceptedForD3(1000, -1, 500, 620, W), false);
    Check("sentinel_begin_tick", respwire::AckAcceptedForD3(1000, 2000, 0, 620, W), false);
    Check("sentinel_ack_tick", respwire::AckAcceptedForD3(1000, 2000, 500, 0, W), false);
    // 头文件契约：日志钩子接口声明存在（不求值上下文，编译期即可确认签名；不强链 nm_resp_wire.cpp）。
    static_assert(sizeof(&RespWireSetLog) > 0, "RespWireSetLog must be declared");
    Check("setslog_declared", true, true);

    std::printf("%s (%d failures)\n", g_fail ? "FAIL" : "PASS", g_fail);
    return g_fail ? 1 : 0;
}