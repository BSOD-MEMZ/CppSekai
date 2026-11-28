# SELECT-VIEWMODE.md — 选曲界面的「リスト / ジャケット」两视图实测（2026-11-28）

> 原作选曲列表支持**列表视图**与**封面（ジャケット）视图**两种排布，右上角一颗胶囊钮切换。
> 这篇是从**日服 7.1.0 的 prefab + IL2CPP 代码**里量出来的真值，不是照着截图猜的。
> 画布基准仍是 1920×1080（`CanvasRoot` 的 `ScreenCanvasScaler` 实测，
> 见 [SELECT-UI.md](SELECT-UI.md) §2），**prefab 里的数就是屏幕像素**。
>
> 数据来源与复现命令见 §7。

## 0. 结论速览

| | 列表视图（List） | 封面视图（Grid） |
|---|---|---|
| 枚举值 | `MusicListViewMode.List = 0` | `MusicListViewMode.Grid = 1` |
| 内容容器 | `MusicSelectListContent` @ (212,0) **912×1080** | `MusicSelectGridView` @ (206,0) **1080×1080** |
| 滚动内容 | `MusicSelectListView` → `Content` @ (212,0) 912 宽 | `Content` @ (256.4,−62)，`GridLayoutGroup` |
| 单元 | `MusicSelectSingleListCell` **912×144** | `MusicSelectGridCell` **224×224** |
| 单元间距 | **0**（`verticalSpacing: 0`，行高 144 直接堆叠） | **40 / 40**（`m_Spacing`），列距 264 |
| 列数 | 1 | **3**（`m_ConstraintCount: 3`，`FIXED_COLUMN_COUNT = 3`） |
| 同时实例化 | 按可视区滚动复用 | **18 个**（6 行 × 3 列，`FIXED_CELL_COUNT = 18`） |
| 单元里的曲绘 | **96×96**（行内左侧） | **224×224**（整格就是曲绘） |
| 切换钮 | `ChangeViewButton` **200×72** @ (972,28)，同一颗 | 同左 |

两视图**不是同一套 cell 换样式**，而是两个独立容器 + 两套 cell prefab，`SetActive` 互斥切换（§5.3）。

---

## 1. 切换钮 `ChangeViewButton`

### 1.1 几何（绝对矩形，1920×1080 左上原点）

| 节点 | 左 | 上 | 宽 | 高 | 说明 |
|---|---|---|---|---|---|
| `ChangeViewButton` | **972** | **28** | **200** | **72** | 挂在 `MusicSelectList/ComponentRoot` 下 |
| ├ `dummy` | 972 | 28 | 200 | 72 | `btn_circle_h56_wh`，色 `#000022` 50% |
| ├ `Cover` | 980 | 36 | **184** | **56** | `bg_base_round_h56_wh`，色 `#000022` 50%（内缩 8px 的暗胶囊） |
| ├ `iconList` | 994.8 | 50 | **29.4** | **28** | sprite `btn_viewList_lgr`，色 **#444466** |
| │　└ `CustomTextMesh (1)` | 989.7 | 39 | 200 | 50 | 文本 **「リスト」**，字号 **24** |
| └ `IconGrid` | 996 | 50 | **29.4** | **28** | sprite `btn_viewJacket_lgr`，色 **#444466** |
| 　　└ `CustomTextMesh` | 988.9 | 39 | 200 | 50 | 文本 **「ジャケット」**，字号 **24** |

- 底图 `btn_round_h56_wh`（Image `m_Type: 1` = Sliced，九宫格），染白色。
- `btn_round_h56_wh` 的 `m_Border` 是 **51/0/51/0**（左/下/右/上），对应 **半高圆角 28**——
  写成 12、20 之类的圆角会被压扁（这条和 [FINAL-CONFIRM.md](FINAL-CONFIRM.md) 里
  `btn_round_h80_wh` 的坑是同一类）。
- 文本色 `#444466`，与图标同色；字号 24（TMP `m_fontSize`）。
- `iconList` 与 `IconGrid` **同一个位置**（x 差 1.2px），永远只有一个在显示。

