# SELECT-UI.md — 选曲界面对齐规格（2026-10-25，2026-11-01 大修）

> 这份文档是「照着 pjsk 原作把选曲界面对齐」的**唯一依据**：原作实测数据、换算基准、
> 我们的现状、差异、可选方案、验收方法。
> 数据来自日服 7.1.0 解包（工具与产物路径见 [RE.md](RE.md)），不是目测。
>
> **⚠ 2026-11-01 更正**：下面第二、三节原来按「画布 1334×750、换算 ×1.44」写的，
> 那个基准是**错的**。原作 `CanvasScaler` 实测就是 **1920×1080**（见 §2），
> prefab 里的数字**本来就是 1920 画布的像素**，不需要任何换算。
> §3 表里「→ ×1.44」那一列、§4 表里「原作折算」那一列**全部作废**，以左列原值 +
> 新增的 §3.6（手机面板）为准。

## 0. 一句话结论

**零件之间的比例基本对，但整体小了一半左右，而且右半屏是空的**：
列表宽 450 vs 原作 912（**0.49×**）、行高 84 vs 144（0.58×）、等级球 48 vs 96（0.5×）、
通关指示 18 vs 38（0.47×）；手机面板 562×1056 vs 原作 754×1417（**0.745×**），
且原作的手机**左边缘只离列表 21px**，我们离了 728px。

> 2026-11-01 曾按方案 B 做到 1:1 并提交（`93f76b3`），**当天用户要求整体回滚**
> （只保留了"曲绘模糊用屏幕遮罩裁切"那一处）。那版的全部数值、以及"顶栏没地方放"
> 这个绕不开的坑，都留在 §6.5 —— 下次要再做，直接照抄，别重新推导。

版式上那句「原作详情在背景层 + 底部难度页签、我们右侧手机面板」的差异**不成立** ——
原作本来就有这台手机（`ScreenLayerFreeLiveCellPhone`），我们一直照它做的。

## 1. 原作是怎么搭起来的

选曲**不是一个 prefab**，是下面这组（全在 `Assets/Resources/screen/prefabs/`）：

| prefab | PathID | 职责 | 我们有吗 |
|---|---|---|---|
| `ScreenLayerMusicSelectBackground` | 651 | 背景层：`Background` 1820×980、`Difficulty` 难度色带、`UIPartsBlurMusicJacket` 虚化曲绘 | 用自己的背景图 |
| `ScreenLayerFreeLiveMusicSelect` | 702 | 列表层，94 个节点（单人自由演奏） | 有 |
| `ScreenLayerMultiLiveMusicSelect` | 668 | 多人版，同一套零件 | 有（派生态） |
| `ScreenLayerFreeLiveCellPhone` | **704** | **手机面板**：曲绘 + 曲名 + 难度 + 开始 + 评级，317 节点（§3.6） | **有**（就是我们的倾斜手机） |
| `MusicInfoView` | 1223 | 进 live 前的过渡详情（曲绘 400×400 + 标题/歌手/作曲/谱面作者），**不是**选曲界面那块 | 无 |
| `MusicSelectSingleListCell` | 1121 | 列表行（144 高） | 有（84 高） |
| `MusicSelectSimpleListCell` / `…GridCell` | 1122 / 1123 | 列表的另一套行 / 宫格单元 | 无（我们是同一套行） |
| `MusicSelectDifficultyButton` | 1126 | **宽屏版**的 5 个难度页签（120×124）；手机里用的是箭头 + 单块（§3.6） | 有（圆片，形态对，尺寸 0.63×） |
| `MusicSelectChangeViewButton` | 1130 | 列表 ↔ 宫格切换（200×72） | **无** |
| `MusicSelectUnitTab(List)` | 1117 / 1118 | 左侧组合页签（136 宽） | **无**（我们没有"组合"概念） |
| `MusicSelectSortDialog` / `FilterDialog` | 1731 / 1732 | 排序 / 筛选弹窗 | 有（下拉 + 胶囊） |

列表层内部的层级（实测）：

```
ScreenLayerFreeLiveMusicSelect
  ComponentRoot
    TournamentRoot            锦标赛开关（我们不需要）
    MusicSelectList
      Left                    → MusicSelectUnitTabList（136 宽，x=44）
      ComponentRoot
        UIPartsSearchField    760.8 × 72（图标 34 / 清除 44）
        MusicSelectGridView   1080 宽（宫格视图）
        ChangeViewButton      200 × 72
        NotFilterResult       912 × 0（"无结果"占位）
      MusicSelectListContent  912 宽（列表视图）
        MusicSelectListView → Viewport → Content（行依次排）
        GuideLine             4 高的分隔线
      TopRIght                415 × 56（排序下拉 280×56 + 筛选按钮 72×72）
```

## 2. 换算基准：原作就是 1920×1080（2026-11-01 实测，推翻了 1334×750）

**证据（一手，别再用推断）**：`CanvasRoot` prefab（PathID 426）根节点上挂着
`ScreenCanvasScaler`（MonoBehaviour，PathID 45），YAML 原文：

```yaml
m_UiScaleMode: 1                 # ScaleWithScreenSize
m_ReferenceResolution: {x: 1920, y: 1080}
m_ScreenMatchMode: 0             # MatchWidthOrHeight
m_MatchWidthOrHeight: 0          # 按宽度匹配（等比，无留边）
m_ReferencePixelsPerUnit: 1
```

三条互相印证的旁证：

1. `ScreenLayerMusicSelectBackground` 里的 `Background` sizeDelta 是 **1820×980**，
   但它的父节点 `GameObject` 是 **100×100** 的占位（anchor 铺满）→ 实际 **1920×1080**，
   正好满屏。`Difficulty` / `UIPartsBlurMusicJacket` 的 1820×4880 → **1920×4880**，色带铺满屏宽。
2. 列表 `MusicSelectListContent` 左边缘 **212**、宽 **912** → 右边缘 1124；
   手机 `CellPhone` 左边缘 **1144.85**。**间隙 21px**，两个块严丝合缝排在一起。
   按 1334 算的话两者会重叠 262px，不可能。
3. 按 1920 算，列表 912 + 手机 754 = 1666 < 1920，右侧还留 21 边距，版式自洽。

**为什么之前会错**：`bg1` / `bg2` 两张 sprite 资产尺寸是 1334×750，被当成了画布。
那是**贴图分辨率**，不是显示尺寸 —— 它们被拉大到 1920×1080 铺满（×1.44 放大）。
`SELECT-UI.md` 早先的「×1.44」就是从这个误会来的，连带 §3/§4 的折算列一起作废。

**对我们的意义**：项目自己的虚拟布局基准也是 1920×1080（`SongSelect.cpp` 的
`kBase = h/1080`，1080p 窗口下 `k = 1`），**prefab 数值可以直接搬，一比一，不用换算。**

**可信度说明（没变）**

| 数据 | 可信度 | 原因 |
|---|---|---|
| 尺寸（width/height） | ✅ 高 | 美术在 prefab 里摆的就是最终尺寸 |
| 间距、内部偏移 | ✅ 高 | 行/页签内的相对位置是静态的 |
| 层级（谁是谁的子节点） | ✅ 高 | RectTransform 的 `m_Father` |
| 静态容器的 `anchoredPosition` | ✅ 较高 | 手机层这类"摆好就不动"的容器可信（§3.6 用它算位置） |
| 内容文本的 `anchoredPosition` | ⚠️ 低 | 曲名/歌手/难度这些是**代码运行时排版**，prefab 值是编辑器占位 |
| 字号 | ⚠️ 未取到 | 文本组件的 TMP 字段没导出，只能按矩形高度估 |

## 3. 原作实测尺寸（**左列就是 1920 画布的实际像素，直接用**）

> 下表「→ ×1.44」那一列是旧的错误换算，**作废**，留着只为对照历史。
> 我们的 1080p 窗口下 `k = 1`，所以左列的数字可以直接写进 `SongSelect.cpp`。

### 3.1 列表行 `MusicSelectSingleListCell`：912 × 144

| 元素 | 原作 | → ×1.44 | 备注 |
|---|---|---|---|
| 行 | 912 × 144 | 1313 × **207** | 锚点在左上，行高固定 |
| 等级球 `PlayLv` | 96 × 96，x=64 | 138，x=92 | 居中放定数 |
| 曲绘缩略 `Left/JacketThumbnail` | 96 × 96，x=176 | 138，x=253 | 96 高 = 行高的 2/3 |
| 标题 `Title` | 617 × 56，x≈238 | 888 × 81 | |
| 作曲 `Creator` | 617 × 50，y=-95 | 888 × 72 | 在标题下方 |
| 歌手 `Vocal` | 617 × 50，y=-135 | 888 × 72 | 最下面一行 |
| 5 个通关指示 `ClearStatus` | 230 × 39，格子 38×38，间距 39 | 331，格子 **55**，间距 56 | **按难度横向并排**，位于行左下 |
| 合作曲缎带 `UIPartsMusicCollaborationRibbon` | 856 × 40 | 1233 × 58 | 我们没有 |

要点：**等级球和曲绘一样大（96）**，都是行高的 2/3；5 个指示是 38 的方块横排，
不是文字下的小点。

### 3.2 难度页签 `MusicSelectDifficultyButton`：根 740 × 740

| | 原作 | → ×1.44 |
|---|---|---|
| 单个页签 | 120 × 124（Master/Normal 宽 126） | **173 × 178** |
| y | 74 | 107 |
| x | 95 / 235 / 374 / 514 / 652 | 137 / 338 / 538 / 740 / 939 |
| 间距 | 139.5 | **201**（页签 173 + gap 28） |
| 内部 | `Cover` 同尺寸 + `XxxText` 32 高 + `XxxSelect` 选中态 + `Lock` 44×51 | 文字居中偏上 y=+3 |

### 3.3 顶部零件

| 元素 | 原作 | → ×1.44 |
|---|---|---|
| 搜索框 `UIPartsSearchField` | 760.8 × 72 | 1095 × **104** |
| 搜索图标 / 清除按钮 | 34 / 44 | 49 / 63 |
| 排序下拉 `UIPartsDropdown` | 280 × 56 | 403 × 81 |
| 排序下拉弹层 `Template` | 高 300，行 `Item` 128×64 | 高 432，行 184×92 |
| 筛选按钮 `FilterButton` | 72 × 72 | 104 × 104 |
| 列表/宫格切换 | 200 × 72 | 288 × 104 |
| 左侧组合页签条 | 136 宽，x=44 | 196 宽，x=63 |
| 引导线 `GuideLine` | 912 × 4（左段 848 右段 865） | 1313 × 6 |

### 3.4 详情面板 `MusicInfoView`

