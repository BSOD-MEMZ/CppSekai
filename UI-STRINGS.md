# UI-STRINGS.md — 会显示给用户的字符串清单

> 口径：**只收会出现在屏幕上、需要翻译的字符串**（截至 2026-11-18 的源码）。
> 由 `.workbuddy/tools/gen_ui_string_inventory.py` 生成，改了 UI 文字后重跑即可：
> `python .workbuddy/tools/gen_ui_string_inventory.py`
>
> **不收**：日志（`platform::logf` / `printf` / `appendLog` …）、内部错误文本、
> 资源路径与 json 键名、贴图里画好的字（`PERFECT` / `FULL COMBO` / `LIVE RESULT`
> 都是 sprite，源码里没有对应字符串）、以及数据表内容（`musics.json` 歌名、
> `music-aliases.json` 别名、`assets/story/scripts/*.json` 剧情台词）。
>
> 共 **703** 条，分 **87** 个区块。行号会随代码漂移，区块标题比行号可靠。
>
> ⚠️ 两块**不要翻译**：
> 1. `platform/ChartDlGuide.cpp` 的「全部完成 / 完成，失败 / 下载完成 / 已经下载完整」——
>    那是用来**匹配**下载器状态栏文字的，翻了就认不出进度。
> 2. `main.cpp` 的角色 / 团体名对照表——中日双名本来就内置，属于数据不是界面文案。

### 打开谱面 · 文件对话框

| 文件:行 | 原文 |
|---|---|
| `main.cpp:119` | SUS 谱面 (*.sus) |
| `main.cpp:120` | Sonolus 谱面 (*.nsld;*.scp;*.nxsp;*.oskp;*.json) |
| `main.cpp:122` | 所有文件 (*.*) |
| `main.cpp:131` | 打开 SUS 谱面 |

### 命令行 --help（面向高级用户，一般不进翻译）

| 文件:行 | 原文 |
|---|---|
| `main.cpp:670` | into the window (letterbox). Same as the 渲染模式 setting.\n |

### 设置 · 演奏 / 画面 / 外观

| 文件:行 | 原文 |
|---|---|
| `main.cpp:4801` | 头像保存失败，请选择另一张图片。 |
| `main.cpp:4975` | (无昵称) |
| `main.cpp:5000` | 星乃一歌 |
| `main.cpp:5000` | 星乃一歌 |
| `main.cpp:5000` | 天馬咲希 |
| `main.cpp:5000` | 天马咲希 |
| `main.cpp:5001` | 望月穂波 |
| `main.cpp:5001` | 望月穗波 |
| `main.cpp:5001` | 日野森志歩 |
| `main.cpp:5001` | 日野森志步 |
| `main.cpp:5002` | 花里みのり |
| `main.cpp:5002` | 花里实乃里 |
| `main.cpp:5002` | 桐谷遥 |
| `main.cpp:5002` | 桐谷遥 |
| `main.cpp:5003` | 桃井愛莉 |
| `main.cpp:5003` | 桃井爱莉 |
| `main.cpp:5003` | 日野森雫 |
| `main.cpp:5003` | 日野森雫 |
| `main.cpp:5004` | 小豆沢こはね |
| `main.cpp:5004` | 小豆泽心羽 |
| `main.cpp:5004` | 白石杏 |
| `main.cpp:5004` | 白石杏 |
| `main.cpp:5005` | 東雲彰人 |
| `main.cpp:5005` | 东云彰人 |
| `main.cpp:5005` | 青柳冬弥 |
| `main.cpp:5005` | 青柳冬弥 |
| `main.cpp:5006` | 天馬司 |
| `main.cpp:5006` | 天马司 |
| `main.cpp:5006` | 鳳えむ |
| `main.cpp:5006` | 凤笑梦 |
| `main.cpp:5007` | 草薙寧々 |
| `main.cpp:5007` | 草薙宁宁 |
| `main.cpp:5007` | 神代類 |
| `main.cpp:5007` | 神代类 |
| `main.cpp:5008` | 宵崎奏 |
| `main.cpp:5008` | 宵崎奏 |
| `main.cpp:5008` | 朝比奈まふゆ |
| `main.cpp:5008` | 朝比奈真冬 |
| `main.cpp:5009` | 東雲絵名 |
| `main.cpp:5009` | 东云绘名 |
| `main.cpp:5009` | 暁山瑞希 |
| `main.cpp:5009` | 晓山瑞希 |
| `main.cpp:5010` | 初音ミク |
| `main.cpp:5010` | 初音未来 |
| `main.cpp:5010` | 鏡音リン |
| `main.cpp:5010` | 镜音铃 |
| `main.cpp:5011` | 鏡音レン |
| `main.cpp:5011` | 镜音连 |
| `main.cpp:5011` | 巡音ルカ |
| `main.cpp:5011` | 巡音流歌 |
| `main.cpp:5016` | Wonderlands×Showtime |
| `main.cpp:5016` | 25時、ナイトコードで。 |
| `main.cpp:5016` | 虚拟歌手 |
| `main.cpp:5024` | 系统（启动/窗口/菜单） |
| `main.cpp:5025` | 选曲（界面/下载/猜歌） |
| `main.cpp:5026` | 剧情（教学/脚本） |
| `main.cpp:5027` | 演奏（判定/暂停/结算） |
| `main.cpp:5028` | 音频（播放/音效） |
| `main.cpp:5029` | 输入（手柄/键盘/触摸） |
| `main.cpp:5030` | 渲染（OpenGL/帧统计） |
| `main.cpp:5031` | 多人游玩（房间同步） |
| `main.cpp:5047` | 虚拟歌手 ver |
| `main.cpp:5052` | 指定歌手 |
| `main.cpp:5055` | 指定歌手 |
| `main.cpp:5057` | セカイver |
| `main.cpp:5124` | 演奏 |
| `main.cpp:5124` | 画面 |
| `main.cpp:5124` | 外观 |
| `main.cpp:5124` | 判定 |
| `main.cpp:5125` | 系统 |
| `main.cpp:5125` | 账户 |
| `main.cpp:5125` | 关于 |
| `main.cpp:5242` | 音量 |
| `main.cpp:5244` | BGM 音量 |
| `main.cpp:5255` | 音效音量 |
| `main.cpp:5268` | 手感 |
| `main.cpp:5270` | 音频偏移 |
| `main.cpp:5277` | 音符速度 |
| `main.cpp:5292` | 奖励 |
| `main.cpp:5295` | 演出能量（经验 ×%.0f） |

### 设置 · 判定 / 系统

