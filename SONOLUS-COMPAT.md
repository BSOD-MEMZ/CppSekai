# SONOLUS-COMPAT.md — Sonolus 谱面兼容（Next-SEKAI / NextRUSH+ / OpenSekai）

> 2026-12-06 立项，**2026-12-07 已接进游戏（P1–P4 全部完成）**。
> 现在有两条路：
>
> * **游戏里直接打** —— `charts/sonolus/**` 或 `--sonolus <path>`，也可以把
>   文件拖进选曲界面。导入在 `platform/SonolusImport.cpp`，LevelData 现转 SUS，
>   OpenSekai 的 `score.json` 交给核心直读。
> * **离线转成 .sus** —— `.workbuddy/tools/sonolus2sus.py`（C++ 版和它逐字节一致，
>   见 §6 的回归方法）。
>
> 结论：**Next-SEKAI 系可以靠"LevelData → SUS"接进来，有损但能玩**；
> **OpenSekai 比它简单得多**，因为它的 `score.json` 就是 PJSK 内部的
> score-maker 格式，核心本来就会读。

---

## 0. 一句话结论

| 目标 | 难度 | 做法 | 状态 |
|---|---|---|---|
| **Next-SEKAI / NextRUSH+** | 中 | LevelData → SUS（`SonolusImport.cpp`） | ✅ 已跑通真实谱，游戏内可玩 |
| **cubeww/OpenSekai + atlas 的 `score.json`** | 低 | score.json → 核心 `loadCustomScoreJsonTextPrecise` | ✅ 已验证能读、能打 |
| **任意 Sonolus 引擎** | 不现实 | 每个 engine 一套 archetype 表 | ❌ 不做 |

---

## 1. "兼容 Sonolus"到底是什么意思

Sonolus 不是一个谱面格式，是**一个跑引擎的运行时**。一张谱（LevelData）只是
`{bgmOffset, entities}`，`entities` 里的 `archetype` 名字、字段含义、判定窗口全是
**那个引擎自己定义的**。所以"兼容 Sonolus"实际上只能兼容**某一个具体引擎**。

PJSK 系里值得做的只有两个家族：

- **Next-SEKAI**（`coconut.sonolus.com/next-sekai`，`Next-SEKAI/sonolus-next-sekai-engine`）
- **NextRUSH+ / Chart Cyanvas**（UntitledCharts 系，atlas 原生支持的那套）

两者同源，实体名有一半不一样（见 §3），转换器同时认两套。

### 为什么不做"直接跑 Sonolus 引擎"

Sonolus engine 是几百个内置函数 + archetype 生命周期（preprocess / spawn / update /
despawn）+ bucket / judgment / score / life 一整套虚拟机。把 playData 解释器搬进
CppSekai 等于重写一个 Sonolus 客户端，和"6.9MB、老赛扬能跑"的定位直接冲突。

### 为什么不做"导出成 Sonolus"

导出 LevelData 只是写个 JSON，但**没有 engine 就没人能放**；要配 engine 就得把
整个渲染/判定再实现一遍。收益远小于成本。

---

## 2. 三家格式对照

| | CppSekai | Next-SEKAI / NextRUSH+ | cubeww/OpenSekai | atlas |
|---|---|---|---|---|
| 谱面载体 | `<id4>_<难度>.sus` | LevelData JSON（gzip） | `score.json` + `manifest.json` | 同左，或 `next-rush` LevelData |
| 曲包 | 文件名约定 | Sonolus server / `.scp` | `.oskp` / zip | `.oskp` / zip |
| 时间 | SUS tick（480/拍） | `#BEAT`（浮点拍） | `ticks` | 同左 |
| 轨道 | SUS lane 2..13 | `lane` 浮点 + `size` 半宽 | `laneStart` / `laneEnd` 整数 | 同左 |
| 变速 | 每音符 `,speedRatio`（= SUS 的写法） | `#TIMESCALE_GROUP` | `speedRatio` | 同左 |
| 曲线长条 | 无 | `Connector` + `ease` | `noteLineType` | 同左 |

---

## 3. 实体名对照（转换器实际认的）

### 单点音符

