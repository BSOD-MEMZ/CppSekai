// miniaudio implementation lives in this translation unit.
#ifndef MINIAUDIO_IMPLEMENTATION
#define MINIAUDIO_IMPLEMENTATION
#endif

// stb_vorbis 必须在 Audio.hpp（里面拉 miniaudio.h）**之前**进来：miniaudio 的
// Vorbis 后端（ma_stbvorbis）只在看见 stb_vorbis 定义的
// STB_VORBIS_INCLUDE_STB_VORBIS_H 时才编译（MA_HAS_VORBIS，见 miniaudio.h 里
// "#ifdef STB_VORBIS_INCLUDE_STB_VORBIS_H" 那两处）。不拉它，.ogg 会在
// ma_sound_init_from_file 直接失败 —— Sonolus 曲包解包出的 .imported/
// chart_audio.ogg 没声音就是这个（2026-12-13 修）。
//
// stb repo 现在把单文件库叫 stb_vorbis.c（v1.25，public domain）；实现没有
// IMPLEMENTATION 守卫，include 即编进本 TU。每个 TU 只 include 一次。
#include "stb_vorbis.c"

// stb_vorbis 把 C / L / R 三个单字母宏泄进全局命名空间（它 playback 那一节用来
// 选声道），正好撞 winnt.h 里 IMAGE_ARM_RUNTIME_FUNCTION_ENTRY 的 R/L/C 位段 ——
// 不在拉 Windows 头之前清掉，winnt.h 直接编不过（2026-12-13 撞到）。stb 自己的
// 代码全在这个 include 里编完了，之后 undef 对它没有任何影响。
#ifdef C
#undef C
#endif
#ifdef L
#undef L
#endif
#ifdef R
#undef R
#endif

#include "Audio.hpp"
#include "platform/Log.hpp"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>