| 元素 | 原作 | → ×1.44 |
|---|---|---|
| 曲绘 `Jacket` | 400 × 400 | **576 × 576** |
| 难度角标 `DifficultyJacket` | 400 × 400（和曲绘同框） | 576 |
| 角标容器 `DiffParent` / 图标 | 100 × 42 / 42 × 42 | 144 × 60 / 60 |
| 标题 `Title` | 1240 × 40（在曲绘右侧） | 1786 × 58 |
| 歌手 `Singer` / 作曲 `Creator` | 1240 × 28 | 1786 × 40 |
| 谱面 `ScoreTitle` / `ScoreCreator` | 1240 × 40 / 1240 × 28 | 同上 |
| 分隔线 `Line` | 1274 × 2 | 1834 × 3 |

（1240 宽是"跨面板"的文本宽度，不是面板自身宽度 —— 别拿它当面板尺寸。）

### 3.5 背景层

`Background` sizeDelta 1820×980，父占位 100×100 → **实际 1920×1080 满屏**；
`UpperDot` 1820×138 → 1920×138；`Difficulty` / `UIPartsBlurMusicJacket` 1820×4880 → **1920×4880**
（难度色带 / 虚化曲绘，竖向拼接滚动）。
（旧文档写的「四周各留 50」是错觉 —— 那 100 是父节点的占位尺寸，不是边距。）

### 3.6 手机面板 `ScreenLayerFreeLiveCellPhone`（PathID 704，2026-11-01 实测）

> **2026-11-22 补全**：下面只有矩形。每个零件的**贴图名 / 颜色 / 字号**、
> 以及"哪些是我们手画、应该换成官方素材"都搬到了
> [`SELECT-CELLPHONE.md`](SELECT-CELLPHONE.md)（含 `phone_style.tsv` 的 260 条组件样式）。
> 改手机面板的观感前先看那篇。

这就是我们那个「倾斜手机」的祖宗，**原作确实有这台手机**，不是我们发明的。
它就是 `img_smartphone.png` 的出处：贴图 1034×1942，RectTransform 754.3×1416.7，
缩放 **0.7295**（1034/754.3 与 1942/1416.7 都是这个数，所以我们的 `phoneAspect` 是对的）。

**容器本身（铁数字，静态摆放，可信）**

| | 值 | 说明 |
|---|---|---|
| 尺寸 | **754.3 × 1416.7** | 占屏宽 39.3%、屏高 **131.2%** |
| `anchoredPosition` | **(562, -202)** | 相对**屏幕中心**，Unity y 向上 |
| pivot / anchor | (0.5,0.5) / (0.5,0.5) | 中心对齐 |
| 旋转 | **四元数 `z=−0.026176924, w=0.99965733` → `2·atan2(z,w) = −3.00°`** | Unity 逆时针为正，负号 = 顺时针 = **右端压低（向右倾）**。⚠ `m_LocalEulerAnglesHint.z = +2.9999971` 是过时缓存、与四元数矛盾，**别抄它**（早期版本抄了，方向整整反了一轮）。我们代码 `kTiltDeg = +3`（屏幕 y 向下） |
| `m_LocalScale` | 1 | 没有额外缩放 |

换成我们的坐标（1920×1080、y 向下）：

```
中心      (1522.0,  742.0)          # 屏幕中心 (960,540) + (562, +202)
外框      x 1144.8 .. 1899.2        # 右边缘离屏幕右边界 20.8
          y   33.6 .. 1450.3        # 顶端离屏幕顶 33.6，底部切掉 370.4
可见比例  宽 100% / 高 74%（1046.4 / 1416.7）
```

**关键结论（对着用户那个疑问）**：原作的手机**不是**"只露一半"——
宽度方向是全露的（右边缘 1899 < 1920），只是**底部被切掉 26%**，
顶端只留 33.6 的空隙。真正"露一半"的感觉来自它的**尺寸**：手机比屏幕还高 31%，
所以只有上半截和中间一截出现在画面里。
我们现在是 562×1056、顶端留 90、底切 66 → **又小又摆得太靠右**，
所以看起来"整个都在屏里"。

**手机内部零件（尺寸可信，位置多为运行时排版，只当参考）**

| 元素 | 尺寸 | 备注 |
|---|---|---|
| 屏内容宽 | **700** | `JacketContent` sizeDelta x = -54.2（负值 = 左右各内缩 27.15），边框占 3.6%/边 |
| 曲绘 `Jacket` | **376 × 376** | 占屏宽 53.7%；水平居中（中心 x 偏 -2.6），上边缘距手机顶 **229** |
| 曲绘遮罩 `JacketMask` | 700 × 700 | 圆角裁切框，比曲绘大一圈。**它只裁虚化拖尾**：清晰曲绘 `Jacket(299)` 是它的兄弟，方角、无描边（只有 `JacketEdgeTransparency` 的 ~1.9px 边缘渐隐）。详见 [SELECT-CELLPHONE.md](SELECT-CELLPHONE.md) §7.1 |
| 曲名 `MusicTitle` | **440.2 × 50** | 文本块左边缘 = 手机内 x -295.4（左边距 81.6），右侧留白给评级 |
| 歌手 `ArtistName` / 作曲 `VocalName` | 440.2 × 28 | 同上，行距 44 / 37（占位值） |
| 难度圆 | **5 × 96** | 容器 `Difficulty` 576 × 133.4，`Easy/Normal/Hard/Expert/Master` 全是 96 方块、`pos (0,0)`（**位置由代码排**，5 个塞进 576 → 步距约 120）；选中态 `Selected` 136、`Cover` 112、`Lock` 40×46 |
| 难度左右箭头 | 40 × 48 | 在难度条两端（±318），不在我们现在的方案里 |
| 开始按钮 `PositiveButton` | **258 × 96** | `NegativeButton` 同尺寸（换歌手/其他） |
| 底部按钮条 | 702 × 100，按钮 **80×80** | 设置 / 随机 / 切换歌手三个 80 方块（`Cover` 68、`ShuffleButton` 图标 60×52 且按钮 `scale 1.2` → 画 72×62.4）；**选曲屏上设置钮被 `SetActive(false)`，剩下两颗居中成一对（281.45 / 469.45）**，见 [SELECT-CELLPHONE.md](SELECT-CELLPHONE.md) §7.3 |
| 评级 `RankBase` | **112 × 112** | 右侧，徽章 `UIPartsHighScoreBadge` 216.2 × 88 |
| 定数标签 `UIPartsMusicDifficultyLabelWithIcon` | 144 × 40 | 图标 32，文字 74.5×24 |
| 谱面标签 `CustomMusicScoreLabel` | 520 × 32 | 图标 32 |

> 位置（`pos`）里唯一能信的是**尺寸和左对齐边距**：曲名/歌手那块在 prefab 里
> y 方向和曲绘是重叠的（194.5 vs 曲绘 103~479），明显是编辑器占位，
> 真值是代码排的。别照着 y 抄。

**原作的坐标里还有一处诡异**：定数标签 `pos.y = +747.4`，比手机上边缘（+708.35）还高 39 ——
平时应该是隐藏/被 `cellphone_mask` 裁掉的，只在某些形态下才露。别为它调整布局。

## 4. 我们现在的数值（`game/SongSelect.cpp`）

> 「原作」列是 §3 的**原值**（1920 画布），不需要再乘任何系数。
> 比例 = 我们 / 原作。1080p 窗口、UI 缩放 1.0 时 `k = 1`。
> **这张表就是现状** —— 2026-11-01 试过全部换成原作原值，已回滚（见 §6.5）。

| 项目 | 现值 | 位置 | 原作 | 比例 |
|---|---|---|---|---|
| 列表起点 x | 150 | `:2896 listX` | 212 | — |
| 列表宽 | 450 | `:2898 listW` | **912** | **0.49×** |
| 搜索框高 | 33 | `:2912 searchH`（`headerRowH` 同值 `:3072`） | 72 | 0.46× |
| 紧凑行高 | 84 | `:3237 compactH` | **144** | **0.58×** |
| 选中卡高 | 128 | `:3238 cardH` | （原作只有一套 144 的行，选中是另一层高亮） | — |
| 行内等级球 | 直径 48（cx=p0.x+30, r=24） | `:3791` | 96 | 0.50× |
| 行内曲绘 | 60（x=p0.x+62） | `:3794` | 96 | 0.63× |
| 行内标题 | 字号 20，起点 x=p0.x+136 | `:3800` | 617×56 → 大概 32 号 | — |
| 行内通关指示 | 18 方格 ×5（`indicate_back_new` 38px 图缩到 18） | `:3803` | 38 方格 ×5 | 0.47× |
| 选中卡：等级标签 | tagW 62（ch 48/128）、圆 r=27 | `:3720-3755` | — | — |
| 难度选择 | 圆片直径 60、间距 9（步距 69） | `:4209 dcD` / `:4210 dcGap` | **96、步距 115.2** | 0.63× / 0.60× |
| 确定按钮 | 高 56、宽 = 面板 58% | `:4276 okW/okH` | 258 × 96 | 0.58× 高 |
| **右侧手机面板** | **562 × 1056**，中心 **(1609, 618)** | `:4203-4214 phoneAspect/phoneH/phoneX/phoneY` | **754.3 × 1416.7**，中心 **(1522, 742)** | **0.745×** |
| 手机倾斜 | **+5°（顺时针，左端上翘）** | `:4223 kTiltDeg` | **3° 逆时针（右端上翘）** | **方向反了** |
| 手机可见 | 顶留 90、底切 66、右侧留 30 | 同上 | 顶留 33.6、底切 370.4、右侧留 20.8 | — |

现有结构（要改之前先记住）：

- 左侧列表 = 搜索框（33 高）+ 排序/分组胶囊 + 滚动行（84 / 选中 128）。
- 右侧 = **倾斜 +5° 的"手机面板"**：曲绘、标题、难度圆片、确定按钮全在里面，
  顶点统一绕手机中心旋转（见 [design-notes/songselect-scroll.md](design-notes/songselect-scroll.md)）。
- 行内 5 个指示是 `indicate_back_new.png`（38×38 原图）缩到 18 贴，
  上面再叠 `clear_indicate.png`（金）/ `fullcombo_indicate.png`（粉）。

## 5. 差异清单

| # | 差异 | 影响 | 处理 |
|---|---|---|---|
| 1 | 行/零件整体 0.49~0.63× | 观感"小一号"，字挤、指示看不清 | 方案 A/B |
| 2 | 列表占屏宽 23% vs 原作 47.5% | 手机和列表之间空 728px（原作只空 21px） | 方案 B 才根治 |
| 3 | 通关指示挤在文字下（18px） | 原作是 38px 方块横排在行左下 | 顺带改布局 |
| 4 | 难度选择是"圆片 + 下方文字" | 原作手机里就是 96 的圆片（跟我们的形态一致，只是我们 60） | 放大即可 |
| 5 | 无合作曲缎带 | 合作曲看不出来 | C |
| 6 | 无难度角标叠曲绘 | 原作曲绘上压难度图标 | C |
| 7 | 无左侧组合页签 / 宫格视图 / 筛选弹窗 | 功能差异（我们没有组合概念） | 不做（说明理由即可） |
| 8 | 背景是静态图，不是"虚化曲绘 + 难度色带" | 原作选中歌时背景会变 | C（`UIPartsBlurMusicJacket` 用现有 GL 就能做） |
| 9 | **手机面板 0.745×、倾斜方向反了、底部切得太少** | 手机"整个都在屏里"，和原作不像 | **方案 A0（见 §6.0）** |

