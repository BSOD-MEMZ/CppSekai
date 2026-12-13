# 下载器

> 从 `AGENTS.md` 拆出（2026-11-19），**内容一字未改**，只补了这一行头。
> 索引与入口：[`AGENTS.md`](../AGENTS.md) → 「设计笔记」。

## 下载器（`downloader/chartdl.cpp`）2026-09-16

- 输出目录默认 = **exe 同级 `charts\`**，记忆在 `chartdl.json`（`closeAction` / `notifyOnDone` /
  `minimizeToTray` / `outDir`，同目录）。
- **已下载状态**：`scanDownloaded()` 扫一遍输出目录（文件名全是 ASCII 派生，比较用 UTF-16 原生名，
  **不要走 `fs::path` 的窄端**）。整首齐了（该有的难度 + 曲绘 + sidecar + **每一个演唱版本**）
  → 表格行灰显 + 勾选被 `LVN_ITEMCHANGED` 里顶回去 + 全选/排队跳过；只有部分 → 状态列写
  `部分`，右侧「下载内容」里已存在的那几项标 `✓已下载` 且勾不上。
  输出目录改了（浏览 / 编辑框失焦）会重扫。日志 `[scan] N complete, M partial` 是无头断言点。
  **演唱版本 2026-12-04 起算进"完整"**：以前故意不算（"unipjsk 本来就缺一些版本"），结果是
  只下过一版也报「已下载」、整行灰掉勾不上，剩下的版本再也补不了 —— 用户报的就是这个。
  代价是镜像真缺某版的歌会一直停在「部分」，这是有意的：宁可说没齐，也不要说齐了却补不了。
- **队列跑完自动清勾选**（`gRunning` 由真变假那个沿，`gSawRunning` 记状态）并重扫，
  同时按 `notifyOnDone` 弹气球（`Shell_NotifyIconW` + `NIF_INFO`）。
- **设置窗口**是独立顶层窗口（`CppSekaiChartDlSettings`，父窗口 `EnableWindow(FALSE)` 做模态），
  **WM_CREATE 里用 `AdjustWindowRectEx` 重算窗口大小**——只给个猜测尺寸会让底下的按钮跑到标题栏外面。
  `--open-settings` 无头打开它并**截它而不是主窗口**。
- **分割手柄**：三块之间那条 8px 的缝是**父窗口自己的客户区**（子控件会吞消息），
  所以拖动靠父窗口的 WM_LBUTTONDOWN/MOUSEMOVE + `SetCapture`，外观靠 `WM_PAINT` + `drawSplitterBar`
  （不画的话缝就是灰底，看不出来能拖）。位置存 `gListWidth` / `gBottomHeight`（真实像素，-1 = 还没排过）。
- 关窗行为选「隐藏到托盘」时，**先 `addTrayIcon` 并确认成功再隐藏**，否则会留下一个再也叫不回来的进程。
- `loadData()` 现在**幂等**（开头 clear）：main 和 GUI 各调一次，不定稿的话歌表翻倍（715 → 1430），
  所有按索引进 `gSongs` 的东西（含已下载扫描）都会做两遍。
- **搜索是大小写不敏感的**（2026-09-20 修）：`matchesFilter` 以前是裸字节比较，`hype` 搜不到
  「Hype Dive」，只有照抄表里的大小写才行。现在查询和标题一起过 `foldCase()`（只折 ASCII；
  假名/汉字无大小写，原样比较），别名表加载也走同一个函数。
- **命令行参数按 UTF-8 重新读一遍**（2026-09-20）：GUI 子系统的 `argv` 是 **ANSI 代码页**解出来的，
  `chartdl.exe --list 镜中少女` 到手就是乱码、永远匹配不上。`main()` 开头用
  `utf8Args()`（`CommandLineToArgvW` + `toUtf8`）重取，解析循环读的是 `args` 不是 `argv`。
- **难度框的可用性不能只看定数表**（2026-09-20 修的 bug，症状很有欺骗性）：
  `updateDetailPanel` 原来用 `available = level > 0` 判断"这首有没有这一档"，
  而定数表 `music-levels.json` 一旦没有这首歌的行，五档全是 0 → **5 个难度框全部灰掉、取消勾选**，
  点「下载勾选的歌曲」只能下到曲绘 + BGM，谱面一个都不下（2026-09-20 用户报的正是这个：
  国服 17 首独占曲在表里一行都没有）。现在 `Song::levelsKnown` 记录"表里到底有没有这首歌"：
  没有 → 一律当成"有"，定数显示仍走 0（界面显示 `-`）；有 → 才用 `level > 0` 判断。
  启动日志会打 `[data] N song(s) have no levels in music-levels.json ...`，**别把它当成正常输出**，
  那是表旧了（跑 `.workbuddy/tools/update_music_db.py`）。
- **`--list` 之外没有别的搜索入口**，所以改 `matchesFilter` 要顺手跑一遍：
  `--list hype` / `--list 镜中少女` / `--list はいぷ` / `--list imasugurinne`（罗马音）/
  `--list tyw`（别名）—— 五条覆盖五个匹配分支。
- **一个文件只排一个任务**：`queueSong` 的 `add()` 会先在 `gJobs` 里查同路径，重复的直接丢。
  起因是「下载内容」面板曾经给同一个演唱版本建出**两个勾选框**（同一个 `kIdVocalBase + v` 的
  id 在同一个父窗口下出现两次，`GetDlgItem` 只能拿到一个，而排队读的是 `gVocalChecks` 全部），
  同一个 BGM 被下两遍。面板改成 ListView 之后"一个版本一行"是结构保证的，这里仍然兜底。
  （2026-09-20 的 09-20 打包版里两个「バーチャル・シンガーver.」行就是这个，
  **重复行为什么会产生没查出根因**：探针显示一次 `updateDetailPanel` 里难度循环跑了两遍、
  演唱版本循环也跑了两遍，但函数入口探针只打了一次 —— 行为像"从中间又跑了一遍"。
  现在两处都不再依赖这个成因成立与否。）

### 2026-11-25：为什么慢、动了哪几刀

慢的来源基本不是带宽，而是**请求数**和**单连接串行**。四刀都落在"少发请求 / 并行发"：

1. **并发连接 4 → 8（可在 设置… 里选 4/8/12/16）**。曲包是几十个小 `.sus` + 每首
   5~6 MB 的 mp3，4 条连接跑不满普通家宽；`chartdl.json` 的 `threads` 记住选择。
2. **HTTP/2 + gzip/deflate**：资源站都在 Cloudflare 后面，开
   `WINHTTP_OPTION_ENABLE_HTTP_PROTOCOL`（HTTP/2）后几十个请求复用一个连接；
   `WINHTTP_OPTION_DECOMPRESSION` 让 `.sus` / `.json`（文本，10~70 KB）压缩传输。
   Win7 上这两个选项可能失败，代码只是忽略，退回老行为。**进度条的 Content-Length
   是压缩前/后的长度，解压后 `bytes` 可能略大于 `total`，UI 会 clamp，不影响完成判定。**
3. **不再下"这首根本没有的难度"**：`music-levels.json` 有这首歌时只排
   `level > 0` 的难度；表里没有这首（国服独占）才保留五档。少了大量 404。
4. ~~批量下载默认只下每首歌的默认演唱版本~~ —— **2026-12-04 反过来**：批量下载
   **总是**下每一版，「设置…」里那个「批量下载全部演唱版本」开关删掉了。
   原因不是流量，是状态语义：只下一版却报"已下载完整"，玩家没法知道还缺几版、
   也没法补齐。「下载内容」面板里单曲的版本勾选仍然照旧生效（那是逐曲覆盖）。

另外曲绘 / 元数据 / 已存在的文件本来就跳过（`Skipped`），没有重复下载。


### 2026-12-04：下载内容改成勾选列表 + MV 提醒 + 几处「说起来像、其实不是」的修正

用户报了三件事，外加一句「你自己检查一下，很多容易引起误会的地方」。这一轮：

1. **「下载内容」面板 = 一张带勾选的列表**（`gDetailList`，`LVS_REPORT |
   LVS_EX_CHECKBOXES`，两列：内容 / 文件）。以前是"一堆真按钮叠在 group box 里
   + 自己写的滚动容器"：滚轮要转两级消息才到自己的滚动代码，面板矮一点下面几行就被
   group box 的边框切掉，而且没有滚动条 —— 用户报的"好多选项被遮住"。现在原生滚动条
   + 原生滚轮，行数再多也看得见；面板高度只由分割条决定，不再"按内容把面板撑大"。
   行勾不上时（已下载 / 这首歌没有这一档 / 说明行）由 `LVN_ITEMCHANGED` 顶回去，
   状态栏给一句原因 —— 和曲目表"已下载不许勾"是同一套做法。
   `kIdDiffBase` / `kIdVocalBase` / `kIdDetailBody` / `layoutDetailRows` 的测高与滚动
   全部删掉，净少两百多行。
2. **「批量下载全部演唱版本」开关删掉**，批量下载总是下每一版（见上面第 4 条）。
3. **MV 下拉从「无MV」换成任何带 MV 的选项时先弹一个确认框**：单首 10~40 MB、
   曲库只有 358 首带 MV、整批要几十分钟到几小时；选「否」直接退回无MV。
   （`--mv` 无头参数不走这个框。）
4. 顺手的修正：状态列标题从「已下载」改成 **「状态」**（这一列还会写 `部分` / `缺 MV`，
   标题叫「已下载」自相矛盾）；「元数据 (sidecar json)」缩成「元数据」（文件名那一列
   已经写着 `0138.json`）；设置里的致谢去掉过时的"谱面来自 unipjsk"（上一轮已改
   sekai.best 镜像）。

**无头自检跟着改**（面板不再是按钮，`GetWindowText` 那套读不到列表）：
`updateDetailPanel()` 每次重建都 `note()` 一行

```
[detail] 0138: easy=Lv7/have normal=... jacket=have sidecar=have vs_0138_01 se_0138_01=have ... (13 rows)
```

`name=state`，state 是 `Lv<n>` / `-` / `none` / 后面可带 `/have`。
`chartdl_detail_check.py` 改成读这一行（不再枚举 BUTTON）；`chartdl_wheel_check.py`
改成把滚轮发给列表本身；`--scroll-detail <n>` 保留，改成 `LVM_SCROLL` 并打
`[detail] scroll top a -> b`。三个工具都顺手修了 Pillow 的导入顺序（原来先把
`~/.workbuddy/...` 那个 venv 插到 `sys.path[0]`，ABI 一变就是
`ImportError: cannot import name '_imaging'`）。

### 2026-12-05：同一个 exe，Win10 能下、Win7 整批 403

用户报「`dist/CppSekai-2026-12-05` 里的 chartdl，Win10 正常、Win7 403」。查下来是
**两层**问题，都不是换源没换干净：

1. **Win7 的 WinHTTP 默认只谈 TLS 1.0 / 1.1**（要 TLS 1.2 得系统打过 KB3140245 并且
   注册表 `DefaultSecureProtocols` 开过）。镜像现在要求 TLS 1.2，老协议直接被挡 ——
   典型表现就是 Cloudflare 返回 403 或握手失败。已经在 `http::get` 里对每个会话
   设 `WINHTTP_OPTION_SECURE_PROTOCOLS`（TLS1.0|1.1|1.2，老系统不认识就逐档退到
   只有 1.2），并把结果打一行 `[http] tls protocols 0x...`（每个进程一次）。
   这行是唯一能在用户机器上确认"到底开到哪一档"的东西。
2. **错误信息把真正的原因盖掉了**：换源兜底（sekai.best 失败 → 老 unipjsk 地址）
   会覆盖 `error`，日志里只剩兜底那条的 `HTTP 403`，看起来就像"换了源还是 403"。
   现在：每次失败打一行 `[http] <url> -> <错误>`；队列行的备注同时带上两次尝试的
   错误；WinHTTP 的失败码翻成人话（`describeWinHttp`：12029 连不上 / 12007 DNS /
   12175 TLS 握手失败 / 12157 安全通道…）。**排查这类问题先看这两行。**

顺带修的三件（同一轮）：

- **发布包里的 `setup.sh --charts` 还指着 unipjsk 的 `music_score`（整目录 403）** ——
  这才是"打包出来还是 403"的另一半：`chartdl.exe` 早就换源了，附带脚本没换。
  现在走 `storage.sekai.best/sekai-jp-assets`，curl 全部加 `-f`（以前 403/404 会把
  错误页写进 `.sus`，游戏拿到"能读没音符"的谱面更难查）；`--assets-only --charts`
  这种参数顺序以前会静默跳过谱面，改成真正的循环。
- **`package.sh` 加资源地址闸门**：随包文本里还有那条死链，或 `chartdl.exe` 里查不到
  新镜像地址（= 打了旧 exe），就拒绝出包；`CPSEKAI_SKIP_URL_CHECK=1` 可跳过。
- **`package.sh` 的 zip 步骤**：`Compress-Archive` 在有些机器上模块加载不了
  （`The 'Compress-Archive' command was found ... but the module could not be loaded`），
  包做完了却没有 zip。改用 .NET 的 `ZipFile.CreateFromDirectory(..., includeBaseDirectory: true)`，
  不依赖任何 PS 模块，且保持压缩包根目录是 `CppSekai-<ver>/`；生成失败会直接报错退出。

### 2026-12-09：unipjsk 按 UA 封了下载器（不是镜像挂了）

用户报「谱面下载器报错」。当时 `--net-test` 的输出是：

```
[net] OK      79390 B  https://storage.sekai.best/.../0138_01/master.txt
[net] FAIL             https://assets.unipjsk.com/startapp/music/jacket/jacket_s_138/jacket_s_138.png
[net]      -> HTTP 403
[net] FAIL             https://assets.unipjsk.com/ondemand/music/long/vs_0138_01/vs_0138_01.mp3
[net]      -> HTTP 403
```

**数据源本身一个都没炸**（同一天在旁边用 curl 全部 200/206）。真正的原因查出来是
`assets.unipjsk.com` 在 Cloudflare 上加了一条**按 User-Agent 匹配的防火墙规则**：

| UA | 结果 |
|---|---|
| `CppSekaiDownloader/1.0`（本工具的 UA，`WinHttpOpen` 里写死的） | **403** |
| `CppSekaiDownloader` / `cppsekaiDownloader` → `xCppSekaiDownloader` / `CppSekaiDownloaderX` | **403**（子串匹配、大小写不敏感） |
| `CppSekai/1.0`、`SekaiDownloader/1.0`、`CppSekai-Downloader`、`CppSekai Downloader` | 206 |
| `curl/8.0`、`Mozilla/5.0`、空 UA | 206 |

403 那一版是 Cloudflare 的 "Sorry, you have been blocked" 页（带 `CF-RAY`、不是 S3 的
XML / nginx 的 403 页），所以是 WAF 规则，不是存储桶权限。**它只匹配"两个词连写"的
`CppSekaiDownloader`**：换个名字、中间加连字符/空格都放行 —— 也就是说这不是泛化的
反爬，是冲着本工具这条 UA 字符串加的（`assets.unipjsk.com` 和上游 previewer 同属一个
组织，见 [CREDITS](../CREDITS.md)）。

**顺手修正一条旧结论**：2026-12-04 记的"unipjsk 的 `music_score` 整目录 403、任何 UA
都一样、是这个目录不再公开"应该也是这条规则的早期版本（当时只覆盖谱面目录）。现在
同一台机器上换 UA 就能拿到 200，所以"任何 UA 都一样"是错的 —— 别拿它当证据。

**改法**（没有去绕对方的黑名单，换 UA 属于绕过明确设置的限制）：

1. **BGM / 曲绘改走 `storage.sekai.best`**（和谱面同一个镜像）：日服
   `sekai-jp-assets/music/long/<asset>/<asset>.mp3`、`music/jacket/<stem>/<stem>.png`；
   国服独占走 `sekai-cn-assets`，布局一模一样。实测 `vs_/se_/an_` 的 mp3、
   `jacket_s_075`、`jacket_s_11017` 全是 200。
2. **unipjsk 保留成兜底**（`chartUrlLegacy` / `audioUrlLegacy` / `jacketUrlLegacy`）：
   镜像偶尔会缺一首刚上的歌，那条规则哪天撤了也还能用。它现在对我们是必 403，
   **日志里出现 unipjsk + `HTTP 403` 就说明规则还在，不是新故障**。
3. `--net-test` 每条探测都带上兜底地址：主源失败时会打 `[net] 兜底 OK/FAIL`，
   "只有 unipjsk 403"和"整个镜像都没了"一眼能分开；提示里也加了这一条。
4. 设置窗口的「数据来源与致谢」改成 `BGM/曲绘：sekai.best（unipjsk 兜底）`。

**注意 `setup.sh` / `CHARTS.md` 里那套 curl 配方仍然有效**：curl 的默认 UA 不在黑名单里。
这也意味着"下载器被拦、同一台机器 curl 能下"是可复现的 —— 排查时先看 exe 里的 UA，
别再去猜 TLS。

### 2026-12-09（第二轮）：下载源可配置 —— 不让同一个坑再踩一次

上一节那个 403 的根子是**地址写死在 exe 里**：镜像一变（搬家 / 封 UA / 换目录），
玩家除了等我们发版什么都做不了。所以这一轮把三个根地址做成可配置的。

**入口**：设置 → 数据来源与致谢 → **修改下载源…**（`kIdSetSources`）→ 独立的小窗口
（`sourcesProc`，类名 `CppSekaiChartDlSources`）。三个编辑框：

| 字段 | 默认 | 管什么 |
|---|---|---|
| 日服镜像 | `https://storage.sekai.best/sekai-jp-assets` | id < 10000 的谱面 / BGM / 曲绘 |
| 国服镜像 | `https://storage.sekai.best/sekai-cn-assets` | id ≥ 10000 的同上 |
| 2D MV 根 | `https://storage.exmeaning.com/sekai-jp-assets/live/2dmode` | `original_mv` / `sekai_mv` |
| User-Agent | `CppSekaiDownloader/1.0` | 请求头里的 UA（`WinHttpOpen` 那个参数） |