### 1.2 显示的是"切过去之后"的视图（IL 实证）

`MusicSelectChangeViewButton.SetupContents()`（RVA `0x5104B50`）反汇编：

```asm
ldr  x0, [x19, #0x30]        ; _gridModeContents
ldr  w8, [x19, #0x38]        ; _musicListViewMode
cmp  w8, #0                  
cset w1, eq                  ; w1 = (mode == 0)  -> List
bl   SetActive               ; 所以 List 态显示「ジャケット」那组
ldr  x0, [x19, #0x28]        ; _listModeContents
cmp  w8, #1
cset w1, eq                  ; w1 = (mode == 1)  -> Grid
bl   SetActive               ; Grid 态显示「リスト」那组
```

即：**当前在列表视图时，按钮显示「ジャケット」图标+文字；当前在封面视图时，显示「リスト」**。
按钮语义是"点我去看另一种"，不是"当前视图"。字段引用也印证：
`_listModeContents = 267`（`iconList` 上的 CustomImage）、`_gridModeContents = 306`（`IconGrid` 上的）。

`OnChangeMode()`（RVA `0x5104B98`）就是取反 + 回调：

```asm
w8 = (w8 == 1) ? 0 : 1
[this+0x38] = w8      ; _musicListViewMode
call SetupContents()
call [_onChangeMode](w8)
```

> 注：`Cover` 与 `dummy` 这两个暗色节点在 prefab 里是常驻的，脚本里**没有**开关它们的代码；
> 它们盖在胶囊内部（184×56 / 200×72），实际运行时是否被别的系统隐藏，本文未取证（§8）。

---

## 2. 封面视图（Grid）

### 2.1 容器与栅格

| 节点 | 左 | 上 | 宽 | 高 | 备注 |
|---|---|---|---|---|---|
| `MusicSelectGridView` | 206 | 0 | 1080 | 1080 | `Canvas`（`m_SortingOrder: 99`）+ `CanvasGroup` + `RectMask2D` |
| └ `Content` | 256.4 | −62 | 979.3 | 0（运行时长高） | **`GridLayoutGroup`** |
| 　　└ `bg` | 0 | 0 | — | — | 空节点，只有色 |

`Content` 上的 `GridLayoutGroup` 真值（YAML 原文）：

```yaml
m_Padding:      { m_Left: 30, m_Right: 0, m_Top: 0, m_Bottom: 0 }
m_ChildAlignment: 0     # UpperLeft
m_StartCorner:    0     # UpperLeft
m_StartAxis:      0     # Horizontal
m_CellSize:       { x: 224, y: 224 }
m_Spacing:        { x: 40,  y: 40 }
m_Constraint:     1     # FixedColumnCount
m_ConstraintCount: 3
```

推出的栅格：**列距 264**（224+40）、**行距 264**、首列左缘 = 256.4 + 30 = **286.4**，
三列分别 286.4 / 550.4 / 814.4，最右到 **1038.4**。
6 行 × 264 ≈ 1584 高（`FIXED_CELL_COUNT 18` 就是这个池子）。

`RectMask2D` 带 `m_Padding (0,0,0,0)` / **`m_Softness (1, 88)`** —— 上下各 88px 的软边淡出，
和手机面板的竖直软边是同一套做法。

### 2.2 单元格 `MusicSelectGridCell`（224×224）

坐标是**格内左上原点**（下面把 Unity 的 y 向上换成了 y 向下，数值取自 `rect_resolve.py`）。