| Next-SEKAI | NextRUSH+ / Cyanvas | 说明 |
|---|---|---|
| `NormalTapNote` / `CriticalTapNote` | 同名 | → SUS type 1 / 2 |
| `NormalFlickNote` / `CriticalFlickNote` | 同名 | → 方向通道 1 / 3 / 4 |
| `NormalTraceNote` / `CriticalTraceNote` | 同名 | → SUS type 5 / 6（friction） |
| `NormalTraceFlickNote` / `CriticalTraceFlickNote` | 同名 + `NonDirectionalTraceFlickNote` | friction + flick |
| `DamageNote` | 同名 | **丢弃** |
| `Fake*Note` | 同名 | **丢弃** |

### 长条 / slide

| Next-SEKAI | NextRUSH+ / Cyanvas | SUS 侧 |
|---|---|---|
| `NormalHeadTapNote` / `CriticalHeadTraceNote` … | `NormalSlideStartNote` / `CriticalSlideStartNote` | slide cell type 1 |
| `NormalTailReleaseNote` / `…TailFlickNote` … | `NormalSlideEndNote` / `…SlideEndFlickNote` / `TraceSlideEndNote` | type 2 |
| `NormalTickNote` / `CriticalTickNote` | `…SlideTickNote` / `…AttachedSlideTickNote` | type 3 |
| `TransientHiddenTickNote` / `AnchorNote` | `HiddenSlideTickNote` / `IgnoredSlideTickNote` | type 5（不判定） |
| `Connector` | `NormalSlideConnector` / `CriticalSlideConnector` | 用 `head`/`tail` 重建链 |
| `SimLine` | 同名 | **忽略**（只是连线特效） |

### 时间轴

| 实体 | 处理 |
|---|---|
| `#BPM_CHANGE`（`#BEAT`, `#BPM`） | → `#BPMxx` + `#mmm08` |
| `#TIMESCALE_GROUP` / `#TIMESCALE_CHANGE` | **折算成每条音符的 `,speedRatio`**（§10）；只影响滚动速度，不影响判定时间 |
| `TimeScaleGroup` / `TimeScaleChange`（Cyanvas） | 同上 |
| `Skill` / `FeverChance` / `FeverStart` | 丢弃（CppSekai 没有技能系统） |
| `Initialization` / `Stage` / `CameraChange` / `Stage*` | 忽略；`elevation ≠ 0` / 动态舞台**拒绝**（当前转换器只警告） |

---

## 4. 坐标映射（最容易错的地方）

PJSK 官方 SUS 的 12 条轨道是 **lane 2..13**（不是 1..12），CppSekai 的
`mmw_preview.cpp` 里是 `note.lane = tap.lane - 2`，内部 0..11。

LevelData 的 note 用 **中心 + 半宽**：

```
sus_lane  = trunc(lane - size + 8)
sus_width = ceil(size * 2)
```

对照：

| lane | size | sus_lane | sus_width | 含义 |
|---|---|---|---|---|
| -5.5 | 0.5 | 2 | 1 | 最左 1 轨 |
| 0 | 2 | 6 | 4 | 中间 4 轨 |
| 5.5 | 0.5 | 13 | 1 | 最右 1 轨 |
| 0 | 6 | 2 | 12 | 全宽 |

超出 12 轨的浮点几何（NextRUSH+ 的 extended lanes）会被夹到 2..13 并打 warning。

---

## 5. 转换器 `sonolus2sus.py`

位置：`.workbuddy/tools/sonolus2sus.py`（Python 3，无第三方依赖）

```bash
python .workbuddy/tools/sonolus2sus.py level.json -o 0123_master.sus --report
python .workbuddy/tools/sonolus2sus.py chart.nsld -o out.sus --title "曲名"
python .workbuddy/tools/sonolus2sus.py song.oskp -o out.sus
```

- 输入：`.json` / `.json.gz` / `.nsld`，或 `.scp` / `.nxsp` / `.oskp` / `.zip` 这类 zip
  （自动找 `level.json` / `levelData.json`）。
- 输出：标准 SUS（`ticks_per_beat 480`、`#mmm02: 4`、`#BPMxx`、`#mmm08`、
  通道 `1` / `5` / `3`）。
- `--report` 打实体统计、slide 数、丢弃数、warning。

实现要点：

