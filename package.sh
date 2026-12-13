#!/usr/bin/env bash
# Assembles the files a GitHub release should carry, and zips them.
#
#   bash package.sh [version]            # default version: the date
#   bash package.sh --no-assets [version]  # lean build (see below)
#
# What goes in, and what deliberately does not, is documented in README.md
# ("发布 / 打包"). Short version: the executables, SDL2.dll, the official
# *factual* data tables (titles / readings / levels / vocal versions) and the
# documents. The charts are NOT included - they are official game assets,
# and COPYRIGHT.md forbids redistributing them; the release notes tell the
# user to grab songs with chartdl.exe.
#
# ⚠ chartdl 总开关（chartdl_feature.hpp 的 kChartDlEnabled）：关着（当前默认）
# 时本包不带 chartdl.exe，README/SETUP 也不随包发，charts/ 说明用无 chartdl
# 的版本，CPU / 镜像地址两道闸门跳过 chartdl.exe。打开开关重编重打包即恢复。
#
# assets/ IS bundled by default so the download is plug-and-play: the game
# loads its sprites, UI sounds and splash art from <exe>/assets at
# startup and will not boot without them. That is official game art/audio
# (see COPYRIGHT.md) - drop it with `--no-assets` for the lean archive, which
# needs the user to run `bash setup.sh --assets-only` once instead.
set -e
cd "$(dirname "$0")"

WITH_ASSETS=1
VERSION=""
for arg in "$@"; do
    case "$arg" in
        --no-assets) WITH_ASSETS=0 ;;
        --with-assets) WITH_ASSETS=1 ;;
        -*) echo "[package] unknown option: $arg" >&2; exit 1 ;;
        *) VERSION="$arg" ;;
    esac
done
VERSION="${VERSION:-$(date +%Y-%m-%d)}"
NAME="CppSekai-${VERSION}"
DIST="dist"
OUT="${DIST}/${NAME}"

# chartdl 总开关（chartdl_feature.hpp）：代码入口和打包的唯一事实源。
# 关着 = 包里不带 chartdl.exe，README/SETUP 也不随包发（里面的下载器描述
# 和包内容不符），charts/ 说明 txt 用无 chartdl 的版本，相关闸门跳过它。
CHARTDL_ON=1
if grep -qE 'kChartDlEnabled[[:space:]]*=[[:space:]]*false' chartdl_feature.hpp; then
    CHARTDL_ON=0
fi

bash build.sh

# Release gate: refuse to package a build that needs CPU instructions older
# machines lack (2026-09-25: the whole 09-13 ~ 09-25 line of releases carried
# AVX-VNNI because zig defaulted to the *build machine's* CPU; players on older
# CPUs died with 0xC000001D right after the splash screen). Setting
# CPSEKAI_SKIP_ISA_CHECK=1 bypasses this deliberately.
#
# Git Bash does not always expose `python` (Windows ships `py` instead), so try
# all three spellings - and say so loudly when none is found, because silently
# skipping the gate is worse than not having one.
PYTHON=""
for cand in python python3; do
    if command -v "$cand" >/dev/null 2>&1 && "$cand" -c 'import sys; raise SystemExit(sys.version_info[0] != 3)' >/dev/null 2>&1; then
        PYTHON="$cand"
        break
    fi
done
if [ -z "$PYTHON" ] && command -v py >/dev/null 2>&1 && py -3 -c 'import sys' >/dev/null 2>&1; then
    PYTHON="py -3"
fi

if [ -n "$CPSEKAI_SKIP_ISA_CHECK" ]; then
    echo "[package] CPSEKAI_SKIP_ISA_CHECK 已设置，跳过 CPU 基线闸门（自己心里有数就行）"
elif [ -z "$PYTHON" ]; then
    echo "[package] ⚠ 找不到 Python 3，**跳过**了 CPU 基线闸门：这个包没验过能不能跑在老 CPU 上。" >&2
    echo "[package]   装个 Python 3 再打包，或手动跑 python .workbuddy/tools/cpu_isa_scan.py build/cppsekai.exe" >&2
else
    ISA_TARGETS="build/cppsekai.exe"
    if [ "$CHARTDL_ON" = "1" ]; then
        ISA_TARGETS="$ISA_TARGETS build/chartdl.exe"
    fi
    if ! $PYTHON .workbuddy/tools/cpu_isa_scan.py $ISA_TARGETS; then
        echo "[package] ✗ 这个 exe 需要比 x86-64 基线更新的 CPU，拒绝打包（原因见上面）。" >&2
        echo "[package]   确认要发的话：CPSEKAI_SKIP_ISA_CHECK=1 bash package.sh" >&2
        exit 1
    fi
fi

rm -rf "$OUT"
mkdir -p "$OUT/charts"

# Binaries + the single runtime dependency.
cp -f build/cppsekai.exe "$OUT/"
if [ "$CHARTDL_ON" = "1" ]; then
    cp -f build/chartdl.exe "$OUT/"
else
    echo "[package] chartdl 开关关着（chartdl_feature.hpp）：不发 chartdl.exe"