| 文件:行 | 原文 |
|---|---|
| `main.cpp:5367` | 按键映射　%s |
| `main.cpp:5376` | 中二节奏手台 |
| `main.cpp:5389` | 中间 12 列（上下排）= 12 轨，AIR 键 = Flick |
| `main.cpp:5406` | 手柄 |
| `main.cpp:5408` | 手柄震动 |
| `main.cpp:5419` | 震动 |
| `main.cpp:5424` | 命中 Flick 时震动 |
| `main.cpp:5431` | 命中绝赞（黄键）时震动 |
| `main.cpp:5438` | MISS 时震动 |
| `main.cpp:5485` | 界面与渲染 |
| `main.cpp:5490` | 界面缩放 |
| `main.cpp:5505` | 选曲和演出时仅能设置最高 100% 缩放 |
| `main.cpp:5508` | 渲染模式 |
| `main.cpp:5514` | 跟随窗口分辨率 |
| `main.cpp:5514` | 固定分辨率 |
| `main.cpp:5529` | 性能 |
| `main.cpp:5531` | 帧率上限 |
| `main.cpp:5539` | 显示帧率 |
| `main.cpp:5545` | 当前 %.0f fps |
| `main.cpp:5550` | 窗口 |
| `main.cpp:5552` | 分辨率 |
| `main.cpp:5557` | 自定义… |
| `main.cpp:5591` | 窗口模式 |
| `main.cpp:5617` | 原生菜单栏 |
| `main.cpp:5633` | 界面 |
| `main.cpp:5636` | 显示播放进度条 |
| `main.cpp:5647` | 经典开屏画面 |
| `main.cpp:5655` | 打击特效 |
| `main.cpp:5665` | 弱化打击特效 |
| `main.cpp:5675` | 背景 |
| `main.cpp:5680` | 选曲背景 |
| `main.cpp:5686` | 默认渐变 |
| `main.cpp:5686` | 桌面壁纸 |
| `main.cpp:5686` | Aero 玻璃 |
| `main.cpp:5687` | 默认渐变 |
| `main.cpp:5687` | 桌面壁纸 |

### 设置 · 诊断（日志分类 / 结束实例）

| 文件:行 | 原文 |
|---|---|
| `main.cpp:5720` | 背景模糊 |
| `main.cpp:5727` | 背景模糊 |
| `main.cpp:5737` | 背景变暗 |
| `main.cpp:5740` | 背景变暗 |

### 设置 · 账户（用户 / 导入导出）

| 文件:行 | 原文 |
|---|---|
| `main.cpp:5835` | 判定窗口 (ms) |
| `main.cpp:5867` | Bad 与 Miss 同步 |
| `main.cpp:5888` | 长条容错 (ms) |
| `main.cpp:5902` | 松手容错 %.0f |
| `main.cpp:5904` | 起按容错 %.0f |
| `main.cpp:5917` | 严格 Flick 方向 |
| `main.cpp:5924` | Flick 视作 Tap |
| `main.cpp:5937` | 触摸轨迹日志 |
| `main.cpp:5950` | 生命 / 综合力 |

### 设置 · 关于

| 文件:行 | 原文 |
|---|---|
| `main.cpp:6016` | 窗口行为 |
| `main.cpp:6019` | 失焦时自动暂停 |
| `main.cpp:6026` | 最小化窗口静音 |
| `main.cpp:6037` | 系统集成 |
| `main.cpp:6040` | 启用 SMTC 汇报 |
| `main.cpp:6058` | 关联 .sus 谱面文件 |
| `main.cpp:6075` | 开始游戏时切到英文输入法 |
| `main.cpp:6085` | 隐藏系统触摸特效 |
| `main.cpp:6097` | 多实例 |
| `main.cpp:6099` | 多开 |
| `main.cpp:6103` | 只允许一个实例 |
| `main.cpp:6103` | 允许多开，新实例登录另一个用户 |

### 键位设置 / 多开确认

| 文件:行 | 原文 |
|---|---|
| `main.cpp:6165` | 多人游玩已开启，重开所有窗口生效。 |
| `main.cpp:6171` | 诊断 |
| `main.cpp:6181` | 日志输出　%d/%d 类 |
| `main.cpp:6193` | 结束当前实例 |
| `main.cpp:6201` | 确认结束？ |
| `main.cpp:6213` | 结束所有实例 |
| `main.cpp:6248` | 用户 |
| `main.cpp:6285` | 当前 |
| `main.cpp:6309` | 新建用户 |
| `main.cpp:6310` | 用户 2 |
| `main.cpp:6312` | 用户 |
| `main.cpp:6344` | 确认删除？ |
| `main.cpp:6372` | 删除用户 |
| `main.cpp:6379` | 导出 |
| `main.cpp:6397` | 已导出： |
| `main.cpp:6405` | 导入 |
| `main.cpp:6417` | (无昵称) |
| `main.cpp:6423` | 不是用户数据文件： |
| `main.cpp:6445` | 资料 |
| `main.cpp:6447` | 昵称 |
| `main.cpp:6475` | 学校 / 组织 |
| `main.cpp:6489` | 等级 |
| `main.cpp:6489` | 本级经验 |
| `main.cpp:6493` | 签名 |
| `main.cpp:6511` | 头像 |

### 退出确认

| 文件:行 | 原文 |
|---|---|
| `main.cpp:6556` | 清除头像 |
| `main.cpp:6561` | 支持 PNG/JPG/BMP，建议使用正方形图片。 |

### 删除歌曲确认

| 文件:行 | 原文 |
|---|---|
| `main.cpp:6752` | 按键映射 |

### 导入用户数据

| 文件:行 | 原文 |
|---|---|
| `main.cpp:6819` | 恢复默认键位 |
| `main.cpp:6828` | 确定 |
| `main.cpp:6874` | 默认歌手 |

### 多人游玩已开启 · 重启提示

| 文件:行 | 原文 |
|---|---|
| `main.cpp:6889` | セカイver |
| `main.cpp:6894` | 虚拟歌手 ver |
| `main.cpp:6899` | 指定歌手 |

### 选曲 · 顶栏按钮

| 文件:行 | 原文 |
|---|---|
| `game/SongSelect.cpp:3800` | 排序：名称 |
| `game/SongSelect.cpp:3800` | 排序：难度 |

### 选曲 · 收藏 / 删除谱面

| 文件:行 | 原文 |
|---|---|
| `game/SongSelect.cpp:4128` | 综合力 |
| `game/SongSelect.cpp:4144` | 综合力 = 队伍里 5 张卡片的数值合计 |

### 选曲 · 猜歌

| 文件:行 | 原文 |
|---|---|
| `game/SongSelect.cpp:5818` | 搜索 |

### 原生菜单栏

