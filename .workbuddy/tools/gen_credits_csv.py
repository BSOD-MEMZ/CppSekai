#!/usr/bin/env python3
"""生成仓库根的 CREDITS.csv：所有使用 / 参考 / 借鉴的开源项目、数据提供商与权利人。

这份 CSV 是 CREDITS.md（散文版来源台账）的**可机读对照表**，内容全部来自实测：
`third_party/` 里各库的真实版本号、`build.sh` 的链接项、
`.workbuddy/tools/*.py|sh` 里的取数地址、`downloader/chartdl.cpp` 的 CDN 常量、
`package.sh` 实际打进 Release 的文件。不是凭记忆写的。

用法
----
    python .workbuddy/tools/gen_credits_csv.py

输出 UTF-8 **带 BOM**（Excel 双击不会把中文认成乱码），CRLF 行尾。

改了来源 / 加了依赖之后重跑一遍；新增一条就往 ROWS 里加一行（10 列，见 HEADER）。
"""
import csv
import pathlib

REPO = pathlib.Path(__file__).resolve().parents[2]
OUT = REPO / "CREDITS.csv"

HEADER = [
    "编号", "名称", "类型", "上游地址 / 来源", "版权归属", "许可证",
    "在本项目中的用途与落点", "是否修改", "是否随发布包分发", "备注",
]

# 一、代码谱系（上游）
GENEALOGY = [
    ["1", "MikuMikuWorld", "代码 · 上游谱面核心",
     "https://github.com/Sono-Suite/MikuMikuWorld-Archive （原仓 crash5band/MikuMikuWorld 已 404）",
     "crash5band 及其贡献者", "MIT",
     "谱面编辑器，也是本项目判定/渲染核心的原作者。落点 core/native/mmw_port/**"
     "（30 个文件：Score / Note / Tempo / EffectView / Particle / Camera / Renderer 等）",
     "已修改（移植时裁剪，只留预览所需）", "是（编译进 exe）",
     "原仓 2026-05 官方收紧政策后下线，可用归档副本；移植时上游版权行被删，属已知合规小缺口（CREDITS.md §一）"],

    ["2", "sekai-mmw-preview-web", "代码 · 上游预览器",
     "https://github.com/watagashi-uni/sekai-mmw-preview-web",
     "watagashi-uni 及其贡献者", "AGPL-3.0",
     "core/native/src/mmw_preview.cpp（SUS 解析 / susToScore / calculateDrawData / "
     "calculateHitEvents / packed quad 输出）；assets/mmw/** 贴图的直接来源。"
     "本仓库整体许可由它传递为 AGPL-3.0-only",
     "已修改", "是",
     "素材链的上层；其 homepage 与 assets.unipjsk.com 属同一组织"],

    ["3", "pjsekai-overlay-APPEND", "代码 · 上游（素材链）",
     "https://github.com/TootieJin/pjsekai-overlay-APPEND （原仓已不可用，经 sekai-mmw-preview-web 间接获得）",
     "TootieJin 及其贡献者", "AGPL-3.0",
     "assets/mmw/overlay/** 与 overlay_opt/** 的 HUD 精灵经 sekai-mmw-preview-web 转发而来，"
     "溯源到它（上游把它当代码依赖致谢）",
     "否", "是（打包 assets 时）",
     "这条链上每一环的许可只能覆盖代码，不能覆盖 SEGA 的美术"],
]