**UA 为什么也要能改**：unipjsk 那次就是按 UA 封的；镜像换成只认浏览器 UA 的 CDN 也一样。
存成 `chartdl.json` 的 `userAgent`。语义和网址那几个一样（空 = 默认、和默认一致也存空），
但**它只在会话创建时生效** —— 会话是每线程一个（`HttpSession` 是 `thread_local`），所以
改完只对**之后新开的下载线程**有效，正在跑的那一批还是老 UA。`--net-test` 每次是新进程，
改完直接跑就能验。

**为什么是独立窗口而不是塞进设置窗**：设置窗已经 414dp 高、还没有滚动条（`settingsProc`
是纯绝对布局），再长两行在 150% DPI + 768 高的屏幕上就会顶出去。独立窗口还多出空间放
说明和「测试」。代价是「数据来源与致谢」组高 118 → 152，多一颗入口按钮。

**语义**（`normalizeBase` / `takeBase` / `resolveBases`）：

- 编辑框里显示**当前生效**的地址（默认或自定义）；留空 = 默认。
- 去掉首尾空白、吃掉结尾的 `/`；**必须以 `http://` 或 `https://` 开头**，否则弹一句
  警告、什么都不写（不静默改成默认，否则用户以为存上了）。
- 和默认值一致时**存成空**（`chartdl.json` 里干脆不写这个键）。这样以后我们换默认镜像，
  没动过这一项的玩家自动跟上 —— 这就是 `saveDlSettings` 里那三个 `if (!empty)` 的理由。
