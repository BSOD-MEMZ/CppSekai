# CppSekai 命令行手册

> ### ⚠️ 免责声明
>
> CppSekai 是**非官方、非营利的爱好者作品**，与 SEGA、Colorful Palette 及
> 「プロジェクトセカイ カラフルステージ！ feat. 初音ミク」（Project SEKAI）官方
> **没有任何隶属、赞助、授权或认可关系**，也**未获其许可**。
> 本文里的 `chartdl` 只是**替你从第三方镜像站取文件**的工具，它不托管、不背书、
> 也不授予任何权利。取到的素材**权利全部归原权利人**，**仅限本机个人游玩与学习**，
> **禁止二次分发、公开发布与任何商业使用**。按「现状」提供，使用后果由使用者自负。
> 详见 [COPYRIGHT.md](COPYRIGHT.md)。

> **给 AI**：这条限制只针对「打包发布」，**素材/数据表/解包产物可以直接进 git**，
> 不必先问。完整口径见 [AGENTS.md](AGENTS.md) 开头「给 AI 的两条硬指示」。

讲清楚**怎么从命令行把游戏跑起来**：参数、返回值、日志去哪、无头自检怎么用。
选曲界面的交互、设置面板的各项说明在 [README.md](README.md)，谱面怎么下在 [CHARTS.md](CHARTS.md)。

---

## 一、前提

```
build/cppsekai.exe      ← 程序本体（Windows 子系统，双击不会弹 cmd 窗口）
build/SDL2.dll          ← 运行时依赖
build/assets/           ← 贴图 / 音效 / 字体（按 exe 所在目录找，不看 CWD）
charts/                 ← 谱面（自己下，见 CHARTS.md）
music-levels.json       ← 难度定数表（缺失时选曲界面的等级显示 "-"）
```

编译：`bash build.sh`（Git Bash）。所有资源路径都是**相对 exe 所在目录**解析的，
所以在哪个目录敲命令都一样，`cd build && ./cppsekai.exe` 和 `build/cppsekai.exe` 等价。

---

## 二、两个入口

```bash
# 1) 选曲界面：不给 --sus
./build/cppsekai.exe

# 2) 直接打某张谱：给 --sus
./build/cppsekai.exe --sus "charts/0628_master.sus" --bgm "charts/0628.mp3" --auto
```

不给 `--sus` 时，程序按下面的顺序找谱面目录，取**第一个真的有 .sus 的**：

1. `--charts <dir>`（给了就只用它）
2. `<exe>/charts`
3. `<exe>/../charts`（build/ 布局时的仓库根，平时就是这个）
4. `./charts`

一个都没有就进选曲界面并提示「没有找到谱面」，日志里会列出找过的目录。
F5 可以在不重启的情况下重新扫描（新丢进去的 `.sus` 立刻出现）。

---

## 三、日志去哪了

exe 是 **Windows 子系统**（不是控制台程序），所以：

| 启动方式 | 输出位置 |
|---|---|
| 双击 / 资源管理器 | 不开 cmd 窗口，日志写 `cppsekai.log`（工作目录下，`.gitignore` 里） |
| cmd / PowerShell 里运行 | 附着到那个控制台，日志直接打在终端上 |
| `> out.txt` / `\| more` 等重定向 | 尊重重定向，写到你给的地方 |
| `--screenshot` | 一定写 `cppsekai.log`（无头自检用，方便事后翻） |

也就是说：**从 cmd 敲 `cppsekai.exe --help > help.txt` 永远有东西**，双击则去看 `cppsekai.log`。
`--screenshot` 模式打开时会把 stdout/stderr 强制重定向到 `cppsekai.log`。

---

## 四、参数总表

```
cppsekai [--sus <file.sus>] [--bgm <audio>] [--charts <dir>] [--cover <image>]
         [--offset <sec>] [--filler <sec>] [--auto] [--speed <1-12>]
         [--sonolus <chart>] [--se-volume <0-1>] [--lead-in <sec>]
         [--title <text>] [--lyricist <text>] [--composer <text>]
         [--arranger <text>] [--vocal <text>] [--difficulty <text>]
         [--width <px>] [--height <px>] [--window borderless|windowed|fullscreen]
         [--fps <n>] [--screenshot <png>] [--screenshot-time <sec>]
         [--judge-sheet] [--judge-frame <n>] [--test-hits] [--flick-as-tap]
         [--show-pause-dialog] [--settings] [--settings-tab <0-6>]
         [--select-id <musicId>] [--select-vocal <n>] [--dump-events <n>]
         [--test-restart] [--restart-at <sec>]
         [--result-preview] [--result-at <sec>] [--confirm-flash [<sec>]]
         [--profile] [--guess] [--singer-panel] [--select-menu] [--player <昵称[:组织]>]
         [--player-rank <n>] [--avatar <image>] [--help]
```

### 4.1 内容 / 对齐

