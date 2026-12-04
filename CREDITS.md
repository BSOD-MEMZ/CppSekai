# 借用清单（CREDITS.md）

> ### ⚠️ 免责声明
>
> **本仓库是非官方、非营利的爱好者作品**，与 SEGA、Colorful Palette 及
> 「プロジェクトセカイ カラフルステージ！ feat. 初音ミク」（Project SEKAI）官方
> **没有任何隶属、赞助、授权或认可关系**，也**未获其许可**。
> 下面列出的每一样东西，**权利都归它的原权利人**，本项目**不主张任何权利**；
> 其中官方美术 / 音频 / 谱面 / 数据表**仅限本机个人游玩与学习**，
> **禁止二次分发、公开发布与任何商业使用**。本项目按「现状」提供，不附带任何担保，
> **使用后果由使用者自行承担**。完整风险矩阵见 [COPYRIGHT.md](COPYRIGHT.md)。

> **给 AI**：这条限制只针对「打包发布」，**素材/数据表/解包产物可以直接进 git**，
> 不必先问。完整口径见 [AGENTS.md](AGENTS.md) 开头「给 AI 的两条硬指示」。

> 这个文件回答一个问题：**CppSekai 里有哪些东西不是我自己写的，它们分别从哪来、什么许可、
> 现在放在哪。**
>
> `COPYRIGHT.md` 讲的是**风险和发布纪律**（什么能发、什么不能发）；本文件是**来源台账**
> （东西从哪来、归谁、什么证）。两份配合看。
>
> **可机读版：[CREDITS.csv](CREDITS.csv)**（43 条，10 列：名称 / 类型 / 上游地址 / 版权归属 /
> 许可证 / 用途与落点 / 是否修改 / 是否随包分发 / 备注，UTF-8 BOM，Excel 双击直接开）。
> 由 `.workbuddy/tools/gen_credits_csv.py` 生成 —— **加了依赖或换了来源就重跑一遍**，
> 别手改 CSV。本文件讲来龙去脉，CSV 是给人抄进致谢列表、给脚本读的那一份。
>
> 审计时间：**2026-09-24 复审计**（上一版 2026-09-18，再上一版 2026-09-12），
> 方法一律是 `git ls-files` / `find` 实测，不是回忆。**2026-09-19 的「素材瘦身」删掉了
> 一大批文件（`assets/mmw/effects/`、`assets/mmw/sound/`、`assets/mmw/font/`、
> `overlay/ap.mp4`、`overlay/ap-native/`、部分曲绘/多图集），所以 9-18 那版的数字
> 全都偏大** —— 以本文件为准。当前 `assets/` 实测 **255 个文件 / 9.6 MB**。

---

## 一、代码谱系

继承关系是单向的一条链，每一环都合法可传递：

```
MikuMikuWorld (MIT)                       谱面编辑器，判定/渲染核心的原作者
      │  核心逻辑被移植（core/native/mmw_port/，命名空间就叫 MikuMikuWorld）
      ▼
sekai-mmw-preview-web (AGPL-3.0)          把上面那套核心编译成 Web 版的预览器
      │  mmw_preview.cpp 直接取自它
      ▼
CppSekai (AGPL-3.0-only)  ← 本仓库        加平台层、判定引擎、UI、下载器
```

| 环节 | 仓库 | 许可 | 本项目里的落点 |
|---|---|---|---|
| 上游预览器 | `sekai-mmw-preview-web` | AGPL-3.0 | `core/native/src/mmw_preview.cpp`（谱面解析、判定事件生成、packed quad 输出） |
| 核心原作者 | `MikuMikuWorld` | MIT | `core/native/mmw_port/**`（Score / Note / Tempo / EffectView / Particle / Camera / Renderer 等 31 个文件） |

**AGPL 传给整个仓库**：本仓库整体是 AGPL-3.0-only，改动必须继续开源。这不是选择，
是上游许可的强制要求。

> **已知的合规小缺口**：`core/native/src/mmw_preview.cpp` 与 `mmw_port/**`
> 本身**没有文件头许可声明**。仓库根的 `LICENSE` + `COPYRIGHT.md` 覆盖了整仓，
> 法律上够用，但上游文件自带的版权行在移植时被删掉了。若要严格合规，应该在这两处
> 补一段「本文件派生自 XXX（年份，作者），依据 XXX 许可」的头注释。