## 6. 方案

### A0. 只把手机摆回原作的位置和大小（最小改动，10 行以内）

`SongSelect.cpp:4203-4223` 三个数 + 倾斜方向：

| 变量 | 现值 | 改成 | 依据 |
|---|---|---|---|
| `phoneH` | `(h - 24*kBase) * scale` | **`h * 1.3118f * scale`** | 1416.7 / 1080 |
| `phoneX` | `w - phoneW - 30*k` | **`w - phoneW - 20.8f * k`** | 右边缘 1899.15 |
| `phoneY` | `(h - phoneH)*0.5 + 78*k` | **`33.6f * k`** | 上边缘 33.65 |
| `kTiltDeg` | `+5.0f`（顺时针） | **`-3.0f`**（y-down 里取负 = 逆时针，右端上翘） | `m_LocalEulerAnglesHint.z = 3` |
| 内部布局 | `scrX0/scrY0` 等按 phoneW/H 的百分比 | 曲绘 `jw = phoneW * 0.4987`（= 376/754.3）、难度圆 `phoneW * 0.1273`（= 96/754.3） | §3.6 |

**注意副作用**：手机放大到 754 宽后，左边缘到 1145，而我们列表右边缘只有 600 ——
中间会空出 **545px** 的空白（原作只有 21px）。所以 A0 单独做会显得很怪，
**它必须和 A 或 B 一起做**。

### A. 等比放大列表（和 A0 配套，半天级）

目标是让"列表宽 : 手机宽"这个比例对上，同时所有零件统一放大到 0.75×：

| 项目 | 现值 | A1（0.75×，配 A0） | 原作 |
|---|---|---|---|
| 列表宽 | 450 | **684** | 912 |
| 紧凑行高 | 84 | **108** | 144 |
| 曲绘 | 60 | **72** | 96 |
| 等级球 | 48 | **72** | 96 |
| 通关指示 | 18 | **28** | 38 |
| 行内标题 | 20 | **24** | ~32 |
| 搜索框高 | 33 | **54** | 72 |
| 选中卡高 | 128 | 160 | （原作 144 + 高亮层） |
| 难度圆 | 60 | **72**（步距 90） | 96（步距 ~120） |

A1 的判据：改完填进 §4，**每一项 / 原作都落在 0.72~0.78**，且手机也是 0.745 —— 全部对齐。
不追求 1.0，因为列表在我们的版式里是侧栏（原作是等宽两块）。

### B. 照抄原作数值（1:1）—— **2026-11-01 试做过并回滚，数值见 §6.5**

- 列表左边缘 **212**、宽 **912**、行高 **144**（`MusicSelectListContent` 原值）；
- 搜索框 **760.8 × 72** @ (196, -28)，排序下拉 280×56 + 筛选 72×72 @ 右上；
- 手机 **754.3 × 1416.7** @ 中心 (1522, 742)、3° 逆时针（§3.6）；
- 难度圆 96、步距 115.2，开始按钮 258×96，曲绘 376。

**代价**：改完就是原作的样子，我们现在那套"手机贴右、列表留白"的观感会消失；
`tiltedItemPos()` / 命中框、试听按钮落点都要跟着重算。
**建议**：先 A0 + A1 看效果，B 由用户拍板。

### 6.5 试做记录（方案 B，2026-11-01 —— **已回滚**）

当天做完整套改动（commit `93f76b3`）并截图验过，用户看完要求回滚。
**代码回到改动前，只留下遮罩那处修复。** 这张表是当时的改法，下次要再做直接照抄：

| 项 | 旧 | 新 |
|---|---|---|
| `listX` / `listW` | 150 / 450 | **212 / 912** |
| `pitch` / `compactH` / `cardH` | 104 / 84 / 128 | **152 / 144 / 208** |
| `searchW` / `searchH` | 450 / 33 | **760.8 / 72**（字号 17→26） |
| 行内等级球 | r24 @ x+30 | **r48 @ x+112** |
| 行内曲绘 | 60 @ x+62 | **96 @ x+176** |
| 行内标题 / 通关指示 | 20 号 / 18 方块 | **36 号 / 38 方块步距 39** |
| 选中卡 | tagW62 / 圆 r27 / 文字 x+96 | **tagW96 / r48 / x+168** |
| 分组标题 | 22 号 | **34 号** |
| `phoneH` / 位置 | `h-24` / 右下角 30k | **1416.7k / 中心 (w/2+562k, h/2+202k)** |
| 倾斜 | +5°（顺时针） | **-3°（逆时针，右端上翘）** |
| 手机曲绘 | `sw*0.62` | **376/754.3**，距手机顶 229 |
| 难度圆 | 60 / 间距 9 | **96 / 步距 120** |
| 确定按钮 | 高 56、宽 58% 面板 | **258×96** |
| 底部两圆 | 64 | **96** |
| 模糊层 | 1.05×phoneW 正方形 | **700×574 盒 + `mask_smartphone` 遮罩** |

**顶栏那块绕不开（下次要重排这是第一道关）**：手机从 x 1145 开始，搜索框（196..957）
右边只剩 188px，原来那条「下拉×2 + 四个按钮」的横排会**整个压在手机下面**（第一版截图里
直接看不见）。当时的解法是整条搬到**左侧竖列** `x 44 / 宽 160`，正好是原作的
`MusicSelectUnitTabList` 位置 —— 原作那儿是"组合页签"，我们没有组合概念。
等级 chip 落在搜索框和手机之间的窄条里。这套解法本身是可行的，回滚是因为用户不喜欢整体观感。

**曲绘模糊的溢出（用户报的 bug）—— 这处改动保留了下来**：原实现是一个 1.05×phoneW 的
正方形 quad，`AddImageRounded` 的圆角挡不住手机边框和刘海。现在：
1. `blurredJacketTex()` 多收四个参数（quad 在手机内的归一化矩形），生成纹理时
   先做 24×24 的模糊，再**双线性放大到 96×96**，同时逐像素采样
   `assets/select/mask_smartphone.png` 的 alpha 相乘 —— 刘海和圆角就切出来了。
   24×24 直接乘遮罩不行：刘海只有 3 个 texel，边缘全是锯齿。
2. 归一化的基准是**屏幕矩形**（`scrX0..scrX1 / scrY0..scrY1`），不是整块手机 ——
   按整块手机映射时裁切线落在边框内侧，模糊还是会糊到顶边。
3. **遮罩的刘海要填平**：`img_smartphone.png` 自己的顶部就有一条刘海凹槽，
   再叠一个带刘海的遮罩会在顶上挖出个悬空缺口（2026-11-01 截图里就是这样）。
   现在 `assets/select/mask_smartphone.png` 是"填平刘海 + 顶部 5% 渐隐"的版本，
   由 `Drafts/mask_smartphone.webp` 生成。
4. quad 仍是 1.05×phoneW 的正方形（1:1 那版的 700×574 也回滚了），
   只是被遮罩裁在屏幕里；不透明度 235 → **190**（用户要"更透"）。
   要再收窄就改 `bleedW`。

**故意没做**：列表滚动模型仍是"居中 + 无限循环"（原作是顶部对齐的普通 Viewport，
选中行位置固定），所以向上滚时顶部会露出半截行；宫格视图 / 左侧组合页签 / 筛选弹窗
仍然没有（功能差异，不是几何差异）。

### C. 补零件（可随时插入，风险低，全部照着 prefab 原值做）

1. **通关指示重排**：5 个 38 方块横排在行左下、间距 39（现在挤在标题下 18px）。
2. **难度角标叠曲绘**：`DifficultyJacket` 与曲绘同框（400×400），角标容器 100×42 + 图标 42。
3. **合作曲缎带**：`UIPartsMusicCollaborationRibbon` 856×40，横在行顶（数据：`charts/<id>.json` 里加个 flag 即可）。
4. **背景虚化曲绘 + 难度色带**：拿当前选中曲的 cover 做模糊 → 现有 GL 就能画。
5. **未解锁锁图标**：44×51（原作 `Lock`）。

## 7. 验收方法

1. **数值对照**（首选，客观）：把 §4 的表填成"我们 / 原作 = 比例"，逐项检查是否同档
   （1120-11-01 之后不再有"折算"这一步，原作列就是最终值）。
2. **几何对位图**：`python .workbuddy/tools/select_phone_overlay.py build/select_phone_overlay.png`
   —— 在 1920×1080 上叠加画出原作手机和我们的手机（含旋转、列表块），
   一眼能看出大小/位置差多少。改完重跑一次就是回归验证。
3. **无头截图**：`bash .workbuddy/tools/shot.sh shots/select_v2.png --no-party`
   （不给 `--sus` 时 uiClock≈1.2s 自动抓选曲界面；`shot.sh` 会自动重试白屏帧）。
   建议同时抓一张窄窗口（`--width 1280 --height 720`）确认缩放没塌。
4. **人工确认**（需要用户）：滚动时行高动画、文字是否被切、难度页签点击热区。
   这几样我这边点不动，只能靠他。

## 8. 未确认项

- [x] ~~**CanvasScaler 参考分辨率**~~ → **2026-11-01 已确认：1920×1080**（§2，别再折算）。
- [ ] **字号**：列表行 `TitleText` / `Creator` 的 TMP 组件没导出 `m_fontSize`，
      要换 AssetStudio 或直接读 TMP 组件的 YAML 才能拿到。
- [x] ~~**选中行怎么放大**~~ → **2026-11-21 已确认**：自由演奏列表实际用的是
      `MusicSelectListCell`（prefab **1129**，895×144），选中时 `RectTransform.sizeDelta`
      从 144 补到 **230**（`highlightSizeX/Y = 895/230`），不是 `MusicSelectSingleListCell`
      （1121，912×144 / 232，另一套未用于这条列表的 prefab）。背景是 `Highlight` 节点的一张
      `bg_base_r20_wh` 九宫格图，白色 **60%**、圆角 **20px**、**没有描边**；`Neutral` 行没有
      底色，只有 `UnderLine` 856.64×4 / 白 20%。展开是 **0.1s、Ease.Linear、无延迟** 的
      DOTween，没有回弹。详见 §12。