fi
cp -f build/SDL2.dll "$OUT/"
# Window icon: the exe carries its own copy, but the runtime window icon is
# loaded from this file.
cp -f icon.png "$OUT/"

# Documented data tables (see COPYRIGHT.md: factual data, rebuildable by setup.sh).
# music-categories.json is what makes the 筛选弹窗's MV section mean anything
# (master musicCategories, 479 songs); without it every song reads as "no MV"
# and an MV filter would empty the list.
cp -f musics.json music-vocals.json music-levels.json music-aliases.json \
      music-mv.json music-categories.json "$OUT/"

# Sprites / UI sounds / splash art the game loads at startup. With
# these in place the package runs as-is (assets are resolved relative to the
# exe, so the folder has to keep its name).
if [ "$WITH_ASSETS" = "1" ]; then
    cp -r assets "$OUT/assets"
    # assets/mmw/overlay/** 里只有一部分是 overlay_opt/** 的源图。shrink_hud 生成
    # _opt 的时候只覆盖了当时存在的那批（2026-09-19），之后新增的 result/、
    # multi/、multi_result/、select_bg/、select_badge/、mv_line.png **没有**
    # _opt 副本，而运行时 Renderer::loadHud()、SongSelect 的 selectBgTex()/
    # badgeTex()、StageBackground 都会回落到 overlay/。
    #
    # 原来这里是一句 `rm -rf assets/mmw/overlay`，结果成品包缺 69 个素材：
    # 结算第一段（LIVE RESULT 大字 + SCORERANK 牌 + 进度条）、多人 HUD、
    # 选曲背景图案、舞台底板全部静默消失（2026-11-27 修）。现在只删**有
    # _opt 孪生**的文件，剩下的照发。
    if [ -d "$OUT/assets/mmw/overlay_opt" ]; then
        ( cd "$OUT/assets/mmw/overlay_opt" && find . -type f -print ) | while IFS= read -r rel; do
            rm -f "$OUT/assets/mmw/overlay/$rel"
        done
        find "$OUT/assets/mmw/overlay" -type d -empty -delete 2>/dev/null || true
    fi
    # assets/mmw/effects/*.json are compiled into the exe as C++ strings and
    # assets/mmw/sound is the upstream copy of assets/se - neither is read.
    rm -rf "$OUT/assets/mmw/effects" "$OUT/assets/mmw/sound"
    rm -f "$OUT/assets/test.sus" # dev chart, not part of the game
    echo "[package] assets bundled ($(du -sh "$OUT/assets" | cut -f1)) - official game art/audio, see COPYRIGHT.md"
fi

# Documents + the asset fetcher (only useful in the lean build).
cp -f COPYRIGHT.md CREDITS.md LICENSE setup.sh "$OUT/"
if [ "$CHARTDL_ON" = "1" ]; then
    cp -f README.md SETUP.md "$OUT/"
else
    # chartdl 关着时这两份随包不发：里面的「自带音乐商店」/chartdl.exe 描述
    # 和包内容对不上。谱面怎么来，发版说明里自己写清楚。
    echo "[package] chartdl 开关关着：README / SETUP 不随包发（描述与包内容不符）"
fi


# Keep the (empty) charts folder in the archive.
if [ "$CHARTDL_ON" = "1" ]; then
cat > "$OUT/charts/放谱面到这里.txt" <<'EOF'
这个文件夹就是游戏的谱面目录。

游戏本体解压即玩（贴图、音效已随包提供；字体用系统自带的），只差谱面。

两种拿谱面的办法：

1. 双击 chartdl.exe（图形界面）：左边勾歌 → 右边勾难度 / 演唱版本 / 曲绘
   → 「下载勾选的歌曲」。文件会按游戏需要的命名写进来
   （谱面 0374_master.sus、BGM se_0374_01.mp3、曲绘 0374.png、元数据 0374.json）。

2. 命令行：
     chartdl.exe --list 374
     chartdl.exe --download 374 --diffs all --vocals all --out .\charts

游戏只认 <数字>.sus / <数字>_<难度>.sus，BGM 与曲绘按上面的命名放在同一层。
EOF
else
cat > "$OUT/charts/放谱面到这里.txt" <<'EOF'
这个文件夹就是游戏的谱面目录。

游戏本体解压即玩（贴图、音效已随包提供；字体用系统自带的），只差谱面。

把谱面文件放进来，在游戏里按 F5 重新扫描即可。
游戏只认 <数字>.sus / <数字>_<难度>.sus，BGM 与曲绘按同样的命名放在同一层
（BGM se_0374_01.mp3、曲绘 0374.png、元数据 0374.json）。
也支持自制谱：Sonolus 谱包放进 charts/sonolus/ 即可。
EOF
fi