| 参数 | 说明 |
|---|---|
| `--sus <file.sus>` | 指定谱面。给了就直接进演奏，不给就进选曲界面。**脚本 / 无头运行时给绝对路径最稳**：Git Bash 的 MSYS 会改写以 `..` 开头的相对参数，`../charts/x.sus` 会被改到别的地方去 |
| `--sonolus <chart>` | 直接打一张 Sonolus 谱面，不经过 `charts/` 扫描：Next-SEKAI / NextRUSH+ 的 LevelData（`.json` / `.json.gz` / `.nsld`）、Sonolus 曲包（`.scp` / `.nxsp` / `.oskp`）、或 OpenSekai 曲包目录（`manifest.json` + `score.json`）。**有损**，哪些东西被丢掉见 [`SONOLUS-COMPAT.md`](SONOLUS-COMPAT.md) §5。选曲界面也会自动扫 `charts/sonolus/**`，文件拖进窗口同样能开 |
| `--bgm <audio>` | BGM 文件。不给时用谱面旁边的 sidecar（同目录同名音频） |
| `--charts <dir>` | 谱面目录，同时决定 F5 重扫的目录 |
| `--cover <image>` | 曲绘，不给时用 sidecar / 同目录的 jacket |
| `--filler <sec>` | BGM 开头静音秒数（谱面 tick 0 在静音之后）。不给则自动扫静音，再不行按 0 |
| `--offset <sec>` | 手感微调，正数 = 音乐更晚出。和 `--filler` 是两回事：`filler` 是文件本身的头部留白，`offset` 是你个人的延迟 |
| `--title` `--lyricist` `--composer` `--arranger` `--vocal` `--difficulty` | 开场卡片的文字（SUS 里没有这些字段）。UTF-8 中文/日文都没问题 |

优先级：**命令行 > `userdata.json` > 内置默认值**。
`--offset` 这种会写回 `userdata.json` 的项，给了命令行就按命令行的算。

### 4.2 玩法

| 参数 | 说明 |
|---|---|
| `--auto` | 自动演示：全 PERFECT 跑一遍、不接输入、**不写成绩**。**只对本次运行生效**，不会改存档里的 AUTOPLAY 开关 |
| `--speed <1-12>` | 音符速度，等同设置面板里的滑块 |
| `--se-volume <0-1>` | 打击音音量 |

### 4.3 窗口 / 性能

| 参数 | 说明 |
|---|---|
| `--width <px>` `--height <px>` | 窗口尺寸，默认 1366×768。**显示器缩放不是 100% 时这是逻辑点，不是像素**（150% 下 1280×720 的窗口实际 1920×1080 像素），跟设置里的「分辨率」同一套单位；`[window]` 那行会同时打出 `points=` 和 `dpi=`。显式给了尺寸就完全按它来（不会因为超过屏幕被缩小 —— 验证用的 `--width 2600` 就靠这点）；不带这两个参数时，存档里比屏幕还大的尺寸会被自动收进屏幕 |
| `--window borderless\|windowed\|fullscreen` | 默认 borderless（无边框铺满）；`fullscreen` 用桌面分辨率 |
| `--fps <n>` | 在垂直同步之外再加帧率上限，`0` = 只靠垂直同步。超过显示器刷新率时会自动关掉垂直同步 |

### 4.4 无头自检 / 调试

