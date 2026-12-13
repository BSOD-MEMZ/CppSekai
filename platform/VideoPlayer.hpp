// CppSekai - the 2D MV decoder.
//
// The official game plays these through CriWare Sofdec2 (CriMana). The mirror
// used to publish the game's .usm (one mpeg1 video stream, no audio); on
// 2026-12-03 it switched to H.264 .mp4, and Sonolus packs started carrying
// their own HEVC .mp4 MVs (2026-12-13), so all three decode. We decode with a
// trimmed ffmpeg built by tools/build_ffmpeg_min.sh: usm + mov demuxers,
// mpeg1video + h264 + hevc decoders and swscale.
//
// **Decoding runs on a worker thread.** The old shape (open -> pumpTo(frame)
// -> pixels(), all on the UI thread) died on heavy MVs: a 4K@60 HEVC pack MV
// decodes at ~55-70 fps, and the 9.5 s of leading silence the MV file shares
// with the audio means the very first target is already ~570 frames in -
// pumping that backlog inside one UI frame froze the whole game (1 fps, 6-10 s
// frames, measured 2026-12-13). So the UI now only *publishes a target*
// (setTargetFrame) and *picks up* whatever the worker decoded last
// (pollNewFrame -> pixels()); the worker decodes toward the target on its own
// thread and seeks straight to it on the first target / after a rewind.
//
// The API surface used here is deliberately tiny: open -> setTargetFrame /
// pollNewFrame -> pixels(). Everything about *when* a frame should be shown
// lives in the caller (the audio clock is the master).
#pragma once

#include <atomic>
#include <cstdint>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

namespace platform
{

class VideoPlayer
{
  public:
    VideoPlayer() = default;
    ~VideoPlayer();
    VideoPlayer(const VideoPlayer&) = delete;
    VideoPlayer& operator=(const VideoPlayer&) = delete;

    // Opens `videoPath` (.mp4 or .usm) and starts the decode worker. The first
    // frame the UI sees arrives through pollNewFrame() once the worker has
    // decoded up to the first published target. `maxWidth` caps the RGBA
    // output width; the aspect is preserved and the result is padded
    // (letterboxed) to a 16:9 buffer so every frame is the same byte count.
    bool open(const std::string& videoPath, int maxWidth, std::string& outError);

    [[nodiscard]] bool isOpen() const { return mFmt != nullptr; }
    // True once the stream ran out: the worker stops advancing its frame index
    // while song time keeps running, so the caller's lag test has to treat
    // this as "caught up" (the last frame stays on screen until the song ends).
    [[nodiscard]] bool atEnd() const { return mEnded.load(std::memory_order_relaxed); }
    [[nodiscard]] int width() const { return mWidth; }
    [[nodiscard]] int height() const { return mHeight; }
    // Frames per second as reported by the container, rounded. The worker maps
    // song time to a frame index with fpsExact(); this is for logs / display.
    [[nodiscard]] int fps() const { return mFps; }
    // Exact container rate (num/den, e.g. 23.976). Frame indexing MUST use
    // this, not fps(): rounding 24000/1001 up to 24 drifts ~4 frames over a
    // three-minute song, which reads as the MV slowly sliding out of sync.
    [[nodiscard]] double fpsExact() const { return mFpsExact; }
    // Index of the newest frame pixels() holds (the last one pollNewFrame()
    // handed over), -1 before the first.
    [[nodiscard]] int frame() const { return mFrameUploaded.load(std::memory_order_relaxed); }

    // The frame the song clock wants right now. The worker decodes toward it.
    // The first target of a stream (and any target *behind* the newest published
    // frame - progress bar seek, retry) seeks straight to it instead of decoding
    // forward from frame 0: the MV file shares the audio's ~9.5 s of leading
    // silence, so frame 0 is ~570 frames of work the MV never shows at song
    // start (measured 2026-12-13: minutes of catch-up on a 4K pack MV).
    void setTargetFrame(int targetFrame);
    // True once per newly decoded frame: pixels() then holds that frame.
    bool pollNewFrame();
    [[nodiscard]] const std::uint8_t* pixels() const { return mUpload.data(); }

    // Stops the worker (joins it) and frees the ffmpeg handles. Safe to call
    // when not open.
    void close();

  private:
    void workerLoop();
    bool decodeNextFrame();    // worker thread only
    void publishFrame();       // worker thread only
    void seekToFrame(int frame); // worker thread only

    void* mFmt = nullptr;     // AVFormatContext*
    void* mDec = nullptr;     // AVCodecContext*
    void* mSws = nullptr;     // SwsContext*
    void* mPacket = nullptr;  // AVPacket*
    void* mAvFrame = nullptr; // AVFrame*
    int mStreamIndex = -1;
    int mWidth = 0;
    int mHeight = 0;
    int mFps = 24;
    double mFpsExact = 24.0;
    int mRateNum = 24; // container frame rate as a rational, for pts math
    int mRateDen = 1;

    // Worker-side: the frame index (absolute, from the frame's pts) of the last
    // frame decodeNextFrame produced, and the buffer it scales into.
    std::int64_t mFrame = -1;
    std::vector<std::uint8_t> mWrite;

    // Publication: the worker copies mWrite into mReady under mMutex and bumps
    // mFrameReady; the UI copies mReady into mUpload (what pixels() returns)
    // under the same mutex and bumps mFrameUploaded. Two copies per frame of
    // ~1 MB each is nothing next to the decode itself, and it keeps both sides
    // off each other's buffers without double buffering.
    std::mutex mMutex;
    std::vector<std::uint8_t> mReady;
    std::vector<std::uint8_t> mUpload;
    std::atomic<int> mFrameReady{-1};
    std::atomic<int> mFrameUploaded{-1};

    // UI -> worker: the target frame, and a rewind request (seek straight to
    // this frame). mStop ends the worker loop (close() joins it).
    std::atomic<int> mTargetFrame{-1};
    std::atomic<int> mRewindTo{-1};
    // True once the first target of this stream has been seeked to.
    std::atomic<bool> mFirstSeekDone{false};
    std::atomic<bool> mEnded{false};
    std::atomic<bool> mStop{false};
    std::thread mWorker;
};

} // namespace platform