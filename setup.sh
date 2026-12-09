#!/usr/bin/env bash
# CppSekai one-shot environment setup (Git Bash on Windows).
# Downloads the pinned toolchain (zig 0.14.1 + SDL2 2.32.10) and the game
# assets from the upstream AGPL repo. Nothing here is committed to git.
# Usage:
#   bash setup.sh                # toolchain + assets
#   bash setup.sh --assets-only  # assets only (for a binary release: no compiler)
#   bash setup.sh --charts       # also download sample charts + BGM
#     --charts 的谱面和 BGM 都来自 Sekai Viewer 的 JP 镜像（storage.sekai.best）；
#     unipjsk 只在镜像缺歌时兜底（它 2026-12-09 起按 UA 封了 chartdl，但 curl 的
#     默认 UA 还能过）。老的那个 `/startapp/music/music_score/` 谱面路径已经不能用，
#     发布包里 setup.sh 还指着它正是 2026-12-05 "打包出来还是 403" 的原因。
set -e
cd "$(dirname "$0")"

ASSETS_ONLY=0
WITH_CHARTS=0
for arg in "$@"; do
    case "$arg" in
        --assets-only) ASSETS_ONLY=1 ;;
        --charts) WITH_CHARTS=1 ;;
        # 以前这里只认 `$1`，`setup.sh --assets-only --charts` 会静默地不下谱面。
        -*) echo "[setup] unknown option: $arg" >&2; exit 1 ;;
    esac
done

ZIG_VERSION=0.14.1
ZIG_URL="https://ziglang.org/download/${ZIG_VERSION}/zig-x86_64-windows-${ZIG_VERSION}.zip"
SDL_VERSION=2.32.10
SDL_URL="https://github.com/libsdl-org/SDL/releases/download/release-${SDL_VERSION}/SDL2-devel-${SDL_VERSION}-mingw.tar.gz"
UPSTREAM="https://github.com/watagashi-uni/sekai-mmw-preview-web"

mkdir -p toolchain assets

# --- zig (C++ compiler; 0.16+ is broken for this project, keep 0.14.1) ------
# Skipped with --assets-only: someone who downloaded a release has no reason to
# pull a 90 MB compiler just to fetch sprites.
if [ "$ASSETS_ONLY" = "1" ]; then
    echo "[setup] --assets-only: skipping toolchain"
elif [ ! -f "toolchain/zig014/zig-x86_64-windows-${ZIG_VERSION}/zig.exe" ]; then
    echo "[setup] downloading zig ${ZIG_VERSION}..."
    curl -sL --max-time 600 -o toolchain/zig.zip "$ZIG_URL"
    python -c "import zipfile; zipfile.ZipFile('toolchain/zig.zip').extractall('toolchain/zig014')"
    rm -f toolchain/zig.zip
else
    echo "[setup] zig already present"
fi

# --- SDL2 (MinGW development package) ---------------------------------------
if [ "$ASSETS_ONLY" = "1" ]; then
    : # see above
elif [ ! -f "toolchain/SDL2-${SDL_VERSION}/x86_64-w64-mingw32/lib/libSDL2.dll.a" ]; then
    echo "[setup] downloading SDL2 ${SDL_VERSION}..."
    curl -sL --max-time 300 -o toolchain/sdl2.tar.gz "$SDL_URL"
    tar -xzf toolchain/sdl2.tar.gz -C toolchain/
    rm -f toolchain/sdl2.tar.gz
else
    echo "[setup] SDL2 already present"
fi

# --- game assets (sprites / SE) from the upstream AGPL repo -----------------
if [ ! -f "assets/mmw/notes_01.png" ]; then
    echo "[setup] downloading game assets from upstream..."
    curl -sL --max-time 300 -o toolchain/upstream.tar.gz "${UPSTREAM}/archive/refs/heads/main.tar.gz"
    tar -xzf toolchain/upstream.tar.gz -C toolchain/
    mkdir -p assets
    cp -r "toolchain/sekai-mmw-preview-web-main/public/assets/mmw" assets/
    rm -rf toolchain/upstream.tar.gz toolchain/sekai-mmw-preview-web-main