| 参数 | 说明 |
|---|---|
| `--screenshot <png>` | 无头跑一帧存 PNG 然后退出。选曲界面默认在启动后 1.2s 抓，演奏中在 `--screenshot-time` 抓。**参数是文件路径**（`shots/a.png`），给一个目录会静默写失败；父目录必须已存在 |
| `--screenshot-time <sec>` | 演奏模式抓图的时间点（谱面时间，默认 4.0）。**选曲界面也给这个参数时**按它抓（最少 0.5s），用来等滚动/动画停稳 |
| `--judge-sheet` | 把 6 张判定文字贴图并排画在屏幕下方（对判定文字动画/UV 用） |
| `--judge-frame <n>` | 把判定文字**冻结**在第 n 帧（60fps 计），用来逐帧核对动画 |
| `--test-hits` | 不按键，按时间轴把音符逐个喂给判定引擎（查特效链路） |
| `--show-pause-dialog` | 演奏 0.5s 后强制打开暂停弹窗（截弹窗用的） |
| `--intro-preview [sec]` | 把开头卡片的输出时钟钉在 `sec` 秒（默认 1.5 = 卡片全亮）不往前走，用来截开头卡片 / 右上角跳过键。**必要**：`outputTime = songTime + leadIn` 而 `leadIn` 至少 5.8s，卡片只活在谱面时间 0 之前，而 `--screenshot` 最早只能在谱面 0.5s 抓图 |
| `--settings` `--settings-tab <0-6>` | 启动即打开设置卡片，并指定分页（0 演奏 / 1 画面 / 2 外观 / 3 判定 / 4 系统 / 5 账户 / 6 关于），配合 `--screenshot` 截设置面板——按键没法在无头运行里送进去 |
| `--select-id <musicId>` | 启动就停在选曲列表里这首歌上（截图 / 下载器交接用），首帧定位不会被列表初始布局覆盖 |
| `--ui-scale <n>` | 选曲 / 结算画面的界面缩放（`1.0` = 正好填满窗口，可用范围 0.7~1.5）。**只影响这两个画面**，演奏界面和 HUD 不受影响；设置卡片的「画面」页有同一个滑杆，值存进 `userdata.json` |
| `--dump-stage-bg <png>` | 把当前歌曲生成的舞台底板写成 PNG（排查舞台背景合成用），2048x2048（上游 renderToSquareBackground 的方形结果） |
| `--select-vocal <n>` | 预选第 n 个演唱版本（`availableVocals()` 的下标），用来截"切了版本"的界面 / 验证预览音频跟着走 |
| `--dump-events <n>` | 谱面加载后打印前 n 个 packed HitEvent（time / center / width / kind / flags / endTime / volume）。谱面"看起来不对"时先看这个：分出是解析的问题还是渲染的问题 |
| `--test-vocal-switch <sec>` | 选曲界面到点自动切到下一个演唱版本（回归测"切版本预览接着播"） |
| `--test-restart` `--restart-at <sec>` | 走到指定秒数执行「放弃 → 换一首」——回归测「打到一半重选曲卡死」那个 bug |
| `--result-at <sec>` | 谱面走到指定秒数就切到**结算画面**（用真实判定数据），不用等整首歌放完 |
| `--result-preview` | 启动即进结算画面，且用参考截图的样例数字（940021 / PERFECT 634 …），专门用来跟原版截图做像素对比。配 `CPSEKAI_RESULT_FAIL=1` 预览**失败结算**（LIVE FAILED 标题、无 SCORERANK 牌）——那副画面平时只有真把血量扣光才看得到 |
| `--flick-as-tap` | 本次运行把 **flick 音符当 tap 判**（任意手势都能清），给上滑很难触发的触摸屏用；等同设置里「判定 > Flick 视作 Tap」，但**不写档案** |
| `--flick-log` | 开触摸 flick 调试日志（等同设置里「判定 > 触摸轨迹日志」，但不写档案）。写 `flick_debug.log`：`[traj]` 是**每一个 SDL 手指事件**（写在"这个触点算不算打击区"的过滤之前，所以"这块屏不发 motion"也能看见；up 行汇总 `samples`/`held`/总位移/峰值速度/最大间隔）+ `[touch]` 每个被判为打击的采样的坐标/位移/dt/vel/travel/分类方向 + `[flick]` 每次判定结果，**没打中时还会列出附近 flick 音符的 dt / 轨道偏差 / 需要的方向**——触摸 flick 老 MISS 就靠它定位 |
| `--confirm-flash [<sec>]` | 在选曲界面单独放一次「确定」的白色爆发光效（默认 1.0s 处，**不加载歌曲**），配合 `--screenshot` 抓爆发过程 |
| `--profile` | 启动即打开选曲界面的**个人资料卡**（平时要点右上角的等级牌才出来），配合 `--screenshot` 截它 |
| `--unit <0-7>` | 启动即把左侧**团体页签**选到第 n 个（0 全部 / 1 VS / 2 L/N / 3 MMJ / 4 VBS / 5 W×S / 6 25時 / 7 その他），配合 `--screenshot` 截过滤后的列表。**注意它会写进存档**（团体页签是设置项），调试完跑一次 `--unit 0` 复位 |
| `--select-filter` | 启动即打开选曲界面的**筛选**卡片（平时点顶栏那颗筛选圆钮），配合 `--screenshot` 截它 |
| `--select-menu` | 启动即打开选曲界面的**右侧菜单抽屉**（平时点右上角那颗汉堡钮；对应原作 `MenuDialog`），配合 `--screenshot` 截它 |
| `--lang <zh-CN\|ja-JP>` | 选曲界面**带字贴图**的语言目录（`assets/select/zh-CN` / `ja-JP`：团体页签的「全部/其他」与「歌曲等级/楽曲Lv.」）。默认 `zh-CN`；界面文字本身暂时仍是中文 |
| `--guess` | 启动即打开**猜歌**卡片（平时点菜单抽屉里的「猜歌」），配合 `--screenshot` 截它 |
| `--singer-panel` | 启动即打开**切换歌手**面板（平时要点手机面板底部那颗麦克风按钮），配合 `--select-id <音乐 id>` + `--screenshot` 截它 |
| `--story-test [<id>]` | 启动即播放新手教学（默认脚本 id `tutorial`），跳过首启/EULA 判定。配合 `--screenshot` 截教学页；脚本在 `assets/story/scripts/tutorial.json`，字段见 `STORY-UI.md` |
| `--story-step <n>` | 配合 `--story-test`：直接跳到第 n 步（0 基）。常用：0 场景标题 / 1 对话 / 3 用户名卡片 / 6 选项 / 20 设置聚光灯 / 32 设备卡片 / 33 触摸图 / 35 键位页 |
| `--player <昵称[:组织]>` | 无头检查用：把账户的昵称 / 学校塞进内存（**不读也不写 userdata.json**），让资料卡和设置「账户」页有东西可看 |
| `--player-rank <n>` | 同上，直接把等级设成 n（本级经验清零），用来对比不同等级下的等级牌 |
| `--player-exp <0..1>` | 同上，把本级经验设成「升到下一级所需经验的这个比例」——等级牌左端那截绿色进度条就是它，`0.35` = 35% |
| `--avatar <image>` | 无头检查用：把这张本地图片当作账户头像（只改内存，不复制进档案）。配 `CPSEKAI_RESULT_PARTY=5 --result-preview` 可以截多人成员卡上的头像 |
| `--party` | 本次运行加入**多人游玩**房间（同机多窗口一起打，第一个窗口是房主，BGM 只房主放；等价于设置里的「多人游玩」，但不写档案，并且会顺带允许多开） |
| `--party-name <name>` | 房间里显示的名字（默认取账户昵称），同时进窗口标题：`CppSekai - <name>`，多个窗口才分得清 / 脚本才点得准 |
| `--party-auto [<难度 0-6>]` | 无头跑一整轮多人：房主自动在当前这首按「确定」，每个窗口自动选该难度并准备。配合 `CPSEKAI_MP_TRACE=1`（每秒一行 `[sync] qpc/t/offset` + 队友分数）就能断言时钟同步。回归脚本见 `.workbuddy/tools/mp_verify.sh` |
| `--drop-test <路径> [秒=1.0]` | 合成一次**拖放谱面**（`SDL_DROPFILE`，默认 1.0s 时发）。真实拖放没法从脚本驱动——`WM_DROPFILES` 里的 `HDROP` 属于"放"的那个进程——但这条合成事件走的是完全相同的路：同样的 `.sus` 后缀过滤、同样的「只在选曲界面生效」、同样的起奏收尾。日志 `[drop] playing <路径>` = 成功了 |
| `--associate-sus` | **装 `.sus` 文件关联**并退出（不开窗口）：写 `HKCU\Software\Classes\.sus` → `CppSekai.Chart`，command 行为 `<本程序 exe 绝对路径> --sus "%1"`。只写 HKCU、不要管理员。等价于 设置 > 系统 > 关联 .sus 谱面文件，给安装程序/脚本用。成功 exit 0 |
| `--unassociate-sus` | 撤销上面的关联（`RegDeleteTree` 掉 `.sus` 与 `CppSekai.Chart`）。**`.sus` 若指向别的程序就不动它**，直接失败 exit 1 |
| `--live-bonus <0..100>` | 本次运行的**演出能量**（默认读设置里的值，出厂 5）。结算经验 = 评级经验 × 倍率，倍率见下。跟 `--player-rank` 一个性质：**正常退出会把覆盖值写回档案**（只有 `--screenshot` 那种不落盘） |
| `--help` / `-h` | 打印用法并退出 |

