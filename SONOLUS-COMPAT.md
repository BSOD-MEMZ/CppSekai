# SONOLUS-COMPAT.md — Sonolus 谱面兼容（Next-SEKAI / NextRUSH+ / OpenSekai）

> 2026-12-06。**这是方案 + 实测记录，不是已完成的功能**。游戏本体还没有接；
> 目前只有 `.workbuddy/tools/sonolus2sus.py` 这个离线转换器，能把 LevelData 转成
> CppSekai 能直接打的 SUS。
>
> 结论：**Next-SEKAI 系可以靠"LevelData → SUS"接进来，有损但能玩**；
> **OpenSekai 比它简单得多**，因为它的 `score.json` 就是 PJSK 内部的
> score-maker 格式。

---

## 0. 一句话结论

| 目标 | 难度 | 做法 | 状态 |
|---|---|---|---|
| **Next-SEKAI / NextRUSH+** | 中 | LevelData → SUS（本仓库转换器） | ✅ 已跑通真实谱 |
| **cubeww/OpenSekai + atlas 的 `score.json`** | 低 | score.json ≈ PJSK 内部格式 → SUS | ✅ 已验证能读 |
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
| 变速 | 无（只有 TIL 视觉） | `#TIMESCALE_GROUP` | `speedRatio` | 同左 |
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
| `#TIMESCALE_GROUP` / `#TIMESCALE_CHANGE` | **忽略**（只影响滚动速度，不影响判定时间） |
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

- 输入：`.json` / `.json.gz` / `.nsld`，或 `.scp` / `.nxsp` / `.oskp` 这类 zip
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

### 有损清单（转换器会打 warning）

1. **变速组**：标记忽略。判定时间正确，但整张谱匀速滚动（原引擎会加速/减速）。
2. **曲线 / 跨轨长条**：slide 通道能表达跨轨，但曲线会变成点之间的直线。
3. **DamageNote / Fake\***：直接丢弃。
4. **AnchorNote**：写 type 5，不参与判定（它本来就不判）。
5. **Skill / Fever**：丢弃（CppSekai 没有技能系统）。
6. **超出 12 轨的 lane**：夹到 2..13。
7. **guide / SimLine**：丢弃（纯装饰）。
8. **动态舞台 / elevation**：当前只警告，音符仍按平面转。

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

## 8. 接进游戏的路线（还没做）

| 阶段 | 内容 | 估时 |
|---|---|---|
| **P1** | 把 `sonolus2sus.py` 的逻辑搬进 C++（`platform/SonolusImport.cpp`），输出内存 SUS 字符串喂 `loadSusTextPrecise` | 3–5 天 |
| **P2** | 选曲界面认 `charts/sonolus/**`、`--sonolus <path>`、解包 `.scp`/`.oskp` | 3–5 天 |
| **P3** | OpenSekai `score.json` 直读（比 P1 还简单，可以并到 P2） | 1–2 天 |
| **P4** | 视觉提示："这张谱是 Sonolus 导入的，变速/曲线已降级" | 0.5 天 |

**不做**：Sonolus 服务器浏览（会破坏"游戏本体没有网络代码"这条）、
任意 engine 适配、曲线长条渲染。

---

## 9. 参考

- Sonolus LevelData 规格：<https://wiki.sonolus.com/level-specs/resources/level-data>
- Next-SEKAI 引擎：<https://github.com/Next-SEKAI/sonolus-next-sekai-engine>
- NextRUSH+ 兼容基线（atlas 文档）：<https://github.com/Whirlw/opensekai-atlas/blob/master/docs/architecture/next-rush-compatibility.md>
- OpenSekai 曲包格式：<https://github.com/Whirlw/opensekai-atlas/blob/master/docs/architecture/chart-package.md>
- 现成的转换库（GPLv3，C++ core + Python 绑定，可作对照，不是依赖）：
  <https://pypi.org/project/rg-converters/>