| 文件:行 | 原文 |
|---|---|
| `platform/NativeMenu.cpp:39` | 打开谱面(&O)...\tCtrl+O |
| `platform/NativeMenu.cpp:41` | 设置(&S)... |
| `platform/NativeMenu.cpp:43` | 刷新谱面列表(&R)\tF5 |
| `platform/NativeMenu.cpp:44` | 音乐商店（下载谱面）(&D)... |
| `platform/NativeMenu.cpp:46` | 结束当前实例(&C) |
| `platform/NativeMenu.cpp:47` | 结束所有实例(&A)... |
| `platform/NativeMenu.cpp:48` | 文件(&F) |
| `platform/NativeMenu.cpp:54` | 加入收藏夹(&F) |
| `platform/NativeMenu.cpp:55` | 删除谱面文件(&D)... |
| `platform/NativeMenu.cpp:56` | 编辑(&E) |
| `platform/NativeMenu.cpp:64` | 窗口模式(&W) |
| `platform/NativeMenu.cpp:69` | 按名称(&N) |
| `platform/NativeMenu.cpp:70` | 按难度(&L) |
| `platform/NativeMenu.cpp:71` | 排序方式(&O) |
| `platform/NativeMenu.cpp:74` | 关闭(&O) |
| `platform/NativeMenu.cpp:75` | 按难度段(&D) |
| `platform/NativeMenu.cpp:76` | 按读音(&R) |
| `platform/NativeMenu.cpp:77` | 按首字(&I) |
| `platform/NativeMenu.cpp:78` | 按收藏(&F) |
| `platform/NativeMenu.cpp:79` | 分组依据(&P) |
| `platform/NativeMenu.cpp:82` | 显示帧率(&F) |
| `platform/NativeMenu.cpp:85` | 显示播放进度条(&B) |
| `platform/NativeMenu.cpp:86` | 弱化打击特效(&E) |
| `platform/NativeMenu.cpp:87` | 视图(&V) |
| `platform/NativeMenu.cpp:91` | 关于本软件(&A) |
| `platform/NativeMenu.cpp:92` | 许可与免责声明(&L) |
| `platform/NativeMenu.cpp:95` | 访问 xxtsoft(&X) |
| `platform/NativeMenu.cpp:96` | 帮助(&H) |
| `platform/NativeMenu.cpp:212` | 取消收藏(&F) |
| `platform/NativeMenu.cpp:212` | 加入收藏夹(&F) |

### 开头卡片 · 曲目信息

| 文件:行 | 原文 |
|---|---|
| `game/Intro.cpp:726` | 作词： |
| `game/Intro.cpp:726` | 作曲： |
| `game/Intro.cpp:726` | 编曲： |
| `game/Intro.cpp:727` | 演唱： |

### 教学 · 命名提示

| 文件:行 | 原文 |
|---|---|
| `game/Story.cpp:64` | *之后也可更改。 |
| `game/Story.cpp:65` | 「世界」的居民 |
| `game/Story.cpp:66` | 确定 |

### 教学 · 完成按钮

| 文件:行 | 原文 |
|---|---|
| `game/Story.cpp:846` | 完成 |

### 教学 · 名字长度提示

| 文件:行 | 原文 |
|---|---|
| `game/Story.cpp:917` | 名字最多可输入 |
| `game/Story.cpp:917` | 个字符。 |

### 教学 · 操作提示

| 文件:行 | 原文 |
|---|---|
| `game/StoryUi.cpp:904` | 松手就选它 |
| `game/StoryUi.cpp:904` | 点一下选这个 |

### 教学 · 图片缺失

| 文件:行 | 原文 |
|---|---|
| `game/StoryUi.cpp:963` | （图片没找到） |

### 角色 / 团体名对照表（数据，中日双名已内置，不需翻译）

| 文件:行 | 原文 |
|---|---|
| `main.cpp:4600` | 宽松 |
| `main.cpp:4600` | 标准 |
| `main.cpp:4600` | 严格 |
| `main.cpp:4608` | 宽容 |
| `main.cpp:4608` | 较紧 |
| `main.cpp:4608` | 严格 |

### 系统集成 · 文件类型名

| 文件:行 | 原文 |
|---|---|
| `platform/ShellIntegration.cpp:18` | SUS 谱面 (CppSekai) |

### 下载器 · 窗口标题匹配

| 文件:行 | 原文 |
|---|---|
| `platform/ChartDlGuide.cpp:24` | CppSekai 谱面下载器 |

### 下载器 · 状态栏文字匹配（改了就认不出来，不要翻译）

| 文件:行 | 原文 |
|---|---|
| `platform/ChartDlGuide.cpp:254` | 全部完成 |
| `platform/ChartDlGuide.cpp:254` | 完成，失败 |
| `platform/ChartDlGuide.cpp:255` | 已经下载完整 |
| `platform/ChartDlGuide.cpp:255` | 下载完成 |

### 下载器 · 窗口标题

| 文件:行 | 原文 |
|---|---|
| `downloader/chartdl.cpp:2186` | 个文件（ |
| `downloader/chartdl.cpp:2189` | ，失败 |
| `downloader/chartdl.cpp:2189` | 个（可能被占用） |

### 下载器 · 详情面板

| 文件:行 | 原文 |
|---|---|
| `downloader/chartdl.cpp:3230` | 这首歌已经下载完整了 |
| `downloader/chartdl.cpp:3270` | 这一行不是可下载的文件 |
| `downloader/chartdl.cpp:3275` | 这一项已经在输出目录里了 |
| `downloader/chartdl.cpp:3280` | 这首歌没有这一档 |

### 下载器 · 窗口标题

| 文件:行 | 原文 |
|---|---|
| `downloader/chartdl.cpp:3519` | 已下载 |

### 下载器 · 主窗口控件

| 文件:行 | 原文 |
|---|---|
| `downloader/chartdl.cpp:2452` | CppSekai 谱面下载器 |
| `downloader/chartdl.cpp:2530` | 关闭窗口时 |
| `downloader/chartdl.cpp:2531` | 退出程序 |
| `downloader/chartdl.cpp:2533` | 隐藏到托盘 |
| `downloader/chartdl.cpp:2535` | 下载与提醒 |
| `downloader/chartdl.cpp:2536` | 下载完成后弹出气泡提醒 |
| `downloader/chartdl.cpp:2538` | 最小化时收进托盘 |
| `downloader/chartdl.cpp:2540` | 并发连接数 |
| `downloader/chartdl.cpp:2557` | 数据来源与致谢 |
| `downloader/chartdl.cpp:2558` | 谱面：sekai.best（storage.sekai.best） |
| `downloader/chartdl.cpp:2559` | BGM/曲绘：unipjsk（assets.unipjsk.com） |
| `downloader/chartdl.cpp:2560` | 2D MV：exmeaning（storage.exmeaning.com） |
| `downloader/chartdl.cpp:2561` | 感谢以上镜像站，以及 sekai-world 的 master 镜像。 |
| `downloader/chartdl.cpp:2563` | 确定 |
| `downloader/chartdl.cpp:2564` | 取消 |