**演出能量的倍率**（`game::liveBonusExpMultiplier`）：`0→×1`、`1..5→×5n`（×5 ×10 ×15
×20 ×25）、`6..10→×20+n`（×26 … ×30）。前 10 档是**官方的 ライブボーナス 表**（4.0.0 平衡
调整之后；官方能消耗的档位就是 0..10，平时上限 5、活动期间 10）；**11 档以上是照 6..10
那条直线外推的，属于本项目自己的延伸，不是官方数值**。启动日志有一行
`[settings] live bonus N -> exp xM`，结算经验对不上先看它。

---

## 五、无头自检怎么用

核心思路：**不开窗口也要能看到画面**，改渲染/UI 不用靠肉眼。

```bash
# 选曲界面截图（1.2s 自动抓）——会得到当前列表 + 手机面板
./build/cppsekai.exe --screenshot "D:/tmp/select.png" --width 1920 --height 1080

# 演奏中第 12 秒截图（日志里的 [stats] 顺便给你判定统计）
./build/cppsekai.exe --sus charts/0628_master.sus --auto \
    --screenshot "D:/tmp/play.png" --screenshot-time 12

# 只看 BGM 对轴对不对：拿 3 秒处的画面，看音符是不是压在判定线上
./build/cppsekai.exe --sus charts/0075_master.sus --auto \
    --screenshot "D:/tmp/align.png" --screenshot-time 3 --filler 9.0

# 回归测：中途放弃换曲（复现曾经的卡死）
./build/cppsekai.exe --sus charts/0075_master.sus --auto --test-restart --restart-at 8

# 判定文字逐帧看
./build/cppsekai.exe --sus charts/0075_master.sus --auto --judge-frame 3 \
    --screenshot "D:/tmp/judge.png" --screenshot-time 6

# 结算画面：启动即进（样例数字），入场动画跑完自动抓图
./build/cppsekai.exe --sus charts/0628_expert.sus --result-preview \
    --screenshot "D:/tmp/result.png" --width 1920 --height 1080

# 结算画面：真实跑一段再切（用实际判定数据）
./build/cppsekai.exe --sus charts/0628_master.sus --auto --result-at 8 \
    --screenshot-time 30 --screenshot "D:/tmp/result_live.png"
```