namespace platform
{

bool AudioEngine::init(std::string& outError)
{
    const ma_result result = ma_engine_init(nullptr, &mEngine);
    if (result != MA_SUCCESS) {
        outError = std::string("ma_engine_init failed: ") + ma_result_description(result);
        return false;
    }
    mEngineInitialized = true;
    return true;
}

void AudioEngine::shutdown()
{
    if (mMusicLoaded) {
        ma_sound_uninit(&mMusic);
        mMusicLoaded = false;
    }
    if (mSe.loaded) {
        for (auto& kind : mSe.sounds) {
            for (auto& sound : kind) {
                ma_sound_uninit(&sound);
            }
        }
        mSe.loaded = false;
    }
    if (mCountdownSeLoaded) {
        ma_sound_uninit(&mCountdownSe);
        mCountdownSeLoaded = false;
    }
    for (int kind = 0; kind < UiSeCount; ++kind) {
        if (!mUiSeLoaded[kind]) {
            continue;
        }
        for (auto& voice : mUiSe[kind]) {
            ma_sound_uninit(&voice);
        }
        mUiSeLoaded[kind] = false;
    }
    stopPreview();
    stopResultBgm();
    stopTutorialBgm();
    if (mEngineInitialized) {
        ma_engine_uninit(&mEngine);
        mEngineInitialized = false;
    }
}

bool AudioEngine::loadMusic(const std::string& path, std::string& outError)
{
    if (!mEngineInitialized) {
        outError = "audio engine not initialized";
        return false;
    }
    // Release the previous track first. miniaudio zeroes the ma_sound inside
    // ma_sound_init_from_file, so re-initialising a live sound (give up ->
    // pick another song / retry) drops its resource-manager entry on the
    // floor: the engine then walks a corrupt list and the process hangs.
    if (mMusicLoaded) {
        ma_sound_stop(&mMusic);
        ma_sound_uninit(&mMusic);
        mMusicLoaded = false;
        mMusicStarted = false;
        mMusicClipStartSec = 0.0; // 新歌：时钟不再带上一首的 seek 偏移
    }
    const ma_result result = ma_sound_init_from_file(&mEngine, path.c_str(), MA_SOUND_FLAG_DECODE, nullptr, nullptr, &mMusic);
    if (result != MA_SUCCESS) {
        outError = std::string("failed to load music: ") + path;
        return false;
    }
    mMusicLoaded = true;
    ma_sound_set_volume(&mMusic, mBgmVolume);
    return true;
}

void AudioEngine::setBgmVolume(float volume)
{
    mBgmVolume = std::clamp(volume, 0.0f, 1.0f);
    // Every music voice keeps its own mix gain (the preview and the result
    // track sit a little lower than the chart track), so the master is applied
    // by re-multiplying those base gains here.
    if (mMusicLoaded) {
        ma_sound_set_volume(&mMusic, mBgmVolume);
    }
    if (mPreviewLoaded) {
        ma_sound_set_volume(&mPreviewSound, 0.85f * mBgmVolume);
    }
    if (mResultBgmLoaded) {
        ma_sound_set_volume(&mResultBgm, 0.85f * mBgmVolume);
    }
    if (mTutorialBgmLoaded) {
        ma_sound_set_volume(&mTutorialBgm, mTutorialBgmGain * mBgmVolume);
    }
}

void AudioEngine::setMuted(bool muted)
{
    mMuted = muted;
    if (!mEngineInitialized) {
        return;
    }
    // Engine level, so one call covers everything: the chart track, the
    // song-select preview, the result BGM and every SE voice (hit sounds and
    // UI clicks included). The per-voice gains above are left untouched - this
    // is a multiplier on top of them - so unmuting restores exactly the mix
    // that was playing, rather than whatever the caller would have to rebuild.
    ma_engine_set_volume(&mEngine, muted ? 0.0f : 1.0f);
    // One line, so a headless run can tell the mute actually fired (窗口最小化静音).
    platform::logf(platform::LogAudio, "[audio] master %s\n", muted ? "muted" : "unmuted");
    std::fflush(stdout);
}

bool AudioEngine::loadSe(const std::string& dir, std::string& outError)
{
    static const char* kFiles[10] = {
        "se_live_perfect.mp3",
        "se_live_critical.mp3",
        "se_live_flick.mp3",
        "se_live_flick_critical.mp3",
        "se_live_trace.mp3",
        "se_live_trace_critical.mp3",
        "se_live_connect.mp3",
        "se_live_connect_critical.mp3",
        "se_live_long.mp3",
        "se_live_long_critical.mp3",
    };

    for (int kind = 0; kind < 10; ++kind) {
        for (int voice = 0; voice < SE_POOL; ++voice) {
            const std::string path = dir + "/" + kFiles[kind];
            const ma_result result = ma_sound_init_from_file(&mEngine, path.c_str(), MA_SOUND_FLAG_DECODE, nullptr, nullptr, &mSe.sounds[kind][voice]);
            if (result != MA_SUCCESS) {
                outError = std::string("failed to load SE: ") + path;
                return false;
            }
        }
    }
    mSe.loaded = true;

    // Resume-countdown beep (optional - a missing file just disables it).
    const std::string countdownPath = dir + "/count_down.mp3";
    if (ma_sound_init_from_file(&mEngine, countdownPath.c_str(), MA_SOUND_FLAG_DECODE, nullptr, nullptr,
            &mCountdownSe)
        == MA_SUCCESS) {
        mCountdownSeLoaded = true;
    } else {
        platform::logf(platform::LogAudio, "[audio] no countdown SE (%s)\n", countdownPath.c_str());
    }

    // Menu / dialog sound effects (see the UiSe enum).
    loadUiSe(dir);
    return true;
}

void AudioEngine::loadUiSe(const std::string& dir)
{
    static const char* kFiles[UiSeCount] = {
        "click.mp3",
        "select.mp3",
        "slide.mp3", // the settings card's sliders: one tick per step
        "level_choose.mp3",
        "window_open.mp3",
        "window_close.mp3",
        "start.mp3",
        "choice_open.wav",
        "choice_decide.wav",
        "LIVE_CLEAR.mp3", // the "LIVE CLEAR!" banner (game/LiveClearBanner.cpp)
        // LIVE_FINISH.mp3 不再加载（2026-11-01 用户要求）。槽位必须留着 ——
        // kFiles 的下标就是 UiSe 枚举的值，删一行后面全部错位（flushSe 是强转的）。
        // 空名字让 ma_sound_init_from_file 直接失败，mUiSeLoaded 保持 false，播放时静默跳过。
        "",
        "result_gauge.wav",  // SE_RESULT_SCORE_GAUGE_UP
        "result_record.wav", // SE_RESULT_RECORD
    };
    for (int kind = 0; kind < UiSeCount; ++kind) {
        const std::string path = dir + "/" + kFiles[kind];
        int loaded = 0;
        for (int voice = 0; voice < UI_SE_POOL; ++voice) {
            if (ma_sound_init_from_file(&mEngine, path.c_str(), MA_SOUND_FLAG_DECODE, nullptr, nullptr,
                    &mUiSe[kind][voice])
                != MA_SUCCESS) {
                break;
            }
            ++loaded;
        }
        if (loaded == UI_SE_POOL) {
            mUiSeLoaded[kind] = true;
            continue;
        }
        // Missing file: leave the slot silent (the packager may not ship the
        // assets) and release whatever did come up so nothing leaks.
        for (int voice = 0; voice < loaded; ++voice) {
            ma_sound_uninit(&mUiSe[kind][voice]);
        }
        platform::logf(platform::LogAudio, "[audio] no UI SE (%s)\n", path.c_str());
    }
}

void AudioEngine::playUiSe(UiSe kind, float volume)
{
    const int index = static_cast<int>(kind);
    if (index < 0 || index >= UiSeCount || !mUiSeLoaded[index]) {
        return;
    }
    ma_sound& sound = mUiSe[index][mUiSeNext[index]];
    mUiSeNext[index] = (mUiSeNext[index] + 1) % UI_SE_POOL;
    ma_sound_stop(&sound);
    ma_sound_seek_to_pcm_frame(&sound, 0);
    ma_sound_set_volume(&sound, std::max(0.0f, volume));
    ma_sound_start(&sound);
}

void AudioEngine::start(double leadInSec)
{
    if (!mStarted) {
        mLeadInSec = leadInSec;
        mAnchorFrames = ma_engine_get_time_in_pcm_frames(&mEngine);
        mStarted = true;
        mPaused = false;
    }
}

void AudioEngine::skipLeadIn()
{
    if (!mStarted || mMusicStarted || mPaused || !mMusicLoaded) {
        return;
    }
    const double filePos = std::max(0.0, mMusicStartPosSec + mUserOffsetSec);
    ma_sound_seek_to_pcm_frame(&mMusic, static_cast<ma_uint64>(filePos * sampleRate()));
    ma_sound_start(&mMusic);
    mMusicStartFrames = ma_engine_get_time_in_pcm_frames(&mEngine);
    mMusicClipStartSec = 0.0; // 从头开始
    mMusicStarted = true;
}

void AudioEngine::trimLeadInTo(double remainingSec)
{
    if (!mStarted || mMusicStarted || mPaused || !mMusicLoaded) {
        return;
    }
    // songTime() is "-mLeadInSec + (now - mAnchorFrames)/rate" until the music
    // starts, so pulling the anchor forward is exactly "there is less lead-in
    // left". The music itself still starts through the normal path at
    // songTime() >= 0, which keeps chart time 0 == the first audible sample.
    const double remaining = std::max(0.0, std::min(remainingSec, static_cast<double>(mLeadInSec)));
    const std::uint64_t now = ma_engine_get_time_in_pcm_frames(&mEngine);
    const auto skipFrames = static_cast<std::uint64_t>(
        (static_cast<double>(mLeadInSec) - remaining) * sampleRate());
    mAnchorFrames = skipFrames >= now ? 0 : now - skipFrames;
}

double AudioEngine::musicDurationSec() const
{
    if (!mMusicLoaded) {
        return 0.0;
    }
    ma_uint64 length = 0;
    if (ma_sound_get_length_in_pcm_frames(const_cast<ma_sound*>(&mMusic), &length) != MA_SUCCESS || length == 0) {
        return 0.0;
    }
    return static_cast<double>(length) / sampleRate();
}

double AudioEngine::detectLeadingSilence(const std::string& path, double maxScanSec)
{
    if (path.empty() || maxScanSec <= 0.0) {
        return 0.0;
    }
    ma_decoder decoder;
    ma_decoder_config config = ma_decoder_config_init(ma_format_s16, 1, 44100);
    if (ma_decoder_init_file(path.c_str(), &config, &decoder) != MA_SUCCESS) {
        return 0.0;
    }

    constexpr ma_uint64 kBlockFrames = 1024;
    constexpr double kSampleRate = 44100.0;
    // -45 dBFS: well above the noise floor of a silent mp3, well below any
    // real musical content.
    constexpr ma_int16 kThreshold = 184;

    const ma_uint64 maxFrames = static_cast<ma_uint64>(maxScanSec * kSampleRate);
    std::vector<ma_int16> buffer(kBlockFrames);
    ma_uint64 consumed = 0;
    double firstLoudSec = -1.0;

    while (consumed < maxFrames) {
        ma_uint64 framesRead = 0;
        if (ma_decoder_read_pcm_frames(&decoder, buffer.data(), kBlockFrames, &framesRead) != MA_SUCCESS
            || framesRead == 0) {
            break;
        }
        ma_int16 peak = 0;
        ma_uint64 peakIndex = 0;
        for (ma_uint64 i = 0; i < framesRead; ++i) {
            const ma_int16 value = static_cast<ma_int16>(std::abs(static_cast<int>(buffer[static_cast<size_t>(i)])));
            if (value > peak) {
                peak = value;
                peakIndex = i;
            }
        }
        if (peak > kThreshold) {
            firstLoudSec = (static_cast<double>(consumed) + static_cast<double>(peakIndex)) / kSampleRate;
            break;
        }
        consumed += framesRead;
    }

    ma_decoder_uninit(&decoder);

    // Anything shorter than this is just an encoder gap, not a filler.
    if (firstLoudSec < 0.3) {
        return 0.0;
    }
    return firstLoudSec;
}

void AudioEngine::stopMusic()
{
    if (mMusicStarted) {
        ma_sound_stop(&mMusic);
        mMusicStarted = false;
    }
    mStarted = false;
    stopPreview(); // a running preview must never leak into a play session
}

bool AudioEngine::startPreview(const std::string& path, std::string& outError, bool carryPosition)
{
    if (mPreviewActive && mPreviewLoaded && mPreviewPath == path) {
        return true; // already playing exactly this clip
    }
    // Switching between two versions of the same song (a vocal chip): keep the
    // position the player is listening at instead of jumping back to the clip
    // start, so the switch sounds like the same take with a different singer.
    // Both versions share the song's structure, so a clip-relative offset
    // lands on the same bar.
    double carriedSec = 0.0;
    if (carryPosition && mPreviewActive && mPreviewLoaded) {
        ma_uint64 cursor = 0;
        if (ma_sound_get_cursor_in_pcm_frames(&mPreviewSound, &cursor) == MA_SUCCESS) {
            carriedSec = std::max(0.0, static_cast<double>(cursor) / sampleRate() - mPreviewStartSec);
        }
    }
    stopPreview();
    if (path.empty()) {
        return true; // no BGM for this chart: stay silent
    }
    // STREAM, not DECODE: this runs on the UI thread between frames, and a
    // full pre-decode of the track visibly froze the song list on every
    // selection change. Streaming opens the file and decodes on the fly.
    const auto loadStart = std::chrono::steady_clock::now();
    if (ma_sound_init_from_file(&mEngine, path.c_str(), MA_SOUND_FLAG_STREAM, nullptr, nullptr,
            &mPreviewSound)
        != MA_SUCCESS) {
        outError = "failed to load preview: " + path;
        mPreviewPath.clear();
        return false;
    }
    mPreviewLoaded = true;

    ma_uint64 lengthFrames = 0;
    if (ma_sound_get_length_in_pcm_frames(&mPreviewSound, &lengthFrames) != MA_SUCCESS) {
        lengthFrames = 0;
    }
    const double len = static_cast<double>(lengthFrames) / sampleRate();
    if (len < 4.0) {
        // Too short to cut a meaningful clip - treat as silence.
        stopPreview();
        return false;
    }
    // The official select-screen preview plays an excerpt from partway into
    // the song, never the intro. Approximate it: clip starts at ~35% of the
    // track and loops after 30 seconds.
    mPreviewStartSec = std::min(len * 0.35, len - 10.0);
    mPreviewEndSec = std::min(len, mPreviewStartSec + 30.0);
    // Continue where the previous version's preview was (clamped inside the
    // new clip so a carried offset can never seek past its end).
    const double seekSec =
        std::clamp(mPreviewStartSec + carriedSec, mPreviewStartSec, mPreviewEndSec - 1.0);
    ma_sound_set_volume(&mPreviewSound, 0.85f * mBgmVolume);
    ma_sound_seek_to_pcm_frame(&mPreviewSound, static_cast<ma_uint64>(seekSec * sampleRate()));
    ma_sound_start(&mPreviewSound);
    mPreviewActive = true;
    mPreviewPath = path;
    const auto loadMs =
        std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - loadStart)
            .count();
    platform::logf(platform::LogAudio, "[audio] preview streaming %s%s (%.0f ms)\n", path.c_str(),
        carriedSec > 0.05 ? " (continued)" : "", static_cast<double>(loadMs));
    return true;
}

