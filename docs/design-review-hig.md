# HIG 设计审查清单（深色常驻界面）

## 1. 口径

- 依据：参考仓库 `apple-design-skill`（Apple HIG 条目），仅借判据，不借运行时机制。
- 运行时约束：不引入模糊 / 毛玻璃 / 透明层叠（Liquid Glass 不借），不做逐帧动画，不加定时器，不引入新依赖或新字体；渲染继续走现有 GDI 单张缓存位图，仅数据变化时 `InvalidateRect`。
- 审查素材：`preserved/ui-accept-20261216/*.png`、`preserved/ui-visible-20261216/*.png`，基线源码 `754c66a`。
- 对比度实算：`tools/contrast-check.mjs`（公式见 `docs/design-tokens.md` §2），结果落盘 `out/pairs.json`。
- 分级：A 类为零成本必改项，已落源码；B 类为低优先登记项，本轮不强行新增。

## 2. A 类 · 已落地的零成本必改项

| 编号 | What（现状问题） | Why（HIG 条目） | Fix（文件 : 行号） | 验证 |
| --- | --- | --- | --- | --- |
| A1 | 传感器心跳断开时的温度文字用 `COL_DEAD` 96,102,116，对 `COL_BG` 对比度 3.15:1，未达正文下限。 | `accessibility.md › Vision`：正文与图标文字对比度 ≥4.5:1；`dark-mode.md › Dark Mode colors`：小字争取 7:1。 | `src/NotchMon.cpp:113` 以 `COL_DIM` 替代；`src/NotchMon.cpp:1261` 失效分支由 `COL_DEAD` 改为 `COL_MUTED`。 | `contrast-check.mjs`：该配对 4.80:1，34 组全过。 |
| A2 | 结果卡时间灰字 96,104,118（3.23:1）、单位灰字 92,100,114（3.04:1），对 `CL::CARD` 对比度不足。 | 同上，`accessibility.md › Vision`。 | `src/NotchMon.cpp:3005`、`:3070`、`:3092` 灰字改为 `COL_DIM` 126,136,149。 | 卡片底 5.05:1。 |
| A3 | 放行名单时间灰字 96,104,118（3.43:1）、路径灰字 104,112,126（3.86:1），对渐变最暗处 `COL_BG_BOT` 对比度不足。 | 同上；`dark-mode.md`：深底文字须在最暗层级上仍可读。 | `src/NotchMon.cpp:4246`、`:4236` 灰字改为 `COL_DIM` 126,136,149。 | 暗底 5.37:1。 |
| A4 | CLI 状态行温度缺失时显示裸占位符「—℃ 无」，读不出发生了什么。 | `writing.md › Plain language`：用日常语言说清结果；空状态 / 错误状态给人话，避免术语与裸占位符。 | `src/nm_status.h:297` 无来源时不再写「无」；`:300–301` 温度缺失写「温度暂无」；`:318–320` 来源标签按有无条件拼接。 | `test-status.py` 12 个 JSON 用例与文案回读通过。 |
| A5 | 场景未判定时散文直接印协议枚举「unknown」，机器字段混进人话。 | `writing.md › Plain language`；协议枚举不进用户文案。 | `src/nm_status.h:329` 散文无效场景写「未判定」；JSON `tag` 枚举保持 `unknown` 不变（`nm_status.h:136`）。 | `test-scene.py` 71 项检查、`test-status.py` 枚举回读通过。 |
| A6 | 任务栏条温度缺失时显示「—℃」。 | 同 A4，空状态给人话。 | `src/NotchMon.cpp:6559` 改为「温度暂无」。 | 源码回读；条文案随数据刷新。 |
| A7 | 刘海条温度缺失时显示拉丁占位「off」/「--」。 | 同 A4；`writing.md`：界面语言一致。 | `src/NotchMon.cpp:1301` 改为「断开」/「—」。 | 源码回读；条文案随数据刷新。 |

## 3. B 类 · 低优先登记项（本轮不改）