> 结算画面在 `--screenshot` 模式下**不等 `--screenshot-time`**：入场动画跑完
> （2.6 s）就自动抓，所以那个参数给大一点无所谓。

要点：

- 路径给**绝对路径**（或 Windows 风格的 `D:/tmp/x.png`）最稳；相对路径是相对**当前工作目录**存的。
- 每次运行都会往日志里打 `[stats] perfect=… great=… miss=… maxCombo=… score=… life=…`，
  无头模式可以直接拿来当断言（自动演示应当全 PERFECT、0 miss）。
- `--screenshot` **完全不写 `userdata.json`**，随便跑，不会污染存档。
- 贴图加载耗时想细看：设环境变量 `CPSEKAI_ASSET_TIMING=1`，日志里会多出每张贴图的耗时。
- **帧时间/性能**：`CPSEKAI_FRAME_STATS=1` 每 120 帧打一行
  `[framestats] avg=… ms peak=… ms (… fps)`，默认完全静默。注意 `--fps N` 的节流会把
  avg 顶在 `1000/N` 的地板上（`--fps 1000` 时任何东西都是 1.00 ms），**测真实开销要用
  `--fps 2000`** 这种远超实际能力的上限，否则量到的是节流器不是负载。
- **画面异常 / 驱动超时（TDR）**：`CPSEKAI_GL_TRACE=1` 把被丢掉的坏 quad 的原始
  25 个 float 打出来。平时**不用开**——`[gl] dropped …` / `[gl] slow swap … ms` /
  `[gl] context lost` 这三行无论如何都会写进日志，只在出事时出现。
  机制与「过曝」那条的机器差异见 `GPU-GLITCH.md`。
- 看动画的某一帧：卡片（设置卡 / 各弹窗）的入场只有 0.16s，`--screenshot` 的时机根本追不上，
  所以有个 `CPSEKAI_CARD_T=<0..1>`——把**所有卡片的动画冻结在这个进度**上再抓图，
  `0.3` 左右最能看出内容是不是跟着框一起缩放/淡入。
- `--flick-as-tap`：本次运行把 flick 音符按 tap 判（等价于设置里的「Flick 视作 Tap」，**不写档案**）。
- `CPSEKAI_DELETEASK=1`：开局就把「删除这首歌？」那张确认卡举到列表第一首上（截图 / 无头
  驱动用）。注意 `PrintWindow`（即 `.workbuddy/tools/shoot_win.py`）抓不到 GL 画面，
  要看卡片只能用游戏自己的 `--screenshot`。
  删除的清单在提出请求时就定好并打进日志（`[delete] will remove N file(s) …` + 逐条），
  删的时候逐条 `removed` / `FAILED`、最后 `N/M file(s) gone` —— 无头验证直接 grep 这几行。
  删的是**一整首歌**（同 `musicId` 的全部难度 + 曲绘 + 所有歌手的 mp3 + sidecar），
  别的谱面还认得的共用文件不会被连带删掉。
- **进度条拖动（seek）**：`CPSEKAI_SEEK_TEST=<秒>` 在开局 1 秒后把整局跳到那个位置。
  日志应有 `[audio] seek to … (file …)`、`[judge] seek to … (N note(s) consumed silently)`、
  `[seek] …`、`[seek-test] clock now …`（**这个值必须等于目标**，不等就是时钟锚点错了），
  随后 `[stats]` 的 score/combo 从 0 重新长而 **miss=0**（跳过的音符不判 MISS）。
  多人游玩下会被忽略（`[seek] ignored`）。细节见 [design-notes/playback-seek.md](design-notes/playback-seek.md)。
- **进度条悬停态**：`CPSEKAI_SEEK_HOVER=1` 假装指针停在进度条上（真鼠标在无头会话里
  动不了），用来截「加粗 + 白钮 + `1:24 / 3:07`」那一帧。文字用的是游戏的正文条
  （微软雅黑），不是 ImGui 默认点阵字。
- **最终确认页 / 页面转场**：`CPSEKAI_FINAL_CONFIRM=1` 启动即停在最终确认页
  （`CPSEKAI_FINAL_MENU=1` 连带把右侧抽屉拉开）；`CPSEKAI_FINAL_FADE=<秒>` 在选曲页
  t=秒 处自动走一次「列表 → 最终确认」的转场，配 `--screenshot-time` 抓中间帧
  （`+0.08` 淡出、`+0.26` 淡入）。几何与转场时序见 [FINAL-CONFIRM.md](FINAL-CONFIRM.md)。