| 元素 | 左 | 上 | 宽 | 高 | sprite / 颜色 |
|---|---|---|---|---|---|
| `Selected`（外框） | **−22** | **−22** | **268** | **268** | `frame_select_r8_wh`，白 |
| `Selected`（内层洗白） | 0 | 0 | 224 | 224 | `bg_base_wh`，白 **20%** |
| `JacketThumbnail` | 0 | 0 | **224** | **224** | 曲绘（CustomRawImage） |
| `Empty` → `JacketThumbnail` | 64 | 64 | 96 | 96 | 空格子里的占位小图 |
| `PlayLv` | **0** | **0** | **56** | **56** | `bg_base_corner_r16_wh`（难度色；**贴角形：只圆右下角**） |
| └ `PlayLvText` | 0 | 12 | 56 | 32 | 数字 |
| `FavoriteButton` | **171** | **11** | **44** | **40** | `btn_fav_gr` |
| `UIPartsCheckBox` | **176** | **−10** | **60** | **60** | 右上外侧挑出（多选模式才显示） |
| └ `CheckBox` | 176 | −8 | 56 | 56 | `bg_base_r16_wh` |
| `MVMode`（竖条） | **137.1** | 0 | **86.9** | **220.9** | 贴右边 |
| └ `3D` / `2D` / `Original` | 97.6 | 197 | 79 | 48 | `label_line_m_dbl_yw` / `_gn` / `_bl` |
| `JacketMusicDifficultyClearStatus` | 0 | **178** | **254** | **46** | 底部难度通关行（右侧挑出 30px） |
| `Full` | **148** | **192** | **76** | **32** | 右侧下角「FULL」标 |
| `PreliminaryTournamentBadge` | 136 | 0 | 88 | 32 | `bg_base_corner_r8_wh` #77EEDD |
| `Lock` / `VocalLock` | 0 | 0 | 224 | 224 | `bg_base_wh`，`#000022` 50%，内含 80×92 `icon_lock_wh` |
| `UIPartsReleaseConditionsBalloon` | −99.4 | −106 | 438 | 96 | 悬浮气泡，在格子上方 |

要点：

- **曲绘铺满整格**（224×224，无内边距、无圆角遮罩），选中态靠**外扩 22px 的 268 白框** +
  格内 20% 白洗，而不是缩小曲绘。
- 难度标 `PlayLv` 是**左上角的 56×56 圆角方块**（`bg_base_corner_r16_wh` 染难度色），
  与列表视图里 96 的圆形徽章不是一个东西。
- `MVMode` 是**右侧竖排三条**（3D / 2D / 原曲），每条 79×48，容器 86.9×220.9 贴右缘；
  prefab 里三条**完全重叠**在同一点（97.6, 197），实际由运行时的组排布——
  这一点是 prefab 无法自证的部分（§8）。
- `Empty` 是"空格子"（网格头尾补位），里面是 96×96 的占位曲绘。

---

## 3. 列表视图（List）

### 3.1 容器

| 节点 | 左 | 上 | 宽 | 高 | 备注 |
|---|---|---|---|---|---|
| `MusicSelectListContent` | 212 | 0 | **912** | 1080 | 容器 |
| └ `MusicSelectListView` | 212 | 0 | 912 | 1080 | `LoopScrollRect`（`m_Vertical: 1`, `m_MovementType: 0`） |
| 　└ `Content` | 212 | 0 | 912 | 300（运行时） | 上一级 `Viewport` 裁剪 |
| `GuideLine` | 212 | 538 | 912 | 4 | 屏幕中线参考线（`fill` #FF55AA，两张各半） |

`LoopScrollRect` 的 `horizontalSpacing: 0` / **`verticalSpacing: 0`** —— 行**紧贴堆叠**，
靠每行自己的 `UnderLine` 做分隔。

### 3.2 行 `MusicSelectSingleListCell`（912×144）

绝对坐标（行内左上原点）：

