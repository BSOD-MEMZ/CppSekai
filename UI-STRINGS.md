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
> 共 **664** 条，分 **87** 个区块。行号会随代码漂移，区块标题比行号可靠。
>
> ⚠️ 两块**不要翻译**：
> 1. `platform/ChartDlGuide.cpp` 的「全部完成 / 完成，失败 / 下载完成 / 已经下载完整」——
>    那是用来**匹配**下载器状态栏文字的，翻了就认不出进度。
> 2. `main.cpp` 的角色 / 团体名对照表——中日双名本来就内置，属于数据不是界面文案。

### 打开谱面 · 文件对话框

| 文件:行 | 原文 |
|---|---|
| `main.cpp:118` | SUS 谱面 (*.sus) |
| `main.cpp:119` | 所有文件 (*.*) |
| `main.cpp:128` | 打开 SUS 谱面 |

### 命令行 --help（面向高级用户，一般不进翻译）

| 文件:行 | 原文 |
|---|---|
| `main.cpp:610` | into the window (letterbox). Same as the 渲染模式 setting.\n |
| `main.cpp:617` | copy logs in as a different user. Same as 设置 -> 系统.\n |
| `main.cpp:618` | --party [--party-name <name>]: force 多人游玩 on for this run and join\n |
| `main.cpp:621` | host alone plays the BGM). Same as 设置 -> 系统 ->\n |
| `main.cpp:622` | 多人游玩.\n |
| `main.cpp:623` | --no-party: force 多人游玩 off for this run (plain single window),\n |
| `main.cpp:626` | 下载谱面 button from the log (a posted click cannot\n |
| `main.cpp:632` | the window: the host presses 确定 on whatever chart the\n |
| `main.cpp:634` | the phone panel and presses 确定.\n |
| `main.cpp:644` | saved 判定 > Flick 视作 Tap setting is not changed).\n |
| `main.cpp:649` | --confirm-flash [<sec>]: play the 确定 white burst in the song list (debug;\n |
| `main.cpp:652` | given page (0 演奏 / 1 画面 / 2 外观 / 3 判定 / 4 系统 / 5 账户 /\n |
| `main.cpp:653` | 6 关于).\n |
| `main.cpp:654` | --select-filter: open the song-select 筛选 card (the header funnel).\n |
| `main.cpp:658` | assets (tab logos / 楽曲Lv. plate); default zh-CN.\n |
| `main.cpp:659` | --unit <0-7>: preselect a 团体 tab (0 all / 1 VS / 2 L/N / 3 MMJ / 4 VBS /\n |
| `main.cpp:662` | --guess: open the 猜歌 alias quiz (the header button's card) at boot.\n |
| `main.cpp:663` | --singer-panel: open the 切换歌手 vocal-version panel (the phone panel's\n |
| `main.cpp:668` | produced; same switch as settings > 判定 > 触摸轨迹日志).\n |

### 未设置昵称

| 文件:行 | 原文 |
|---|---|
| `main.cpp:4547` | 用户数据 (*.json)\0*.json\0所有文件 (*.*)\0*.*\0 |

### 设置 · 演奏 / 画面 / 外观

| 文件:行 | 原文 |
|---|---|
| `main.cpp:4814` | (无昵称) |
| `main.cpp:4839` | 星乃一歌 |
| `main.cpp:4839` | 星乃一歌 |
| `main.cpp:4839` | 天馬咲希 |
| `main.cpp:4839` | 天马咲希 |
| `main.cpp:4840` | 望月穂波 |
| `main.cpp:4840` | 望月穗波 |
| `main.cpp:4840` | 日野森志歩 |
| `main.cpp:4840` | 日野森志步 |
| `main.cpp:4841` | 花里みのり |
| `main.cpp:4841` | 花里实乃里 |
| `main.cpp:4841` | 桐谷遥 |
| `main.cpp:4841` | 桐谷遥 |
| `main.cpp:4842` | 桃井愛莉 |
| `main.cpp:4842` | 桃井爱莉 |
| `main.cpp:4842` | 日野森雫 |
| `main.cpp:4842` | 日野森雫 |
| `main.cpp:4843` | 小豆沢こはね |
| `main.cpp:4843` | 小豆泽心羽 |
| `main.cpp:4843` | 白石杏 |
| `main.cpp:4843` | 白石杏 |
| `main.cpp:4844` | 東雲彰人 |
| `main.cpp:4844` | 东云彰人 |
| `main.cpp:4844` | 青柳冬弥 |
| `main.cpp:4844` | 青柳冬弥 |
| `main.cpp:4845` | 天馬司 |
| `main.cpp:4845` | 天马司 |
| `main.cpp:4845` | 鳳えむ |
| `main.cpp:4845` | 凤笑梦 |
| `main.cpp:4846` | 草薙寧々 |
| `main.cpp:4846` | 草薙宁宁 |
| `main.cpp:4846` | 神代類 |
| `main.cpp:4846` | 神代类 |
| `main.cpp:4847` | 宵崎奏 |
| `main.cpp:4847` | 宵崎奏 |
| `main.cpp:4847` | 朝比奈まふゆ |
| `main.cpp:4847` | 朝比奈真冬 |
| `main.cpp:4848` | 東雲絵名 |
| `main.cpp:4848` | 东云绘名 |
| `main.cpp:4848` | 暁山瑞希 |
| `main.cpp:4848` | 晓山瑞希 |
| `main.cpp:4849` | 初音ミク |
| `main.cpp:4849` | 初音未来 |
| `main.cpp:4849` | 鏡音リン |
| `main.cpp:4849` | 镜音铃 |
| `main.cpp:4850` | 鏡音レン |
| `main.cpp:4850` | 镜音连 |
| `main.cpp:4850` | 巡音ルカ |
| `main.cpp:4850` | 巡音流歌 |
| `main.cpp:4855` | Wonderlands×Showtime |
| `main.cpp:4855` | 25時、ナイトコードで。 |
| `main.cpp:4855` | 虚拟歌手 |
| `main.cpp:4863` | 系统（启动/窗口/菜单） |
| `main.cpp:4864` | 选曲（界面/下载/猜歌） |
| `main.cpp:4865` | 剧情（教学/脚本） |
| `main.cpp:4866` | 演奏（判定/暂停/结算） |
| `main.cpp:4867` | 音频（播放/音效） |
| `main.cpp:4868` | 输入（手柄/键盘/触摸） |
| `main.cpp:4869` | 渲染（OpenGL/帧统计） |
| `main.cpp:4870` | 多人游玩（房间同步） |
| `main.cpp:4886` | 虚拟歌手 ver |
| `main.cpp:4891` | 指定歌手 |
| `main.cpp:4894` | 指定歌手 |
| `main.cpp:4896` | セカイver |
| `main.cpp:4963` | 演奏 |
| `main.cpp:4963` | 画面 |
| `main.cpp:4963` | 外观 |
| `main.cpp:4963` | 判定 |
| `main.cpp:4964` | 系统 |
| `main.cpp:4964` | 账户 |
| `main.cpp:4964` | 关于 |
| `main.cpp:5081` | 音量 |
| `main.cpp:5083` | BGM 音量 |
| `main.cpp:5094` | 音效音量 |
| `main.cpp:5107` | 手感 |
| `main.cpp:5109` | 音频偏移 |
| `main.cpp:5116` | 音符速度 |
| `main.cpp:5131` | 奖励 |
| `main.cpp:5134` | 演出能量（经验 ×%.0f） |
| `main.cpp:5145` | 玩法 |
| `main.cpp:5147` | 默认歌手 |
| `main.cpp:5162` | 自动演出 |
| `main.cpp:5175` | 无 MV |
| `main.cpp:5175` | 原曲 MV |
| `main.cpp:5190` | 输入 |
| `main.cpp:5192` | 按键映射 |
| `main.cpp:5206` | 按键映射　%s |
| `main.cpp:5224` | 手柄 |
| `main.cpp:5226` | 手柄震动 |
| `main.cpp:5237` | 震动 |
| `main.cpp:5242` | 命中 Flick 时震动 |
| `main.cpp:5249` | 命中绝赞（黄键）时震动 |
| `main.cpp:5256` | MISS 时震动 |

### 设置 · 判定 / 系统

| 文件:行 | 原文 |
|---|---|
| `main.cpp:5363` | 当前 %.0f fps |
| `main.cpp:5368` | 窗口 |
| `main.cpp:5370` | 分辨率 |
| `main.cpp:5375` | 自定义… |
| `main.cpp:5409` | 窗口模式 |
| `main.cpp:5435` | 原生菜单栏 |
| `main.cpp:5451` | 界面 |
| `main.cpp:5454` | 显示播放进度条 |
| `main.cpp:5465` | 经典开屏画面 |
| `main.cpp:5473` | 打击特效 |
| `main.cpp:5483` | 弱化打击特效 |
| `main.cpp:5493` | 背景 |
| `main.cpp:5498` | 选曲背景 |
| `main.cpp:5504` | 默认渐变 |
| `main.cpp:5504` | 桌面壁纸 |
| `main.cpp:5504` | Aero 玻璃 |
| `main.cpp:5505` | 默认渐变 |
| `main.cpp:5505` | 桌面壁纸 |
| `main.cpp:5538` | 背景模糊 |
| `main.cpp:5545` | 背景模糊 |
| `main.cpp:5555` | 背景变暗 |
| `main.cpp:5558` | 背景变暗 |
| `main.cpp:5571` | 窗口玻璃 |
| `main.cpp:5574` | 玻璃实现 |
| `main.cpp:5581` | 无边框窗口 |
| `main.cpp:5653` | 判定窗口 (ms) |
| `main.cpp:5685` | Bad 与 Miss 同步 |

### 设置 · 诊断（日志分类 / 结束实例）

| 文件:行 | 原文 |
|---|---|
| `main.cpp:5706` | 长条容错 (ms) |
| `main.cpp:5720` | 松手容错 %.0f |
| `main.cpp:5722` | 起按容错 %.0f |
| `main.cpp:5735` | 严格 Flick 方向 |
| `main.cpp:5742` | Flick 视作 Tap |

### 设置 · 账户（用户 / 导入导出）

| 文件:行 | 原文 |
|---|---|
| `main.cpp:5834` | 窗口行为 |
| `main.cpp:5837` | 失焦时自动暂停 |
| `main.cpp:5844` | 最小化窗口静音 |
| `main.cpp:5855` | 系统集成 |
| `main.cpp:5858` | 启用 SMTC 汇报 |
| `main.cpp:5876` | 关联 .sus 谱面文件 |
| `main.cpp:5893` | 开始游戏时切到英文输入法 |
| `main.cpp:5903` | 隐藏系统触摸特效 |
| `main.cpp:5915` | 多实例 |
| `main.cpp:5917` | 多开 |
| `main.cpp:5921` | 只允许一个实例 |
| `main.cpp:5921` | 允许多开，新实例登录另一个用户 |
| `main.cpp:5951` | 多人演出 |

### 设置 · 关于

| 文件:行 | 原文 |
|---|---|
| `main.cpp:5983` | 多人游玩已开启，重开所有窗口生效。 |
| `main.cpp:5989` | 诊断 |
| `main.cpp:5999` | 日志输出　%d/%d 类 |
| `main.cpp:6011` | 结束当前实例 |
| `main.cpp:6019` | 确认结束？ |
| `main.cpp:6031` | 结束所有实例 |
| `main.cpp:6066` | 用户 |
| `main.cpp:6103` | 当前 |

### 键位设置 / 多开确认

| 文件:行 | 原文 |
|---|---|
| `main.cpp:6162` | 确认删除？ |
| `main.cpp:6190` | 删除用户 |
| `main.cpp:6197` | 导出 |
| `main.cpp:6215` | 已导出： |
| `main.cpp:6223` | 导入 |
| `main.cpp:6235` | (无昵称) |
| `main.cpp:6241` | 不是用户数据文件： |
| `main.cpp:6263` | 资料 |
| `main.cpp:6265` | 昵称 |
| `main.cpp:6293` | 学校 / 组织 |
| `main.cpp:6307` | 等级 |
| `main.cpp:6307` | 本级经验 |
| `main.cpp:6311` | 签名 |
| `main.cpp:6329` | 头像 |
| `main.cpp:6356` | 无 |
| `main.cpp:6367` | 选择图片… |
| `main.cpp:6374` | 清除头像 |
| `main.cpp:6379` | 支持 PNG/JPG/BMP，建议使用正方形图片。 |
| `main.cpp:6395` | 版本 1.0.0.9 · 许可 AGPL-3.0-only |
| `main.cpp:6401` | 策划 / 开发　xxt8582753（BSOD-MEMZ） |
| `main.cpp:6403` | 测试　Shitakara4banme |
| `main.cpp:6405` | 株洲市南方中学 · 2026 年 9 月 |
| `main.cpp:6420` | 访问 xxtsoft |
| `main.cpp:6424` | 许可与免责声明 |
| `main.cpp:6432` | 重播新手教学 |
| `main.cpp:6456` | 本项目免费、开源、非营利，与 SEGA、Colorful Palette 及《初音未来： |
| `main.cpp:6457` | 缤纷舞台》官方没有任何关系，仅供本地学习与练习使用。 |
| `main.cpp:6458` | 全部曲名、角色、美术与音频的权利归各自权利人所有。 |
| `main.cpp:6507` | 确定 |

### 退出确认

| 文件:行 | 原文 |
|---|---|
| `main.cpp:6569` | 按键映射 |

### 导入用户数据

| 文件:行 | 原文 |
|---|---|
| `main.cpp:6814` | 确定 |
| `main.cpp:6854` | 开启多开？ |
| `main.cpp:6856` | 多人演出是实验性功能：同一台机器开几个窗口，每个窗口各登录一个用户，窗口多了可能掉帧或时钟漂移，并且存在大量已知 Bug，确定开启吗？ |
| `main.cpp:6858` | 取消 |
| `main.cpp:6858` | 确定开启 |

### 多人 · 房主状态 / 加载失败

| 文件:行 | 原文 |
|---|---|
| `main.cpp:9923` | 请选择歌曲 |
| `main.cpp:9925` | 准备好的话就开始吧 |
| `main.cpp:9927` | 即将开始 |
| `main.cpp:9929` | 等待其他玩家 |
| `main.cpp:9932` | 等待房主选曲 |
| `main.cpp:9937` | 本窗口没有 |
| `main.cpp:9938` | ，无法参加本曲 |
| `main.cpp:9940` | 请选择难度 |
| `main.cpp:9942` | 准备好的话就开始吧 |
| `main.cpp:9944` | 等待其他玩家 |
| `main.cpp:9951` | 即将开始 |
| `main.cpp:9951` | 谱面加载中… |

### 选曲 · 五十音 / 分组标签

| 文件:行 | 原文 |
|---|---|
| `game/SongSelect.cpp:1975` | 初音ミク |
| `game/SongSelect.cpp:1975` | 鏡音リン |
| `game/SongSelect.cpp:1975` | 鏡音レン |
| `game/SongSelect.cpp:1976` | 巡音ルカ |
| `game/SongSelect.cpp:1977` | 星乃一歌 |
| `game/SongSelect.cpp:1977` | 天馬咲希 |
| `game/SongSelect.cpp:1978` | 望月穂波 |
| `game/SongSelect.cpp:1978` | 日野森志歩 |
| `game/SongSelect.cpp:1979` | 花里みのり |
| `game/SongSelect.cpp:1979` | 桐谷遥 |
| `game/SongSelect.cpp:1980` | 桃井愛莉 |
| `game/SongSelect.cpp:1980` | 日野森雫 |
| `game/SongSelect.cpp:1981` | 小豆沢こはね |
| `game/SongSelect.cpp:1981` | 白石杏 |
| `game/SongSelect.cpp:1982` | 東雲彰人 |
| `game/SongSelect.cpp:1982` | 青柳冬弥 |
| `game/SongSelect.cpp:1983` | 天馬司 |
| `game/SongSelect.cpp:1983` | 鳳えむ |
| `game/SongSelect.cpp:1984` | 草薙寧々 |
| `game/SongSelect.cpp:1984` | 神代類 |
| `game/SongSelect.cpp:1985` | 宵崎奏 |
| `game/SongSelect.cpp:1985` | 朝比奈まふゆ |

### 选曲 · 搜索框 / 右键菜单

| 文件:行 | 原文 |
|---|---|
| `game/SongSelect.cpp:3602` | 排序：名称 |
| `game/SongSelect.cpp:3602` | 排序：难度 |

### 选曲 · 空列表 / 下载谱面

| 文件:行 | 原文 |
|---|---|
| `game/SongSelect.cpp:4289` | 无 MV |

### 选曲 · 个人资料卡

| 文件:行 | 原文 |
|---|---|
| `game/SongSelect.cpp:5620` | 搜索 |

### 选曲 · 猜歌

| 文件:行 | 原文 |
|---|---|
| `game/SongSelect.cpp:5672` | 清空 |
| `game/SongSelect.cpp:5727` | 封面 |
| `game/SongSelect.cpp:5727` | 歌单 |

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

### 选曲 · 关闭

| 文件:行 | 原文 |
|---|---|
| `game/SongSelect.cpp:5620` | 搜索 |

### 角色 / 团体名对照表（数据，中日双名已内置，不需翻译）

| 文件:行 | 原文 |
|---|---|
| `main.cpp:4593` | 图片 (*.png;*.jpg;*.jpeg;*.bmp;*.gif;*.tga)\0*.png;*.jpg;*.jpeg;*.bmp;*.gif;*.tga\0 |
| `main.cpp:4594` | 所有文件 (*.*)\0*.*\0 |
| `main.cpp:4606` | 选择头像图片 |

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
| `game/SongSelect.cpp:623` | 「世界」ver. |
| `game/SongSelect.cpp:626` | 虚拟歌手ver. |
| `game/SongSelect.cpp:1239` | 默认用户 |
| `game/SongSelect.cpp:1986` | 暁山瑞希 |
| `game/SongSelect.cpp:1986` | 東雲絵名 |
| `game/SongSelect.cpp:2182` | その他 |
| `game/SongSelect.cpp:2197` | その他 |
| `game/SongSelect.cpp:2210` | その他 |
| `game/SongSelect.cpp:2223` | あ |
| `game/SongSelect.cpp:2223` | か |
| `game/SongSelect.cpp:2223` | さ |
| `game/SongSelect.cpp:2223` | た |
| `game/SongSelect.cpp:2224` | な |
| `game/SongSelect.cpp:2224` | は |
| `game/SongSelect.cpp:2224` | ま |
| `game/SongSelect.cpp:2224` | や |
| `game/SongSelect.cpp:2225` | ら |
| `game/SongSelect.cpp:2225` | わ |
| `game/SongSelect.cpp:2227` | その他 |
| `game/SongSelect.cpp:2237` | あ |
| `game/SongSelect.cpp:2240` | た |
| `game/SongSelect.cpp:2243` | や |
| `game/SongSelect.cpp:2247` | その他 |
| `game/SongSelect.cpp:2351` | 其他 |
| `game/SongSelect.cpp:2351` | 收藏 |
| `game/SongSelect.cpp:3199` | 暂无其他演唱版本 |
| `game/SongSelect.cpp:3565` | 音乐商店 |
| `game/SongSelect.cpp:3566` | 猜歌 |
| `game/SongSelect.cpp:3567` | 刷新列表 |
| `game/SongSelect.cpp:3568` | 设置 |
| `game/SongSelect.cpp:3569` | 个人资料 |
| `game/SongSelect.cpp:3570` | 随机选曲 |
| `game/SongSelect.cpp:3571` | 筛选 |
| `game/SongSelect.cpp:3572` | 排序 |
| `game/SongSelect.cpp:3701` | 自动编成尚未实现。 |
| `game/SongSelect.cpp:3876` | 卡组系统尚未实现，现在只有一套队伍。 |
| `game/SongSelect.cpp:3898` | 自动编成 |
| `game/SongSelect.cpp:3900` | 自动编成尚未实现。 |
| `game/SongSelect.cpp:3916` | 当前队伍 |
| `game/SongSelect.cpp:3930` | 综合力 |
| `game/SongSelect.cpp:3946` | 综合力 = 队伍里 5 张卡片的数值合计 |
| `game/SongSelect.cpp:3968` | 角色牵绊等级 |
| `game/SongSelect.cpp:3970` | 角色羁绊等级尚未实现。 |
| `game/SongSelect.cpp:3999` | 排序 |
| `game/SongSelect.cpp:4004` | 排序：按名称 |
| `game/SongSelect.cpp:4004` | 排序：按等级 |
| `game/SongSelect.cpp:4040` | 卡组编成功能尚未实现。 |
| `game/SongSelect.cpp:4336` | 关闭 |
| `game/SongSelect.cpp:4336` | 开启 |
| `game/SongSelect.cpp:4509` | 确定 |
| `game/SongSelect.cpp:4747` | セカイ |
| `game/SongSelect.cpp:4750` | バーチャル |
| `game/SongSelect.cpp:4758` | 他 |
| `game/SongSelect.cpp:5651` | 剪切 |
| `game/SongSelect.cpp:5656` | 复制 |
| `game/SongSelect.cpp:5659` | 粘贴 |
| `game/SongSelect.cpp:6326` | 加入收藏夹 |
| `game/SongSelect.cpp:6326` | 取消收藏 |
| `game/SongSelect.cpp:6340` | 删除谱面文件… |
| `game/SongSelect.cpp:6479` | 这个筛选条件下没有谱面。换个团体，或者点「筛选」把条件放开 |
| `game/SongSelect.cpp:6480` | 没有找到谱面。把 .sus 放到 charts/ 目录下，再按 F5 重新扫描 |
| `game/SongSelect.cpp:6485` | 清除全部筛选 |
| `game/SongSelect.cpp:6501` | 这会清掉团体页签、搜索框和「筛选」里的全部条件。 |
| `game/SongSelect.cpp:6511` | 下载谱面 |
| `game/SongSelect.cpp:6519` | 这会跳转到音乐商店。 |
| `game/SongSelect.cpp:6664` | 原曲 |
| `game/SongSelect.cpp:6727` | 楽曲Lv. |
| `game/SongSelect.cpp:6727` | 歌曲等级 |
| `game/SongSelect.cpp:7823` | 确定 |
| `game/SongSelect.cpp:7964` | 没有 |
| `game/SongSelect.cpp:7965` | 失败 |
| `game/SongSelect.cpp:7966` | 已开始 |
| `game/SongSelect.cpp:7967` | 未确定 |
| `game/SongSelect.cpp:7968` | 选择难度 |
| `game/SongSelect.cpp:8018` | 按名称 |
| `game/SongSelect.cpp:8018` | 按难度 |
| `game/SongSelect.cpp:8022` | 排序： |
| `game/SongSelect.cpp:8289` | 个人资料 |
| `game/SongSelect.cpp:8295` | 昵称 |
| `game/SongSelect.cpp:8298` | （未设置） |
| `game/SongSelect.cpp:8300` | 学校 / 组织 |
| `game/SongSelect.cpp:8303` | （未设置） |
| `game/SongSelect.cpp:8306` | 签名 |
| `game/SongSelect.cpp:8318` | %d 次   平均 %.0f |
| `game/SongSelect.cpp:8322` | 等级 |
| `game/SongSelect.cpp:8323` | 游玩 / 平均分 |
| `game/SongSelect.cpp:8339` | 到下一级 %d / %d EXP |
| `game/SongSelect.cpp:8348` | 关闭 |
| `game/SongSelect.cpp:8392` | 猜歌 |
| `game/SongSelect.cpp:8400` | 正在准备题库… |
| `game/SongSelect.cpp:8400` | 没有可用的题库 |
| `game/SongSelect.cpp:8404` | 首次加载请耐心等待。 |
| `game/SongSelect.cpp:8405` | 找不到 music-aliases.json，或者别名表过小。 |
| `game/SongSelect.cpp:8422` | 关闭 |
| `game/SongSelect.cpp:8428` | 这个别名指的是哪首歌？ |
| `game/SongSelect.cpp:8519` | 答对了！ |
| `game/SongSelect.cpp:8520` | 答错了，正确答案是「 |
| `game/SongSelect.cpp:8523` | 答对 %d / %d    连对 %d（最佳 %d） |
| `game/SongSelect.cpp:8536` | 下一题 |
| `game/SongSelect.cpp:8536` | 跳过 |
| `game/SongSelect.cpp:8540` | 关闭 |
| `game/SongSelect.cpp:8719` | クリア状況 |
| `game/SongSelect.cpp:8719` | 通关状况 |
| `game/SongSelect.cpp:8730` | すべて |
| `game/SongSelect.cpp:8730` | 全部 |
| `game/SongSelect.cpp:8731` | 未クリア |
| `game/SongSelect.cpp:8731` | 未通关 |
| `game/SongSelect.cpp:8732` | 未フルコンボ |
| `game/SongSelect.cpp:8732` | 未全连 |
| `game/SongSelect.cpp:8733` | 未AP |
| `game/SongSelect.cpp:8733` | 未AP |
| `game/SongSelect.cpp:8734` | 未S评级 |
| `game/SongSelect.cpp:8734` | 未スコアS |
| `game/SongSelect.cpp:8753` | 2DMVあり |
| `game/SongSelect.cpp:8753` | 3DMVあり |
| `game/SongSelect.cpp:8753` | MVなし |
| `game/SongSelect.cpp:8753` | 原曲MVあり |
| `game/SongSelect.cpp:8755` | 无MV |
| `game/SongSelect.cpp:8755` | 有2DMV |
| `game/SongSelect.cpp:8755` | 有3DMV |
| `game/SongSelect.cpp:8755` | 有原曲MV |
| `game/SongSelect.cpp:8770` | 曲目 |
| `game/SongSelect.cpp:8770` | 楽曲 |
| `game/SongSelect.cpp:8773` | APPENDあり |
| `game/SongSelect.cpp:8773` | すべて |
| `game/SongSelect.cpp:8773` | クリエイト譜面あり |
| `game/SongSelect.cpp:8773` | 書き下ろし楽曲 |
| `game/SongSelect.cpp:8775` | 全部 |
| `game/SongSelect.cpp:8775` | 新创作曲 |
| `game/SongSelect.cpp:8775` | 有APPEND |
| `game/SongSelect.cpp:8775` | 有自制谱面 |
| `game/SongSelect.cpp:8831` | キャンセル |
| `game/SongSelect.cpp:8831` | 取消 |
| `game/SongSelect.cpp:8834` | 决定 |
| `game/SongSelect.cpp:8834` | 決定 |
| `game/Ui.cpp:2030` | 等级 |
| `main.cpp:2004` | 用户 |
| `main.cpp:2071` | 玩家 |
| `main.cpp:2453` | CppSekai 需要 OpenGL 3.3，而当前上下文只提供了 %d.%d。\n\n |
| `main.cpp:2454` | 最常见的原因：显卡驱动没装（Windows 只给了「Microsoft 基本显示适配器」）， |
| `main.cpp:2455` | 或者在云主机 / 远程桌面 / 没有 3D 加速的虚拟机里运行。\n\n |
| `main.cpp:2456` | 如果这台机器确实没有能用的显卡驱动，可以到发布页下载「无显卡补丁」 |
| `main.cpp:2457` | （Mesa 软件渲染），解压到本程序所在的文件夹再启动。\n |
| `main.cpp:2458` | 具体信息见程序目录下的 cppsekai.log。 |
| `main.cpp:2541` | OpenGL 初始化失败：无法加载 3.3 的函数入口点。\n\n |
| `main.cpp:2542` | 这台机器的 OpenGL 驱动不完整，多半是没装显卡驱动， |
| `main.cpp:2543` | 或者在云主机 / 远程桌面 / 没有 3D 加速的虚拟机里运行。\n\n |
| `main.cpp:2544` | 没有可用显卡驱动的机器，可以到发布页下载「无显卡补丁」 |
| `main.cpp:2545` | （Mesa 软件渲染），解压到本程序所在的文件夹再启动。 |
| `main.cpp:3234` | 收藏 |
| `main.cpp:3237` | 最近播放 |
| `main.cpp:3683` | CppSekai 谱面下载器 |
| `main.cpp:3685` | CppSekai 谱面下载器 |
| `main.cpp:3999` | 多人游玩中：暂停由房主控制 |
| `main.cpp:4237` | 谱面加载失败，文件可能损坏或不是 SUS 谱面： |
| `main.cpp:4439` | 严格 |
| `main.cpp:4439` | 宽松 |
| `main.cpp:4439` | 标准 |
| `main.cpp:4447` | 严格 |
| `main.cpp:4447` | 宽容 |
| `main.cpp:4447` | 较紧 |
| `main.cpp:4640` | 头像保存失败，请选择另一张图片。 |
| `main.cpp:5303` | 界面与渲染 |
| `main.cpp:5308` | 界面缩放 |
| `main.cpp:5323` | 选曲和演出时仅能设置最高 100% 缩放 |
| `main.cpp:5326` | 渲染模式 |
| `main.cpp:5332` | 固定分辨率 |
| `main.cpp:5332` | 跟随窗口分辨率 |
| `main.cpp:5347` | 性能 |
| `main.cpp:5349` | 帧率上限 |
| `main.cpp:5357` | 显示帧率 |
| `main.cpp:5755` | 触摸轨迹日志 |
| `main.cpp:5768` | 生命 / 综合力 |
| `main.cpp:6127` | 新建用户 |
| `main.cpp:6128` | 用户 2 |
| `main.cpp:6130` | 用户 |
| `main.cpp:6587` | %d 按新键… |
| `main.cpp:6603` | 恢复默认键位 |
| `main.cpp:6610` | 确定 |
| `main.cpp:6656` | 默认歌手 |
| `main.cpp:6671` | セカイver |
| `main.cpp:6676` | 虚拟歌手 ver |
| `main.cpp:6681` | 指定歌手 |
| `main.cpp:6736` | 确定 |
| `main.cpp:6771` | 日志输出 |
| `main.cpp:6802` | 全部启用 |
| `main.cpp:6808` | 全部关闭 |
| `main.cpp:6904` | 要退出吗？ |
| `main.cpp:6906` | 现在退出不会保存本局的成绩。 |
| `main.cpp:6908` | 继续演出 |
| `main.cpp:6908` | 退出 |
| `main.cpp:7044` | 个文件： |
| `main.cpp:7044` | 将删除 |
| `main.cpp:7045` | 个谱面 + |
| `main.cpp:7045` | 张曲绘 + |
| `main.cpp:7046` | 个音频 |
| `main.cpp:7048` | 个元数据 |
| `main.cpp:7093` | 删除这首歌？ |
| `main.cpp:7095` | 歌曲： |
| `main.cpp:7097` | 位置： |
| `main.cpp:7098` | 删掉无法恢复；这个目录里别的歌不受影响。 |
| `main.cpp:7100` | 删除 |
| `main.cpp:7100` | 取消 |
| `main.cpp:7162` | 导入用户数据？ |
| `main.cpp:7164` | 文件： |
| `main.cpp:7165` | 条 |
| `main.cpp:7165` | 用户： |
| `main.cpp:7165` | ，成绩 |
| `main.cpp:7166` | 导入会用这份数据覆盖当前用户（ |
| `main.cpp:7166` | ）的设置、成绩和资料，无法撤销。 |
| `main.cpp:7168` | 取消 |
| `main.cpp:7168` | 覆盖导入 |
| `main.cpp:7188` | 导入失败： |
| `main.cpp:7213` | 已导入： |
| `main.cpp:7235` | 多人游玩已开启 |
| `main.cpp:7237` | 现在这个窗口还在单人模式里，立即重启窗口来准备多人游玩。 |
| `main.cpp:7239` | 稍后 |
| `main.cpp:7239` | 立即重启 |
| `main.cpp:7666` | 小豆沢こはね |
| `main.cpp:7666` | 星乃一歌 |
| `main.cpp:7666` | 花里みのり |
| `main.cpp:7667` | 天馬司 |
| `main.cpp:7667` | 日野森雫 |
| `main.cpp:7667` | 朝比奈まふゆ |
| `main.cpp:7667` | 東雲絵名 |
| `main.cpp:7667` | 桃井愛莉 |
| `main.cpp:9192` | 关掉本机所有 CppSekai 窗口？ |
| `main.cpp:9193` | 结束所有实例 |
| `main.cpp:10253` | 没能打开谱面下载器：chartdl.exe 不在游戏目录里 |
| `main.cpp:10349` | 房主还没有定下本窗口能打的曲子 |
| `main.cpp:10353` | 先在手机上选择难度 |
| `main.cpp:10441` | 房主已开始，你未确定 |
| `main.cpp:10441` | 本曲已经开始 |
| `main.cpp:10453` | 本窗口没有这首曲子 |
| `main.cpp:10471` | 谱面加载失败 |
| `main.cpp:10684` | 房主已放弃本曲 |
| `main.cpp:11564` | 房主已暂停 |
| `main.cpp:11674` | 是否继续演出？ |
| `main.cpp:11675` | 放弃 |
| `main.cpp:11675` | 继续演出 |
| `main.cpp:11675` | 重试 |
| `main.cpp:11695` | 房主重开本曲 |
| `main.cpp:11949` | 关于本软件 |
| `main.cpp:11951` | CppSekai 是免费、开源、非营利的同人练习工具（AGPL-3.0）。它与 SEGA、Colorful Palette 以及《初音未来：缤纷舞台》官方没有任何关系，仅供本地学习与练习使用。一切权利归各自权利人所有。 |
| `main.cpp:11953` | 以后不再显示 |
| `main.cpp:11953` | 知道了 |
| `platform/Party.cpp:742` | 玩家 |
| `platform/Party.cpp:1026` | 玩家 |
