// Option C 只读压力雷达状态机自测（纯逻辑，不碰系统、不写盘）：
// 规则与 src/NotchMon.cpp RadarTick() 一致：
//   hot = commitPct >= 90 || (totalMB > 0 && availPct < 10)
//   亮：连续 3 拍 hot；灭：点亮后连续 3 拍不 hot。
// 编译：g++ -O2 -o build/radar-selftest.exe tools/radar-selftest.cpp
#include <cstdio>
#include <cassert>

static int IsHot(int commitPct, int availPct, int totalMB)
{
    int availHot = (totalMB > 0 && availPct < 10) ? 1 : 0;
    return (commitPct >= 90 || availHot) ? 1 : 0;
}

struct Radar { long ticks = 0, cold = 0; int active = 0; };

static int RadarStep(Radar* r, int hot)
{
    long t = r->ticks, c = r->cold;
    if (hot) { if (t < 1000) t++; c = 0; }
    else { if (c < 1000) c++; t = 0; }
    r->ticks = t; r->cold = c;
    r->active = (t >= 3 || (r->active && c < 3)) ? 1 : 0;
    return r->active;
}

int main()
{
    // 阈值：commit >= 90 或 available < 10%
    assert(IsHot(90, 50, 16000) == 1);
    assert(IsHot(89, 50, 16000) == 0);
    assert(IsHot(50, 9, 16000) == 1);
    assert(IsHot(50, 10, 16000) == 0);
    assert(IsHot(50, 0, 0) == 0); // 总量未知时不误报

    Radar r;
    assert(RadarStep(&r, 1) == 0);
    assert(RadarStep(&r, 1) == 0);
    assert(RadarStep(&r, 1) == 1); // 连续 3 拍点亮
    assert(r.ticks == 3 && r.active == 1);
    assert(RadarStep(&r, 1) == 1); // 持续 hot 保持
    assert(RadarStep(&r, 0) == 1); // 单拍回落不熄灭
    assert(RadarStep(&r, 0) == 1);
    assert(RadarStep(&r, 0) == 0); // 连续 3 拍不 hot 熄灭
    assert(r.ticks == 0 && r.cold == 3);

    // 抖动：hot/cold 交替不应点亮
    Radar j;
    for (int i = 0; i < 20; i++) {
        assert(RadarStep(&j, 1) == 0);
        assert(RadarStep(&j, 0) == 0);
    }
    assert(j.active == 0);

    // 点亮后抖动不误灭：hot 连 5 拍 -> 单拍 cold -> hot 重置 cold
    Radar k;
    for (int i = 0; i < 5; i++) RadarStep(&k, 1);
    assert(k.active == 1 && k.ticks == 5);
    assert(RadarStep(&k, 0) == 1);
    assert(RadarStep(&k, 1) == 1);
    assert(k.cold == 0 && k.ticks == 1);
    // 此时 active 仍靠 was&&c<3 维持；再来两拍 cold 仍亮，第三拍灭
    assert(RadarStep(&k, 0) == 1);
    assert(RadarStep(&k, 0) == 1);
    assert(RadarStep(&k, 0) == 0);
    assert(k.active == 0);

    printf("radar-selftest: PASS (thresholds, 3-tick on/off, jitter, single-dip)\n");
    return 0;
}