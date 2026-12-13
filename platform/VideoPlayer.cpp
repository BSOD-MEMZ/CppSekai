// CppSekai - 2D MV decoder, built on the trimmed ffmpeg from
// tools/build_ffmpeg_min.sh (usm + mov demuxers, mpeg1video + h264 + hevc
// decoders, swscale). See VideoPlayer.hpp for the shape and MV2D-SCORE.md 1.7
// for the containers: the mirror used to publish Sofdec2 .usm (mpeg1) and
// switched to H.264 .mp4 on 2026-12-03; Sonolus packs added HEVC .mp4 MVs
// (2026-12-13), so all three have to decode.
//
// The decode loop lives on a worker thread (see the header for why): the UI
// publishes a target frame and picks up decoded frames, it never decodes.
#include "platform/VideoPlayer.hpp"

#include "path_utf8.hpp"
#include "platform/Log.hpp"

#include <algorithm>
#include <chrono>
#include <cstdio>

extern "C" {
#include "libavcodec/avcodec.h"
#include "libavformat/avformat.h"
#include "libavutil/imgutils.h"
#include "libswscale/swscale.h"
}

namespace platform
{
namespace
{
constexpr int kOutWidth = 640; // output height derives from the source aspect
} // namespace

// Absolute frame index of a decoded frame, from its pts. -1 when the stream
// carries no pts (then the caller falls back to a sequential counter).
static std::int64_t frameIndexOf(const AVFrame* frm, const AVRational& tb, int rateNum, int rateDen)
{
    if (frm->pts != AV_NOPTS_VALUE) {
        // index = pts_seconds * rate = (pts * tb.num / tb.den) * num / den.
        // av_rescale_q(a, in, out) = a * in.num * out.den / (in.den * out.num),
        // so the output rational has to be {den, num} - writing {num, den} here
        // (2026-12-13 first attempt) divided the index by rate^2 and pinned the
        // worker at frame 0 forever.
        return av_rescale_q(frm->pts, tb, AVRational{rateDen, rateNum});
    }
    return -1;
}

VideoPlayer::~VideoPlayer()
{
    close();
}

bool VideoPlayer::open(const std::string& videoPath, int maxWidth, std::string& outError)
{
    close();
    outError.clear();

    AVFormatContext* fmt = nullptr;
    if (avformat_open_input(&fmt, videoPath.c_str(), nullptr, nullptr) != 0 || fmt == nullptr) {
        outError = "avformat_open_input failed: " + videoPath;
        return false;
    }
    if (avformat_find_stream_info(fmt, nullptr) < 0) {
        avformat_close_input(&fmt);
        outError = "avformat_find_stream_info failed";
        return false;
    }

    const int stream = av_find_best_stream(fmt, AVMEDIA_TYPE_VIDEO, -1, -1, nullptr, 0);
    if (stream < 0) {
        avformat_close_input(&fmt);
        outError = "no video stream";
        return false;
    }

    const AVCodecParameters* par = fmt->streams[stream]->codecpar;
    const AVCodec* codec = avcodec_find_decoder(par->codec_id);
    if (codec == nullptr) {
        avformat_close_input(&fmt);
        outError = "no decoder for the stream codec (is mpeg1video/h264/hevc compiled in?)";
        return false;
    }
    AVCodecContext* dec = avcodec_alloc_context3(codec);
    if (dec == nullptr || avcodec_parameters_to_context(dec, par) < 0) {
        if (dec != nullptr) {
            avcodec_free_context(&dec);
        }
        avformat_close_input(&fmt);
        outError = "avcodec_parameters_to_context failed";
        return false;
    }
    // Frame threading: a 4K HEVC MV decodes at roughly half speed single
    // threaded, which is the difference between keeping up with a 60 fps stream
    // and drifting further behind every second. FF_THREAD_FRAME first (the big
    // win for decoders), FF_THREAD_SLICE if a codec refuses frame threads.
    //
    // Capped at 8, not "all cores": measured 2026-12-13 on a 16-logical-core box,
    // 16 decode threads alone hit 65 fps but *inside the game* (UI + renderer +
    // audio want cores too) throughput halved to ~37 fps and the MV fell behind.
    // 8 threads alone do 67.8 fps and leave the game's own threads cores to run
    // on. Weaker machines land in the too-slow guard instead (main.cpp).
    unsigned cores = std::thread::hardware_concurrency();
    dec->thread_count = std::clamp(static_cast<int>(cores), 1, 8);
    dec->thread_type = FF_THREAD_FRAME;
    int opened = avcodec_open2(dec, codec, nullptr);
    if (opened < 0) {
        dec->thread_type = FF_THREAD_SLICE;
        opened = avcodec_open2(dec, codec, nullptr);
    }
    if (opened < 0) {
        avcodec_free_context(&dec);
        avformat_close_input(&fmt);
        outError = "avcodec_open2 failed";
        return false;
    }

    // Output size: keep the source aspect, then scale into a 16:9 RGBA buffer so
    // every frame is the same byte count (the caller may treat it as a record).
    int width = std::clamp(maxWidth > 0 ? maxWidth : kOutWidth, 160, 1920);
    if (width % 2 != 0) {
        ++width;
    }
    const int height = width * 9 / 16;

    const AVRational rate = fmt->streams[stream]->avg_frame_rate.num > 0
        ? fmt->streams[stream]->avg_frame_rate
        : fmt->streams[stream]->r_frame_rate;
    int fps = rate.num > 0 && rate.den > 0 ? static_cast<int>(rate.num / rate.den + 0.5) : 24;
    if (fps < 1 || fps > 240) {
        fps = 24; // usm's own header says 24; do not trust a bogus rational
    }
    double fpsExact = rate.num > 0 && rate.den > 0
        ? static_cast<double>(rate.num) / static_cast<double>(rate.den)
        : 24.0;
    if (fpsExact < 1.0 || fpsExact > 240.0) {
        fpsExact = 24.0; // same distrust as above
    }
    mRateNum = rate.num > 0 ? rate.num : 24;
    mRateDen = rate.den > 0 ? rate.den : 1;

    // Adaptive scaler, measured 2026-12-13:
    //   * big sources (>1920 wide): SWS_FAST_BILINEAR - on a 4K source the
    //     plain bilinear tap was a measurable slice of the per-frame budget
    //     (67.8 fps FAST vs 59.3 BILINEAR at 8 threads: the difference between
    //     keeping up with a 60 fps stream and not).
    //   * small sources: SWS_AREA - a 2.7x non-integer downscale (1728x1080 ->
    //     640x360) with bilinear aliases line art into vertical stripes (the
    //     sketch-style pack MVs showed exactly that); the box filter averages
    //     properly and these sizes decode with ~1 ms to spare anyway.
    const int scalerFlags = dec->width > 1920 ? SWS_FAST_BILINEAR : SWS_AREA;
    SwsContext* sws = sws_getContext(dec->width, dec->height, dec->pix_fmt, width, height,
        AV_PIX_FMT_RGBA, scalerFlags, nullptr, nullptr, nullptr);
    if (sws == nullptr) {
        avcodec_free_context(&dec);
        avformat_close_input(&fmt);
        outError = "sws_getContext failed";
        return false;
    }

    mFmt = fmt;
    mDec = dec;
    mSws = sws;
    mPacket = av_packet_alloc();
    mAvFrame = av_frame_alloc();
    mStreamIndex = stream;
    mWidth = width;
    mHeight = height;
    mFps = fps;
    mFpsExact = fpsExact;
    mFrame = -1;
    mEnded.store(false);
    const std::size_t bytes = static_cast<std::size_t>(width) * static_cast<std::size_t>(height) * 4u;
    mWrite.assign(bytes, 0);
    {
        std::lock_guard<std::mutex> lock(mMutex);
        mReady.assign(bytes, 0);
        mUpload.assign(bytes, 0);
        mFrameReady.store(-1);
        mFrameUploaded.store(-1);
    }
    mTargetFrame.store(-1);
    mRewindTo.store(-1);
    mFirstSeekDone.store(false);

    logf(LogPlay, "[mv] opened %s src=%dx%d out=%dx%d @%d fps, %d decode thread(s)\n", videoPath.c_str(),
        dec->width, dec->height, width, height, fps, dec->thread_count);
    std::fflush(stdout);

    mStop.store(false);
    mWorker = std::thread([this] { workerLoop(); });
    return true;
}

void VideoPlayer::setTargetFrame(int targetFrame)
{
    if (targetFrame < 0) {
        targetFrame = 0;
    }
    // First target of this stream, or a target behind the newest published
    // frame (progress-bar seek / retry): seek straight to it. Anything else is
    // forward motion the worker reaches by decoding.
    if (!mFirstSeekDone.exchange(true) || targetFrame < mFrameReady.load(std::memory_order_relaxed)) {
        mRewindTo.store(targetFrame);
    }
    mTargetFrame.store(targetFrame);
}

bool VideoPlayer::pollNewFrame()
{
    std::lock_guard<std::mutex> lock(mMutex);
    const int ready = mFrameReady.load(std::memory_order_relaxed);
    if (ready == mFrameUploaded.load(std::memory_order_relaxed)) {
        return false;
    }
    mUpload = mReady;
    mFrameUploaded.store(ready);
    return true;
}

void VideoPlayer::workerLoop()
{
    while (!mStop.load(std::memory_order_relaxed)) {
        const int rewind = mRewindTo.exchange(-1);
        if (rewind >= 0) {
            seekToFrame(rewind);
        }
        const int target = mTargetFrame.load(std::memory_order_relaxed);
        if (target >= 0 && !mEnded.load(std::memory_order_relaxed) && mFrame < target) {
            // Decode toward the target. decodeNextFrame() sets mEnded at EOF,
            // after which this loop just idles until a rewind revives it.
            decodeNextFrame();
        } else {
            std::this_thread::sleep_for(std::chrono::milliseconds(2));
        }
    }
}

void VideoPlayer::seekToFrame(int frame)
{
    auto* fmt = static_cast<AVFormatContext*>(mFmt);
    auto* dec = static_cast<AVCodecContext*>(mDec);
    const AVRational tb = fmt->streams[mStreamIndex]->time_base;
    // frame -> seconds -> stream time base: pts = frame * den/num / tb
    const int64_t pts = av_rescale_q(frame, AVRational{mRateDen, mRateNum}, tb);
    av_seek_frame(fmt, mStreamIndex, pts, AVSEEK_FLAG_BACKWARD);
    avcodec_flush_buffers(dec);
    mFrame = -1;
    mEnded.store(false);
}

void VideoPlayer::publishFrame()
{
    std::lock_guard<std::mutex> lock(mMutex);
    mReady = mWrite;
    mFrameReady.store(static_cast<int>(mFrame));
}

bool VideoPlayer::decodeNextFrame()
{
    if (mFmt == nullptr || mEnded.load(std::memory_order_relaxed)) {
        return false;
    }
    auto* fmt = static_cast<AVFormatContext*>(mFmt);
    auto* dec = static_cast<AVCodecContext*>(mDec);
    auto* pkt = static_cast<AVPacket*>(mPacket);
    auto* frm = static_cast<AVFrame*>(mAvFrame);
    auto* sws = static_cast<SwsContext*>(mSws);
    const AVRational tb = fmt->streams[mStreamIndex]->time_base;

    std::uint8_t* dst[4] = {mWrite.data(), nullptr, nullptr, nullptr};
    const int dstStride[4] = {mWidth * 4, 0, 0, 0};

    while (true) {
        const int ret = av_read_frame(fmt, pkt);
        if (ret < 0) {
            // Flush: the decoder may still hold a frame or two.
            avcodec_send_packet(dec, nullptr);
            if (avcodec_receive_frame(dec, frm) == 0) {
                sws_scale(sws, frm->data, frm->linesize, 0, dec->height, dst, dstStride);
                const std::int64_t idx = frameIndexOf(frm, tb, mRateNum, mRateDen);
                mFrame = idx >= 0 ? idx : (mFrame < 0 ? 0 : mFrame + 1);
                av_frame_unref(frm);
                publishFrame();
                return true;
            }
            mEnded.store(true);
            return false;
        }
        if (pkt->stream_index != mStreamIndex) {
            av_packet_unref(pkt);
            continue;
        }
        if (avcodec_send_packet(dec, pkt) < 0) {
            av_packet_unref(pkt);
            continue;
        }
        av_packet_unref(pkt);
        if (avcodec_receive_frame(dec, frm) == 0) {
            sws_scale(sws, frm->data, frm->linesize, 0, dec->height, dst, dstStride);
            const std::int64_t idx = frameIndexOf(frm, tb, mRateNum, mRateDen);
            mFrame = idx >= 0 ? idx : (mFrame < 0 ? 0 : mFrame + 1);
            av_frame_unref(frm);
            publishFrame();
            return true;
        }
    }
}

void VideoPlayer::close()
{
    // Join first: the worker owns every ffmpeg handle below.
    mStop.store(true);
    if (mWorker.joinable()) {
        mWorker.join();
    }
    mWorker = std::thread();

    if (mSws != nullptr) {
        sws_freeContext(static_cast<SwsContext*>(mSws));
        mSws = nullptr;
    }
    if (mAvFrame != nullptr) {
        AVFrame* frm = static_cast<AVFrame*>(mAvFrame);
        av_frame_free(&frm);
        mAvFrame = nullptr;
    }
    if (mPacket != nullptr) {
        AVPacket* pkt = static_cast<AVPacket*>(mPacket);
        av_packet_free(&pkt);
        mPacket = nullptr;
    }
    if (mDec != nullptr) {
        AVCodecContext* dec = static_cast<AVCodecContext*>(mDec);
        avcodec_free_context(&dec);
        mDec = nullptr;
    }
    if (mFmt != nullptr) {
        AVFormatContext* fmt = static_cast<AVFormatContext*>(mFmt);
        avformat_close_input(&fmt);
        mFmt = nullptr;
    }
    mFrame = -1;
    mEnded.store(false);
    mWrite.clear();
    {
        std::lock_guard<std::mutex> lock(mMutex);
        mReady.clear();
        mUpload.clear();
        mFrameReady.store(-1);
        mFrameUploaded.store(-1);
    }
    mTargetFrame.store(-1);
    mRewindTo.store(-1);
    mFirstSeekDone.store(false);
}

} // namespace platform