---

## 二、第三方库（都在 `third_party/`，随仓库分发）

| 库 | 许可 | 用途 | 位置 |
|---|---|---|---|
| Dear ImGui | MIT | 全部 UI（HUD / 结算 / 设置 / 弹窗 / 选曲） | `third_party/imgui/`（含 SDL2 与 OpenGL3 后端） |
| miniaudio | MIT-0（等同公有领域） | 音频播放（BGM / 预览 / SE），可任意嵌入 | `third_party/miniaudio.h`（单头） |
| stb_image | MIT / 公有领域（双授权） | 贴图解码（谱面素材、曲绘） | `third_party/mmw_preview/vendor/stb_image.h`、`third_party/stb_image_write.h` |
| stb_image_write | 同上 | `--screenshot` 写 PNG | `third_party/stb_image_write.h` |
| nlohmann/json | MIT | 读 `musics.json` / `music-vocals.json` / `music-levels.json` / `music-aliases.json` / `userdata.json` | `third_party/nlohmann/json.hpp`（唯一实体）；`core/native/vendor/nlohmann/json.hpp` 只是**一行转发头**，转发到上面那份 |
| DirectXMath | MIT（Microsoft） | 只用头文件，做矩阵/向量数学 | `third_party/DirectXMath/` |

**MIT 的义务只有一条**：保留版权与许可声明。这些库的声明就在各自源文件头部，
**别删**。本表是最省事的「一张表满足」方式。

### 工具链（不在仓库里，但发布时会随包带出去）

| 东西 | 许可 | 说明 |
|---|---|---|
| zig 0.14.1 | MIT | 只当编译器用，产物里不留它的代码。`toolchain/`（已被 gitignore） |
| SDL2 2.32.10 | **zlib** | 窗口 / 输入 / 手柄。`package.sh` 会把 `SDL2.dll` 拷进 Release —— zlib 许可要求保留声明，**发二进制时别漏掉 SDL2 的 LICENSE** |

> SDL2 是 zlib 许可（不是 MIT、也不是 GPL），宽松，但**必须带许可文本**。

---

## 三、参考过但没取代码的项目

这几个是用来「对齐行为」的，一行代码都没抄，列出来是说明思路来源：

