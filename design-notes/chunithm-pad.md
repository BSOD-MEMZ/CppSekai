# 中二节奏手台（CHUNITHM 手台）

> 2026-12-06。加这个功能时手上没有实机，键位来自 GitHub 上的开源固件源码；
> 只验证到"判定层 + 模拟按键"这一层，**没有实机手感/延迟数据**。
> 索引与入口：[`AGENTS.md`](../AGENTS.md) → 「设计笔记」。

> ## ⚠️ 2026-12-09：整套 UI 已隐藏，行为也停用了
>
> 没有实机、只有源码级验证，摆出来等于让玩家当测试员，所以这一轮把**所有跟手台
> 有关的界面**从游戏里下掉了：
>
> - 设置 → 演奏 → 输入 里的「中二节奏手台」复选框 + 它下面那行提示；
> - 按键映射卡片里的「Flick 键」那一行 + 手台说明块（卡片高度跟着从 540 回落到 440）。
>
> 开关是 `main.cpp` 匿名命名空间里的 **`constexpr bool kShowChuniPadUi = false;`**
> —— 代码一行没删，改回 `true` 就全回来。**隐藏时行为也停用**（那两处按键处理都
> 前置了这个常量），所以老存档里 `chuniPad: true` 不会继续偷偷接管 24 个轨道键和
> 11 个 AIR 键；`flickKey` 同理，绑过的键不再触发 Flick，值仍留在 `userdata.json`。
>
> 本文下面几节是 2026-12-06 的原样记录（键位表、判定语义、验证方法都没变），
> 只是 §5 里写的"界面在哪"现在要先打开那个常量才成立。复验过实机之后再放出来时，
> 记得把 README 的两条 FAQ、`design-notes/right-click-keymap.md` 里 Flick 行那段
> 一起改回去。

## 1. 手台在 PC 上长什么样

CHUNITHM 的街机接口是 segatools 的 `chuniio`：**32 个触摸格 + 6 路 AIR 红外**，
格子带 0..255 压力值。家用手台/自制固件的输出方式不止一种：

| 方式 | 代表 | PC 看到的东西 | 我们支持吗 |
|---|---|---|---|
| **键盘 HID（NKRO）** | Sucareto 的 `ChuniKeyController`、`chu_pico` 的 `hid nkro` 模式、廉价"抬手乐" | 一块键盘，一个触摸格 = 一个键 | **是**（本文） |
| HID joystick | `whowechina/chu_pico`、`CrazyRedMachine/RedBoard` | 16 按钮 + 4 个 8-bit 轴，32 格压在轴位里 | 否（要自己解 HID 报告） |
| 串口 / UDP | Sucareto 串口版、`chunithm-vcontroller` | 虚拟街机 IO | 否 |
| 厂商私有 HID | Tasoller / Yuancon 等 | 自定义报告，要 `slidershim` | 否 |

所以"支持手台"= 支持**键盘固件**：游戏里多一层固定键位，把触摸格当 12 键用。
菜单里这层不生效，那些键仍然是普通键盘。

## 2. 固件的键位（两个事实标准）

32 键固件（UMIGURI 默认布局，`chu_pico` 的 `NKRO_KEYMAP` 与它一致）：

```
上排  1 Q 2 W 3 E 4 R 5 T 6 Y 7 U 8 I
下排  A Z S X D C F V G B H N J M K 9
```

16 键固件（Sucareto `KeyCode[26]`）只用上面那一排的 16 个键：

```
1 Q 2 W 3 E 4 R 5 T 6 Y 7 U 8 I
```

两排都是**左起 16 列**，上排/下排同一列在街机里是同一个轨道的上下两个传感器。
`main.cpp` 里按 **scancode** 认这些键（不是 keycode）：固件发的是物理位置，
中文输入法/键盘布局不该把这排键的 keysym 改掉。

## 3. 16 列 → 12 轨：取中间 12 列（上下排同列）

PJSK 只有 12 轨。映射取**第 3~14 列**：

| PJSK 轨 | 1 | 2 | 3 | 4 | 5 | 6 | 7 | 8 | 9 | 10 | 11 | 12 |
|---|---|---|---|---|---|---|---|---|---|---|---|---|
| 上排 | `2` | `W` | `3` | `E` | `4` | `R` | `5` | `T` | `6` | `Y` | `7` | `U` |
| 下排（32 键） | `S` | `X` | `D` | `C` | `F` | `V` | `G` | `B` | `H` | `N` | `J` | `M` |

