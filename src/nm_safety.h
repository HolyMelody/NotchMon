// 统一的内存动作总闸。只有前台响应配对证据通过后才允许改为 1。
#pragma once

// 5.10.25：隔离环境（独立互斥名 + 独立 data/diag）已完成动作触发路径验收（触发条件 / 连续 3 拍 /
// 待机门槛 / 冷却 / 非提权委派路径），但文档规定的前提「本机前台响应配对证据」仍缺：
// response-a2 的 D3 端到端未取证（安全闸关闭时动作链路不执行，无动作行），也没有配对基线。
// 因此仍保持 0；开闸条件见 docs/动态控制证据与验收-2026-12-15.md 及 receipt.json。
#define NM_MEMORY_ACTIONS_ENABLED 0
#define NM_MEMORY_ACTIONS_DISABLED_REASON L"缺少本机前台响应改善证据，内存回收保持暂停"