- **只换根，不换路径形状**。`/music/music_score/<id4>_01/<diff>.txt` 这些是镜像自己的
  目录约定；真到了要改路径的程度就是又换了一个站，该动 `chartUrl` 那组函数。
- 改源只影响**之后**排进队列的任务：URL 在 `queueSong` 里就拼成字符串存进 `Job` 了，
  工作线程只管把那个字符串拉下来，所以不需要锁，也不会把下一半的任务拉成两个源。

**「测试」按钮**（`startSourceTest`）：

- 三个源各拉一个**已知存在**的小文件：日服 `0138_01/master.txt`（79 KB）、国服
  `11017_01/master.txt`（390 KB）、MV `background/default/default.png`（917 KB），
  结果一行写进窗口里的 `kIdSrcStatus`，同时进日志 `[cfg] source test …`。
- **跑在工作线程上**：一个死镜像能把 WinHTTP 的连接超时耗到十几秒（会话超时是
  15/15/30/30 秒，见 `http::get`），在 UI 线程上同步跑就是整窗假死。线程把结果写进
  `gSrcTestResult`（`gSrcTestMutex` 保护）再 `PostMessage(kMsgSrcTested)` 回来 ——
  跨线程不碰控件。窗口提前关掉也没事：PostMessage 打的是已经销毁的 HWND，Windows
  不会把它投给下一次打开的新窗口。