void AudioEngine::updatePreview()
{
    if (!mPreviewActive || !mPreviewLoaded || mPaused) {
        return;
    }
    ma_uint64 cursor = 0;
    if (ma_sound_get_cursor_in_pcm_frames(&mPreviewSound, &cursor) == MA_SUCCESS) {
        const double pos = static_cast<double>(cursor) / sampleRate();
        if (pos >= mPreviewEndSec || pos < mPreviewStartSec - 0.5) {
            ma_sound_seek_to_pcm_frame(&mPreviewSound,
                static_cast<ma_uint64>(mPreviewStartSec * sampleRate()));
        }
    }
}

void AudioEngine::stopPreview()
{
    if (mPreviewLoaded) {
        ma_sound_stop(&mPreviewSound);
        ma_sound_uninit(&mPreviewSound);
        mPreviewLoaded = false;
    }
    mPreviewActive = false;
    mPreviewPath.clear();
    // The spectrum tap owns a second decoder on the same file; drop it with
    // the preview so switching songs never leaves a stale handle behind.
    if (mSpecDecoderOpen) {
        ma_decoder_uninit(&mSpecDecoder);
        mSpecDecoderOpen = false;
    }
    mSpecDecoderFailed = false;
    mSpecDecodedFrame = 0;
    mSpecWindowCount = 0;
    mSpecBands.fill(0.0f);
}

