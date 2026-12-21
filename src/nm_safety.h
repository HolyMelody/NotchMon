// 统一的内存动作总闸。只有前台响应配对证据通过后才允许改为 1。
#pragma once

// 5.10.27：新增脚本触发入口（nm.exe optimize → diag\opt_request.flag → UI 线程同一条 DoOptimize()），
// 让 D3 端到端能在生产上不靠人工点击取证；但安全闸的配对响应实验本轮仍没做成：
//   · 第一轮预登记实验（6 动作 + 6 基线、75 s 相邻交替）在桌面被活跃输入占用时跑，动作时段 r0 的点击
//     成功、D3 落账，但 r4 起前台被其他窗口抢走、基线时段探针全部落在 Doubao/explorer 上（同前台应用
//     前提不成立），数据作废；预登记脚本与负结果见 preserved\opt-gate-20261222\out\pair6\。
//   · 隔离宏=1 实例非提权（elev=0、purge=0、pressure=1 时快车道只读早退），动作本体（清待机）没有真实执行；
//     无动作臂又没有与 D3 同级的完成信号，p50/p95 改善无法用同一完成口径对照。
// 因此「同一真实前台应用 + 匹配负载/温度/供电 + 多相邻时段重复配对且 p50/p95 改善」的证据仍未达到，维持 0。
// 开闸条件见 docs/动态控制证据与验收-2026-12-15.md 与 receipt.json 的 safety_gate.unlock_requirements。
#define NM_MEMORY_ACTIONS_ENABLED 0
#define NM_MEMORY_ACTIONS_DISABLED_REASON L"缺少本机前台响应改善证据，内存回收保持暂停"