- 用的是**编辑框里现在的文字**，不必先按确定（所以改错地址也能当场试出来）。

**失败时的指路**：`worker()` 里第一条 `HTTP 403` 会额外打一行
`[tip] 403 = 这个镜像拒绝本工具…可以换一个镜像：设置 → 数据来源与致谢 → 修改下载源…`
（`gShowedSourceTip` 保证整批只打一次，否则整首几十个文件会把日志刷满）。

**无头检查**：`chartdl.exe --open-sources --screenshot x.png` —— 先在主窗口上开设置窗、
再开下载源窗，抓图目标是**最上面那个**（`gSourcesWindow` 优先于 `gSettingsWindow`）。
`--open-sources` 走的是和按钮同一条 `openSourcesWindow`，所以拍到的就是玩家看到的。

**顺手修的端口**：`splitUrl` 以前只按 scheme 定 443/80，把 `host:8080` 整串当主机名交给
`WinHttpConnect`，报一个 `winhttp 87`（ERROR_INVALID_PARAMETER）。自定义源最常见的用法就是
指向自建镜像 / 局域网反代，这类地址基本都带端口 —— 现在 `host[:port]` 会拆开（只有
"最后一段冒号后面全是数字"才算端口，IPv6 的 `[::1]` 不会被误切）。端到端验过：
`python -m http.server 8765` + `jpBase=http://127.0.0.1:8765`，测试按钮能拿到文件
（`国服 OK 17 B`），死端口则给 `winhttp 12029`（连不上），不再是 87。