### 下载器 · 托盘 / 气泡

| 文件:行 | 原文 |
|---|---|
| `downloader/chartdl.cpp:2664` | 下载器设置 |
| `downloader/chartdl.cpp:2692` | 输出目录 |
| `downloader/chartdl.cpp:2694` | 浏览… |
| `downloader/chartdl.cpp:2695` | 打开目录 |
| `downloader/chartdl.cpp:2697` | 搜索 |
| `downloader/chartdl.cpp:2699` | 下载勾选的歌曲 |
| `downloader/chartdl.cpp:2700` | 全选 / 全不选 |

### 下载器 · 删除确认 / 提示

| 文件:行 | 原文 |
|---|---|
| `downloader/chartdl.cpp:2751` | （在左边选一首歌） |
| `downloader/chartdl.cpp:2765` | 内容 |
| `downloader/chartdl.cpp:2769` | 文件 |
| `downloader/chartdl.cpp:2778` | 别名 |
| `downloader/chartdl.cpp:2791` | 别名 |
| `downloader/chartdl.cpp:2800` | 就绪 |

### 下载器 · 已下载完整

| 文件:行 | 原文 |
|---|---|
| `downloader/chartdl.cpp:2931` | 选择谱面输出目录 |

### 下载器 · 详情面板

| 文件:行 | 原文 |
|---|---|
| `downloader/chartdl.cpp:3356` | 剩余 |
| `downloader/chartdl.cpp:3359` | 下载中 |
| `downloader/chartdl.cpp:3360` | 个文件 |
| `downloader/chartdl.cpp:3366` | 全部完成 |
| `downloader/chartdl.cpp:3366` | 完成，失败 |
| `downloader/chartdl.cpp:3366` | 个 |
| `downloader/chartdl.cpp:3387` | 成功 %zu，跳过 %zu，失败 %zu |
| `downloader/chartdl.cpp:3391` | 下载完成 |
| `downloader/chartdl.cpp:3391` | 下载完成（有失败） |

### 其他（未归类，需人工确认）