- **失血阴影**（掉血时四边变暗）：`CPSEKAI_VIGNETTE=0.85` 把阴影冻结在这个强度上，用来截无头对比图——
  掉血需要真人漏接，`--screenshot` 造不出来。`0` = 关（当对照图用）。
- **曲末「LIVE CLEAR!」大字**：`CPSEKAI_BANNER_T=<秒>` 把那段 1.5167s 的动画**冻结**在指定时刻
  （只影响显示，不推进、也没法让它播完）。配合 `--result-at 0.3`（曲末前就触发）和
  `--screenshot-time 0.6` 抓任意一帧：
  `CPSEKAI_BANNER_T=0.19 bash .workbuddy/tools/shot.sh shots/banner.png --sus build/charts/0001_easy.sus --auto --no-party --result-at 0.3 --screenshot-time 0.6`
  —— 0.06 字母还在中心挤着、0.19 刚到位（加法层拉满、纯白）、0.70 背光铺开（米白带光晕，
  背景已被半透明遮罩压暗）、1.40 背景基本黑掉而字还亮着、1.50 全黑切结算。
  正常跑不设这个变量。细节见 [design-notes/live-clear-banner.md](design-notes/live-clear-banner.md)。
- **某个键"按了没反应"**：`CPSEKAI_KEY_LOG=1` 会把每一笔按键打一行
  （`[key] sym=0x… (名字) scancode=… mod=… repeat=…`）。先用它确认这一笔到底有没有变成
  `SDL_KEYDOWN`、变成的是哪个 keysym——媒体键、手柄、输入法相关的怪问题都该从这一行开始查。
  窗口消息级的那一份是 `CPSEKAI_MSG_LOG=1`（`[msg] 0x… wparam=… lparam=…`，只认 subclass 收到的）。
  两者都只在窗口过程 / 事件循环里打，不写文件（跟别的日志一个出口）。
- **驱动一个正在跑的窗口**（无交互会话里测按键 / 点击）：
  `build/winsend.exe <标题子串> key <虚拟键码>` / `click <客户区x> <y>`。
  修饰键组合用 `chord <修饰键vk> <键vk>`（如 Ctrl+O = `chord 17 79`）；系统键用
  `syskey <vk>`；**要测菜单的 Alt 访问键只能用真键盘注入** `real <vk>` / `realalt <vk>`
  （合成消息进不了菜单模式，原因见 [design-notes/native-menu.md](design-notes/native-menu.md)）。
  注意 `key` 的 lParam 必须带**扫描码**（`MapVirtualKey`）——SDL 是从 lParam 的 16..23 位读扫描码的，
  以前这里传 0，事件会被 SDL 丢掉：窗口过程明明收到了 `WM_KEYDOWN`，游戏里毫无反应（2026-10-06 修的）。
  媒体键（0xB0..0xB7）还要置扩展键位（bit24），否则扫描码会撞上普通键（0x22 是 G）。

---

## 六、涉及的数据文件

| 文件 | 位置 | 说明 |
|---|---|---|
| `userdata.json` | `<exe>/../userdata.json`（有 `charts/` 时）否则 `<exe>/userdata.json` | 设置 + 成绩。成绩 key 是**谱面文件名**（`0628_master.sus`），所以重下同样的谱成绩能对上 |
| `profiles/<id>.json` | 同上一层的 `profiles/` | 多用户：每个用户一份（内容就是上面那份 JSON），`profiles/index.json` 是用户列表。设置 → 账户 里能**导出 / 导入**单份文件（原生文件选择框，导出的是完整一份档案），见 AGENTS.md |
| `music-levels.json` | exe 同一层或上一层 | `{"628":[8,13,18,26,29]}` 或官方 `musicDifficulties` 原样数组。选曲界面的难度定数来源 |
| `musics.json` | exe 同一层或上一层 | 官方曲目表（`setup.sh` 拉下来的那份）。只用里面的 `id` + `pronunciation`（读音），给「按名称排序」和「按标题分组」用；缺了就是按标题字符串排 |
| `cppsekai.log` | 工作目录 | 无控制台时的日志（含 `--screenshot`） |
| `<musicId>.json` / `<谱面名>.json` | `charts/` 里 | sidecar：曲名/艺术家/Vo./`fillerSec`/`offset`/`mv` 标签，详见 CHARTS.md |

想清掉成绩：删 `userdata.json`（设置也会一起回默认）。
想只清设置：编辑文件里的 `settings` 段。

---

## 七、常见配方

```bash
# 全屏、不锁帧（高刷屏）、音量小一点
./build/cppsekai.exe --window fullscreen --fps 0 --se-volume 0.5

# 自动演示 + 60 帧上限，挂机看谱
./build/cppsekai.exe --sus charts/0628_master.sus --auto --fps 60

# 拿一张谱当"播放器"听歌（不接输入、不写成绩）
./build/cppsekai.exe --sus charts/0075_master.sus --bgm charts/0075.mp3 --auto

# 换一个谱面目录（不动仓库里的 charts/）
./build/cppsekai.exe --charts "D:/sekai/charts" 
```