| 编号 | What | Why（HIG 条目） | 位置 | 登记理由 |
| --- | --- | --- | --- | --- |
| B1 | 结果卡关闭按钮命中区 20×20 CSS 像素，处于可点区下限边缘。 | `accessibility.md › Hit Targets`：可点控件不小于约 20×20 pt。 | `src/NotchMon.cpp:3000–3001` | 扩大命中需要改卡片行高与布局，风险大于收益；保持现状。 |
| B2 | 刘海条 / 任务栏条为托盘常驻件，无键盘焦点环；管理面板已有焦点顺序与 1px 青环。 | `accessibility.md › Keyboard`：可交互控件键盘可达；`dark-mode.md` 焦点描边。 | 面板焦点列表 `src/nm_panel.cpp:2861`、禁用键盘守卫 `:2877` | 条形态不承载表单操作；键盘可达性登记低优先，不强行加焦点环。 |
| B3 | 刘海条标签为 Latin「CPU / MEM / TEMP」，与中文形态混排。 | `writing.md › Plain language`：界面用词一致。 | `src/NotchMon.cpp:244` | 统一文案要重做标签宽度测算，本轮不动；下一轮随字号 token 一起评估。 |
| B4 | 面板最小字 9pt（`CELL3 / BAND_SUB / BTNS`），贴近字号下限。 | `typography.md › Minimum Sizes`：正文不小于约 10pt；辅助小字可更低但需可读。 | `src/nm_panel.cpp:121–126` | 不缩字、不放大；现有对比度已达标（4.86:1 起）。 |
| B5 | 信息不只靠颜色：状态徽标颜色均配文字（真救 / 回弹 / 就绪 / 待命），温度、频率色配标签。 | `accessibility.md › Don't rely on color alone` | `src/nm_panel.cpp` 状态带；`src/NotchMon.cpp` 条内标签 | 已符合，登记为复核结论，无需改动。 |

## 4. 本轮未触碰的边界

- 未引入模糊、毛玻璃、透明层叠、逐帧动画、定时器、新依赖、新字体；GDI 对象分配站点与渲染路径与基线一致。
- 未触碰已部署目录 `D:\Wu\NotchMon`（运行中实例）；未改 `preserved/source-main/repository` 的脏树；未 push 远端，仅本地提交。
- 截图为 20261216 既有素材；本轮未重新截条 / 面板 / 卡片 / 弹层（重截需停掉运行中实例，受禁区约束）。

## 5. B 类五项处置（5.10.25）

| 编号 | 处置 | 说明 / 证据 |
| --- | --- | --- |
| B1 | 已改 | `src/NotchMon.cpp`：新增 `g_cdCloseHit`，在布局时由 `g_cdClose` 四边各外扩 `PX(4)`（20×20 → 28×28 CSS px），`WM_LBUTTONDOWN` 命中判定改用 `PtInRect(&g_cdCloseHit, pt)`。视觉方框与行高不变，只扩大命中区，不牵动布局。 |
| B2 | 不改（不适用） | 刘海条 / 任务栏条是无焦点的托盘常驻指示件，不承载表单或菜单操作；可交互入口（面板、结果卡）已有焦点顺序与 1px 青环。给条形态加焦点环需要引入 Tab 停靠与键盘焦点管理，与"托盘常驻件不抢焦点"约束冲突。 |
| B3 | 已改 | `src/NotchMon.cpp` `g_lbl[3]` 由 `CPU / MEM / TEMP` 改为 `处理器 / 内存 / 温度`；标签宽度本就由 `TextW(g_dcFrame, g_lbl[i])` 动态量（不写死像素），绘制处不需要另改布局。 |
| B4 | 不改（有理由） | `src/nm_panel.cpp` 的 `CELL3 / BAND_SUB / BTNS` 9pt 字号已过对比度校验（4.86:1 起）；放大到 10pt 需重排面板行高与列宽，属于版式改动，不是零成本项；且 9pt 为辅助信息档，不承载主读数。 |
| B5 | 已符合，无需改 | 状态徽标颜色均配文字（真救 / 回弹 / 就绪 / 待命），温度、频率色配标签；复核结论不变。 |