# 二、第三方库（third_party/）
LIBRARIES = [
    ["4", "Dear ImGui 1.92.5", "代码 · 第三方库",
     "https://github.com/ocornut/imgui",
     "Omar Cornut 及贡献者", "MIT",
     "third_party/imgui/**；全部 UI（HUD / 结算 / 设置卡片 / 弹窗 / 选曲 / 下载器浮层），"
     "含 SDL2 与 OpenGL3 后端",
     "否", "是（编译进 exe）",
     "版本实测 IMGUI_VERSION \"1.92.5\""],

    ["5", "miniaudio 0.11.25", "代码 · 第三方库（单头）",
     "https://github.com/mackron/miniaudio",
     "David Reid (mackron)", "MIT-0 / 公有领域（二选一）",
     "third_party/miniaudio.h；platform/Audio.cpp 的 BGM / SE / 预览播放，音频时钟即全局主时钟",
     "否", "是",
     "内嵌 dr_flac / dr_mp3 / dr_wav / stb_vorbis / MurmurHash3 / Tonic 噪声，均为公有领域或 MIT"],

    ["6", "stb_image v2.30", "代码 · 第三方库（单头）",
     "https://github.com/nothings/stb",
     "Sean Barrett (nothings)", "MIT / 公有领域（双授权）",
     "third_party/mmw_preview/vendor/stb_image.h；曲绘、HUD 精灵、打击特效的 PNG 解码",
     "否", "是",
     "随上游 vendor 目录带入"],

    ["7", "stb_image_write v1.16", "代码 · 第三方库（单头）",
     "https://github.com/nothings/stb",
     "Sean Barrett (nothings)", "MIT / 公有领域（双授权）",
     "third_party/stb_image_write.h；--screenshot 模式写 PNG；.workbuddy/tools 里的贴图合成工具",
     "否", "是", ""],

    ["8", "imstb_truetype / imstb_rectpack / imstb_textedit", "代码 · 第三方库（内嵌）",
     "随 Dear ImGui 分发（third_party/imgui/imstb_*.h）",
     "Sean Barrett (nothings) / Dear ImGui 维护者", "MIT / 公有领域（双授权）",
     "platform/FontOutline.cpp 用 imstb_truetype 做字形轮廓，实现「RESULT」大字的描边挖空；"
     "ImGui 内部用 textedit / rectpack",
     "否", "是",
     "FontOutline.cpp 是独立 TU（imstb_truetype 的 -Wunused-function 已在 include 处抑制）"],

    ["9", "nlohmann/json 3.12.0", "代码 · 第三方库（单头）",
     "https://github.com/nlohmann/json",
     "Niels Lohmann", "MIT",
     "third_party/nlohmann/json.hpp；读 musics.json / music-vocals.json / music-levels.json / "
     "music-aliases.json / music-categories.json / music-mv.json / music-collabs.json / userdata.json",
     "否", "是",
     "core/native/vendor/nlohmann/json.hpp 只是一行转发头"],

    ["10", "DirectXMath 3.20", "代码 · 第三方库（仅头文件）",
     "https://github.com/microsoft/DirectXMath",
     "Microsoft Corporation", "MIT",
     "third_party/DirectXMath/Inc；mmw_port 的矩阵/向量数学（XMVECTOR / XMMATRIX）。"
     "⚠ 必须留在 -I 而非 -isystem，否则会被 zig 自带的小写桩头顶掉",
     "否", "是（头文件进 exe）",
     "实测 DIRECTX_MATH_VERSION 320"],

    ["11", "FFmpeg 7.1.5（裁剪版静态库）", "代码 · 第三方库（静态链接）",
     "https://ffmpeg.org/ ；源码由 .workbuddy/tools/build_ffmpeg_min.sh 从 TUNA 镜像的 Debian pristine 包取得",
     "FFmpeg 项目及贡献者", "LGPL-2.1-or-later（configure 默认 --disable-gpl）",
     "third_party/ffmpeg-min/{include,lib}；2D MV 播放：usm + mov demuxer、"
     "mpeg1video / h264 解码、swscale 的 YUV→RGBA。调用点在 platform/VideoPlayer.cpp",
     "已裁剪（--disable-everything 后只开列出的 demuxer / decoder / parser / filter）",
     "是（静态链接进 exe）",
     "静态链接，靠「源码 + 构建脚本 + .a 都在仓库里」满足 LGPL 可重新链接义务；"
     "若要零 LGPL，回退方案是子进程 + ffmpeg.exe"],
]