| 元素 | 左 | 上 | 宽 | 高 | sprite / 字号 |
|---|---|---|---|---|---|
| `HighlightPanel` | 0 | 0 | **912** | **144** | `base_wh` 染 **#FF55AA**（选中整行） |
| `PlayLv`（圆徽章） | **16** | **24** | **96** | **96** | `bg_circle_160_wh` 染 **#444466** |
| └ `PlayLvTitle` | 13 | 10 | 102 | 38 | `txt_musicLv` |
| └ `PlayLvText` | 16 | 36 | 96 | 72 | 字号 **48**，色 **#00FFDD** |
| └ `PlayLvRangeText` | 16 | 37 | 96 | 73 | 字号 **28**（等级区间，如 `10-20`） |
| `Left` → `JacketThumbnail` | **128** | **24** | **96** | **96** | 曲绘（行内小图） |
| └ `AudioSpectrumAnalyzer` | 137 | 36 | 78 | 72 | 6 根 8×72 的条，预览播放时显示 |
| └ `UIPartsLoadingCircleTexture` | 128 | 24 | 96 | 96 | 8 个 18 的圆点（加载圈） |
| `Title` | **238** | **15** | **617** | **56** | 字号 **44**，白，左对齐 |
| `Creator` | 243 | 70 | 617 | 50 | 字号 **32**，白 |
| `Vocal` | 243 | 110 | 617 | 50 | 字号 **32**（会被行底裁掉一部分） |
| `ClearStatus` | **241** | **87.5** | **230** | **39** | 5 颗 **38×38**，步距 **39** |
| └ `ClearStatusEasy…Master` | 241 / 280 / 319 / 358 / 397 | 87.5 | 38 | 38 | `icon_clear` / `icon_notClear` |
| `MV` | 525 | 75 | 374 | 62 | 3 个 68×48 标签（3D/2D/原曲） |
| `SekaiCup` | 443 | 83 | 176 | 48 | `label_tournament` |
| `UnderLine` | **16** | **142** | **880** | **4** | `base_wh` 白 **20%** |
| `Lock` | 0 | 0 | 912 | 144 | `base_wh` 黑 50%，内含 80×92 锁 |
| `UIPartsMusicCollaborationRibbon` | 0 | −20 | 856 | 40 | 联动缎带（行顶外侧） |

要点：

- 行高 **144**、无间距、无圆角、无卡片底——列表本身**没有背景块**，
  分隔只靠 880×4 的白 20% 下划线（左右各留 16）。
- 选中是**整行铺 `#FF55AA`**（`HighlightPanel`），不是描边。
- 左侧顺序固定：**难度圆徽章（16..112）→ 曲绘（128..224）→ 文本块（238 起）**。
- 文本块宽 617，右边界 855；再往右 855..912 空着。
- ⚠ 上表 `Title` / `Creator` / `Vocal` 的 y（15 / 70 / 110）是 **prefab 里的框位**，
  三框互相重叠、`Vocal` 框还越过行底 144 —— 说明**字的实际落点由 cell 的代码排布**
  （RE.md §5「anchoredPosition 常是占位值」那条同样适用）。
  尺寸与 x 可信（238 / 243 起、617 宽），**竖向 y 不要照抄**。
  示意图里这三个框画成虚线，就是为了标出这一点。

---

## 4. 与两视图共用的顶栏零件

都在 `MusicSelectList/ComponentRoot` 下、同一条 y≈28 的带子上：

| 零件 | 左 | 上 | 宽 | 高 |
|---|---|---|---|---|
| `UIPartsSearchField`（搜索） | 196 | 28 | 760.8 | 72 |
| `ChangeViewButton`（视图切换） | 972 | 28 | 200 | 72 |
| `FilterButton`（筛选圆钮） | 1380.3 | 27 | 72 | 72 |
| `UIPartsDropdown`（排序） | 1476.5 | 36 | 280 | 56 |
| `MusicSelectUnitTabList`（左页签） | 44 | 32 | 136 | 1016 |

搜索框右缘 956.8 → 切换钮左缘 972，**间距 15.2**；切换钮右缘 1172 → 筛选钮左缘 1380.3，**空 208.3**。

---

## 5. 代码侧事实

### 5.1 枚举

```csharp
// Sekai 命名空间，TypeDefIndex 5576
public enum MusicListViewMode { List = 0, Grid = 1 }
```

别和 `MusicSelect.CellViewMode { Live=0, MV=1, MyList=2, MyListEdit=3 }`（TypeDefIndex 6420）
搞混——那个是"格子里展示什么内容"，与本篇的两视图正交。

### 5.2 记忆

`MusicSelectLastSettingData.MusicSelectViewMode`（字段 `0x1C`）保存上次用的视图，
下次进选曲直接复用。多人选曲有一套平行的 `MysekaiMusicRecordSelectLastSettingData`（`0x14`）。

### 5.3 切换实现

