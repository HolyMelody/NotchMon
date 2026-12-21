// 统一的内存动作总闸。只有前台响应配对证据通过后才允许改为 1。
#pragma once

// 5.10.26：本轮补齐了「提权下真实 cmd=4」证据（NotchMonPurge 任务 elevated=1，status=0x00000000，
// 可用 6609→6832 MB，待机正常优先级 5226→18 MB）与一轮观察器实测（response-a2-observe 10 s +
// response-a2-pair：paired=0 / incomparable=3，单窗且基线 scene 不匹配，action 的 t_input 取了
// 非 NotchMon 窗口的点击，锚点与 t_done 不一致）——「同一真实前台应用 + 匹配负载/温度/供电 +
// 多相邻时段重复配对且 p50/p95 改善」的验收证据仍未达到，故维持 0。
// 开闸条件见 docs/动态控制证据与验收-2026-12-15.md 与 receipt.json 的 safety_gate.unlock_requirements。
#define NM_MEMORY_ACTIONS_ENABLED 0
#define NM_MEMORY_ACTIONS_DISABLED_REASON L"缺少本机前台响应改善证据，内存回收保持暂停"