- [ ] 难度页签的**选中/未选中**底色（`XxxSelect` 的 sprite 与颜色）。
- [ ] **手机面板的运行时位置**：§3.6 的位置来自 prefab 静态值（`CellPhone` 的 anchor/pivot
      都是中心、scale 1，看起来就是最终摆放）。但选曲界面有入场动画，
      需要一张实机截图核对"顶端留 33.6"是否成立。

## 9. 数据与工具

- 原始测量：`D:\Tools\rea\work\jp\ms_freelive.{json,txt}`（列表层）、`ms_info.*`（详情）、
  `ms_row.*`（行）、`ms_diffbtn.*`（难度页签）、`ms_bg.*`（背景层）、
  **`ms_phone.*`（手机面板，317 节点）**、`ms_canvasroot.*`（UI 根，CanvasScaler）。
- 精灵尺寸总表：`D:\Tools\rea\work\jp\sprite-geometry.csv`（2807 个 sprite 的 w/h/pivot）。
- 提取脚本：`D:\Tools\rea\work\jp\ms_geom.py <prefabPathId> [输出前缀]`（走 AssetRipper 本地 API）。
- 按名字找 prefab：`python arip_search.py <关键词> PrefabHierarchyObject`
  （只列 `PrefabHierarchyObject`，那才是真 prefab —— 同名的 `PrefabInstance` / `GameObject` 会混进来）。
- 读组件字段（CanvasScaler 就是这么拿到的）：先 `/Assets/View` 找到 GO 的 `Components[]` PathID，
  再 `/Assets/Yaml?Path=...` 取原文。
- 对位图脚本：`.workbuddy/tools/select_phone_overlay.py`（本项目内，改了布局重跑它就能对比）。
- 逆向全过程与工具链：[RE.md](RE.md)；本轮工作日志：`.workbuddy/memory/2026-11-01.md`。

## 10. 下次开工接上（新 session 从这看）

读三份就够：本文件 → [design-notes/songselect-scroll.md](design-notes/songselect-scroll.md)（现有视觉规则）→ `RE.md`（要重新取数据时才看）。

**先确认环境**（AssetRipper 不会自己常驻，必须用后台任务起，否则进程随命令结束被带走）：

```bash
# 需要重新读 prefab 时才用；只是改代码不需要
/d/Tools/rea/work/tools/arip/app/AssetRipper.GUI.Free.exe --headless --port 17654   # run_in_background
curl --noproxy '*' -X POST "http://127.0.0.1:17654/LoadFolder" --data-urlencode "path=D:/Tools/rea/work/jp/GameData"
# 加载约 2 分钟，302 只代表受理；用 Search/View 能不能查到来判断就绪
cd /d/Tools/rea/work/jp && python arip_search.py "MusicSelect" PrefabHierarchyObject
```

**开工顺序建议**：

1. 用户在 §6 里挑 A0 / A0+A1 / B —— **这一步必须先等他拍板**，A0 单独做会让手机和列表之间空 545px。
2. 按选定的方案改 `game/SongSelect.cpp`：手机那几个数在 `:4203-4223`，
   列表/行在 `:2896`（listX/listW）、`:3237`（compactH）、`:3791`（等级球）附近。
   **行高/曲绘/等级球/指示/搜索框/listW 要一起改**，只改一个比例会歪。
3. `bash build.sh`（必须 0 警告）→ `bash .workbuddy/tools/shot.sh shots/select_a1.png --no-party`。
4. 把结果图和老图并排给用户看，让他判"够不够大"——这一步只能靠他的眼睛。
5. 通过就 commit；不通过就只调 `compactH` 与 `listW` 两个数（其余按比例跟随）。

**别做的事**：不要在没有用户确认的情况下动方案 B（照抄版式）——那会把倾斜手机面板这套
现有设计整个推翻，属于产品决策。

## 11. 相关但独立的一摊事

触摸特效（`game/TapEffect.*`）同样是照原作粒子系统还原的，但**已经做完并提交**，
参数与坑记在 [design-notes/touches-effect.md](design-notes/touches-effect.md)；原理和取数方法见 [RE.md](RE.md) §4.3。

## 12. 2026-11-21 复核：选中卡 / 切换歌手 / 确认动画

这一节是这轮逆向的实测结论，数据来自 prefab 1129 / 1960 / 1961 / 2279 的
`arip_dump` 与 `AnimationClip`，不是截图目测。

### 12.1 选中卡的 border / 圆角 / 展开曲线

- **实际使用**：自由演奏列表的 `listViewItemPrefab` 是 `MusicSelectListCell`
  （prefab **1129**，根 **895×144**）。`MusicSelectListView.highlightListViewItem`
  的类型也是这个类；`MusicSelectSingleListCell`（1121）是另一套单列 prefab
  （912×144，`highlightSizeX/Y = 912/232`），**不是这条列表的选中卡**。
- **选中尺寸**：`highlightSizeX = 895`、`highlightSizeY = 230`。列表在选中时把
  `RectTransform.sizeDelta` 从 `144` 补到 `230`，宽度不变。
- **背景**：`MusicSelectListCell/Base/Highlight` 是一张 Image，sprite 为
  **`bg_base_r20_wh`**（50×50，九宫格 border 24，圆角 **20px**），`m_Type: 1`
  （Sliced），颜色 **白色 60%**（`m_Color.a = 0.6`）。**没有 Outline / 第二条
  Image / 描边框**；`Neutral` 行没有底色，只有 `UnderLine` 856.64×4，
  `base_wh`、白色 20%。
- **展开曲线**：`MusicSelectListView.HIGHLIGHT_TWEEN_SEC = 0.1`、
  `HIGHLIGHT_TWEEN_DELAY_SEC = 0`；代码用 `DOTween.To(..., duration = 0.1f)`，
  `SetDelay(0)`、`SetEase(1)`，而 `DG.Tweening.Ease.Linear = 1`。也就是说
  **0.1 s 线性、无回弹、无 Overshoot**；每一帧的 setter 调
  `UpdateHighlightTween` 重排其余行，不是指数逼近。
- 我们原来的 `AddRect` 白色描边、`radius 10`、`a=190`、`1-exp(-dt*16)` 都不对；
  2026-11-21 已改成“无描边 / 半径按 20/144 缩放 / 白色 153 / 0.1s 线性”。

### 12.2 切换歌手面板（`ChangeVocalSubWindowDialog`）

- prefab **1960** `ChangeVocalSubWindowDialog`：`RightSubWindowComponent` 从右侧
  滑入；`Bg` **956 宽、整窗高**，`bg_base_wh`，颜色 **#444466 / 80%**（深蓝）。
- 全屏 `CloseArea` 下还有一层 `Cover`：**#000022 / 50%**，所以打开时背景整体压暗
  一半；关闭按钮 44×44，位于右上 `(-18.1, -18.5)`，`btn_close_wh`。
- `ListView` 左右各内缩 64（956 − 128 = **828**），行 prefab `ChangeVocalCell`
  （1961）**828×164**。
- 每行就是一张 **`bg_base_r20_wh` 卡片**：颜色 **#DFDFEB（223,223,235）不透明**，
  圆角 **20px**，**没有描边**。左侧单选：
  `UIPartsRadioToggle` 72×72（左边距 16），白色圆 `btn_circle_h56_wh`，选中时叠
  `icon_radio_gn` 36×36 薄荷勾；未选中只有白盘。
- 文本从卡片左缘 +102 起：`VocalName` 36px、颜色 #555577；`VocalMember` 32px、
  颜色 #444466；两行 `Vo. …`（换行后第二行缩进）。`MusicShopDetailVersionInfoCell`
  负责这块，行内 `VocalName` 700×36 @ (5,-40)、`VocalMember` 705×80 @ (7,-107)
  （相对 `CellRoot` 990 宽）。
- 锁定态：整卡盖 `#000022` 50%，锁图标 80×92（`icon_lock_wh`），上面还有
  `UIPartsReleaseConditionsBalloon` 592×96、文字 28px 的解锁条件气泡。
- **prefab 里没有标题文本**（`header: null`），也没有卡片描边；它是一块纯色
  `Bg` + 828 宽的卡片列表。
- **2026-11-21 已按上面 1:1 落地**：`SongSelect.cpp` 的切换歌手面板改成
  956 宽、整窗高、#444466/80%，全屏 #000022/50% 压暗；列表 828 宽、行 164 高、
  `#DFDFEB`/圆角 20/无描边；单选 72、勾 36、文字 36/32；去掉了原来的标题行。
  资源 `icon_radio_gn.png` / `btn_close_wh.png` 已进 `assets/select/`。
- **2026-11-25 修**：面板改成**独立顶层窗口**（`drawSingerPanel`，在选曲窗口
  `End()` 之后），因为列表是 ImGui 子窗口、会在父窗口之后合成——旧实现里面板
  右缘会被列表的 2D/原曲徽章和选中行高亮盖住，关闭 X 也被顶栏菜单钮抢 hover。
  最终确认页复用同一个函数（不再用 toast 循环音源）。

### 12.3 选取确认动画（`SoloLiveTransitionEffectContent`）

- prefab **2279**，挂在 `ScreenLayerFreeLiveCellPhone` 的
  `transitionEffectContent` 上；三套 Animator：
  - `tapEffect` = `fx_live_transition_v2_02` / `anim_transition_v2_02`：
    **0.4167 s**（25 帧 @60）。`light` 的 `m_Color.a` 从 0 升到 1；`flare`、
    `back_light`、`tri_02` 在 0.0167 s 激活，`flare_white` 在 0.333 s 激活。
  - `buttonEfect` = `fx_live_transition_botton_v2_01` /
    `clip_transition_botton_v2_01`：**0.0167 s（1 帧）**，只把
    `botton_light_01/02`、`line_circle` 打开。
  - `startEffect` = `fx_live_transition_v2_01` / `anim_transition_v2_01`：
    clip 长 **4 s**；`botton_light`、`tri_botton`、`line_circle` 在 0.0167 s 激活，
    `circle` 在 0.25 s 激活。`PlayStartEffect` 在 `Animator.Play(0)` 之后
    `UniTask.Delay(TimeSpan.FromSeconds(2.0))`，也就是代码只等 **2.0 s** 就继续。
- 这些 RawImage 都挂在手机内部：`cellphone_mask` **1016.9×2221.7**、
  `light` **1532.3×2357.2**；效果被 `cellphone_mask` 裁成手机屏幕形状，
  **不是从按钮中心铺满全屏的白色圆**。`PlayButtonEffect()` 只负责把
  `buttonEfect` 打开，`PlayTapEffect()` 先 `StopAllEffect()` 再播 `tapEffect`。
- 我们的 `DecideBurst` 2026-11-21 已换成原贴图 + 真实 0.4167s tap / 2.0s start
  包络，并把 `light` 画在手机屏幕矩形里（不再整张 `tex_transition_02` 铺屏）；
  但最终 1:1 仍要等 §13 的最终确认页把手机遮罩层接上，当前是从 `确定` 直接起
  加载遮罩，所以只能看到前 0.4167s。