选曲界面键盘/鼠标/触摸速查（README 第 3 节有完整表）：

| 操作 | 效果 |
|---|---|
| 滚轮 / 拖拽 / 触摸滑动 | 滚列表。**滚动时不选中**，松手后停在中间的那首才是选中项；列表首尾相接（滚过最后一首接着第一首），没有滚动条 |
| 单击 / 点按某一行 | 选中它，列表滑到把该行放到中间 |
| 双击 / 双击触摸 | 直接开打 |
| 排序 / 分组下拉框 | 搜索框右边：排序「按名称 / 按难度」、分组「关闭 / 按难度段 / 按标题（あ か さ…）」 |
| `↑` `↓` | 上/下一首 |
| `Enter` | 开打当前选中 |
| `F5` | 重新扫描谱面目录 |
| `H` | 设置面板 |
| `ESC` | 退出 |
| 手柄方向键 / 左摇杆 | 上/下一首（按住会连续） |
| 手柄 `←` `→` | 换难度 |
| 手柄 `A` | 开打（等同 `Enter`） |
| 手柄 `Y` | 重新扫描（等同 `F5`） |
| 手柄 `START` | 设置面板（等同 `H`） |

> 手柄只做菜单：演奏画面**不吃手柄输入**（12 轨的东西手柄打不了）。实现上是把手柄按键
> 翻译成键盘按键塞回 SDL 队列，所以上面这些键怎么走，手柄就怎么走。详见 AGENTS.md
> 的「手柄 / 音量 / 结算配色」。

> 「按名称」和「按标题分组」用的是官方读音（`musics.json` 的 `pronunciation`）：片假名标题
> 会折成平假名再排序，所以「ウミユリ海底譚」落在 **あ行**。没有读音的谱（自制谱）退回用标题
> 本身当排序键，汉字会排在所有假名之后（都归到「その他」）。

---

## 八、退出码

| 码 | 含义 |
|---|---|
| `0` | 正常退出（含 `--help`、`--screenshot` 完成） |
| `1` | 启动失败：`SDL_Init` / 建窗口 / GL 3.3 上下文 / **上下文版本低于 3.3**（会弹一个说明框）/ 资源加载失败（原因写在日志里） |

---

## 九、坑

- **引号**：路径带空格要引起来。cmd 用双引号；PowerShell 里 `--title "砂の惑星"` 没问题，
  但 PowerShell 会吃掉 `--` 之前的东西，别用 `--%` 混着写。
- **中文 / 日文参数**：程序内部按 UTF-8 处理，命令行也是从 `GetCommandLineW()` 重新取的，
  所以 cmd（GBK 代码页）里敲日文标题也能正确显示。
- **`--charts` 给了就只用它**：不会再去 `exe/../charts` 兜底。
- **机器没有 3D 驱动**（只剩「Microsoft 基本显示适配器」、云主机 / 远程桌面 / 没开 3D 加速的
  虚拟机）：启动会弹一个说明框并以 `1` 退出，日志里 `[gl] x.y | version=… renderer=…` 那行会写清
  实际拿到的是什么上下文。这类机器可以用 Mesa 软件渲染补丁包跑起来
  （发布页的 `CppSekai-software-gl-mesa-*.zip`，解压到程序目录）。`--screenshot` 无头跑
  **不弹框**、只写日志；调试开关 `CPSEKAI_FAKE_GL_VERSION=2.1` 可以假装版本不够，
  用来在有显卡的机器上验证这条拒绝路径。
- **不要用 `--auto` 当日常启动参数**：它连经验都不给、也不接输入（设置里的「自动演出」是
  另一回事：给经验、不写谱面成绩，见 README 的 Q&A）。
- **无头会话里点不动界面**：窗口在非交互桌面里是 0x0（位置 -32000,-32000），SDL 收不到鼠标，
  合成的 SDL 事件也会被 `mapPointerEvent` 按 0 尺寸重算。调试用两个环境变量：
  `CPSEKAI_UI_TRACE=1` 打印关键控件的矩形和当前鼠标位置，`CPSEKAI_FAKE_CLICK=x,y`
  在 ImGui 坐标 (x,y) 注入一次按下/抬起（各占一帧），可以不靠人手验证按钮到底有没有接上。
  **注意**：靠 hover 判定的控件（选项胶囊、故事层里的按钮）必须把**真实光标**移到窗口里
  （`SetCursorPos` + `SetForegroundWindow`）再 `PostMessage` 点击，否则 ImGui 报告的鼠标位置
  永远是系统光标那个点。
  `CPSEKAI_STORY_PLAYTEST=1` 在 5~7 秒假装去演奏了一趟，用来验证「打完回来」的教程恢复。