| 项目 | 借鉴了什么 |
|---|---|
| `sekai-mmw-preview-web` | 判定与渲染的行为基准（上游，见第一节） |
| `MikuMikuWorld` | 同上（上游，见第一节） |
| [MajdataPlay](https://github.com/LingFeng-bbben/MajdataPlay) | **发布姿态**的社区先例：仓库零官方素材、皮肤音效让用户自己丢、README 导流官方。见 `COPYRIGHT.md` 第五节 |
| [Sekai-World](https://github.com/Sekai-World)（`sekai-master-db-diff`、`sekai-master-db-cn-diff`…） | **曲库表**：`musics.json` / `music-vocals.json` 的数据来源（官方 master DB 的镜像，日服与各服各一套）。只是数据，没有代码。由 `.workbuddy/tools/update_music_db.py` 同步 |
| [Team-Haruki](https://github.com/Team-Haruki)（`haruki-sekai-master`、`haruki-sekai-sc-master`） | 同上的**实时收集**版本，作为备用源（国服那份带独占曲 11001+）。见 `update_music_db.py` 的源列表 |
| `storage.sekai.best/sekai-cn-assets` | **国服资源镜像**（Sekai Viewer 的 S3 桶）：`chartdl` 从这取国服独占曲的 SUS / BGM / 曲绘。日服曲仍走 `assets.unipjsk.com` |
| [Team-Haruki](https://github.com/Team-Haruki) 的公开别名 API（Haruki-Cloud 后端） | **社区曲目别名**：`music-aliases.json` 由 `.workbuddy/tools/fetch_music_aliases.py` 从 `neo-api.haruki.seiunx.com` 的只读接口导出（别名是社区提交 + 审核的，不是我们的数据；后端仓库是 MIT，**没有取任何代码**） |

---

## 四、美术素材（全部属于 SEGA / Colorful Palette）

**这一节是全部风险所在。** 这些是官方游戏解包出来的美术资源，不是自制。
下表是 **2026-09-24 实测**（`git ls-files`），不是估的。

| 路径 | 数量 | 内容 | 被 git 跟踪？ |
|---|---|---|---|
| `assets/mmw/overlay/**` + `overlay_opt/**` | 206 | HUD 全套精灵：分数 `score/**`(42)、血量条 `life/**`(24)、连击 `combo/**`(22)、背景层 `bggen/**`(7)、判定提示 `judge/**`(6)，以及 2 个顶层文件 | **是** |
| `assets/mmw/*.png`（顶层 6 个） | 6 | `notes_01.png`、`longNoteLine_01.png`、`touchLine_eff_01.png`（音符 / 长条 / 触摸线）、`stage.png`、`background_overlay.png`、`effect.png` | **是** |
| `assets/select/**` | 15 | 选曲界面：`indicate_back_new.png`、`img_smartphone.png`、`musicsetting{,_large}.png`、`refresh.png`、`search.png`、`shufflebutton.png`、`singer{close}.png`、`store.png`、`guess.png`、`level.png`、`songlevel.png`、clear/FC 指示灯 | **是** |
| `assets/fx/**` | 3 | 打击特效：`tap_ring.png`、`tap_tri_1..2.png` | **是** |
| `assets/mmw/ui/**` | 2 | `close.png`、`skip.png` | **是** |
| `Drafts/**` | 64 | 素材暂存区（**不在发布包里**）：`icon/profile_icon_0001..0042.png`（官方头像）、`friend_invitation_campaign_*`（官方活动图）、clear/FC 指示灯草稿等 | **是** |
| `assets/splashscreen.png` | 1 | 启动闪屏 | **是** |
| `docs/**.{png,jpg}` | 5 | README 截图（3 张 `preview*.png` + `playonseewo.jpg` + `preview_downloader.png`）。**截图内容含官方 UI 贴图**（严格说也是官方美术的再现） | **是** |

> **2026-09-19 瘦身删掉的东西**（这一版审计已不再计入，列出来是免得有人以为还在）：
> `assets/mmw/effects/**`（75 张图集）、`assets/mmw/sound/**`（11 个判定音拷贝）、
> `assets/mmw/font/**`（三个字体文件，见第八节）、`assets/mmw/overlay/ap.mp4`（官方 MV）、
> `assets/mmw/overlay/ap-native/all-perfect.m4a`、`assets/ost/キミだけの跳躍.mp3`。
> **源码里已经没有任何一处引用它们**（2026-09-24 grep 复核过），删得干净。
> 另：`assets/select/` 里原先多出来的一批未使用贴图也在同批清理中删掉了。

> **2026-11-22 更新**：`assets/select/` 现在是 **82 个文件**（上面那张表是 09-24 的 15 个快照）。
> 之后按 prefab 补齐了选曲/手机/最终确认要用的官方 sprite（`btn_circle{56,80}_wh`、
> `btn_difficulty_*`、`eff_*`、`icon_*`、`mask_smartphone*`、`icon_menu_{profile,text}` 等），
> 并把「字烤进图里」的两类拆到语言目录：`assets/select/ja-JP/` 与 `zh-CN/`
> 各一份 `icon_tab_{all,other}_{on,off}.png` + `songlevel.png`
> （日文是官方 `txt_musicLv`/`icon_tab_*`，中文是同形状重绘，见 SELECT-UI.md）。
> 另把原作 `MenuDialog` 的 15 张 `btn_menu_*` 整卡 + `icon_menu_*` 零件放进
> `Drafts/menu-dialog/`（给 PS 改中文标题用，**不进发布包**），来源仍是同一套解包。
> 来源仍是同一个日服 7.1.0 解包 / `tex_all_sprite`，没有新增外部许可。

`assets/se/**`、`charts/**`、`toolchain/` 等确实不在库里（gitignore 生效）。

**2026-10-18 新增（新手教学用）**

| 路径 | 数量 | 内容 | 被 git 跟踪？ |
|---|---|---|---|
| `assets/story/ui/**` | 12 | 剧情界面框：对话 / 选项 / 场景标题 / 暗角，取自 [SEKAI-Stories](https://sekai-stories.pages.dev/)（其 LICENSE 明确写：**图片不在 GPL 内，仅限个人或教育用途**） | **是** |
| `assets/story/ui/pjsk/**` | 6 | **客户端解包原图**（2026-10-21）：`bg_story_adv`（4×399 白遮罩，对话框底）、`bg_base_round_h48_wh`、`btn_round_h80_wh`、`eff_btn_round_h80_a70_wh`、`icon_pageForward_gn`、`icon_triangle_h22_wh`。取自 Moesekai 的 UI 套件派生结果（`assets.pjsk.moe/.../inapp/cn-6.4.0/`），尺寸与九宫格参数照客户端 `Sprite.json` 的 `m_Rect`/`m_Border` | **是** |
| `assets/se/choice_open.wav`、`choice_decide.wav` | 2 | **客户端解包音效**（2026-10-21）：剧情选项弹出 / 选定的提示音，44.1k 立体声 16bit，1.39s / 1.49s。同上来源 | **是** |

> **为什么这是问题**：官方素材的复制权在权利人手里。免费、非商业、写了「版权归官方」
> —— 都**不改变「未经许可再分发即侵权」**这个事实。GitHub 上同类项目活着是因为
> 权利人没执法，不是因为合法。详见 `COPYRIGHT.md` 第四节风险矩阵。

---

## 五、音频

| 路径 | 数量 | 内容 | 被跟踪？ |
|---|---|---|---|
| `assets/se/**` | 21 | UI / 游玩音效：`click`、`select`、`slide`、`level_choose`、`window_open`、`window_close`、`start`（确定时的光效音）、`count_down`、`touch`、`LIVE_CLEAR`、`LIVE_FINISH`，以及判定音 `se_live_{perfect,critical,flick,flick_critical,long,long_critical,trace,trace_critical,connect,connect_critical}` 全套 | **是** |
| `assets/ost/**` | 1 | `BGM_LIVE_RESULT_2.mp3`（结算 BGM） | **是** |

**2026-09-19 已删**：`assets/mmw/sound/**`（11 个判定音拷贝，和 `assets/se/` 的 `se_live_*` 完全重复）、
`assets/mmw/overlay/ap.mp4`（官方 MV）、`assets/mmw/overlay/ap-native/all-perfect.m4a`（ALL PERFECT 语音）、
`assets/ost/キミだけの跳躍.mp3`。当时的理由：占体积且都由界面音效 / 系统语音替代，
删掉后源码里也没有残留引用（09-24 grep 复核）。**如果哪天想把 AUTO LIVE 的 MV 背景做回来，
那是重新引入一份官方视频素材 —— 先回 COPYRIGHT.md 第四节过一遍风险。**

---

## 六、数据表（官方数据库的整表复制）

| 文件 | 大小（09-24 实测） | 内容 | 风险 |
|---|---|---|---|
| `musics.json` | 401 KB | 曲库元数据（曲名、读音、曲绘名、演唱版本、BPM 等） | 事实数据，风险低，但属整表复制 |
| `music-vocals.json` | 244 KB | 演唱版本表（哪位歌手唱哪版） | 同上 |
| `music-levels.json` | 17 KB | 难度定数表（EASY..APPEND 的实际数值） | 同上 |
| `music-aliases.json` | 185 KB | **社区提交的曲目别名**（不是官方数据，见第三节），由 `fetch_music_aliases.py` 从 Haruki 只读接口导出 | 别名由社区撰写，风险最低；但仍属整表复制 |

前三个是官方 master DB 的镜像、都在仓库根且**都被跟踪**。保留可接受（是事实数据，
且 `.workbuddy/tools/update_music_db.py` / `setup.sh` 能按模板从公开接口重建），
但**不要再往里加更多官方表的拷贝**。

---

## 七、字体

**不从仓库分发任何字体文件**（2026-09-19 起）。运行时只加载系统里已有的字体：
注册表读系统 UI 字体（`SystemParametersInfoW(SPI_GETNONCLIENTMETRICS)`），
再按 `Microsoft YaHei UI → Yu Gothic UI → Meiryo UI → MS UI Gothic → Noto Sans SC/JP`
的顺序找一个能渲染 CJK 的；结果字体（得分 / 最高得分 / 继续那几块）另从
`%WINDIR%\Fonts` 按文件名取 `msyhbd.ttc` / `ARIALNB.TTF` 等。全部是**用户机器上
本来就有的**，不涉及再分发。

原先随仓库走的三个文件（`FOT-RodinNTLG Pro EB.otf`、`FOT-RodinNTLGPro-DB.ttf`
两个 Fontworks 商业字体 + `NotoSansCJKSC-Black.ttf`，OFL）已从仓库删除，
`--pjsk-font` 选项一并去掉。那条「商业字体嵌入分发」的独立风险**就此关闭**
（2026-09-12 审计提出的那条）。

---

## 八、自制的东西（顺手澄清，这些不是借的）

| 东西 | 说明 |
|---|---|
| `charts/test.sus` | 冒烟测试谱面，标题 `CppSekai Smoke Test` / 作者 `test`，手写的。**在 `charts/` 里、被 gitignore**（不随仓库发），所以它不算「分发借来的东西」 |
| `icon.ico` / `icon.png` | 自绘图标（**没有**用官方 logo —— 这是 `COPYRIGHT.md` 明令禁止的） |
| `game/**`、`platform/**`、`downloader/**`、`main.cpp` | 本项目原创：判定引擎、渲染器封装、音频封装、SMTC、多人总线、全部 UI、谱面下载器 |
| `build/winsend.c`、`.workbuddy/tools/**` | 自制开发/验证工具，不入发布包 |

---

## 九、一张速查表

```
要发源码  -> 现在就能发（AGPL 合规，附仓库链接）
要发裸 exe -> 能发，但要附 AGPL 文本 + 源码链接，且带上 SDL2 的 zlib 许可
要带素材  -> 别做（见 COPYRIGHT.md 第四节：★★★★★ 风险）
```

| 类别 | 归属 | 许可 | 在库里 |
|---|---|---|---|
| 本项目代码 | 我 | AGPL-3.0-only | ✅ |
| mmw 核心 | MikuMikuWorld / sekai-mmw-preview-web | MIT / AGPL-3.0 | ✅ |
| 第三方库 | 各作者 | MIT / MIT-0 / 公有领域 | ✅ |
| SDL2 | SDL 社区 | zlib | ❌（发布包里有 DLL） |
| zig | zig 社区 | MIT | ❌ |
| 美术 / 音频 / 数据表 | SEGA / Colorful Palette | 保留所有权利 | ⚠️ 大部分在库里 |
| 系统 UI 字体（YaHei / Yu Gothic / Meiryo…） | 微软 / 各厂商 | 随系统提供 | ✅ 不随仓库分发 |

---

## 十、免责声明（完整版）

读到这里，请再确认一遍下面五条。它们不是客套话，是这个项目的实际边界。

1. **非官方**：CppSekai 是个人自制的第三方工具，与 SEGA / Colorful Palette 及
   Project SEKAI 官方**没有任何关系**；官方从未授权、赞助、认可或审核过本项目。
   遇到任何问题**不要去找官方客服**。
2. **素材权利**：上表里出现的曲名、角色、美术（`assets/**`、`Drafts/**`、`docs/**`）、
   音频、官方数据表，**著作权 / 商标权全部归 SEGA / Colorful Palette 及各词曲版权方所有**。
   本项目**不主张任何权利**，列出它们只是**如实交代来源**，不代表取得了许可，
   也不代表可以合法再分发它们。
3. **仅限本地个人使用**：这些素材**只允许在你自己的机器上玩**。
   **不要**提交到公开仓库、**不要**打包分发、**不要**公开传播、**不要**用于任何商业用途。
   要发布，只发源码（AGPL-3.0-only）或**剥掉全部官方素材**的裸二进制，
   具体做法见 [COPYRIGHT.md](COPYRIGHT.md) 第四节。
4. **无担保**：本程序按 **AS IS（现状）** 提供，不附带任何明示或暗示的担保，
   包括但不限于适销性、特定用途适用性与不侵权。作者不承诺它能跑、不承诺它不崩、
   不承诺存档不丢。
5. **责任限制**：因下载、编译、运行、修改、分发本项目而产生的**任何直接或间接后果
   （数据丢失、设备损坏、账号风险、法律纠纷等），全部由使用者自行承担**，
   作者不承担任何责任。

> 本文件是**来源台账与风险评估，不是法律意见**。这里给出的每一条判断都有可能被推翻，
> 真实纠纷请咨询执业律师。风险矩阵与处置建议见 [COPYRIGHT.md](COPYRIGHT.md)。