### 12.4 手机难度按钮 / 背景漂浮物

- 原作的手机难度条是 `DifficultySelectContent`（prefab 2289），不是宽屏的
  `MusicSelectDifficultyButton`（1126）：
  - 5 个 96×96 的槽位，间距 24（整行 576）；
  - 未选中圆盘 `btn_difficulty_<name>_off` 112×112；
  - **选中圆盘是实心填充的 `btn_difficulty_<name>_on` 112×112**（不是只加一圈描边），
    后面再叠 `eff_btn_difficulty_selected_wh` 136×136 白色光晕；
  - 等级数字 46px，难度名 24px（选中时名字变深色 `#444466`）；
  - 左右箭头 40×48，位置 ±318，图 `btn_arrow_triangle_gr`（hover 用
    `eff_arrow_triangle_pk`）；未解锁/无谱面用 40×46 `icon_lock_wh` + 暗罩。
    **2026-11-21 用户确认：左右箭头是给 APPEND 切换用的，我们没有 APPEND 支持，
    已从手机面板删除，不做“点了换难度”的假按钮。**
  - 2026-11-21 已把 `SongSelect.cpp` 的手机难度行改成这套（按手机宽度
    `phoneW/754.3` 缩放；当前 1080p 下约 71px 圆盘 / 429px 行宽）。
- 原作选曲背景只有 `ScreenLayerMusicSelectBackground`（prefab 651）：
  `Background` + `Difficulty` 色带 + `UpperDot`（`ptn_dot_LL_wh`，138 高、白 50%）
  + 虚化曲绘；**没有**在背景里随机漂浮的圆环/三角形。我们 2026-11-15 加的
  `drawBgShapes()` 是自己造的（连 RNG 都照 web component 抄的），2026-11-21
  已整段删除；现在背景回到 `bg_common` + 壁纸/虚化曲绘，不再有那些漂浮物。

### 12.5 取数位置

- prefab：`D:\Tools\rea\work\jp\list_cell_full.json`、`vocal_dialog_full.json`、
  `vocal_cell_full.json`、`transition_full.json`、`final_full.json`。
- 动画：`clip_anim_transition_v2_01.yml`、`clip_anim_transition_v2_02.yml`、
  `clip_clip_transition_botton_v2_01.yml`。
- 代码：`MusicSelectListView.cs`（`HIGHLIGHT_TWEEN_SEC`）、
  `MusicSelectListCell.cs`、`ChangeVocalSubWindowDialog.cs`、`ChangeVocalCell.cs`、
  `SoloLiveTransitionEffectContent.cs`（AssetRipper 导出的签名；逻辑以 so 反汇编为准）。

## 13. 最终确认页（确定 → 卡组 / 自动演出 / MV → 开始）——v1，**已被第三轮取代**

> **2026-11-22 第三轮**：这一节的 v1 是半成品（白色大板 + 562 宽假手机），
> 已按 prefab 703 重做。**先看文末的「2026-11-22 第三轮」**，本节保留的是状态机
> 与调试开关（仍然有效），版面数字以第三轮为准。

原作的“确定”不是直接开始，而是进 `ScreenLayerFreeLiveFinalConfirmation`
（prefab **703**）：`ScreenLayerDeckEditBase` + 5 张 `DeckCard` + 自动演出开关 +
MV 模式按钮 + Live 设置 + 综合力 + `Decide`。我们的改造方案：

### 13.1 状态（实际实现）

没有新增 `AppState`：最终页放在 `SongSelect.cpp` 的模块状态
`gFinalConfirmOpen` 里，底下的列表/手机变量一个都不用跨文件搬。

- 选曲页 `确定`：保存 `gFinalEntry / gFinalDifficulty / gFinalVocal`，打开
  `gFinalConfirmOpen`，`action = SelectNone`，**不调用 `startSession`**。
- 最终页 `开始`：返回选中的 entry，main 才走现有 `startSession`。
- `Esc` / `返回`：关闭最终页，回选曲，不丢选择。
- 调试：`CPSEKAI_FINAL_CONFIRM=1` 可直接截图最终页（见
  `shots/final_confirm2.png`）。

### 13.2 版面（1920×1080 虚拟画布）

> **2026-11-21 纠错**：上一版最终页是我按目标值拼的（居中、深色渐变、自画按钮），
> 不是 prefab 绝对坐标，已废弃。现在按 prefab 703 的 RectTransform 绝对 rect 画：
> `BG x=56 y=303.8 1546.2×555.3`、`DeckBase x=70.4 y=256 1080×624`、
> 卡槽中心 y=601、`BGUnder y=707`、`TotalPower/Value x=150.2 y=285`、
> `UIPartsLiveModeButton x=57 y=962 176×72`、`AutoLiveToggle/ToggleRoot
> x=822.6 y=1014.4 152×56`、`Decide` 在 2× 的 BottomRight 容器里换算为
> `x=1724.7 y=973.5 177.3×58`。右侧白区是 prefab 的 `BG` 预留区，原作运行时
> 在这里挂 cellphone 层。2026-11-21 用户明确：**第一屏和第二屏是同一台手机**，
> 不要另造 754/1522 的几何。现已直接复用选曲页现值：**562 宽、中心
> (1609,618)、+5°**；`img_smartphone`、曲绘、标题/歌手、难度、播放键都走
> 同一套。背景也明确是**选曲背景同一个**，最终页不再画 `bg_common` 之外的
> 另一套背景。
> 704 的 754.3×1416.7 只是 prefab 静态容器，不作为第二屏的新几何。

- `BG`：1546×555，`bg_base_r20_wh` 白；`BGUnder` 152 高（`bg_base_r20u_yw`，
  这个 sprite 当前导出集里没有，先画同形状或再补导）。
- `DeckBase`：1080×624，`bg_base_three_r16_wh`，颜色 #DFDFEA / 80%。
- 5 个槽位：每个 **200×510**，间距 16，总宽 1064，水平居中于 DeckBase；
  每张用“空槽位”：
  - 卡面 `base_wh`，颜色 **#B0BDC8**（0.690, 0.741, 0.784），圆角 16；
  - 中间 `bg_base_circle_h96_wh` 72 圆、颜色 **#919FB0**
    （0.569, 0.635, 0.686）；
  - 上面 `icon_plus_h36_wh` 36。
  - 点击任意空槽位只弹一句“卡组编成功能尚未实现”，不伪造卡牌、不改综合力。
- 底部左：`OriginalMemberButton` 376.5×114（可先只画/禁用）、
  `AutoLiveToggle` 180.8×100、`UIPartsLiveModeButton` 176×72、
  `LiveSettingButton` 128×132。
- 底部右：`Decide` 354.5×116（`btn_round_h80_wh` + `eff_btn_round_h80_a70_wh`）。
- 综合力：`DeckTotalPowerView` 位置（相对 Deck 左下）显示
  `userSettings.deckPower`（设置 → 判定 → 综合力），不参与卡组计算。

### 13.3 交互

- **自动演出**：`UIPartsToggle` 开关（`bg_auto` + `Toggle` 72），状态存到
  `userSettings` 或局部；开启后 `startSession` 用 `autoPlay=true`。
- **MV**：`LiveModeButton` 一个 176×72 按钮循环可用的
  `LiveModeType`（3D/2D/原曲；按 `music-mv.json` / 本地 `mv/` 文件过滤），
  文字显示当前模式；不另做弹窗，和原作 `LiveModeButton` 的“按一下换下一个”一致。
- **Live 设置**：128×132 齿轮按钮，先映射到现有设置卡片（或只放一个“未实现”提示）。
- **开始**：播放 13.4 的确认特效，然后 `startSession`。

### 13.4 确认特效（1:1 的接法）

- 保留 `SoloTransitionEffectContent` 的 2 段：
  - `tap`：0.4167s，`light` α 0→1，`flare`/`back_light`/`tri_02` 在
    0.0167s、`flare_white` 在 0.333s；
  - `start`：clip 4s，但代码只等 **2.0s**；底部灯/三角/线环 0.0167s、
    `circle` 0.25s。
- 在最终确认页里把手机面板（或只它的屏幕矩形）作为遮罩层；`light`
  1532×2357 画在 `cellphone_mask` 1016×2221 里，按下 `Start` 时先播
  0.4167s tap，再进 2s start，最后切 live。**不要**再从 `确定` 直接铺全屏白。
- 资源已落地：
  - `assets/fx/live_circle.png`（tex_transition_03，`light`/`circle` 的软盘）
  - `assets/fx/live_flare.png`（tex_transition_01，flare/三角/播放图标的图集）
  - `assets/fx/live_glow_sheet.png`（tex_transition_02，4×4 三角光晕序列帧，不是
    `light` 本身；别把它整张贴到屏幕上）
  - `assets/fx/live_tri.png`（tex_sekai_v2_02，2×2 三角）
  - `assets/final/` 里是 DeckBase / BG / 空槽位 / 按钮 / 综合力图标等
    （`bg_base_three_r16_wh`、`bg_base_r20_wh`、`bg_base_circle_h96_wh`、
    `icon_plus_h36_wh`、`btn_round_h80_wh`、`eff_btn_round_h80_a70_wh`、
    `bg_auto`、`icon_setting_wh`、`icon_deckPower_*`、`frame_select_r0_wh` 等）。
- 仍未导出、需要补的：`bg_base_r20u_yw`、`frame_unselected_L`、
  `icon_setting`（先用 `icon_setting_wh` 代替）。

---

## 2026-11-21 落地：团体页签 + 顶栏收纳 + 1129/704 真实几何

这一轮把 §1~§3 里量到的数字真正写进了 `game/SongSelect.cpp`，并且把顶部那一排
按用户指定的交互重新分过工。**下面这一段是当前实现，不是计划。**

### 团体页签（`MusicSelectUnitTabList` 1117 / `MusicSelectUnitTab` 1118）

- 位置与尺寸照 prefab：**x=44、宽 136、上下各缩进 84**（所以 1080 高时是
  y 84..996）；底板 `bg_tab_playlist`（136×1024，两端各 68 的圆角）按**纵向
  三段**拉伸，别整张缩——整张缩会把上下两个圆角拉扁。
- 单元格 **112×100**，logo 112×112 居中，所以相邻两个 logo 会**重叠 12px**，
  这是 prefab 本来的样子，不是画错。
- 图标尺寸按原件：`すべて`/`その他` 是横条字（off 77×29 / 82×30，on 128×85 /
  128×86），六个团体是 112×112 的方 logo。**on 比 off 大**就是"选中"的官方提示，
  不要统一尺寸。
- 8 个页签的序号就是原作的 `CategoryTabType`：
  `0 全部 / 1 VS / 2 L/N / 3 MMJ / 4 VBS / 5 W×S / 6 25時 / 7 その他`。