// Six log-spaced bands, ~60 Hz .. 2 kHz. NOTE: the original reads 16 levels
// from BGMPlayer and shows indices 0/3/6/9/12/14 (prefab 1129); that band
// table lives in the game, not in the prefab, so the edges below are ours -
// the *look* (six low/mid bars) is what we are matching, not the exact bins.
bool AudioEngine::previewSpectrum(float outBands[6])
{
    constexpr int kWindow = 1024; // matches the FFT size the card was tuned for
    static const float kBandHz[6] = {60.0f, 120.0f, 240.0f, 480.0f, 960.0f, 1920.0f};

    for (int i = 0; i < 6; ++i) {
        outBands[i] = 0.0f;
    }
    if (!mPreviewActive || !mPreviewLoaded || mPaused || mPreviewPath.empty() || mSpecDecoderFailed) {
        return false;
    }
    // Its own decoder at f32/stereo; miniaudio converts whatever the file holds.
    if (!mSpecDecoderOpen) {
        const ma_decoder_config cfg = ma_decoder_config_init(ma_format_f32, 2, 0);
        if (ma_decoder_init_file(mPreviewPath.c_str(), &cfg, &mSpecDecoder) != MA_SUCCESS) {
            mSpecDecoderFailed = true; // one unreadable file must not retry every frame
            return false;
        }
        mSpecDecoderOpen = true;
        mSpecWindowCount = 0;
        mSpecDecodedFrame = 0;
        // Start where the playhead already is (the clip begins at ~35% of the
        // track, so decoding from frame 0 would analyse the intro and never
        // catch up: the tap only ever reads forward).
        ma_uint64 startCursor = 0;
        if (ma_sound_get_cursor_in_pcm_frames(&mPreviewSound, &startCursor) == MA_SUCCESS) {
            const ma_uint64 back = startCursor > kWindow ? startCursor - kWindow : 0;
            if (ma_decoder_seek_to_pcm_frame(&mSpecDecoder, back) == MA_SUCCESS) {
                mSpecDecodedFrame = back;
            }
        }
    }
    ma_uint64 cursor = 0;
    if (ma_sound_get_cursor_in_pcm_frames(&mPreviewSound, &cursor) != MA_SUCCESS) {
        return false;
    }
    const ma_uint32 ch = mSpecDecoder.outputChannels != 0 ? mSpecDecoder.outputChannels : 1;
    const ma_uint32 sr = mSpecDecoder.outputSampleRate != 0 ? mSpecDecoder.outputSampleRate : 44100;
    const ma_uint64 chunk = sr / 30; // analyse at ~30 Hz, not every frame

    // Keep the tap in lockstep with the playhead by decoding *forward* - a seek
    // per frame would be far more expensive on a compressed file. A backward
    // jump (the 30 s clip looping, or a carried vocal switch) re-syncs once.
    if (cursor + kWindow < mSpecDecodedFrame || mSpecDecodedFrame > cursor + 2 * sr) {
        const ma_uint64 back = cursor > kWindow ? cursor - kWindow : 0;
        ma_decoder_seek_to_pcm_frame(&mSpecDecoder, back);
        mSpecDecodedFrame = back;
        mSpecWindowCount = 0;
    }
    if (cursor <= mSpecDecodedFrame + chunk) {
        // Nothing new yet: keep showing the last measurement.
        for (int i = 0; i < 6; ++i) {
            outBands[i] = mSpecBands[static_cast<size_t>(i)];
        }
        return true;
    }
    ma_uint64 want = cursor - mSpecDecodedFrame;
    // Big enough to catch up after a slow frame, small enough to stay cheap.
    if (want > static_cast<ma_uint64>(kWindow * 2)) {
        want = static_cast<ma_uint64>(kWindow * 2);
    }
    std::array<float, kWindow * 4> tmp{};
    const ma_uint64 tmpFrames = static_cast<ma_uint64>(tmp.size() / (ch != 0 ? ch : 1));
    if (want > tmpFrames) {
        want = tmpFrames; // a >2-channel file must not overrun the buffer
    }
    ma_uint64 got = 0;
    if (ma_decoder_read_pcm_frames(&mSpecDecoder, tmp.data(), want, &got) != MA_SUCCESS || got == 0) {
        mSpecDecoderFailed = true;
        return false;
    }
    mSpecDecodedFrame += got;
    // Mix to mono and keep only the newest kWindow samples. Shifting per sample
    // would be O(kWindow) *per frame* (millions of moves a second); drop the
    // obsolete head once instead.
    ma_uint64 firstNew = 0;
    if (got >= static_cast<ma_uint64>(kWindow)) {
        firstNew = got - static_cast<ma_uint64>(kWindow);
        mSpecWindowCount = 0;
    } else {
        const int keep = std::min(mSpecWindowCount, kWindow - static_cast<int>(got));
        if (keep < mSpecWindowCount) {
            std::memmove(mSpecWindow.data(), mSpecWindow.data() + (mSpecWindowCount - keep),
                sizeof(float) * static_cast<size_t>(keep));
        }
        mSpecWindowCount = keep;
    }
    for (ma_uint64 n = firstNew; n < got; ++n) {
        float mono = 0.0f;
        for (ma_uint32 c = 0; c < ch; ++c) {
            mono += tmp[static_cast<size_t>(n * ch + c)];
        }
        mSpecWindow[static_cast<size_t>(mSpecWindowCount++)] = mono / static_cast<float>(ch);
    }
    if (mSpecWindowCount < kWindow) {
        for (int i = 0; i < 6; ++i) {
            outBands[i] = mSpecBands[static_cast<size_t>(i)];
        }
        return true;
    }
    // Hann window, built once: computing cos() per sample per tone put ~37k
    // cosines into every analysis (30 a second) for no benefit.
    static const std::array<float, kWindow> kHann = [] {
        std::array<float, kWindow> w{};
        for (int n = 0; n < kWindow; ++n) {
            w[static_cast<size_t>(n)] = 0.5f - 0.5f * std::cos(2.0f * 3.14159265f *
                static_cast<float>(n) / static_cast<float>(kWindow - 1));
        }
        return w;
    }();
    // Band energy, not a single bin: a lone Goertzel frequency systematically
    // under-reads high bands (their energy is spread over many bins while the
    // bass fundamental sits in one), which made the right half of the widget
    // dead. Each band sums the magnitudes of six log-spaced tones inside it.
    // Then a one-pole smoother, because the original reads an already-smoothed
    // spectrum and raw frames flicker.
    for (int b = 0; b < 6; ++b) {
        const double lo = static_cast<double>(kBandHz[b]);
        const double hi = static_cast<double>(kBandHz[b] * 2.0f);
        float sum = 0.0f;
        for (int k = 0; k < 6; ++k) {
            const double f = lo * std::pow(hi / lo, (static_cast<double>(k) + 0.5) / 6.0);
            const double w = 2.0 * 3.14159265358979 * f / static_cast<double>(sr);
            const float coeff = static_cast<float>(2.0 * std::cos(w));
            float s1 = 0.0f;
            float s2 = 0.0f;
            for (int n = 0; n < kWindow; ++n) {
                const float s0 = mSpecWindow[static_cast<size_t>(n)] * kHann[static_cast<size_t>(n)]
                    + coeff * s1 - s2;
                s2 = s1;
                s1 = s0;
            }
            const float power = s1 * s1 + s2 * s2 - coeff * s1 * s2;
            sum += power > 0.0f ? std::sqrt(power) : 0.0f;
        }
        // Headroom: a Goertzel bin of a 1024-sample Hann window reads about
        // N/4 of the tone's amplitude when the tone sits on the bin, and a
        // six-tone band sum lands ordinary music around 3% of N. 22 is a
        // display gain - calibrated so forte passages reach the top of the bar
        // and quiet ones sit low - not a measurement of anything.
        //
        // Octave tilt: music falls off ~6 dB/octave, so a flat analyser draws
        // a staircase whose right half looks dead (measured: 49/62, 23/49,
        // 12/23 per octave here). Every hardware analyser compensates with a
        // pink-ish tilt; we take HALF of it (2^(0.4*b) = +2.4 dB/octave) so the
        // bars keep a visible decline instead of flattening into a block.
        const float mean = sum / 6.0f;
        const float tilt = std::pow(2.0f, 0.4f * static_cast<float>(b));
        const float mag = std::min(1.0f, mean / static_cast<float>(kWindow) * 22.0f * tilt);
        const float prev = mSpecBands[static_cast<size_t>(b)];
        mSpecBands[static_cast<size_t>(b)] = mag > prev ? prev + (mag - prev) * 0.55f : prev + (mag - prev) * 0.16f;
        outBands[b] = mSpecBands[static_cast<size_t>(b)];
    }
    return true;
}

