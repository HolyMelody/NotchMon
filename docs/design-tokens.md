# 设计令牌（深色常驻界面）

## 1. 口径与边界

适用范围：刘海条、任务栏条、结果卡、管理面板。

- 运行时零新增：不引入模糊 / 毛玻璃 / 透明层叠（Liquid Glass 一律不借），不做逐帧动画，不加定时器，不引入新依赖或新字体；渲染继续走现有 GDI 单张缓存位图，仅数据变化时 `InvalidateRect`。
- 取值边界：颜色与几何只在基线 `754c66a` 现有范围内选取，不新调色板、不新设字号刻度。
- 深色分层用亮度差区分层级，不靠边框或阴影叠加。

## 2. 对比度实算方法

阈值：正文与图标文字 ≥ 4.5:1（HIG `accessibility.md › Vision`；`dark-mode.md › Dark Mode colors` 建议小字争取 7:1）。

WCAG 2.x 相对亮度与对比度：

- 通道线性化：`c/255 ≤ 0.03928` 时 `c/12.92`，否则 `((c + 0.055) / 1.055)^2.4`。
- 相对亮度：`L = 0.2126·R' + 0.7152·G' + 0.0722·B'`。
- 对比度：`(L_hi + 0.05) / (L_lo + 0.05)`。

实算脚本：`tools/contrast-check.mjs`，复用参考仓库 `apple-design-skill/scripts/contrast.mjs` 的 `luminance / contrastRatio / composite`，无新依赖。复算命令：

```bash
node tools/contrast-check.mjs
```

脚本同时落盘 `out/pairs.json`（每组 fg / bg / ratio / 是否达标）。下表数值与该文件一致。

## 3. 背景层级

| 令牌 | RGB | 用途 | 来源 |
| --- | --- | --- | --- |
| `COL_BG` | 20, 22, 27 | 刘海条主底 | `src/NotchMon.cpp:100` |
| `COL_BG_TOP` | 36, 39, 47 | 竖向渐变顶 | `src/NotchMon.cpp:101` |
| `COL_BG_BOT` | 13, 14, 18 | 竖向渐变底 | `src/NotchMon.cpp:102` |
| `COL_PILL_BG` | 27, 30, 37 | 药丸键底 | `src/NotchMon.cpp:114` |
| `CL::CARD` | 18, 22, 27 | 面板卡底 | `src/nm_panel.cpp:135` |
| `CL::BASE` | 11, 13, 16 | 面板底 | `src/nm_panel.cpp:134` |

描边与分隔（非文字，不参与文字对比度判定）：

| 令牌 | RGB | 用途 | 来源 |
| --- | --- | --- | --- |
| `COL_EDGE_TOP` | 58, 64, 78 | 顶部 1px 亮边 | `src/NotchMon.cpp:103` |
| `COL_EDGE_BOT` | 10, 11, 14 | 底部 1px 暗边 | `src/NotchMon.cpp:104` |
| `COL_EDGE_LR` | 44, 48, 59 | 左右边 | `src/NotchMon.cpp:105` |
| `COL_SEP` | 44, 50, 62 | 分隔竖线 | `src/NotchMon.cpp:106` |
| `CL::LINE` | 35, 41, 50 | 面板卡边 | `src/nm_panel.cpp:136` |
| `CL::HAIR` | 30, 36, 43 | 分隔线 | `src/nm_panel.cpp:149` |
| `CL::HAIR2` | 27, 32, 38 | 更淡分隔线 | `src/nm_panel.cpp:150` |
| `CL::BORD2` | 43, 50, 59 | 按钮细边 | `src/nm_panel.cpp:148` |

## 4. 文字与语义色对比度

### 4.1 刘海条（底 `COL_BG` 20, 22, 27）

| 令牌 | RGB | 角色 | 对比度 | ≥4.5:1 |
| --- | --- | --- | --- | --- |
| `COL_CPU` | 238, 243, 250 | CPU 主数字 | 16.23 | 是 |
| `COL_MEM` | 120, 212, 245 | 内存主数字 | 10.80 | 是 |
| `COL_MEM_SUB` | 146, 198, 222 | 内存余量小字 | 9.79 | 是 |
| `COL_FREQ` | 250, 190, 110 | 频率色 | 10.91 | 是 |
| `COL_TEMP` | 248, 146, 146 | 温度色 | 8.20 | 是 |
| `COL_MUTED` | 124, 132, 146 | 未取到 / 心跳断灰（贴线） | 4.80 | 是 |
| `COL_DIM` | 126, 136, 149 | 卡片 / 名单次级文字 | 5.05（on CARD）/ 5.37（on BOT） | 是 |

胶囊填充（`COL_*` 以 alpha 62/255 叠在 `COL_BG` 上）上的文字：