### 团体怎么算出来的（原作没有这个 master 字段）

原作是**从歌曲演唱版本反推**的，不是曲库里的字段：

1. 取这首歌的 **セカイver**，没有就退到 original_song，再退到 virtual_singer
   （数据在 `music-vocals.json`，本来就已经加载给手机面板了）；
2. 在版本里找**第一个属于真实团体的歌手**，以它为准（"初音ミク + 星乃一歌"
   这种二重唱算 Leo/need，因为团体成员优先于 VS）；
3. 全是 VS → バーチャル・シンガー；
4. 全是外部角色（合作曲，`music-vocals.json` 里写成 `#35` 那种）→ その他。

`MasterMusicVocalCharacter.GetUnitType()`（RVA `0x6174F90` /
`0x614DB60`）就是 `characterType != 0 → none`，否则回查
`gameCharacters.unit`；上面那张 26 行歌手→团体表就是它的静态化。
实测 736 首分布：**VS 261 / L/N 108 / W×S 84 / VBS 83 / MMJ 82 / 25時 80 /
その他 38**。

### 列表行（`MusicSelectListCell` 1129）

- 列表列 **x=212、宽 912**，行 **895×144**（左右各留 8.5），选中 **895×230**。
- **行距 = 行高 = 144**，所以长大的卡片会**把上下相邻行推开** 43px
  (`(230-144)/2`)，不是压在上面。实现上 `pushRef()` 每帧从
  `slotHeights` 里取当前最高的那一行，按它的动画高度算 `extra`，于是推开
  跟卡片一起走同一条 0.1s 线性 tween，卡片缩回去时自动归零。
- 行内数字全部按 prefab（895×144 的坐标系，1:1，**2026-11-22 第三遍全部重解**）：
  - 紧凑行 `Neutral`（192 高，中心锚定）：等级盘 **80** 圆心 **x=66.3**、曲绘缩略 **96**
    圆心 **(170.7, −0.7)** 且**方角**、曲名 TMP **32** @ x **243.6**、**没有歌手行**、
    通关菱形 **28** 从 x **237.4** 起**紧贴**排（spacing 0 + padding L1）、
    下划线 **856.64×4** 白 20% @ x 19.2..875.8、y_cell 142..146。
    > 曲名的 x 有一处 prefab 自相矛盾：`Title`（带 RectMask2D 的显示框）在 **293.4**，
    > 它下面的 TMP 在 **243.6**，差 49.8；而 293.4+617 会**顶出 895 的单元格**。
    > 兄弟单元格全都支持 243.6：`MusicSelectSingleListCell`(1121) 的框与 TMP 同在 238，
    > 本 prefab 的 Highlight 分支两者同在 231.8，且 243.6 到曲绘右缘 218.7 只有 24.9
    > （Highlight 是 13.1）—— 按 293.4 会留一条 74.7px 的空隙。所以取 **243.6**。
  - 选中卡片 `Highlight`（230 高）：等级盘 **96** 圆心 **x=67.2** + 等级牌
    **102×38** @ x 16.2 压盘上缘、**频谱 6 柱**（就是紧凑行放曲绘的位置，见下）、
    曲名 TMP **40** @ x **231.8**、歌手/音源 TMP **28** @ x 236.7 / 237.7、
    通关菱形 **38** 步距 **39** 从 x 233.8 起。
    （旧值 `PlayLv 96@48 / Jacket 100@213.6 / 文字列 292.8 / 78.98×48` 是猜的，已废。）
- 选中卡片的**频谱**（`AudioSpectrumAnalyzer`，prefab 里就在曲绘该在的位置）：
  **6 根 8×72 的柱**，x **133 / 147 / 161 / 175 / 189 / 203**（步距 14），**底边固定**
  在 y_cell **107.7**（pivot y=0，所以是往上长），无贴图纯色 **#444466**。
  `UIPartsSpectrumAnalyzer.Update`（RVA `0x4D56398`）把每根的 `scale.y` 设成
  `clamp(|20·log10(level)|/32, 0..1)`，低于 `BASE_LEVEL_THRESHOLD 0.02` 直接塌成
  `zeroScale (0,0,1)`（`.ctor` RVA `0x4D56940`）；`level` 取 `BGMPlayer.GetSpectrumLevels`
  16 段里的 **0/3/6/9/12/14**。我们的音频是 miniaudio，没有这个口子，所以
  `AudioEngine::previewSpectrum()` 用**自己的解码器**跟住预览曲的播放头、自己量 6 个
  倍频程带（60、120 … 1920 起，每带一个八度，带内 6 个频点求和 + Hann 窗），再做
  半档粉噪倾斜（2^(0.4b) = +2.4 dB/oct）—— 不补这一档，音乐自带的 −6 dB/oct 会让
  右边三根几乎看不见。量不到时（无设备 / 静音 / 解码失败）卡片把 6 根画在中位高度，
  不会又空着。
- 卡片底 = `bg_base_r20_wh` 九宫格、白 **60%**、圆角 **20**、无描边；
  选中时 cell 的 `sizeDelta` 由 144 补到 230（`highlightSizeX/Y = 895/230`）。
- MV 徽章的垂直位置改成**从底边量绝对值**：Neutral 距底 42.4 / 右 28.7，
  Highlight 距底 39.4 / 右 17.5（子物体 79×48）。以前用"占行高百分比"，
  卡长到 230 之后就会漂，而且 Neutral 的 66.4 那个值本身是错的。

### 手机面板（`ScreenLayerFreeLiveCellPhone` 704）

- **754.3 × 1416.7，中心 (1522, 742)，倾斜 -3°**（逆时针，屏幕 y 向下所以取负）。
  不再按窗口宽度塞成 46%，上下超出画布是故意的。

### 顶栏（⚠ 2026-11-22 更正：**原作有顶栏**，见 [SELECT-HEADER.md](SELECT-HEADER.md)）

> 这一节原来写的是「这一块是我们自己的交互，不是原作」——**错**。原作有一个全局顶栏
> prefab `ScreenLayerHeader`（694），单人选曲时显示的是「返回钮 + SOLO LIVE 标题 +
> 菜单钮」，右上角那颗菜单钮就在这个 prefab 里（`UIPartsMenuButton` 96×96 @1808,16）。
> 下面这几点里，**只有「哪些东西收进菜单」是我们要自己决定的交互**，位置和尺寸应照原作。

- 一行 33k：`搜索`（196..957）+ `筛选`(72² 圆钮 @1380.3) + `排序` 下拉（280×56 @1476.5）
  + `菜单`(96² 圆钮 @1808)。**从左到右就是这个顺序**，菜单钮在最右、离屏右 16。
- `刷新 / 音乐商店 / 猜歌 / 设置` 全收进**菜单**；原生菜单栏开着时前三个不重复出现。
  （原作那颗菜单钮打开的是全局 `MenuDialog`；2026-11-22 第二轮起我们照它做了右侧
  抽屉，并在里面放了 8 件：上面四件 + 个人资料 / 随机 / 筛选 / 排序。
  见本文末尾「2026-11-22 第二轮」§3。）
- `分组依据` 收进 **筛选卡片**（`--select-filter` 可直接截图），卡片里另外放了
  一份**团体**单选——窄窗口下左侧页签会挤，这里能替代。
- 选曲页的**等级牌暂时隐藏**（`kShowLevelChip = false`，`--profile` 仍可打开资料卡）。
  这一条和原作一致：选曲那屏 `DisplayPlayerInfo = Hide`。注意菜单钮现在占了
  窗口右上角（1808..1904），**等级牌要恢复就得先决定谁让位**。
- 旧的四颗胶囊按钮被移除，但教学用的锚点 `rescan / store / guess / abssettings`
  全都改指**菜单按钮**，剧情不至于找不到东西。
- **2026-11-22 已对齐**：菜单钮 96² @`w-112k, 16k`（1080p = 1808..1904），
  图标换成 `icon_menu_wh` 40×34 染 #444466（原来 72² + 29² 图标）。
- **故意没做**（用户 2026-11-22 要求）：返回钮 96² @(16,16) 与
  「SOLO LIVE + ▶楽曲選択」标题块 —— 左边那一格空着，搜索框保持原作的 x=196。
  数字仍在 [SELECT-HEADER.md](SELECT-HEADER.md) §3，要补随时能补。

### 无头验收

```
./build/cppsekai.exe --no-party --screenshot shots/a.png --screenshot-time 2.0
./build/cppsekai.exe --no-party --unit 3 --screenshot shots/b.png   # MMJ 过滤
./build/cppsekai.exe --no-party --select-filter --screenshot shots/c.png
```
`[select] list rebuilt: N visible of M (unit k)` 是过滤器自己的日志，切页签看它最直接。

---

## 手机面板（704）的解算全表 与 顶栏一比一

### 解算方法（之前踩过的坑）

`ms_phone.json` 里 `CellPhone` 的 `parent` 指向 **ms_freelive 里**的节点，所以
它自己是这棵树在本文件里的根；建树要用 **`fatherTransform` → 对方的 `rt`**，
不能用 `parent`（那是 GameObject 的父）。

更要紧的一条：**`m_AnchoredPosition` 是"pivot 相对锚点盒中心"的偏移**，
不是相对 `anchorMin` 角。stretch 锚点（比如 `(0,0)-(1,1)`）如果按角算，
子节点会整片飘到屏幕外 —— 我第一版就是这么算的，`JacketContent` 跑到 x=-729。

### 绝对坐标（phone 本地，原点左上，754.3 × 1416.7）

| 节点 | x | yTop | w | h |
|---|---|---|---|---|
| JacketContent | 24.5 | 42.0 | 700.1 | 427.0 |
| JacketMask | 24.5 | 42.0 | 700.0 | 700.0 |
| Jacket（清晰曲绘） | 186.5 | 92.5 | 376.0 | 376.0 |
| MusicTitle（440.2 宽，左对齐） | 81.7 | 488.9 | 440.2 | 50.0 |
| ArtistName | 82.0 | 543.9 | 440.2 | 28.0 |
| VocalName | 80.9 | 580.9 | 440.2 | 28.0 |
| DiffLabelWithIcon | 303.0 | 637.3 | 144.0 | 40.0 |
| Difficulty 行（576 宽） | 89.1 | 662.1 | 576.0 | 133.38 |
| ↳ 五个 96×96 圆盘 | 89.1 | 680.8 | pitch **120**（间隔 24） | 96 |
| LeftArrow / RightArrow | 39.1 / 675.1 | 687.4 | 40.0 | 48.0 |
| PositiveButton（确定） | 245.1 | 807.4 | 258.0 | 96.0 |
| CommonButton 行（3×80） | 24.4 | 898.5 | 702.0 | 100.0 |
| RankBase（评级圆） | 557.8 | 499.2 | 112.0 | 112.0 |
| HighScoreBadge | 506.3 | 435.8 | 216.16 | 88.0 |