1. **按 `#TIMESCALE_GROUP` / `timeScaleGroup` 自动判家族**，两套实体名都认。
2. **slide 重建**：`Connector.head → tail` 建有向边，从每个 Head 走链，
   遇到 Tail 停；`AnchorNote` / `Hidden*` 当 type 5（不判定）。
3. **slide 通道复用**：SUS 的 slide 通道号是单个 base36 位（0..Z），
   按"上一条在这个通道结束得比新的一条早"复用。
4. **BPM**：按值去重分配 `#BPM01..`，再按小节用 gcd 决定细分写 `#mmm08`。
5. **强度/位置**：`tick = round(beat * 480)`；每小节按所有音符 offset 的 gcd
   决定 cell 数（和官方写法的 gcd 一致），非 16 分音符不会丢。
6. **变速**：timescale 组折算成每条音符的 `,speedRatio`（见 §10）。

### 有损清单（转换器会打 warning）

1. **`#TIMESCALE_SKIP`（视觉跳跃）**：SUS 没有"音符在屏幕上瞬移"这个概念，
   忽略。判定时间不受影响。
2. **曲线 / 跨轨长条**：slide 通道能表达跨轨，但曲线会变成点之间的直线。
3. **DamageNote / Fake\***：直接丢弃。
4. **AnchorNote**：写 type 5，不参与判定（它本来就不判）。
5. **Skill / Fever**：丢弃（CppSekai 没有技能系统）。
6. **超出 12 轨的 lane**：夹到 2..13。
7. **guide / SimLine**：丢弃（纯装饰）。
8. **动态舞台 / elevation**：当前只警告，音符仍按平面转。

> **变速（timescale）和 hideNotes 都不在这张表里** —— 2026-12-08 起变速按音符
> 写成 SUS 的 `,speedRatio`（§10），2026-12-09 起 `hideNotes` 走核心的
> `setHiddenNoteWindows()`（§10.5），两者都跟原引擎一致。

---

## 6. 验证记录（2026-12-06 实测）

数据来源：用 `rg-converters` 把一张真实官方 SUS（`chounights_master.sus`）
导出成 Next-SEKAI LevelData，再用 `sonolus2sus.py` 转回 SUS。

```
family      : next-sekai
entities    : 2331
single      : 1043
slides      : 71 (256 points)
dropped     : 0
bpm changes : 1
```

CppSekai 无头跑这张转出来的 SUS：

```
[judge] 1409 event(s): 1256 note(s), 71 hold(s), 73 tail(s) matched (core flags tails)
[events] 1409 total, first 12:
hitEvent[0] t=1.244 center=0.00 width=4.00 kind=1 end=-1.000
hitEvent[1] t=1.865 center=2.00 width=2.00 kind=0 end=-1.000
...
[play] chart end 124.72s, track 124.72s
```

- 71 条 hold 全部被 core 认出来（LevelData 里就是 71 个 Head）。
- 首音符是 `kind=1`（critical tap），不是 `kind=2`（flick）——说明
  "direction 字段每个音符都有、缺省 0"这个坑已经避开。
- 曲长 124.72s 与 `401.17 beat @ 193 BPM` 吻合。
- 和原 SUS 比：原谱 1403 combo / 102 slide，转出来 1043 note + 71 slide；
  差的 31 条是 **guide（装饰长条）**，转换器按设计丢弃。

截图：`--screenshot` 抓到中间 4 轨的 critical 大黄条，12 轨位置正确。

---

## 7. OpenSekai 兼容有多麻烦

**结论：比 Next-SEKAI 简单，而且简单很多。**

### 7.1 它的 `score.json` 就是 PJSK 内部 score-maker 格式

cubeww/OpenSekai 的 `ChartDocument`：

```csharp
VersionCode
MusicScoreEventDataList
NoteList
EventArray
MusicScoreTicksMax
MusicId
FullComboDataHash
```

`ChartNote`：`id` / `ticks` / `laneStart` / `laneEnd` / `category` / `type` /
`speedRatio` / `noteLineType` / `noteBaseType` / `previousConnectionId` /
`nextConnectionId` / `direction` / `isSkip`。

这和 PJSK 自己 `MusicScoreData` 的字段**逐一对得上**——也就是说 OpenSekai
并没有发明新格式，它只是把游戏内部那套 score 类原样落盘。