# 三、工具链与逆向工具（不进产品代码，但构建 / 规格来源涉及）
TOOLING = [
    ["12", "zig 0.14.1", "工具链 · 编译器",
     "https://ziglang.org/download/0.14.1/",
     "Zig Software Foundation", "MIT",
     "唯一的 C/C++ 编译驱动（toolchain/zig014，已 gitignore），同时充当 C 编译器和 ar",
     "否", "否",
     "产物里不含它的代码；⚠ 不能升 0.16（c++ 驱动会吞 -I）"],

    ["13", "SDL2 2.32.10", "工具链 · 运行时依赖",
     "https://github.com/libsdl-org/SDL/releases/tag/release-2.32.10",
     "Sam Lantinga 及 SDL 贡献者", "zlib",
     "窗口 / 输入 / 手柄 / 音频设备；build/SDL2.dll 被 package.sh 拷进 Release",
     "否", "是（SDL2.dll）",
     "⚠ 是 zlib 不是 MIT：发 DLL 时必须一并附上 SDL2 的许可文本"],

    ["14", "Mesa 3D 26.2.4（llvmpipe）", "工具链 · 可分发补丁包",
     "https://www.mesa3d.org/ ；源码 https://gitlab.freedesktop.org/mesa/mesa",
     "Mesa 项目及贡献者", "MIT（核心库）",
     "dist/CppSekai-software-gl-mesa-<ver>.zip 内的 opengl32.dll + libgallium_wgl.dll，"
     "给没有 3D 驱动的云主机 / 远程桌面 / 虚拟机提供 OpenGL 3.3",
     "否（只取两个 DLL，另加一个 .cmd 启动器）", "是（作为独立补丁包）",
     "由 .workbuddy/tools/make_nogpu_patch.py 打包，包内附 LICENSE-Mesa.txt"],

    ["15", "pal1000/mesa-dist-win", "工具链 · 打包来源",
     "https://github.com/pal1000/mesa-dist-win",
     "pal1000", "MIT",
     "上一条 Mesa 的 Windows 预编译包来源（mesa3d-<ver>-release-msvc.7z）",
     "否", "否",
     "只取 x64 里的 opengl32.dll 与 libgallium_wgl.dll，D3D12 / Vulkan 相关全部丢掉"],

    ["16", "GNU Make 4.4.1（ezwinports 构建）", "工具链 · 构建期",
     "https://downloads.sourceforge.net/project/ezwinports/",
     "ezwinports / GNU 项目", "GPL-3.0-or-later",
     "仅构建 ffmpeg-min 时用（解压到 build/make），不进任何产物",
     "否", "否",
     "Windows 上没有 make，用它跑 ffmpeg 的 configure"],

    ["17", "7-Zip（7zr.exe 独立命令行）", "工具链 · 解包",
     "https://www.7-zip.org/a/7zr.exe",
     "Igor Pavlov", "GNU LGPL（部分文件 unRAR 限制 / BSD-3）",
     "解 Mesa 的 .7z 包 —— tar.exe 报 LZMA 不支持、py7zr 报 BCJ2 不支持，只有 7zr 解得开",
     "否", "否",
     "只做本地解包，不随包分发"],

    ["18", "Il2CppDumper 6.7.46", "逆向工具",
     "https://github.com/Perfare/Il2CppDumper",
     "Perfare", "MIT",
     "从 metadata + libil2cpp.so 产出 dump.cs / DummyDll / script.json；"
     "判定窗口、分数公式、UI 字段名等规格的真值来源（RE.md）",
     "否", "否",
     "产出物（dump.cs 等）在 D:\\Tools\\rea\\work\\jp\\dump，不入库"],

    ["19", "AssetStudioModCLI 0.19.0", "逆向工具",
     "https://github.com/astro75/AssetStudioMod （源自 Perfare/AssetStudio）",
     "Perfare / Razmoth / astro75 等", "MIT",
     "资源枚举与 sprite / texture 导出：assets/** 里官方 sprite 的尺寸与九宫格参数"
     "来自它的导出（tex_all_sprite）",
     "否", "否",
     "用 dotnet 跑；AssetStudio 原仓已归档"],

    ["20", "AssetRipper 2.0.0", "逆向工具",
     "https://github.com/AssetRipper/AssetRipper",
     "AssetRipper 贡献者", "GPL-3.0",
     "读 prefab 的 RectTransform / 节点层级 —— SELECT-*.md、OPTION-UI.md、FINAL-CONFIRM.md "
     "里的几何真值都出自它的本地 HTTP API",
     "否", "否",
     "只在本地跑，不链接、不分发"],

    ["21", "Ghidra 12.1.4", "逆向工具",
     "https://github.com/NationalSecurityAgency/ghidra",
     "NSA 及贡献者", "Apache-2.0",
     "libil2cpp.so 的原生函数逆向（分数公式、判定窗口、MVP 旗标等 asm 实证）",
     "否", "否", "版本要钉 12.1.x，别升 12.2"],

    ["22", "JADX", "逆向工具",
     "https://github.com/skylot/jadx",
     "Skylot", "Apache-2.0",
     "APK 的 Java 层反编译（客户端行为与官方接口核对）",
     "否", "否", "headless MCP 形态接入"],

    ["23", "Eclipse Temurin JDK 21.0.12.1", "逆向工具 · 运行时",
     "https://adoptium.net/",
     "Eclipse Adoptium", "GPL-2.0-with-Classpath-exception",
     "Ghidra 与 JADX 的运行环境",
     "否", "否", ""],

    ["24", "Python 3 + Pillow", "工具链 · 脚本运行时",
     "https://www.python.org/ ；https://python-pillow.org/",
     "Python 软件基金会 / Pillow 贡献者", "PSF-2.0 / MIT-CMU（HPND）",
     ".workbuddy/tools/*.py：贴图合成、规格图生成（docs/select-topbar-1920.png、"
     "docs/mvp-sprites.png 等）、json 同步、无头截图比对",
     "否", "否", "只在开发机上跑，不入发布包"],

    ["25", "Capstone", "工具链 · 脚本依赖",
     "https://www.capstone-engine.org/",
     "Nguyen Anh Quynh 等", "BSD-3-Clause",
     "反汇编 libil2cpp.so 片段（il2cpp_disasm.py / il2cpp_xref_bl.py），免起 Ghidra 就能读 arm64",
     "否", "否", ""],

    ["26", "Node.js", "工具链 · 脚本运行时",
     "https://nodejs.org/",
     "OpenJS Foundation", "MIT",
     "跑 .workbuddy/tools/*.js：分段下载大文件（seg_download.js）、Unity 文件枚举、字符串搜索",
     "否", "否", ""],
]