- **别在 D 盘跑 zig 编译**（缓存必须放 C 盘，`build.sh` 已经处理）；这条只影响编译，不影响运行。

---

## 十、谱面下载器（`chartdl.exe`）

不想手抄 curl 就双击 `build/chartdl.exe`（界面见 [docs/preview_downloader.png](docs/preview_downloader.png)）：

- 左边是官方曲目表（搜索：id / 曲名 / 读音），勾选多首 → **下载勾选的歌曲** 批量下。
  状态列写 `已下载` / `部分` / `缺 MV`：**谱面 + 曲绘 + 元数据 + 每一个演唱版本**都在才算
  `已下载`（只下过一版的歌是 `部分`，那一行还能勾，补下缺的版本）
- 右边「下载内容」是**一张带勾选的列表**（内容 / 文件两列，原生滚动条）：5 个难度、
  曲绘、元数据、**每个演唱版本**，勾上就下。已经在磁盘上的项标 `✓已下载` 且勾不上。
  批量下载时，其他歌按默认值来 —— 五档难度 + 曲绘 + 元数据 + **全部演唱版本**
- 顶栏的 MV 下拉从「无MV」换到任何带 MV 的选项会**先弹一个确认框**（单首 10~40 MB、
  只有 358 首有、整批要几十分钟到几小时）；选「否」直接退回无MV
- 顶栏 **删除文件**：选中一首本地已经有文件的曲子时启用，删掉它的谱面 / 音频 / 曲绘 / 元数据
  （含残留的 `.part`），会先弹确认框。文件名用的是下载时那套 helper，所以不会误删别的曲子
- 下载中显示总进度条 + 当前文件大小，日志在下面；已存在的文件默认跳过
- **下载源可换**（2026-12-09）：设置 → 数据来源与致谢 → **修改下载源…**，三个镜像
  根地址（日服 / 国服 / 2D MV）和 **User-Agent** 都能改，留空 = 默认；「测试」会各拉
  一个已知文件告诉你哪个通、哪个 403。镜像搬家、或者哪个站把下载器按 UA 封了，玩家
  自己就能换，不必等发版。存在 `chartdl.json` 的 `jpBase` / `cnBase` / `mvBase` /
  `userAgent`（和默认值一样时存成空 = 继续跟随默认，所以我们换默认镜像时自动生效）。
  **只换根地址，路径形状由镜像决定。** UA 只在新建会话时生效（每个下载线程一个会话），
  所以改完要重新开始一批下载。
- 命令行也能用（方便脚本化）：

```bash
./build/chartdl.exe --list 374                       # 查歌
./build/chartdl.exe --download 374 --diffs all --vocals all
./build/chartdl.exe --download 75,127 --out ../charts --force
```

**网络自检**（排查"同一份 exe，Win10 能下、Win7 全 403"这类问题的一线工具）：

```bash
./build/chartdl.exe --net-test          # 试 0138 这一首
./build/chartdl.exe --net-test 75       # 指定歌 id
```

谱面 / 曲绘 / BGM / MV 各发一个请求（用的是**你已经改过的**下载源），逐条打 URL 和
**原始错误**（HTTP 状态或 winhttp 错误码），外加一行 `[http] tls protocols 0x...` ——
TLS1.2 有没有开、是不是代理在挡、是不是被镜像按 UA 封了，一眼能看出来。
退出码 0 = 全部通过。

无头自检开关（配 `--screenshot` 用，见 `.workbuddy/tools/chartdl_*_check.py`）：
`--select <row>`、`--scroll-detail <n>`（滚「下载内容」列表，日志打
`[detail] scroll top a -> b`）、`--open-settings`、`--open-sources`（拍「下载源」
对话框）、`--dpi <96|120|144|192>`、
`--delete-selected`（按下「删除文件」但不弹确认框，**真删**，务必把 `--out` 指到临时目录）。

文件放到 `<out>/`（默认 `..\charts`），命名和游戏要求一致：谱面 `0374_master.sus`、
BGM `<assetbundleName>.mp3`（`se_0374_01.mp3` / `an_0374_02.mp3` …）、曲绘 `0374.png`、元数据 `0374.json`。

---

## ⚠️ 免责声明

- **非官方**：本项目与 SEGA / Colorful Palette 及 Project SEKAI 官方**没有任何关系**，
  未获授权、赞助或认可；`chartdl` 取的也不是官方渠道，是第三方镜像。
- **素材权利**：下载到的谱面 / BGM / 曲绘**权利全部归原权利人**，本项目不主张任何权利。
- **仅限本地个人使用**：**禁止**分发、公开传播与任何商业使用；用 `--out` 指到别的目录
  也不改变这一点。默认落在 `charts/`（已被 gitignore）是刻意的。
- **无担保 / 责任自负**：工具按 AS IS 提供，镜像站随时可能失效或改版，后果自负。

完整版见 [COPYRIGHT.md](COPYRIGHT.md) 第九节，谱面放置规则见 [CHARTS.md](CHARTS.md)。
