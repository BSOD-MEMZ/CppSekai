#!/usr/bin/env bash
# 造一份只认 2D MV 容器/编码的 ffmpeg 静态库，给 CppSekai 的 2D MV 播放用。
#
# 三代资源都要能解：
#   * 2026-12-03 之前镜像发的是游戏原包 `.usm`：usm demuxer + mpeg1video；
#   * 之后同一目录换成了 H.264 `.mp4`（576x328 / 24fps）：mov demuxer + h264；
#   * 2026-12-13 起 Sonolus 曲包自带的 2D MV（manifest `videoFileName`）也认
#     `.mp4`，社区包出现过 HEVC（hvc1）—— mov demuxer + h265。
# 其余仍然全关，比全量 ffmpeg 小一个数量级。
#
# 产物：third_party/ffmpeg-min/{include,lib}
#   libavformat.a / libavcodec.a / libswscale.a / libavutil.a（见构建日志）
#   链接进 exe 只会涨几 MB（h264 解码器是这次新加的大头）。
#
# 为什么是自己编而不是下预编译：
#   * 官方 build 全是全量，102 MB 起步；
#   * 我们只要 usm/mov demuxer、mpeg1video/h264/h265 解码、swscale 的 YUV→RGBA。 
#
# 许可：configure 默认 --disable-gpl，产物是 **LGPL v2.1 or later**。
#   本项目整体 AGPL-3.0 且开源，静态链接 LGPL 合规（满足"可重新链接"义务：
#   源码与构建脚本都在，见本文件）。
#
# 用法：bash .workbuddy/tools/build_ffmpeg_min.sh
#   需要的只有：zig（仓库 toolchain/ 里自带）、curl、tar、python（解压 xz）。
#   **不需要** MSVC / MinGW / MSYS2 —— zig cc 同时充当 C 编译器和 ar。
set -euo pipefail

# ⚠ 和 build.sh 一样：zig 的全局缓存必须放 C 盘。D: 的文件系统不支持 zig
#   缓存要的锁/操作，configure 的第一次链接测试就会**永久卡住**（2026-12-03 踩：
#   zig cc -o test.exe 挂在那里 15 分钟，config.log 停在 "test_ld cc"）。
export ZIG_GLOBAL_CACHE_DIR="${ZIG_GLOBAL_CACHE_DIR:-$LOCALAPPDATA/Temp/cppsekai-zig-cache}"
export ZIG_LOCAL_CACHE_DIR="${ZIG_LOCAL_CACHE_DIR:-$ZIG_GLOBAL_CACHE_DIR/local}"

ROOT="$(cd "$(dirname "$0")/../.." && pwd)"
DL="$ROOT/build/dl"
SRC="$ROOT/build/src"
OUT="$ROOT/third_party/ffmpeg-min"
ZIG="$ROOT/toolchain/zig014/zig-x86_64-windows-0.14.1/zig.exe"
# 7.1.x：都是同一个 release 分支，h264/mov 的 API 与 7.1 一致。用 Debian 的
# pristine orig 包而不是 ffmpeg.org：后者的下载在境内常年只有十几 KB/s，
# 11 MB 要十几分钟；TUNA 镜像几秒。换源只需覆盖 FFMPEG_TARBALL_URL。
FFMPEG_VER=7.1.5
FFMPEG_TARBALL_URL="${FFMPEG_TARBALL_URL:-https://mirrors.tuna.tsinghua.edu.cn/debian/pool/main/f/ffmpeg/ffmpeg_${FFMPEG_VER}.orig.tar.xz}"
MAKE_VER=4.4.1

mkdir -p "$DL" "$SRC"

# ---- 1. GNU make（Windows 上没有，ezwinports 的单 zip 解压即用）--------------
if [ ! -x "$ROOT/build/make/bin/make.exe" ]; then
    echo "[1/4] fetch make"
    curl -sL -o "$DL/make.zip" \
        "https://downloads.sourceforge.net/project/ezwinports/make-${MAKE_VER}-without-guile-w32-bin.zip"
    # ⚠ python -c 里的路径必须 cygpath -m 转成 Windows 形式：MSYS 只自动转换
    #   「长得像路径的独立参数」，-c 代码串里的 /d/... 原样传给 Windows python
    #   就是 FileNotFoundError（2026-12-13 踩）。
    python -c "import zipfile;zipfile.ZipFile(r'$(cygpath -m "$DL/make.zip")').extractall(r'$(cygpath -m "$ROOT/build/make")')"
fi
export PATH="$ROOT/build/make/bin:$PATH"

# ---- 2. ffmpeg 源码（tar 不认 xz，用 python 解）-----------------------------
if [ ! -d "$SRC/ffmpeg-$FFMPEG_VER" ]; then
    echo "[2/4] fetch ffmpeg $FFMPEG_VER"
    curl -sL -o "$DL/ffmpeg.tar.xz" "$FFMPEG_TARBALL_URL"
    python - "$DL/ffmpeg.tar.xz" "$SRC" <<'PY'
import lzma, sys, tarfile
with lzma.open(sys.argv[1]) as f, tarfile.open(fileobj=f) as t:
    t.extractall(sys.argv[2])
PY
fi

# ---- 3. configure -----------------------------------------------------------
# ⚠ TMPDIR 必须是 Windows 路径：configure 用 mktemp 在 /tmp 里建测试文件，
#   而 zig 是原生程序、不认识 MSYS 的 /tmp，会报
#   "unable to open output directory '/tmp/ffconf.XXXX': FileNotFound"。
# ⚠ --ar 必须显式给：Windows 上没有 ar，用 `zig ar`。
# ⚠ --disable-asm：免装 nasm/yasm（mpeg1 解码的 C 实现完全够用）。
echo "[3/4] configure"
cd "$SRC/ffmpeg-$FFMPEG_VER"
mkdir -p "$ROOT/build/tmp"
export TMPDIR="$(cygpath -m "$ROOT/build/tmp")"

# ⚠ HEVC 解码器的组件名是 "hevc"（ff_hevc_decoder / CONFIG_HEVC_DECODER），不是
#   "h265"：--enable-decoder=h265 不报错但静默不生效（2026-12-13 踩）。注释不能
#   插进下面的续行里，会截断 configure 命令。
./configure \
    --prefix="$(cygpath -m "$OUT")" \
    --target-os=mingw32 --arch=x86_64 \
    --cc="$ZIG cc -target x86_64-windows-gnu" \
    --ar="$ZIG ar" --ranlib=false \
    --disable-everything --disable-programs --disable-doc --disable-network \
    --disable-autodetect --disable-asm --enable-static --disable-shared \
    --enable-demuxer=usm \
    --enable-demuxer=mov \
    --enable-decoder=mpeg1video \
    --enable-decoder=h264 \
    --enable-decoder=hevc \
    --enable-parser=mpegvideo \
    --enable-parser=h264 \
    --enable-parser=hevc \
    --enable-protocol=file,pipe \
    --enable-filter=scale,format,null,anull \
    --enable-swscale --enable-avcodec --enable-avformat --enable-avutil

# ---- 4. build ---------------------------------------------------------------
echo "[4/4] make -j8"
make -j8
make install

echo
echo "done -> $OUT"
ls -la "$OUT/lib" 2>/dev/null || ls -la "$OUT"/lib/*.a