else
    echo "[setup] assets already present"
fi

# --- official per-difficulty levels (song select pads) ----------------------
# unipjsk SUS exports strip #PLAYLEVEL, so the numbers come from the game's
# own musicDifficulties table, compacted to {"<musicId>":[e,n,h,ex,m]}.
if [ ! -f "music-levels.json" ]; then
    echo "[setup] downloading official music levels..."
    mkdir -p assets/music
    curl -sL --max-time 300 -o assets/music/musicDifficulties.json \
        "https://viewer-api.unipjsk.com/api/master/1/musicDifficulties"
    python - <<'PY'
import json, collections
order = ["easy", "normal", "hard", "expert", "master"]
rows = json.load(open("assets/music/musicDifficulties.json", encoding="utf-8"))
out = collections.defaultdict(lambda: [0] * 5)
for r in rows:
    d = r.get("musicDifficulty")
    if d in order:
        out[int(r["musicId"])][order.index(d)] = int(r.get("playLevel", 0))
body = ",\n".join('"%d":[%s]' % (k, ",".join(map(str, out[k]))) for k in sorted(out))
open("music-levels.json", "w", encoding="utf-8", newline="\n").write("{\n" + body + "\n}\n")
print("[setup] music-levels.json:", len(out), "songs")
PY
else
    echo "[setup] music-levels.json already present"
fi

# --- optional: sample charts + BGM -------------------------------------------
# 谱面和 BGM 都走 Sekai Viewer 的 JP 镜像（`<id4>_01/<难度>.txt`、`music/long/...`，
# 内容与 unipjsk 那份逐字节相同）。unipjsk 只在镜像缺歌时兜底：它 2026-12-09 起
# 按 UA 封了 chartdl，curl 的默认 UA 还能过，所以这里留着当第二来源。
# curl 一律带 -f：不带的话 403 / 404 会把错误页正文写进 .sus，游戏拿到一个"能读
# 但没音符"的谱面，比直接失败更难查。
if [ "$WITH_CHARTS" = "1" ]; then
    mkdir -p charts
    score_ok=0
    score_bad=0
    for id in 0075 0127; do
        for diff in easy normal hard expert master; do
            target="charts/${id}_${diff}.sus"
            [ -f "$target" ] && continue
            if curl -sf --max-time 60 -o "$target" \
                "https://storage.sekai.best/sekai-jp-assets/music/music_score/${id}_01/${diff}.txt"; then
                score_ok=$((score_ok + 1))
            else
                rm -f "$target"
                score_bad=$((score_bad + 1))
            fi
        done
        # BGM：先短版（セカイver），没有再试原曲完整版，和 CHARTS.md 写的顺序一致。
        if [ ! -f "charts/${id}.mp3" ]; then
            curl -sf --max-time 300 -o "charts/${id}.mp3" \
                "https://storage.sekai.best/sekai-jp-assets/music/long/se_${id}_01/se_${id}_01.mp3" \
            || curl -sf --max-time 300 -o "charts/${id}.mp3" \
                "https://storage.sekai.best/sekai-jp-assets/music/long/${id}_01/${id}_01.mp3" \
            || curl -sf --max-time 300 -o "charts/${id}.mp3" \
                "https://assets.unipjsk.com/ondemand/music/long/se_${id}_01/se_${id}_01.mp3" \
            || curl -sf --max-time 300 -o "charts/${id}.mp3" \
                "https://assets.unipjsk.com/ondemand/music/long/${id}_01/${id}_01.mp3" \
            || { rm -f "charts/${id}.mp3"; echo "[setup] warn: no BGM for ${id} (mirror may not carry it)"; }
        fi
    done
    echo "[setup] charts: ${score_ok} downloaded, ${score_bad} failed (0075 / 0127, all difficulties)"
    [ "$score_bad" -eq 0 ] || echo "[setup] warn: 有谱面没下到 —— 镜像可能又换地址了，见 CHARTS.md"
fi

echo "[setup] done. Next: bash build.sh"