- 中间 12 列的间距是均匀的，和 PJSK 12 轨的均匀间距对得上；把 16 列硬压成
  12 轨会出现"有的轨 1 个键、有的轨 2 个键"，手感更差。
- 外侧 4 列（上排 `1 Q 8 I`，下排 `A Z K 9`）留空，正好是「空键」——可以在
  按键映射里把 Flick 绑上去。
- **下排同列映射到同一轨**，因为真手台的上/下排本来就是同一个轨道的两个传感器。
  只映射上排的话，32 键玩家按下排会掉进默认 12 键（`Z S X D …`），整排错一列，
  比不响应更糟。
- 副作用：**下排的 `F` / `H` 在演奏中是轨道键**，不再是全屏 / 设置。这是必要的
  —— 手台的 F/H 就在下排中间。手台处理段因此排在热键之前；暂停 / 菜单里不接管，
  那时 `F` / `H` 仍然是原功能。手台键位和默认 12 键都不重叠的键（`1 Q 8 I` 那类）
  不受影响。

## 4. Flick = 空键

手台只有离散触摸格，做不出 PJSK 的滑动方向。替代方案是**一键 Flick**：

- 手台固件的 **AIR 键**自动就是 Flick（两家固件的 AIR 键不一样，取并集：
  Sucareto 的 `/ . ' ; ] [`，`chu_pico` 的 `0 O L P , .`）。AIR 本来就是抬手，
  和 Flick 的语义最接近。
- 没有 AIR 键的固件，在 **设置 → 演奏 → 按键映射 → Flick 键** 里绑一个空键
  （例如手台外侧的 `1 / Q / 8 / I`）。这个键对普通键盘也生效，所以键盘玩家
  想补左右 Flick 也可以绑。
- 按下 Flick 键走 `JudgementEngine::flickAny()`：
  - 在**当前时间上最近**的一个待判 Flick（kind 2）里挑一个，只要求它落在
    自己的 BAD 窗口内；同帧并列时先清早的、再清靠左的。
  - **不看轨、不看方向**。官方方向判定是 `dot(v, noteDir) >= 0`，给一个
    `(0,0)` 的"无方向"向量时左/右箭头都成立，所以不会被降成 GREAT。
  - 双押 Flick 需要**按两下**（一下清一个）；三押同理。这是"一个空键"的代价，
    但比整首歌打不了 Flick 强。
  - 长条的 **Flick 尾判**也算候选：手台做不出"按住再甩"，没有这一条的话
    这种长条必 MISS。它仍然遵守官方"甩的时机至少比尾判晚 1/120s"的规则。
- 和 **设置 → 判定 → Flick 视作 Tap** 的区别：那个是把 Flick 变成 Tap（任何
  按键/触摸都能清），这个是单独一个键、且只有这个键能清；两者可以同时开。

判定层是 `game/Judgement.cpp` 的 `flickAny()`，键位层是 `main.cpp` 的
`kChuniLaneKeys` / `kChuniFlickKeys` / `isChuniFlickScancode()`。

## 5. 设置与存档

- `UserSettings::chuniPad`（默认 **关**）：**设置 → 演奏 → 输入 → 中二节奏手台**
  （2026-12-09 起这一项隐藏，见文件头；下面这些行为要 `kShowChuniPadUi = true` 才生效）。
  只在 `state == Play && !paused && !autoPlay` 时接管那 24 个轨道 scancode
  （上排 12 + 下排 12）和 11 个 AIR scancode。
- `UserSettings::flickKey`（SDL_Keycode，0 = 没绑）：按键映射卡片里那一行（同样隐藏）。
  绑定时拒绝和 12 个轨道键重复的键，也拒绝空格（演奏里空格是暂停）；
  绑轨道键时如果撞上 Flick 键，会把 Flick 键清掉。
- 启动日志一行，接上手台"没反应"时先看它：
  `[settings] chunithm pad=1 flickKey=none`（绑了键就是键名）。隐藏状态下这行打的是
  **实际生效**的值，所以老存档里开着的会显示 `pad=0 flickKey=none`。
- `CPSEKAI_KEY_LOG=1` 时每个手台键多打一行 `[chuni] lane N sc=… t=…` 或
  `[chuni] flick sc=… t=…`，用来确认"键到了、映射对不对"。

## 6. 验证（没实机怎么测的）