# 四、数据提供商与资源镜像
DATA = [
    ["27", "Sekai-World / sekai-master-db-diff", "数据提供商",
     "https://github.com/Sekai-World/sekai-master-db-diff",
     "Sekai-World 社区", "数据（官方 master DB 的镜像；仓库未声明代码许可证）",
     "musics.json / music-vocals.json / music-levels.json / music-categories.json / "
     "music-mv.json / music-collabs.json 的直接来源。由 .workbuddy/tools/update_music_db.py、"
     "gen_music_categories.py 同步",
     "否（整表复制，仅做字段裁剪与紧凑化）", "是（按「事实数据」随包发）",
     "只取数据，没取任何代码；官方表属事实数据，但仍是整表复制"],

    ["28", "Team-Haruki / haruki-sekai-master", "数据提供商",
     "https://github.com/Team-Haruki/haruki-sekai-master",
     "Haruki Dev Team", "数据（实时收集版）",
     "日服曲库的备用源（update_music_db.py 的 JP_SOURCES 第二项，raw 拉不到时换它）",
     "否", "否（合并进第 27 条的表里）", ""],

    ["29", "Team-Haruki / haruki-sekai-sc-master", "数据提供商",
     "https://github.com/Team-Haruki/haruki-sekai-sc-master",
     "Haruki Dev Team", "数据（国服实时收集版）",
     "国服曲库来源：国服独占曲（id ≥ 11001）的曲名 / 读音 / 演唱版本，"
     "合并进 musics.json 与 music-vocals.json",
     "否", "是（同上）", ""],

    ["30", "Sekai-World / sekai-master-db-cn-diff", "数据提供商",
     "https://github.com/Sekai-World/sekai-master-db-cn-diff",
     "Sekai-World 社区", "数据",
     "国服表的备用源（CN_SOURCES 第二项）",
     "否", "否", ""],

    ["31", "Haruki-Cloud / neo-api.haruki.seiunx.com", "数据提供商",
     "https://github.com/Team-Haruki/Haruki-Cloud",
     "Haruki Dev Team（别名内容为社区提交 + 审核）", "MIT（后端代码）；别名内容归提交者",
     "music-aliases.json：社区曲目别名（昵称 / 译名 / 缩写），由 "
     ".workbuddy/tools/fetch_music_aliases.py 从只读 API 导出，供搜索与罗马音折叠使用",
     "否", "是",
     "只取数据没取代码；API 是人家的公共服务，抓取并发压到 8"],

    ["32", "unipjsk（assets.unipjsk.com / chartview.unipjsk.com / viewer-api.unipjsk.com）",
     "资源镜像",
     "https://assets.unipjsk.com/",
     "unipjsk 社区（素材权利仍归 SEGA / Colorful Palette）", "第三方镜像，无明示许可",
     "谱面 SUS、BGM、曲绘的下载地址：downloader/chartdl.cpp 的 URL 函数与 CHARTS.md 的模板；"
     "viewer-api 提供 musicDifficulties",
     "否", "是（下载到 charts/，charts/ 不进发布包）",
     "教学如何获取 ≠ 代为分发；这是第三方镜像站，别声称是官方渠道"],

    ["33", "storage.sekai.best / sekai-cn-assets", "资源镜像",
     "https://storage.sekai.best/sekai-cn-assets",
     "Sekai Viewer 项目（素材权利仍归 SEGA）", "第三方镜像，无明示许可",
     "国服独占曲的 SUS / BGM / 曲绘来源：chartdl.cpp 的 kCnAssetBase 常量",
     "否", "是（同上）", "目录布局与 unipjsk 一致"],

    ["34", "storage.exmeaning.com", "资源镜像",
     "https://storage.exmeaning.com/sekai-jp-assets/live/2dmode/",
     "exmeaning（素材权利仍归 SEGA / 各词曲方）", "第三方镜像，无明示许可",
     "2D MV 的唯一公开来源：original_mv / sekai_mv 下的 .mp4（2026-12-03 前是 .usm）；"
     "music-mv.json 由它的文件清单生成，chartdl.cpp 的 MV URL 也指这里",
     "否", "是（下载到 charts/mv/，不进发布包）",
     "unipjsk 与 sekai.best 都没有 2D MV（2026-11-15 实测 404）"],

    ["35", "Moesekai（pjsk.moe / storage.pjsk.moe）", "资源镜像 / 站点",
     "https://pjsk.moe/ ；https://storage.pjsk.moe",
     "Moesekai（素材权利仍归 SEGA）", "站点资源，无明示许可",
     "客户端 UI sprite 的取法与派生结果：assets/story/ui/pjsk/**（6 张，按客户端 Sprite.json 的 "
     "m_Rect / m_Border 复原九宫格）、部分选曲 / 手机面板官方 sprite、title screen 素材",
     "素材已修改（重绘中文、拆 ja-JP / zh-CN 目录）", "是（sprite）",
     "另：选曲背景的漂浮形状移植的是其网页 BackgroundPattern 组件算法"
     "（3 层 34 形状、mulberry32(0x9e3779b9)），属代码移植，见 design-notes/conventions.md"],

    ["36", "lezzthanthree / SEKAI-Stories", "素材来源",
     "https://github.com/lezzthanthree/SEKAI-Stories ；站点 https://sekai-stories.pages.dev/",
     "lezzthanthree",
     "GPLv3（代码）；其 LICENSE 明确把 assets 排除在 GPL 外，仅限个人 / 教育用途",
     "assets/story/ui/** 共 12 张剧情界面框：对话框 / 选项 / 场景标题 / 暗角",
     "否", "是（在 assets/ 内）",
     "图本身是 SEGA 资产；处理口径与 assets/** 一致"],
]