bool AudioEngine::startResultBgm(const std::string& path, float volume, std::string& outError)
{
    if (mResultBgmActive && mResultBgmLoaded && mResultBgmPath == path) {
        return true; // already looping exactly this track
    }
    stopResultBgm();
    if (path.empty()) {
        return true; // no result track shipped: stay silent
    }
    // Stream (like the song-select preview): the result screen appears right
    // after gameplay, and a full decode would stall that transition.
    if (ma_sound_init_from_file(&mEngine, path.c_str(), MA_SOUND_FLAG_STREAM, nullptr, nullptr,
            &mResultBgm)
        != MA_SUCCESS) {
        outError = "failed to load result bgm: " + path;
        mResultBgmPath.clear();
        return false;
    }
    mResultBgmLoaded = true;
    mResultBgmPath = path;
    ma_sound_set_volume(&mResultBgm, volume * mBgmVolume);
    ma_sound_set_looping(&mResultBgm, MA_TRUE);
    ma_sound_start(&mResultBgm);
    mResultBgmActive = true;
    platform::logf(platform::LogAudio, "[audio] result bgm looping %s\n", path.c_str());
    return true;
}

void AudioEngine::stopResultBgm()
{
    if (mResultBgmLoaded) {
        ma_sound_stop(&mResultBgm);
        ma_sound_uninit(&mResultBgm);
        mResultBgmLoaded = false;
    }
    mResultBgmActive = false;
    mResultBgmPath.clear();
}

