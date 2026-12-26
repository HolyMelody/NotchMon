# CHANGELOG 5.10.29（收尾版，2026-12-26）

这是**收尾版本**，不是新功能版本。只有归位和降噪两件事。

## 改了什么

1. **摘掉右端「优化」药丸**（`src/NotchMon.cpp` `TbMeasure` / `TbRenderBar`）
   - `g_tbPillW` 置 0：不画药丸、不预留宽度、点击判定 `pt.x >= rc.right - g_tbPillW` 永不成立。
   - 理由：这个名不副实——点了只弹一张只读卡片，不改变任何进程、内存或调度。"优化"这个名字和实际行为不一致，是"这软件在与不在都一样"感受的直接来源。
   - 条带本身仍是可点的：点它照旧打开管理面板（面板里的入口不受影响）。

2. **压力雷达不再上 UI**（`src/NotchMon.cpp` `RadarTick`）
   - 新增 `g_radarRaw` 只用于 `ui.log` 的边沿日志；`g_radarActive` 恒为 0。
   - 条带不再出现"内存真紧张 · 谁在吃：X"，卡片也不再显示该提示。
   - 理由：两天内 `radar: memory really tight` 176 次 / `memory pressure cleared` 176 次，重复提示就是噪声。

3. `src/nm_status.h`：版本 5.10.29。

## 没改什么

- 不动 `master`，不开安全闸 `NM_MEMORY_ACTIONS_ENABLED`（仍为 0），不执行任何内存动作。
- 不动 `NotchMonSens.exe`（MSR 只读温度/频率）。
- 不加任何新指标、不写注册表、不弹通知。

## 验证要求（部署前）

1. 三个编译单元零告警（`-Wall -Wextra`）。
2. `nm.exe status` 显示 `NotchMon 5.10.29`。
3. 条带上没有「优化」两字，右侧不再留一块空白药丸区。
4. `diag\ui.log` 在 commit≥90% 期间仍有 `radar:` 行，但条带文字仍是 `CPU x% · 内存 y% · z℃ · 可用 aG`。
5. `NotchMonTaskBar visible=1`，DPI-aware 物理像素截图确认文字完整不裁切。
6. 自耗：WS <30 MB，空闲单核 <1%。

## 回滚

- 二进制：停 `NotchMon.exe` → 从 `D:\Wu\NotchMon\diag\rollback-YYYYMMDD-HHMM\` 拷回 → `schtasks /run /tn NotchMonUI`。
- 代码：`git revert <本次提交>`；封存点 tag `checkpoint-20261226-stop` 是 5.10.28 的状态。