```csharp
// MusicSelect.SwitchListViewMode(MusicListViewMode mode)  RVA 0x647B8C8
SetActiveListView(mode == 0);      // GameObject @ [this+0x28]
SetActiveGridView(mode == 1);      // GameObject @ [this+0x20]
if (mode == 1) ScrollToGridTop();  // 0x647BC0C
else           ScrollToSelected(); // 0x647B9B8
[this+0x90] = mode;
```

即：**两个内容根整体 `SetActive` 互斥**，不是同一容器换 prefab。
`MusicSelectGridView` 与 `MusicSelectListContent` 各自带 `CanvasGroup`/`Canvas`
（grid 那层 `m_SortingOrder: 99`）。

### 5.4 池化

`MusicSelectGridView` 实现 `LoopScrollPrefabSource` / `LoopScrollDataSource`，
常量 `FIXED_CELL_COUNT = 18`、`FIXED_COLUMN_COUNT = 3`；
列表侧是 `LoopScrollRect`（`OffSnapTypeCalc`、`CreateViewItemFirstPositionType` 都是 1）。

---

## 6. 对我们的落地提示

1. **两套 cell 不能合并**：列表行 912×144（横向文字块），网格格 224×224（纯曲绘），
   连曲绘尺寸都不同（96 vs 224）。若共用一份数据，必须各自一套绘制。
2. 网格是 **3 列 / 格 224 / 间距 40 / 左内边距 30**，列距 264；列表是 **1 列 / 行 144 / 间距 0**。
3. 切换钮**显示目标视图**（当前 List 就显示「ジャケット」），这一点最容易做反。
4. 选中态两套完全不同：列表是**整行 #FF55AA**，网格是**外扩 22 的 268 白框 + 20% 白洗**。
5. 网格那层有 **RectMask2D 软边 88**（上下淡出），列表没有。

---

## 7. 证据与复现

日服 7.1.0（`libil2cpp_arm64.so` + `GameData`），AssetRipper headless @ `127.0.0.1:17654`：

```bash
cd /d/Tools/rea/work/jp
# 1) 两套 cell + 页面的 RectTransform 树
python ms_geom.py 1125 grid_cell     # MusicSelectGridCell
python ms_geom.py 1121 ms_row        # MusicSelectSingleListCell
python rect_resolve.py 1125          # 换成绝对矩形（y 换向下）
python rect_resolve.py 702           # 整个选曲列表层

# 2) 每个节点的 sprite / 颜色 / 字号
python prefab_style.py 702 freelive_style.tsv
python prefab_style.py 1121 row_style.tsv
python prefab_style.py 1125 grid_style.tsv

# 3) 关键组件的 YAML（GridLayoutGroup / CustomImage / CustomTextMesh）
python go_yaml.py '{"C":{"B":{"P":[]},"I":3250}' 89     # GridLayoutGroup 真值
python go_yaml.py '{"C":{"B":{"P":[]},"I":3250}' 22     # 切换钮

# 4) 代码侧
python q.py MusicListViewMode MusicSelectGridCell MusicSelectGridView
python ../../../../Dev/CppSekai/.workbuddy/tools/il2cpp_disasm.py \
  "D:/Tools/rea/work/jp/libil2cpp_arm64.so" --range 0x5104B50 0x5104BE0   # SetupContents / OnChangeMode
python .../il2cpp_disasm.py "D:/Tools/rea/work/jp/libil2cpp_arm64.so" --range 0x647B8C8 0x647B9DC  # SwitchListViewMode
```