几个"原来靠比例拍脑袋、现在按表写"的点：

- 曲绘 **376**，不是"屏宽的某个百分比"；它距手机顶 **92.5**（contentTop 42 + 238.5）。
- 标题/作者/Vo. 三条是**左对齐在 x=81.7、框宽 440.2**，不是居中 336 宽。
  字号按 Text 节点自身高度（50 / 28 / 28）取 **34 / 26 / 26**
  （TMP 的 `fontSize` 没抓到，这是按框高选的，不是实测字号）。
- 难度行圆心 **y=728.8**（= 手机中心 +20.46），是**固定值**，不跟着标题往下流。
  标题太长就省略号，不推挤难度盘。
- 确定是 **258×96**，不是"屏宽的 58%"。
- 底部两颗圆钮 **80×80**，排在 y=948.5 那一行（原作的三个位置里，设置已经搬去顶栏）。
- 评级圆在**右侧**（x=613.8），和作者行同一高度。

### 顶栏：一比一的三个值

| 控件 | x | y | w | h |
|---|---|---|---|---|
| `UIPartsSearchField` | 196.0 | 28.0 | 760.8 | 72.0 |
| `FilterButton`（圆钮） | 1380.3 | 27.0 | 72 | 72 |
| `UIPartsDropdown`（排序） | 1476.5 | 36.0 | 280.0 | 56.0 |

- 三者**不是一样高的**：搜索 72、圆钮 72、下拉 56，但中心都在 y≈64 这条线上。
  原作就是这么排的，拉齐反而错。
- 放大镜在搜索框**右端**（`IconRoot` 中心距框左 718.8，34×34），不是惯例的左边。
- 搜索框里的 `Text Area` 内缩 10，但胶囊圆角 36 会吃掉视觉空间，所以文字内边距
  取 28。
- **筛选钮压在手机机身上沿**（手机顶边 y=33.65，筛选钮 27..99），原作也是浮在上面。
  所以这三样必须**画在手机之后**：我们原来按"顶栏 → 列表 → 手机"的顺序画，
  结果圆钮被手机盖住，只露出顶上两个白边。现在它们挪到倾斜批处理之后，
  `phoneVtxFirst..VtxBuffer.Size` 那段仍然只包含手机。
- ~~原作没有菜单钮~~ **错（2026-11-22 更正）**：原作在**最右**（x 1808..1904、96×96、右缘留 16）
  有一颗菜单钮，属于全局顶栏 `ScreenLayerHeader`（prefab 694），和这三个值**不冲突**
  （排序下拉右缘 1756.5，中间还有 51.5px）。**2026-11-22 已按原作挪过去**（原来插在
  1296.3、缩到 72²），见 [SELECT-HEADER.md](SELECT-HEADER.md) §5。另外原作这一条里
  **最左还有一颗返回钮**（96² @16,16）和一块「SOLO LIVE + ▶楽曲選択」标题 —— 我们
  **故意不做**（该区域留空），所以搜索框保持 x=196。
- 筛选"有生效"时画一颗 Dot（48×36 的红点，落在图标左上），条件是
  `unitTab != 0 || 搜索框非空`。

---

## 2026-11-22 第二轮：全局缩放 / 响应式 / 右上角菜单抽屉 / 语言目录

这一轮解决的是用户报的三件事，全部落在 `game/SongSelect.cpp`（菜单与缩放）和
`assets/select/<lang>/`（语言资源）：

1. 「所有内容太大」→ 调 `界面缩放`，右侧手机面板却**离开窗口右缘**、响应式也差；
2. 右上角菜单钮要像原作一样打开**右侧边栏**（`MenuDialog`），里面放本作的功能；
3. 有些贴图把**日文烤进了图里**，按语言分目录，默认 `zh-CN`。

### 1. 缩放基准：原作是**按宽度匹配**，不是按高度

`CanvasScaler` 原文（§2）是 `ScaleWithScreenSize / 1920x1080 / matchWidthOrHeight = 0`。
换成代码就是：

```cpp
const float fit   = w / 1920.0f;              // 原作：画布永远 1920 宽
const float scale = std::clamp(uiScale, 0.5f, 1.0f);
const float k     = fit * scale;
```

以前是 `kBase = h / 1080`（按高度匹配）。16:9 两者一样，所以一直没暴露；窗口一窄
（1024×768）`h/1080` 反而比 `w/1920` 大 33%，右侧写死 `1522k` 的手机就被推出屏幕
——这就是「响应式糟糕」的根因。改成按宽度匹配后，4:3 / 20:9 的截图都不再溢出。

**上限锁 100%**：选曲页是 `列表 912 + 间隙 21 + 手机 754.3 + 右留 20.8 = 1920`
的固定两栏，画布窄于 1920 就必然重叠（Unity 也只是把内容画到屏幕外）。所以
`SongSelect.cpp` 里 `uiScale` 先 `clamp` 到 1.0；结算页（`Result.cpp` 自己算 canvas）
不受影响。设置卡片里加了一行小字说明，免得以为滑杆失灵。

### 2. 每一块贴哪条边（这是"不分离"的关键）

| 块 | 位置 | 为什么 |
|---|---|---|
| 团体页签 / 列表 | `x = 44k / 212k`，宽 `136k / 912k` | 锚左，和原作一致 |
| 手机 | 右缘 `w - 20.8k` | 缩放变小时跟着窗口右缘，不再停在 `1522k` 处 |
| 手机（垂直） | `min(33.6k, h/2 + 202k - phoneH/2)` | 16:9 就是原作的 33.6；21:9 画布矮，按原作中心锚点上移（顶部切、确定键留在屏内）；缩放变小时贴顶，不会往下漂 |
| 筛选 / 排序 | `w - 539.7k` / `w - 443.5k` | 原来写死 `1380.3k` / `1476.5k`；按宽度匹配后会和菜单钮脱节。这里保持"离右缘 467.7 / 163.5"的原作间距 |
| 菜单钮 | `w - 16k - 96k` | 原作右缘 16，没变 |
| 最终确认页 | 整张 1920×1080 居中（`ox/oy` 平移） | 单栏页面，缩放后居中才像"缩放"；背景 `bg_common` 仍铺满窗口 |
| 团体页签格子 | `cellH = min(100k, 底板高/8)` | 20:9 时画布只有 864 高，8×100 会顶出底板；收格子、图标同比例缩 |

`overlayUp = 切换歌手下拉 || 菜单抽屉` 统一挡输入：列表 hover、↑↓/Enter、
左右难度键、手机难度/确定/两颗圆钮、搜索框（`BeginDisabled` + `DisabledAlpha=1`
保持外观）、排序下拉，全部在它下面停手。抽屉本身半透明，底下的东西看得见但点不到。

**验收**：`--ui-scale 0.7` / `--width 1024 --height 768` / `--width 1600 --height 720`
三张截图；手机右缘始终 `w-20.8k`，4:3 不再溢出，20:9 的 `确定` 仍在屏内。

### 3. 右上角菜单抽屉（原作 `MenuDialog`，prefab 1775）

**原作到底弹什么**（这一轮补的逆向，数据来自 prefab 1775 / 1158 / 1159 / 1160 / 1161）：

- `ScreenLayerHeader.menuButton` 是 `CustomButton`（`ScreenLayerHeader.cs` 的
  `menuButton` 字段），点击打开的是 **`MenuDialog : SubWindowDialog`** ——
  和「切换歌手」的 `ChangeVocalSubWindowDialog` 同一个基类，**从右侧滑入的边栏**，
  不是全屏菜单、也不是下拉。
- 几何：`Bg` x=56..960（1920 画布）→ **904 宽、满高、贴右缘**，
  `bg_base_wh` 染 **#444466 / 80%**；内容 856 宽（左右各 24）；
  关闭钮 44×44、右缘 **18.1**、顶 **18.5**。
- 格子：**大格 392×184**，两列 x=56 / 456，行距 8（行 y=96.4 / 287.4）；
  第三行是 1 大（392）+ 2 小（192×184，x=456 / 656）；下面两行是
  **小格 192×152**（四列 x=56 / 256 / 456 / 656，y=672.2 / 831.8）。
- 每格 = 白卡（`btn_menu_*`，白 80%）+ 左上角 `#444466` 标题牌 + 右下角大图标；
  `MenuCell` / `MenuBigCell` / `MenuSmallCell` 三个 prefab 是同一套零件的
  图标+文字版（Icon 84 / 64，Text 235×84 / 220×50），`MenuSettingData` 里存
  `IconSpriteName / Name / CellType`。
- **原作的标题是烤进 `btn_menu_*` 里的日文**（交換所 / プロフィール / …），
  没有可替换的文本节点。所以我们不复用那些图，按同一套几何自己画：
  白卡 + `#444466` 标题牌 + 白字 + 官方白色单色图标（`assets/select/*`，按
  #444466 染）。标题用 `title`（粗体），和官方那块粗圆体同观感。

**我们放进去的 8 件**（都是现有功能，没有新造入口）：

| 格子 | 命令 | 动作 |
|---|---|---|
| 音乐商店（大） | `CmdDownload` | `SelectDownload` → main 起 chartdl |
| 猜歌（大） | `CmdGuess` | `openGuessDialog()` |
| 刷新列表（大） | `CmdRescan` | `SelectRescan` |
| 设置（大） | `CmdSettings` | `SelectSettings` |
| 个人资料 | `CmdProfile` | `gProfileOpen = true` |
| 随机选曲 | `CmdShuffle` | 和手机底部那颗随机同一段逻辑 |
| 筛选 | `CmdFilter` | `gFilterOpen = true` |
| 排序 | `CmdSort` | `sortMode` 0↔1 |

**交互**：菜单钮点击 → 打开（`gMenuOpen`，`ui::anim` 20/s，`easeOutCubic` 滑入）；
关闭钮 / 点抽屉左侧 / Esc → 关；打开时菜单钮**自己收起来**（原作的
`HideMenuButton`，否则会隔着面板透出来）。`main.cpp` 的 ESC 链加了
`!game::menuDrawerOpen()`，ESC 只关抽屉、不会退游戏。教学锚点
`rescan/store/guess/abssettings` 仍指向菜单钮；`tutorial.json` 的提示语改成
「点右上角菜单，再选「音乐商店」～」。

**有意偏离**：面板不透明度**照原作 80%**（#444466 / 204）。格子数 8 < 原作 13，
第三行以下会空一块（不造假入口），**不加任何页脚/提示文字**。图标按原图长宽比塞进
右下角方框（`icon_menu_text` 是 94×34、`icon_menu_profile` 70×48，压成正方形会歪）。

**无头验收**：`./build/cppsekai.exe --no-party --select-menu --screenshot shots/menu.png`。

### 4. 语言目录：`assets/select/<lang>/`

把"文字烤进图里"的资源按语言分开放，根目录只留与语言无关的图：