# 五、素材权利人、字体与平台 API
RIGHTS = [
    ["37", "SEGA / Colorful Palette（プロジェクトセカイ カラフルステージ！ feat. 初音ミク）",
     "素材权利人",
     "https://pjsekai.sega.jp/",
     "株式会社セガ / Colorful Palette", "保留所有权利（未获授权）",
     "assets/**（HUD 精灵、选曲 / 手机面板 / 最终确认 sprite、UI 音效与判定音、结算 BGM、闪屏）、"
     "Drafts/**、docs/** 截图里的官方美术；官方数据表的原始内容；曲名与角色名",
     "部分已修改（重绘中文、拆语言目录、降采样瘦身、九宫格重切）",
     "是（package.sh 默认打包 assets/）",
     "本项目与官方无任何隶属、赞助或授权关系；素材仅限本机个人游玩，禁止二次分发与商业使用"],

    ["38", "各词曲版权方", "素材权利人",
     "见 musics.json / music-vocals.json 的曲名与演唱版本",
     "各曲目作者、词曲版权方与音源权利人", "保留所有权利",
     "曲名、读音、演唱版本、BGM 音源（BGM 由使用者用 chartdl.exe 自行下载，不在发布包内）",
     "否", "是（仅数据表）",
     "数据表是事实数据，风险较低，但仍属官方数据库的整表复制"],

    ["39", "Fontworks（已移除，仅作历史记录）", "素材权利人 · 已解决",
     "https://fontworks.co.jp/",
     "Fontworks Inc.", "商业许可（未取得）",
     "曾随仓库分发的 FOT-RodinNTLG Pro EB.otf 与 FOT-RodinNTLGPro-DB.ttf；"
     "2026-09-19 已从仓库删除，--pjsk-font 选项一并去掉",
     "否", "否",
     "这条「商业字体嵌入分发」的独立风险已关闭（CREDITS.md §七）；现在只用系统字体"],

    ["40", "Noto Sans CJK SC（已移除）", "字体 · 已移除",
     "https://fonts.google.com/noto",
     "Google 及 Adobe（CJK 部分）", "SIL OFL 1.1",
     "曾随仓库分发的 NotoSansCJKSC-Black.ttf；2026-09-19 已删除，运行时改用系统字体",
     "否", "否",
     "OFL 本身允许再分发，删除只是因为不需要"],

    ["41", "系统字体（Microsoft YaHei / Yu Gothic UI / Meiryo UI / MS UI Gothic / Noto Sans）",
     "系统组件",
     "随 Windows 提供，运行时从注册表与 %WINDIR%\\Fonts 查找",
     "Microsoft 及各字体厂商", "随系统提供，不随仓库分发",
     "game/Intro.cpp 的字体选择链：全部界面文字，以及结算页分数 / 最高分 / 继续用的 "
     "msyhbd.ttc / ARIALNB.TTF",
     "否", "否",
     "不涉及再分发；Yu Gothic UI 是 CFF 轮廓，stb_truetype 渲染不了，会自动落到 YaHei"],

    ["42", "Microsoft Win32 / WinRT 平台 API", "系统组件",
     "https://learn.microsoft.com/windows/win32/",
     "Microsoft Corporation", "系统 API（随 Windows SDK 提供）",
     "SMTC 系统媒体控件（platform/SystemMedia.cpp，手写 WinRT vtable）、ITaskbarList3 任务栏进度、"
     "命名共享内存与命名事件（platform/Party.cpp 多人联动）、Imm32 输入法切换、"
     "DWM 扩展帧（透明 / 去黑边）",
     "否", "否",
     "按系统接口调用，没有复制任何代码；SMTC 实际只在 Windows 10+ 生效"],

    ["43", "MajdataPlay", "社区先例（未取代码）",
     "https://github.com/LingFeng-bbben/MajdataPlay",
     "LingFeng-bbben 及贡献者", "GPL-3.0",
     "一行代码都没取；参照的是它的发布姿态 —— 仓库零官方素材、皮肤音效让用户自己丢、"
     "README 导流官方。写进 COPYRIGHT.md 第五节作对照",
     "否", "否",
     "致谢性质：这套做法影响了本项目的发布纪律"],
]

ROWS = GENEALOGY + LIBRARIES + TOOLING + DATA + RIGHTS


def main() -> int:
    for row in ROWS:
        if len(row) != len(HEADER):
            raise SystemExit(f"第 {row[0]} 条有 {len(row)} 列，应为 {len(HEADER)} 列：{row[1]}")
    # utf-8-sig：Excel 双击打开不会把中文认成乱码。
    with OUT.open("w", encoding="utf-8-sig", newline="") as fh:
        writer = csv.writer(fh, lineterminator="\r\n")
        writer.writerow(HEADER)
        writer.writerows(ROWS)
    print(f"wrote {OUT.relative_to(REPO)}  ({len(ROWS)} rows x {len(HEADER)} cols)")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