bool AudioEngine::startTutorialBgm(const std::string& path, float volume, std::string& outError)
{
    if (mTutorialBgmActive && mTutorialBgmLoaded && mTutorialBgmPath == path) {
        return true; // already looping exactly this track
    }
    stopTutorialBgm();
    if (path.empty()) {
        return true; // no tutorial track shipped: stay silent
    }
    // Stream, like the preview and the result track: the tutorial starts on the
    // select screen and a full decode here would stall the first card.
    if (ma_sound_init_from_file(&mEngine, path.c_str(), MA_SOUND_FLAG_STREAM, nullptr, nullptr,
            &mTutorialBgm)
        != MA_SUCCESS) {
        outError = "failed to load tutorial bgm: " + path;
        mTutorialBgmPath.clear();
        return false;
    }
    mTutorialBgmLoaded = true;
    mTutorialBgmPath = path;
    mTutorialBgmGain = std::clamp(volume, 0.0f, 1.0f);
    ma_sound_set_volume(&mTutorialBgm, mTutorialBgmGain * mBgmVolume);
    ma_sound_set_looping(&mTutorialBgm, MA_TRUE);
    ma_sound_start(&mTutorialBgm);
    mTutorialBgmActive = true;
    platform::logf(platform::LogAudio, "[audio] tutorial bgm looping %s\n", path.c_str());
    return true;
}