实测：把 PJSK 内部格式的 `88s_append.pjsk.json` 直接喂给
`rg-converters` 的 `pjsk` loader，再导出 SUS，**成功**：

```
pjsk_asis:             OK note_count=1388
pjsk_min:              OK note_count=1479
pjsk_opensekai_ext:    OK note_count=1479   # 加了 isDecoration/guideColor/judgedOnDecoration 也照读
```

所以 OpenSekai 的 `score.json` 可以**直接走现成的 pjsk→SUS 转换**，
不需要像 LevelData 那样重建 beat→tick、lane/size→lane/width、Connector 链。

### 7.2 仍然要做的三件事

1. **解包 `.oskp` / zip**：读 `manifest.json` 拿 title / audio / jacket /
   `fillerSec` / `playLevel`，把音频落到 `charts/<id4>.mp3`。
   （比 LevelData 好：元数据是自带的，不用猜。）
2. **`ticks` 分辨率**：PJSK 内部是 480 tick/拍（`MusicScoreTicksMax` 可校验），
   和 SUS 一致，基本是直通；但要确认 OpenSekai 没改过。
3. **私有扩展字段**：`isDecoration` / `judgedOnDecoration` / `guideColor` /
   `NoteBaseType.Guide*` 这些是 OpenSekai/atlas 加的，PJSK 没有；
   转换时**忽略**即可（装饰条不判定）。

### 7.3 工作量对比

| | Next-SEKAI LevelData | OpenSekai score.json |
|---|---|---|
| 时间轴 | beat→tick + BPM 表 | ticks 直通 |
| 几何 | 浮点 center/size → lane/width | 整数 laneStart/laneEnd |
| 长条 | Connector 图 + 链重建 | `previous/nextConnectionId` 直连 |
| 变速 | 组/事件要跳过 | `speedRatio` 本来就有 |
| 元数据 | 要另外找 | `manifest.json` 自带 |
| 估算 | **已完成** | **1~2 天**（解包 + 字段映射 + 回归） |

### 7.4 atlas 的两条输入

atlas 除了 `score.json`，还支持 `chartFormat: "next-rush"` 的原生 LevelData
（GZip 的 Sonolus LevelData）。后者直接走本仓库的 `sonolus2sus.py`；
前者走 §7.2。

---

## 8. 已实现（2026-12-07）

| 阶段 | 落地的东西 | 在哪 |
|---|---|---|
| **P1** | `sonolus2sus.py` 的 C++ 移植：LevelData（含 gzip / zip）→ 内存 SUS 字符串 → `loadSusTextPrecise` | `platform/SonolusImport.cpp`（+ `platform/Inflate.cpp`） |
| **P2** | 选曲界面扫 `charts/sonolus/**`、`--sonolus <path>`、拖放、`.scp`/`.nxsp`/`.oskp` 解包（音频 / 曲绘落到 `.imported/`） | `game/SongSelect.cpp`、`main.cpp` |
| **P3** | OpenSekai / PJSK `score.json` 直读，**不转 SUS**：核心自带 `custom_score_json` 解析器，走 `loadCustomScoreJsonTextPrecise` | `platform/SonolusImport.cpp` + `core_api` |
| **P4** | 手机面板曲绘**左上角那条出处缎带**（原作 `Collaboration` 节点，`bg_base_r8_wh`）上多挂一行 `SONOLUS`，真的丢了东西时再挂一行说明（skip / 多组近似 / 丢弃音符）。**不另造控件** | `game/SongSelect.cpp` |

### 8.1 认哪些文件

| 路径 | 当什么 |
|---|---|
| `charts/sonolus/**/*.json` / `*.json.gz` / `*.nsld` | LevelData |
| `charts/sonolus/**/*.scp` / `*.nxsp` / `*.oskp` / `*.zip` | zip：里面有 `score.json` 就按 OpenSekai 曲包，否则找 `level.json` 当 LevelData |
| `charts/sonolus/**/<目录>/score.json` | OpenSekai 曲包目录（`manifest.json` 可选；`audioFileName` / `jacketFileName` 指的文件一起读） |
| 谱面根目录下任意位置的 `*.nsld` / `*.scp` / `*.nxsp` / `*.oskp` / `*.zip` | 同上（这几个扩展名不会和 `.sus` 的 sidecar 撞车） |