| 配对 | 对比度 | ≥4.5:1 |
| --- | --- | --- |
| CPU 主数字 on CPU 胶囊 | 7.75 | 是 |
| 内存主数字 on 内存胶囊 | 6.10 | 是 |
| 内存余量小字 on 内存胶囊 | 5.52 | 是 |

药丸键（底 `COL_PILL_BG` 27, 30, 37）：

| 文字 | RGB | 对比度 | ≥4.5:1 |
| --- | --- | --- | --- |
| 悬停标签「优化」 | 242, 246, 252 | 15.38 | 是 |

### 4.2 管理面板（卡底 `CL::CARD` 18, 22, 27）

| 令牌 | RGB | 角色 | 对比度 | ≥4.5:1 |
| --- | --- | --- | --- | --- |
| `CL::TXT` | 233, 237, 242 | 正文 | 15.45 | 是 |
| `CL::BODY` | 201, 210, 220 | 标签白 | 11.88 | 是 |
| `CL::SOFT` | 154, 165, 178 | 表格正文灰 | 7.26 | 是 |
| `CL::TXT2` | 140, 150, 163 | 次级文字 | 6.06 | 是 |
| `CL::DIM` | 126, 136, 149 | 说明灰（贴线） | 5.05 | 是 |
| `CL::ACC` | 79, 179, 217 | 青（强调 / 开关开） | 7.60 | 是 |
| `CL::HINT` | 224, 138, 60 | 橙（提示） | 6.81 | 是 |
| `CL::OK` | 79, 197, 140 | 绿（正常） | 8.39 | 是 |
| `CL::BAD` | 224, 100, 92 | 红（告警，贴线） | 5.32 | 是 |

面板底 `CL::BASE` 11, 13, 16 上的次级文字：

| 令牌 | RGB | 对比度 | ≥4.5:1 |
| --- | --- | --- | --- |
| `CL::TXT2` | 140, 150, 163 | 6.49 | 是 |
| `CL::DIM` | 126, 136, 149 | 5.41 | 是 |
| `CL::SOFT` | 154, 165, 178 | 7.78 | 是 |

控件内文字：

| 配对 | 对比度 | ≥4.5:1 |
| --- | --- | --- |
| `CL::INK` 6, 22, 28 on `CL::ACC` 79, 179, 217（青底深字） | 7.71 | 是 |
| 白圆点 255, 255, 255 on `CL::OFF` 58, 66, 78（开关关） | 10.15 | 是 |

### 4.3 任务栏条（随任务栏明暗）

| 配色 | 前景 RGB | 背景 RGB | 对比度 | ≥4.5:1 |
| --- | --- | --- | --- | --- |
| 浅底深字 | 32, 32, 32 | 243, 243, 243 | 14.68 | 是 |
| 深底浅字 | 238, 238, 238 | 31, 31, 31 | 14.21 | 是 |

## 5. 字号

### 5.1 刘海条 / 任务栏条

| 令牌 | 字体 | 字重 | 字号 | 来源 |
| --- | --- | --- | --- | --- |
| `g_fVal` | Consolas | Bold | 9.5–13pt 自适应 | `src/NotchMon.cpp:932` |
| `g_fSub` | Consolas | Regular | 9pt | `src/NotchMon.cpp:937` |
| `g_fLbl` | Segoe UI | Semibold | 8.5pt | `src/NotchMon.cpp:942` |
| `g_fBtn` | Microsoft YaHei UI | Medium | 9.5pt | `src/NotchMon.cpp:948` |
| `g_tbFont` | Segoe UI | Regular | 9pt | `src/NotchMon.cpp:6566` |

### 5.2 管理面板（逻辑 px，`FS` 命名空间）

| 令牌 | 字号 | 用途 | 来源 |
| --- | --- | --- | --- |
| `H1` | 26 | 简版状态句 | `src/nm_panel.cpp:107` |
| `BRAND_P` | 19 | 专业面板品牌 | `src/nm_panel.cpp:108` |
| `BRAND_S` | 16 | 简版品牌 | `src/nm_panel.cpp:109` |
| `SUB` | 13 | 简版副行 | `src/nm_panel.cpp:110` |
| `LINK` | 13 | 简版链接 | `src/nm_panel.cpp:111` |
| `BIG` | 18 | 大按钮 | `src/nm_panel.cpp:112` |
| `BIGSUB` | 10 | 大按钮小字 | `src/nm_panel.cpp:113` |
| `FOOT` | 11 | 页脚 | `src/nm_panel.cpp:114` |
| `META` | 10 | 顶部灰字 | `src/nm_panel.cpp:115` |
| `TAG` | 11 | 顶栏灰字 / 徽标 | `src/nm_panel.cpp:116` |
| `CARD_H` | 12 | 卡片标题 | `src/nm_panel.cpp:117` |
| `KV` | 11 | 键值行 | `src/nm_panel.cpp:118` |
| `CELL` | 11 | 表格正文 | `src/nm_panel.cpp:119` |
| `CELL2` | 10 | 表格小字 | `src/nm_panel.cpp:120` |
| `CELL3` | 9 | 最小字 | `src/nm_panel.cpp:121` |
| `BAND_V` | 21 | 状态带数字 | `src/nm_panel.cpp:122` |
| `BAND_K` | 10 | 状态带标签 | `src/nm_panel.cpp:123` |
| `BAND_SUB` | 9 | 状态带小字 | `src/nm_panel.cpp:124` |
| `BTN` | 12 | 动作按钮 | `src/nm_panel.cpp:125` |
| `BTNS` | 9 | 动作按钮小字 | `src/nm_panel.cpp:126` |
| `CHIP` | 10 | 徽标 | `src/nm_panel.cpp:127` |