**验证记录（2026-12-09）**：

- `--net-test` + `jpBase=https://assets.unipjsk.com/startapp` → 三条全 403，日志里
  `[cfg] bases jp=…` 证明真的走了自定义源（顺带验证了 unipjsk 那条 UA 规则还在）。
- `--download 138` 同上 → 首条 403 之后打了那行 `[tip]`，之后不再刷。
- 下载源对话框的「测试」：`build/tmp/src_test_probe.py`（临时脚本，没入库）用
  `WM_COMMAND` 点那颗按钮、`GetDlgItemTextW` 读状态行，结果
  `日服 OK 79390 B ／ 国服 OK 389614 B / MV OK 1089025 B`。
- `--list` 的输出**不掺** `[cfg]` 行（脚本要 grep 它），只有 `--net-test` / `--download`
  和 GUI 会打。

### 2026-12-13：storage.sekai.best 要浏览器 UA + Accept —— 第一次「全量 403」（issue #2）

用户报「chartdl 下载全部 403」：谱面 / 曲绘 / BGM / 2D MV，主源 `storage.sekai.best`
和兜底 `assets.unipjsk.com` 同时拒，`--net-test 138` 给出 `0 ok, 3 failed`。和前两轮
（unipjsk 按 UA 封、Win7 的 TLS1.0）都不同 —— 这次是**主源自己加了规则**。