```
assets/select/ja-JP/icon_tab_all_off.png    すべて   77x29
assets/select/ja-JP/icon_tab_all_on.png     すべて  128x85
assets/select/ja-JP/icon_tab_other_*.png    その他
assets/select/ja-JP/songlevel.png           楽曲Lv.   （官方 txt_musicLv，108x42）
assets/select/zh-CN/icon_tab_all_*.png      全部     112x112 / 128x112
assets/select/zh-CN/icon_tab_other_*.png    其他     112x112 / 128x112
assets/select/zh-CN/songlevel.png           歌曲等级  （96x36）
```

`selectTex()` 的查找顺序是 **`<lang>/` → `ja-JP/` → `select/` 根**：

```cpp
const std::string candidates[] = {
    stem + selectLanguageRef() + "\\" + name + ".png",
    stem + "ja-JP\\" + name + ".png",
    stem + name + ".png",
};
```

- 默认 `zh-CN`；`--lang ja-JP`（或 `CPSEKAI_LANG=ja-JP`）可切日文（以后接设置项时调
  `setSelectLanguage()` 即可，缓存按语言分 key）。
- 团体页签的**显示尺寸跟语言走**：日文「すべて」是 77×29 长条，中文是
  112×112 方图（字居中、留白和六个团体 logo 对齐），`kIconsJa` / `kIconsZh`
  两张表。
- 选中卡的等级牌缺失时会画文字兜底，用的也是当前语言（`楽曲Lv.` / `歌曲等级`）。
- 新增一个带文字的资源：把两种语言各放一份进对应目录，代码里不用改；
  只有尺寸不同才需要在表里加一项。

> ⚠ **扩展名必须和内容一致**：`assets/select/zh-CN/icon_tab_all_off.png` 一开始其实是
> 一张 **WebP** 改名成 `.png`。stb_image 只按扩展名/文件头认 PNG，加载失败后
> `selectTex()` 回落到 `ja-JP/` 的日文图（77×29），再被中文尺寸表（112×112）拉伸，
> 结果点「其他」时「全部」会变成一个巨大的竖长「すべて」。2026-11-22 已用 PIL
> 重新存成真 PNG；以后往 `<lang>/` 放图前先 `Image.open(...).format == 'PNG'` 验一下。

## 2026-11-22 第三轮：最终确认页（`ScreenLayerFreeLiveFinalConfirmation` 703）

之前那版"最终确认"是半成品：一张 1546×555 的纯白大板 + 5 个空槽 + 一台 562 宽的
假手机（曲绘整体偏低 136px、用绿色圆盘代替 258×96 的确定），看起来跟原作无关。

逆向 703 的结论：

- `public class ScreenLayerFreeLiveFinalConfirmation : ScreenLayerDeckEditBase` ——
  **它就是"卡组编成"那套页面的子类**，不是一张新造的确认卡。
- 它带 `ScreenLayerFreeLiveCellPhone cellPhone` 和 `ForceAddCellPhoneScreen` ——
  右侧就是选曲那台 **704 手机**（754.3×1416.7、右缘 1899.15、上缘 33.6、+3°），
  不是另做的小手机。曲绘 / 标题 / 难度 / 确定都在手机上。
- 左边的卡组页（1920 画布，screen 坐标）：

| 节点 | 位置 / 尺寸 | 备注 |
|---|---|---|
| 卡组选择器胶囊 | (70.4,127.6) 720×56 | `bg_base_round_h56_wh`，#BCBCD0/90%；左右各一颗 80×108 箭头 |
| 卡组名条 | (70.4,200.7) 375.7×55.4 | `bg_base_half_r16_wh`，#DFDFEA/80% |
| 白色底板 `BG` | (56,303.8) 1546.2×555.3 | `bg_base_r20_wh` 纯白；**不画**：它只会在 DeckBase 左边露 14px 白边，看起来像切坏的框 |
| 卡组底板 `DeckBase` | (70.4,256) 1080×624 | `bg_base_three_r16_wh`，#DFDFEA/80%（Border 17） |
| 综合力 | 标题 (73.3,300)、icon (221.4,278.8) 38×42、数值右对齐到 x=430.2 | 32px；`Value` 是 280 宽的右对齐框，不是左对齐 |
| info / 羁绊 | info 72² @(441.8,263.5)；羁绊按钮 254×72 @(530.6,263.5) | 羁绊我们没有，**没画**（不造假按钮） |
| 5 张卡 | 200×510，间距 16，从 x=78.4、**y=346** 起 | 卡槽空态：`base_wh` #B0BDC8 + 72 圆 + 36 加号 |
| 阵型行 | 5×188×104 @ y=768，x 323..1327 | 需要阵型数据，暂缺 |
| 底部左 | 2D/3D 模式 176×72 @(57,962)；原成员 376×114 @(240.3,36.1 from bottom)；AUTO 152×56 @(898.6,1014.4) | 我们只留了模式与 AUTO |
| 決定 | 354.5×116 | prefab 里挂在一个 3840×2160 的 `BottomRight` overlay 下，raw 坐标会算到屏幕外；**没有可靠的绝对位置**。最终页的实际开始钮是手机 prefab 704 的 `SoloLiveFinalConfirmButton`（160×160，见下），这个 354×116 的 Decide 不用 |

**已改**（`drawFinalConfirm`）：

- 手机换回 704 的真实几何（754.3 宽、右缘 1899.15、上缘 33.6、+3°），曲绘 y=92.5、
  标题 513.9、作者 557、Vo. 594.9；**难度只留 144×40 的牌子 @(303,637.3)**，下面是
  prefab 704 的 `SoloLiveFinalConfirmButton` / `PlayButton`：**160×160 @ 手机本地
  (377.1,812.9)**，sprite `btn_play_gn`（不是我们画的大绿圆，也不是选曲那颗
  258×96 确定）；底部齿轮/歌手图标 80² @ local x 281.45/469.45；
- 顶栏：`UIPartsBackButton` 96² @(16,16)（`btn_circle80_wh` + `icon_back_wh` 42²）
  与 `UIPartsMenuButton` 96² @(1808,16)（`icon_menu_wh` 40×34），图标染 #444466，
  和选曲顶栏同一套；**菜单抽屉直接盖在最终页上**（`drawMenuDrawer()` 抽出后两页
  共用），点命令才决定要不要离开最终页，不再先退回列表。
- **Enter**：列表页按 Enter/KeypadEnter = 进入最终确认页（不再直接开谱）；最终页再按
  Enter = 开始。Esc 依次关抽屉 → 退最终页（main 的 ESC 链已加 `finalConfirmOpen()`）。
- **转场**：两页切换有 0.24 s 的白幕淡出（`drawPageTransition()`，开关都走同一条），
  不再是硬切。
- 背景：**不再自己画 bg_common**，而是调用和选曲页同一个 `drawSelectBackground()`
  （壁纸分支 + 压暗 + bg_common 图案 cover-fit / 玻璃模式直接透明）。之前把
  bg_common 拉伸满窗口，和上一屏不是一个背景。
- MV：按 `songBadges(entry.musicId)` 的**实际文件**给选项 ——
  `charts/mv/<id4>.mp4|.usm` 或 `<id4>_sekai.mp4|.usm` 存在才允许切到「2D MV」；一个都没有
  就只显示静态「无 MV」。没有 3D 渲染，所以「原曲 MV」档不出现。
- AUTO：`bg_auto`（180×110 的 AUTO 底板）+ `bg_base_round_h56_wh` 九宫格轨道 +
  72×72 圆钮（On 中心 +47.5、Off −47.5，钮比轨道大 8px，和 prefab 一样）；
  之前是自己画 48px 小圆 + 一条 152×56 的纯色胶囊，所以看着惨。
- 开始钮：常驻两圈 1.8s 循环 ripple；点击/Enter 时**在最终页原地** spawn main 的
  `decideBurst`（同一套选曲「确定」爆闪），停 0.4167 s（`kDecideLead`）让爆闪从
  按钮上播完，再把 entry 交回 main；main 看到 `finalConfirmBurstQueued()` 就跳过
  第二次 spawn，只把白闪从 0 接上。起点 `gFinalPlayCenter`、遮罩 `gFinalPhoneScreen`。
- 卡组名条 / MV 按钮 / 轨道都用新的 **`addNinePatch4` 非对称九宫格**：
  `bg_base_half_r16_wh` 左21/下1/右21/上25、`btn_round_h80_wh` 左28/右12 ——
  之前用对称 helper 把两端的胶囊/阴影切坏了。
- **不画** prefab 里那张 1546×555 的隐藏白 BG (`bg_base_r20_wh`)：它只在
  DeckBase 左边露出两条 14px 白边，看起来像切坏的白框；DeckBase 自己就是
  #DFDFEA/80% 的面板，直接透出选曲背景即可（和参考截图一致）。
- **切图**：面板 sprite 的 Border 全部按 AssetRipper 的 `m_Border` 取 —— `bg_base_r20_wh` 24、
  `bg_base_three_r16_wh` **17**（之前用 16）、`bg_base_round_h56_wh` 横 33 / 竖 28
   （之前 28/28）、`bg_base_half_r16_wh` 是 **左21/下1/右21/上25 的非对称九宫格**；
   名字条不再用对称 helper 近似，而是交给 `addNinePatch4` 按真实四边切（上圆角、下直角）。
  空卡槽 `Empty/Frame` 是 `base_wh`，**Border = 0，是纯平面矩形**，之前画 16px
  圆角变成"长药丸"是错的；圆角只存在于有卡面的 `cardFrame_M_4` 上。
- 补了卡组选择器、卡组名条、综合力（标题 + icon + 右对齐数值 + info）；
- 卡槽从 y=346 起（`DeckCardList` 顶边），200×510、间距 16，空态平铺 #B0BDC8；
  间距 16 / 左右留 8 是 `(1080 − 5×200 − 2×8) / 4 = 16` 推出来的 —— DeckView 的
  布局脚本把 spacing 存在 MonoBehaviour 里，prefab 的 LayoutGroup 字段是空的；
- 整页缩放 `k = min(w/1920, h/1080)`，卡组贴左、手机贴右（和选曲同一套边缘
  规则）；不再把整张 1920×1080 画布居中 —— 20:9 居中会把底部 MV/AUTO 裁掉。
  顶栏两个圆钮贴窗口角，不随 k 缩。

**截图**：`CPSEKAI_FINAL_CONFIRM=1` 打开最终页；加 `CPSEKAI_FINAL_MENU=1` 让抽屉
直接开在最终页上（和 `CPSEKAI_SELECT_MENU` 一样只用于 `--screenshot`）。

**还没做**：卡组真实数据（5 张卡）、阵型行、羁绊按钮、背景底部黄条（资源未导出）、
`BottomRight/Decide` 的可靠坐标。这几项都不该靠猜，等有数据/截图再补。
