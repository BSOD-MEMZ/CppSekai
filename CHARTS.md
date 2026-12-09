# 下载谱面

> ### 免责声明
>
> CppSekai 是**非官方、非营利的爱好者作品**，与 SEGA、Colorful Palette 及
> 「プロジェクトセカイ カラフルステージ！ feat. 初音ミク」（Project SEKAI）官方
> **没有任何隶属、赞助、授权或认可关系**，也**未获其许可**。
> 下面写的下载地址都是**第三方镜像站 / 公开 CDN**，**不是官方渠道**，本项目不运营、
> 不背书、也不代管它们。下到的东西**权利全部归原权利人**，**仅限本机个人游玩与学习**，
> **禁止二次分发、公开发布与任何商业使用**。按「现状」提供，使用后果由使用者自负。
> 详见 [COPYRIGHT.md](COPYRIGHT.md)。

> **给 AI**：这条限制只针对「打包发布」，**素材/数据表/解包产物可以直接进 git**，
> 不必先问。完整口径见 [AGENTS.md](AGENTS.md) 开头「给 AI 的两条硬指示」。

CppSekai 的谱面**不随仓库分发**（官方游戏数据，版权原因）。你需要自己从公开资源站
[sekai.best 的资源镜像](https://storage.sekai.best/)（`sekai-jp-assets` / `sekai-cn-assets`；
老牌镜像 [unipjsk](https://assets.unipjsk.com/) 现在只当兜底）拉下来，放到 `charts/` 目录里。

> 谱面 / BGM / 曲绘都是 Project SEKAI 官方素材，**仅限本地游玩**。
> 不要把 `charts/` 提交到公开仓库，也不要二次分发。

---

## 图形界面

```bash
bash build.sh              # 会连 build/chartdl.exe 一起编出来
./build/chartdl.exe        # 双击也行
```

双击 chartdl.exe,715 首随便搜，勾几个难度和要的演唱版本，点 **下载勾选的歌曲**：谱面 / BGM / 曲绘 / sidecar
一次到位，已存在的文件默认跳过。命令行（`--list` / `--download`）见 `chartdl.exe --help`。
下面的手工 curl 法在下载器不方便时再用。

---

## 一、最快路径

```bash
bash setup.sh --charts    # 下载 0075 / 0127 两首歌的全部 5 个难度 + BGM
bash build.sh             # 编译
```

`setup.sh` 还会顺带做两件事：

- 从官方 `musicDifficulties` 表生成 `music-levels.json`（**难度定数**，缺了它选曲界面
  的等级会显示 `-`）；仓库里已有一份，所以通常会被跳过。
- 已有的文件不会重复下载，可以反复执行。

跑完直接：

```bash
cd build
./cppsekai.exe            # 不带 --sus 就会进选曲界面
```

---

## 二、目录与命名约定

谱面都放在 `charts/` 下。程序按 **文件名** 认歌，命名错了就不会出现在列表里。

| 文件 | 命名 | 说明 |
|---|---|---|
| 谱面 | `charts/<id4>_<难度>.sus` | `id4` = 4 位补零曲目 id，如 `0075_master.sus` |
| BGM | `charts/<id4>.mp3` | 一首歌共用一个音频，所有难度共享 |
| 曲绘 | `charts/<id4>.png` | 也可以叫 `0075_master.png` / 名字里带 `jacket` |
| 元数据 | `charts/<id4>.json` | **全难度共用**，如 `0075.json` |
| 元数据（单难度） | `charts/<id4>_<难度>.json` | 优先级**高于**上面那个 |
| 定数表 | `music-levels.json`（仓库根） | 所有歌共用，`setup.sh` 自动生成 |

**难度名只有 5 个**，小写文件名即可，程序不区分大小写：

```
easy  normal  hard  expert  master
```

> `APPEND` / `ETERNAL` 谱面虽然能解析，但选曲界面只有 5 个格子，不会显示。

**曲目 id 从文件名里解析**，所以同一首歌的不同难度会自动合并成列表里的一条。
这也是为什么必须写成 `0075_master.sus` 而不是随便起名——名字里解析不出 id，
每个难度就会各占一条，散成一堆。

`charts/` 的搜索顺序（取第一个**有谱面的**）：

```
--charts <dir>   →   exe 同级 charts/   →   exe 上一级 charts/   →  当前工作目录 charts/
```

默认 `build/cppsekai.exe` 的上一级就是仓库根，所以直接把谱面放仓库根的 `charts/` 就行，
不用手动拷到 `build/`。

### Sonolus / 社区曲包

上面那套 `id4_难度.sus` 只针对官方 SUS。Sonolus 社区谱面（Next-SEKAI /
NextRUSH+ 的 LevelData、`.scp`/`.oskp` 曲包、OpenSekai 曲包）不用改名、不用转格式，
放进 `charts/sonolus/` 就会被认出来：

```
charts/sonolus/任意名字_master.nsld      # Next-SEKAI LevelData（.json/.json.gz/.nsld 都行）
charts/sonolus/任意名字_master.scp       # Sonolus 曲包（zip）
charts/sonolus/任意名字/                 # OpenSekai 曲包目录（manifest.json + score.json + 音频/曲绘）
```

* 文件名里的难度词（`_master` / `_expert` …）能认出来；**认不出来时按 MASTER 算**。
* `.nsld` / `.scp` / `.nxsp` / `.oskp` 放在 `charts/` 下任意位置都行；**纯 `.json`
  只有放在 `sonolus/` 里才算谱面**（别处的 `.json` 是元数据 sidecar）。
* 单张谱也可以直接开：`cppsekai --sonolus <path>`，或者把文件拖进选曲界面。
* 这是**有损**导入（变速组、曲线长条、guide 会降级/丢弃），细节与原因见
  [`SONOLUS-COMPAT.md`](SONOLUS-COMPAT.md)；手机面板上那颗 `SONOLUS` 徽章就是提示。

---

## 三、查曲目 id

仓库根的 `musics.json` 里有全部 715 首歌的官方元数据（`id` / `title` / `assetbundleName`）。
查某一首：

```bash
python -c "
import json,sys
q = '海底譚'          # 改成你想找的关键词
for m in json.load(open('musics.json', encoding='utf-8')):
    if q.lower() in m['title'].lower():
        print('%04d  %-20s %s' % (m['id'], m['assetbundleName'], m['title']))
"
```

输出里的 **4 位数字就是 `<id4>`**（例如 `0075`），`jacket_s_075` 里的 3 位数字是
曲绘用的 `<id3>`。

---

## 四、URL 模板

### 1. 谱面

```
# 日服（id < 10000）：Sekai Viewer 的 JP 镜像
https://storage.sekai.best/sekai-jp-assets/music/music_score/<id4>_01/<难度>.txt

# 国服独有（id >= 10000）：同一个站的 CN 镜像，路径形状一样
https://storage.sekai.best/sekai-cn-assets/music/music_score/<id4>_01/<难度>.txt
```

⚠️ **unipjsk 对 `chartdl` 自己的 UA 是 403（2026-12-09 查清）**：`assets.unipjsk.com`
在 Cloudflare 上加了一条**按 User-Agent 匹配**的防火墙规则，UA 里出现
`CppSekaiDownloader` 就回 "Sorry, you have been blocked"（任何路径都一样），
换个 UA（`curl/8.0`、`Mozilla/5.0`、甚至空 UA）就是 200。所以：

- `chartdl.exe` 已经**不再依赖它**：谱面 / BGM / 曲绘全部走下面的 `storage.sekai.best`
  镜像，unipjsk 只留成兜底地址；日志里出现 unipjsk + `HTTP 403` 是规则还在，不是镜像挂了。
- 手动用 `curl` 下（本文这一节的配方）不受影响 —— curl 的默认 UA 不在黑名单里。
- 2026-12-04 记的"`music_score` 整目录 403、任何 UA 都一样"应该也是这条规则的早期版本，
  **别再引用那个结论**。

内容没变：镜像上的 `<难度>.txt` 就是同样的 SUS 文本（`0138_01/master.txt` 与本地
`0138_master.sus` 都是 79390 B，逐字节相同）。

`<难度>` 就是 `easy` / `normal` / `hard` / `expert` / `master`。下载后要自己改名成
`<id4>_<难度>.sus`。

### 2. BGM

同一个镜像的 `music/long/`（2026-12-09 起；unipjsk 那条用 curl 也还能下，但那是兜底）。
两个候选地址，按顺序试，第一个 404 就用第二个：

```
# ① 游戏内短版（大部分歌用这个）
https://storage.sekai.best/sekai-jp-assets/music/long/se_<id4>_01/se_<id4>_01.mp3

# ② 原曲完整版（老歌只有这个，例如 0001 / 0002）
https://storage.sekai.best/sekai-jp-assets/music/long/<id4>_01/<id4>_01.mp3
```

不是每首歌都有 BGM，两个都 404 就说明这个站没放，只能自己找音频放成 `charts/<id4>.mp3`。

### 3. 曲绘

```
https://storage.sekai.best/sekai-jp-assets/music/jacket/jacket_s_<id3>/jacket_s_<id3>.png
```

⚠️ **曲绘是 3 位补零**（`jacket_s_075`），而谱面和 BGM 是 **4 位**（`0075_01`）。
这是最容易踩的坑。

---

## 五、一次下完一首歌

把 `ID` 改成你要的曲目 id：

```bash
ID=0075
DIR=charts
mkdir -p "$DIR"

# 5 个难度的谱面（2026-12-04 起 unipjsk 的 music_score 目录 403，改走镜像）
for d in easy normal hard expert master; do
    curl -s --max-time 60 -o "$DIR/${ID}_${d}.sus" \
        "https://storage.sekai.best/sekai-jp-assets/music/music_score/${ID}_01/$d.txt"
done

# BGM：短版 → 原曲版 依次尝试
curl -sf --max-time 300 -o "$DIR/${ID}.mp3" \
    "https://storage.sekai.best/sekai-jp-assets/music/long/se_${ID}_01/se_${ID}_01.mp3" \
 || curl -sf --max-time 300 -o "$DIR/${ID}.mp3" \
    "https://storage.sekai.best/sekai-jp-assets/music/long/${ID}_01/${ID}_01.mp3"

# 曲绘：id 去掉一位前导零 → 3 位补零
ID3=$(printf "%03d" "$((10#$ID))")
curl -s --max-time 60 -o "$DIR/${ID}.png" \
    "https://storage.sekai.best/sekai-jp-assets/music/jacket/jacket_s_${ID3}/jacket_s_${ID3}.png"

ls -la "$DIR"
```

批量下载就外面再套一层 `for ID in 0075 0127 0200 0500; do ... done`。

### 5. 2D MV（**不在 unipjsk**，而且有**两个版本**）

演出背景那套 2D MV，unipjsk 和 sekai.best **都没有**（2026-11-15 实测 404）。
唯一带它的公开镜像是 `storage.exmeaning.com`，而且分两个目录：

| 版本 | 镜像路径（2026-12-03 起） | 本地存成 |
|---|---|---|
| 原曲 MV（Original） | `.../live/2dmode/original_mv/<id4>/<id4>.mp4` | `mv/<id4>.mp4` |
| セカイ MV（游戏默认） | `.../live/2dmode/sekai_mv/<id4>/<id4>.mp4` | `mv/<id4>_sekai.mp4` |

> **2026-12-03：镜像把 2D MV 从游戏原包的 Sofdec2 `.usm`（mpeg1）转成了
> H.264 `.mp4`**（同一目录、同样的 576x328 / 24fps），旧的 `.usm` URL 全部 404。
> `chartdl` 先请求 `.mp4`，404 再回退 `.usm`；本地两种扩展名都认，老的下载不用重下。
> 播放侧为此在 `ffmpeg-min` 里加了 mov demuxer + h264 解码器（见
> [MV2D-SCORE.md](MV2D-SCORE.md) §1.7）。

> **两版文件名在镜像上完全一样**（都是 `<id4>.<ext>`），所以本地必须靠后缀区分，
> 否则后下的会覆盖先下的。播放器优先读原曲，没有再退 `_sekai`。

覆盖范围（`music-mv.json`，由 `.workbuddy/tools/gen_music_mv.py` 生成）：

- **358 首**有 MV —— 只有原曲 158 / 只有セカイ 172 / **两版都有 28**
- 单首 **20~50 MB**（mp4 与 usm 体积同量级）
- 表格外的歌**根本没有 MV**，别去试（会 404）
- 镜像会随游戏版本增删条目：目录里没有的 id，`:mp4` 和 `.usm` 都是 404

```bash
# 只补 MV（谱面/BGM 已存在会自动 skip）
chartdl.exe --download 36 --mv original --out charts
chartdl.exe --download 36 --mv sekai    --out charts
chartdl.exe --download 36 --mv          --out charts   # 两版都要
```

GUI 里是工具栏右上角那个 **「不含 MV」下拉**（不含 / 原曲 / セカイ / 两个都要）。
`--help` 里也有 `[--mv [original|sekai|both]]`。

- 想列某个 id 有哪些文件（目录列表，旧 API 已 404）：
  `curl "https://storage.exmeaning.com/sekai-jp-assets/live/2dmode/original_mv/0036/"`
- 技术细节（CriMana、按帧 seek、seek 表、Vignette 暗角）见 [MV2D-SCORE.md](MV2D-SCORE.md)。

---

## 六、元数据 sidecar（可选，但强烈建议）

没有 sidecar 时，列表里会显示文件名（`0075 master`）、定数显示 `-`、歌手栏空着。
写一个 `charts/<id4>.json` 就能全难度共用（比 `setup.sh` 拉的音频更省事）：

```json
{
  "title": "ウミユリ海底譚",
  "lyricist": "n-buna",
  "composer": "n-buna",
  "arranger": "n-buna",
  "vocal": "初音ミク",
  "fillerSec": 9.0
}
```

支持的字段：

| 字段 | 作用 |
|---|---|
| `title` | 曲名（列表 + 手机面板） |
| `artist` | 艺术家 |
| `lyricist` / `composer` / `arranger` | 作词 / 作曲 / 编曲 |
| `vocal` | 歌手，显示成 `Vo. 初音ミク` |
| `difficulty` / `level` | 难度名 / 定数（覆盖 `music-levels.json`） |
| `mv` | 显示 `2D MV` / `3D MV` 标签 |
| `fillerSec` | **BGM 开头的静音长度（秒）**，见下 |
| `offset` | 同上，但单位是**毫秒**（`fillerSec` 优先；两者只取一个） |

### `fillerSec` 是干嘛的

官服 mp3 不是从音乐第 0 秒开始的——前面有一段静音填充，谱面的
tick 0 落在静音**之后**。不对齐的话整个谱面会早/晚 9 秒，看起来就是"音画完全错位"。

优先级：sidecar 的 `fillerSec` / `offset` > **程序自动检测静音** > 0。

所以大多数情况下不写也能自动对上；只有自动检测失灵（BGM 本身就带前奏）时才需要手填。
命令行也能临时覆盖：

```bash
./cppsekai.exe --sus ../charts/0075_master.sus --bgm ../charts/0075.mp3 --filler 9.0
./cppsekai.exe --sus ../charts/0075_master.sus --bgm ../charts/0075.mp3 --offset 9000
```

---

## 七、难度定数（`music-levels.json`）

unipjsk 导出的 SUS 把 `#TITLE` 和 `#PLAYLEVEL` 清空了（`#DIFFICULTY 0`），所以定数
不能从谱面里读，只能查官方 `musicDifficulties` 表。`setup.sh` 会抓下来压缩成：

```json
{ "75": [6, 13, 17, 23, 28], "127": [9, 14, 19, 27, 32] }
```

顺序是 `[easy, normal, hard, expert, master]`。想手动重建：

```bash
python .workbuddy/tools/update_music_db.py     # 连带 musics / music-vocals 一起刷
# 或者（只重建定数表）
rm music-levels.json && bash setup.sh
```

两个源，按号段分：日服曲（id < 10000）来自 `Sekai-World/sekai-master-db-diff`，
**国服独占曲（id ≥ 10000）只有 `Sekai-World/sekai-master-db-cn-diff` 有** ——
后者长期缺失的后果不只是界面上显示 `-`：下载器会把"定数表里没有这一行"当成
"这首没有这个难度"，5 个难度框全灰掉，点下载只能拿到曲绘和 BGM。
现在下载器那边已经改成"表里没这行 = 未知 = 照常可勾"（见 [design-notes/chartdl.md](design-notes/chartdl.md)），但表本身还是
要跟着刷。

也可以干脆在单难度 sidecar 里写 `"level": "32"` 覆盖它。

---

## 八、加完谱面之后

谱面目录**只在游戏启动时扫描一次**，没有运行时热重载。加完文件重启游戏即可。
启动日志里有扫描结果，对不上就看这里：

```
[select] 10 chart(s) under D:\Dev\CppSekai\build\..\charts
```

如果显示 `no .sus found. Looked in:` 后面跟着一串路径，说明命名不对或者放错目录了。

---

## 九、常见问题

| 现象 | 原因 / 处理 |
|---|---|
| 列表里没有这首歌 | 文件名必须是 `<4位id>_<难度>.sus`；确认放在 `charts/` 且重启了游戏 |
| 歌名显示成 `0075 master` | 缺 sidecar 的 `title` |
| 定数显示 `-` | `music-levels.json` 缺失或该 id 不在表里（跑 `update_music_db.py` 刷）；也可以 sidecar 写 `"level"` |
| 下载器里难度框全灰、"（无）" | 定数表没有这首歌 → 跑 `update_music_db.py`。**2026-09-20 起**灰色不再挡住下载（表里没这行 = 未知 = 照常可勾） |
| 同一首歌散成 5 条 | 文件名里解析不出曲目 id，命名改成 `0075_expert.sus` 这种 |
| 只有 5 个难度格 | 正常，只支持 easy～master |
| 完全没有声音 | 少了 `charts/<id4>.mp3`；或两个 BGM 地址都 404，需自备音频 |
| `chartdl` 在 Win7 上整批 403，同一份在 Win10 正常 | Win7 默认只说 TLS 1.0/1.1，镜像要求 TLS 1.2 → 装 **KB3140245**（或打开 `DefaultSecureProtocols`）重启。日志里 `[http] tls protocols` 那行能确认；如果显示 `HTTP 403` 则是系统代理在挡，`netsh winhttp reset proxy` 试试。详见 README 的 FAQ |
| 音画错位约 9 秒 | sidecar 加 `"fillerSec": 9.0`（或 `"offset": 9000`） |
| 曲绘是紫色占位块 | `charts/<id4>.png` 没下到，或曲绘 URL 用错了位数（必须是 **3 位**） |
| 难度数字变了 | `music-levels.json` 是按官方表生成的，会随游戏版本更新 |

---

## ⚠️ 免责声明

- **非官方**：本项目与 SEGA / Colorful Palette 及 Project SEKAI 官方**没有任何关系**，
  未获授权、赞助或认可。下载地址都是第三方镜像 / 公开 CDN，本项目不运营也不背书。
- **素材权利**：谱面（SUS）、BGM、曲绘、以及 `musics.json` / `music-vocals.json` /
  `music-levels.json` / `music-aliases.json` 的**权利全部归原权利人**，
  本项目不主张任何权利。教学「如何获取」不等于「代为分发」，但也不代表你拿到了许可。
- **仅限本地个人使用**：**禁止**把 `charts/` 提交到公开仓库、**禁止**打包分发、
  **禁止**公开传播、**禁止**任何商业使用。用完请自行删除。
- **无担保 / 责任自负**：工具按 AS IS 提供，下载源随时可能失效或变更，后果自负。

完整版见 [COPYRIGHT.md](COPYRIGHT.md) 第九节，来源台账见 [CREDITS.md](CREDITS.md)。