# Trim the binaries zig leaves behind.
rm -f "$OUT"/*.pdb "$OUT"/*.log 2>/dev/null || true

echo
echo "[package] ${OUT}"
du -sh "$OUT"
ls -1 "$OUT"

# ---------------------------------------------------------------------------
# Release gate: 打进去的东西不能还指着死掉的资源地址。
#
# 2026-12-05 用户报「现在的版本打包 dist 出来还是 403」：`chartdl.exe` 早就换到
# Sekai Viewer 的镜像了，但**同一个发布包里**的 `setup.sh --charts` 还指着
# `assets.unipjsk.com/startapp/music/music_score/...` —— 那个目录 2026-12-04 起
# 整目录 403（同一台机器上的曲绘 / mp3 仍是 200）。用户按 SETUP.md 跑一遍
# --charts，拿到的就是一条条 403，和下载器没关系。
#
# 所以这道闸门查两件事，任何一条不过就不出包：
#   1. 随包的**文本文件**里没有那条死路径（chartdl.exe 里那一条是**故意的兜底**，
#      二进制不查）；
#   2. chartdl.exe 里确实带着新镜像的地址 —— 抓到"忘了重新构建、把旧 exe 打包了"。
# 想强行发就设 CPSEKAI_SKIP_URL_CHECK=1（和 CPU 闸门同一个路数）。
# ---------------------------------------------------------------------------
if [ -n "$CPSEKAI_SKIP_URL_CHECK" ]; then
    echo "[package] CPSEKAI_SKIP_URL_CHECK 已设置，跳过资源地址闸门（自己心里有数就行）"
else
    DEAD_SCORE_URL='assets\.unipjsk\.com/startapp/music/music_score'
    dead_hits=""
    for f in "$OUT"/setup.sh "$OUT"/*.md "$OUT"/charts/*.txt; do
        [ -f "$f" ] || continue
        if grep -q "$DEAD_SCORE_URL" "$f" 2>/dev/null; then
            dead_hits="${dead_hits}  ${f}"$'\n'
        fi
    done
    if [ -n "$dead_hits" ]; then
        echo "[package] ✗ 这些随包文件还指着已经 403 的谱面地址（unipjsk 的 music_score 目录）：" >&2
        printf '%s' "$dead_hits" >&2
        echo "[package]   谱面现在在 https://storage.sekai.best/sekai-{jp,cn}-assets/music/music_score/<id4>_01/<难度>.txt" >&2
        echo "[package]   改完再打包；确认要发：CPSEKAI_SKIP_URL_CHECK=1 bash package.sh" >&2
        exit 1
    fi
    if [ "$CHARTDL_ON" = "1" ]; then
        if ! grep -q 'storage\.sekai\.best/sekai-jp-assets' "$OUT/chartdl.exe" 2>/dev/null; then
            echo "[package] ✗ chartdl.exe 里没有 Sekai Viewer 的镜像地址 —— 这是换源前的旧二进制，" >&2
            echo "[package]   下谱面会整批 403。先 bash build.sh（package.sh 本来就会跑），别用旧 exe。" >&2
            echo "[package]   确认要发：CPSEKAI_SKIP_URL_CHECK=1 bash package.sh" >&2
            exit 1
        fi
    fi
    if [ "$CHARTDL_ON" = "1" ]; then
        echo "[package] 资源地址闸门通过（setup.sh / 文档无死链，chartdl 指向 sekai.best）"
    else
        echo "[package] 资源地址闸门通过（setup.sh / 文档无死链）"
    fi
fi

# Zip (PowerShell is always there on Windows; `zip` usually is not).
#
# `Compress-Archive` 在有些机器上根本加载不了它的模块（PowerShell 报
# "The 'Compress-Archive' command was found in the module
# 'Microsoft.PowerShell.Archive', but the module could not be loaded"），
# 于是包做完了却没有 zip —— 2026-12-05 实际撞到过。System.IO.Compression 是
# .NET 框架自带的，不依赖任何 PS 模块，所以这里直接用它；`zip` 命令有就用
# `zip`（能保留 unix 权限位，虽然 Windows 上无所谓）。
rm -f "${DIST}/${NAME}.zip"
if command -v zip >/dev/null 2>&1; then
    (cd "$DIST" && zip -qr "${NAME}.zip" "${NAME}")
else
    # includeBaseDirectory = $true：压缩包根目录要是 `CppSekai-<ver>/`，
    # 和 `zip -qr <name>.zip <name>` 的老行为一致（少了它，解压出来所有文件
    # 直接铺在当前目录里，和原有的发布包结构不一样）。
    powershell -NoProfile -Command \
        "Add-Type -AssemblyName System.IO.Compression.FileSystem; [System.IO.Compression.ZipFile]::CreateFromDirectory('${OUT}', '${DIST}/${NAME}.zip', [System.IO.Compression.CompressionLevel]::Optimal, \$true)"
fi
if [ ! -f "${DIST}/${NAME}.zip" ]; then
    echo "[package] ✗ zip 没有生成：${DIST}/${NAME}.zip（目录本身是好的，手动压一下也行）" >&2
    exit 1
fi
echo
echo "[package] ${DIST}/${NAME}.zip"
du -sh "${DIST}/${NAME}.zip"