最小字 9pt（`CELL3 / BAND_SUB / BTNS`）；条上最小 8.5pt 标签。细字重不用于小字号（`g_fSub / g_tbFont` 为 Regular，标签为 Semibold）。

## 6. 间距四档

现有取值，不新设刻度；单位为 144 DPI 基线物理像素，走 `PX()` 缩放。

| 档位 | 现有取值 | 用途 | 来源 |
| --- | --- | --- | --- |
| 紧凑 6–8 | `P_BAND_GAP` 6、`P_ACT_BTN_GAP` 8、`P_TB_BTN_GAP` 8、`BASE_LBL_GAP` 8、`BASE_SEP_GAP` 8 | 控件内行距 / 按钮间距 | `nm_panel.cpp:89,99,88`；`NotchMon.cpp:92,96` |
| 常规 12–14 | `P_CELL_PAD` 12、`P_CARD_PAD` 12、`BASE_CAP_PAD` 13、`P_GRID_GAP` 14、`P_BOTTOM_GAP` 14、`P_CARD_PAD_L` 14 | 卡片内边距 / 网格间距 | `nm_panel.cpp:100,95,91,92,95`；`NotchMon.cpp:91` |
| 宽松 16–20 | `BASE_GEAR_GAP` 16、`S_PAD_L` 20、`S_CARD_X` 20 | 药丸间距 / 简版页边 | `NotchMon.cpp:95`；`nm_panel.cpp:74,76` |
| 页边 24–26 | `P_PAD_L` 24、`BASE_PAD_X` 26 | 面板 / 条左右页边 | `nm_panel.cpp:86`；`NotchMon.cpp:89` |

纵向页边：`S_PAD_T` 18、`S_PAD_B` 14、`P_PAD_T` 18、`P_PAD_B` 14（`nm_panel.cpp:74,75,86,87`）。

## 7. 圆角两档

| 档位 | 现有取值 | 用途 | 来源 |
| --- | --- | --- | --- |
| 小圆角 7–10 | `RAD_BTN` 7、`RAD_BIG` 9、`RAD_PANEL` 10、`RAD_CARD` 10；徽标 3 | 按钮 / 面板 / 卡片 | `nm_panel.cpp:64,493` |
| 大圆角 14–22 | `S_CARD_RAD` 14、`BASE_RAD` 22；胶囊取高度半圆（`BASE_CAP_H` 36） | 简版卡 / 一体件药丸 | `nm_panel.cpp:77`；`NotchMon.cpp:88,90` |

## 8. 对比度处置记录

基线 `754c66a` 实算 34 组配色，5 组未达 4.5:1，本轮全部在现有调色板范围内替换：

| 基线前景 RGB | 所在底 | 基线对比度 | 处置后 | 处置后对比度 |
| --- | --- | --- | --- | --- |
| 96, 102, 116 | `COL_BG` | 3.15 | 并入 `COL_MUTED` 124, 132, 146 | 4.80 |
| 96, 104, 118 | `CL::CARD` | 3.23 | `COL_DIM` 126, 136, 149 | 5.05 |
| 92, 100, 114 | `CL::CARD` | 3.04 | `COL_DIM` 126, 136, 149 | 5.05 |
| 96, 104, 118 | `COL_BG_BOT` | 3.43 | `COL_DIM` 126, 136, 149 | 5.37 |
| 104, 112, 126 | `COL_BG_BOT` | 3.86 | `COL_DIM` 126, 136, 149 | 5.37 |

替换后 34 组全部 ≥4.5:1（`out/pairs.json`）。失效态不再单列更暗一档，状态差异由文案承担，不靠颜色单独传达。

贴线项：`COL_MUTED` 4.80:1、`CL::DIM`/`COL_DIM` 5.05:1、`CL::BAD` 5.32:1，均过线但余量小。后续加深底色或提亮文字时必须复算本表。

## 9. 本令牌未覆盖的项

- 焦点环、键盘可达、可点区域下限：见 HIG 审查清单，低优先登记，本轮不强行新增。
- 动画与定时器沿用现有路径，本令牌不新增任何逐帧动画或周期触发。