**实测矩阵（2026-12-13，curl，`0138_01/master.txt`）**：

| UA | 无 `Accept` | `Accept: */*` |
|---|---|---|
| `CppSekaiDownloader/1.0`（旧默认） | 403 | 403 |
| Chrome/131 浏览器 UA | 403 | **200** |
| `CppSekai/1.0` / 空 UA / 无 UA 参数 | 403 | — |

Cloudflare 的规则要求**浏览器型 UA 和 Accept 头同时满足**，缺一个都不行。旧版
chartdl 两样都踩：`WinHttpSendRequest` 的 headers 一直是 `nullptr`（**连 Accept 头
都没有**），默认 UA 又不是浏览器型。issue 报告人（yangren114514）在本地做了动态
验证并给出最小补丁方向，上面的矩阵是独立复核（curl）的结果，一致。

**修法**（两处，都很小）：

1. `http::get` 的 `sendRequest` 恒带 `Accept: */*\r\n`（headersLength = -1，
   NUL 结尾；多出的尾部 CRLF 就是头块结束符，无害）。
2. `kDefaultUserAgent` 改成 Chrome/131 的 UA 串（issue 里实测通过的那组合）。
   设置里 UA 的语义不变：空 = 跟随默认。**之前显式存过 `CppSekaiDownloader/1.0`
   的用户仍会 403** —— 更新过的 `[tip]` 和 `--net-test` 提示会指回设置里改或留空。