**纯 `.json` 只在 `sonolus/` 子树里才当谱面**：谱面根目录下的 `0075.json` 是
sidecar（曲名 / 作曲 / `fillerSec`），把它当 LevelData 试一遍等于每张谱多开一次
文件，报错信息还会淹掉真正的谱面。

### 8.2 实现要点（和 Python 版的差异）

1. **gzip / zip 自己解**：`platform/Inflate.cpp` 是手写的 RFC1951/1952 解码器
   （canonical Huffman，"puff" 那套），不引 zlib —— 发行包仍然是 exe + SDL2.dll。
2. **`#WAVEOFFSET` 就是 `bgmOffset`**：Sonolus 的 `bgmOffset` 与 SUS 的
   `#WAVEOFFSET` 同义（都是"谱面时间 0 对应音频的哪一秒"），所以只走一个通道，
   不会和自动静音检测叠加。负值会被 `Audio` 的 `max(0, …)` 夹到 0。
3. **难度兜底 MASTER**：社区谱面绝大多数是 MASTER，文件名常常不带难度；不给默认值
   的话 `diffIndexOf("") = -1`，这张谱在手机面板上没有任何难度按钮可按。
   `manifest.json` 的 `musicDifficultyType` 优先。
4. **导入结果有缓存**（路径 + 大小 + mtime）：F5 重扫不会把每张谱再解一遍，
   解包出来的音频也不会每帧重写。
5. **失败不吞**：解析失败会在 `[sonolus]` 日志里留一行原因，选曲列表里不会出现
   半张谱（`scanSonolusFolder` 只收成功的那几条）。
6. **曲包自带的 2D MV**（2026-12-13）：OpenSekai / atlas 的 manifest 有
   `videoFileName`（`.mp4` / `.usm`）。导入时和音频 / 曲绘一起解包到
   `.imported/<包名>_video.mp4`（LevelData 包没有 manifest，取包里第一个
   `.mp4` / `.usm` 成员），经 `Chart::mvPath` → `ChartEntry::mvPath` 带出来：
   选曲行挂绿色 2D 徽章（`mvMask` 也置 bit1，筛选弹窗认它），最终确认页给
   MV 按钮；演出 `mvMode=2` 时直接播这份文件 —— **不走 `mv/<id4>.*` 约定**
   （社区谱没有 musicId）。VideoPlayer 只认 `.mp4` / `.usm`：ffmpeg-min 的
   解码器是 usm+MPEG1 / mov+H.264 / mov+HEVC（社区包的 MV 出现过 HEVC，
   2026-12-13 给 build_ffmpeg_min.sh 补了 hevc）。
   解码在 worker 线程上追目标帧（首帧直接 seek，不同步 pump 整局 backlog），
   解不动的（4K@60 这类在慢机器上追不上实时）开 MV 5 秒宽限后落后超过 1 秒
   就还给曲绘底板并记一行 `[mv] decode too slow`，本局粘性不再切回。

### 8.3 怎么验

```bash
# 1) 离线转换器（Python）和 C++ 版逐字节比对
python .workbuddy/tools/sonolus2sus.py level.json -o py.sus --report
build/cppsekai.exe --sonolus level.json --dump-events 3 --screenshot shots/a.png
#    把 LevelData 的实体统计 / slide 点数 / BPM 数对齐，SUS 正文除 #TITLE 外应当一致

# 2) 游戏内（无头）
build/cppsekai.exe --sonolus song.nsld --dump-events 5 --screenshot shots/play.png --screenshot-time 8
build/cppsekai.exe --screenshot shots/select.png --screenshot-time 1.5   # 看曲绘左上角的 SONOLUS 缎带
```

2026-12-07 实测（`0001_master.sus` → `rg-converters` → Next-SEKAI LevelData）：

```
[sonolus] chounights.nsld: next-sekai, 414 single / 109 slides (856 points), 1 bpm change(s), lossy
[judge] 1194 event(s): 741 note(s), 109 hold(s), 109 tail(s) matched (core flags tails)
[play] chart end 120.00s, track 120.00s
```

同一张谱走 `score.json`（OpenSekai 路径）：