产物（都在 `D:\Tools\rea\work\jp\`）：

| 文件 | 内容 |
|---|---|
| `grid_cell.txt` / `grid_cell.json` | 网格 cell 的树与裸 RectTransform |
| `grid_style.tsv` | 网格 cell 每节点的 sprite/color/字号 |
| `row_style.tsv` / `row_rects.txt` | 列表行同上（含绝对矩形） |
| `freelive_layout.tsv` / `freelive_style.tsv` | 选曲列表层 702 的 96 个组件 |
| `ms_freelive.rects.json` | 702 的绝对矩形表 |

示意图：[`docs/select-viewmode.png`](docs/select-viewmode.png)（`gen_select_viewmode.py` 生成）。

---

## 8. 还没取证 / 容易误判

- **prefab 的 `m_IsActive` 拿不到**：AssetRipper 的 `/Assets/View` 不给 GameObject 的激活位
  （GO 的 `/Assets/Yaml` 是 404，RE.md §5 已记）。所以"prefab 里默认显示哪个视图"没量到，
  只能确定运行时由 `SwitchListViewMode` 二选一。
- **`MVMode` 里 3 条标签 / `ClearStatus` 里 6 颗图标 / 网格 `MVMode` 竖排**，
  在 prefab 里都是**完全重叠**的，排布由运行时组（`LayoutGroup` 或代码）完成；
  本次没有把那段运行时代码啃下来，只给了容器与单件的尺寸。
- `Cover` / `dummy` 两个暗色节点的显示条件未取证（§1.2 末）。
- `ScrollToGridTop`（`0x647BC0C`）与 `ScrollToSelected`（`0x647B9B8`）只看过调用点，
  没反汇编——"切换后滚到哪"这件事本文不下结论。
- 列表行的 `Title` / `Creator` / `Vocal` 三个文本框在 prefab 里互相重叠且 `Vocal` 越过行底，
  可见字位由代码排布（§3.2 末尾）；本文只保证**尺寸与 x 起点**，y 值仅作框位记录。

---

## 9. 我们这边的实现（2026-11-28）

`game/SongSelect.cpp`：`drawSongSelect()` 里多了一条 `gridMode` 分支，两套绘制互斥。

| 位置 | 做法 |
|---|---|
| 状态 | `UserSettings::selectViewMode`（0 列表 / 1 封面），落盘在 `userdata.json` 或 `profiles/<id>.json` 的 `settings.selectViewMode`；`main.cpp` 在它变化时 `persistUserData()`（和 `sortMode` / `groupMode` 同一条路） |
| 切换钮 | 顶栏 (972,28) 200×72 白胶囊 + `btn_viewList_lgr` / `btn_viewJacket_lgr`（两者原生 40×38，画 29.4×28），字 28px `#444466`；**标签用中文「歌单」/「封面」**（原作是「リスト」/「ジャケット」），两个字的标签比原作短，所以图标 + 14px 间距 + 文字**整组在胶囊里居中**；**按钮显示目标视图**，和原作 IL 一致 |
| 网格几何 | 第一列左缘 286.4、格 224、间距 40、列距 264（全部 × `k`），每行三格 |
| 网格滚动 | 自由滚动 + 惯性 + 夹在 `[0, contentH-viewH]`；点格选中（松手、位移 < 8px 才算），滚轮一格 = 一行 |
| 网格选中态 | 格内 20% 白洗 + 外扩 22 的 268 白框；难度标是左上 56×56 的**贴角块**（染 `kDiffColors[难度]`）+ 当前难度定数，**只有右下角是 16 圆角、另外三个角是直角**（`bg_base_corner_r16_wh` 那族贴图的用法） |
| 键盘 | 封面视图下 ↑/↓ 走一行（±3 首），其余按键语义不变 |
| 切换时的滚动 | 进封面视图把当前曲所在行居中；切回列表重新居中当前行（`listResync`） |

**故意没做**（原作格子里有、我们暂时没画）：格内的 MV 三连标签、收藏钮、底部通关图标带、
空位格（`Empty`）、切视图的淡入淡出、以及网格层的 `RectMask2D softness 88` 上下软边。
数据都在 §2.2 的表里，要补直接照抄。

无头回归（`--screenshot` 是确定性的）：

```bash
# 切视图（按钮在 1072,64 一带；假点击在 uiClock>3s 时注入）
CPSEKAI_FAKE_CLICK=1072,64 CPSEKAI_VIEW_DEBUG=1 \
  ./cppsekai.exe --screenshot grid.png --width 1920 --height 1080 --screenshot-time 5
# 日志应出现：[select] view mode -> grid / [select] view mode=1
# 点某一格（格心，例如第二列第一行）
CPSEKAI_FAKE_CLICK=700,300 ./cppsekai.exe --screenshot pick.png --screenshot-time 5
```