| 文件:行 | 原文 |
|---|---|
| `downloader/chartdl.cpp:170` | （超时） |
| `downloader/chartdl.cpp:171` | （域名解析失败） |
| `downloader/chartdl.cpp:172` | （请求被取消） |
| `downloader/chartdl.cpp:173` | （连不上服务器：网络 / 防火墙 / 代理） |
| `downloader/chartdl.cpp:174` | （证书不受信任） |
| `downloader/chartdl.cpp:175` | （证书吊销信息不可用） |
| `downloader/chartdl.cpp:176` | （安全通道错误：TLS 版本 / 加密套件被拒） |
| `downloader/chartdl.cpp:177` | （TLS 握手失败：老系统没开 TLS1.2（Win7 要 KB3140245）， |
| `downloader/chartdl.cpp:178` | 或代理在做中间人） |
| `downloader/chartdl.cpp:1322` | ；另一个地址： |
| `downloader/chartdl.cpp:1392` | 不到 1 秒 |
| `downloader/chartdl.cpp:1397` | %d 分 %d 秒 |
| `downloader/chartdl.cpp:1399` | %d 秒 |
| `downloader/chartdl.cpp:1430` | [--delete-selected]       press 删除文件 on that row, with no\n |
| `downloader/chartdl.cpp:1492` | 试试 netsh winhttp reset proxy\n |
| `downloader/chartdl.cpp:1493` | winhttp 12175 / 12157    -> TLS 握手被拒（同上第一条）\n |
| `downloader/chartdl.cpp:1759` | 曲名 |
| `downloader/chartdl.cpp:1759` | 演唱版本 |
| `downloader/chartdl.cpp:1759` | 读音 |
| `downloader/chartdl.cpp:1762` | 状态 |
| `downloader/chartdl.cpp:2000` | 版本 |
| `downloader/chartdl.cpp:2008` | 已下载 |
| `downloader/chartdl.cpp:2010` | 缺 MV |
| `downloader/chartdl.cpp:2012` | 部分 |
| `downloader/chartdl.cpp:2701` | 取消 |
| `downloader/chartdl.cpp:2704` | 删除文件 |
| `downloader/chartdl.cpp:2712` | 无MV |
| `downloader/chartdl.cpp:2713` | 原曲MV |
| `downloader/chartdl.cpp:2715` | 全部MV |
| `downloader/chartdl.cpp:2717` | 设置… |
| `downloader/chartdl.cpp:2739` | 下载内容 |
| `downloader/chartdl.cpp:2885` | 显示主窗口 |
| `downloader/chartdl.cpp:2887` | 退出 |
| `downloader/chartdl.cpp:2916` | CppSekai 谱面下载器仍在运行 |
| `downloader/chartdl.cpp:2917` | 双击托盘图标可恢复窗口。 |
| `downloader/chartdl.cpp:2985` | 正在取消… |
| `downloader/chartdl.cpp:2998` | 删除《 |
| `downloader/chartdl.cpp:2999` | 》在本地已下载的文件？\n\n |
| `downloader/chartdl.cpp:3000` | 谱面 / 音频 / 曲绘 / 2D MV / 元数据等将被永久删除。\n |
| `downloader/chartdl.cpp:3001` | 目录： |
| `downloader/chartdl.cpp:3002` | CppSekai 谱面下载器 |
| `downloader/chartdl.cpp:3004` | 已取消删除 |
| `downloader/chartdl.cpp:3107` | 没有勾选任何歌曲。 |
| `downloader/chartdl.cpp:3109` | 勾选的歌曲里没有要下载的内容 ——\n |
| `downloader/chartdl.cpp:3110` | 右侧「下载内容」一个勾都没有，MV 也是「无MV」。 |
| `downloader/chartdl.cpp:3112` | 所有歌曲已下载完成。 |
| `downloader/chartdl.cpp:3114` | CppSekai 谱面下载器 |
| `downloader/chartdl.cpp:3122` | 开始下载… |
| `downloader/chartdl.cpp:3123` | 首歌曲，共 |
| `downloader/chartdl.cpp:3124` | 个文件 === |
| `downloader/chartdl.cpp:3126` | 首已下载完整，已跳过 |
| `downloader/chartdl.cpp:3129` | 首没有勾任何内容，已跳过 |
| `downloader/chartdl.cpp:3141` | 要下载 MV 吗？\n\n |
| `downloader/chartdl.cpp:3142` | MV 下载链路的连接并不稳定且速度极慢，根据用户报告，下载单个 MV 都有可能花费数十分钟时间！ |
| `downloader/chartdl.cpp:3143` | CppSekai 谱面下载器 |
| `downloader/chartdl.cpp:3148` | 已保持无MV |
| `downloader/chartdl.cpp:3480` | （在左边选一首歌） |
| `downloader/chartdl.cpp:3510` | （没有这一档） |
| `downloader/chartdl.cpp:3534` | 曲绘 |
| `downloader/chartdl.cpp:3534` | 曲绘   已下载 |
| `downloader/chartdl.cpp:3545` | 元数据 |
| `downloader/chartdl.cpp:3545` | 元数据   已下载 |
| `downloader/chartdl.cpp:3557` | （这首歌没有演唱版本数据） |
| `downloader/chartdl.cpp:3572` | ♪ |
| `downloader/chartdl.cpp:3578` | 已下载 |
| `downloader/chartdl.cpp:3736` | CppSekai 谱面下载器 |
| `game/Result.cpp:1316` | 歌曲等级 |
| `game/Result.cpp:1401` | 得分 |
| `game/Result.cpp:1407` | 新纪录! |
| `game/Result.cpp:1419` | 最高得分 |
| `game/Result.cpp:1547` | 等级提升!  +%d EXP |
| `game/Result.cpp:1585` | 继续 |
| `game/SongSelect.cpp:624` | 「世界」ver. |
| `game/SongSelect.cpp:627` | 虚拟歌手ver. |
| `game/SongSelect.cpp:1240` | 默认用户 |
| `game/SongSelect.cpp:1997` | 丢弃 |
| `game/SongSelect.cpp:1997` | 音符 |
| `game/SongSelect.cpp:2173` | 初音ミク |
| `game/SongSelect.cpp:2173` | 鏡音リン |
| `game/SongSelect.cpp:2173` | 鏡音レン |
| `game/SongSelect.cpp:2174` | 巡音ルカ |
| `game/SongSelect.cpp:2175` | 天馬咲希 |
| `game/SongSelect.cpp:2175` | 星乃一歌 |
| `game/SongSelect.cpp:2176` | 日野森志歩 |
| `game/SongSelect.cpp:2176` | 望月穂波 |
| `game/SongSelect.cpp:2177` | 桐谷遥 |
| `game/SongSelect.cpp:2177` | 花里みのり |
| `game/SongSelect.cpp:2178` | 日野森雫 |
| `game/SongSelect.cpp:2178` | 桃井愛莉 |
| `game/SongSelect.cpp:2179` | 小豆沢こはね |
| `game/SongSelect.cpp:2179` | 白石杏 |
| `game/SongSelect.cpp:2180` | 東雲彰人 |
| `game/SongSelect.cpp:2180` | 青柳冬弥 |
| `game/SongSelect.cpp:2181` | 天馬司 |
| `game/SongSelect.cpp:2181` | 鳳えむ |
| `game/SongSelect.cpp:2182` | 神代類 |
| `game/SongSelect.cpp:2182` | 草薙寧々 |
| `game/SongSelect.cpp:2183` | 宵崎奏 |
| `game/SongSelect.cpp:2183` | 朝比奈まふゆ |
| `game/SongSelect.cpp:2184` | 暁山瑞希 |
| `game/SongSelect.cpp:2184` | 東雲絵名 |
| `game/SongSelect.cpp:2380` | その他 |
| `game/SongSelect.cpp:2395` | その他 |
| `game/SongSelect.cpp:2408` | その他 |
| `game/SongSelect.cpp:2421` | あ |
| `game/SongSelect.cpp:2421` | か |
| `game/SongSelect.cpp:2421` | さ |
| `game/SongSelect.cpp:2421` | た |
| `game/SongSelect.cpp:2422` | な |
| `game/SongSelect.cpp:2422` | は |
| `game/SongSelect.cpp:2422` | ま |
| `game/SongSelect.cpp:2422` | や |
| `game/SongSelect.cpp:2423` | ら |
| `game/SongSelect.cpp:2423` | わ |
| `game/SongSelect.cpp:2425` | その他 |
| `game/SongSelect.cpp:2435` | あ |
| `game/SongSelect.cpp:2438` | た |
| `game/SongSelect.cpp:2441` | や |
| `game/SongSelect.cpp:2445` | その他 |
| `game/SongSelect.cpp:2549` | 其他 |
| `game/SongSelect.cpp:2549` | 收藏 |
| `game/SongSelect.cpp:3397` | 暂无其他演唱版本 |
| `game/SongSelect.cpp:3763` | 音乐商店 |
| `game/SongSelect.cpp:3764` | 猜歌 |
| `game/SongSelect.cpp:3765` | 刷新列表 |
| `game/SongSelect.cpp:3766` | 设置 |
| `game/SongSelect.cpp:3767` | 个人资料 |
| `game/SongSelect.cpp:3768` | 随机选曲 |
| `game/SongSelect.cpp:3769` | 筛选 |
| `game/SongSelect.cpp:3770` | 排序 |
| `game/SongSelect.cpp:3899` | 自动编成尚未实现。 |
| `game/SongSelect.cpp:4074` | 卡组系统尚未实现，现在只有一套队伍。 |
| `game/SongSelect.cpp:4096` | 自动编成 |
| `game/SongSelect.cpp:4098` | 自动编成尚未实现。 |
| `game/SongSelect.cpp:4114` | 当前队伍 |
| `game/SongSelect.cpp:4166` | 角色牵绊等级 |
| `game/SongSelect.cpp:4168` | 角色羁绊等级尚未实现。 |
| `game/SongSelect.cpp:4197` | 排序 |
| `game/SongSelect.cpp:4202` | 排序：按名称 |
| `game/SongSelect.cpp:4202` | 排序：按等级 |
| `game/SongSelect.cpp:4238` | 卡组编成功能尚未实现。 |
| `game/SongSelect.cpp:4487` | 无 MV |
| `game/SongSelect.cpp:4534` | 关闭 |
| `game/SongSelect.cpp:4534` | 开启 |
| `game/SongSelect.cpp:4707` | 确定 |
| `game/SongSelect.cpp:4945` | セカイ |
| `game/SongSelect.cpp:4948` | バーチャル |
| `game/SongSelect.cpp:4956` | 他 |
| `game/SongSelect.cpp:5849` | 剪切 |
| `game/SongSelect.cpp:5854` | 复制 |
| `game/SongSelect.cpp:5857` | 粘贴 |
| `game/SongSelect.cpp:5870` | 清空 |
| `game/SongSelect.cpp:5925` | 封面 |
| `game/SongSelect.cpp:5925` | 歌单 |
| `game/SongSelect.cpp:6524` | 加入收藏夹 |
| `game/SongSelect.cpp:6524` | 取消收藏 |
| `game/SongSelect.cpp:6538` | 删除谱面文件… |
| `game/SongSelect.cpp:6677` | 这个筛选条件下没有谱面。换个团体，或者点「筛选」把条件放开 |
| `game/SongSelect.cpp:6678` | 没有找到谱面。把 .sus 放到 charts/ 目录下，再按 F5 重新扫描 |
| `game/SongSelect.cpp:6683` | 清除全部筛选 |
| `game/SongSelect.cpp:6699` | 这会清掉团体页签、搜索框和「筛选」里的全部条件。 |
| `game/SongSelect.cpp:6709` | 下载谱面 |
| `game/SongSelect.cpp:6717` | 这会跳转到音乐商店。 |
| `game/SongSelect.cpp:6862` | 原曲 |
| `game/SongSelect.cpp:6925` | 楽曲Lv. |
| `game/SongSelect.cpp:6925` | 歌曲等级 |
| `game/SongSelect.cpp:8045` | 确定 |
| `game/SongSelect.cpp:8186` | 没有 |
| `game/SongSelect.cpp:8187` | 失败 |
| `game/SongSelect.cpp:8188` | 已开始 |
| `game/SongSelect.cpp:8189` | 未确定 |
| `game/SongSelect.cpp:8190` | 选择难度 |
| `game/SongSelect.cpp:8240` | 按名称 |
| `game/SongSelect.cpp:8240` | 按难度 |
| `game/SongSelect.cpp:8244` | 排序： |
| `game/SongSelect.cpp:8511` | 个人资料 |
| `game/SongSelect.cpp:8517` | 昵称 |
| `game/SongSelect.cpp:8520` | （未设置） |
| `game/SongSelect.cpp:8522` | 学校 / 组织 |
| `game/SongSelect.cpp:8525` | （未设置） |
| `game/SongSelect.cpp:8528` | 签名 |
| `game/SongSelect.cpp:8540` | %d 次   平均 %.0f |
| `game/SongSelect.cpp:8544` | 等级 |
| `game/SongSelect.cpp:8545` | 游玩 / 平均分 |
| `game/SongSelect.cpp:8561` | 到下一级 %d / %d EXP |
| `game/SongSelect.cpp:8570` | 关闭 |
| `game/SongSelect.cpp:8614` | 猜歌 |
| `game/SongSelect.cpp:8622` | 正在准备题库… |
| `game/SongSelect.cpp:8622` | 没有可用的题库 |
| `game/SongSelect.cpp:8626` | 首次加载请耐心等待。 |
| `game/SongSelect.cpp:8627` | 找不到 music-aliases.json，或者别名表过小。 |
| `game/SongSelect.cpp:8644` | 关闭 |
| `game/SongSelect.cpp:8650` | 这个别名指的是哪首歌？ |
| `game/SongSelect.cpp:8741` | 答对了！ |
| `game/SongSelect.cpp:8742` | 答错了，正确答案是「 |
| `game/SongSelect.cpp:8745` | 答对 %d / %d    连对 %d（最佳 %d） |
| `game/SongSelect.cpp:8758` | 下一题 |
| `game/SongSelect.cpp:8758` | 跳过 |
| `game/SongSelect.cpp:8762` | 关闭 |
| `game/SongSelect.cpp:8941` | クリア状況 |
| `game/SongSelect.cpp:8941` | 通关状况 |
| `game/SongSelect.cpp:8952` | すべて |
| `game/SongSelect.cpp:8952` | 全部 |
| `game/SongSelect.cpp:8953` | 未クリア |
| `game/SongSelect.cpp:8953` | 未通关 |
| `game/SongSelect.cpp:8954` | 未フルコンボ |
| `game/SongSelect.cpp:8954` | 未全连 |
| `game/SongSelect.cpp:8955` | 未AP |
| `game/SongSelect.cpp:8955` | 未AP |
| `game/SongSelect.cpp:8956` | 未S评级 |
| `game/SongSelect.cpp:8956` | 未スコアS |
| `game/SongSelect.cpp:8975` | 2DMVあり |
| `game/SongSelect.cpp:8975` | 3DMVあり |
| `game/SongSelect.cpp:8975` | MVなし |
| `game/SongSelect.cpp:8975` | 原曲MVあり |
| `game/SongSelect.cpp:8977` | 无MV |
| `game/SongSelect.cpp:8977` | 有2DMV |
| `game/SongSelect.cpp:8977` | 有3DMV |
| `game/SongSelect.cpp:8977` | 有原曲MV |
| `game/SongSelect.cpp:8992` | 曲目 |
| `game/SongSelect.cpp:8992` | 楽曲 |
| `game/SongSelect.cpp:8995` | APPENDあり |
| `game/SongSelect.cpp:8995` | すべて |
| `game/SongSelect.cpp:8995` | クリエイト譜面あり |
| `game/SongSelect.cpp:8995` | 書き下ろし楽曲 |
| `game/SongSelect.cpp:8997` | 全部 |
| `game/SongSelect.cpp:8997` | 新创作曲 |
| `game/SongSelect.cpp:8997` | 有APPEND |
| `game/SongSelect.cpp:8997` | 有自制谱面 |
| `game/SongSelect.cpp:9053` | キャンセル |
| `game/SongSelect.cpp:9053` | 取消 |
| `game/SongSelect.cpp:9056` | 决定 |
| `game/SongSelect.cpp:9056` | 決定 |
| `game/Ui.cpp:2030` | 等级 |
| `main.cpp:677` | copy logs in as a different user. Same as 设置 -> 系统.\n |
| `main.cpp:678` | --party [--party-name <name>]: force 多人游玩 on for this run and join\n |
| `main.cpp:681` | host alone plays the BGM). Same as 设置 -> 系统 ->\n |
| `main.cpp:682` | 多人游玩.\n |
| `main.cpp:683` | --no-party: force 多人游玩 off for this run (plain single window),\n |
| `main.cpp:686` | 下载谱面 button from the log (a posted click cannot\n |
| `main.cpp:692` | the window: the host presses 确定 on whatever chart the\n |
| `main.cpp:694` | the phone panel and presses 确定.\n |
| `main.cpp:704` | saved 判定 > Flick 视作 Tap setting is not changed).\n |
| `main.cpp:709` | --confirm-flash [<sec>]: play the 确定 white burst in the song list (debug;\n |
| `main.cpp:712` | given page (0 演奏 / 1 画面 / 2 外观 / 3 判定 / 4 系统 / 5 账户 /\n |
| `main.cpp:713` | 6 关于).\n |
| `main.cpp:714` | --select-filter: open the song-select 筛选 card (the header funnel).\n |
| `main.cpp:718` | assets (tab logos / 楽曲Lv. plate); default zh-CN.\n |
| `main.cpp:719` | --unit <0-7>: preselect a 团体 tab (0 all / 1 VS / 2 L/N / 3 MMJ / 4 VBS /\n |
| `main.cpp:722` | --guess: open the 猜歌 alias quiz (the header button's card) at boot.\n |
| `main.cpp:723` | --singer-panel: open the 切换歌手 vocal-version panel (the phone panel's\n |
| `main.cpp:728` | produced; same switch as settings > 判定 > 触摸轨迹日志).\n |
| `main.cpp:2103` | 用户 |
| `main.cpp:2170` | 玩家 |
| `main.cpp:2552` | CppSekai 需要 OpenGL 3.3，而当前上下文只提供了 %d.%d。\n\n |
| `main.cpp:2553` | 最常见的原因：显卡驱动没装（Windows 只给了「Microsoft 基本显示适配器」）， |
| `main.cpp:2554` | 或者在云主机 / 远程桌面 / 没有 3D 加速的虚拟机里运行。\n\n |
| `main.cpp:2555` | 如果这台机器确实没有能用的显卡驱动，可以到发布页下载「无显卡补丁」 |
| `main.cpp:2556` | （Mesa 软件渲染），解压到本程序所在的文件夹再启动。\n |
| `main.cpp:2557` | 具体信息见程序目录下的 cppsekai.log。 |
| `main.cpp:2640` | OpenGL 初始化失败：无法加载 3.3 的函数入口点。\n\n |
| `main.cpp:2641` | 这台机器的 OpenGL 驱动不完整，多半是没装显卡驱动， |
| `main.cpp:2642` | 或者在云主机 / 远程桌面 / 没有 3D 加速的虚拟机里运行。\n\n |
| `main.cpp:2643` | 没有可用显卡驱动的机器，可以到发布页下载「无显卡补丁」 |
| `main.cpp:2644` | （Mesa 软件渲染），解压到本程序所在的文件夹再启动。 |
| `main.cpp:3340` | 收藏 |
| `main.cpp:3343` | 最近播放 |
| `main.cpp:3805` | CppSekai 谱面下载器 |
| `main.cpp:3807` | CppSekai 谱面下载器 |
| `main.cpp:4160` | 多人游玩中：暂停由房主控制 |
| `main.cpp:4398` | 谱面加载失败，文件可能损坏或不是 SUS 谱面： |
| `main.cpp:4708` | 用户数据 (*.json)\0*.json\0所有文件 (*.*)\0*.*\0 |
| `main.cpp:4754` | 图片 (*.png;*.jpg;*.jpeg;*.bmp;*.gif;*.tga)\0*.png;*.jpg;*.jpeg;*.bmp;*.gif;*.tga\0 |
| `main.cpp:4755` | 所有文件 (*.*)\0*.*\0 |
| `main.cpp:4767` | 选择头像图片 |
| `main.cpp:5306` | 玩法 |
| `main.cpp:5308` | 默认歌手 |
| `main.cpp:5323` | 自动演出 |
| `main.cpp:5336` | 原曲 MV |
| `main.cpp:5336` | 无 MV |
| `main.cpp:5351` | 输入 |
| `main.cpp:5353` | 按键映射 |
| `main.cpp:5753` | 窗口玻璃 |
| `main.cpp:5756` | 玻璃实现 |
| `main.cpp:5763` | 无边框窗口 |
| `main.cpp:6133` | 多人演出 |
| `main.cpp:6538` | 无 |
| `main.cpp:6549` | 选择图片… |
| `main.cpp:6577` | 版本 1.0.1.0 · 许可 AGPL-3.0-only |
| `main.cpp:6583` | 策划 / 开发　xxt8582753（BSOD-MEMZ） |
| `main.cpp:6585` | 测试　Shitakara4banme |
| `main.cpp:6587` | 株洲市南方中学 · 2026 年 9 月 |
| `main.cpp:6602` | 访问 xxtsoft |
| `main.cpp:6606` | 许可与免责声明 |
| `main.cpp:6614` | 重播新手教学 |
| `main.cpp:6638` | 本项目免费、开源、非营利，与 SEGA、Colorful Palette 及《初音未来： |
| `main.cpp:6639` | 缤纷舞台》官方没有任何关系，仅供本地学习与练习使用。 |
| `main.cpp:6640` | 全部曲名、角色、美术与音频的权利归各自权利人所有。 |
| `main.cpp:6689` | 确定 |
| `main.cpp:6770` | %d 按新键… |
| `main.cpp:6788` | Flick 键　按新键…（ESC 取消） |
| `main.cpp:6790` | Flick 键　%s |
| `main.cpp:6793` | Flick 键　未绑定（点这里设置） |
| `main.cpp:6807` | 中二节奏手台：中间 12 列（上排 2 W 3 E 4 R 5 T 6 Y 7 U，32 键固件的下排同列也算） |
| `main.cpp:6808` | = 12 条轨，AIR 键 = Flick；开关在 设置 → 演奏 → 中二节奏手台。 |
| `main.cpp:6809` | 没有 AIR 键的固件把 Flick 绑到 1 / Q / 8 / I 这类空键即可。 |
| `main.cpp:6954` | 确定 |
| `main.cpp:6989` | 日志输出 |
| `main.cpp:7020` | 全部启用 |
| `main.cpp:7026` | 全部关闭 |
| `main.cpp:7032` | 确定 |
| `main.cpp:7072` | 开启多开？ |
| `main.cpp:7074` | 多人演出是实验性功能：同一台机器开几个窗口，每个窗口各登录一个用户，窗口多了可能掉帧或时钟漂移，并且存在大量已知 Bug，确定开启吗？ |
| `main.cpp:7076` | 取消 |
| `main.cpp:7076` | 确定开启 |
| `main.cpp:7122` | 要退出吗？ |
| `main.cpp:7124` | 现在退出不会保存本局的成绩。 |
| `main.cpp:7126` | 继续演出 |
| `main.cpp:7126` | 退出 |
| `main.cpp:7262` | 个文件： |
| `main.cpp:7262` | 将删除 |
| `main.cpp:7263` | 个谱面 + |
| `main.cpp:7263` | 张曲绘 + |
| `main.cpp:7264` | 个音频 |
| `main.cpp:7266` | 个元数据 |
| `main.cpp:7311` | 删除这首歌？ |
| `main.cpp:7313` | 歌曲： |
| `main.cpp:7315` | 位置： |
| `main.cpp:7316` | 删掉无法恢复；这个目录里别的歌不受影响。 |
| `main.cpp:7318` | 删除 |
| `main.cpp:7318` | 取消 |
| `main.cpp:7380` | 导入用户数据？ |
| `main.cpp:7382` | 文件： |
| `main.cpp:7383` | 条 |
| `main.cpp:7383` | 用户： |
| `main.cpp:7383` | ，成绩 |
| `main.cpp:7384` | 导入会用这份数据覆盖当前用户（ |
| `main.cpp:7384` | ）的设置、成绩和资料，无法撤销。 |
| `main.cpp:7386` | 取消 |
| `main.cpp:7386` | 覆盖导入 |
| `main.cpp:7406` | 导入失败： |
| `main.cpp:7431` | 已导入： |
| `main.cpp:7453` | 多人游玩已开启 |
| `main.cpp:7455` | 现在这个窗口还在单人模式里，立即重启窗口来准备多人游玩。 |
| `main.cpp:7457` | 稍后 |
| `main.cpp:7457` | 立即重启 |
| `main.cpp:7884` | 小豆沢こはね |
| `main.cpp:7884` | 星乃一歌 |
| `main.cpp:7884` | 花里みのり |
| `main.cpp:7885` | 天馬司 |
| `main.cpp:7885` | 日野森雫 |
| `main.cpp:7885` | 朝比奈まふゆ |
| `main.cpp:7885` | 東雲絵名 |
| `main.cpp:7885` | 桃井愛莉 |
| `main.cpp:9487` | 关掉本机所有 CppSekai 窗口？ |
| `main.cpp:9488` | 结束所有实例 |
| `main.cpp:10219` | 请选择歌曲 |
| `main.cpp:10221` | 准备好的话就开始吧 |
| `main.cpp:10223` | 即将开始 |
| `main.cpp:10225` | 等待其他玩家 |
| `main.cpp:10228` | 等待房主选曲 |
| `main.cpp:10233` | 本窗口没有 |
| `main.cpp:10234` | ，无法参加本曲 |
| `main.cpp:10236` | 请选择难度 |
| `main.cpp:10238` | 准备好的话就开始吧 |
| `main.cpp:10240` | 等待其他玩家 |
| `main.cpp:10247` | 即将开始 |
| `main.cpp:10247` | 谱面加载中… |
| `main.cpp:10549` | 没能打开谱面下载器：chartdl.exe 不在游戏目录里 |
| `main.cpp:10645` | 房主还没有定下本窗口能打的曲子 |
| `main.cpp:10649` | 先在手机上选择难度 |
| `main.cpp:10737` | 房主已开始，你未确定 |
| `main.cpp:10737` | 本曲已经开始 |
| `main.cpp:10749` | 本窗口没有这首曲子 |
| `main.cpp:10767` | 谱面加载失败 |
| `main.cpp:10980` | 房主已放弃本曲 |
| `main.cpp:11860` | 房主已暂停 |
| `main.cpp:11970` | 是否继续演出？ |
| `main.cpp:11971` | 放弃 |
| `main.cpp:11971` | 继续演出 |
| `main.cpp:11971` | 重试 |
| `main.cpp:11991` | 房主重开本曲 |
| `main.cpp:12245` | 关于本软件 |
| `main.cpp:12247` | CppSekai 是免费、开源、非营利的同人练习工具（AGPL-3.0）。它与 SEGA、Colorful Palette 以及《初音未来：缤纷舞台》官方没有任何关系，仅供本地学习与练习使用。一切权利归各自权利人所有。 |
| `main.cpp:12249` | 以后不再显示 |
| `main.cpp:12249` | 知道了 |
| `platform/Party.cpp:742` | 玩家 |
| `platform/Party.cpp:1026` | 玩家 |
| `platform/SonolusImport.cpp:609` | BPM 超过 SUS 的 999 小节上限 |
| `platform/SonolusImport.cpp:688` | lane 超出 12 轨（lane= |
| `platform/SonolusImport.cpp:689` | ）已夹到 |
| `platform/SonolusImport.cpp:694` | width 超出 1..15（size= |
| `platform/SonolusImport.cpp:694` | ）已夹到 |
| `platform/SonolusImport.cpp:733` | timescale 值非法（beat= |
| `platform/SonolusImport.cpp:733` | ）已按 1 处理 |
| `platform/SonolusImport.cpp:751` | timescale skip（视觉跳跃）SUS 表达不了，已忽略 |
| `platform/SonolusImport.cpp:754` | timescale hideNotes 不支持，那些音符仍会显示 |
| `platform/SonolusImport.cpp:761` | 个变速组，按音符逐条近似 |
| `platform/SonolusImport.cpp:761` | 有 |
| `platform/SonolusImport.cpp:799` | 没有 #BPM_CHANGE，按 120 BPM 处理 |
| `platform/SonolusImport.cpp:831` | 缺 #BEAT/lane/size，已丢弃 |
| `platform/SonolusImport.cpp:887` | Connector 指向不存在的实体 |
| `platform/SonolusImport.cpp:891` | slide 连接成环，已截断 |
| `platform/SonolusImport.cpp:898` | slide 链过长，已截断 |
| `platform/SonolusImport.cpp:912` | slide 只有 |
| `platform/SonolusImport.cpp:912` | 个点，已丢弃 |
| `platform/SonolusImport.cpp:930` | slide 点 |
| `platform/SonolusImport.cpp:930` | 缺 #BEAT/lane/size，已跳过 |
| `platform/SonolusImport.cpp:1102` | 音符超过 SUS 的 999 小节上限，后面的音符未写出 |
| `platform/SonolusImport.cpp:1397` | manifest.json 无法解析，元数据已忽略 |
| `platform/SonolusImport.cpp:1480` | manifest.json 无法解析，元数据已忽略 |
| `platform/SonolusImport.cpp:1500` | 音频解包失败： |
| `platform/SonolusImport.cpp:1506` | 曲绘解包失败： |
| `platform/SonolusImport.cpp:1540` | zip 里没有 LevelData（level.json） |
| `platform/SonolusImport.cpp:1587` | 音频解包失败： |
| `platform/SonolusImport.cpp:1593` | 曲绘解包失败： |
| `platform/SonolusImport.cpp:1736` | , score.json (note list 由核心直读) |