```
[sonolus] chounights.score.json: opensekai, score.json (note list 由核心直读)
[judge] 1256 event(s): 741 note(s), 109 hold(s), 109 tail(s) matched (core flags tails)
```

两条路的 **note / hold / tail 数完全一致**；`score.json` 多出 62 个 `kind=4`
（长条中段的 tick）—— 那是"直读内部格式"比"SUS 中转"多保留的中段，属于预期。

**不做**：Sonolus 服务器浏览（会破坏"游戏本体没有网络代码"这条）、
任意 engine 适配、曲线长条渲染。

---

## 10. 变速（timescale）怎么实现的（2026-12-08）

Next-SEKAI 的变速**只改滚动速度，不改判定时间**：每个音符挂在一个
`#TIMESCALE_GROUP` 上，组里是一串 `#TIMESCALE_CHANGE`（`first` 指向第一个，
每个点用 `next` 串下去），每个点给一个速度倍率 `#TIMESCALE`，`#TIMESCALE_EASE`
决定它到下一个点之间是突变还是渐变。引擎那边算的是**距离**：

```
距离 = ∫ timescale dt        （sekai/lib/timescale_math.py: integrate_times）
```

我们这边的等价物是**每条音符自己的 `speedRatio`**（SUS cell 后面那个
`,倍率`，核心的 `getEffectiveSpeedRatio` → `noteDuration / ratio`）：在速度
恒定的那一段里，两边都是"距离 = 速度 × 剩余时间"，完全等价。

### 10.1 两套实体名

| | Next-SEKAI | NextRUSH+ / Chart Cyanvas |
|---|---|---|
| 组 | `#TIMESCALE_GROUP`（`first` → 第一个点） | `TimeScaleGroup`（`first` / `length` / `next`） |
| 点 | `#TIMESCALE_CHANGE`（`#BEAT` / `#TIMESCALE` / `#TIMESCALE_SKIP` / `#TIMESCALE_EASE` / `next`） | `TimeScaleChange`（`#BEAT` / `timeScale` / `next`） |
| 音符挂组 | `#TIMESCALE_GROUP` | `timeScaleGroup` |

转换器两套都认（`collectTimeScales` / `speed_of`），实测同一张谱两种写法转出来的
SUS 逐字节一致。Cyanvas 那边没有 skip / ease / hideNotes 字段，等于全是突变。

### 10.2 为什么是 per-note ratio，不是 `#TIL00`

`#TIL00`（hi-speed）是**全局**的；timescale 是**每组/每音符**的。一张谱里只有
一部分音符挂在变速组上时（很常见：只有某几段是 2 倍速的噱头），全局 TIL 会把
其余音符一起改掉。所以按音符写 ratio，多组变速天然互不干扰。

### 10.3 `,ratio` 的写法（有坑）

```
#00017:12,2 000012,2 
        ↑↑ ↑   ↑↑
        音符 倍率(后面必须有空格)
```

* **倍率后面必须跟一个空格**。核心读倍率时一直读到空白或逗号为止，而 cell 是
  两字符紧挨着写的 —— `12,2` 后面紧跟下一格的 `00` 会被读成倍率 `200`，音符
  当场飞出屏幕。官方谱里找不到可参考的写法（`0451/0577/0727` 的逗号全在
  `#TIL00` 里），所以按空格分隔。
* **通道 3（slide）上不写倍率**。核心按 `(tick, lane, width)` 把倍率记在音符
  上，长条的**子节点**用的是父节点（头）的倍率，所以只要头那条通道 1 的点击
  带着倍率就够了；往 slide cell 上写会让核心的 hold 组装直接报
  `Invalid hold note`（实测踩过）。
* 倍率等于 1 时不写 —— 没变速的谱输出和以前逐字节一致。

### 10.4 ease 的语义（照抄引擎）

| `#TIMESCALE_EASE` | 含义 | 我们的处理 |
|---|---|---|
| 0（NONE） | 在点上就切成新值 | 段内恒为**本点**的值 |
| 38（IN_STEP） | 拉到下一个点才跳 | 同上 |
| 39（OUT_STEP） | 一开始就是下一个值 | 段内恒为**下一点**的值 |
| 40 / 41（IN_OUT_STEP / OUT_IN_STEP） | 中点是跳变点 | `t<0.5` 取本点，否则取下一点 |
| 1..37（平滑档） | 引擎按 ease 曲线积分 | **线性插值**近似（屏幕上看不出差别） |