void AudioEngine::stopTutorialBgm()
{
    if (mTutorialBgmLoaded) {
        ma_sound_stop(&mTutorialBgm);
        ma_sound_uninit(&mTutorialBgm);
        mTutorialBgmLoaded = false;
        platform::logf(platform::LogAudio, "[audio] tutorial bgm stopped\n");
    }
    mTutorialBgmActive = false;
    mTutorialBgmPath.clear();
}

void AudioEngine::update()
{
    if (!mStarted || mMusicStarted || mPaused || !mMusicLoaded) {
        return;
    }
    // Chart time 0 == the first audible sample of the song, which lives at
    // (startPos + userOffset) inside the file.
    if (songTime() >= 0.0) {
        const double filePos = std::max(0.0, mMusicStartPosSec + mUserOffsetSec);
        ma_sound_seek_to_pcm_frame(&mMusic, static_cast<ma_uint64>(filePos * sampleRate()));
        ma_sound_start(&mMusic);
        mMusicStartFrames = ma_engine_get_time_in_pcm_frames(&mEngine);
        mMusicClipStartSec = 0.0; // 这首歌从头开始
        mMusicStarted = true;
    }
}

double AudioEngine::sampleRate() const
{
    return static_cast<double>(ma_engine_get_sample_rate(const_cast<ma_engine*>(&mEngine)));
}

double AudioEngine::songTime() const
{
    if (!mStarted) {
        return 0.0;
    }
    if (mPaused) {
        return mPauseSongTime;
    }
    const std::uint64_t now = ma_engine_get_time_in_pcm_frames(const_cast<ma_engine*>(&mEngine));
    if (!mMusicStarted) {
        // Lead-in: start at -leadInSec and climb toward zero.
        return -mLeadInSec + static_cast<double>(now - mAnchorFrames) / sampleRate();
    }
    // mMusicClipStartSec is the chart time this clock was (re)anchored at:
    // 0 normally, the seek/resume position otherwise.
    return mMusicClipStartSec + static_cast<double>(now - mMusicStartFrames) / sampleRate();
}

void AudioEngine::pause()
{
    if (mPaused || !mStarted) {
        return;
    }
    mPauseSongTime = songTime();
    mPaused = true;
    if (mMusicStarted) {
        ma_sound_stop(&mMusic);
    }
}

void AudioEngine::resume()
{
    if (!mPaused) {
        return;
    }
    const double filePos = mPauseSongTime + mMusicStartPosSec + mUserOffsetSec;
    if (mMusicStarted) {
        // Re-anchor: put the music back at the position the clock expects.
        const double seekPos = std::max(0.0, filePos);
        ma_sound_seek_to_pcm_frame(&mMusic, static_cast<ma_uint64>(seekPos * sampleRate()));
        ma_sound_start(&mMusic);
        // Same trick as seekTo(): anchor *now* and carry the chart time as a
        // bias. Subtracting the frames underflows whenever the paused
        // position is older than the engine's own uptime.
        mMusicStartFrames = ma_engine_get_time_in_pcm_frames(&mEngine);
        mMusicClipStartSec = mPauseSongTime;
        mMusicStarted = true;
    } else {
        // Still in the lead-in: re-anchor the lead-in clock.
        mAnchorFrames = ma_engine_get_time_in_pcm_frames(&mEngine)
            - static_cast<std::uint64_t>((mLeadInSec + mPauseSongTime) * sampleRate());
    }
    mPaused = false;
}