1. **判定层探针**：`.workbuddy/tools/chuni_flick_probe.cpp` 直接喂打包的
   HitEvent，覆盖"Tap 不会被误清 / 左箭头能清 / 双押按两下 / 窗口外返回 None"。
   ```
   toolchain/zig014/zig-x86_64-windows-0.14.1/zig.exe c++ -std=c++20 -O2 \
       -I. -Iplatform game/Judgement.cpp platform/Log.cpp \
       .workbuddy/tools/chuni_flick_probe.cpp -o build/chuni_flick_probe.exe
   ./build/chuni_flick_probe.exe     # 12 个 ok
   ```
2. **模拟按键**：合成一张 3 个音符的 SUS（Tap@2s / 左 Flick@4s / Tap@6s），
   用 `PostMessage` 连续按 `2` `/` `U`。日志确认 `2 → lane 1 (sc=31)`、
   `/ → flick (sc=56)`、`U → lane 12 (sc=24)`，`[stats] miss=0`，三个都判上了
   （连续按会落在 BAD 窗口早沿，所以是 GOOD/BAD，不是 PERFECT——这是测试方式
   决定的，不是映射问题）。下排也单独验过：`S`（sc=22）进的是 **lane 1**，
   不是默认 12 键里的 lane 2。
3. **界面**：[`docs/chuni-keymap.png`](../docs/chuni-keymap.png) 是按键映射卡片
   （12 个轨道格 + Flick 行 + 手台说明）；设置页的复选框在同一张截图左下。
   `CPSEKAI_KEYMAP=1` 启动即开这张卡，配合 `--screenshot` 可复现。
   **2026-12-09 起这张截图已经和现在对不上了**（Flick 行和说明块隐藏）：要复现
   原样先把 `kShowChuniPadUi` 改回 `true`。

## 7. 边界 / 没做的事

- **下排的 F/H 在演奏中是轨道键**（见 §3），不再是全屏 / 设置；暂停之后恢复。
- **不认别的固件键位**：JAHNAN00 那套 `A..Z 4..9`、Yuancon 的 `B A 9 8 ...` 都和
  UMIGURI 不同。这类固件要么刷成 UMIGURI 布局，要么在按键映射里手动改。
- **没有模拟量**：所有键盘固件都是离散的 32 格，滑条（trace/friction）仍然靠
  "按住对应的轨"来覆盖；跨轨滑动要靠手台固件自己把中间格也发出来。
- **没有实机**：AIR 键的 scancode 并集、手感、延迟都只到源码/模拟层。
  真机到手后优先复验：`/` 和 `0 O L P , .` 是否真的按预期发键、32 键固件的
  上排是否与 16 键一致。
- **`UI-STRINGS.md` 这一轮没重跑**：生成器的 `SECTIONS` 行号区间还是 2026-11-18
  的树，直接跑会把 300 多条旧字符串甩进「未归类」（实测 325 unclassified），
  反而更差。新增的 5 条字符串在 `main.cpp` 的「中二节奏手台」复选框、它下面那行
  提示，以及按键映射卡片的 `Flick 键` / 说明块；下次给生成器重新锚定行号时一起收。
  **2026-12-09 起这 5 条已经是死字符串**（界面隐藏），清单里那几行留着只是提醒
  "代码里还有这一段"，别拿它们当"现在会显示给玩家"的依据。

## 8. 来源

- [Sucareto/Arduino-Chunithm-Controller](https://github.com/Sucareto/Arduino-Chunithm-Controller)
  —— `ChuniKeyController.ino` 的 16 触摸 + 6 AIR `KeyCode[26]`（仓库无 LICENSE 文件，
  只取了键位表，没有复制代码）。
- [whowechina/chu_pico](https://github.com/whowechina/chu_pico) —— 32 键与
  `NKRO_KEYMAP "1aqz2swx3dec4frv5gtb6hyn7jum8ki90olp,.[]\\"`（CC BY-NC 4.0，
  只取键位事实）。
- [UMIGURI 默认键位说明](https://blog.pinapelz.com/blog/umiguri/) —— 32 键上/下排的
  图片对照。
- [segatools `chuniio/chuniio.h`](https://github.com/djhackersdev/segatools/blob/master/chuniio/chuniio.h)
  —— 32 格 + 6 路 AIR 的官方接口形状（本功能没有实现 chuniio，只用来理解手台）。
- [CrazyRedMachine/RedBoard](https://github.com/CrazyRedMachine/RedBoard) ——
  joystick 协议（本功能不读它，列在这里说明为什么没走 HID 轴那条路）。