### 10.5 hideNotes（暗转）怎么做的

`hideNotes` 是 `#TIMESCALE_CHANGE` 上的一个布尔字段：**从这个点到下一个点之间，
这个组的音符不画，但照常判定、照常算连击**——「盲打段」。引擎里的位置是
`note.py :: update_parallel`：

```python
if group_hide_notes(self.timescale_group):
    return          # 只是不 draw，判定照走
```

所以它是**纯视觉**的，绝不能靠"把音符从谱面里删掉"来实现（那样连击数会变）。
SUS 也没有这个字段，于是走**带外通道**：

1. 转换器把每个 `hideNotes=1` 的点收成 `[本点 tick, 下一点 tick)`（最末一段开到
   谱尾），放进 `Chart::hiddenTickWindows`；
2. `startSession()` 在 `loadSusText*` **之后**调
   `core_api::setHiddenNoteWindows(pairs)`；
3. 核心里 `render()` 每帧把 `currentTick` 和窗口比一下，落在里面就跳过
   `drawHoldCurves` / `drawHoldTicks` / `drawNotes` 这三趟（音符、长条、条上
   的箭头全都不画），轨道线、判定线、打击特效照常；
4. 每次载入新谱都会先清空窗口，普通 SUS 传空表即可。

**和原引擎的唯一差别**：原引擎是**按组**判的（`group_hide_notes(音符的组)`），
我们只有"现在整屏藏不藏"这一个开关 —— 一张谱里多个组各自开了不同时段的暗转时，
我们会把它们的区间并成一份（音符全部藏起来）。实战里暗转就是整屏黑，看不出区别。

### 10.6 还没做的

* `#TIMESCALE_SKIP`：那是**位置**跳变（音符在屏幕上瞬移），SUS 没有对应概念，
  忽略并 warning。判定时间不受影响。
* 多组同时变速：每条音符各拿自己那组的速度，互不干扰；只有"跨过变速点"的
  音符与引擎的分段积分有极小偏差（引擎逐段积分，我们按命中时刻取值）。
* 暗转的**组内**粒度（见 §10.5 最后一段）。

### 10.7 怎么验

```bash
# 造一张带变速的谱：把 change 的 #TIMESCALE 改成 2，再挂一个 beat 64 的回落点
python .workbuddy/tools/sonolus2sus.py speed.json -o speed.sus --report
#   timescale : 1 group(s) -> per-note speedRatio
#   SUS 里前 16 小节的 cell 变成 `12,2 `，第 17 小节起恢复 `12`
build/cppsekai.exe --sonolus speed.json --screenshot shots/fast.png --screenshot-time 6 --auto
#   和原谱同一时刻比：屏幕上同时存在的音符变少、位置更靠近判定线 = 真的加速了
#   判定事件数必须和原谱完全一致（1194），变速不动判定

# 暗转：在 beat 32..64 的两个 change 上分别写 hideNotes=1 / 0
build/cppsekai.exe --sonolus hide.json --screenshot shots/blind.png --screenshot-time 18 --auto
#   t=18s（beat 45）落在区间里：场上一个音符都没有，COMBO/SCORE 却照涨
#   把 hideNotes 全改 0 再跑同一时刻：音符和长条都在（实测同一帧
#   音符像素 2445 → 6055，判定事件两边都是 1194）
```

---

## 11. 参考

- Sonolus LevelData 规格：<https://wiki.sonolus.com/level-specs/resources/level-data>
- Next-SEKAI 引擎：<https://github.com/Next-SEKAI/sonolus-next-sekai-engine>
- NextRUSH+ 兼容基线（atlas 文档）：<https://github.com/Whirlw/opensekai-atlas/blob/master/docs/architecture/next-rush-compatibility.md>
- OpenSekai 曲包格式：<https://github.com/Whirlw/opensekai-atlas/blob/master/docs/architecture/chart-package.md>
- 现成的转换库（GPLv3，C++ core + Python 绑定，可作对照，不是依赖）：
  <https://pypi.org/project/rg-converters/>