void AudioEngine::seekTo(double chartSec)
{
    if (!mStarted || !mMusicLoaded) {
        return;
    }
    const double target = std::max(0.0, chartSec);
    // Same file position the clock and update()/resume() use, clamped to the
    // track so a seek to the very end cannot wrap into an empty region.
    double filePos = std::max(0.0, target + mMusicStartPosSec + mUserOffsetSec);
    const double length = musicDurationSec();
    if (length > 0.0) {
        filePos = std::min(filePos, std::max(0.0, length - 0.05));
    }
    const ma_uint64 frames = static_cast<ma_uint64>(filePos * sampleRate());
    ma_sound_seek_to_pcm_frame(&mMusic, frames);
    const std::uint64_t now = ma_engine_get_time_in_pcm_frames(&mEngine);
    // 时钟怎么走：songTime() = mMusicClipStartSec + (now - mMusicStartFrames)/rate。
    // 所以这里只要"从现在起算、片段从 target 开始"，两者都由 songTime() 自己加回去。
    // 2026-11-07 修过一次：早先把**文件位置**的帧数当成锚点（chart 时间会多走一个
    // startPos，点 40s 实际跳到 49s），后来又想用 `now - target*rate` 表示"40 秒前"，
    // 但帧计数是无符号的、从引擎创建起算 —— 目标位置比引擎运行时长还大时直接下溢，
    // 时钟反而倒退。用偏移量就没有这两个坑。
    mMusicStartFrames = now;
    mMusicClipStartSec = target;
    mMusicStarted = true;
    if (mPaused) {
        // resume() re-seeks from mPauseSongTime, so the paused clock is the
        // only thing that has to move.
        mPauseSongTime = target;
    } else if (!ma_sound_is_playing(&mMusic)) {
        ma_sound_start(&mMusic);
    }
    if (!mPaused) {
        // 6ms 淡入：seek 落在波形中间时第一帧就是满幅，听感是一声"咔"。
        // 淡入只在这一小段起作用，之后回到 1.0，不影响音量设置。
        ma_sound_set_fade_in_milliseconds(&mMusic, 0.0f, 1.0f, 6);
    }
    platform::logf(platform::LogAudio, "[audio] seek to %.2fs (file %.2fs)\n", target, filePos);
}

void AudioEngine::playSe(SeKind kind, float volume)
{
    if (!mSe.loaded) {
        return;
    }
    const int index = static_cast<int>(kind);
    ma_sound& sound = mSe.sounds[index][mSe.next[index]];
    mSe.next[index] = (mSe.next[index] + 1) % SE_POOL;
    ma_sound_stop(&sound);
    ma_sound_seek_to_pcm_frame(&sound, 0);
    ma_sound_set_volume(&sound, std::max(0.0f, volume));
    ma_sound_start(&sound);
}

void AudioEngine::playCountdownSe(float volume)
{
    if (!mCountdownSeLoaded) {
        return;
    }
    ma_sound_stop(&mCountdownSe);
    ma_sound_seek_to_pcm_frame(&mCountdownSe, 0);
    ma_sound_set_volume(&mCountdownSe, std::max(0.0f, volume));
    ma_sound_start(&mCountdownSe);
}

void AudioEngine::setHoldLoop(bool active, bool critical, float volume)
{
    if (!mSe.loaded) {
        return;
    }
    const int kind = critical ? SeHoldLoopCritical : SeHoldLoop;
    // Reserve the last pool voice of each hold-loop kind for the loop so the
    // one-shot rotation never steals it.
    ma_sound& loop = mSe.sounds[kind][SE_POOL - 1];

    if (active) {
        if (mHoldLoopPlaying && mHoldLoopKind != kind) {
            // Variant switched (critical flag changed): stop the old one.
            ma_sound& old = mSe.sounds[mHoldLoopKind][SE_POOL - 1];
            ma_sound_set_looping(&old, MA_FALSE);
            ma_sound_stop(&old);
            mHoldLoopPlaying = false;
        }
        if (!mHoldLoopPlaying) {
            ma_sound_stop(&loop);
            ma_sound_seek_to_pcm_frame(&loop, 0);
            ma_sound_set_looping(&loop, MA_TRUE);
            ma_sound_set_volume(&loop, std::max(0.0f, volume));
            ma_sound_start(&loop);
            mHoldLoopPlaying = true;
            mHoldLoopKind = kind;
        } else {
            ma_sound_set_volume(&loop, std::max(0.0f, volume));
        }
    } else if (mHoldLoopPlaying) {
        ma_sound& playing = mSe.sounds[mHoldLoopKind][SE_POOL - 1];
        ma_sound_set_looping(&playing, MA_FALSE);
        ma_sound_stop(&playing);
        mHoldLoopPlaying = false;
        mHoldLoopKind = -1;
    }
}

} // namespace platform