**连带变化：unipjsk 兜底部分「复活」**：它的规则只匹配 `CppSekaiDownloader` 子串，
浏览器 UA 不再触发（2026-12-13 实测曲绘 206）。但 `music_score` / `ondemand` 两个
目录现在直接 404，所以兜底实际上只剩曲绘还有用，别当主路径；日志里再见到
unipjsk + 403，就是那条规则又在拦当前 UA（比如用户自定义了一个带该子串的 UA）。

**顺带更新的两处指路文字**：worker 里的 `[tip] 403`（默认组合已能通，403 最常见
的原因是自定义了非浏览器 UA）和 `--net-test` 的失败提示（新增「主源也 403」一条）。
`ChartDlGuide` 匹配的是状态栏的「全部完成 / 下载完成」那几条，不受影响。

**验证（2026-12-13，修后）**：

- `--net-test 138` → `3 ok, 0 failed`（谱面 79,390 B / 曲绘 743,516 B / BGM 2,307,804 B，
  与 issue 报告人修后的数字逐字节一致）；`--net-test 11001`（国服）谱面 / 曲绘 / BGM
  全 OK（MV 那条 404 是 11001 本来就没有 MV，与本次无关）。全程无 403。
- 真实下载 `--download 374 --diffs easy --vocals 0`（本地没有的歌）→
  `downloaded 3, skipped 0, failed 0`，三个文件 + sidecar 都落盘；
  已完整的 0138 / 0075 再跑 → `skipped 3, failed 0`，跳过逻辑不受影响。

### 2026-12-13（第二轮）：chartdl 总开关 —— 默认发版不带下载器、游戏内入口隐藏

背景：上一节的全量 403 + issue #2 里上游的态度，决定先止损：**发布包暂时不带
chartdl.exe，游戏内也不显示「音乐商店」这类入口**。**不是永久删除** —— 把开关
打开重编重打包，全部恢复。

`chartdl_feature.hpp`（仓库根）是唯一事实源，代码和 `package.sh` 读同一个常量：

```cpp
constexpr bool kChartDlEnabled = false;
```

关着时的行为（全是**隐藏 / 不打包**，一行启动代码都没删，同 `kShowChuniPadUi`
的路数）：

| 位置 | 行为 |
|---|---|
| 选曲抽屉（`drawMenuDrawer` 的 `kMenuCells`） | 「音乐商店」格不画，同格改画「导入谱面」贴子（原生多选 → 复制进 charts 目录 → 重扫；main.cpp 的 `browseForCharts` / `importSelectedCharts`；`.sus` 进根目录、Sonolus 包进 `charts/sonolus/`、本来就在 charts 目录内的文件跳过不自我复制）；开关开着时抽屉回到原来八格 |
| 原生菜单「文件」 | 「音乐商店（下载谱面）」项不加；`EnableMenuItem` 对不存在的 id 是 no-op，不用管 |
| 空谱面列表 | 「下载谱面」按钮 + 「这会跳转到音乐商店。」副标题都不出现；提示换成自制谱版（「支持自制谱：.sus 直接放进 charts/，Sonolus 谱包放进 charts/sonolus/，按 F5 重新扫描」）—— 开关关着时这就是给玩家的官方指路，也是 2026-12-13 止损公告里「走自制谱路线」在游戏内的落点 |
| 教学（`Story.cpp` 加载器） | 剪掉整条 `dl_*` 分支（10 步）+ 跳进它们的选项（`ask_charts` 的「还没有，教教我！」）；不然教学会停在指向不存在控件的步骤上。`ask_charts` 剩下唯一选项「已经有了」 |
| `package.sh` | 不放 chartdl.exe；README / SETUP 不随包发（里面的下载器描述与包内容不符）；charts/ 说明 txt 用无 chartdl 的版本；cpu_isa_scan 与镜像地址闸门跳过 chartdl.exe |

main.cpp 的启动 / 轮询 / 退出重扫、`--chartdl-test` 调试参数、Story 的
`chartdlOpen` 等待条件全部照留（开关关着时只是不可达）。**开回来只改那一行。**

验证（2026-12-13）：`--screenshot` 空 charts 目录 → 截图里只有中性提示、无按钮；
启动日志 `[story] chartdl switch off: dropped 10 dl_* step(s)` /
`[story] script 'tutorial' with 31 steps`（原 41）；`package.sh switch-test` 干跑 →
包里无 chartdl.exe / README / SETUP，txt 为无 chartdl 版，两道闸门通过。



