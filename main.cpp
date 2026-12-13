// CppSekai - Project SEKAI style SUS chart player (Windows native)
// Derived from sekai-mmw-preview-web (AGPL-3.0), which is based on
// MikuMikuWorld (MIT). See README.md for details.
// We provide our own console main(); tell SDL not to redefine it as SDL_main.
#define SDL_MAIN_HANDLED
#include <SDL.h>
#include "platform/Log.hpp"
#include <SDL_syswm.h>
#include <GL/gl.h>

#include "imgui.h"
#include "imgui_impl_sdl2.h"
#include "imgui_impl_opengl3.h"

#include "core_api.hpp"
#include "path_utf8.hpp"
#include "platform/Audio.hpp"
#include "platform/Party.hpp"
#include "platform/ShellIntegration.hpp"
#include "platform/Renderer.hpp"
#include "platform/VideoPlayer.hpp"
#include "platform/SystemMedia.hpp"
#include "platform/ChartDlGuide.hpp"
#include "platform/SonolusImport.hpp" // Sonolus 谱面导入（SONOLUS-COMPAT.md）
#include "game/Intro.hpp"
#include "game/DecideBurst.hpp"
#include "game/Judgement.hpp"
#include "game/Hud.hpp"
#include "game/PartyScreen.hpp"
#include "game/Result.hpp"
#include "game/LiveClearBanner.hpp"
#include "game/SongSelect.hpp"
#include "game/Story.hpp"
#include "game/StageBackground.hpp"
#include "game/Ui.hpp"
#include "game/TapEffect.hpp"

#include <map>

#define STB_IMAGE_WRITE_IMPLEMENTATION
// Declarations only: platform/Renderer.cpp owns STB_IMAGE_IMPLEMENTATION.
#include "third_party/mmw_preview/vendor/stb_image.h"
#include "third_party/stb_image_write.h"

#ifdef _WIN32
#include <windows.h>
#include <shellapi.h>
#include <imm.h> // ImmSetConversionStatus: 开始游戏时切换到英文输入法
// 账户 > 导入 / 导出用户数据 uses the classic comdlg32 pickers (GetOpenFileNameW
// / GetSaveFileNameW). The downloader has linked comdlg32 since it existed for
// its folder browser; the game only needs it now, and build.sh's link line has
// it.
#include <commdlg.h>
#include <shobjidl.h> // IFileOpenDialog：「导入谱面」格的多选文件对话框
#include <objbase.h>  // CoInitializeEx：对话框要求调用线程先有 COM
#include <io.h> // _fileno / _dup2 - pointing stderr at stdout's log file (see redirectStdioToLog)
#include "platform/NativeMenu.hpp" // 原生菜单栏（设置 > 系统）；windows.h 上面已经进来
#endif

#include <algorithm>
#include <array>
#include <cctype>
#include <cmath>
#include <cstdarg>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <ctime>
#include <filesystem>
#include <fstream>
#include <functional>
#include <set>
#include <sstream>
#include <string>
#include <vector>

// Alignment overrides shared with startSession() (set from the command line).
double gFillerSec = -1.0;    // < 0: auto-detect the leading silence
double gUserOffsetSec = 0.0; // manual fine tune, seconds
bool gForceFlickLog = false; // --flick-log: same switch as the 判定 card's checkbox

#ifdef _WIN32
// AppUserModelID（任务栏分组 / SMTC / Jump List 认人用的那个 ID）。
// **必须在建窗口之前调用**（前台窗口的 AUMID 在窗口创建那一刻定下来）。
// 声明在 shobjidl.h 里：以前只为这一个函数不值得把整个 COM 头拉进来，手写一句
// extern 就够；2026-12-13 起「导入谱面」的多选对话框要拉 shobjidl.h 了，手写
// 声明随之删除 —— 留着会和头里的 dllimport 声明打架（-Winconsistent-dllimport）。

// 本程序 exe 的绝对路径 —— .sus 关联的 command 行要用它。用 GetModuleFileNameW
// 而不是拼 baseDir：命令行里给过相对路径时只有它是对的。
std::wstring currentExecutablePath()
{
    std::vector<wchar_t> buffer(MAX_PATH);
    for (;;) {
        const DWORD length = GetModuleFileNameW(nullptr, buffer.data(),
            static_cast<DWORD>(buffer.size()));
        if (length == 0) {
            return std::wstring();
        }
        if (static_cast<size_t>(length) + 1 < buffer.size()) {
            return std::wstring(buffer.data(), length);
        }
        buffer.resize(buffer.size() * 2);
    }
}

// 文件 > 打开谱面…（Ctrl+O）：原生选文件框。
//
// 用 shell 的 GetOpenFileNameW 而不是自己画一张卡：要的是**系统**的文件浏览器
// （收藏夹、最近位置、网络位置、拖进去、地址栏都有），这些自己写不出来。代价是它
// 是模态的、而且会在我们自己的帧里跑起来 —— 跟"结束所有实例"那个 MessageBox 一样，
// 同一类东西（都是用户主动从菜单里叫出来的）。
//
// 返回选中的路径（UTF-8，跟游戏其余部分一致），取消 / 失败返回空串。
// 初始目录给 charts/：那儿是谱面的家，也是启动扫描用的那个目录。
std::string browseForChart(HWND owner, const std::string& initialDir)
{
    wchar_t fileBuffer[MAX_PATH] = {};
    const std::wstring initialW = path_utf8::widen(initialDir);
    // 两个分组就够（2026-12-13）：SUS / Sonolus 分开选没有意义 —— 两种谱面
    // 都收，落点目录由扩展名决定（见 importSelectedCharts）。
    const std::wstring filter =
        std::wstring(L"所有支持的谱面 (*.sus;*.nsld;*.scp;*.nxsp;*.oskp;*.zip;*.json)") + L'\0'
        + L"*.sus;*.nsld;*.scp;*.nxsp;*.oskp;*.zip;*.json" + L'\0'
        + L"所有文件 (*.*)" + L'\0' + L"*.*" + L'\0';

    OPENFILENAMEW ofn{};
    ofn.lStructSize = sizeof(ofn);
    ofn.hwndOwner = owner;
    ofn.lpstrFilter = filter.c_str();
    ofn.lpstrFile = fileBuffer;
    ofn.nMaxFile = MAX_PATH;
    ofn.lpstrInitialDir = initialW.empty() ? nullptr : initialW.c_str();
    ofn.lpstrTitle = L"打开 SUS 谱面";
    ofn.Flags = OFN_FILEMUSTEXIST | OFN_PATHMUSTEXIST | OFN_EXPLORER | OFN_NOCHANGEDIR;
    if (GetOpenFileNameW(&ofn) == FALSE) {
        // 取消也是 FALSE，所以这里不打错误 —— 用户按取消不算异常。
        return std::string();
    }
    return path_utf8::narrow(fileBuffer);
}

namespace fs = std::filesystem;

// 抽屉「导入谱面」格的原生多选文件对话框。
//
// 和上面 browseForChart 的区别是多选：GetOpenFileNameW 的 OFN_ALLOWMULTISELECT
// 多选结果按空格分隔，文件名里带空格就会切错，所以这里用 IFileOpenDialog
// （Vista+，Win7 够用）并按 IShellItemArray 逐个枚举。两个 GUID 自己定义
// （值与 MinGW shobjidl.h 里的 DEFINE_GUID 逐字节对过），不赌工具链把 GUID
// 符号放进哪个库。对话框要求调用线程有 COM：SDL 的主线程默认没有，这里初始化
// 也在这里释放；若线程已有 COM（返回 S_FALSE）就不释放。
//
// 取消 / 失败返回 false（out 不填）；成功时 out 是选中文件的 UTF-8 路径。
bool browseForCharts(HWND owner, const std::string& initialDir, std::vector<std::string>& out)
{
    static const GUID kCLSID_FileOpenDialog = {
        0xDC1C5A9C, 0xE88A, 0x4DDE, {0xA5, 0xA1, 0x60, 0xF8, 0x2A, 0x20, 0xAE, 0xF7}};
    static const GUID kIID_IFileOpenDialog = {
        0xD57C7288, 0xD4AD, 0x4768, {0xBE, 0x02, 0x9D, 0x96, 0x95, 0x32, 0xD9, 0x60}};
    static const GUID kIID_IShellItem = {
        0x000214EE, 0x0000, 0x0000, {0xC0, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x46}};

    const bool comOurs = SUCCEEDED(CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED));

    IFileOpenDialog* dialog = nullptr;
    const HRESULT hr = CoCreateInstance(kCLSID_FileOpenDialog, nullptr, CLSCTX_ALL,
        kIID_IFileOpenDialog, reinterpret_cast<void**>(&dialog));
    if (FAILED(hr) || dialog == nullptr) {
        platform::logf(platform::LogSelect, "[import] IFileOpenDialog failed (0x%08lX)\n",
            static_cast<unsigned long>(hr));
        std::fflush(stdout);
        if (comOurs) {
            CoUninitialize();
        }
        return false;
    }

    dialog->SetOptions(FOS_ALLOWMULTISELECT | FOS_FILEMUSTEXIST | FOS_PATHMUSTEXIST);
    // 两个分组（2026-12-13）：原来 SUS / Sonolus / 所有文件三分组 —— 前两个
    // 对玩家没有意义（导入时按扩展名自动分流落点），合成「所有支持的谱面」。
    const COMDLG_FILTERSPEC specs[2] = {
        {L"所有支持的谱面 (*.sus;*.nsld;*.scp;*.nxsp;*.oskp;*.zip;*.json)",
            L"*.sus;*.nsld;*.scp;*.nxsp;*.oskp;*.zip;*.json"},
        {L"所有文件 (*.*)", L"*.*"},
    };
    dialog->SetFileTypes(2, specs);
    dialog->SetFileTypeIndex(1);
    dialog->SetTitle(L"导入谱面");
    const std::wstring initialW = path_utf8::widen(initialDir);
    if (!initialW.empty()) {
        // 初始目录给 charts/：谱面的家，也是启动扫描用的目录。失败（目录不存在
        // 之类）就跳过，对话框开在系统默认位置。
        IShellItem* folder = nullptr;
        if (SUCCEEDED(SHCreateItemFromParsingName(initialW.c_str(), nullptr,
                kIID_IShellItem, reinterpret_cast<void**>(&folder))) && folder != nullptr) {
            dialog->SetFolder(folder);
            folder->Release();
        }
    }

    const HRESULT shown = dialog->Show(owner);
    // 取消也走这里（HRESULT_FROM_WIN32(ERROR_CANCELLED)），不当异常。
    if (FAILED(shown)) {
        dialog->Release();
        if (comOurs) {
            CoUninitialize();
        }
        return false;
    }
    IShellItemArray* items = nullptr;
    if (FAILED(dialog->GetResults(&items)) || items == nullptr) {
        dialog->Release();
        if (comOurs) {
            CoUninitialize();
        }
        return false;
    }
    DWORD count = 0;
    items->GetCount(&count);
    out.clear();
    out.reserve(count);
    for (DWORD i = 0; i < count; ++i) {
        IShellItem* item = nullptr;
        if (SUCCEEDED(items->GetItemAt(i, &item)) && item != nullptr) {
            PWSTR pathW = nullptr;
            if (SUCCEEDED(item->GetDisplayName(SIGDN_FILESYSPATH, &pathW)) && pathW != nullptr) {
                out.push_back(path_utf8::narrow(pathW));
                CoTaskMemFree(pathW);
            }
            item->Release();
        }
    }
    items->Release();
    dialog->Release();
    if (comOurs) {
        CoUninitialize();
    }
    return true;
}

// 把选中的文件复制进谱面目录：.sus 进 charts/ 根（扫描约定），Sonolus 容器和
// .json 进 charts/sonolus/（裸 .json 只在 sonolus 子树里才当谱面）。文件本来
// 就在 charts 目录内（含子目录）的直接跳过 —— 不自我复制。返回实际复制数。
//
// fs::path 一律经 path_utf8 的 widen/narrow 走 UTF-8：chartsDir 里可能有中文
// 路径，fs::path 的 std::string 构造在 Windows 上走本地代码页，会切坏（见
// design-notes/assets-utf8.md）。u8path 在 C++20 是 deprecated，不用。
int importSelectedCharts(const std::string& chartsDir, const std::vector<std::string>& picked)
{
    auto lowerAscii = [](std::string s) {
        for (char& c : s) {
            if (c >= 'A' && c <= 'Z') {
                c = static_cast<char>(c - 'A' + 'a');
            }
        }
        return s;
    };
    const fs::path chartsPath = fs::path(path_utf8::widen(chartsDir));
    std::string dirLower = lowerAscii(path_utf8::narrow(fs::absolute(chartsPath)));
    if (dirLower.empty() || (dirLower.back() != '/' && dirLower.back() != '\\')) {
        dirLower += '/';
    }
    int copied = 0;
    for (const std::string& src : picked) {
        const std::u8string srcU8(reinterpret_cast<const char8_t*>(src.data()),
            reinterpret_cast<const char8_t*>(src.data() + src.size()));
        const fs::path srcPath(srcU8);
        const std::string srcLower = lowerAscii(path_utf8::narrow(fs::absolute(srcPath)));
        if (srcLower.size() >= dirLower.size()
            && srcLower.compare(0, dirLower.size(), dirLower) == 0) {
            platform::logf(platform::LogSelect, "[import] skipped (already in charts dir): %s\n",
                src.c_str());
            std::fflush(stdout);
            continue;
        }
        const std::string fname = lowerAscii(path_utf8::narrow(srcPath.filename()));
        const bool isSus = fname.size() >= 4 && fname.compare(fname.size() - 4, 4, ".sus") == 0;
        const fs::path dstDir = isSus ? chartsPath : chartsPath / "sonolus";
        std::error_code ec;
        fs::create_directories(dstDir, ec);
        const fs::path dst = dstDir / srcPath.filename();
        fs::copy_file(srcPath, dst, fs::copy_options::overwrite_existing, ec);
        if (ec) {
            platform::logf(platform::LogSelect, "[import] copy failed %s: %s\n", src.c_str(),
                ec.message().c_str());
            std::fflush(stdout);
            continue;
        }
        ++copied;
        platform::logf(platform::LogSelect, "[import] %s -> %s\n", src.c_str(),
            path_utf8::narrow(dst).c_str());
        std::fflush(stdout);
    }
    return copied;
}

// 一个自己登记的消息：设置 > 系统 > 结束所有实例 在发 WM_CLOSE **之前**先发它，
// 收到的一方就知道这次关窗是"别的窗口让的"，不是用户点了 X —— 演奏中那张"要退出吗"
// 的确认卡（closeAsk）只为后者弹。RegisterWindowMessage 的返回值跨进程一致，所以
// 两个窗口拿到的是同一个 id。
UINT cppsekaiForceQuitMessage()
{
    static const UINT id = RegisterWindowMessageW(L"CppSekaiForceQuit");
    return id;
}
#endif

namespace
{
    // SDL2's MinGW import library references three screensaver entry points
    // that nothing exports; provide stubs to satisfy the linker.
    extern "C" {
        void* ScreenSaverProc(void* hwnd, unsigned msg, unsigned long long w, long long l) { (void)hwnd; (void)msg; (void)w; (void)l; return nullptr; }
        int ScreenSaverConfigureDialog(void* hwnd, unsigned msg, unsigned long long w, long long l) { (void)hwnd; (void)msg; (void)w; (void)l; return 0; }
        long long RegisterDialogClasses(void* hInst) { (void)hInst; return 1; }
    }

    struct TouchTrack
    {
        SDL_FingerID fingerId = 0;
        // A real touch or a mouse button. Never infer this from the id's sign:
        // the flick thresholds are different for the two (a mouse swipe is
        // much faster than a finger), so a wrong guess makes touchscreen
        // flicks near-impossible / mouse flicks hair-triggered.
        bool isTouch = true;
        float lanePos = 0.0f;
        // Where the finger last rested (updated while it is not swiping). A
        // hold that slides sideways ends on a DIFFERENT lane than the press
        // started on, and a flick is covered by the lane it sits on - so
        // judging the tail flick at the press lane found nothing and the
        // player had to lift the finger and swipe again (a fresh touch reads
        // its lane from the current position). See flickJudge().
        float restLanePos = 0.0f;
        int laneIndex = 0;
        float lastLanePos = 0.0f;
        float lastScreenX = 0.0f;
        float lastScreenY = 0.0f;
        // Event timestamp (ms) of the last *processed* sample. Deliberately the
        // event's own stamp and not SDL_GetTicks() at processing time: SDL hands
        // a whole frame's events over in one batch, so processing-time stamps
        // made every sample of a batch share one millisecond (see movePointer).
        Uint32 lastMoveTimeMs = 0;
        // Displacement of the samples that arrived inside the same millisecond,
        // waiting to be folded into one measurement instead of being dropped.
        float pendingDx = 0.0f;
        float pendingDy = 0.0f;
        // When this touch last fired a flick. A finger may fire more than
        // once: the old one-shot latch burned it for the rest of the contact,
        // so a swipe that came a little early (or any accidental swipe during
        // a long hold) consumed the gesture and the real flick at the hold
        // tail was then ignored - the tail only reacted to lifting the finger
        // and swiping again.
        double lastFlickFireTimeSec = -1.0;
        // Swipe velocity in *screen pixels per second*, low-passed over the
        // per-event samples (touch panels report unevenly spaced jumps, and a
        // single-frame delta easily misses a fast flick). Up / right positive.
        float velUp = 0.0f;
        float velSide = 0.0f;
        // Largest smoothed speed seen during the gesture, and the total
        // distance travelled - a flick is judged from these at lift-off too,
        // because a short flick often ends before the next move event.
        float peakUp = 0.0f;
        float peakSide = 0.0f;
        float travelUp = 0.0f;
        float travelSide = 0.0f;
    };

    // ------------------------------------------------------------------
    // Flick / touch debug log (settings > 判定 > 触摸轨迹日志).
    //
    // A missed touch flick leaves nothing to inspect afterwards: the gesture
    // is a stream of raw SDL_FINGER* events, the thresholds live in
    // flickDirFrom() and the outcome is one enum. So while the switch is on
    // every raw sample, the measurement the classifier saw, the direction it
    // picked and the judgement that came out are appended to flick_debug.log
    // (flushed per line, so it can be tailed while playing), together with the
    // flick notes the swipe was aiming at when it cleared nothing.
    //
    // Off by default: a dense chart is thousands of lines per song.
    // ------------------------------------------------------------------
    struct FlickDebugLog
    {
        bool enabled = false;
        std::FILE* file = nullptr;

        void setEnabled(bool on)
        {
            if (on == enabled) {
                return;
            }
            enabled = on;
            if (file != nullptr) {
                std::fclose(file);
                file = nullptr;
            }
            if (!enabled) {
                return;
            }
            file = std::fopen("flick_debug.log", "w");
            if (file == nullptr) {
                platform::logf(platform::LogSystem, "[debug] cannot open flick_debug.log\n");
                return;
            }
            platform::logf(platform::LogSystem, "[debug] flick log -> %s\n", "flick_debug.log");
            write("=== flick debug log (touch samples in event order, all px / px-per-s) ===");
        }

        // printf-style. Goes to stdout as well (only visible in --screenshot
        // runs, where stdout is redirected into cppsekai.log).
        void write(const char* fmt, ...)
        {
            if (!enabled) {
                return;
            }
            char buffer[1024];
            va_list args;
            va_start(args, fmt);
            std::vsnprintf(buffer, sizeof(buffer), fmt, args);
            va_end(args);
            std::printf("%s\n", buffer);
            if (file != nullptr) {
                std::fprintf(file, "%s\n", buffer);
            }
        }

        void flush()
        {
            if (file != nullptr) {
                std::fflush(file);
            }
        }
    };

    FlickDebugLog gFlickLog;

    const char* flickDirName(game::FlickDir dir)
    {
        switch (dir) {
            case game::FlickUp: return "up";
            case game::FlickLeft: return "left";
            case game::FlickRight: return "right";
            default: return "none";
        }
    }

    const char* judgeName(game::Judge judge)
    {
        switch (judge) {
            case game::Judge::Perfect: return "perfect";
            case game::Judge::Great: return "great";
            case game::Judge::Good: return "good";
            case game::Judge::Bad: return "bad";
            case game::Judge::Miss: return "miss";
            default: return "none";
        }
    }

    // Sampling of a swipe. A touch panel reports NOTHING while the finger
    // holds still, so the first motion event of a hold-tail flick arrives
    // after a gap of hundreds of milliseconds. Dividing the displacement by
    // that gap measured a fraction of the real speed and the flick never
    // fired - which is exactly why the tail flick only registered after
    // *lifting* the finger and swiping with a fresh touch (a new touch starts
    // its own clock at SDL_FINGERDOWN). Clamp the sample period to a
    // plausible flick sample instead.
    constexpr double kFlickMaxSampleSec = 0.03;
    // A gap longer than this means the finger was parked: restart the velocity
    // filter so a stale speed is never blended into the new movement.
    constexpr double kFlickIdleGapSec = 0.05;
    // Shortest time between two flick fires from the same touch. One swipe may
    // clear consecutive flick notes, but it must not fire on every event.
    // Only a *successful* judgement re-arms it (see movePointer).
    constexpr double kFlickRefireSec = 0.06;
    // Below this speed (screen px/s, scaled by the window height) the finger
    // counts as parked, so its lane is remembered as the flick's origin lane.
    constexpr float kFlickRestSpeed = 250.0f;

    // A swipe that travelled this far in one direction *is* a flick, whatever
    // the measured speed says (in 1080p-relative pixels). This is the safety
    // net for everything the speed test can get wrong: a slow-reporting panel,
    // a sample batch that collapsed, or a deliberately gentle thumb swipe. For
    // scale, a tap never travels more than ~10px.
    //
    // The mouse gets a much longer one on purpose: it reaches 900 px/s without
    // trying, so it does not need the help, and a mouse player resting a button
    // while sliding to reposition would otherwise fire flicks by accident.
    constexpr float kFlickBigTravelTouch = 56.0f;
    constexpr float kFlickBigTravelMouse = 150.0f;

    // Flick direction from a swipe measured in screen px/s (up / right
    // positive) plus how far the gesture actually travelled in that direction.
    //
    // Two things matter here and both were wrong for touchscreens:
    //
    //  1. Neither axis may win on speed alone. The dominant *travel* decides,
    //     and a small margin goes to the horizontal axis: swiping a left/right
    //     note diagonally used to be classified "up" (the up test ran first and
    //     only needed up >= side*0.5), so the note never cleared and the whole
    //     gesture was consumed - the single biggest reason a touch flick felt
    //     impossible.
    //  2. A long swipe counts even when the measured speed is low. Touch panels
    //     report unevenly, and a batched/collapsed sample under-reports the
    //     speed by a factor of the batch size.
    //
    // `heightScale` (= window height / 1080) keeps the thresholds in the same
    // "feel" at every resolution.
    game::FlickDir flickDirFrom(float upSpeed, float sideSpeed, float travelUp, float travelSide, bool isTouch,
        float heightScale)
    {
        const float upThreshold = (isTouch ? 380.0f : 900.0f) * heightScale;
        const float sideThreshold = (isTouch ? 450.0f : 900.0f) * heightScale;
        const float minTravel = 12.0f * heightScale;
        const float bigTravel = (isTouch ? kFlickBigTravelTouch : kFlickBigTravelMouse) * heightScale;

        const float upTravel = travelUp;
        const float sideTravel = std::abs(travelSide);
        const bool upOk = travelUp > minTravel && (upSpeed > upThreshold || travelUp > bigTravel);
        const bool sideOk = sideTravel > minTravel && (std::abs(sideSpeed) > sideThreshold || sideTravel > bigTravel);
        if (!upOk && !sideOk) {
            return game::FlickNone;
        }
        // 0.85 rather than 0.5: a few degrees past 45 still counts as a side
        // flick, which is what a hand swiping toward a side arrow does.
        const bool sideWins = !upOk || (sideOk && sideTravel >= upTravel * 0.85f);
        if (sideWins) {
            return travelSide > 0.0f ? game::FlickRight : game::FlickLeft;
        }
        return game::FlickUp;
    }

    // Keyboard: 12 keys -> 12 lanes. Lane i (0..11) is the core's note lane i,
    // whose center sits at (i - 6) + 0.5 = i - 5.5 in lane coordinates.
    const SDL_Keycode kLaneKeys[12] = {
        SDLK_z, SDLK_s, SDLK_x, SDLK_d, SDLK_c, SDLK_v,
        SDLK_g, SDLK_b, SDLK_h, SDLK_n, SDLK_j, SDLK_m,
    };

    // 中二节奏手台（CHUNITHM 家用手台）这一整套（固定键位、AIR / 空键 Flick、
    // 设置里的开关、按键映射卡片里那一行）2026-12-09 起**从界面上下掉了**。
    //
    // 理由：没有实机，键位只到"固件源码 + 模拟按键"这一层（见
    // design-notes/chunithm-pad.md），摆出来等于让玩家当测试员。代码一个字没删：
    // 键位表、chuniPad / flickKey 两个存档字段、AIR 与空键的处理都还在，把下面
    // 这个常量改回 true 就原样长回来 —— 恢复时记得把 README 的两条「手台」FAQ、
    // design-notes/chunithm-pad.md §5 记的界面位置、以及那边文件头的「2026-12-09
    // 起 UI 隐藏」备注一起改回去。
    //
    // **隐藏 = 也停止生效**：下面两处按键处理都拿它做前置条件，所以老存档里
    // 已经打开的 chuniPad 不会继续偷偷改那 24 个轨道键 / 11 个 AIR 键的语义；
    // 值本身照旧留在 userdata.json 里，开关回来它才重新接管。
    constexpr bool kShowChuniPadUi = false;

    // 中二节奏手台（CHUNITHM 家用手台）的键盘 HID 固件，见
    // design-notes/chunithm-pad.md。两家常见固件（Sucareto 的 16 键、chu_pico /
    // UMIGURI 的 32 键）发的是同一套 UMIGURI 物理键位：
    //   上排  1 Q 2 W 3 E 4 R 5 T 6 Y 7 U 8 I
    //   下排  A Z S X D C F V G B H N J M K 9
    // PJSK 只有 12 条轨，所以取**中间 12 列**（第 3~14 列）。32 键固件的
    // 下排同列也映射到同一组轨：real 手台的上/下排本来就是同一个轨道的两个
    // 传感器，只映射上排会让"按下排"落到默认 12 键上、整体错一列。
    // 副作用：下排的 F/H 在演奏中变成轨道键（暂停之后 H 仍然是设置、F 仍然是
    // 全屏，因为那两条分支在 !paused 时才让位）。
    // 比的是 scancode 不是 keycode —— 固件发的是物理位置，中文输入法/键盘
    // 布局不该把这排键的 keysym 改掉。
    constexpr SDL_Scancode kChuniLaneKeys[12] = {
        SDL_SCANCODE_2, SDL_SCANCODE_W, SDL_SCANCODE_3, SDL_SCANCODE_E,
        SDL_SCANCODE_4, SDL_SCANCODE_R, SDL_SCANCODE_5, SDL_SCANCODE_T,
        SDL_SCANCODE_6, SDL_SCANCODE_Y, SDL_SCANCODE_7, SDL_SCANCODE_U,
    };
    constexpr SDL_Scancode kChuniLaneKeysLower[12] = {
        SDL_SCANCODE_S, SDL_SCANCODE_X, SDL_SCANCODE_D, SDL_SCANCODE_C,
        SDL_SCANCODE_F, SDL_SCANCODE_V, SDL_SCANCODE_G, SDL_SCANCODE_B,
        SDL_SCANCODE_H, SDL_SCANCODE_N, SDL_SCANCODE_J, SDL_SCANCODE_M,
    };

    // AIR 键 = 空键 Flick。两家固件的 AIR 键位不同（Sucareto: / . ' ; ] [，
    // chu_pico: 0 O L P , .），这里取并集 —— 这些键在两种固件里都不参与
    // 触摸板，按下就是"甩了一下"。同样按 scancode 认。
    constexpr SDL_Scancode kChuniFlickKeys[] = {
        SDL_SCANCODE_SLASH, SDL_SCANCODE_PERIOD, SDL_SCANCODE_APOSTROPHE,
        SDL_SCANCODE_SEMICOLON, SDL_SCANCODE_RIGHTBRACKET, SDL_SCANCODE_LEFTBRACKET,
        SDL_SCANCODE_0, SDL_SCANCODE_O, SDL_SCANCODE_L, SDL_SCANCODE_P, SDL_SCANCODE_COMMA,
    };

    int chuniLaneFromScancode(SDL_Scancode scancode)
    {
        for (int lane = 0; lane < 12; ++lane) {
            if (kChuniLaneKeys[lane] == scancode || kChuniLaneKeysLower[lane] == scancode) {
                return lane;
            }
        }
        return -1;
    }

    bool isChuniFlickScancode(SDL_Scancode scancode)
    {
        for (const SDL_Scancode key : kChuniFlickKeys) {
            if (key == scancode) {
                return true;
            }
        }
        return false;
    }

    float keyLanePos(int lane)
    {
        return static_cast<float>(lane) - 5.5f;
    }

    int laneIndexFromPos(float lanePos)
    {
        return std::clamp(static_cast<int>(std::lround(lanePos + 5.5f)), 0, 11);
    }

    // The playfield is a fake perspective: a lane coordinate x at height y is
    // drawn at world (x * y, y). y = 1 is the judge line, y -> 0 the horizon.
    constexpr int LANE_COUNT = 12;

    std::string readFile(const std::string& path)
    {
        // `path` is UTF-8 (see path_utf8.hpp); the stream has to be opened with
        // it decoded, not with the ANSI code page.
        std::ifstream file(path_utf8::toPath(path), std::ios::binary);
        std::ostringstream stream;
        stream << file.rdbuf();
        return stream.str();
    }

#ifdef _WIN32
    std::string wideToUtf8(const wchar_t* wide)
    {
        if (wide == nullptr || wide[0] == L'\0') {
            return {};
        }
        const int len = WideCharToMultiByte(CP_UTF8, 0, wide, -1, nullptr, 0, nullptr, nullptr);
        if (len <= 1) {
            return {};
        }
        std::string out(static_cast<size_t>(len - 1), '\0');
        WideCharToMultiByte(CP_UTF8, 0, wide, -1, out.data(), len, nullptr, nullptr);
        return out;
    }

    // Path of the picture Windows is showing as the desktop wallpaper, empty
    // when nothing usable is found. Sources in order of reliability:
    //   1. SPI_GETDESKWALLPAPER - the documented way, works for a static
    //      wallpaper (the usual case);
    //   2. the HKCU value behind it - survives the SPI call being blocked;
    //   3. %APPDATA%\Microsoft\Windows\Themes\TranscodedWallpaper - what
    //      Windows uses for slideshows / Spotlight (a JPEG with no extension;
    //      stb_image sniffs the content, so the missing extension is fine).
    std::string windowsWallpaperPath()
    {
        wchar_t buffer[MAX_PATH * 4] = {};
        if (SystemParametersInfoW(SPI_GETDESKWALLPAPER, static_cast<UINT>(std::size(buffer)), buffer, 0)
            && GetFileAttributesW(buffer) != INVALID_FILE_ATTRIBUTES) {
            return wideToUtf8(buffer);
        }
        DWORD size = sizeof(buffer);
        if (RegGetValueW(HKEY_CURRENT_USER, L"Control Panel\\Desktop", L"WallPaper", RRF_RT_REG_SZ, nullptr,
                buffer, &size) == ERROR_SUCCESS
            && GetFileAttributesW(buffer) != INVALID_FILE_ATTRIBUTES) {
            return wideToUtf8(buffer);
        }
        const char* appData = std::getenv("APPDATA");
        if (appData != nullptr) {
            const std::string candidate =
                std::string(appData) + "\\Microsoft\\Windows\\Themes\\TranscodedWallpaper";
            if (GetFileAttributesA(candidate.c_str()) != INVALID_FILE_ATTRIBUTES) {
                return candidate;
            }
        }
        return {};
    }

    // ImGui feeds the IME data sink on *every* frame a text field is active, and
    // the SDL2 backend answers each call with SDL_SetTextInputRect() - which on
    // Windows ends in ImmSetCompositionWindow. Re-setting an identical rectangle
    // 60 times a second makes the candidate window redraw, which shows up as a
    // flicker while typing. This wrapper only forwards an actual move; main()
    // installs it over the backend's own sink.
    void setImeRectOnChange(ImGuiContext*, ImGuiViewport*, ImGuiPlatformImeData* data)
    {
        if (!data->WantVisible) {
            return;
        }
        static float lastX = 0.0f;
        static float lastY = 0.0f;
        static float lastH = 0.0f;
        if (data->InputPos.x == lastX && data->InputPos.y == lastY && data->InputLineHeight == lastH) {
            return;
        }
        lastX = data->InputPos.x;
        lastY = data->InputPos.y;
        lastH = data->InputLineHeight;
        SDL_Rect rect{};
        rect.x = static_cast<int>(data->InputPos.x);
        rect.y = static_cast<int>(data->InputPos.y);
        rect.w = 1;
        rect.h = static_cast<int>(data->InputLineHeight);
        SDL_SetTextInputRect(&rect);
    }

    // Hides (or restores) the Windows touch visual feedback - the ripple /
    // circle the system draws around a touch contact - for OUR window only
    // (SetWindowFeedbackSetting, Win8+). Because it is a per-window setting,
    // closing the game restores the system behaviour automatically; there is
    // no global state to save or undo.
    void applyTouchFeedback(SDL_Window* window, bool hide)
    {
        SDL_SysWMinfo info{};
        SDL_VERSION(&info.version);
        if (!SDL_GetWindowWMInfo(window, &info) || info.subsystem != SDL_SYSWM_WINDOWS) {
            return;
        }
        using SetWindowFeedbackSettingFn = BOOL(WINAPI*)(HWND, UINT, DWORD, UINT32, const void*);
        const auto fn = reinterpret_cast<SetWindowFeedbackSettingFn>(reinterpret_cast<void*>(
            GetProcAddress(GetModuleHandleW(L"user32.dll"), "SetWindowFeedbackSetting")));
        if (fn == nullptr) {
            return; // pre-Win8 or stripped user32: feature simply stays on
        }
        const BOOL value = hide ? FALSE : TRUE;
        // 1 = FEEDBACK_TOUCH_CONTACTVISUALIZATION (the ripple),
        // 7 = FEEDBACK_TOUCH_TAP.
        fn(info.info.win.window, 1, 0, sizeof(BOOL), &value);
        fn(info.info.win.window, 7, 0, sizeof(BOOL), &value);
    }

    // 设置 > 演奏 > 开始游戏时切换到英文输入法.
    //
    // Asks the *active IME* for its alphanumeric mode rather than loading a
    // different keyboard layout: a player on 微软拼音 keeps their IME and their
    // layout, but the 12 lane keys stop disappearing into a pinyin composition
    // window. Nothing to undo when the run ends, and someone who was already on
    // an English layout sees no change at all. An English-only machine (no IME
    // attached to the window) is a plain no-op.
    //
    // Called from beginSessionClockAt, i.e. at every point a live actually
    // starts (song select, a room round, a retry) and nowhere else - the card
    // previews and the song list do not touch it.
    void switchImeToAscii(SDL_Window* window)
    {
        SDL_SysWMinfo info{};
        SDL_VERSION(&info.version);
        if (!SDL_GetWindowWMInfo(window, &info) || info.subsystem != SDL_SYSWM_WINDOWS) {
            return;
        }
        HWND hwnd = info.info.win.window;
        if (hwnd == nullptr) {
            return;
        }
        HIMC himc = ImmGetContext(hwnd);
        if (himc == nullptr) {
            return; // no IME on this window at all
        }
        ImmSetConversionStatus(himc, IME_CMODE_ALPHANUMERIC, 0);
        ImmReleaseContext(hwnd, himc);
    }

    // Text of every CppSekai window's title, minus the optional 多人游玩 label
    // ("CppSekai - <user>"). The class name is SDL2's own, which is what keeps a
    // text file called "CppSekai" open in Notepad out of the list.
    constexpr wchar_t kInstanceWindowClass[] = L"SDL_app";
    constexpr wchar_t kInstanceTitle[] = L"CppSekai";

    // 设置 > 系统 > 结束所有实例. Asks every window of this game on the desktop
    // to close, the way clicking its X would: one posted WM_CLOSE each, which
    // SDL turns into SDL_WINDOWEVENT_CLOSE -> the normal shutdown path, so every
    // instance saves its own profile on the way out. Nothing is killed here.
    int postCloseToAllInstances()
    {
        struct Finder
        {
            int count = 0;

            static BOOL CALLBACK proc(HWND hwnd, LPARAM param)
            {
                auto* self = reinterpret_cast<Finder*>(param);
                if (GetWindow(hwnd, GW_OWNER) != nullptr) {
                    return TRUE; // owned popups are not main windows
                }
                wchar_t className[64] = {};
                if (GetClassNameW(hwnd, className, 64) == 0
                    || std::wcscmp(className, kInstanceWindowClass) != 0) {
                    return TRUE;
                }
                wchar_t title[192] = {};
                if (GetWindowTextW(hwnd, title, 192) == 0) {
                    return TRUE;
                }
                const bool ours = std::wcscmp(title, kInstanceTitle) == 0
                    || std::wcsncmp(title, L"CppSekai - ", 11) == 0;
                if (!ours) {
                    return TRUE;
                }
                // 先发"强制退出"标记，再发 WM_CLOSE：收到的窗口据此跳过演奏中那张
                // "要退出吗"的确认卡（否则一次结束所有实例会在每个在演奏的窗口里各弹一张）。
                // PostMessage 是有序的，所以标记一定先被处理。
                PostMessageW(hwnd, cppsekaiForceQuitMessage(), 0, 0);
                PostMessageW(hwnd, WM_CLOSE, 0, 0);
                ++self->count;
                return TRUE;
            }
        };
        Finder finder;
        EnumWindows(&Finder::proc, reinterpret_cast<LPARAM>(&finder));
        return finder.count;
    }
#endif

    void printUsage()
    {        std::printf(
            "CppSekai - Project SEKAI style SUS chart player\n"
            "Usage: cppsekai [--sus <file.sus>] [--sonolus <chart>] [--bgm <audio>] [--charts <dir>]\n"
            "                [--offset <sec>] [--filler <sec>] [--auto] [--speed <1-12>]\n"
            "                [--se-volume <0-1>] [--lead-in <sec>] [--cover <image>]\n"
                "                [--screenshot <png>] [--screenshot-time <sec>]\n"
            "                [--title <text>] [--lyricist <text>] [--composer <text>]\n"
            "                [--arranger <text>] [--vocal <text>] [--difficulty <text>]\n"
            "                [--width <px>] [--height <px>] [--window <mode>] [--fps <n>]\n"
            "                [--judge-sheet] [--judge-frame <n>] [--test-hits]\n"
            "                [--show-pause-dialog] [--test-restart] [--restart-at <sec>]\n"
            "                [--result-preview] [--result-at <sec>] [--help]\n"
            "                [--confirm-flash [<sec>]] [--settings] [--settings-tab <n>]\n"
            "                [--profile] [--guess] [--singer-panel] [--select-filter] [--unit <0-7>] [--player <name[:org]>]\n"
            "                [--player-rank <n>] [--player-exp <0..1>] [--avatar <image>]\n\n"

            "No --sus: opens the song select screen (scans --charts, then charts/ next\n"
            "to the exe, then the charts/ of the parent folder).\n"
            "--sonolus <chart>: play a Sonolus chart directly - a Next-SEKAI/NextRUSH+\n"
            "          LevelData (.json/.json.gz/.nsld), a .scp/.nxsp/.oskp package, or\n"
            "          an OpenSekai package folder (manifest.json + score.json). Same\n"
            "          as dropping one into the window. Lossy conversion notes: see\n"
            "          SONOLUS-COMPAT.md.\n"
            "--filler: seconds of silence at the head of the BGM (auto-detected when\n"
            "          omitted). --offset: manual fine tune in seconds.\n"
            "--auto: autoplay preview for this run only (the saved setting is not\n"
            "        changed). --screenshot: headless frame dump, then exit.\n"
            "--window: borderless (default) | windowed | fullscreen. --width/--height:\n"
            "          window size (default 1280x720).\n"
            "--render-size <w>x<h>: fixed render mode - draw at this size and scale it\n"
            "                into the window (letterbox). Same as the 渲染模式 setting.\n"
            "--activate-profile <id>: multi-user check - switch the active profile.\n"
            "--fake-pad <button>: hold an Xbox button for half a second at boot\n"
            "                (A/B/X/Y/LB/RB/START/BACK) so the controller bindings can\n"
            "                be checked without a device.\n"
            "--instance <single|multi>: single = refuse to start twice (bring the\n"
            "                running window forward instead), multi = every extra\n"
            "                copy logs in as a different user. Same as 设置 -> 系统.\n"
            "--party [--party-name <name>]: force 多人游玩 on for this run and join\n"
            "                the shared room (multiple copies on one machine; the\n"
            "                first window is the host and owns the song list, the\n"
            "                host alone plays the BGM). Same as 设置 -> 系统 ->\n"
            "                多人游玩.\n"
            "--no-party: force 多人游玩 off for this run (plain single window),\n"
            "                whatever the profile says.\n"
            "--chartdl-test [<sec>]: debug - press the empty song list's\n"
            "                下载谱面 button from the log (a posted click cannot\n"
            "                reach that screen), so the chartdl launch and the\n"
            "                re-scan on its exit can be checked headlessly.\n"
            "--story-test [<id>] / --story-step <n>: debug - play the tutorial\n"
            "                (assets/story/scripts/tutorial.json) from step n, 0-based.\n"
            "--party-auto [<difficulty 0-6>]: drive a room round without touching\n"
            "                the window: the host presses 确定 on whatever chart the\n"
            "                list is sitting on, a member picks that difficulty in\n"
            "                the phone panel and presses 确定.\n"
            "--ui-scale <n>: zoom the song-select and result screens (1.0 = fit the\n"
            "                window, saved in userdata.json). The play screen is not\n"
            "                affected. Useful for high-DPI displays.\n"
            "--fps: cap the frame rate in addition to vsync (0 = vsync only). Lower\n"
            "       values (e.g. 30/60) reduce GPU/CPU load and power draw.\n"
            "Keyboard: Z S X D C V G B H N J M = 12 lanes\n"
            "          SPACE = pause, F = fullscreen, H = debug panel, ESC = back/quit\n"
            "--test-hits: fire the hit effects for upcoming notes without input (debug).\n"
            "--flick-as-tap: judge flick notes as taps for this run only (debug; the\n"
            "               saved 判定 > Flick 视作 Tap setting is not changed).\n"
            "--judge-frame <n>: freeze the judge text on animation frame n (debug).\n"
            "--result-preview: jump straight to the result screen at boot (debug; uses\n"
            "                  the reference screenshot's numbers for pixel checks).\n"
            "--result-at <sec>: show the result screen once the chart reaches <sec>.\n"
            "--confirm-flash [<sec>]: play the 确定 white burst in the song list (debug;\n"
            "                        no song is loaded).\n"
            "--settings [--settings-tab <0-6>]: open the settings card at boot on the\n"
            "          given page (0 演奏 / 1 画面 / 2 外观 / 3 判定 / 4 系统 / 5 账户 /\n"
            "          6 关于).\n"
            "--select-filter: open the song-select 筛选 card (the header funnel).\n"
            "--select-menu: open the song-select right-hand menu drawer (the header\n"
            "          hamburger / MenuDialog) at boot.\n"
            "--lang <zh-CN|ja-JP>: language of the select screen's baked-text\n"
            "          assets (tab logos / 楽曲Lv. plate); default zh-CN.\n"
            "--unit <0-7>: preselect a 团体 tab (0 all / 1 VS / 2 L/N / 3 MMJ / 4 VBS /\n"
            "          5 WxS / 6 25ji / 7 other) for the song list.\n"
            "--profile: open the player profile card (the level chip's card) at boot.\n"
            "--guess: open the 猜歌 alias quiz (the header button's card) at boot.\n"
            "--singer-panel: open the 切换歌手 vocal-version panel (the phone panel's\n"
            "          singer button) at boot. Only shows versions for a song that has a\n"
            "          vocal table, so combine with --select-id.\n"
            "--flick-log: write flick_debug.log ([traj] every raw finger event,\n"
            "          [touch] every sample the classifier saw, [flick] the judgement it\n"
            "          produced; same switch as settings > 判定 > 触摸轨迹日志).\n"
            "--player <name[:org]> / --player-rank <n> / --player-exp <0..1>: seed the\n"
            "          local account for headless checks (--player-exp = how far into the\n"
            "          current rank, i.e. the level chip's green progress bar); memory\n"
            "          only, userdata.json is not touched.\n"
            "--avatar <image>: show this local image as the account's avatar for this\n"
            "          run (headless check; the file is not copied into the profile).\n"
            "Mouse   : left/right button = tap a lane (hold = long note),\n"
            "          drag up/left/right = flick (direction must match the\n"
            "          note arrow; see the strict-Flick setting). Right button\n"
            "          gives a second pointer.\n"
            "          Clicks on the HUD / panels never count as a hit.\n"
            "Touch   : multi-touch lanes, swipe up for flicks\n"
            "Song list: wheel / drag to scroll, tap a row to pick it (the row in\n"
            "          the middle is the selection), double click / tap to play,\n"
            "          arrows + Enter, F5 = rescan charts/.\n"
            "Logs    : to the console that launched the exe, otherwise cppsekai.log\n"
            "          next to the working directory (--screenshot always logs to\n"
            "          cppsekai.log). See CLI.md for the full manual.\n");
    }

    // Trigger the SE matching a hit event kind + critical flag.
    platform::AudioEngine::SeKind seForKind(float kind, bool critical)
    {
        using platform::AudioEngine;
        const int k = static_cast<int>(kind);
        if (critical) {
            switch (k) {
                case 2: return AudioEngine::SeFlickCritical;
                case 3: return AudioEngine::SeTraceCritical;
                case 4: return AudioEngine::SeTickCritical;
                default: return AudioEngine::SeCriticalTap;
            }
        }
        switch (k) {
            case 2: return AudioEngine::SeFlick;
            case 3: return AudioEngine::SeTrace;
            case 4: return AudioEngine::SeTick;
            default: return AudioEngine::SePerfect;
        }
    }

    // Per-kind SE gain, following the upstream overlay player: a tap plays at
    // 0.75, a flick at 0.80, a trace (竹节) at 0.82 and a hold tick at 0.92.
    // pjsk does not hit everything at the same level - the sustain sounds sit
    // lower so a dense chart does not turn into a wall of clicks.
    float seGainForKind(float kind)
    {
        switch (static_cast<int>(kind)) {
            case 2: return 0.80f; // flick
            case 3: return 0.82f; // trace / friction
            case 4: return 0.92f; // hold tick
            default: return 0.75f; // tap / critical tap
        }
    }

    void playHitSe(platform::AudioEngine& audio, const game::JudgementEngine& judgement, float seVolume)
    {
        const auto& stats = judgement.stats();
        if (stats.lastJudge == game::Judge::None) {
            return;
        }
        const bool quieter = stats.lastJudge == game::Judge::Good || stats.lastJudge == game::Judge::Bad;
        audio.playSe(seForKind(stats.lastHitKind, stats.lastJudgeCritical),
            seVolume * seGainForKind(stats.lastHitKind) * (quieter ? 0.5f : 1.0f));
    }

    enum class AppState
    {
        Select,
        Play,
        Result,
    };

    // Snapshot handed to the result screen when a chart ends. Filled from the
    // judgement stats + the record that was stored for this chart.
    game::ResultData buildResultData(const game::IntroInfo& intro, const game::ChartEntry& entry,
        const game::JudgementStats& stats, double previousBest, float chartRating,
        const game::AccountData& account, int expGain, int rankUps)
    {
        game::ResultData data;
        data.title = !intro.title.empty() ? intro.title : entry.title;
        if (data.title.empty()) {
            data.title = entry.displayName;
        }
        data.difficulty = !entry.difficulty.empty() ? entry.difficulty : intro.difficulty;
        data.level = entry.level;
        if (data.level.empty() && entry.musicId > 0) {
            const int level = game::musicLevel(entry.musicId, data.difficulty);
            if (level > 0) {
                data.level = std::to_string(level);
            }
        }
        data.score = stats.score;
        data.highScore = previousBest;
        data.newRecord = stats.score > previousBest + 0.5;
        data.perfect = stats.perfect;
        data.great = stats.great;
        data.good = stats.good;
        data.bad = stats.bad;
        data.miss = stats.miss;
        data.maxCombo = stats.maxCombo;
        data.chartRating = chartRating;
        // Result-page state (see ResultData): same rule the score record uses -
        // CLEAR means the bar was still above zero - but computed here so the
        // preview paths (--result-preview, --auto) show the same badge a real
        // run would instead of always claiming a clearance.
        data.failed = stats.life <= 0.0f;
        data.fullCombo = !data.failed && stats.miss == 0;
        data.allPerfect = data.fullCombo && stats.great == 0 && stats.good == 0 && stats.bad == 0;
        // Player rank: read *after* addPlayerExp(), so the chip already shows
        // the rank this score earned.
        data.playerRank = account.rank;
        data.playerExp = account.exp;
        data.playerExpNeed = game::expToNextRank(account.rank);
        data.expGain = expGain;
        data.rankUps = rankUps;
        return data;
    }

    // Opening card metadata. SUS has no lyricist/composer fields, so they can
    // be supplied on the command line (same flags as the upstream preview
    // player). Shared by every session started in this run.
    game::IntroMetadata gCardMetadata;

    // One loaded chart: everything the play loop needs to draw + judge it.
    struct Session
    {
        bool active = false;
        game::ChartEntry entry;
        game::IntroInfo intro;
        double waveOffsetSec = 0.0;
        Uint64 startCounter = 0;
        bool scoreRecorded = false; // set once the song is played to the end
    };

    // CppSekai: how many of the judgement engine's hit event indices have
    // already been published to the chart core (markNoteHit). Reset per session.
    std::size_t s_hitPublishCursor = 0;

    // Debug (--dump-events <n>): print the first n packed HitEvents after a
    // chart loads. Declared here because startSession (below) reads it.
    int dumpEvents = 0;
    int selectVocal = -1;         // --select-vocal <n>: preselect a vocal version
    std::string dumpStageBgPath;  // --dump-stage-bg <png>: write the generated plate
    double testVocalSwitchSec = -1.0; // --test-vocal-switch <sec>: flip the version once
    bool testVocalSwitchDone = false;

    // `allowMusic = false` is the 多人游玩 member path: the chart, the cover and
    // the stage plate all load as usual, but the BGM stays out of this window -
    // one machine with two copies of the same track playing a few milliseconds
    // apart sounds like an echo, so the host is the only one that plays it.
    bool startSession(Session& session, const game::ChartEntry& entry, platform::Renderer& renderer,
        platform::AudioEngine& audio, game::JudgementEngine& judgement, float noteSpeed,
        std::string& error, bool allowMusic = true)
    {
        audio.stopMusic();
        audio.stopResultBgm();
        judgement.reset();
        s_hitPublishCursor = 0;
        core_api::clearHitNotes();

        // Sonolus 导入的谱面（SONOLUS-COMPAT.md）：LevelData 在导入时已经转成
        // SUS 文本，OpenSekai 曲包则把 score.json 直接交给核心解析
        // （core/native/src/custom_score_json.h）。两条路都不碰磁盘上的 .sus，
        // 后面的流程完全一样。
        std::string susText;
        std::string scoreJson;
        // Sonolus `hideNotes` 的暗转区间（tick 对）。核心里"藏音符"是纯视觉的
        // 宿主侧开关，必须在 load 之后、第一帧之前喂进去。
        std::vector<std::pair<int, int>> hiddenNoteWindows;
        if (entry.sonolus) {
            platform::sonolus::Chart imported;
            std::string importError;
            if (!platform::sonolus::read(entry.susPath, imported, importError)) {
                error = "Sonolus import failed: " + importError + " (" + entry.susPath + ")";
                return false;
            }
            susText = imported.susText;
            scoreJson = imported.scoreJson;
            hiddenNoteWindows = imported.hiddenTickWindows;
            platform::logf(platform::LogPlay, "[sonolus] %s: %s\n", entry.susPath.c_str(),
                platform::sonolus::summary(imported).c_str());
            std::fflush(stdout);
        } else {
            susText = readFile(entry.susPath);
            if (susText.empty()) {
                error = "cannot read chart: " + entry.susPath;
                return false;
            }
        }

        double waveOffset = 0.0;
        bool loaded = false;
        if (!scoreJson.empty()) {
            loaded = core_api::loadCustomScoreJsonTextPrecise(scoreJson.c_str(), 0.0);
            if (!loaded) {
                error = std::string("score.json parse failed: ") + core_api::getLastError();
            }
        } else {
            waveOffset = core_api::readWaveOffset(susText);
            loaded = core_api::loadSusTextPrecise(susText.c_str(), waveOffset * 1000.0);
            if (!loaded) {
                error = std::string("SUS parse failed: ") + core_api::getLastError();
            }
        }
        if (!loaded) {
            return false;
        }
        // Sonolus `hideNotes`：这一段里音符不画（判定照常）。载入谱面时核心已经
        // 把它自己那份窗口清空了，所以这里无条件写一遍 —— 普通 SUS 传空表即可。
        core_api::setHiddenNoteWindows(hiddenNoteWindows);
        core_api::setPreviewConfig(0, 1, 1, 1, 0, 0, noteSpeed, 1.0f, 0.6f, 0.0f, 1.0f, 0.85f);

        const float* events = core_api::getHitEventBuffer();
        const int count = core_api::getHitEventCount();
        // A file that parses without complaint but yields no notes is the most
        // confusing failure this program has: the stage loads, the lead-in runs,
        // the combo counter sits at 0 and nothing ever falls. From the player's
        // side that is indistinguishable from "I pressed the wrong thing", and it
        // is what every non-SUS file does - a PNG sitting next to the chart, a
        // truncated download, a stray binary. Confirm with `--dump-events 1`,
        // which prints this count.
        if (count == 0) {
            error = "chart has no notes (corrupt, or not a SUS file): " + entry.susPath;
            return false;
        }
        judgement.load(events, count);

        // Debug (--dump-events <n>): print the first n packed HitEvents. Each
        // event is 7 floats: time, center, width, kind, flags, endTime,
        // volume. kind 0 tap / 1 critical / 2 flick / 3 trace / 4 hold tick /
        // 5 hold marker (endTime valid). Invaluable when a chart "looks\n        // wrong": it separates what the parser produced from what the
        // renderer did with it.
        if (dumpEvents > 0) {
            platform::logf(platform::LogSystem, "[events] %d total, first %d:\n", count, std::min(dumpEvents, count));
            for (int i = 0; i < count && i < dumpEvents; ++i) {
                const float* e = events + static_cast<size_t>(i) * 7;
                std::printf("  #%-4d t=%.3f center=%.3f w=%.2f kind=%d flags=%d end=%.3f vol=%.2f\n", i,
                    static_cast<double>(e[0]), static_cast<double>(e[1]), static_cast<double>(e[2]),
                    static_cast<int>(std::lround(e[3])), static_cast<int>(std::lround(e[4])),
                    static_cast<double>(e[5]), static_cast<double>(e[6]));
            }
            std::fflush(stdout);
        }
        // Chart level drives the score formula's levelFactor (upstream
        // hard-codes RATING = 26; the official level table is used here).
        int chartLevel = game::musicLevel(entry.musicId, entry.difficulty);
        if (chartLevel <= 0) {
            chartLevel = std::atoi(entry.level.c_str());
        }
        judgement.setChartRating(chartLevel > 0 ? static_cast<float>(chartLevel) : 26.0f);

        if (allowMusic && !entry.bgmPath.empty()) {
            // Logged because the file now depends on the vocal version picked in
            // the song select (charts\se_0374_01.mp3 vs an_0374_02.mp3 ...).
            platform::logf(platform::LogAudio, "[audio] bgm: %s\n", entry.bgmPath.c_str());
            std::fflush(stdout);
            audio.loadMusic(entry.bgmPath, error);
        } else if (!allowMusic) {
            // 多人游玩 member: no BGM here (the host is playing it), so this
            // window's chart clock comes from the wall clock instead - aimed at
            // the start instant the host published.
            platform::logf(platform::LogAudio, "[audio] bgm muted (multiplayer member; the host plays it)\n");
            std::fflush(stdout);
        }
        // Official pjsk audio starts with fillerSec seconds of silence; chart
        // tick 0 is right after it. Sidecar > auto-detect > 0. The SUS
        // #WAVEOFFSET (positive = audio plays later) is added on top.
        double startPos = entry.audioStartSec;
        if (allowMusic && startPos <= 0.0 && !entry.bgmPath.empty()) {
            startPos = platform::AudioEngine::detectLeadingSilence(entry.bgmPath);
            if (startPos > 0.0) {
                platform::logf(platform::LogAudio, "[audio] detected %.2fs of leading silence\n", startPos);
            }
        }
        if (gFillerSec >= 0.0) {
            startPos = gFillerSec;
        }
        audio.setMusicStartPos(startPos + waveOffset);
        audio.setUserOffset(gUserOffsetSec);
        platform::logf(platform::LogAudio, "[audio] music starts at %.2fs (chart 0), user offset %+.3fs\n",
            audio.musicStartPos(), audio.userOffset());

        renderer.loadCover(entry.coverPath, error);
        game::IntroMetadata metadata = gCardMetadata;
        metadata.susPath = entry.susPath;
        if (metadata.title.empty()) {
            metadata.title = core_api::getMetadataTitle() != nullptr ? core_api::getMetadataTitle() : "";
        }
        if (metadata.composer.empty()) {
            metadata.composer = entry.composer;
        }
        if (metadata.composer.empty()) {
            metadata.composer = core_api::getMetadataArtist() != nullptr ? core_api::getMetadataArtist() : "";
        }
        if (metadata.arranger.empty()) {
            metadata.arranger = entry.arranger;
        }
        if (metadata.arranger.empty()) {
            metadata.arranger = core_api::getMetadataDesigner() != nullptr ? core_api::getMetadataDesigner() : "";
        }
        if (metadata.lyricist.empty()) {
            metadata.lyricist = entry.lyricist;
        }
        if (metadata.vocal.empty()) {
            metadata.vocal = entry.vocal;
        }
        if (metadata.difficulty.empty()) {
            metadata.difficulty = entry.difficulty;
        }
        session.intro = game::buildIntroInfo(metadata, renderer.cover() != nullptr);
        // unipjsk charts ship without #TITLE; fall back to the file name.
        if (session.intro.title.empty() || session.intro.title == "Unknown Title") {
            session.intro.title = entry.title.empty() ? entry.displayName : entry.title;
        }
        session.entry = entry;
        session.waveOffsetSec = waveOffset;
        session.active = true;
        session.scoreRecorded = false;

        for (int i = 0; i < count && i < 8; ++i) {
            const int off = i * 7;
            std::printf("hitEvent[%d] t=%.3f center=%.2f width=%.2f kind=%.0f end=%.3f\n",
                i, events[off + 0], events[off + 1], events[off + 2], events[off + 3], events[off + 5]);
        }
        std::fflush(stdout);
        return true;
    }
} // namespace

#ifdef _WIN32
// ---------------------------------------------------------------------------
// Crash diagnostics. This is a Windows-subsystem binary, so a fault leaves
// nothing behind: no console output, only the numbers in the Windows dialog
// ("异常偏移: 00000000001d7812"). This writes that same offset, the state that was
// live, and a backtrace to cppsekai-crash.log next to the exe.
//
// Those offsets are RVAs (address minus module base). Note that this toolchain
// gives us no way to turn an RVA back into a name: zig's lld emits no COFF
// symbol table (with or without -s / -g), rejects -Wl,-Map and swallows
// --export-all-symbols, and -g produces no .debug$ sections either. So what is
// left is .workbuddy/tools/pe_rva_dump.py - dump the bytes at the RVA and read
// the instruction (that is how the 2026-09-25 0xC000001D turned out to be an
// AVX-VNNI `C4 E2 59 52` = vpdpwssd at rva 0x2113A1) - plus the last [boot]
// line of cppsekai.log, which says which startup stage was live.
//
// This runs on a broken stack, so it stays tiny: no C++ strings, no allocation,
// plain stdio. The globals below are the only module-level mutable state the
// crash handler touches, written once a frame so the log says what was going on.
// (gStdioRedirected, further down, is the other one - it is set once at startup.)
// ---------------------------------------------------------------------------
volatile long gCrashState = -1;
volatile long gCrashGlassMode = -1;
volatile long gCrashFrameless = -1;
volatile unsigned long long gCrashFrameCount = 0;

void logCrashAddress(FILE* out, const char* tag, const void* address)
{
    HMODULE module = nullptr;
    unsigned long long rva = 0;
    char modulePath[MAX_PATH] = "?";
    const char* base = modulePath;
    if (address != nullptr && GetModuleHandleExA(
            GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
            static_cast<LPCSTR>(address), &module)) {
        if (GetModuleFileNameA(module, modulePath, MAX_PATH) != 0) {
            for (const char* p = modulePath; *p != '\0'; ++p) {
                if (*p == '\\' || *p == '/') {
                    base = p + 1;
                }
            }
        }
        rva = reinterpret_cast<unsigned long long>(address)
            - reinterpret_cast<unsigned long long>(module);
    }
    std::fprintf(out, "  %-8s %s+0x%llX  (rva 0x%llX)\n", tag, base, rva, rva);
}

LONG WINAPI cppsekaiCrashFilter(EXCEPTION_POINTERS* info)
{
    const unsigned long code = (info != nullptr && info->ExceptionRecord != nullptr)
        ? info->ExceptionRecord->ExceptionCode : 0;
    const void* where = (info != nullptr && info->ExceptionRecord != nullptr)
        ? info->ExceptionRecord->ExceptionAddress : nullptr;
    if (FILE* out = std::fopen("cppsekai-crash.log", "a")) {
        std::fprintf(out, "--- crash: exception 0x%08lX\n", code);
        std::fprintf(out, "  state=%ld glassMode=%ld frameless=%ld frames=%llu\n",
            gCrashState, gCrashGlassMode, gCrashFrameless, gCrashFrameCount);
        logCrashAddress(out, "fault", where);
        void* frames[32] = {};
        unsigned short count = 0;
        using CaptureFn =
            unsigned short(__stdcall*)(unsigned long, void**, unsigned long, unsigned long*);
        if (HMODULE kernel = GetModuleHandleA("kernel32.dll")) {
            if (auto capture = reinterpret_cast<CaptureFn>(
                    reinterpret_cast<void*>(GetProcAddress(kernel, "RtlCaptureStackBackTrace")));
                capture != nullptr) {
                count = capture(0, frames, 32, nullptr);
            }
        }
        for (unsigned short i = 0; i < count; ++i) {
            logCrashAddress(out, "bt", frames[i]);
        }
        std::fprintf(out, "--- end\n");
        std::fclose(out);
    }
    // Terminate right away: the Windows dialog would only repeat what is now in
    // the file.
    return EXCEPTION_EXECUTE_HANDLER;
}
#endif

// Is this a system where "Aero glass" means anything? Only Windows Vista and 7
// ever blurred the desktop behind a window; Windows 8 dropped Aero, and 10/11
// replaced the effect with Mica / Acrylic - a different API, not implemented
// here. The background entry is hidden elsewhere instead of being offered and
// then doing nothing (see the settings card).
//
// RtlGetVersion rather than GetVersionEx: without a manifest, Windows 8.1+
// report 6.2 to the documented call, so on 10/11 it would answer "Windows 8" and
// the check would come out wrong.
bool aeroGlassAvailable()
{
#ifdef _WIN32
    // CPSEKAI_FORCE_GLASS=1: pretend the system has Aero, so the glass path
    // (window transparency, select-screen bg_common overlay, the settings entry)
    // can be exercised on a Windows 10/11 machine. The real glass effect is
    // Win7-only, but everything *we* draw for it is not, and a screenshot is the
    // only way to see it headless.
    if (std::getenv("CPSEKAI_FORCE_GLASS") != nullptr) {
        return true;
    }
    struct OsVersionInfo
    {
        unsigned long size;
        unsigned long major;
        unsigned long minor;
        unsigned long build;
        unsigned long platform;
        wchar_t csd[128];
    };
    using RtlGetVersionFn = long(__stdcall*)(OsVersionInfo*);
    OsVersionInfo info{};
    info.size = sizeof(info);
    HMODULE ntdll = GetModuleHandleA("ntdll.dll");
    if (ntdll == nullptr) {
        return false;
    }
    auto get = reinterpret_cast<RtlGetVersionFn>(
        reinterpret_cast<void*>(GetProcAddress(ntdll, "RtlGetVersion")));
    if (get == nullptr || get(&info) != 0) {
        return false;
    }
    return info.major == 6 && info.minor <= 1; // 6.0 = Vista, 6.1 = 7
#else
    return false;
#endif
}

// Aero 玻璃还有第二个前提：**DWM 合成得是开着的**。
//
// 上面那个检查只回答"这个系统有没有毛玻璃这个效果"，不回答"它现在跑不跑"。
// Win7 切到「Windows 7 基础 / 经典」主题、组策略关掉 Aero、或者某些虚拟机/远程
// 桌面里，DWM 合成是关的 —— 这时候把边距设成 -1 的窗口交给 GDI 画：**alpha 通道
// 被直接忽略**，GL 里清成透明的地方显示成不透明的纯黑。这就是"Aero 玻璃变成纯黑"
// 的真身（选曲界面玻璃模式下什么都不画，所以整屏就是黑的）。
// 结果必须是**回退到壁纸并写一行日志**，而不是留给玩家一块黑板。
bool aeroCompositionOn()
{
#ifdef _WIN32
    using DwmIsCompositionEnabledFn = long(__stdcall*)(int*);
    HMODULE dwm = LoadLibraryA("dwmapi.dll");
    if (dwm == nullptr) {
        return false;
    }
    auto query = reinterpret_cast<DwmIsCompositionEnabledFn>(
        reinterpret_cast<void*>(GetProcAddress(dwm, "DwmIsCompositionEnabled")));
    int enabled = 0;
    const long hr = query != nullptr ? query(&enabled) : -1;
    FreeLibrary(dwm);
    return hr == 0 && enabled != 0;
#else
    return false;
#endif
}

// Shrinks a *window* size until it fits on the primary display, in SDL
// coordinates - which are DPI scaled points, so on a 4K panel at 300% the whole
// desktop is only 1280x720 ("能调的上限居然超过了我的电脑分辨率上限"). A window
// bigger than that cannot be read or moved in one piece, and the size can come
// from a profile written on a bigger machine.
//
// Only a window that exceeds the display is touched: a window the size of the
// screen (1920x1080 windowed on a 1080p desktop, the documented headless setup)
// is left exactly as it is. When it does have to shrink, `margin` keeps the
// title bar on screen. `usableArea` limits to the area the taskbar leaves free,
// which is what the fullscreen splash needs; a normal window is only bounded by
// the screen itself. Returns true when the size changed.
bool fitWindowToDesktop(int& w, int& h, int margin, bool usableArea)
{
    SDL_Rect limit{};
    const bool queried = usableArea
        ? (SDL_GetDisplayUsableBounds(0, &limit) == 0 && limit.w > 0 && limit.h > 0)
        : (SDL_GetDisplayBounds(0, &limit) == 0 && limit.w > 0 && limit.h > 0);
    if (!queried) {
        return false;
    }
    if (w <= limit.w && h <= limit.h) {
        return false;
    }
    const int fitW = std::max(320, limit.w - margin);
    const int fitH = std::max(240, limit.h - margin);
    platform::logf(platform::LogSystem, "[window] %dx%d does not fit the %dx%d desktop, using %dx%d\n", w, h, limit.w,
        limit.h, std::min(w, fitW), std::min(h, fitH));
    std::fflush(stdout);
    w = std::min(w, fitW);
    h = std::min(h, fitH);
    return true;
}

// ---------------------------------------------------------------------------
// Log redirection (2026-10-10 fix).
//
// A double-clicked run has no console, so stdout *and* stderr have to end up in
// cppsekai.log - and the obvious way to do that, two freopen() calls, is wrong
// twice over. Each call creates its own FILE with its own file position, so the
// two writers overwrite each other byte by byte instead of appending in order.
// That is what mangled the log we were sent: the head of
// `[dpi] scaling on (per-monitor v2, SDL uses DPI scaled points)` was gone and
// only ` uses DPI scaled points)` survived, because a longer stderr warning had
// been written across it. (The --screenshot block below then made it worse by
// opening the same file a second time with "w", truncating everything the first
// redirect had already written.)
//
// So: one open, and stderr shares stdout's descriptor via _dup2 - after that
// both streams advance the same file position, and the file reads in print
// order.
// ---------------------------------------------------------------------------
bool gStdioRedirected = false; // set by redirectStdioToLog, read by the --screenshot block

bool redirectStdioToLog(const char* path)
{
    if (std::freopen(path, "w", stdout) == nullptr) {
        return false;
    }
#ifdef _WIN32
    if (_dup2(_fileno(stdout), _fileno(stderr)) == -1) {
        std::freopen(path, "a", stderr); // fall back rather than lose stderr
    }
#else
    std::freopen(path, "a", stderr);
#endif
    setvbuf(stdout, nullptr, _IONBF, 0);
    setvbuf(stderr, nullptr, _IONBF, 0);
    gStdioRedirected = true;
    return true;
}

// ---------------------------------------------------------------------------
// OpenGL capability gate (2026-10-10).
//
// The renderer, the shaders ("#version 330 core") and the ImGui GL3 backend all
// need OpenGL 3.3 core. On a machine with no 3D driver - Microsoft Basic
// Display Adapter, an RDP session, a VM without 3D, an old Intel driver -
// SDL_GL_CreateContext can still succeed and hand back a *usable* GL 1.1
// software context (the GDI generic implementation). That is exactly the report
// we got:
//
//     Failed to initialize OpenGL loader!     <- imgui's loader, GL version < 2.0
//     --- crash: exception 0xC0000005         <- ImGui_ImplOpenGL3_NewFrame
//       fault cppsekai.exe+0xDA3E7            <- bd == NULL, then bd->ShaderHandle
//
// So the old guard (only a NULL context check) never fired, the loader failure
// was never checked, and the process died on a null pointer without the window
// ever being drawn. Now the context is asked what it is, the answer goes in the
// log, and anything below 3.3 gets refused politely - with a message box,
// because a double-clicked Windows-subsystem program has nowhere else to say it.
// ---------------------------------------------------------------------------
void queryGlVersion(int& major, int& minor)
{
    major = 0;
    minor = 0;
    // GL_MAJOR_VERSION / GL_MINOR_VERSION (GL 3.0) are not in MinGW's 1.1 gl.h,
    // so they are spelled out. On a pre-3.0 context both queries fail and leave
    // the values at 0 - then "1.1.0" from GL_VERSION is what we parse instead.
    glGetIntegerv(0x821B /* GL_MAJOR_VERSION */, &major);
    glGetIntegerv(0x821C /* GL_MINOR_VERSION */, &minor);
    if (major == 0 && minor == 0) {
        if (const char* version = reinterpret_cast<const char*>(glGetString(GL_VERSION))) {
            std::sscanf(version, "%d.%d", &major, &minor);
        }
    }
}

// "We are not starting, and here is why." The two places reachable without a
// console: the log, and a native box. `headless` is for --screenshot runs - they
// have nobody to click OK, and a modal box would just hang the check.
void reportGlRefusal(SDL_Window* window, const std::string& text, bool headless)
{
    std::fprintf(stderr, "%s\n", text.c_str());
    std::fflush(stderr);
    if (headless) {
        return;
    }
#ifdef _WIN32
    HWND owner = nullptr;
    SDL_SysWMinfo wmi;
    SDL_VERSION(&wmi.version);
    if (window != nullptr && SDL_GetWindowWMInfo(window, &wmi)
        && wmi.subsystem == SDL_SYSWM_WINDOWS) {
        owner = wmi.info.win.window;
    }
    MessageBoxW(owner, path_utf8::widen(text).c_str(), L"CppSekai", MB_OK | MB_ICONERROR);
#else
    (void)window;
#endif
}

int main(int argc, char** argv)
{
#ifdef _WIN32
    // See above: log a crash to cppsekai-crash.log instead of dying silently.
    SetUnhandledExceptionFilter(cppsekaiCrashFilter);
    // The binary is linked as a Windows-subsystem app, so double-clicking it
    // does not spawn a console window. A terminal that launched us (cmd /
    // PowerShell) may have handed down its standard handles; when it did not,
    // grab that console so the log lines (and --help) still show up there. With
    // neither - a plain double click - everything goes to cppsekai.log so the
    // run leaves something readable behind.
    {
        const HANDLE outHandle = GetStdHandle(STD_OUTPUT_HANDLE);
        const bool haveStdout = outHandle != nullptr && outHandle != INVALID_HANDLE_VALUE;
        const bool attached = AttachConsole(ATTACH_PARENT_PROCESS) != 0;
        if (!haveStdout) {
            if (attached) {
                std::freopen("CONOUT$", "w", stdout);
                std::freopen("CONOUT$", "w", stderr);
            } else {
                // One open for both streams - see redirectStdioToLog above for
                // why two freopen() calls corrupt the file.
                redirectStdioToLog("cppsekai.log");
            }
        }
    }
#endif
    // Windows tools either hand a GUI-subsystem child no console handles at all
    // (then the block above sent everything to cppsekai.log), or - the usual
    // case for a redirection from a shell / driver script - they hand down a
    // console that msvcrt will happily line-buffer. `> run.txt` in any ordinary
    // shell (cmd, PowerShell, Git Bash) is exactly that: the process owns a
    // console *and* a redirected stdout, and the log only reaches the file once
    // a 4 KB buffer happens to fill. That is why a run that stops logging looks
    // like a hang: the last minutes of output are still sitting in msvcrt's
    // buffer when the process is killed. Unbuffered costs one write per line
    // and makes every [party] / [sync] line land the moment it is printed.
    setvbuf(stdout, nullptr, _IONBF, 0);
    setvbuf(stderr, nullptr, _IONBF, 0);
    // MinGW's argv is ANSI-codepage; the UI is UTF-8. Re-fetch the command
    // line as UTF-16 and convert, so --title with Japanese text survives.
    int utf8Argc = argc;
    char** utf8Argv = argv;
#ifdef _WIN32
    {
        int wArgc = 0;
        LPWSTR* wArgv = CommandLineToArgvW(GetCommandLineW(), &wArgc);
        if (wArgv != nullptr && wArgc > 0) {
            auto* converted = new char*[static_cast<size_t>(wArgc)];
            for (int i = 0; i < wArgc; ++i) {
                const int bytes = WideCharToMultiByte(CP_UTF8, 0, wArgv[i], -1, nullptr, 0, nullptr, nullptr);
                converted[i] = new char[static_cast<size_t>(bytes)];
                WideCharToMultiByte(CP_UTF8, 0, wArgv[i], -1, converted[i], bytes, nullptr, nullptr);
            }
            LocalFree(wArgv);
            utf8Argc = wArgc;
            utf8Argv = converted;
        }
    }
#endif
    std::string susPath;
    // --sonolus <path>: 直接开一张 Sonolus 谱面（LevelData / .scp / .oskp /
    // OpenSekai 曲包目录），不经过 charts/ 扫描。和 --sus 同一个位置。
    std::string sonolusPath;
    std::string bgmPath;
    std::string chartsDir;
    std::string coverPath;
    bool offsetGiven = false;
    bool autoPlay = false;
    float noteSpeed = 8.0f;
    float seVolume = 0.8f;
    std::string screenshotPath; // if set: dump a frame and exit (headless check)
    double screenshotTimeSec = 4.0;
    bool screenshotTimeGiven = false; // --screenshot-time was passed explicitly
    double leadIn = 6.0; // intro card (4s) + playfield fade-in, then the music
    bool dumpJudgeSheet = false;
    bool testHits = false; // debug: fire hit effects without player input
    int judgeAnimFrame = -1; // debug: freeze the judge text on this animation frame
    bool showPauseDialogShot = false; // headless check: force the pause dialog open
    // Headless check: pin the opening card's output clock so the overlay stays
    // up for a screenshot. The real intro only ever lives before chart time 0
    // (outputTime = songTime + leadIn, and leadIn is clamped to >= 5.8s), and
    // --screenshot can only fire at chart time >= 0.5, so without this the card
    // is unreachable in a shot.
    double introPreviewSec = -1.0;
    bool showSettingsShot = false; // headless check: force the settings card open
    int settingsTabShot = -1;      // headless check: which settings tab to show
    bool profileShot = false;      // headless check: force the profile card open
    bool filterShot = false;       // headless check: force the 筛选 card open
    bool selectMenuShot = false;   // headless check: force the menu drawer open
    std::string selectLangArg;     // --lang <zh-CN|ja-JP>: baked-text asset language
    int unitShot = -1;             // headless check: --unit <n>, pick a 团体页签
    bool guessShot = false;        // headless check: force the 猜歌 card open
    bool singerPanelShot = false;  // headless check: force the 切换歌手 panel open
    std::string playerSpec;        // --player 昵称[:组织]
    bool playerSpecGiven = false;
    std::string cliAvatar;         // --avatar <path>：头像，只塞内存不写盘
    bool cliAvatarGiven = false;
    int playerRankGiven = -1;      // --player-rank
    double playerExpGiven = -1.0;  // --player-exp: fraction towards the next rank
    int liveBonusGiven = -1;       // --live-bonus: 覆盖本次运行的演出能量（不落盘）
    int renderSizeW = 0;           // --render-size <w>x<h>: fixed render mode
    int renderSizeH = 0;
    std::string activateProfileArg; // --activate-profile <id> (headless check)
    std::string fakePadButton;      // --fake-pad <A|B|X|Y|LB|RB|START|BACK>
    int instanceModeOverride = 0;   // --instance single|multi
    bool instanceModeGiven = false;
    bool partyForced = false;       // --party: 多人游玩 for this run only
    bool partyGiven = false;
    std::string partyName;          // --party-name: what the room shows for me
    // --party-auto <difficulty>: play a whole room round without a mouse. The
    // host takes this as "press 确定 on the current chart", every window as
    // "pick this difficulty and ready up" - which is what a headless check of
    // the sync needs (two windows started with it play a round together).
    int partyAutoDiff = -1;
    bool partyAutoGiven = false;
    int selectMusicId = 0;         // --select-id: preselect this song id in the list
    bool testRestart = false; // debug: replay "give up -> pick another song"
    double restartAtSec = 8.0;
    bool resultPreview = false; // debug: boot straight into the result screen
    double resultAtSec = -1.0;  // debug: show the result at this chart time
    // Debug: fire the 确定 white burst on its own, without starting a song -
    // the only way to inspect that transition from a --screenshot run.
    bool confirmFlashShot = false;
    double confirmFlashAtSec = 1.0;
    // Debug: press the empty-list 下载谱面 button without a mouse. A posted
    // click cannot reach this one (the button only exists on a screen that needs
    // an interactive session to be driven by PostMessage), so the launch path
    // gets its own switch.
    double chartDlTestAtSec = -1.0;
    // Debug: freeze one tap ripple at a fixed age so one --screenshot run can
    // photograph the effect (it is otherwise driven by real clicks).
    bool tapFxTest = false;
    bool tapFxHold = false;
    float tapFxAge = 0.35f;
    // --story-test [id]: boot straight into the tutorial script (headless
    // checks: --screenshot can then photograph any step).
    std::string storyTestId;
    int storyTestStep = -1; // --story-step N: jump to step N (0-based) on start

    // --drop-test <path> [sec]: 合成一个 SDL_DROPFILE（真实拖放没法从脚本驱动，
    // WM_DROPFILES 里的 HDROP 属于"放"的那个进程）。用法见 CLI.md。
    std::string dropTestPath;
    double dropTestAtSec = 1.0;
    // "窗口被要求关闭"的**自定义 SDL 事件**类型（SDL_RegisterEvents，SDL_Init 之后赋）。
    //
    // 为什么需要它：点 X / Alt+F4 撞到的是 WM_CLOSE，而 **SDL 会把它交给 DefWindowProc，
    // 窗口当场被销毁**（实测 0x0010 后面紧跟 WM_DESTROY / WM_NCDESTROY），进程随后就走
    // 不下去了 —— 想先问一句，只能在窗口过程里把那条 WM_CLOSE 吞掉、换成一个自定义事件
    // 通知主循环，由主循环按 state 决定是退出还是弹确认卡（见 requestWindowClose）。
    // 声明在这里是因为 SDL_RegisterEvents 那句在主函数很靠前的位置。
    Uint32 closeRequestEventType = 0;
    // --associate-sus / --unassociate-sus：装 / 卸 .sus 文件关联，做完就退出。
    // 给脚本和安装程序用（设置卡片里那个开关调的是同一对函数）。
    int susAssocAction = 0; // 1 = 装，-1 = 卸
    int winWidth = 1366;
    int winHeight = 768;
    float uiScaleArg = 1.0f;      // --ui-scale: song-select / result zoom
    bool uiScaleGiven = false;
    int windowMode = 1; // 0=borderless 1=windowed 2=fullscreen(desktop)
    int fpsLimit = 60;  // extra frame cap on top of vsync; 0 = vsync only
    bool showProgressBar = true; // subtle top-edge playback bar (settings toggle)
    bool hideTouchFeedback = true; // hide the system touch ripple over our window
    bool simpleEffects = false;    // 弱化打击特效: basic hit layer only (see EffectView)
    bool showFps = false;          // 左下角显示帧率（只在演奏画面）

    // Settings that also live in userdata.json (loaded below). Flags present on
    // the command line win over the saved values; these record which were given.
    bool speedGiven = false;
    // --mv-mode 0|1|2（只对本次运行生效，不写档案）：无 MV / 原曲 MV / 2D MV。
    int mvModeGiven = -1;
    bool seGiven = false;
    bool leadInGiven = false;
    bool windowGiven = false;
    bool fpsGiven = false;
    bool autoplayGiven = false;
    // --flick-as-tap: per-run override of the 判定 > "Flick 视作 Tap" setting
    // (same rule as --auto - a headless check must not flip the saved value).
    bool flickAsTapGiven = false;
    bool widthGiven = false;
    bool heightGiven = false;
    game::UserSettings userSettings;
    std::map<std::string, game::ScoreRecord> scores;
    // Local, offline account: nickname / school plus the pjsk player rank. Only
    // ever shown in the level chip, the profile card and 设置 -> 账户.
    game::AccountData account;
    // Vocal version picked in the song select for the song under the cursor
    // (index into game::availableVocals(); -1 = the song has no switcher).
    // Written by drawSongSelect, read when a song is started.
    int selectedVocal = selectVocal;

    for (int i = 1; i < utf8Argc; ++i) {
        const std::string arg = utf8Argv[i];
        if (arg == "--sus" && i + 1 < utf8Argc) {
            susPath = utf8Argv[++i];
        } else if (arg == "--sonolus" && i + 1 < utf8Argc) {
            // Sonolus 谱面：LevelData（.json/.nsld/.scp/.oskp）或 OpenSekai 曲包
            // 目录。导入规则见 SONOLUS-COMPAT.md。
            sonolusPath = utf8Argv[++i];
        } else if (arg == "--bgm" && i + 1 < utf8Argc) {
            bgmPath = utf8Argv[++i];
        } else if (arg == "--charts" && i + 1 < utf8Argc) {
            chartsDir = utf8Argv[++i];
        } else if (arg == "--cover" && i + 1 < utf8Argc) {
            coverPath = utf8Argv[++i];
        } else if (arg == "--offset" && i + 1 < utf8Argc) {
            gUserOffsetSec = std::atof(utf8Argv[++i]);
            offsetGiven = true;
        } else if (arg == "--filler" && i + 1 < utf8Argc) {
            gFillerSec = std::atof(utf8Argv[++i]);
        } else if (arg == "--ui-scale" && i + 1 < utf8Argc) {
            uiScaleArg = static_cast<float>(std::atof(utf8Argv[++i]));
            uiScaleGiven = true;
        } else if (arg == "--width" && i + 1 < utf8Argc) {
            winWidth = std::atoi(utf8Argv[++i]);
            widthGiven = true;
        } else if (arg == "--height" && i + 1 < utf8Argc) {
            winHeight = std::atoi(utf8Argv[++i]);
            heightGiven = true;
        } else if (arg == "--render-size" && i + 1 < utf8Argc) {            // "<w>x<h>": switch to the fixed render mode at that size. The
            // window itself still comes from --width/--height (or the saved
            // settings), which is how a letterbox can be produced headlessly.
            const std::string value = utf8Argv[++i];
            const size_t sep = value.find_first_of("xX*");
            if (sep != std::string::npos) {
                renderSizeW = std::atoi(value.substr(0, sep).c_str());
                renderSizeH = std::atoi(value.substr(sep + 1).c_str());
            }
        } else if (arg == "--activate-profile" && i + 1 < utf8Argc) {
            // Headless check for the multi-user switch: the picker in 设置 ->
            // 账户 does the same thing through activateProfile().
            activateProfileArg = utf8Argv[++i];
        } else if (arg == "--fake-pad" && i + 1 < utf8Argc) {
            // Headless check for the controller bindings (see padDown()).
            fakePadButton = utf8Argv[++i];
        } else if (arg == "--instance" && i + 1 < utf8Argc) {
            // single = one copy only (default), multi = extra copies take
            // another user. Same as the 系统 page setting.
            const std::string mode = utf8Argv[++i];
            instanceModeGiven = true;
            instanceModeOverride = mode == "multi" ? 1 : 0;
        } else if (arg == "--party") {
            partyForced = true;
            partyGiven = true;
        } else if (arg == "--no-party") {
            // 多人游玩 off just for this run, whatever the profile says: the
            // single-window path a regression run has to be able to reach.
            partyForced = false;
            partyGiven = true;
        } else if (arg == "--party-name" && i + 1 < utf8Argc) {
            partyName = utf8Argv[++i];
        } else if (arg == "--party-auto") {
            partyAutoGiven = true;
            partyAutoDiff = (i + 1 < utf8Argc && utf8Argv[i + 1][0] != '-')
                ? std::atoi(utf8Argv[++i])
                : -1;
        } else if (arg == "--window" && i + 1 < utf8Argc) {
            const std::string mode = utf8Argv[++i];
            windowGiven = true;
            if (mode == "windowed") {
                windowMode = 1;
            } else if (mode == "fullscreen") {
                windowMode = 2;
            } else {
                windowMode = 0; // borderless
            }
        } else if (arg == "--fps" && i + 1 < utf8Argc) {
            fpsLimit = std::atoi(utf8Argv[++i]);
            fpsGiven = true;
        } else if (arg == "--auto") {
            autoPlay = true;
            autoplayGiven = true;
        } else if (arg == "--flick-as-tap") {
            flickAsTapGiven = true;
        } else if (arg == "--mv-mode" && i + 1 < utf8Argc) {
            mvModeGiven = std::atoi(utf8Argv[++i]);
        } else if (arg == "--speed" && i + 1 < utf8Argc) {
            noteSpeed = static_cast<float>(std::atof(utf8Argv[++i]));
            speedGiven = true;
        } else if (arg == "--se-volume" && i + 1 < utf8Argc) {
            seVolume = static_cast<float>(std::atof(utf8Argv[++i]));
            seGiven = true;
        } else if (arg == "--screenshot" && i + 1 < utf8Argc) {
            screenshotPath = utf8Argv[++i];
        } else if (arg == "--screenshot-time" && i + 1 < utf8Argc) {
            screenshotTimeSec = std::atof(utf8Argv[++i]);
            screenshotTimeGiven = true;
        } else if (arg == "--lead-in" && i + 1 < utf8Argc) {
            leadIn = std::atof(utf8Argv[++i]);
            leadInGiven = true;
        } else if (arg == "--judge-sheet") {
            dumpJudgeSheet = true;
        } else if (arg == "--test-hits") {
            testHits = true;
        } else if (arg == "--judge-frame" && i + 1 < utf8Argc) {
            judgeAnimFrame = std::atoi(utf8Argv[++i]);
        } else if (arg == "--associate-sus") {
            // 装 .sus 关联（HKCU\Software\Classes），做完直接退出。等价于
            // 设置 > 系统 > 关联 .sus 谱面文件 勾上，但不需要开窗口。
            susAssocAction = 1;
        } else if (arg == "--unassociate-sus") {
            susAssocAction = -1;
        } else if (arg == "--show-pause-dialog") {
            showPauseDialogShot = true;
        } else if (arg == "--intro-preview") {
            // Seconds into the opening card to hold (default 1.5 = fully up).
            introPreviewSec = (i + 1 < utf8Argc && utf8Argv[i + 1][0] != '-')
                ? std::atof(utf8Argv[++i]) : 1.5;
        } else if (arg == "--test-vocal-switch" && i + 1 < utf8Argc) {
            testVocalSwitchSec = std::atof(utf8Argv[++i]);
        } else if (arg == "--dump-stage-bg" && i + 1 < utf8Argc) {
            dumpStageBgPath = utf8Argv[++i];
        } else if (arg == "--select-vocal" && i + 1 < utf8Argc) {
            selectVocal = std::atoi(utf8Argv[++i]);
        } else if (arg == "--dump-events" && i + 1 < utf8Argc) {
            dumpEvents = std::atoi(utf8Argv[++i]);
        } else if (arg == "--select-id" && i + 1 < utf8Argc) {
            selectMusicId = std::atoi(utf8Argv[++i]);
        } else if (arg == "--settings") {
            // Headless check: open the settings card right away, so a
            // --screenshot run can look at it (a key press can't be sent).
            showSettingsShot = true;
        } else if (arg == "--drop-test" && i + 1 < utf8Argc) {
            // Headless check for 拖放谱面进窗口. A real drag from Explorer cannot be
            // driven from a script (WM_DROPFILES carries an HDROP that belongs to
            // the *dropping* process), so this pushes the very SDL_DROPFILE event
            // SDL would have made from it - same dispatch, same .sus filter, same
            // startDroppedChart. Path is UTF-8, like a real drop.
            dropTestPath = utf8Argv[++i];
            if (i + 1 < utf8Argc && utf8Argv[i + 1][0] != '-') {
                dropTestAtSec = std::atof(utf8Argv[++i]);
            }
        } else if (arg == "--settings-tab" && i + 1 < utf8Argc) {
            // Clamped to the seven pages (0..6): an out-of-range value would
            // match none of the tab branches and screenshot an empty card.
            settingsTabShot = std::clamp(std::atoi(utf8Argv[++i]), 0, 6);
        } else if (arg == "--unit" && i + 1 < utf8Argc) {
            // Headless check: preselect a 团体页签 (0 全部 .. 7 その他), so a
            // --screenshot run can look at a filtered list without clicking.
            unitShot = std::atoi(utf8Argv[++i]);
        } else if (arg == "--select-filter") {
            // Headless check: open the 筛选 card on the song select, so a
            // --screenshot run can look at it (normally the 筛选 button does).
            filterShot = true;
        } else if (arg == "--select-menu") {
            // Headless check: open the right-hand menu drawer on the song
            // select (normally the header hamburger does).
            selectMenuShot = true;
        } else if (arg == "--lang" && i + 1 < utf8Argc) {
            // Language of the *baked-text* select assets (assets/select/<lang>/):
            // the ALL / その他 tab logos and the 楽曲Lv. plate. The UI text itself
            // is Chinese for now; this only picks the picture set.
            selectLangArg = utf8Argv[++i];
        } else if (arg == "--profile") {
            // Headless check: open the account's profile card on the song
            // select, so a --screenshot run can look at it (the card normally
            // appears when the level chip is clicked).
            profileShot = true;
        } else if (arg == "--guess") {
            // Headless check: open the 猜歌 card on the song select, so a
            // --screenshot run can look at it without a click to hit.
            guessShot = true;
        } else if (arg == "--singer-panel") {
            // Headless check: open the 切换歌手 panel on the song select. Same
            // reason - it is opened by a click on the phone panel's singer
            // button, which a --screenshot run cannot press.
            singerPanelShot = true;
        } else if (arg == "--player") {
            // Headless check: seed the account (昵称:组织) without touching
            // userdata.json - the profile card and the settings tab need
            // something to show in a screenshot run. Applied *after* the file
            // is read, so it overrides what is on disk.
            if (i + 1 < utf8Argc) {
                playerSpec = utf8Argv[++i];
                playerSpecGiven = true;
            }
        } else if (arg == "--player-rank" && i + 1 < utf8Argc) {
            playerRankGiven = std::max(1, std::atoi(utf8Argv[++i]));
        } else if (arg == "--player-exp" && i + 1 < utf8Argc) {
            // Fraction of the way to the next rank (the chip's green fill), for
            // screenshot runs - e.g. --player-exp 0.35.
            playerExpGiven = std::clamp(std::atof(utf8Argv[++i]), 0.0, 1.0);
        } else if (arg == "--live-bonus" && i + 1 < utf8Argc) {
            // 演出能量（0..100）。无头验证"倍率真的进了结算经验"要用它，不然得
            // 真打一局。跟 --player-rank / --player-exp 一个性质：覆盖档案里读到的
            // 值，**正常退出会连这个值一起写回去**（--screenshot 那种不落盘的运行
            // 才不留痕）。见 liveBonusExpMultiplier。
            liveBonusGiven = std::clamp(std::atoi(utf8Argv[++i]), 0, 100);
        } else if (arg == "--test-restart") {
            // Debug: at --restart-at seconds, give the running song up and
            // start the next chart (the sequence that used to hang on the
            // second audio load).
            testRestart = true;
        } else if (arg == "--restart-at" && i + 1 < utf8Argc) {
            restartAtSec = std::atof(utf8Argv[++i]);
        } else if (arg == "--avatar" && i + 1 < utf8Argc) {
            // Headless check aid: show an avatar without touching userdata.json,
            // same contract as --player. The path may be absolute.
            cliAvatar = utf8Argv[++i];
            cliAvatarGiven = true;
        } else if (arg == "--result-preview") {
            // Debug: show the result screen right away. Without --result-at
            // the sample numbers of the reference screenshot are used, which
            // is what makes a pixel comparison against it possible.
            resultPreview = true;
        } else if (arg == "--result-at" && i + 1 < utf8Argc) {
            resultAtSec = std::atof(utf8Argv[++i]);
        } else if (arg == "--confirm-flash") {
            // Debug: play the 确定 burst on its own in the song list (no song
            // is loaded, so nothing depends on the timing of a real click).
            confirmFlashShot = true;
            if (i + 1 < utf8Argc && utf8Argv[i + 1][0] != '-') {
                confirmFlashAtSec = std::atof(utf8Argv[++i]);
            }
        } else if (arg == "--tap-fx-test") {
            // Debug: freeze one tap ripple at this age (default 0.35s).
            tapFxTest = true;
            if (i + 1 < utf8Argc && utf8Argv[i + 1][0] != '-') {
                const float parsed = static_cast<float>(std::atof(utf8Argv[++i]));
                if (parsed > 0.0f) {
                    tapFxAge = parsed;
                }
            }
        } else if (arg == "--tap-fx-hold") {
            // Debug: same as --tap-fx-test but freezes the held-press effect.
            tapFxHold = true;
            if (i + 1 < utf8Argc && utf8Argv[i + 1][0] != '-') {
                const float parsed = static_cast<float>(std::atof(utf8Argv[++i]));
                if (parsed > 0.0f) {
                    tapFxAge = parsed;
                }
            }
        } else if (arg == "--chartdl-test") {
            // Debug: press 下载谱面 (the empty-list button) at this second.
            chartDlTestAtSec = 1.5;
            if (i + 1 < utf8Argc && utf8Argv[i + 1][0] != '-') {
                chartDlTestAtSec = std::atof(utf8Argv[++i]);
            }
        } else if (arg == "--story-test") {
            storyTestId = "tutorial";
            if (i + 1 < utf8Argc && utf8Argv[i + 1][0] != '-') {
                storyTestId = utf8Argv[++i];
            }
        } else if (arg == "--story-step" && i + 1 < utf8Argc) {
            storyTestStep = std::atoi(utf8Argv[++i]);
        } else if (arg == "--title" && i + 1 < utf8Argc) {
            gCardMetadata.title = utf8Argv[++i];
        } else if (arg == "--lyricist" && i + 1 < utf8Argc) {
            gCardMetadata.lyricist = utf8Argv[++i];
        } else if (arg == "--composer" && i + 1 < utf8Argc) {
            gCardMetadata.composer = utf8Argv[++i];
        } else if (arg == "--arranger" && i + 1 < utf8Argc) {
            gCardMetadata.arranger = utf8Argv[++i];
        } else if (arg == "--vocal" && i + 1 < utf8Argc) {
            gCardMetadata.vocal = utf8Argv[++i];
        } else if (arg == "--difficulty" && i + 1 < utf8Argc) {
            gCardMetadata.difficulty = utf8Argv[++i];
        } else if (arg == "--flick-log") {
            // Debug log without touching the profile (headless / support runs).
            gForceFlickLog = true;
        } else if (arg == "--help" || arg == "-h") {
            printUsage();
            return 0;
        }
    }

    // GUI-subsystem binaries have no console; when running headless checks
    // route stdout/stderr into a log file next to the screenshot. Skipped when
    // the startup block already redirected - reopening the file with "w" here
    // would truncate every line written since.
    if (!screenshotPath.empty() && !gStdioRedirected) {
        redirectStdioToLog("cppsekai.log");
    }

    // ------------------------------------------------------------------
    // SDL + OpenGL
    // ------------------------------------------------------------------
    // Boot timing: nothing is drawn (so the window stays black) until the
    // first frame, and the stages below are the ones that cost time.
    const Uint64 bootCounter = SDL_GetPerformanceCounter();
    const double bootFreq = static_cast<double>(SDL_GetPerformanceFrequency());
    auto bootMs = [&]() {
        return static_cast<double>(SDL_GetPerformanceCounter() - bootCounter) * 1000.0 / bootFreq;
    };
    auto bootLog = [&](const char* stage) {
        platform::logf(platform::LogSystem, "[boot] %-22s %7.1f ms\n", stage, bootMs());
    };

    // ------------------------------------------------------------------
    // DPI
    // ------------------------------------------------------------------
    // SDL does not declare the process DPI aware unless it is asked to (the
    // default of SDL_HINT_WINDOWS_DPI_AWARENESS is "unaware"), and an unaware
    // process is *bitmap stretched* by Windows on a display with a scale factor:
    // the game renders 1280x720 and the OS blows that up to 3840x2160 on a 4K
    // panel at 300%. That is the "4K 下极糊" report, and it also explains the
    // other half of it - on such a display the *virtual* desktop is only
    // 1280x720 (3840/300%), so a windowed 1280x720 window covers the whole
    // screen no matter what, and anything bigger cannot be shown in one piece.
    // Nothing inside the game can fix either one, because the scaling happens
    // after our last pixel is handed over.
    //
    // SDL_HINT_WINDOWS_DPI_SCALING=1 is the documented fix: it declares
    // per-monitor-v2 DPI awareness *and* switches SDL's coordinates to DPI
    // scaled points, which keeps the meaning of a "1280x720 window" the same as
    // on a 100% display. SDL_GetWindowSize then reports 1280x720 for a client
    // area of 1920x1080 real pixels at 150%, SDL_GL_GetDrawableSize reports the
    // 1920x1080. Everything the game lays out (and every SDL event, and ImGui)
    // stays in the points; the GL viewport, the screenshot and ImGui's font
    // rasterisation use the pixels - see the canvas/drawable split in
    // platform/Renderer.hpp, and the DisplayFramebufferScale note in the main
    // loop. Result: the same picture as before, sampled at the display's real
    // resolution.
    //
    // Gated on SetProcessDpiAwarenessContext, i.e. Windows 10 1607+. On Windows
    // 7/8.x the hint would fall back to plain system DPI awareness and no
    // scaling math, which on a scaled Win7 desktop would silently shrink the UI
    // by the scale factor - a change on a platform this project still ships to
    // but cannot test, for no gain (the reports are all Win10/11). There it
    // stays exactly as it was. CPSEKAI_DPI_OFF=1 forces it off, which is also
    // how to A/B the fix on one machine.
    bool dpiScaling = false;
#ifdef _WIN32
    {
        const HMODULE user32 = GetModuleHandleA("user32.dll");
        const bool perMonitorV2 = user32 != nullptr
            && GetProcAddress(user32, "SetProcessDpiAwarenessContext") != nullptr;
        dpiScaling = perMonitorV2 && std::getenv("CPSEKAI_DPI_OFF") == nullptr;
        platform::logf(platform::LogRender, "[dpi] scaling %s (%s)\n", dpiScaling ? "on" : "off",
            dpiScaling ? "per-monitor v2, SDL uses DPI scaled points"
                       : (perMonitorV2 ? "CPSEKAI_DPI_OFF" : "needs SetProcessDpiAwarenessContext (Win10 1607+)"));
    }
#endif
    if (dpiScaling) {
        SDL_SetHint(SDL_HINT_WINDOWS_DPI_SCALING, "1");
    }

#ifdef _WIN32
    // AppUserModelID：任务栏分组、SMTC（系统媒体控件）和 Jump List 都靠它认人。
    // 不设的话 Windows 拿 exe 路径去猜，多开 / 换个目录启动就可能被当成另一个程序，
    // SMTC 面板和任务栏按钮会分裂成两份。**必须在建窗口之前**调（前台窗口的 AUMID
    // 是在窗口创建时定下来的）。
    // 签名在 shobjidl.h 里；为一个函数拉整个 COM 头不划算，所以在文件顶部手写声明
    // （跟 SystemMedia 手写 vtable 是同一个理由）。shell32 本来就在链接行上。
    // 副作用要知道：设了之后同一台机器上多个窗口会**并到一个任务栏按钮**里。
    // 多人游玩同时看几个窗口时，切窗口要靠 Alt+Tab 或缩略图，不再是并排几个按钮。
    // 不想要这个就注释掉这一句（没有别的联动）。
    const HRESULT aumidHr = SetCurrentProcessExplicitAppUserModelID(L"BSOD-MEMZ.CppSekai");
    platform::logf(platform::LogSystem, "[shell] AppUserModelID %s (hr=0x%lX)\n",
        aumidHr == S_OK ? "set" : "NOT set", static_cast<unsigned long>(aumidHr));
    std::fflush(stdout);
#endif

#ifdef _WIN32
    const std::wstring exePathW = currentExecutablePath();
    if (susAssocAction != 0) {
        // 一次性动作，做完就退 —— 不需要窗口，也不该顺手开一局游戏。
        const bool done = susAssocAction > 0 ? platform::shell::associateSus(exePathW)
                                             : platform::shell::disassociateSus();
        platform::logf(platform::LogSystem, "[shell] %s\n", done ? "done" : "failed (see the line above)");
        std::fflush(stdout);
        return done ? 0 : 1;
    }
#else
    if (susAssocAction != 0) {
        return 1;
    }
#endif

    SDL_SetMainReady();
    if (SDL_Init(SDL_INIT_VIDEO | SDL_INIT_GAMECONTROLLER) != 0) {
        std::fprintf(stderr, "SDL_Init failed: %s\n", SDL_GetError());
        return 1;
    }
    bootLog("sdl init");
    // 登记一个自定义 SDL 事件类型：窗口过程收到 WM_CLOSE 时用它通知主循环
    // （SDL 自己那条 SDL_WINDOWEVENT_CLOSE 到不了 —— 窗口在那之前就被销毁了）。
    closeRequestEventType = SDL_RegisterEvents(1);
    platform::logf(platform::LogSystem, "[window] close-request event type %u\n", closeRequestEventType);
    std::fflush(stdout);
    // Touch must synthesize mouse events or ImGui (which only reads mouse)
    // ignores taps entirely: every UI element (song list, settings, dialogs)
    // becomes unclickable on a touchscreen. The raw SDL_FINGER* path still
    // fires for the playfield; the synthetic mouse events carry
    // SDL_TOUCH_MOUSEID and are filtered out of the mouse handlers below.
    SDL_SetHint(SDL_HINT_TOUCH_MOUSE_EVENTS, "1");
    SDL_SetHint(SDL_HINT_MOUSE_TOUCH_EVENTS, "0");
    // Native IME UI (the candidate list) is OFF by default in SDL2, and the
    // ImGui SDL2 backend only enables it in its own Init - which runs after
    // SDL_CreateWindow, where the hint no longer reaches the main window.
    // Set it here, before the window exists, so the search box's IME panel
    // actually shows up (SDL_HINT_IME_SHOW_UI docs: "0" = not displayed).
    SDL_SetHint(SDL_HINT_IME_SHOW_UI, "1");
    // Let the IME send SDL_TEXTEDITING events (default) so ImGui can render
    // the in-progress composition string inside the input box.
    SDL_SetHint(SDL_HINT_IME_INTERNAL_EDITING, "0");

    SDL_GL_SetAttribute(SDL_GL_CONTEXT_MAJOR_VERSION, 3);
    SDL_GL_SetAttribute(SDL_GL_CONTEXT_MINOR_VERSION, 3);
    SDL_GL_SetAttribute(SDL_GL_CONTEXT_PROFILE_MASK, SDL_GL_CONTEXT_PROFILE_CORE);
    SDL_GL_SetAttribute(SDL_GL_DOUBLEBUFFER, 1);

    // Resolve the executable directory and load the persisted player data
    // (settings + play results) up front, so a saved window mode applies to the
    // window we are about to create. Command-line flags win over saved values.
    std::string baseDir;
    {
        char* basePath = SDL_GetBasePath();
        if (basePath != nullptr) {
            baseDir = basePath;
            SDL_free(basePath);
        }
    }
    // Profiles (multi-user): one data file per user, listed in an index next to
    // them. On the very first run loadProfiles() imports the old single
    // userdata.json as the "default" user, so an existing install keeps its
    // scores, settings and account.
    std::string userDataFile = game::userDataPath(baseDir);
    const std::string userDataDir = game::userDataDir(baseDir);
    std::string activeProfileId;
    std::vector<game::UserProfile> profiles = game::loadProfiles(userDataDir, activeProfileId);
    userDataFile = game::profileDataPath(userDataDir, activeProfileId);
    platform::logf(platform::LogSystem, "[profile] active='%s' (%zu user(s), dir %s)\n", activeProfileId.c_str(),
        profiles.size(), userDataDir.c_str());
    game::loadUserData(userDataFile, userSettings, scores, account);
    // 默认歌手偏好：选曲那边的 defaultVocalIndex 每首歌都读它，所以在这里
    // 推一次（之后每次改设置也推，见 drawVocalPrefCard）。
    game::setVocalPreference(userSettings.vocalPref, userSettings.vocalPrefSinger);
    // 日志分类掩码：越早推上去越好，后面每一次 logf 都看它。
    platform::setLogMask(userSettings.logMask);
    platform::logf(platform::LogSystem, "[settings] vocal pref mode=%d singer=%s", userSettings.vocalPref,
        userSettings.vocalPrefSinger.c_str());
    std::puts("");
    // The 用户 combobox lists the profile *files* (profiles/index.json), the
    // nickname lives inside the profile data - two labels for one user. If the
    // file still carries an older label (renamed before this was tied
    // together, or hand-edited), fix it up on load so the combobox agrees.
    // A second window that picked up one of the *other* profiles does the same
    // for its own (see the multi-open branch below).
    auto syncProfileLabel = [&]() {
        if (account.name.empty()) {
            return;
        }
        for (game::UserProfile& user : profiles) {
            if (user.id == activeProfileId && user.name != account.name) {
                user.name = account.name;
                game::saveProfiles(userDataDir, profiles, activeProfileId);
                platform::logf(platform::LogSystem, "[profile] label of '%s' updated to '%s'\n", user.id.c_str(),
                    user.name.c_str());
                std::fflush(stdout);
                break;
            }
        }
    };
    syncProfileLabel();

    // ------------------------------------------------------------------
    // Instance policy (UserSettings::instanceMode).
    //
    // 0 (default) - one copy only. A second launch finds the running window,
    //               brings it to the front and exits. Two copies writing the
    //               same profile file is the one thing multi-open can corrupt.
    // 1           - several copies, and every extra one logs in as a different
    //               user, so no two windows share a save file.
    //
    // The guard is a named mutex (Local\ so it is per logon session) held for
    // the rest of the process; the OS releases it on exit, even after a crash.
    // ------------------------------------------------------------------
    HANDLE singleInstanceLock = nullptr;
    HANDLE profileLock = nullptr;
    {
        auto toWideAscii = [](const std::string& text) {
            return std::wstring(text.begin(), text.end());
        };
        auto tryLockProfile = [&](const std::string& id) -> HANDLE {
            const std::wstring name = L"Local\\CppSekai.Profile." + toWideAscii(id);
            HANDLE lock = CreateMutexW(nullptr, FALSE, name.c_str());
            if (lock == nullptr) {
                return nullptr;
            }
            if (GetLastError() == ERROR_ALREADY_EXISTS) {
                CloseHandle(lock); // someone else's window owns this profile
                return nullptr;
            }
            return lock;
        };

        singleInstanceLock = CreateMutexW(nullptr, FALSE, L"Local\\CppSekai.SingleInstance");
        const bool alreadyRunning = singleInstanceLock != nullptr
            && GetLastError() == ERROR_ALREADY_EXISTS;
        int instanceMode = instanceModeGiven ? instanceModeOverride : userSettings.instanceMode;
        // 多人游玩 needs several windows by definition, so it forces the
        // multi-open policy (each copy then logs in as its own user).
        if (partyGiven ? partyForced : userSettings.multiplayer) {
            instanceMode = 1;
        }
        // 主实例已经开了多人游玩的房间：这个新实例不管自己的设置是什么，都得按
        // 多开起来 —— 否则它拿着 single 策略去抢默认档案、或者干脆把手交回主窗口，
        // 用户看到的就是"第二个窗口起不来 / 连不上"。房间在就是硬事实，优先级高于
        // 本机的 settings.json。
        {
            const bool roomAlreadyOpen = platform::PartyLink::roomExists();
            if (alreadyRunning && roomAlreadyOpen && instanceMode == 0) {
                instanceMode = 1;
                platform::logf(platform::LogSystem, "[instance] a 多人游玩 room is already open -> multi-open forced\n");
                std::fflush(stdout);
            }
        }

        if (alreadyRunning && instanceMode == 0) {
            // Hand the running window back to the user. The title is unique in
            // this mode by definition (this branch is what keeps it so).
            struct Finder
            {
                static BOOL CALLBACK proc(HWND hwnd, LPARAM param)
                {
                    auto* found = reinterpret_cast<HWND*>(param);
                    if (GetWindow(hwnd, GW_OWNER) != nullptr) {
                        return TRUE; // owned popups are not the main window
                    }
                    wchar_t title[128] = {};
                    if (GetWindowTextW(hwnd, title, 128) == 0 || std::wcscmp(title, L"CppSekai") != 0) {
                        return TRUE;
                    }
                    *found = hwnd;
                    return FALSE;
                }
            };
            HWND existing = nullptr;
            EnumWindows(&Finder::proc, reinterpret_cast<LPARAM>(&existing));
            if (existing != nullptr) {
                ShowWindow(existing, SW_RESTORE);
                SetForegroundWindow(existing);
            }
            platform::logf(platform::LogSystem, "[instance] already running%s, brought it to the front and exiting\n",
                existing != nullptr ? "" : " (window not found)");
            std::fflush(stdout);
            SDL_Quit();
            return 0;
        }

        // Every instance holds a lock on the profile it uses, so the next one
        // can tell which are taken. Without this a second window would happily
        // take the same "default" profile and both would write it.
        profileLock = tryLockProfile(activeProfileId);
        if (profileLock != nullptr) {
            platform::logf(platform::LogSystem, "[instance] single owner of profile '%s'\n", activeProfileId.c_str());
        } else if (instanceMode == 1) {
            std::string chosen;
            for (const game::UserProfile& user : profiles) {
                if (user.id == activeProfileId) {
                    continue;
                }
                profileLock = tryLockProfile(user.id);
                if (profileLock != nullptr) {
                    chosen = user.id;
                    break;
                }
            }
            if (chosen.empty()) {
                // Every existing user is already playing: make one up. It shows
                // up in 设置 -> 账户 like any other and can be renamed there.
                game::UserProfile user;
                user.name = "用户" + std::to_string(profiles.size() + 1);
                user.id = game::makeProfileId(user.name, profiles);
                profiles.push_back(user);
                game::saveProfiles(userDataDir, profiles, activeProfileId);
                profileLock = tryLockProfile(user.id);
                chosen = user.id;
            }
            if (!chosen.empty() && chosen != activeProfileId) {
                activeProfileId = chosen;
                userDataFile = game::profileDataPath(userDataDir, chosen);
                // Start from the defaults, then read: a key missing from the
                // other profile must not inherit this one's value.
                userSettings = game::UserSettings{};
                scores.clear();
                account = game::AccountData{};
                game::loadUserData(userDataFile, userSettings, scores, account);
                // This window ended up on somebody else's profile: give that
                // profile the same label/nickname treatment as the main path.
                syncProfileLabel();
            }
            platform::logf(platform::LogSystem, "[instance] multi-open -> profile '%s' (%zu user(s))\n", chosen.c_str(),
                profiles.size());
            std::fflush(stdout);
        }
    }
    // --player / --player-rank override what the file just loaded (headless
    // checks: they must never write a fixture into the player's own save).
    if (cliAvatarGiven) {
        // Relative paths come from the shell's cwd; resolve once so the
        // settings preview / party seats all look at the same file.
        const std::filesystem::path given = path_utf8::toPath(cliAvatar);
        account.avatar = given.is_absolute()
            ? cliAvatar
            : path_utf8::fromPath(std::filesystem::absolute(given));
    }
    if (playerSpecGiven) {
        const size_t sep = playerSpec.find(':');
        account.name = sep == std::string::npos ? playerSpec : playerSpec.substr(0, sep);
        account.org = sep == std::string::npos ? std::string() : playerSpec.substr(sep + 1);
    }
    if (playerRankGiven > 0) {
        account.rank = playerRankGiven;
        account.exp = 0.0;
    }
    if (playerExpGiven >= 0.0) {
        account.exp = playerExpGiven * game::expToNextRank(account.rank);
    }
    // --live-bonus 覆盖档案里的演出能量（同样是"只在本次运行里生效"）。
    if (liveBonusGiven >= 0) {
        userSettings.liveBonus = liveBonusGiven;
    }

    // ------------------------------------------------------------------
    // 多人游玩: join the room every other CppSekai window on this machine is
    // in (see platform/Party.hpp). The window that gets seat 0 is the host: it
    // picks the song, publishes it, and is the only one that plays the BGM.
    // Without the setting this object stays inactive and every code path below
    // behaves exactly as it did before multiplayer existed.
    // ------------------------------------------------------------------
    platform::PartyLink party;
    std::string partyLabel; // also goes into the window title (see below)
    const bool partyWanted = partyGiven ? partyForced : userSettings.multiplayer;
    const bool roomOpen = platform::PartyLink::roomExists();
    if (partyWanted || roomOpen) {
        if (party.init()) {
            std::string label = !partyName.empty() ? partyName : account.name;
            if (label.empty()) {
                label = "玩家 " + std::to_string(party.slot() + 1);
            }
            partyLabel = label;
            party.setName(label);
            platform::logf(platform::LogParty, "[party] ready: seat %d as %s ('%s'), %d player(s) so far%s\n", party.slot(),
                party.isHost() ? "host" : "member", label.c_str(), party.playerCount(),
                (!partyWanted && roomOpen) ? " [joined a room this profile has switched off]"
                                           : "");
            // Nothing on this machine has a touchscreen-friendly answer to "the\n            // first tap on a background window is swallowed": SDL ignores the
            // click that activates a window by default, so the first tap of a
            // note in the window that is not in front would simply vanish.
            SDL_SetHint(SDL_HINT_MOUSE_FOCUS_CLICKTHROUGH, "1");
        } else {
            platform::logf(platform::LogParty, "[party] shared room unavailable, continuing solo\n");
        }
        std::fflush(stdout);
    } else {
        platform::logf(platform::LogParty, "[party] off (设置 -> 系统 -> 多人游玩 没开，本机也没有别人开好的房间)\n");
        std::fflush(stdout);
    }
    if (mvModeGiven >= 0) {
        userSettings.mvMode = std::clamp(mvModeGiven, 0, 2);
    }
    if (!speedGiven) {
        noteSpeed = userSettings.noteSpeed;
    }
    if (!seGiven) {
        seVolume = userSettings.seVolume;
    }
    if (!leadInGiven) {
        leadIn = userSettings.leadInSec;
    }
    if (!windowGiven) {
        windowMode = userSettings.windowMode;
    }
    // --render-size <w>x<h>: forces the fixed render mode and pins the game's
    // drawing size, which is what a headless letterbox check needs (the window
    // can then be a different size via --width/--height).
    if (renderSizeW > 0 && renderSizeH > 0) {
        userSettings.renderScale = 1;
        userSettings.windowWidth = renderSizeW;
        userSettings.windowHeight = renderSizeH;
    }
    // Saved resolution applies unless --width/--height overrode it. resW/resH
    // keep the *chosen* size (the live windowW/H follow resizes + fullscreen),
    // so persisting never records the desktop size of a fullscreen session.
    if (!widthGiven && !heightGiven) {
        winWidth = userSettings.windowWidth;
        winHeight = userSettings.windowHeight;
    }
    int resW = std::max(320, renderSizeW > 0 ? renderSizeW : winWidth);
    int resH = std::max(240, renderSizeH > 0 ? renderSizeH : winHeight);
    if (!fpsGiven) {
        fpsLimit = userSettings.fpsLimit;
    }
    if (!offsetGiven) {
        gUserOffsetSec = userSettings.offsetSec;
    }
    if (uiScaleGiven) {
        userSettings.uiScale = std::clamp(uiScaleArg, 0.5f, 2.0f);
    }
    if (!autoplayGiven) {
        autoPlay = userSettings.autoplay;
    }
    showProgressBar = userSettings.showProgressBar;
    hideTouchFeedback = userSettings.hideTouchFeedback;
    simpleEffects = userSettings.simpleEffects;
    showFps = userSettings.showFps;
    // Flick / touch debug log (settings > 判定 > 触摸轨迹日志). Truncates it at
    // boot when it is on, so every run starts with a clean log.
    gFlickLog.setEnabled(userSettings.debugLog || gForceFlickLog);
    platform::logf(platform::LogSystem, "[settings] flick debug log %s\n",
        gFlickLog.enabled ? "on (flick_debug.log)" : "off");
    const int splashStyle = userSettings.splashStyle; // 0=image 1=classic
    // "Aero glass" background: no background fill at all, the window's own
    // pixels stay transparent where nothing is drawn. Needs the same window
    // setup as the image splash (alpha channel + DWM's extended frame), so the
    // two share the checks below.
    // A profile can carry bgStyle 2 from a Windows 7 machine (or from before the
    // entry became Aero-only). On a system without Aero the entry is not in the UI
    // at all, so fall back here rather than leaving the player stuck with a
    // background they cannot change. The profile keeps its value, so the setting
    // comes back if the same profile is used on Windows 7.
    const bool aeroGlass = aeroGlassAvailable();
    // 玻璃画得出来 = 系统有这个效果 **且** DWM 合成开着。后者关掉时窗口的透明
    // 像素会被 GDI 涂成黑色（见 aeroCompositionOn），所以这里必须一起判 ——
    // 否则存档里带着 bgStyle 2 的玩家一进来就是一块黑板，还找不到原因。
    const bool aeroComposition = aeroGlass && aeroCompositionOn();
    if (aeroGlass) {
        platform::logf(platform::LogSystem, "[window] dwm composition %s\n",
            aeroComposition ? "on" : "off (Aero glass would render black - Basic/Classic theme?)");
        std::fflush(stdout);
    }
    if (!aeroComposition && userSettings.bgStyle == 2) {
        platform::logf(platform::LogSelect, "[bg] Aero glass is not available on this system, using the wallpaper\n");
        std::fflush(stdout);
        userSettings.bgStyle = 1;
    }
    const bool glassBackground = userSettings.bgStyle == 2;

    // Set by the window subclass (WM_ENTERSIZEMOVE / WM_EXITSIZEMOVE) and read by
    // the frame pacing: while the window is being dragged, every frame we serve
    // from inside the modal loop blocks that loop for its whole duration, so
    // vsync - which pads every frame out to a vblank - is what makes a drag feel
    // sticky. Off, the frames are only as long as the rendering itself, which
    // gives the modal loop the time to move the window. Declared here because
    // runFrame captures it by reference.

    int windowW = std::max(320, winWidth);
    int windowH = std::max(240, winHeight);
    // Image splash + fullscreen: the boot window must also not span the whole
    // desktop. Windows promotes a window that covers the monitor to
    // "fullscreen optimized" presentation, which bypasses DWM composition -
    // the transparent splash background turns opaque black. The window is
    // fully transparent apart from the picture (which is drawn centred at its
    // native size), so shrinking it by a few pixels is invisible, and it goes
    // fullscreen at the end of the boot sequence anyway.
    if (windowMode == 2 && (splashStyle == 0 || glassBackground)) {
        fitWindowToDesktop(windowW, windowH, 16, true);
    } else if (windowMode != 2 && !widthGiven && !heightGiven) {
        // A windowed window that does not fit on the desktop cannot be read or
        // moved in one piece - and the saved size can easily be bigger than the
        // screen: a profile carried over from a bigger machine, a preset up to
        // 2560x1440, or any of them on a display with a DPI scale factor (at
        // 300% scaling 1280x720 *is* the whole desktop, which is what the forum
        // reports were about). Only the *window* is clamped: resW/resH is the
        // render size of the fixed render mode and keeps the chosen value (a
        // supersampling target is allowed to be bigger than the window).
        // An explicit --width/--height is left alone: the headless recipes
        // deliberately ask for windows wider than the screen (`--width 2600`).
        fitWindowToDesktop(windowW, windowH, 48, false);
    }
    // 窗口模式 + Aero 玻璃：一样的坑，只是没人管过。窗口只要**铺满整块显示器**，
    // Windows 就把它提升成 "fullscreen optimized" 播放，绕过 DWM 合成 —— 玻璃
    // 当场变成一块不透明的黑（上面那段注释写的正是这件事，只是原来只处理了
    // 全屏）。这里补上"窗口化也要躲开整块屏幕"：留 16px，其余照旧。
    // 显式给了 --width/--height 的不动（无头配方要的就是铺满窗口）。
    if (glassBackground && windowMode != 2 && !widthGiven && !heightGiven) {
        SDL_Rect display{};
        if (SDL_GetDisplayBounds(0, &display) == 0 && display.w > 0 && display.h > 0
            && windowW >= display.w && windowH >= display.h) {
            const int shrunkW = std::max(320, display.w - 16);
            const int shrunkH = std::max(240, display.h - 16);
            platform::logf(platform::LogSystem,
                "[window] %dx%d covers the whole %dx%d desktop - using %dx%d so DWM keeps compositing the glass\n",
                windowW, windowH, display.w, display.h, shrunkW, shrunkH);
            std::fflush(stdout);
            windowW = shrunkW;
            windowH = shrunkH;
        }
    }
    Uint32 windowFlags = SDL_WINDOW_OPENGL | SDL_WINDOW_RESIZABLE | SDL_WINDOW_ALLOW_HIGHDPI;
    // windowed keeps the frame; borderless/fullscreen hide it anyway. The
    // image splash additionally forces frameless: a black title bar over the
    // static picture looks broken - the frame comes back after loading.
    if (windowMode != 1 || splashStyle == 0) {
        windowFlags |= SDL_WINDOW_BORDERLESS;
    }
    // Image splash is a free-floating PNG, and the glass background is a
    // see-through whole window: both need DWM per-pixel transparency
    // (DwmExtendFrameIntoClientArea with -1 margins) so the pixels the GL frame
    // leaves with alpha < 255 blend with the desktop instead of a black
    // backdrop. The GL frames decide opacity themselves: clearing alpha=0 shows
    // the desktop (blurred by Aero on Win7), clearing alpha=1 (the normal
    // background) is opaque, so this can stay on all run.
    // SDL2 has no transparent-window flag (that is SDL3), so do it manually.
    // The window framebuffer always gets an alpha channel: DwmExtendFrameInto-
    // ClientArea (below) makes the window blend per pixel, and both the image
    // splash and the "Aero glass" background rely on that. It has to be
    // requested before the context exists, so it cannot follow the setting -
    // without it, turning glass on at runtime would silently do nothing.
    // Non-glass runs ignore the extra channel entirely.
    SDL_GL_SetAttribute(SDL_GL_ALPHA_SIZE, 8);
    // Which of the "整块玻璃" variants is in force (设置 -> 玻璃实现, see AGENTS.md
    // 「窗口外观」). Non-const: the settings card changes it at runtime.
    int glassMode = std::clamp(userSettings.glassMode, 0, 2);
    // The frameless window only belongs to the Aero background: with anything else
    // the window has an opaque picture to show, and going frameless for it is a
    // window with no border for no reason (the startup call below passes enable=true
    // for the image splash whatever the background is). userSettings keeps the choice,
    // so switching the background back to glass restores it.
    if (userSettings.bgStyle != 2) {
        glassMode = 0;
    }
    // What the subclassed window procedure needs to know: 1 = "treat this window\n    // as frameless right now" (WM_NCCALCSIZE -> 0, WM_NCHITTEST does the rest).
    // Kept separate from glassMode because fullscreen must stay out of it: with the
    // non-client area gone, a window covering the screen would also cover the
    // taskbar.
    int noFrameMode = 0;
#ifdef _WIN32
    // CPSEKAI_GLASS_TOGGLE=<sec>: flip 玻璃实现 once, that many seconds in, through
    // exactly the call the settings card makes. Diagnosis only (see AGENTS.md) - it
    // exists because "切到自绘无框就崩" has to be reproducible without clicking
    // anything.
    const double glassToggleSec = std::getenv("CPSEKAI_GLASS_TOGGLE") != nullptr
        ? std::atof(std::getenv("CPSEKAI_GLASS_TOGGLE")) : -1.0;
    bool glassToggleDone = false;
#endif
#ifdef _WIN32
    // Windows SDK import libs are not part of the toolchain, so this is a
    // dynamic load. Also called again when the setting is toggled at runtime
    // (glass off = zero margins, which puts the frame back and makes the client
    // area opaque again).
    auto applyWindowTransparency = [](SDL_Window* target, bool enable) {
        SDL_SysWMinfo wmi;
        SDL_VERSION(&wmi.version);
        if (!SDL_GetWindowWMInfo(target, &wmi) || wmi.subsystem != SDL_SYSWM_WINDOWS) {
            return;
        }
        struct Margins
        {
            int left;
            int right;
            int top;
            int bottom;
        };
        using DwmExtendFn = long(__stdcall*)(HWND, const Margins*);
        if (HMODULE dwm = LoadLibraryA("dwmapi.dll")) {
            if (auto extend = reinterpret_cast<DwmExtendFn>(
                    reinterpret_cast<void*>(GetProcAddress(dwm, "DwmExtendFrameIntoClientArea"))); extend) {
                const Margins full{-1, -1, -1, -1};
                const Margins none{0, 0, 0, 0};
                const long hr = extend(wmi.info.win.window, enable ? &full : &none);
                platform::logf(platform::LogSystem, "[window] DwmExtendFrameIntoClientArea(%s) -> 0x%lX\n",
                    enable ? "-1 margins" : "no margins", static_cast<unsigned long>(hr));
            }
            FreeLibrary(dwm);
        }
        std::fflush(stdout);
        // Tried and rejected (2026-09-19): DWMWA_NCRENDERING_POLICY =
        // DWMNCRP_DISABLED as a cheap way to drop the frame. On Windows 7 it makes
        // DWM fall back to the Basic frame (no Aero at all), which is uglier than
        // the frame it was supposed to remove - removed, see AGENTS.md.
    };
#endif
    // 多人游玩: several windows with the same title are indistinguishable in
    // the taskbar (and impossible to address for a script), so the room puts
    // the player's name in it.
    const std::string windowTitle = partyLabel.empty() ? std::string("CppSekai")
                                                       : ("CppSekai - " + partyLabel);
    // 上次的窗口位置（设置 > 画面 只存了尺寸，这是另一半）。认这个位置的条件是它
    // 还落在**某块当前接着的显示器**上：副屏拔掉之后那个坐标就飘在屏幕外了，这种
    // 情况回落到居中，免得笔记本一拔扩展坞就开出一个看不见的窗口。
    // 判定用可用区（GetDisplayUsableBounds，避开了任务栏），并且只要求窗口左上角
    // 落在里面 —— 窗口比屏幕宽的时候（--width 2600 那种无头配方）不该被否掉。
    int windowX = SDL_WINDOWPOS_CENTERED;
    int windowY = SDL_WINDOWPOS_CENTERED;
    if (userSettings.windowX != -1 || userSettings.windowY != -1) {
        bool onScreen = false;
        const int displays = SDL_GetNumVideoDisplays();
        for (int d = 0; d < displays && !onScreen; ++d) {
            SDL_Rect usable{};
            if (SDL_GetDisplayUsableBounds(d, &usable) != 0) {
                continue;
            }
            onScreen = userSettings.windowX >= usable.x && userSettings.windowX < usable.x + usable.w
                && userSettings.windowY >= usable.y && userSettings.windowY < usable.y + usable.h;
        }
        if (onScreen) {
            windowX = userSettings.windowX;
            windowY = userSettings.windowY;
            platform::logf(platform::LogSystem, "[window] restoring position %d,%d\n", windowX, windowY);
        } else {
            platform::logf(platform::LogSystem, "[window] saved position %d,%d is not on any display - centring\n",
                userSettings.windowX, userSettings.windowY);
        }
        std::fflush(stdout);
    }
    SDL_Window* window = SDL_CreateWindow(
        windowTitle.c_str(),
        windowX, windowY,
        windowW, windowH,
        windowFlags);
    if (window == nullptr) {
        std::fprintf(stderr, "SDL_CreateWindow failed: %s\n", SDL_GetError());
        return 1;
    }

    // Window / taskbar icon, from icon.png next to the exe (or the repo root in
    // the dev layout). The *file* icon comes from the embedded resource
    // (app.rc); this is the one Windows uses while a window is open, and SDL's
    // default would otherwise be a generic application icon. Missing file is
    // not an error - the embedded one still shows in Explorer.
    {
        int iconW = 0;
        int iconH = 0;
        int iconChannels = 0;
        const std::string iconCandidates[] = {
            baseDir + "icon.png", baseDir + "..\\icon.png", std::string("icon.png")};
        for (const std::string& candidate : iconCandidates) {
            stbi_uc* pixels = stbi_load(candidate.c_str(), &iconW, &iconH, &iconChannels, 4);
            if (pixels == nullptr) {
                continue;
            }
            SDL_Surface* surface = SDL_CreateRGBSurfaceFrom(pixels, iconW, iconH, 32, iconW * 4,
                0x000000FFu, 0x0000FF00u, 0x00FF0000u, 0xFF000000u);
            if (surface != nullptr) {
                SDL_SetWindowIcon(window, surface);
                SDL_FreeSurface(surface);
                platform::logf(platform::LogSystem, "[window] icon %s (%dx%d)\n", candidate.c_str(), iconW, iconH);
                std::fflush(stdout);
            }
            stbi_image_free(pixels);
            break;
        }
    }
    // Fullscreen is entered right away for the classic splash - its dark
    // backdrop wants the whole screen from the first frame. The image splash
    // defers it: a window that covers the entire desktop loses the DWM
    // per-pixel transparency (Windows fullscreen optimizations take over), so
    // the alpha=0 clear that makes the splash background transparent turned
    // into an opaque black one and the boot picture appeared on a black
    // screen. The image splash therefore always runs in a plain borderless
    // window of the chosen size and the configured mode is applied once
    // loading is finished (see the end of the boot sequence below).
    if (windowMode == 2 && splashStyle != 0) {
        SDL_SetWindowFullscreen(window, SDL_WINDOW_FULLSCREEN_DESKTOP);
    }
    platform::logf(platform::LogSystem, "[window] %dx%d mode=%s\n", windowW, windowH,
        windowMode == 0 ? "borderless" : windowMode == 1 ? "windowed" : "fullscreen");
#ifdef _WIN32
    applyTouchFeedback(window, userSettings.hideTouchFeedback);
#endif
    bootLog("window created");
    SDL_GLContext glContext = SDL_GL_CreateContext(window);
    if (glContext == nullptr) {
        std::fprintf(stderr, "OpenGL 3.3 core unavailable: %s\n", SDL_GetError());
        return 1;
    }
    SDL_GL_MakeCurrent(window, glContext);
    SDL_GL_SetSwapInterval(1);
    bootLog("gl context");
    // Capability gate, before anything else touches the context (see the note
    // above "OpenGL capability gate"): a GL 1.1 context here is what turned
    // "no GPU" into a null-pointer crash with no window at all.
    int glMajor = 0;
    int glMinor = 0;
    queryGlVersion(glMajor, glMinor);
    if (const char* forced = std::getenv("CPSEKAI_FAKE_GL_VERSION")) {
        // Debug switch: pretend the context reports this version, so the refusal
        // path below can be exercised on a machine that does have a GPU.
        int fakeMajor = 0;
        int fakeMinor = 0;
        if (std::sscanf(forced, "%d.%d", &fakeMajor, &fakeMinor) == 2) {
            glMajor = fakeMajor;
            glMinor = fakeMinor;
        }
    }
    // Read once and kept outside the diagnostic block below: applyGlassWindowMode
    // warns with it when the player turns glass on for a framebuffer that has no
    // alpha channel (glass then renders as opaque black, see GPU-GLITCH.md).
    int framebufferAlpha = 0;
    {
        const char* glVersion = reinterpret_cast<const char*>(glGetString(GL_VERSION));
        const char* glRenderer = reinterpret_cast<const char*>(glGetString(GL_RENDERER));
        const char* glVendor = reinterpret_cast<const char*>(glGetString(GL_VENDOR));
        platform::logf(platform::LogRender, "[gl] %d.%d | version='%s' renderer='%s' vendor='%s'\n", glMajor, glMinor,
            glVersion != nullptr ? glVersion : "?",
            glRenderer != nullptr ? glRenderer : "?",
            glVendor != nullptr ? glVendor : "?");
        // The window is always created with an extended DWM frame (per-pixel
        // alpha compositing), so a frame whose alpha stays below 1 lets the
        // desktop bleed through and reads as "washed out". Whether that can
        // happen at all depends on the framebuffer actually having an alpha
        // channel, and that is the driver's call - SDL_GL_ALPHA_SIZE is a
        // request. Printing both numbers is what tells two machines apart when
        // one shows the wash and the other does not.
        int requestedAlpha = 0;
        SDL_GL_GetAttribute(SDL_GL_ALPHA_SIZE, &requestedAlpha);
        int framebufferDepth = 0;
        int maxTexture = 0;
        glGetIntegerv(0x0D55, &framebufferAlpha); // GL_ALPHA_BITS
        glGetIntegerv(0x0D56, &framebufferDepth); // GL_DEPTH_BITS
        glGetIntegerv(0x0D33, &maxTexture);       // GL_MAX_TEXTURE_SIZE
        platform::logf(platform::LogRender, "[gl] framebuffer alpha=%d (asked %d) depth=%d maxTexture=%d\n",
            framebufferAlpha, requestedAlpha, framebufferDepth, maxTexture);
        std::fflush(stdout);
    }
    const bool headlessRun = !screenshotPath.empty();
    if (glMajor < 3 || (glMajor == 3 && glMinor < 3)) {
        char buffer[768];
        std::snprintf(buffer, sizeof(buffer),
            "CppSekai 需要 OpenGL 3.3，而当前上下文只提供了 %d.%d。\n\n"
            "最常见的原因：显卡驱动没装（Windows 只给了「Microsoft 基本显示适配器」），"
            "或者在云主机 / 远程桌面 / 没有 3D 加速的虚拟机里运行。\n\n"
            "如果这台机器确实没有能用的显卡驱动，可以到发布页下载「无显卡补丁」"
            "（Mesa 软件渲染），解压到本程序所在的文件夹再启动。\n"
            "具体信息见程序目录下的 cppsekai.log。",
            glMajor, glMinor);
        reportGlRefusal(window, buffer, headlessRun);
        return 1;
    }
    // Paint the very first frame before any asset is loaded. Without it
    // Windows shows an unpainted window - and after a swap the compositor has
    // something to display even if the load below takes a while.
    if (splashStyle == 0 || glassBackground) {
        glClearColor(0.0f, 0.0f, 0.0f, 0.0f);
    } else {
        glClearColor(0.03f, 0.03f, 0.05f, 1.0f);
    }
    glClear(GL_COLOR_BUFFER_BIT);
    SDL_GL_SwapWindow(window);
#ifdef _WIN32
    // One place that decides what the window looks like right now: the DWM side
    // (transparency + NCR policy) and the frame removal are two halves of the same
    // setting and always move together. Called once here and again whenever 背景
    // 或 玻璃实现 changes in the settings.
    // Asked for from the settings card, done at the top of the next frame: removing
    // or restoring the non-client area fires a cascade of *synchronous* messages
    // (WM_NCCALCSIZE, WM_WINDOWPOSCHANGED, and on Windows 7 a WM_SIZE) and the
    // settings card is drawn from the middle of an ImGui frame - the worst place to
    // restructure the window. Park the request and service it before ImGui starts
    // the next frame.
    bool glassReapplyWanted = false;
    bool glassReapplyEnable = false;
    auto requestGlassWindowMode = [&](bool enable) {
        glassReapplyWanted = true;
        glassReapplyEnable = enable;
    };
    auto applyGlassWindowMode = [&](bool enable) {
        noFrameMode = (enable && glassMode == 2 && windowMode != 2) ? 1 : 0;
        applyWindowTransparency(window, enable);
        // WM_NCCALCSIZE only runs when the window box changes, so a runtime switch
        // has to ask for one - SWP_FRAMECHANGED is exactly that request.
        SDL_SysWMinfo wmi;
        SDL_VERSION(&wmi.version);
        if (SDL_GetWindowWMInfo(window, &wmi) && wmi.subsystem == SDL_SYSWM_WINDOWS) {
            SetWindowPos(wmi.info.win.window, nullptr, 0, 0, 0, 0,
                SWP_NOMOVE | SWP_NOSIZE | SWP_NOZORDER | SWP_FRAMECHANGED);
        }
        gCrashGlassMode = glassMode;
        platform::logf(platform::LogSystem, "[window] glass mode %d (%s), frameless %d, per-pixel alpha %s\n", glassMode,
            glassMode == 0 ? "extend frame only" :
            glassMode == 1 ? "DWM NCR off" : "own custom frame", noFrameMode,
            enable ? "on" : "off");
        // 开了玻璃却画不成玻璃的两种机器，日志里直接点名（不然只能看到一块黑板）：
        // 合成没开 = 透明像素被 GDI 涂黑；帧缓冲没 alpha 通道 = 清成 0 也被丢掉。
        if (enable && !aeroCompositionOn()) {
            platform::logf(platform::LogSystem, "[window] Aero glass asked for but DWM composition is off - it will render black\n");
        }
        if (enable && framebufferAlpha == 0) {
            platform::logf(platform::LogSystem, "[window] Aero glass asked for but the framebuffer has no alpha channel - it will render black\n");
        }
        std::fflush(stdout);
    };
    // DWM: the first swap above is what the compositor keeps until the game
    // draws over it, so this goes right after it.
    if (splashStyle == 0 || glassBackground) {
        applyGlassWindowMode(true);
    }
#endif

    std::string error;
    platform::Renderer renderer;

    // ImGui is created before the asset loads so the splash screen can draw a
    // frame between each loading stage. Init itself costs ~1 ms and nothing
    // else touches ImGui until the UI fonts are loaded below.
    IMGUI_CHECKVERSION();
    ImGui::CreateContext();
    ImGui::StyleColorsDark();
    ImGui_ImplSDL2_InitForOpenGL(window, glContext);
    // Over the backend's IME sink: it would reset the candidate window's position
    // on every frame (see setImeRectOnChange above).
    ImGui::GetPlatformIO().Platform_SetImeDataFn = setImeRectOnChange;
    // Never ignore this return value: on failure the backend leaves
    // io.BackendRendererUserData NULL and the very next NewFrame() dereferences
    // it. That is the 0xC0000005 at cppsekai.exe+0xDA3E7 in the "no GPU" report.
    if (!ImGui_ImplOpenGL3_Init("#version 330 core")) {
        reportGlRefusal(window,
            "OpenGL 初始化失败：无法加载 3.3 的函数入口点。\n\n"
            "这台机器的 OpenGL 驱动不完整，多半是没装显卡驱动，"
            "或者在云主机 / 远程桌面 / 没有 3D 加速的虚拟机里运行。\n\n"
            "没有可用显卡驱动的机器，可以到发布页下载「无显卡补丁」"
            "（Mesa 软件渲染），解压到本程序所在的文件夹再启动。",
            !screenshotPath.empty());
        return 1;
    }
    bootLog("imgui");
    // Splash frames are few and each one only costs a GPU submission - but
    // with vsync on every SDL_GL_SwapWindow would still block for a full
    // vblank, so run them unsynced and restore vsync once loading is done.
    SDL_GL_SetSwapInterval(0);

    // Static-image splash (splashStyle 0): load assets\splashscreen.png now,
    // while the GL context is live. Failure just falls back to the classic
    // splash. Size is queried from the GL texture to keep the aspect ratio.
    GLuint splashImg = 0;
    int splashImgW = 0, splashImgH = 0;
    if (splashStyle == 0) {
        splashImg = renderer.loadUiTexture(baseDir + "assets\\splashscreen.png", error);
        if (splashImg != 0) {
            glBindTexture(GL_TEXTURE_2D, splashImg);
            glGetTexLevelParameteriv(GL_TEXTURE_2D, 0, GL_TEXTURE_WIDTH, &splashImgW);
            glGetTexLevelParameteriv(GL_TEXTURE_2D, 0, GL_TEXTURE_HEIGHT, &splashImgH);
            glBindTexture(GL_TEXTURE_2D, 0);
        } else {
            std::fprintf(stderr, "warning: splashscreen.png missing, using classic splash (%s)\n",
                error.c_str());
            error.clear();
        }
    }

    // Draws one splash frame between loading stages. Classic style (1): dark
    // background, title, the stage label and a thin progress bar. Image style
    // (0): just splashscreen.png centered on the dark background. Both use
    // ImGui's default font (ASCII only - the CJK UI atlas is built later by
    // loadIntroFonts()).
    bool splashShown = false;
    auto drawSplash = [&](float progress, const char* label) {
        splashShown = true;
        ImGui_ImplSDL2_NewFrame();
        ImGui_ImplOpenGL3_NewFrame();
        ImGui::NewFrame();
        ImGuiIO& io = ImGui::GetIO();
        ImDrawList* dl = ImGui::GetBackgroundDrawList();
        if (splashImg != 0 && splashImgW > 0 && splashImgH > 0) {
            // Free-floating PNG: drawn at its native size, centered. No
            // background fill at all - the window is DWM-transparent, so the
            // picture's alpha shows the desktop directly.
            const ImVec2 p0(0.5f * (io.DisplaySize.x - splashImgW),
                0.5f * (io.DisplaySize.y - splashImgH));
            dl->AddImage(reinterpret_cast<ImTextureID>(static_cast<std::uintptr_t>(splashImg)),
                p0, ImVec2(p0.x + splashImgW, p0.y + splashImgH));
        } else {
        dl->AddRectFilled(ImVec2(0.0f, 0.0f), io.DisplaySize, IM_COL32(11, 12, 17, 255));
        const ImVec2 center(0.5f * io.DisplaySize.x, 0.44f * io.DisplaySize.y);
        ImFont* font = ImGui::GetFont();
        const char* title = "CppSekai";
        const float titleSize = 34.0f;
        const ImVec2 ts = font->CalcTextSizeA(titleSize, 4096.0f, 0.0f, title);
        dl->AddText(font, titleSize, ImVec2(center.x - 0.5f * ts.x, center.y - 0.5f * ts.y),
            IM_COL32(235, 238, 245, 255), title);
        const float labelSize = 14.0f;
        const ImVec2 ls = font->CalcTextSizeA(labelSize, 4096.0f, 0.0f, label);
        dl->AddText(font, labelSize, ImVec2(center.x - 0.5f * ls.x, center.y + 0.5f * ts.y + 18.0f),
            IM_COL32(150, 155, 170, 255), label);
        const float barW = std::min(420.0f, 0.5f * io.DisplaySize.x);
        const float barH = 6.0f;
        const ImVec2 b0(center.x - 0.5f * barW, center.y + 0.5f * ts.y + 46.0f);
        const ImVec2 b1(b0.x + barW, b0.y + barH);
        dl->AddRectFilled(b0, b1, IM_COL32(255, 255, 255, 26), 3.0f);
        const float fill = barW * progress;
        if (fill >= 1.0f) {
            dl->AddRectFilled(b0, ImVec2(b0.x + fill, b1.y), IM_COL32(64, 224, 188, 255), 3.0f);
        }
        } // classic splash branch
        ImGui::Render();
        int drawableW = 0, drawableH = 0;
        SDL_GL_GetDrawableSize(window, &drawableW, &drawableH);
        glViewport(0, 0, drawableW, drawableH);
        glClear(GL_COLOR_BUFFER_BIT);
        ImGui_ImplOpenGL3_RenderDrawData(ImGui::GetDrawData());
        SDL_GL_SwapWindow(window);
    };
    drawSplash(0.05f, "initializing");

    // Resolve bundled assets relative to the executable, not the CWD.
    const std::string assetDir = baseDir + "assets\\mmw";
    const std::string overlayDir = baseDir + "assets\\mmw\\overlay";
    const std::string seDir = baseDir + "assets\\se";
    // The result screen loops the game's own result track (see game/Result.cpp).
    const std::string resultBgmPath = baseDir + "assets\\ost\\BGM_LIVE_RESULT_2.mp3";
    // The tutorial's own track: it loops for as long as the story layer is on
    // screen, and the song-select preview is silenced meanwhile (see the
    // preview block further down).
    const std::string tutorialBgmPath = baseDir + "assets\\ost\\TUTORIAL.mp3";
    const std::string fxDir = baseDir + "assets\\fx";
    // Where the charts live: next to the exe when packaged, otherwise the
    // project's charts/ one level up (the usual build/ layout).
    std::vector<std::string> chartCandidates;
    if (!chartsDir.empty()) {
        chartCandidates.push_back(chartsDir);
    } else {
        chartCandidates.push_back(baseDir + "charts");
        chartCandidates.push_back(baseDir + "..\\charts");
        chartCandidates.push_back(std::string("charts"));
    }

    // Real pixel size of the client area, which is *not* windowW/windowH on a
    // display with a DPI scale factor (see the DPI block before SDL_Init). The
    // game composes in points, the GL viewport and the screenshot use pixels.
    int drawableW = windowW;
    int drawableH = windowH;
    SDL_GL_GetDrawableSize(window, &drawableW, &drawableH);
    if (!renderer.init(windowW, windowH, error)) {
        std::fprintf(stderr, "renderer init failed: %s\n", error.c_str());
        return 1;
    }
    renderer.resize(drawableW, drawableH);
    bootLog("renderer init");
    // Load just the stage first and show it: from here on the window shows
    // the pjsk background instead of a black rectangle while the rest of the
    // textures and the CJK font atlas are being built.
    if (renderer.loadSplash(assetDir, error)) {
        // The splash covers the whole load; the stage only becomes visible
        // when the main loop starts drawing.
        drawSplash(0.30f, "loading stage");
        bootLog("stage textures");
    } else {
        std::fprintf(stderr, "warning: splash load failed: %s\n", error.c_str());
        error.clear();
    }
    if (!renderer.loadAssets(assetDir, error)) {
        std::fprintf(stderr, "asset load failed: %s\n", error.c_str());
        return 1;
    }
    bootLog("assets");
    drawSplash(0.60f, "loading textures");
    // Both modes draw the core's own note-hit effects (assets/mmw/effect.png
    // driven by the embedded pjsk effect definitions). Autoplay lets the chart
    // timeline fire them; player mode turns that off and fires them from
    // game/Judgement, so a burst only shows for notes that were actually hit.
    renderer.setDrawCoreEffects(true);
    // "Aero glass" background: no background plate, alpha-0 clear, so the
    // window's empty pixels show the desktop instead. The window side of this
    // (alpha channel + DWM extended frame) is set up above.
    renderer.setTransparentBackground(glassBackground);

    if (!renderer.loadHud(overlayDir, error)) {
        std::fprintf(stderr, "warning: HUD load failed: %s\n", error.c_str());
        error.clear();
    }
    bootLog("hud textures");
    drawSplash(0.75f, "loading hud");
    // Dialog close X (dark cross on transparent, assets/mmw/ui/close.png).
    if (const platform::Renderer::HudSprite* closeSprite = renderer.hud("ui_close"); closeSprite != nullptr && closeSprite->id != 0) {
        ui::setCloseTexture(reinterpret_cast<ImTextureID>(static_cast<std::uintptr_t>(closeSprite->id)));
    }

    // PJSK style tap feedback (expanding ring + triangles) on every screen
    // except the play state. A missing asset only disables the effect.
    game::TapEffect tapEffect;

    // Tap feedback textures (assets/fx/tap_*.png). Failure is not fatal.
    if (!tapEffect.load(renderer, fxDir, error)) {
        std::fprintf(stderr, "warning: tap effect disabled (%s)\n", error.c_str());
        error.clear();
    }
    bootLog("tap effect");

    // 确定按钮的爆闪（2026-11-01）：原版 ScreenLayerFreeLiveCellPhone 的
    // PlayButtonEffect()，光晕 + 圆环 + 往外射的三角形。贴图跟 tapEffect 复用
    // 那两张（tap_flare / tap_tri），所以不增加包体。
    game::DecideBurst decideBurst;
    if (!decideBurst.load(renderer, fxDir, error)) {
        std::fprintf(stderr, "warning: decide burst disabled (%s)\n", error.c_str());
        error.clear();
    }

    // Ring behind the resume-countdown numbers (same tap_ring.png). Failure
    // is not fatal - the numbers draw without the halo.
    ImTextureID countdownRing = 0;
    if (const GLuint ringId = renderer.loadUiTexture(fxDir + "\\tap_ring.png", error); ringId != 0) {
        countdownRing = reinterpret_cast<ImTextureID>(static_cast<std::uintptr_t>(ringId));
    }
    error.clear();

    // ------------------------------------------------------------------
    // Chart core
    // ------------------------------------------------------------------
    core_api::init();
    core_api::resize(windowW, windowH, 1.0f);
    // Render size vs window size. Everything in the game (lanes, HUD, ImGui
    // layout, input) works in `windowW x windowH`; in the fixed-resolution
    // render mode that is the configured resolution and the picture is scaled
    // into the real window, letterboxed. `winPixelW/H` always hold the real
    // window *pixels* (the GL viewport and the screenshot), while the layout is
    // in DPI scaled points (`windowW x windowH`) - the two are equal at 100%
    // display scaling and differ by the scale factor above that.
    int winPixelW = drawableW;
    int winPixelH = drawableH;
    int winCanvasW = windowW;
    int winCanvasH = windowH;
    auto applyRenderMode = [&]() {
        if (userSettings.renderScale == 1) {
            renderer.setRenderTargetSize(std::max(320, resW), std::max(240, resH));
        } else {
            renderer.setRenderTargetSize(0, 0);
        }
        windowW = renderer.width();
        windowH = renderer.height();
        winCanvasW = renderer.windowWidth();
        winCanvasH = renderer.windowHeight();
        core_api::resize(windowW, windowH, 1.0f);
        // 日志降频（2026-11-01）：拖边框改窗口大小时，这条路每帧都被
        // SIZE_CHANGED 拽进来一次 —— 一次 1.5 s 的缩放就写 24 行 + 24 次
        // fflush，白送的磁盘 IO（日志开关全开时尤其明显，而且这条本身在
        // 拖动中刷屏，帮不上排查）。只有数值真的变了才打一行。
        static int lastLoggedW = -1;
        static int lastLoggedH = -1;
        static int lastLoggedCanvasW = -1;
        static int lastLoggedCanvasH = -1;
        static int lastLoggedPixelW = -1;
        static int lastLoggedMode = -1;
        static Uint64 lastLoggedAt = 0;
        const int renderedMode = static_cast<int>(userSettings.renderScale);
        // 拖边框时尺寸每帧都在变，光比数值等于没降频 —— 再加一道 250ms 的时间闸，
        // 拖动一秒最多 4 行。启动那一次不受影响（lastLoggedAt 从 0 起步）。
        const Uint64 nowLoggedAt = SDL_GetTicks64();
        const bool sizeChanged = winPixelW != lastLoggedPixelW || windowW != lastLoggedW
            || windowH != lastLoggedH || winCanvasW != lastLoggedCanvasW
            || winCanvasH != lastLoggedCanvasH || renderedMode != lastLoggedMode;
        if (sizeChanged && (lastLoggedAt == 0 || nowLoggedAt - lastLoggedAt >= 250)) {
            lastLoggedAt = nowLoggedAt;
            lastLoggedW = windowW;
            lastLoggedH = windowH;
            lastLoggedCanvasW = winCanvasW;
            lastLoggedCanvasH = winCanvasH;
            lastLoggedPixelW = winPixelW;
            lastLoggedMode = renderedMode;
            platform::logf(platform::LogSystem, "[window] window=%dx%d points=%dx%d render=%dx%d scaleMode=%s dpi=%.2f\n",
                winPixelW, winPixelH, winCanvasW, winCanvasH, windowW, windowH,
                userSettings.renderScale == 1 ? "fixed" : "window",
                winCanvasW > 0 ? static_cast<float>(winPixelW) / static_cast<float>(winCanvasW) : 1.0f);
            std::fflush(stdout);
        }
    };
    applyRenderMode();

    if (tapFxHold) {
        // Two held-press states at different ages: the ripple loops every 0.45s
        // and shards keep spawning at 6/s, so age changes what you see.
        tapEffect.setFrozen(true);
        tapEffect.debugHoldAt(static_cast<float>(windowW) * 0.30f,
            static_cast<float>(windowH) * 0.50f, tapFxAge);
        platform::logf(platform::LogPlay, "[tap-fx] held press frozen at %.2fs\n", static_cast<double>(tapFxAge));
        std::fflush(stdout);
    } else if (tapFxTest) {
        // Three real bursts side by side, all frozen at --tap-fx-age. The
        // particle sizes are Random Between Two Curves, so one burst alone is
        // not representative - three of them show the spread. Each burst gets
        // its own seed because mNextSeed advances per spawn.
        tapEffect.setFrozen(true);
        const float xs[3] = {0.22f, 0.50f, 0.78f};
        for (int i = 0; i < 3; ++i) {
            tapEffect.spawnAt(static_cast<float>(windowW) * xs[i],
                static_cast<float>(windowH) * 0.5f, tapFxAge);
        }
        platform::logf(platform::LogPlay, "[tap-fx] 3 bursts frozen at %.2fs\n", static_cast<double>(tapFxAge));
        std::fflush(stdout);
    }

    // Player mode drives the core's hit effects from the judgement engine
    // instead of letting the chart timeline fire them (autoplay).
    core_api::setEffectAutoplay(autoPlay);
    // 弱化打击特效 (settings > 画面): only the basic hit layer is spawned.
    core_api::setSimpleEffect(simpleEffects);
    platform::logf(platform::LogSystem, "[settings] simple effects %s\n", simpleEffects ? "on" : "off");
    bootLog("chart core");
    drawSplash(0.85f, "preparing");

    // ------------------------------------------------------------------
    // Audio
    // ------------------------------------------------------------------
    platform::AudioEngine audio;
    if (!audio.init(error)) {
        std::fprintf(stderr, "audio init failed: %s\n", error.c_str());
        return 1;
    }
    bootLog("audio device");
    if (!audio.loadSe(seDir, error)) {
        std::fprintf(stderr, "warning: SE load failed: %s\n", error.c_str());
        error.clear();
    }
    // Music master volume from the settings (BGM slider). Set before the first
    // loadMusic / startPreview so the very first track already obeys it.
    audio.setBgmVolume(userSettings.bgmVolume);
    // UI sound effects (click / select / level_choose / window_open / close).
    // Requests are queued by the widgets and resolved once per frame below; the
    // base gain is scaled by the same SE volume the hit sounds use.
    ui::bindSe(&audio, 0.8f * seVolume);
    bootLog("audio");
    drawSplash(0.92f, "loading audio");

    // ------------------------------------------------------------------
    // Judgement
    // ------------------------------------------------------------------
    game::JudgementEngine judgement;
    // Starting life is a user setting (settings > 判定 > 初始血量) and the engine
    // seeds every session from its own copy on reset(), so it is pushed once here
    // and again whenever the slider moves.
    judgement.setInitialLife(userSettings.initialLife);
    // 卡组综合力 (settings > 判定 > 综合力): the score is linear in it, so this
    // is the one knob that scales every note's value (see MV2D-SCORE.md 2.1).
    judgement.setTeamPower(userSettings.deckPower);
    platform::logf(platform::LogSystem, "[settings] initialLife setting=%.0f engine=%.0f\n", userSettings.initialLife,
        judgement.initialLife());
    std::fflush(stdout);

    // Apply the persisted judgement settings before anything is judged.
    {
        game::JudgementWindows windows;
        windows.perfectMs = userSettings.perfectMs;
        windows.greatMs = userSettings.greatMs;
        windows.goodMs = userSettings.goodMs;
        windows.badMs = userSettings.badMs;
        windows.missAfterMs = userSettings.linkBadMiss ? userSettings.badMs : userSettings.missMs;
        windows.holdTailGraceMs = userSettings.holdTailGraceMs;
        windows.holdStartGraceMs = userSettings.holdStartGraceMs;
        judgement.setWindows(windows);
        judgement.setStrictFlick(userSettings.strictFlick);
        judgement.setFlickAsTap(flickAsTapGiven || userSettings.flickAsTap);
        // One line that says exactly what is in force, so a "the judgement feels\n        // wrong" report can be checked against the numbers without opening the
        // dialog. missAfter is what an untouched note waits for.
        platform::logf(platform::LogSystem, "[settings] windows perfect=%.0f great=%.0f good=%.0f bad=%.0f missAfter=%.0f "
                    "holdTail=%.0f holdStart=%.0f linked=%d\n",
            windows.perfectMs, windows.greatMs, windows.goodMs, windows.badMs, windows.missAfterMs,
            windows.holdTailGraceMs, windows.holdStartGraceMs, userSettings.linkBadMiss ? 1 : 0);
        // 手台 / 空键 Flick 也打一行：接上手台发现"按了没反应"时，先看这里是
        // 不是 off（以及 Flick 绑的是哪个键）。2026-12-09 起这两个功能在界面上
        // 藏了、行为也停了（kShowChuniPadUi），所以这里打的是**实际生效**的值：
        // 老存档里开着的 chuniPad / 绑过的 flickKey 会打 0 / none，值本身还在
        // userdata.json 里，开关回来它才重新算数。
        platform::logf(platform::LogSystem, "[settings] chunithm pad=%d flickKey=%s\n",
            (kShowChuniPadUi && userSettings.chuniPad) ? 1 : 0,
            (kShowChuniPadUi && userSettings.flickKey != 0)
                ? SDL_GetKeyName(static_cast<SDL_Keycode>(userSettings.flickKey))
                : "none");
        // 演出能量单独一行：结算经验 = 评级经验 x 这个倍率，"打了一首歌经验不对"
        // 第一眼看它。倍率的来历见 game::liveBonusExpMultiplier。
        platform::logf(platform::LogSystem, "[settings] live bonus %d -> exp x%.0f\n",
            userSettings.liveBonus, game::liveBonusExpMultiplier(userSettings.liveBonus));
        std::fflush(stdout);
    }

    // Play results (cleared / full combo) + song select UI assets.
    // setSelectAssetDir expects the assets root; SongSelect appends "select\\".
    // `scores` was already loaded from userdata.json near the top of main().
    game::setSelectAssetDir(baseDir + "assets");
    if (!selectLangArg.empty()) {
        game::setSelectLanguage(selectLangArg);
    }

    // Story layer: frames + tutorial script. A missing/malformed script is a
    // warning, not a failed launch - the game has to be playable without it.
    {
        std::string storyError;
        if (!story::load(renderer, baseDir + "assets", storyError))
        {
            platform::logf(platform::LogStory, "[story] disabled: %s\n", storyError.c_str());
            std::fflush(stdout);
        }
    }

    // Player level chip glyph (assets/select/level.png). Missing is harmless:
    // the chip falls back to a drawn note.
    if (const GLuint levelIcon = renderer.loadUiTexture(baseDir + "assets\\select\\level.png", error);
        levelIcon != 0) {
        ui::setLevelIconTexture(reinterpret_cast<ImTextureID>(static_cast<std::uintptr_t>(levelIcon)));
    } else {
        platform::logf(platform::LogRender, "[ui] no level icon (%s)\n", error.c_str());
        error.clear();
    }

    // ------------------------------------------------------------------
    // Song-select backdrop: the user's desktop wallpaper, blurred, when the
    // setting asks for it. The GL context is live here and re-loading only
    // happens when the setting changes, so the boot stays fast for everyone
    // who keeps the built-in gradient.
    // ------------------------------------------------------------------
    GLuint backdropTex = 0;
    int backdropW = 0;
    int backdropH = 0;
    std::string backdropKey;
    bool backdropReported = false;
    auto refreshSelectBackdrop = [&]() {
        // Glass mode draws no wash at all in the song select (the wallpaper and
        // the built-in gradient both go away); the floating shapes stay.
        game::setSelectTransparentBackground(userSettings.bgStyle == 2);
        if (userSettings.bgStyle != 1) {
            game::setSelectBackdrop(0, 0, 0, 0.0f);
            return;
        }
#ifdef _WIN32
        const std::string path = windowsWallpaperPath();
#else
        const std::string path;
#endif
        if (path.empty()) {
            if (!backdropReported) {
                backdropReported = true;
                platform::logf(platform::LogSelect, "[bg] no desktop wallpaper found, keeping the built-in background\n");
            }
            game::setSelectBackdrop(0, 0, 0, 0.0f);
            return;
        }
        const std::string key = path + "|" + std::to_string(userSettings.bgBlur);
        if (key != backdropKey) {
            std::string bgError;
            const GLuint tex = renderer.loadBackdropTexture(path, userSettings.bgBlur, backdropW,
                backdropH, bgError);
            if (tex != 0) {
                if (backdropTex != 0) {
                    glDeleteTextures(1, &backdropTex);
                }
                backdropTex = tex;
                backdropKey = key;
                platform::logf(platform::LogSelect, "[bg] wallpaper '%s' -> %dx%d texture (blur %.2f)\n", path.c_str(),
                    backdropW, backdropH, static_cast<double>(userSettings.bgBlur));
                std::fflush(stdout);
            } else {
                platform::logf(platform::LogSelect, "[bg] %s\n", bgError.c_str());
                std::fflush(stdout);
                game::setSelectBackdrop(0, 0, 0, 0.0f);
                return;
            }
        }
        game::setSelectBackdrop(backdropTex, backdropW, backdropH, userSettings.bgDim);
    };
    refreshSelectBackdrop();

    // Official per-difficulty levels (see game::loadMusicLevels). unipjsk
    // scores ship with an empty "#PLAYLEVEL", so without this the song select
    // can only show "-" on every difficulty pad.
    for (const std::string& candidate :
        {baseDir + "music-levels.json", baseDir + "..\\music-levels.json",
            std::string("music-levels.json")}) {
        std::ifstream probe(candidate, std::ios::binary);
        if (probe.good()) {
            probe.close();
            game::loadMusicLevels(candidate);
            break;
        }
    }

    // Official readings + titles (musics.json): "sort by name" and the aiueo
    // grouping use the reading, and the title fills in charts whose #TITLE is
    // empty (unipjsk writes none, so the list would read "0018 master").
    // Optional - a missing file just means title-based sorting.
    for (const std::string& candidate :
        {baseDir + "musics.json", baseDir + "..\\musics.json", std::string("musics.json")}) {
        std::ifstream probe(candidate, std::ios::binary);
        if (probe.good()) {
            probe.close();
            game::loadMusicMaster(candidate);
            break;
        }
    }

    // Official vocal versions (music-vocals.json, next to musics.json). The
    // song select grows a version switcher for songs that have more than one
    // version's mp3 sitting next to the chart; without the table there is no
    // switcher, everything else works the same.
    // ⚠ 少一张表的后果不止"没有切换栏"：表里给的是各个版本的 asset 名
    // （se_0138_01.mp3 …），没有它时 SongSelect 只能靠文件名兜底（findOfficialAudio）。
    // build.sh 以前就漏复制这张，于是只有官方音频的谱面**一首都没有 BGM**
    // （选曲试听 + 演奏全静音，SE 照响）—— 2026-12-04 的「Win7 没 BGM」报告。
    // 现在两半都修了：build.sh 复制，代码也有兜底；这里留一行日志，免得再静默。
    {
        bool vocalsTable = false;
        for (const std::string& candidate :
            {baseDir + "music-vocals.json", baseDir + "..\\music-vocals.json",
                std::string("music-vocals.json")}) {
            std::ifstream probe(candidate, std::ios::binary);
            if (probe.good()) {
                probe.close();
                game::loadMusicVocals(candidate);
                vocalsTable = true;
                break;
            }
        }
        if (!vocalsTable) {
            platform::logf(platform::LogSelect,
                "[select] no music-vocals.json - no vocal switcher, BGM falls back to the file names\n");
            std::fflush(stdout);
        }
    }

    // 原作的 musicCategories（music-categories.json，master 表导出，见
    // .workbuddy/tools/gen_music_categories.py）。选曲「絞り込み」的 MV 那一段
    // 靠它：3DMVあり / 2DMVあり / 原曲MVあり / MVなし。缺文件就整段失效（全都不
    // 过滤），和原作在表不可用时 BuildCategories 返回空表是同一个行为。
    for (const std::string& candidate :
        {baseDir + "music-categories.json", baseDir + "..\\music-categories.json",
            std::string("music-categories.json")}) {
        std::ifstream probe(candidate, std::ios::binary);
        if (probe.good()) {
            probe.close();
            game::loadMusicCategories(candidate);
            break;
        }
    }

    // Community song aliases (music-aliases.json, next to the two tables
    // above). Sourced from the public HarukiBot API - see
    // .workbuddy/tools/fetch_music_aliases.py. Also optional: it only widens
    // what the search box accepts.
    for (const std::string& candidate :
        {baseDir + "music-aliases.json", baseDir + "..\\music-aliases.json",
            std::string("music-aliases.json")}) {
        std::ifstream probe(candidate, std::ios::binary);
        if (probe.good()) {
            probe.close();
            game::loadMusicAliases(candidate);
            break;
        }
    }

    // Collaboration labels (music-collabs.json, generated from the official
    // master musicCollaborations table). Optional: without it the phone panel
    // simply shows no collaboration ribbon. The MV badges themselves come from
    // the mv/ folder next to the charts - no table for those.
    for (const std::string& candidate :
        {baseDir + "music-collabs.json", baseDir + "..\\music-collabs.json",
            std::string("music-collabs.json")}) {
        std::ifstream probe(candidate, std::ios::binary);
        if (probe.good()) {
            probe.close();
            game::loadMusicCollabs(candidate);
            break;
        }
    }

    // ------------------------------------------------------------------
    // UI fonts
    // ------------------------------------------------------------------
    game::loadIntroFonts();
    bootLog("fonts");
    // The splash frames rendered with the default font atlas, so the GL
    // backend still owns that old font texture. Drop it - the next NewFrame
    // rebuilds it from the real UI fonts (without this, glyph UVs sample the
    // stale texture and every label garbles).
    if (splashShown) {
        ImGui_ImplOpenGL3_DestroyDeviceObjects();
        SDL_GL_SetSwapInterval(1); // splash frames ran vsync-free; back to vsync
        drawSplash(1.0f, "ready");
        // The image splash forced the window frameless (see windowFlags).
        // Loading is done, so hand the window over to the configured mode:
        // restore the frame for windowed, or finally go fullscreen (deferred
        // on purpose - see SDL_CreateWindow above: a window covering the whole
        // desktop cannot stay DWM-transparent, so the boot splash must never
        // be fullscreen).
        if (splashStyle == 0) {
            if (windowMode == 1) {
                SDL_SetWindowBordered(window, SDL_TRUE);
                // SDL_SetWindowBordered re-applies a caption but NOT the resize
                // frame (WS_THICKFRAME), so the image splash left a window that
                // looked normal and could not be dragged by its edges.
                SDL_SetWindowResizable(window, SDL_TRUE);
            } else if (windowMode == 2) {
                SDL_SetWindowFullscreen(window, SDL_WINDOW_FULLSCREEN_DESKTOP);
            }
#ifdef _WIN32
            // The image splash is the only reason the DWM frame was extended at
            // boot: its PNG has to blend with the desktop. Loading is over, so
            // unless the background really is the Aero glass one, hand the window
            // an opaque surface back. Leaving it extended means the whole session
            // runs through DWM's per-pixel compositor, where every pixel the GL
            // frame leaves below alpha 1 blends with the desktop - that is the
            // washed-out look, and it shows up on one machine but not another
            // simply because whether the framebuffer carries an alpha channel at
            // all is the driver's call (see GPU-GLITCH.md).
            if (!glassBackground) {
                applyGlassWindowMode(false);
            }
#endif
        }
    }

    // ------------------------------------------------------------------
    // Windows system media integration (SMTC + taskbar progress)
    // ------------------------------------------------------------------
    platform::SystemMedia systemMedia;
    systemMedia.init(window);
    if (!userSettings.reportSmtc) {
        // Turned off in the settings: never become the active media session,
        // so Windows keeps showing whatever it showed before.
        systemMedia.setReporting(false);
    }

    // ------------------------------------------------------------------
    // Song list / session
    // ------------------------------------------------------------------
    std::vector<game::ChartEntry> entries;
    // ------------------------------------------------------------------
    // Chart scan. Every candidate folder is scanned and merged, not just the
    // first one that has something: the downloader writes to <exe>\charts
    // while an older library may still sit in ..\charts, and both have to be
    // visible at once. A chart that exists in two folders is listed once (the
    // earlier candidate wins). `chartsDir` is the folder the downloader's
    // "play this now" hand-off (--select-id) and the empty-state hint use.
    // ------------------------------------------------------------------
    auto chartFileKey = [](const std::string& path) {
        const size_t cut = path.find_last_of("\\/");
        return cut == std::string::npos ? path : path.substr(cut + 1);
    };
    auto scanAllChartDirs = [&]() {
        std::vector<game::ChartEntry> found;
        std::set<std::string> seen;
        for (const std::string& candidate : chartCandidates) {
            std::vector<game::ChartEntry> scanned = game::scanChartFolder(candidate);
            // Remember the first candidate that had anything: this used to be
            // found by scanning every candidate a *second* time further down,
            // which doubled the whole chart scan for nothing (~1.3 s on a
            // 700-chart library).
            if (!scanned.empty() && chartsDir.empty()) {
                chartsDir = candidate;
            }
            for (game::ChartEntry& entry : scanned) {
                const std::string key = chartFileKey(entry.susPath);
                if (key.empty() || !seen.insert(key).second) {
                    continue;
                }
                found.push_back(std::move(entry));
            }
        }
        // Same ordering scanChartFolder() applies inside one folder: title (or
        // the file-name fallback) first, difficulty as the tiebreak.
        std::stable_sort(found.begin(), found.end(),
            [](const game::ChartEntry& a, const game::ChartEntry& b) {
                const std::string left = a.title.empty() ? a.displayName : a.title;
                const std::string right = b.title.empty() ? b.displayName : b.title;
                if (left != right) {
                    return left < right;
                }
                return a.difficulty < b.difficulty;
            });
        return found;
    };

    std::vector<game::ChartEntry>& chartEntries = entries;
    chartEntries = scanAllChartDirs();

    // ------------------------------------------------------------------
    // 任务栏跳转列表（右键任务栏图标那份菜单）：收藏 + 最近播放。
    //
    // 每条都是一个 `--sus <谱面>` 的快捷方式，所以曲子路径必须还在（rebuildJumpList
    // 会跳过已经不存在的）。启动扫完谱面建一次、退出前再建一次（把这一局新加进去的
    // 最近播放、以及新收藏带进去）。--screenshot 不碰它 —— 那会改用户的任务栏。
    // ------------------------------------------------------------------
    auto syncJumpList = [&]() {
#ifdef _WIN32
        if (exePathW.empty()) {
            return;
        }
        // 按 musicId / 路径在扫描出来的列表里找谱面，取第一条（同一首的多个难度里
        // 扫描顺序的第一个），标题用曲名、副标题用难度。
        auto toEntry = [&](const game::ChartEntry& chart) {
            platform::shell::JumpEntry item;
            item.title = path_utf8::widen(chart.title.empty() ? chart.displayName : chart.title);
            item.susPath = path_utf8::widen(chart.susPath);
            item.detail = path_utf8::widen(chart.difficulty);
            return item;
        };
        std::vector<std::pair<std::wstring, std::vector<platform::shell::JumpEntry>>> categories;
        std::vector<platform::shell::JumpEntry> favorites;
        for (int musicId : userSettings.favoriteMusicIds) {
            for (const game::ChartEntry& chart : entries) {
                if (chart.musicId != musicId || chart.susPath.empty()) {
                    continue;
                }
                favorites.push_back(toEntry(chart));
                break;
            }
            if (favorites.size() >= 5) {
                break;
            }
        }
        std::vector<platform::shell::JumpEntry> recent;
        for (const std::string& recentPath : userSettings.recentSusPaths) {
            for (const game::ChartEntry& chart : entries) {
                if (chart.susPath != recentPath || chart.susPath.empty()) {
                    continue;
                }
                recent.push_back(toEntry(chart));
                break;
            }
            if (recent.size() >= 5) {
                break;
            }
        }
        if (!favorites.empty()) {
            categories.emplace_back(L"收藏", favorites);
        }
        if (!recent.empty()) {
            categories.emplace_back(L"最近播放", recent);
        }
        if (categories.empty()) {
            return; // 两个都空：别去碰列表（也别把系统自己那部分清掉）
        }
        platform::shell::rebuildJumpList(exePathW, categories);
#endif
    };

    if (screenshotPath.empty()) {
        syncJumpList();
    }
    if (chartsDir.empty()) {
        chartsDir = chartCandidates.front();
    }
    bootLog("chart scan");
    platform::logf(platform::LogSelect, "[select] %d chart(s) under %s\n", static_cast<int>(entries.size()), chartsDir.c_str());
    if (entries.empty()) {
        platform::logf(platform::LogSelect, "[select] no .sus found. Looked in:\n");
        for (const std::string& candidate : chartCandidates) {
            platform::logf(platform::LogSelect, "[select]   %s\n", candidate.c_str());
        }
    }
    // 谱面列表的每曲状态（成绩 + 收藏）重新贴一遍。entries 在多条路径上会被重建
    // （首次扫描 / F5 重扫 / 换 profile），收藏跟着一起刷，免得哪条路径漏掉 ——
    // 漏掉的表现就是"收藏过一会儿自己没了"。
    const auto refreshEntryFlags = [&]() {
        game::applyScores(entries, scores);
        game::applyFavorites(entries, userSettings.favoriteMusicIds);
    };
    refreshEntryFlags();
    int selected = entries.empty() ? -1 : 0;
    if (selectMusicId > 0) {
        // --select-id <id>: park the list on that song (used by screenshots and
        // by the chart downloader's "play this" hand-off).
        for (size_t i = 0; i < entries.size(); ++i) {
            if (entries[i].musicId == selectMusicId) {
                selected = static_cast<int>(i);
                                break;
            }
        }
    }
    std::string loadedCoverPath;
    // Jacket whose stage backdrop is currently installed ("" = the default
    // plate). A CPU composite is only worth redoing when the song changes.
    std::string stageBackgroundFor;
    // 落后超过这么多帧（60fps 下 1 秒）就认定解码追不上实时：还给曲绘
    // 底板并关掉解码器（见 MV pump 里的兜底）。见 mvTooHeavy。
    constexpr int kMvMaxLagFrames = 60;
    // 2D MV（设置 > 演出 > MV）：worker 线程 ffmpeg 解码，每解码出一帧
    // 就更新一次背景纹理。mvOpenedFor 记住已经为哪个谱面开过，避免每帧重开。
    platform::VideoPlayer mvPlayer;
    std::string mvOpenedFor;
    int mvShownFrame = -1;
    // How far the decoder still is from the frame this instant wants
    // (0 = caught up, -1 = nothing decoded yet). The MV is cut in whole only
    // when it is 0 (see the setBackgroundVideoMix call in the render loop):
    // a decoder that is still running through the file would otherwise be
    // revealed as the black texture it starts out as.
    int mvFrameLag = -1;
    // Sticky "the decoder has caught up at least once". A lag test alone would
    // drop the MV again once the stream ends (mFrame stops advancing, song time
    // does not, so the lag never returns to 0) - the last seconds of every song
    // would fall back to the plate.
    bool mvFrameCaughtUp = false;
    // 粘性「这首 MV 解不动」：落后兜底触发过一次就保持到底（本局不再切回
    // 视频，免得在视频和底板之间闪），换歌时重置。
    bool mvTooHeavy = false;
    // 开 MV 的时刻（uiClock）：解不动兜底的宽限期从这一刻算。
    double mvOpenedAtSec = 0.0;

    AppState state = (susPath.empty() && sonolusPath.empty()) ? AppState::Select : AppState::Play;
    Session session;
    // 窗口标题。跟着两样东西走：当前用户，和正在打的那首曲子。
    //   * 用户：设置 > 账户 随时能切 / 改名，标题停在启动时那个名字是"切了档案"在
    //     游戏外面唯一看得见的地方。只有多人游玩的窗口带名字 —— 单人窗口保持光秃秃的
    //     "CppSekai"，单实例那套"把已运行的窗口提到前台"就是靠它认的（见实例策略）。
    //   * 曲目：演奏中挂上「曲名 · 难度」。多开 / 任务栏缩略图 / Alt+Tab 就靠它分辨
    //     哪个窗口在打什么。
    // 定义放在这里（而不是建窗口那段）是因为要读 state / session —— lambda 的捕获在
    // 定义处就定死了。调用点是设置卡片里那两处 + 帧内每帧一次（见下面 runFrame）。
    const auto syncWindowTitle = [&]() {
        std::string title = "CppSekai";
        if (!partyLabel.empty()) {
            const std::string name = !partyName.empty() ? partyName : account.name;
            title += " - " + (name.empty() ? partyLabel : name);
        }
        if (state == AppState::Play && session.active && !session.intro.title.empty()) {
            title += " · " + session.intro.title;
            if (!session.entry.difficulty.empty()) {
                title += " · " + session.entry.difficulty;
            }
        }
        // Only set it when it actually changed. SDL_SetWindowTitle goes straight to
        // SetWindowTextW, and this is called on *every keystroke* in the account
        // card's text fields - on a frameless / DWM-extended window each of those
        // makes Windows re-evaluate the frame, which reads as a full-screen flash
        // per character. (Windowed mode hides it; that is why it took a while to
        // show up - and with 多人游玩 off the title never even changes.)
        // 也是因为这个提前返回，每帧调一次不心疼（曲目一变就跟着换）。
        static std::string currentTitle;
        if (title == currentTitle) {
            return;
        }
        currentTitle = title;
        SDL_SetWindowTitle(window, title.c_str());
    };
    bool beginSessionClockPending = false;
    bool restartDone = false; // --test-restart bookkeeping
    int restartIndex = 0;

    // Reports the current song to Windows (SMTC) and sizes the taskbar bar.
    double trackDurationSec = 0.0;
    // How long after the chart's last note the LIVE CLEAR banner is due. The
    // original fires it as soon as the chart is over - a moment for the ringing
    // tail and the hold release, not the instrumental outro the mp3 carries.
    // Used both by the trigger below and by the "[play] chart end" line.
    constexpr double kLiveClearDelaySec = 1.6;
    auto announceTrack = [&]() {
        if (!session.active) {
            return;
        }
        // 最近播放：喂任务栏那份跳转列表（见 syncJumpList）。放在这里是因为**所有**
        // "起了一局"的路径最后都会走到 announceTrack（选曲确定 / 拖放 / --sus 启动 /
        // 重试 / 多人开演），不用去四个调用点各写一遍。去重之后插到最前面，留 10 条。
        if (!session.entry.susPath.empty()) {
            std::vector<std::string>& recent = userSettings.recentSusPaths;
            recent.erase(std::remove(recent.begin(), recent.end(), session.entry.susPath),
                recent.end());
            recent.insert(recent.begin(), session.entry.susPath);
            if (recent.size() > 10) {
                recent.resize(10);
            }
        }
        const double musicLen = audio.musicDurationSec();
        double duration = 0.0;
        if (musicLen > 0.0) {
            duration = musicLen - audio.musicStartPos() - audio.userOffset();
        }
        if (duration <= 1.0) {
            duration = core_api::getChartEndTimeSec();
        }
        trackDurationSec = std::max(0.0, duration);
        // The chart's own end vs the track's - a wide gap is exactly the case the
        // end-of-song trigger has to handle (see the kAfterLastNoteSec comment).
        {
            const double chartEnd = core_api::getChartEndTimeSec();
            platform::logf(platform::LogPlay, "[play] chart end %.2fs, track %.2fs (banner at %.2fs)\n", chartEnd,
                trackDurationSec,
                chartEnd > 1.0 ? std::min(trackDurationSec - 0.15, chartEnd + kLiveClearDelaySec)
                               : trackDurationSec - 0.15);
            std::fflush(stdout);
        }
        // 多人游玩: the host is the one with the BGM, so it is the one Windows
        // should hear about - two windows announcing the same live fight over
        // the media widget and the taskbar bar.
        if (userSettings.reportSmtc && (!party.active() || party.isHost())) {
            systemMedia.setTrack(session.intro.title, session.entry.artist, trackDurationSec,
                session.entry.coverPath);
        }
    };
    if (state == AppState::Play) {
        game::ChartEntry entry;
        if (!sonolusPath.empty()) {
            // --sonolus：导入结果自己带 bgm / 曲绘 / 元数据，--bgm / --cover 仍然
            // 可以覆盖（和无损谱面的命令行习惯一致）。
            std::string importError;
            if (!game::sonolusChartEntry(sonolusPath, entry, importError)) {
                std::fprintf(stderr, "Sonolus import failed: %s\n", importError.c_str());
                return 1;
            }
            if (!bgmPath.empty()) {
                entry.bgmPath = bgmPath;
            }
            if (!coverPath.empty()) {
                entry.coverPath = coverPath;
            }
        } else {
            entry.susPath = susPath;
            entry.bgmPath = bgmPath;
            entry.coverPath = coverPath;
            game::resolveSidecars(entry); // picks up 0075.mp3 / jacket next to the chart
        }
        if (!startSession(session, entry, renderer, audio, judgement, noteSpeed, error)) {
            std::fprintf(stderr, "%s\n", error.c_str());
            return 1;
        }
        if (offsetGiven) {
            audio.setUserOffset(gUserOffsetSec);
        }
        announceTrack();
        beginSessionClockPending = true;
    }
    bootLog("ready (first frame up)");

    // ------------------------------------------------------------------
    // Main loop
    // ------------------------------------------------------------------
    // The opening card runs for a fixed 4s and the stage needs another 1.8s
    // to fade in, so the lead-in can never be shorter than that. A 多人游玩 run
    // replaces it with the host's value so every window's card lines up.
    const double baseLeadInSec = std::max(leadIn, static_cast<double>(game::kMinLeadInSec));
    double leadInSec = baseLeadInSec;
    bool paused = false;
    bool pauseDialogOpen = false; // pjsk style pause dialog (重试/放弃/继续演出)
    bool running = true;
    bool fullscreen = false;
    bool showDebug = showSettingsShot; // H / the musicsetting button on the song select
    if (profileShot) {
        game::debugOpenProfileCard(true);
    }
    if (filterShot) {
        game::debugOpenFilterCard(true);
    }
    if (selectMenuShot) {
        game::debugOpenMenuDrawer(true);
    }
    if (unitShot >= 0) {
        userSettings.unitTab = unitShot;
    }
    if (guessShot) {
        game::debugOpenGuessDialog(true);
    }
    if (singerPanelShot) {
        game::debugOpenSingerPanel(true);
    }
    Uint64 perfFreq = SDL_GetPerformanceFrequency();
    Uint64 perfStart = SDL_GetPerformanceCounter();

    // Clock without BGM (auto mode / missing audio): wall clock. In 多人游玩
    // this is also the follower's raw clock: armed on the instant the host
    // published, then steered onto the host's audio clock (see songClock()).
    auto wallSongTime = [&]() {
        return -leadInSec + static_cast<double>(SDL_GetPerformanceCounter() - perfStart) / static_cast<double>(perfFreq);
    };
    // `at` (a QPC value, 0 = right now) arms the clock on an absolute instant
    // instead of the current frame - that is what makes several windows reach
    // chart time 0 together.
    auto beginSessionClockAt = [&](Uint64 at) {
        perfStart = at != 0 ? at : SDL_GetPerformanceCounter();
        audio.start(leadInSec);
        // 设置 > 演奏 > 开始游戏时切换到英文输入法. Hooked here rather than at
        // each caller because this is the single place that means "a live is\n        // starting" - the song list, a room round and a retry all reach it, and
        // none of the previews do.
        if (userSettings.switchImeOnStart) {
            switchImeToAscii(window);
        }
    };
    auto beginSessionClock = [&]() { beginSessionClockAt(0); };

    std::vector<TouchTrack> touches;
    // ------------------------------------------------------------------
    // Raw touch trajectory (设置 > 判定 > 触摸轨迹日志 = userSettings.debugLog).
    //
    // The flick classifier only ever sees a finger whose *down* landed inside
    // the playfield - beginPointer() returns false for anything outside and
    // drops it without a word - and the move lines below are only written for
    // fingers it adopted. That makes the commonest "flick does not register on
    // this panel" report impossible to diagnose from flick_debug.log: you
    // cannot tell "the panel sent no motion events at all" from "the swipe
    // started an inch below the horizon".
    //
    // So every SDL finger event of a gesture is recorded here, *before* any of
    // that gating, with its own dt and the running sample count. What the panel
    // actually delivers then reads straight off the log: 3 samples across a
    // whole swipe, a 40 ms gap in the middle, y quantised to 20 px steps, or a
    // gesture that arrived as down+up only (no motion at all).
    // ------------------------------------------------------------------
    struct TrajTouch
    {
        SDL_FingerID id = 0;
        Uint32 lastMs = 0;
        Uint32 startMs = 0;
        int downX = 0;
        int downY = 0;
        int lastX = 0;
        int lastY = 0;
        int samples = 0;
        float dx = 0.0f; // running displacement, screen px (y positive = down)
        float dy = 0.0f;
        float peakSpeed = 0.0f; // px/s, straight-line between samples
        int maxGapMs = 0;       // longest silence inside the gesture
    };
    std::vector<TrajTouch> trajTouches;
    int trajPendingWrites = 0;
    const auto trajAppState = [&state]() -> const char* {
        switch (state) {
        case AppState::Play: return "play";
        case AppState::Select: return "select";
        case AppState::Result: return "result";
        }
        return "?";
    };
    // One line per raw event. Down / up flush so the log can be tailed while
    // the finger is still on the glass; moves are buffered (a 120 Hz panel
    // would otherwise turn the flush into the bottleneck of the input path).
    const auto trajRaw = [&](const char* kind, SDL_FingerID id, float xNorm, float yNorm, Uint32 ms) {
        if (!gFlickLog.enabled) {
            return;
        }
        const int x = static_cast<int>(xNorm * static_cast<float>(windowW));
        const int y = static_cast<int>(yNorm * static_cast<float>(windowH));
        if (std::strcmp(kind, "down") == 0) {
            TrajTouch t;
            t.id = id;
            t.lastMs = ms;
            t.startMs = ms;
            t.downX = t.lastX = x;
            t.downY = t.lastY = y;
            t.samples = 1;
            trajTouches.push_back(t);
            gFlickLog.write("[traj] down finger=%u state=%s s=(%d,%d)", static_cast<unsigned>(id),
                trajAppState(), x, y);
            gFlickLog.flush();
            return;
        }
        auto it = std::find_if(trajTouches.begin(), trajTouches.end(),
            [&](const TrajTouch& t) { return t.id == id; });
        if (std::strcmp(kind, "up") == 0) {
            if (it == trajTouches.end()) {
                // A lift-off whose down was never seen (the finger was already
                // down when the window got focus) - still worth a line.
                gFlickLog.write("[traj] up finger=%u state=%s s=(%d,%d) (no down seen)",
                    static_cast<unsigned>(id), trajAppState(), x, y);
                gFlickLog.flush();
                return;
            }
            // The lift-off position is a sample of its own: a short flick can
            // end before its last move arrives, and those are exactly the
            // pixels the gesture was made of.
            const float lastDx = static_cast<float>(x) - static_cast<float>(it->lastX);
            const float lastDy = static_cast<float>(y) - static_cast<float>(it->lastY);
            it->dx += lastDx;
            it->dy += lastDy;
            ++it->samples;
            const Uint32 gap = ms - it->lastMs;
            if (gap > 0) {
                const float speed =
                    std::sqrt(lastDx * lastDx + lastDy * lastDy) / (static_cast<float>(gap) / 1000.0f);
                it->peakSpeed = std::max(it->peakSpeed, speed);
                it->maxGapMs = std::max(it->maxGapMs, static_cast<int>(gap));
            }
            const Uint32 held = ms - it->startMs;
            gFlickLog.write("[traj] up finger=%u state=%s s=(%d,%d) samples=%d held=%ums dx=%.0f dy=%.0f "
                            "peak=%.0fpx/s maxGap=%ums",
                static_cast<unsigned>(id), trajAppState(), x, y, it->samples,
                static_cast<unsigned>(held), static_cast<double>(it->dx), static_cast<double>(it->dy),
                static_cast<double>(it->peakSpeed), it->maxGapMs);
            gFlickLog.flush();
            trajTouches.erase(it);
            return;
        }
        // move
        if (it == trajTouches.end()) {
            return;
        }
        const Uint32 gap = ms - it->lastMs;
        const float dx = static_cast<float>(x) - static_cast<float>(it->lastX);
        const float dy = static_cast<float>(y) - static_cast<float>(it->lastY);
        it->lastX = x;
        it->lastY = y;
        it->dx += dx;
        it->dy += dy;
        if (gap > 0) {
            const float speed = std::sqrt(dx * dx + dy * dy) / (static_cast<float>(gap) / 1000.0f);
            it->peakSpeed = std::max(it->peakSpeed, speed);
            it->maxGapMs = std::max(it->maxGapMs, static_cast<int>(gap));
        }
        it->lastMs = ms;
        ++it->samples;
        gFlickLog.write("[traj] move finger=%u s=(%d,%d) d=(%.0f,%.0f) gap=%ums", static_cast<unsigned>(id), x,
            y, static_cast<double>(dx), static_cast<double>(dy), static_cast<unsigned>(gap));
        if (++trajPendingWrites >= 32) {
            trajPendingWrites = 0;
            gFlickLog.flush();
        }
    };
    bool keyHeld[12] = {};
    std::array<float, LANE_COUNT> lanePress{};
    std::array<float, LANE_COUNT> laneHover{};
    double lastFrameDeltaSec = 0.0;
    // 左下角帧率显示（设置 → 画面 → 显示帧率）用的采样值：每 0.25 s 采一次瞬时帧率。
    // 逐帧刷新数字跳得读不出来，固定间隔采样比指数平滑简单，也不会像平滑那样在启动
    // 首帧（delta 是"从 perfCounter 初始化到首帧"的整段时间）上留一个假值。
    double fpsDisplay = 0.0;
    double fpsNextSampleSec = 0.0;
    Uint64 lastFrameCounter = SDL_GetPerformanceCounter();
    SDL_Event event;

    // ------------------------------------------------------------------
    // 多人游玩 runtime state (see platform/Party.hpp).
    //
    // The host - the first window - owns the room: it picks the song (as it
    // moves the list cursor the song is published, so every other window's
    // phone panel follows), decides when the live starts, and is the only one
    // with a decoded BGM. Everybody else runs the same chart with the BGM muted
    // and their clock derived from the host's: the same QPC start instant (QPC
    // is machine-wide, so "start at T" means the same for every window), then a
    // slow correction onto the host's published audio clock. The correction is
    // capped at 3% of speed, i.e. invisible, and is what keeps the windows
    // locked together even when the host's audio device takes a few ms to
    // actually start.
    //
    // 确定 is the room's one button: the host locks/publishes the song with it,
    // a member marks itself ready with it, and the live starts only once *every*
    // player in the round has pressed it - there is deliberately no way for the
    // host to start over somebody's head. Hence the flags below.
    // ------------------------------------------------------------------
    game::ChartEntry mpEntry;   // the chart this window plays in the room
    int mpEntryIndex = -1;      // its index in `entries` (host side)
    int mpMyDifficulty = -1;    // canonical difficulty index picked in the room
    bool mpConfirmed = false;   // this window pressed 确定 for the current song
    bool mpPublished = false;   // host: the focused song is already published
    std::string mpPublishedKey; // host: the chart file name it published
    int mpSeenLockEpoch = -1;   // last song lock this window reacted to
    int mpSeenChargeEpoch = -1; // last start this window loaded a chart for
    int mpConfirmedEpoch = -1;  // host: the lock epoch its 确定 belongs to
    bool mpStartPending = false;
    // Host: the charge epoch whose start instant this window has already armed,
    // and when the loading phase opened. The epoch guards the arming block
    // against re-arming every frame (which would push the instant forward for
    // ever); the timestamp is the stall watchdog, so one window that never
    // finishes loading cannot hold the room on the song list for good.
    int mpArmedEpoch = -1;
    Uint64 mpChargeStartCounter = 0;
    bool mpFollowing = false;   // member without BGM: follow the host's clock
    bool mpClockSynced = false;
    double mpClockOffset = 0.0;
    bool mpHostPaused = false;
    double mpFrozenTime = 0.0;
    // Host-side freeze for a chart whose clock is the wall clock (no BGM): the
    // pause has to hold *this* window's time still as well, because this is the
    // value it publishes for the members to follow.
    bool mpHostFreezeValid = false;
    double mpHostFreezeTime = 0.0;
    std::string mpStatus;       // room status line (banner + phone panel)
    std::string mpAvatarPublished; // last avatar path written to this seat
    double frameSongTime = 0.0; // this frame's chart clock, resolved once
    // --party-auto bookkeeping: the host's 确定 fires 1.8s in (the song list has
    // settled by then), a member picks its difficulty one second after the
    // host's song shows up.
    bool partyAutoConfirmed = false;
    double partyAutoAtSec = 1.8;
    double partyAutoMemberAt = 0.0;
    // --party-auto: when the final page is up, press 开始 once it has settled.
    double partyAutoStartAt = -1.0;
    bool partyAutoContinued = false; // --party-auto: 继续 on the result screen
    bool chartDlTestFired = false;   // --chartdl-test: the auto-press ran once
    bool dropTestFired = false;      // --drop-test: the synthetic drop ran once

    auto partyUsable = [&]() { return party.active() && party.playerCount() >= 2; };
    // ---- chartdl (the standalone chart downloader) --------------------------
    // The empty song list offers a 下载谱面 button (game::SelectDownload); this
    // is what it does. chartdl.exe sits *next to* the game exe, and like the
    // game it must be started with the exe's own directory as the working
    // directory - it resolves its data files and its default download folder
    // relative to that, not to whatever directory the game was launched from.
    // The child is a totally separate GUI process, so the game keeps drawing
    // behind it; its handle is polled in the frame loop and the chart scan runs
    // again once it exits (that is what the player expects after picking songs
    // in the downloader).
    void* chartDlProcess = nullptr; // HANDLE of the running downloader, 0 = none
    std::string chartDlPath;        // resolved exe path, so the search runs once
    bool chartDlMissing = false;    // reported once, not every frame

    auto chartDlWindow = []() -> HWND {
#ifdef _WIN32
        // chartdl.cpp registers the window class "CppSekaiChartDl" and gives it
        // a fixed title. The class was "#32770" here for a while - that is the
        // *dialog* class, so this lookup never found anything and "bring the\n        // open downloader to the front" silently did nothing.
        HWND window = FindWindowW(L"CppSekaiChartDl", L"CppSekai 谱面下载器");
        if (window == nullptr) {
            window = FindWindowW(nullptr, L"CppSekai 谱面下载器");
        }
        return window;
#else
        return nullptr;
#endif
    };

    auto launchChartDownloader = [&]() -> bool {
#ifdef _WIN32
        if (chartDlProcess != nullptr) {
            // Already open: bring it back to the front instead of starting a
            // second copy (two downloaders would fight over the same files).
            if (HWND window = chartDlWindow()) {
                SetForegroundWindow(window);
            }
            return true;
        }
        if (chartDlPath.empty() && !chartDlMissing) {
            // <exe>\chartdl.exe, with the dev-tree fallback: a packaged build
            // keeps it next to the game, a build/ layout keeps the game in
            // build/ and the downloader right there with it.
            const std::string candidates[] = {
                baseDir + "chartdl.exe",
                baseDir + "build\\chartdl.exe",
                baseDir + "..\\build\\chartdl.exe",
            };
            for (const std::string& candidate : candidates) {
                std::error_code ec;
                if (std::filesystem::is_regular_file(path_utf8::toPath(candidate), ec)) {
                    chartDlPath = candidate;
                    break;
                }
            }
            if (chartDlPath.empty()) {
                chartDlMissing = true;
                platform::logf(platform::LogSelect, "[chartdl] chartdl.exe not found next to %s\n", baseDir.c_str());
                std::fflush(stdout);
                return false;
            }
        }
        if (chartDlPath.empty()) {
            return false;
        }
        // UTF-8 -> wide throughout: CreateProcessW is the only path that
        // survives a non-ASCII install directory (the ANSI one mangles it).
        const std::wstring wide = path_utf8::widen(chartDlPath);
        const std::wstring cwd = path_utf8::widen(baseDir);
        std::vector<wchar_t> cmd(wide.begin(), wide.end());
        cmd.push_back(L'\0');
        STARTUPINFOW si{};
        si.cb = sizeof(si);
        PROCESS_INFORMATION pi{};
        // lpApplicationName = the exe, lpCommandLine = its own path (the argv
        // the child sees), so quoting inside the command line is a non-issue.
        if (CreateProcessW(wide.c_str(), cmd.data(), nullptr, nullptr, FALSE, 0, nullptr, cwd.c_str(),
                &si, &pi)) {
            CloseHandle(pi.hThread);
            chartDlProcess = pi.hProcess;
            platform::logf(platform::LogSelect, "[chartdl] launched %s\n", chartDlPath.c_str());
            std::fflush(stdout);
            return true;
        }
        platform::logf(platform::LogSelect, "[chartdl] CreateProcessW failed (%lu)\n",
            static_cast<unsigned long>(GetLastError()));
        std::fflush(stdout);
        return false;
#else
        return false;
#endif
    };

    // Once per frame; true exactly on the frame the downloader exited.
    auto pollChartDownloader = [&]() -> bool {
#ifdef _WIN32
        if (chartDlProcess == nullptr) {
            return false;
        }
        HANDLE process = static_cast<HANDLE>(chartDlProcess);
        if (WaitForSingleObject(process, 0) != WAIT_OBJECT_0) {
            return false;
        }
        DWORD code = 0;
        GetExitCodeProcess(process, &code);
        CloseHandle(process);
        chartDlProcess = nullptr;
        platform::logf(platform::LogSelect, "[chartdl] exited (%lu); re-scanning charts\n",
            static_cast<unsigned long>(code));
        std::fflush(stdout);
        return true;
#else
        return false;
#endif
    };
    // "Is the downloader open?" has two sources because either one alone lies:
    // the window lookup misses while the window is still being created (and if
    // the player started chartdl.exe by hand, the title/class could be anything),
    // while the process handle only exists for a copy *we* launched. Whoever
    // opened it counts - this is what the tutorial's `chartdlOpen` wait reads.
    auto chartDownloaderOpen = [&]() -> bool {
#ifdef _WIN32
        if (chartDlProcess != nullptr) {
            HANDLE process = static_cast<HANDLE>(chartDlProcess);
            if (WaitForSingleObject(process, 0) != WAIT_OBJECT_0) {
                return true; // still running
            }
        }
        return chartDlWindow() != nullptr;
#else
        return false;
#endif
    };

    // frame: following the host involves a correction step, and applying that
    // step several times per frame would speed it up.
    auto resolveSongClock = [&]() -> double {
        const double local = wallSongTime();
        if (!mpFollowing) {
            // Host (or a solo window). The audio clock is the good one when
            // there is a track, but it is not the only case: a chart with no BGM
            // (or one still in its lead-in) runs on the wall clock, and the wall
            // clock knows nothing about the pause. Freezing here is what makes
            // 暂停 stop the picture *and* the published clock - without it the
            // host kept publishing an advancing instant while its own window sat
            // still, and every member's chart clock was dragged along with it.
            frameSongTime = audio.hasMusic() ? audio.songTime() : local;
            if (paused && !audio.hasMusic()) {
                if (!mpHostFreezeValid) {
                    mpHostFreezeTime = frameSongTime;
                    mpHostFreezeValid = true;
                }
                frameSongTime = mpHostFreezeTime;
            } else if (!paused) {
                mpHostFreezeValid = false;
            }
        } else {
            double hostTime = 0.0;
            Uint64 hostCounter = 0;
            const bool havePacket = party.readHostClock(hostTime, hostCounter);
            if (mpHostPaused) {
                // The host's clock is standing still; mirror it exactly instead
                // of extrapolating, or this window would run away while paused.
                if (havePacket) {
                    mpFrozenTime = hostTime;
                }
                frameSongTime = mpFrozenTime;
            } else {
                if (havePacket) {
                    const double nowSec = platform::PartyLink::counterToSeconds(
                        platform::PartyLink::nowCounter());
                    const double hostNow = hostTime
                        + (nowSec - platform::PartyLink::counterToSeconds(hostCounter));
                    const double error = hostNow - local;
                    if (std::fabs(error) > 5.0) {
                        // Nothing legitimate is hours away: that is a torn read
                        // or a packet from another run. Ignore it - taking it
                        // would throw this window's chart clock into the future
                        // and mark every remaining note as a miss.
                        platform::logf(platform::LogParty, "[party] clock sample rejected (%.3fs off)\n", error);
                        std::fflush(stdout);
                    } else if (!mpClockSynced || local < 0.5) {
                        // First packet, and everything before the chart starts
                        // (the opening card does not care about a 50 ms jump):
                        // follow the host exactly, so the residual is down to
                        // noise by the time the first note is judged. Waiting
                        // out a slow slew here would leave the first notes tens
                        // of milliseconds apart.
                        mpClockOffset = error;
                        mpClockSynced = true;
                    } else if (std::fabs(error - mpClockOffset) > 0.20) {
                        // A pause, a window that was stalled or a host that
                        // restarted its clock: too far to walk, so jump.
                        mpClockOffset = error;
                    } else {
                        // Speed limit. Normally 3% - far below what an eye can
                        // notice - but the first seconds of the live get a much
                        // faster one: the host's audio clock is re-anchored the
                        // moment its music actually starts, which steps it by up
                        // to a frame (25 ms at 30 fps) right around chart time 0,
                        // and that is exactly where the first notes are judged.
                        // Converging at 3% would leave them tens of ms apart for
                        // seconds; at 50% the step is gone in ~50 ms.
                        const double rate = local < 3.0 ? 0.50 : 0.03;
                        const double step = rate * lastFrameDeltaSec;
                        mpClockOffset += std::clamp(error - mpClockOffset, -step, step);
                    }
                }
                frameSongTime = local + mpClockOffset;
            }
        }
        return frameSongTime;
    };

    // The chart clock to judge / draw against. Identical to the host's own
    // audio clock on the host; on a 多人游玩 member it is the synced value from
    // resolveSongClock() (that window has no BGM of its own, so its raw clock
    // is the wall clock).
    auto songClock = [&]() -> double {
        if (mpFollowing) {
            return frameSongTime;
        }
        return audio.hasMusic() ? audio.songTime() : wallSongTime();
    };

    // 判定用的歌曲时间：按 **SDL 事件时间戳**回推，而不是"主循环轮到这一帧的时刻"。
    // 按键 / 触摸先被排进 SDL 的事件队列，下一次 PollEvent 才被看见 —— 低帧率下这一等
    // 就是十几到几十毫秒，那正是"键盘不跟手"的来源。事件时间戳是它进队列的时刻，与
    // SDL_GetTicks() 同一个基准，所以拿"现在"当锚点、减掉排队时长就能还原按下那一刻。
    // 上限钳到 250 ms：时钟回绕之类的异常值不至于把一次判定甩到天边。
    const auto songTimeAtEvent = [&](Uint32 eventMs) -> double {
        const double lagSec = static_cast<double>(SDL_GetTicks() - eventMs) / 1000.0;
        return songClock() - std::clamp(lagSec, 0.0, 0.25);
    };

    // 12 键 → 12 lane。默认就是 kLaneKeys（z s x d c v g b h n j m），设置 → 演奏 →
    // 按键映射 改过的键位覆盖它（SDL_Keycode 存成 int，0 = 这条 lane 不绑键盘）。
    SDL_Keycode laneKeys[12] = {};
    const auto applyLaneKeys = [&]() {
        for (int i = 0; i < 12; ++i) {
            laneKeys[i] = kLaneKeys[i];
        }
        if (userSettings.laneKeys.size() == 12) {
            for (int i = 0; i < 12; ++i) {
                const int code = userSettings.laneKeys[static_cast<size_t>(i)];
                if (code > 0) {
                    laneKeys[i] = static_cast<SDL_Keycode>(code);
                }
            }
        }
    };
    applyLaneKeys();
    // 设置 → 演奏 → 按键映射 正在等一个新键的 lane（-1 = 没在等）。放在 main() 作用域里
    // 是因为下面 KEYDOWN 那段要用它把这按键吞掉 —— 改键位时不能顺手打出一个 note。
    int rebindLane = -1;
    // 同一张卡片里「Flick 键」那一格也在等键；和 rebindLane 互斥。
    bool rebindFlickKey = false;

    // 一次轨道按键（键盘 / 手台共用）：记录按住的轨、点亮按压反馈、先试 Tap
    // 再试向上的 Flick。官方方向判定是 dot(v, noteDir) >= 0，朝上的 (0,1) 对
    // 左/右箭头也成立，所以这一下能清本轨的 Flick；不在本轨（或根本没按键）
    // 的 Flick 才走 flickAny。
    const auto pressLane = [&](int lane, double songTime) {
        keyHeld[lane] = true;
        lanePress[static_cast<size_t>(lane)] = 1.0f;
        const game::Judge result =
            judgement.tap(keyLanePos(lane), static_cast<float>(songTime), false, 0.5f);
        game::Judge flickResult = game::Judge::None;
        if (result == game::Judge::None) {
            flickResult = judgement.flick(
                keyLanePos(lane), static_cast<float>(songTime), game::FlickUp, 0.5f);
        }
        if (result != game::Judge::None || flickResult != game::Judge::None) {
            playHitSe(audio, judgement, seVolume);
        }
    };

    // 「空键 Flick」/ 手台 AIR 键：没有轨也没有方向，清掉时间上最近的那个
    // Flick。手台/键盘做不出左右滑动，这是它的替代输入（见 flickAny）。
    const auto pressFlickKey = [&](double songTime) {
        const game::Judge result = judgement.flickAny(static_cast<float>(songTime));
        if (result != game::Judge::None) {
            playHitSe(audio, judgement, seVolume);
        }
    };

    const auto isLaneKeycode = [&](SDL_Keycode key) {
        for (int lane = 0; lane < 12; ++lane) {
            if (laneKeys[lane] == key) {
                return true;
            }
        }
        return false;
    };

    // 触摸屏上的"右键"：SDL 不会替我们合成，所以自己计时 —— 按住 550 ms 且手指基本
    // 没移动，就往 ImGui 的输入队列里注入一次右键点击（曲目行弹收藏菜单、搜索框弹
    // 编辑菜单）。手指一滑就取消，免得跟列表的拖动滚动打架。
    struct LongPressState
    {
        bool active = false;
        float x = 0.0f;
        float y = 0.0f;
        Uint32 startMs = 0;
    };
    LongPressState longPress;
    constexpr Uint32 kLongPressMs = 550;
    constexpr float kLongPressSlopPx = 14.0f;

    // File name of a chart path: the room identifies a song by it, because the
    // host's "0374_master.sus" is the same file in every window.
    auto chartFileName = [](const std::string& path) {
        const std::size_t sep = path.find_last_of("\\/");
        return sep == std::string::npos ? path : path.substr(sep + 1);
    };
    // Index into `entries` of the locked song's `difficultyIndex` chart
    // (-1 = this window has no such chart).
    auto findPartyEntry = [&](int musicId, const std::string& songKey, int difficultyIndexWanted) {
        const std::string key = chartFileName(songKey);
        int target = musicId;
        if (target <= 0) {
            for (const game::ChartEntry& entry : entries) {
                if (chartFileName(entry.susPath) == key) {
                    target = entry.musicId;
                    break;
                }
            }
        }
        int fallback = -1;
        for (std::size_t i = 0; i < entries.size(); ++i) {
            const game::ChartEntry& entry = entries[i];
            const bool same = target > 0 ? entry.musicId == target : chartFileName(entry.susPath) == key;
            if (!same) {
                continue;
            }
            if (game::difficultyIndex(entry.difficulty) == difficultyIndexWanted) {
                return static_cast<int>(i);
            }
            if (fallback < 0) {
                fallback = static_cast<int>(i);
            }
        }
        return fallback;
    };
    // Chart index of whatever the room is locked on, in *this* window's list
    // (-1 = nothing locked, or this window does not have that song). The room
    // identifies a song by file name / music id, never by a path only the host
    // can see.
    auto partyLockedEntry = [&](const platform::PartyState& snap) {
        const bool locked = snap.phase == platform::PartySongLocked
            || snap.phase == platform::PartyCharging || snap.phase == platform::PartyRunning;
        return locked ? findPartyEntry(snap.musicId, snap.songKey, -1) : -1;
    };
    // Chart time 0 sits this far past the shared start instant. It is the song's
    // own lead-in (the opening card + the stage fade-in) and nothing else: the
    // previous extra four seconds of "load grace" were felt as a countdown
    // nobody asked for.
    auto partyLeadInSec = [&](const platform::PartyState& snap) {
        return std::max(static_cast<double>(game::kMinLeadInSec),
            static_cast<double>(snap.leadInMs) / 1000.0);
    };
    // Safety net for the loading phase (see the host's arming block): a window
    // that never reports its chart decoded - a failed load, a hung decode -
    // must not hold the whole room on the song list for ever. Generous on
    // purpose; a healthy load is well under a second.
    constexpr double kPartyLoadTimeoutSec = 6.0;
    // The one way into the pause dialog. In 多人游玩 only the host may pause: it
    // owns the clock everybody else follows, so a member pausing itself would
    // do nothing but desync its own window.
    auto requestPause = [&]() {
        if (pauseDialogOpen) {
            return;
        }
        if (party.active() && !party.isHost()) {
            mpStatus = "多人游玩中：暂停由房主控制";
            platform::logf(platform::LogParty, "[party] pause ignored (only the host can pause a shared live)\n");
            std::fflush(stdout);
            return;
        }
        if (party.active()) {
            party.setHostPaused(true);
        }
        paused = true;
        audio.pause();
        pauseDialogOpen = true;
    };
    double uiClock = 0.0;
    int fpsLimitLive = fpsLimit; // adjustable from the debug panel
    const double perfFreqD = static_cast<double>(perfFreq);
    // Refresh rate of the monitor the window is on: with vsync on, a frame
    // cap above this is physically impossible (presentation quantizes to
    // refresh intervals) - the fps slider disables vsync instead.
    int displayRefreshHz = 60;
    {
        SDL_DisplayMode dm;
        if (SDL_GetCurrentDisplayMode(SDL_GetWindowDisplayIndex(window), &dm) == 0 && dm.refresh_rate > 0) {
            displayRefreshHz = dm.refresh_rate;
        }
    }
    bool vsyncActive = true;

    // Snapshot everything userdata.json stores and write it out. Called right
    // after a result is recorded and once on exit, so settings and play results
    // survive a restart. Scores are keyed by chart file name, so copying this
    // one file next to a re-downloaded charts/ restores the records.
    auto persistUserData = [&]() {
        userSettings.noteSpeed = noteSpeed;
        userSettings.seVolume = seVolume;
        userSettings.leadInSec = leadIn;
        userSettings.windowMode = windowMode;
        userSettings.windowWidth = resW;
        userSettings.windowHeight = resH;
        userSettings.fpsLimit = fpsLimitLive;
        userSettings.offsetSec = gUserOffsetSec;
        // The saved value is the *UI* preference: a command-line --auto only
        // applies to this run, otherwise previewing a chart from a shell would
        // silently leave autoplay on for the next normal launch.
        if (!autoplayGiven) {
            userSettings.autoplay = autoPlay;
        }
        userSettings.showProgressBar = showProgressBar;
        userSettings.hideTouchFeedback = hideTouchFeedback;
        userSettings.simpleEffects = simpleEffects;
        userSettings.showFps = showFps;
        // (userSettings.multiplayer is a launch-time switch: the room is joined
        // at startup, so --party never writes it back into the profile.)
        const game::JudgementWindows& w = judgement.windows();
        userSettings.perfectMs = w.perfectMs;
        userSettings.greatMs = w.greatMs;
        userSettings.goodMs = w.goodMs;
        userSettings.badMs = w.badMs;
        userSettings.missMs = w.missAfterMs;
        userSettings.holdTailGraceMs = w.holdTailGraceMs;
        userSettings.holdStartGraceMs = w.holdStartGraceMs;
        userSettings.strictFlick = judgement.strictFlick();
        userSettings.flickAsTap = judgement.flickAsTap();
        // 窗口位置跟着每一次落盘一起记 —— 不在 WM_MOVE / SDL_WINDOWEVENT_MOVED 里记，
        // 那样每拖一下就是一次磁盘写。全屏时不记：那时候的坐标是整个桌面的坐标，
        // 跟"用户把窗口摆在哪"没关系，记下去会把上次的位置冲掉。
        if (windowMode != 2) {
            int windowPosX = 0;
            int windowPosY = 0;
            SDL_GetWindowPosition(window, &windowPosX, &windowPosY);
            userSettings.windowX = windowPosX;
            userSettings.windowY = windowPosY;
        }
        game::saveUserData(userDataFile, userSettings, scores, account);
    };

    // ---- tutorial ---------------------------------------------------------
    // First launch: the profile has not seen it. The settings card's 关于 page
    // sets tutorialReplay. Both funnel into the same start below.
    bool tutorialWanted = !userSettings.tutorialDone;
    bool tutorialReplay = false;
    bool tutorialMenuBarWasOn = false;
    // Debug: simulate the 关于 page's replay button at 2s without a click
    // (input injection does not reach the window in a headless session).
    bool replayTest = std::getenv("CPSEKAI_STORY_REPLAY") != nullptr;
    // Debug (CPSEKAI_STORY_PLAYTEST=1): pretend the player left for a live at 5s
    // and came back at 7s. It drives the same setSuspended() call the state
    // machine does, so the "played" latch and the resume skip can be checked
    // without sitting through a chart.
    const bool storyPlayTest = std::getenv("CPSEKAI_STORY_PLAYTEST") != nullptr;
    // One place for "start the tutorial again": the 关于 page's button and the
    // debug hook both go through it, so the headless check exercises the same
    // code the click does.
    auto restartTutorial = [&]() {
        // A running script has to be torn down first. The old flow only raised
        // a flag and let the select screen's trigger start it, but that trigger
        // refuses while a script is active - and the tutorial *is* active every
        // time this card can be clicked (it opens the card itself on the speed
        // step, and that step is passthrough, so the click lands). The result
        // was a button that visibly did nothing.
        story::stop();
        tutorialMenuBarWasOn = userSettings.nativeMenuBar;
        if (userSettings.nativeMenuBar) {
            userSettings.nativeMenuBar = false;
        }
        showDebug = false;
        // No `party.active()` here: the party mapping is up even in single
        // player (one seat claimed), so that test is always true and turned
        // this button into a no-op. An explicit replay is the player's call.
        if (state == AppState::Select && story::start("tutorial")) {
            platform::logf(platform::LogStory, "[story] replayed\n");
            std::fflush(stdout);
            return true;
        }
        // Opened from the pause card or a room: the deferred path starts once
        // the select screen is up again.
        tutorialReplay = true;
        return false;
    };

    // HUD / hit feedback state (shared with the input handlers below).
    game::HudState hudState;
    float lastSeenJudgeTime = -100.0f;
    bool wantScreenshot = false;

    // ------------------------------------------------------------------
    // 演奏中拖动顶部进度条 = seek（2026-11-07）.
    //
    // 一次跳到底：音乐（AudioEngine 重新锚定时钟）、谱面（核心按新的时间重算
    // 绘制数据）和判定表一起走。落点之前的音符算「已经过去」，不判 MISS、不
    // 计分 —— 否则拖一下就是上百个 MISS；落点之后 score / combo / 判定统计
    // 全部从 0 重新算。
    //
    // 多人游玩里禁用：那一局的时钟归房主，单方面跳会让所有人的谱面散架。
    // ------------------------------------------------------------------
    auto seekPlayback = [&](double targetSec) -> bool {
        if (trackDurationSec <= 1.0 || party.active()) {
            if (party.active()) {
                platform::logf(platform::LogPlay, "[seek] ignored (多人游玩的时钟归房主)\n");
                std::fflush(stdout);
            }
            return false;
        }
        // Leave a little room at the end: seeking onto the last sample ends the
        // live on the very next frame.
        const double target = std::clamp(targetSec, 0.0, trackDurationSec - 0.15);
        // 已经在目标位置就别再跳：每次 seek 都是一次音频断点（源码里
        // ma_sound_seek_to_pcm_frame + 重锚），听感上就是一声"咔"。按下和松手
        // 各跳一次时，一声点击会变成两声，所以这里先去重。
        if (std::fabs(target - songClock()) < 0.05) {
            platform::logf(platform::LogPlay, "[seek] %.2fs is where we already are - skipped\n", target);
            std::fflush(stdout);
            return true;
        }
        if (audio.hasMusic()) {
            audio.seekTo(target);
        } else {
            // Wall-clock sessions (no BGM, or a chart preview without audio):
            // move the anchor so wallSongTime() reads `target`.
            const double offsetSec = std::max(0.0, target + leadInSec);
            perfStart = SDL_GetPerformanceCounter()
                - static_cast<Uint64>(offsetSec * static_cast<double>(perfFreq));
        }
        judgement.seekTo(static_cast<float>(target));
        core_api::clearHitNotes();
        // The HUD reads the stats next frame, but its *display* state (score
        // rolling, combo bubble, judge sprite) is separate: drop it here so the
        // score starts from zero instead of rolling down from the old value.
        hudState = game::HudState{};
        hudState.lifeRatio = 1.0f;
        hudState.lifeValue = judgement.stats().life;
        lastSeenJudgeTime = -100.0f;
        platform::logf(platform::LogPlay, "[seek] %.2f / %.2f s\n", target, trackDurationSec);
        std::fflush(stdout);
        return true;
    };

    // Result screen state: the snapshot it draws, when it appeared (drives the
    // entrance animation) and the previous best score of the chart being
    // played (captured *before* the new record is written).
    game::ResultData resultData;
    double resultShownAt = 0.0;
    // Result screen sound stages (0 = nothing played yet). The three one-shots
    // fire exactly once each and sit at different points on the 2.6 s summary /
    // score timeline, so a plain counter is enough.
    int resultSeStage = 0;
    bool resultScheduled = false;

    // -----------------------------------------------------------------------
    // Screen transitions (both drawn on the foreground draw list, see the end of
    // the frame loop).
    // -----------------------------------------------------------------------
    // Confirm: a white burst out of the 确定 button that fills the screen while the
    // next song is being loaded. Loading the chart, its audio and its generated
    // stage plate takes over a second, and a frozen frame is exactly what this
    // hides - the session is only started once the screen is fully white.
    // 按钮自己的爆闪先亮 0.22 s，白屏再盖上来（2026-11-01）。原来两个同时开始，
    // 白屏 0.28 s 就铺满，光效的三角还没飞出去就被糊掉了。
    // 2026-11-21: the original tap phase is 0.4167 s; the full-screen loading
    // cover starts only after it, so the phone-local light is visible first.
    constexpr float kDecideLead = 0.4167f;
    constexpr float kConfirmExpand = 0.28f; // burst grows from the button
    constexpr float kConfirmAttack = 0.09f; // soft onset - no hard "pop" on frame 0
    constexpr float kConfirmHold = 0.16f;   // brightest, session loads here
    constexpr float kConfirmFade = 0.75f;   // the glow lifts off over the intro
    // Peak brightness. Full white on purpose: this burst exists to *hide* the
    // load stall, and anything under 1.0 lets the song list show through the
    // frame that is on screen while startSession() blocks (0.88 was still
    // visibly "透" - the old 1.0 + flat 50% ray triangles is what used to read
    // as harsh, and that was the rays' fault, not the disc's).
    constexpr float kConfirmPeak = 1.0f;
    bool confirmFlashActive = false;
    float confirmFlashTime = 0.0f;
    ImVec2 confirmFlashOrigin{0.0f, 0.0f};
    bool confirmStartPending = false;
    // Set by the overlay pass on the first frame it actually paints a *fully*
    // white screen. The session is only started on the frame after that, so the
    // stall happens with a completely white frame already presented - starting
    // it on the same frame it became white only ever showed the near-white
    // frame before it (see the confirm-flash block below).
    bool confirmWhiteShown = false;
    bool confirmFlashShotFired = false;
    game::ChartEntry confirmPendingEntry;
    ImVec2 selectConfirmCenter{0.0f, 0.0f}; // filled by drawSongSelect each frame
    ImVec4 selectPhoneScreen{0.0f, 0.0f, 0.0f, 0.0f}; // tilted handset screen bounds
    // Transient line shown on top of whatever is on screen when a chart refuses
    // to load. It exists because the old behaviour was a print to stderr and
    // nothing else: the confirm burst faded, the song list came back, and from
    // the player's side the press had simply done nothing at all. Counted down in
    // frames, the same way the settings card's 导入/导出 result line is.
    std::string loadFailStatus;
    int loadFailStatusFrames = 0;
    // Says it out loud when a chart refuses to load. Every startSession() caller
    // a player can reach goes through this, so the feedback reads the same whether
    // the chart was picked from the list, retried from the pause dialog, or
    // restarted mid-run. `failedEntry` has to be passed in rather than read off
    // `session`: startSession() only copies into session.entry after its checks
    // pass, so on a failure that field still holds the *previous* chart.
    auto reportLoadFailure = [&](const game::ChartEntry& failedEntry) {
        loadFailStatus = "谱面加载失败，文件可能损坏或不是 SUS 谱面："
            + chartFileName(failedEntry.susPath);
        loadFailStatusFrames = 300;
    };
    // Song end: as the track runs out the screen goes black, and the result screen
    // fades that black back off. One value drives both halves.
    constexpr float kSongEndFadeSec = 1.2f;
    float songEndBlackout = 0.0f;
    // "LIVE CLEAR!" banner (game/LiveClearBanner.*): the original plays a 1.5 s
    // letter-by-letter burst on the playfield before the result screen exists,
    // and only then blacks out. So the switch has to wait for it, and while it
    // runs the blackout is driven by the banner instead of the fade above.
    game::LiveClearBanner liveClearBanner;
    bool liveClearBannerArmed = false;
    // 横幅出现时的谱面时间（2026-11-01）。横幅要一直挂到歌放完，而"歌末还有多
    // 久"只能用这个差值算 —— 音乐一停 songTime 就不走了，拿它当计时器会卡在
    // 半黑。横幅自己的钟（liveClearBanner.time()）是帧累积，暂停时一起停。
    float liveClearBannerAtSec = 0.0f;
    double resultPreviousBest = 0.0;
    // Player rank bookkeeping for the run that is currently ending: what the
    // score granted and how many ranks it rolled over (see the result screen).
    int resultExpGain = 0;
    int resultRankUps = 0;
    // Set by the mouse / touch handlers when 继续 was pressed (see
    // resultContinueHitTest): the result screen is not an ImGui window, so it
    // is hit-tested in the SDL event path like the HUD pause button.
    bool resultContinueRequested = false;
    // Set by the mouse handler when the HUD pause button was clicked, so the
    // same click is not also treated as a lane hit.
    bool pauseClickRequested = false;

    // 顶部进度条拖动（seek）状态。按下落在顶部细条上就开始拖动，期间只更新
    // 目标位置（进度条跟着指针走），松手那一下才真正 seek。
    bool scrubActive = false;
    double scrubTargetSec = 0.0;

    // ------------------------------------------------------------------
    // Resume countdown: continuing from the pause dialog shows 3-2-1 with an
    // expanding ring. The clock stays paused until the countdown finishes, so
    // the field is frozen and no input gets through (paused stays true).
    // ------------------------------------------------------------------
    bool countdownActive = false;
    double countdownStartClock = 0.0;
    int countdownNumberShown = -1;

    // Damage vignette: brief dark inner shadow around the screen edges on
    // life loss (BAD / MISS / broken hold), a constant dark state at 0 life -
    // same feedback the original game gives.
    float lastSeenLife = game::kMaxLife;
    float damageVignette = 0.0f;
    auto beginResumeCountdown = [&]() {
        pauseDialogOpen = false; // dialog closes (animation) behind the numbers
        countdownActive = true;
        countdownStartClock = uiClock;
        countdownNumberShown = -1;
    };

    // ------------------------------------------------------------------
    // Profiles (multi-user): switching replaces settings + scores + account and
    // re-applies the subset that can change live. Window mode / resolution /
    // splash style are read once at boot, so those need a restart - everything
    // else (volumes, offset, note speed, judgement, ui scale, background)
    // takes effect on the spot.
    // ------------------------------------------------------------------
    // Declared here, defined below (see "Re-derive every live mirror"): both
    // 切用户 and 账户 > 导入用户数据 need to push a freshly loaded
    // userSettings/scores/account onto the live mirrors, and the body needs
    // variables that are declared further down (flickAsTapGiven, applyRenderMode,
    // refreshSelectBackdrop...), so it lives after them. std::function is what
    // lets this one be referenced from here.
    std::function<void()> applyProfileLive;
    auto activateProfile = [&](const std::string& id) {
        const auto found = std::find_if(profiles.begin(), profiles.end(),
            [&](const game::UserProfile& user) { return user.id == id; });
        if (found == profiles.end() || id == activeProfileId) {
            return;
        }
        // Persist the outgoing profile before anything else: the in-memory
        // settings/scores belong to it.
        game::saveUserData(userDataFile, userSettings, scores, account);

        userDataFile = game::profileDataPath(userDataDir, id);
        // Start from the defaults, then read: a key missing from the new file
        // must not silently inherit the previous user's value.
        game::UserSettings freshSettings;
        std::map<std::string, game::ScoreRecord> freshScores;
        game::AccountData freshAccount;
        game::loadUserData(userDataFile, freshSettings, freshScores, freshAccount);
        userSettings = freshSettings;
        scores = freshScores;
        account = freshAccount;
        activeProfileId = id;
        game::saveProfiles(userDataDir, profiles, activeProfileId);
        syncProfileLabel(); // the combobox label follows the nickname
        syncWindowTitle();  // ...and so does the window title
        if (party.active()) {
            party.setName(account.name.empty() ? partyLabel : account.name);
        }
        applyProfileLive();
        platform::logf(platform::LogSystem, "[profile] switched to '%s' (%zu score(s))\n", id.c_str(), scores.size());
        std::fflush(stdout);
        persistUserData();
    };

    // Apply the profile that is currently in userSettings / scores / account to
    // everything that can change while the game runs. Called right after a
    // profile switch, and again after 账户 > 导入用户数据 overwrites the active
    // profile file underneath us.
    applyProfileLive = [&]() {
        // Re-derive every live mirror from the profile that was just loaded.
        // persistUserData() copies these *into* userSettings before saving, so
        // leaving the old user's values here would write them into the new
        // user's file on the spot. Command-line overrides keep winning, exactly
        // like they do at boot.
        if (!speedGiven) {
            noteSpeed = userSettings.noteSpeed;
        }
        if (!seGiven) {
            seVolume = userSettings.seVolume;
        }
        if (!leadInGiven) {
            leadIn = userSettings.leadInSec;
        }
        if (!offsetGiven) {
            gUserOffsetSec = userSettings.offsetSec;
        }
        if (!windowGiven) {
            windowMode = userSettings.windowMode;
        }
        if (!fpsGiven) {
            fpsLimitLive = userSettings.fpsLimit;
        }
        if (!widthGiven && !heightGiven) {
            // The window itself only follows at the next launch, but in the
            // fixed render mode this is the size the game draws at - that part
            // takes effect right here.
            resW = std::max(320, userSettings.windowWidth);
            resH = std::max(240, userSettings.windowHeight);
        }
        audio.setBgmVolume(userSettings.bgmVolume);
        audio.setUserOffset(userSettings.offsetSec);
        ui::bindSe(&audio, 0.8f * seVolume);
        autoPlay = userSettings.autoplay;
        showProgressBar = userSettings.showProgressBar;
        hideTouchFeedback = userSettings.hideTouchFeedback;
        simpleEffects = userSettings.simpleEffects;
        showFps = userSettings.showFps;
        applyLaneKeys();
        core_api::setSimpleEffect(simpleEffects);
        gFlickLog.setEnabled(userSettings.debugLog || gForceFlickLog); // the new profile's own setting
#ifdef _WIN32
        applyTouchFeedback(window, hideTouchFeedback);
#endif
        judgement.setStrictFlick(userSettings.strictFlick);
        judgement.setFlickAsTap(flickAsTapGiven || userSettings.flickAsTap);
        judgement.setInitialLife(userSettings.initialLife);
        judgement.setTeamPower(userSettings.deckPower);
        {
            game::JudgementWindows windows;
            windows.perfectMs = userSettings.perfectMs;
            windows.greatMs = userSettings.greatMs;
            windows.goodMs = userSettings.goodMs;
            windows.badMs = userSettings.badMs;
            windows.missAfterMs = userSettings.linkBadMiss ? userSettings.badMs : userSettings.missMs;
            windows.holdTailGraceMs = userSettings.holdTailGraceMs;
            windows.holdStartGraceMs = userSettings.holdStartGraceMs;
            judgement.setWindows(windows);
        }
        core_api::setPreviewConfig(0, 1, 1, 1, 0, 0, noteSpeed, 1.0f, 0.6f, 0.0f, 1.0f, 0.85f);
        refreshSelectBackdrop();
        applyRenderMode();
        systemMedia.setReporting(userSettings.reportSmtc);
        refreshEntryFlags();
    };

    if (!activateProfileArg.empty()) {
        activateProfile(activateProfileArg);
    }

    // ------------------------------------------------------------------
    // Settings card ("debug panel"), shared by the song select and the
    // play states. Opened with H or the musicsetting button; alive flag
    // keeps it on screen while the close animation plays out.
    // ------------------------------------------------------------------
    // 演奏 / 画面 / 判定 / 系统 / 账户 / 关于. Hoisted out of the card lambda so
    // the pad's shoulder buttons can switch pages from the input side.
    //
    // Judgement presets (settings > 判定 > 判定窗口): {Perfect, Great, Good, Bad,
    // Miss} in ms. 标准 is now the game's real table - master/ingameJudgeFrames.json,
    // which stores the windows in 60 fps frames and is asymmetric per note type:
    //   normal  P ±2.5  G ±5.0  Gd ±6.5  B ±7.5   frames
    //           = ±41.7  ±83.3  ±108.3  ±125    ms
    // (flick / long_end / friction have their own wider, one-sided windows - see
    // JUDGE-WINDOWS.md. This engine has a single symmetric set, so 标准 uses the
    // normal note's numbers.) 宽松 / 严格 are that set ±30 ms, and 宽松 is what a
    // fresh profile starts on. A preset is only ever a shorthand for the five
    // sliders below it: dragging one walks the selection off to -1.
    static constexpr float kJudgePresets[3][5] = {
        {72.0f, 113.0f, 138.0f, 155.0f, 155.0f}, // 宽松   (官方 + 30)
        {42.0f, 83.0f, 108.0f, 125.0f, 125.0f},  // 标准   (官方表)
        {12.0f, 53.0f, 78.0f, 95.0f, 95.0f},     // 严格   (官方 - 30)
    };
    const std::vector<std::string> kJudgePresetLabels = {"宽松", "标准", "严格"};
    // Long-note tolerance presets (settings > 判定 > 长条容错): {松手容错, 起按容错}.
    // Index 0 is the classic feel the engine shipped with, 2 the tightest.
    static constexpr float kHoldGracePresets[3][2] = {
        {180.0f, 140.0f}, // 宽容
        {120.0f, 80.0f},  // 较紧
        {60.0f, 40.0f},   // 严格
    };
    const std::vector<std::string> kHoldPresetLabels = {"宽容", "较紧", "严格"};
    constexpr int kSettingsTabCount = 7;
    int settingsTab = settingsTabShot >= 0 ? settingsTabShot : 0;
    // The ELUA card's liveness. Declared up here (rather than next to the card
    // itself, further down) so the settings card's 关于 page can raise it again on
    // demand - "许可与免责声明" is exactly the thing a player looks for there.
    int eulaPadChoice = -1;
    bool eulaAlive = false;
    bool eulaDismissedThisRun = false;

    // ---- tutorial host ----------------------------------------------------
    // The runtime never touches main's locals: it asks these questions.
    // Set by the keyboard step's 修改键位 button, consumed further down (the
    // keymap card's own flag is declared after this lambda).
    bool storyKeymapRequest = false;
    {
        story::Host host;
        host.settingsOpen = [&]() { return showDebug; };
        host.chartdlOpen = [&]() { return chartDownloaderOpen(); };
        host.chartdlSearch = [&]() { return platform::chartDlSearchHasText(); };
        host.chartdlSong = [&]() { return platform::chartDlSongSelected(); };
        host.chartdlDone = [&]() { return platform::chartDlDownloadDone(); };
        host.laneKeys = [&]() {
            std::vector<std::string> out;
            out.reserve(12);
            for (int i = 0; i < 12; ++i) {
                out.emplace_back(SDL_GetKeyName(laneKeys[i]));
            }
            return out;
        };
        host.inPlay = [&]() { return state == AppState::Play; };
        host.startedDifficulty = [&]() { return -1; };
        host.playerName = [&]() { return account.name; };
        host.commitName = [&](const std::string& name) {
            // The tutorial's name card. Same follow-up as the 账户 page's
            // 昵称 field: the profile label (which the 用户 combobox lists), the
            // room name and the window title all show this string, so write all
            // of them and persist before the dialogue moves on.
            if (name.empty())
            {
                return;
            }
            account.name = name;
            for (game::UserProfile& user : profiles)
            {
                if (user.id != activeProfileId || user.name == account.name)
                {
                    continue;
                }
                user.name = account.name;
                game::saveProfiles(userDataDir, profiles, activeProfileId);
                break;
            }
            if (party.active())
            {
                party.setName(account.name.empty() ? partyLabel : account.name);
            }
            syncWindowTitle();
            persistUserData();
            platform::logf(platform::LogStory, "[story] nickname set to '%s'\n", account.name.c_str());
            std::fflush(stdout);
        };
        host.command = [&](const std::string& command) {
            if (command == "openSettings") {
                showDebug = true;
                settingsTab = 0;
                platform::logf(platform::LogStory, "[story] open settings (tab 0)\n");
                std::fflush(stdout);
            } else if (command == "closeSettings") {
                showDebug = false;
            } else if (command == "openKeymap") {
                storyKeymapRequest = true;
            } else if (command == "launchChartdl") {
                launchChartDownloader();
            }
        };
        story::setHost(std::move(host));
    }
    // Opens a URL in the user's default browser (settings > 关于). Same call
    // chartdl uses to reveal its output folder, and shell32 is already on the
    // link line; the URLs are literals, never anything the user typed.
    const auto openUrl = [](const wchar_t* url) {
#ifdef _WIN32
        ShellExecuteW(nullptr, L"open", url, nullptr, nullptr, SW_SHOWNORMAL);
#else
        (void)url;
#endif
    };
    // The native picker behind 账户 > 导出 / 导入用户数据. comdlg32 again (the
    // downloader has used it for its folder browser since forever), so it is the
    // dialog every Windows user already knows - and it exists on Win7. Paths are
    // UTF-8 throughout the game, so the buffer is UTF-16 and goes through
    // path_utf8. Empty return = the user cancelled.
    //
    // OFN_NOCHANGEDIR is not optional: without it the dialog leaves the process
    // in whatever folder was browsed, and the game's cwd is where it looks for
    // charts\ , writes its log and resolves relative --sus / --bgm paths.
    const auto pickUserDataFile = [&](bool save, const std::string& suggestedPath) -> std::string {
#ifdef _WIN32
        static const wchar_t kFilter[] =
            L"用户数据 (*.json)\0*.json\0所有文件 (*.*)\0*.*\0";
        wchar_t buffer[MAX_PATH * 4] = {};
        const std::wstring wide = path_utf8::widen(suggestedPath);
        std::wcsncpy(buffer, wide.c_str(), std::size(buffer) - 1);
        OPENFILENAMEW ofn{};
        ofn.lStructSize = sizeof(ofn);
        SDL_SysWMinfo info{};
        SDL_VERSION(&info.version);
        if (SDL_GetWindowWMInfo(window, &info) && info.subsystem == SDL_SYSWM_WINDOWS) {
            ofn.hwndOwner = info.info.win.window;
        }
        ofn.lpstrFilter = kFilter;
        ofn.lpstrFile = buffer;
        ofn.nMaxFile = static_cast<DWORD>(std::size(buffer));
        ofn.lpstrDefExt = L"json";
        ofn.Flags = OFN_EXPLORER | OFN_NOCHANGEDIR
            | (save ? OFN_OVERWRITEPROMPT : (OFN_FILEMUSTEXIST | OFN_PATHMUSTEXIST));
        const BOOL ok = save ? GetSaveFileNameW(&ofn) : GetOpenFileNameW(&ofn);
        if (!ok) {
            return {};
        }
        return path_utf8::narrow(buffer);
#else
        (void)save;
        (void)suggestedPath;
        return {};
#endif
    };
    // ---- avatar (2026-11-25) --------------------------------------------
    // 账户 > 头像: the player picks a local image, it is copied into
    // <data>/profiles/<id>_avatar.<ext> and the account stores that relative
    // path. All party windows run on this machine, so publishing the absolute
    // path lets the other windows load the same file.
    const auto avatarFullPath = [&]() -> std::string {
        if (account.avatar.empty()) {
            return {};
        }
        const std::filesystem::path stored = path_utf8::toPath(account.avatar);
        if (stored.is_absolute()) {
            return path_utf8::fromPath(stored);
        }
        return path_utf8::fromPath(path_utf8::toPath(userDataDir) / stored);
    };
    const auto pickAvatarFile = [&]() -> std::string {
#ifdef _WIN32
        static const wchar_t kFilter[] =
            L"图片 (*.png;*.jpg;*.jpeg;*.bmp;*.gif;*.tga)\0*.png;*.jpg;*.jpeg;*.bmp;*.gif;*.tga\0"
            L"所有文件 (*.*)\0*.*\0";
        wchar_t buffer[MAX_PATH * 4] = {};
        OPENFILENAMEW ofn{};
        ofn.lStructSize = sizeof(ofn);
        SDL_SysWMinfo info{};
        SDL_VERSION(&info.version);
        if (SDL_GetWindowWMInfo(window, &info) && info.subsystem == SDL_SYSWM_WINDOWS) {
            ofn.hwndOwner = info.info.win.window;
        }
        ofn.lpstrFilter = kFilter;
        ofn.lpstrFile = buffer;
        ofn.nMaxFile = static_cast<DWORD>(std::size(buffer));
        ofn.lpstrTitle = L"选择头像图片";
        ofn.Flags = OFN_EXPLORER | OFN_NOCHANGEDIR | OFN_FILEMUSTEXIST | OFN_PATHMUSTEXIST;
        if (GetOpenFileNameW(&ofn) == FALSE) {
            return {};
        }
        return path_utf8::narrow(buffer);
#else
        return {};
#endif
    };
    // Copies `source` next to the profile files and remembers it. Old avatar
    // files are removed only after the new one is in place, so a failed copy
    // leaves the previous picture intact.
    const auto installAvatar = [&](const std::string& source) -> bool {
        if (source.empty()) {
            return false;
        }
        std::error_code ec;
        std::string ext = path_utf8::fromPath(path_utf8::toPath(source).extension());
        for (char& ch : ext) {
            ch = static_cast<char>(std::tolower(static_cast<unsigned char>(ch)));
        }
        if (ext.empty()) {
            ext = ".png";
        }
        const std::filesystem::path dir = path_utf8::toPath(userDataDir) / "profiles";
        std::filesystem::create_directories(dir, ec);
        const std::filesystem::path dst = dir / (activeProfileId + "_avatar" + ext);
        std::filesystem::copy_file(path_utf8::toPath(source), dst,
            std::filesystem::copy_options::overwrite_existing, ec);
        if (ec) {
            platform::logf(platform::LogSystem, "[account] avatar copy failed: %s -> %s (%s)\n",
                source.c_str(), path_utf8::fromPath(dst).c_str(), ec.message().c_str());
            std::fflush(stdout);
            MessageBoxW(nullptr, L"头像保存失败，请选择另一张图片。", L"CppSekai",
                MB_OK | MB_ICONWARNING);
            return false;
        }
        // Drop the previous file (different extension -> different name). A
        // path set through --avatar is absolute and belongs to the caller: never
        // delete that.
        if (!account.avatar.empty() && !path_utf8::toPath(account.avatar).is_absolute()) {
            const std::filesystem::path old = path_utf8::toPath(avatarFullPath());
            if (!old.empty() && old != dst) {
                std::error_code removeEc;
                std::filesystem::remove(old, removeEc);
            }
        }
        account.avatar = "profiles\\" + path_utf8::fromPath(dst.filename());
        renderer.clearAvatarArt();
        persistUserData();
        party.setAvatar(avatarFullPath());
        platform::logf(platform::LogSystem, "[account] avatar -> %s\n", account.avatar.c_str());
        std::fflush(stdout);
        return true;
    };
    const auto clearAvatar = [&]() {
        if (account.avatar.empty()) {
            return;
        }
        const std::filesystem::path old = path_utf8::toPath(avatarFullPath());
        std::error_code ec;
        if (!path_utf8::toPath(account.avatar).is_absolute()) {
            std::filesystem::remove(old, ec);
        }
        account.avatar.clear();
        renderer.clearAvatarArt();
        persistUserData();
        party.setAvatar({});
        platform::logf(platform::LogSystem, "[account] avatar cleared\n");
        std::fflush(stdout);
    };
    // 账户 > 导入 asks before it replaces anything: the card gets the file it is
    // about to read and, for the "确定覆盖" branch, the parsed result.
    bool importAsk = false;
    bool importAskAlive = false; // the card stays up until its close animation ends
    int importPadChoice = -1;    // the pad's pick (see ui::eulaDialog's forcedChoice)
    std::string importPath;
    std::string importWho;
    std::size_t importScores = 0;
    // 导入 / 导出 的结果行（卡片里没有 toast）：一行小字，几秒后自己走。
    std::string profileIoStatus;
    int profileIoStatusFrames = 0;
    // Last path component, for the status line: a full path would run out of the
    // card (and the interesting half is the file name anyway).
    const auto fileLabel = [](const std::string& path) {
        const std::string name = path_utf8::fromPath(path_utf8::toPath(path).filename());
        return name.empty() ? path : name;
    };
    // yyyymmdd for the default export file name, so a folder of backups sorts.
    const auto dateStamp = [] {
        const std::time_t now = std::time(nullptr);
        const std::tm* local = std::localtime(&now);
        char out[16] = {};
        if (local != nullptr) {
            std::snprintf(out, sizeof(out), "%04d%02d%02d", local->tm_year + 1900,
                local->tm_mon + 1, local->tm_mday);
        }
        return std::string(out);
    };
    // Bumped whenever the *contents* of the active profile were replaced under
    // the 账户 page's feet (导入), so its text buffers re-read instead of typing
    // the previous user's nickname back into the new data on the next keystroke.
    int profileDataGeneration = 0;
    // 「多人游玩已开启 —— 立即重启？」那张卡（见 drawRestartAskDialog）。
    // 房间是**启动时**加入的，所以开了多人只有重开一个窗口才真的进房。
    bool restartAsk = false;
    bool restartAskAlive = false;
    int restartPadChoice = -1;
    // Restart this instance: hand the *current* command line to a fresh copy of
    // this very exe, then leave through the ordinary shutdown (profile saved on
    // the way out). The other way to make 多人游玩 take effect would be to move
    // party.init() to the settings card, which is a much bigger change than the
    // one line of user-visible behaviour it buys.
    const auto restartSelf = [&]() {
#ifdef _WIN32
        persistUserData(); // 先把活镜像写回档案，新窗口读到的才是刚改的设置
        // The two named mutexes have to go *before* the child starts: it takes
        // the same names on boot, and while we still hold them it reads
        // "another instance is already running", brings our window to the front
        // and exits - a restart that leaves nothing running at all.
        if (singleInstanceLock != nullptr) {
            CloseHandle(singleInstanceLock);
            singleInstanceLock = nullptr;
        }
        if (profileLock != nullptr) {
            CloseHandle(profileLock);
            profileLock = nullptr;
        }
        // The real exe path (a probe build may be called something else) and the
        // real cwd - the log and the relative `charts` candidate live there.
        wchar_t exePath[MAX_PATH * 2] = {};
        if (GetModuleFileNameW(nullptr, exePath, static_cast<DWORD>(std::size(exePath))) == 0) {
            platform::logf(platform::LogSystem, "[restart] GetModuleFileNameW failed (%lu)\n",
                static_cast<unsigned long>(GetLastError()));
            std::fflush(stdout);
            return;
        }
        wchar_t cwdBuf[MAX_PATH * 2] = {};
        GetCurrentDirectoryW(static_cast<DWORD>(std::size(cwdBuf)), cwdBuf);
        // The whole original command line, argv[0] included: every flag this run
        // was started with (--party, --charts, ...) has to survive the restart.
        std::wstring cmd = GetCommandLineW();
        std::vector<wchar_t> cmdBuf(cmd.begin(), cmd.end());
        cmdBuf.push_back(L'\0');
        STARTUPINFOW si{};
        si.cb = sizeof(si);
        PROCESS_INFORMATION pi{};
        if (CreateProcessW(exePath, cmdBuf.data(), nullptr, nullptr, FALSE, 0, nullptr, cwdBuf, &si, &pi)) {
            CloseHandle(pi.hThread);
            CloseHandle(pi.hProcess);
            platform::logf(platform::LogSystem, "[restart] relaunched, exiting this instance\n");
            std::fflush(stdout);
            running = false;
        } else {
            platform::logf(platform::LogSystem, "[restart] CreateProcessW failed (%lu)\n",
                static_cast<unsigned long>(GetLastError()));
            std::fflush(stdout);
        }
#else
        running = false;
#endif
    };
    // Touch drag-to-scroll. ImGui only scrolls on a wheel event and a touch panel
    // never sends one, so a tab taller than the settings card could only be
    // scrolled by grabbing the 4px scrollbar with a finger. The finger path
    // banks its vertical travel here and the scrollable child applies it (see
    // ##tabcontent). The axis is decided once per gesture - a horizontal drag is
    // a slider being dragged, a vertical one is the page moving - which is what
    // keeps the two from fighting over a row that is both.
    float uiTouchScrollPx = 0.0f;
    bool uiTouchScrollFingerDown = false;
    bool uiTouchScrollAxisPicked = false;
    bool uiTouchScrollVertical = false;
    SDL_FingerID uiTouchScrollId = 0;
    float uiTouchScrollLastY = 0.0f;
    float uiTouchScrollFromX = 0.0f;
    float uiTouchScrollFromY = 0.0f;
    // 开启多开（实验性）的确认框。选「允许多开」或勾「多人游玩」时先弹一张卡
    // 说明这是实验性功能，确认后才真的写进设置。
    bool multiInstanceAsk = false;
    bool multiInstanceAskFromParty = false; // true = 用户点的是多人游玩
    // 演奏中点窗口关闭（X / Alt+F4）时先问一句，别把这一局直接扔掉 —— 全屏下
    // 误触 Alt+F4 是常事。只有"用户关窗"才问：结束所有实例 会先发一个登记过的消息
    // （见 cppsekaiForceQuitMessage），那种关法不弹这张卡。
    bool closeAsk = false;
    // 删除谱面文件 的确认卡（菜单 编辑>删除 或 曲目右键>删除谱面文件）。
    //
    // 删的是**本地磁盘上的 .sus**，删掉就没了 —— 这是整个程序里唯一一个会毁掉
    // 用户数据的动作，所以必须问一句，而且要说清楚删的是哪个文件。
    bool deleteAsk = false;
    int deleteAskIndex = -1;                 // entries 里的下标（删完把光标挪到附近那首）
    std::string deleteAskLabel;              // 曲名（卡片上显示）
    std::string deleteAskDir;                // 文件所在目录（卡片上显示）
    std::string deleteAskSummary;            // "将删除 N 个文件：…"
    std::vector<std::string> deleteAskFiles; // 真的会删的文件列表，**提出请求时就定下来**
#ifdef _WIN32
    // Headless check (CPSEKAI_MULTIASK=1): raise the card at startup. Clicking the
    // combo is the only other way to get here, and a posted click does not reach an
    // ImGui button, so this is how the entrance animation gets looked at.
    if (std::getenv("CPSEKAI_MULTIASK") != nullptr) {
        multiInstanceAsk = true;
    }
    // Same for 导入: CPSEKAI_IMPORTASK=1 raises the confirmation card over the
    // active profile's own file, which is the one thing about it that cannot be
    // reached from a script.
    if (std::getenv("CPSEKAI_IMPORTASK") != nullptr) {
        importPath = userDataFile;
        importWho = account.name.empty() ? "(无昵称)" : account.name;
        importScores = scores.size();
        importAsk = true;
    }
#endif
    // Is there a game controller at all? The settings card has to know, and it is
    // a lambda defined right here - long before `pad` itself exists (the SDL
    // controller setup is further down), so it cannot look at that pointer and a
    // later declaration would not be in scope for it. runFrame() refreshes this
    // once a frame from the one place that owns `pad`; see the pad poll there.
    // 按键映射卡片（2026-10-11）：演奏页那一行「按键映射 …」点开的就是它。
    // 12 个 lane 的网格从设置卡片里搬到了这里，页面上只剩一行摘要。
    // alive 和 eulaAlive 一样，是为了让关闭动画播完再停手（见 beginCard）。
    bool keymapCardOpen = false;
    bool keymapCardAlive = false;
    // 默认歌手偏好（2026-11-01）：演奏页那一行点开的就是它。
    // jp 是 music-vocals.json 里 singers 数组的原文（defaultVocalIndex 逐字比），
    // zh 只用于显示。表按组合排，卡片照着 unit 分组画。
    struct VocalPrefSinger
    {
        const char* jp;
        const char* zh;
        int unit; // 0 Leo/need 1 MMJ 2 VBS 3 WxS 4 25 時 5 虚拟歌手
    };
    static const VocalPrefSinger kVocalPrefSingers[] = {
        {"星乃一歌", "星乃一歌", 0}, {"天馬咲希", "天马咲希", 0},
        {"望月穂波", "望月穗波", 0}, {"日野森志歩", "日野森志步", 0},
        {"花里みのり", "花里实乃里", 1}, {"桐谷遥", "桐谷遥", 1},
        {"桃井愛莉", "桃井爱莉", 1}, {"日野森雫", "日野森雫", 1},
        {"小豆沢こはね", "小豆泽心羽", 2}, {"白石杏", "白石杏", 2},
        {"東雲彰人", "东云彰人", 2}, {"青柳冬弥", "青柳冬弥", 2},
        {"天馬司", "天马司", 3}, {"鳳えむ", "凤笑梦", 3},
        {"草薙寧々", "草薙宁宁", 3}, {"神代類", "神代类", 3},
        {"宵崎奏", "宵崎奏", 4}, {"朝比奈まふゆ", "朝比奈真冬", 4},
        {"東雲絵名", "东云绘名", 4}, {"暁山瑞希", "晓山瑞希", 4},
        {"初音ミク", "初音未来", 5}, {"鏡音リン", "镜音铃", 5},
        {"鏡音レン", "镜音连", 5}, {"巡音ルカ", "巡音流歌", 5},
        {"MEIKO", "MEIKO", 5}, {"KAITO", "KAITO", 5},
    };
    static const char* kVocalPrefUnits[6] = {
        "Leo/need", "MORE MORE JUMP!", "Vivid BAD SQUAD",
        "Wonderlands×Showtime", "25時、ナイトコードで。", "虚拟歌手",
    };
    bool vocalPrefCardOpen = false;
    bool vocalPrefCardAlive = false;
    // 日志分类开关卡片（设置 > 系统 > 诊断 > 日志输出）。分类定义见 platform/Log.hpp。
    bool logCardOpen = false;
    bool logCardAlive = false;
    static const char* kLogCatLabels[platform::LogCatCount] = {
        "系统（启动/窗口/菜单）",
        "选曲（界面/下载/猜歌）",
        "剧情（教学/脚本）",
        "演奏（判定/暂停/结算）",
        "音频（播放/音效）",
        "输入（手柄/键盘/触摸）",
        "渲染（OpenGL/帧统计）",
        "多人游玩（房间同步）",
    };
#ifdef _WIN32
    if (std::getenv("CPSEKAI_LOGCARD") != nullptr) {
        logCardOpen = true;
    }
#endif
#ifdef _WIN32
    // 无头检查（CPSEKAI_VOCALPREF=1）：和 CPSEKAI_KEYMAP 一个路子，截图能看这张卡。
    if (std::getenv("CPSEKAI_VOCALPREF") != nullptr) {
        vocalPrefCardOpen = true;
    }
#endif
    // 演奏页那一行按钮显示什么：当前偏好的中文摘要。
    auto vocalPrefSummary = [&]() -> std::string {
        if (userSettings.vocalPref == 1) {
            return "虚拟歌手 ver";
        }
        if (userSettings.vocalPref == 2 && !userSettings.vocalPrefSinger.empty()) {
            for (const VocalPrefSinger& row : kVocalPrefSingers) {
                if (userSettings.vocalPrefSinger == row.jp) {
                    return std::string("指定歌手　") + row.zh;
                }
            }
            return std::string("指定歌手　") + userSettings.vocalPrefSinger;
        }
        return "セカイver";
    };
#ifdef _WIN32
    // Headless check (CPSEKAI_KEYMAP=1): raise the 按键映射 card at boot, the way
    // CPSEKAI_MULTIASK raises its own - a posted click does not reach an ImGui
    // button, so this is the only way a --screenshot run can look at the card.
    if (std::getenv("CPSEKAI_KEYMAP") != nullptr) {
        keymapCardOpen = true;
    }
#endif
    bool padConnected = false;
    auto drawSettingsCard = [&]() {
        static bool settingsAlive = false;
        if (showDebug) {
            settingsAlive = true;
        }
        if (!settingsAlive) {
            return;
        }
        // Only this card's widgets join the pad's focus ring (see ui::PadScope):
        // the song select's combos are drawn on the same frame and would
        // otherwise show up in the middle of the D-pad's walk. During the close
        // animation showDebug is already false, so the ring is let go with it.
        ui::PadScope padScope(showDebug);
        // pjsk style settings panel (tabbed card, pjsk sliders).
        const float s = ui::scale();
        // A wide landscape panel: the official settings dialog measures 1168x990
        // (1.18:1) and this is the same shape. The two-column grid is what makes
        // it possible - with one column per page the content was 1000+ px tall
        // and 判定 alone needed 1076 against a 845 view; two columns halve that
        // (the tallest page is now 768) and every page fits without scrolling.
        // 卡片高度跟着当前页的内容走（2026-11-01）：固定 780 时，内容少的页
        // （关于 340、系统 504）底部空出两三百像素，看着像没画完。这里用上一帧
        // 量到的 used/view 差把高度收敛到"刚好包住内容 + 10px"，按页分别记住 ——
        // 第一帧仍是 780，第二帧起就是合适的高度，之后差值归零不再动。
        // 卡片左上角固定在 (18,18)，所以变矮是从底部收，顶栏不会跳。
        static float tabCardH[7] = {0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f};
        const int cardTab = std::clamp(settingsTab, 0, 6);
        const float cardH = tabCardH[cardTab] > 0.0f ? tabCardH[cardTab] : 780.0f * s;
        ImVec2 cardSize = ImVec2(920.0f * s, cardH);
        ImVec2 cardCenter = ImVec2(18.0f * s + cardSize.x * 0.5f, 18.0f * s + cardSize.y * 0.5f);
        const float interior = cardSize.x - 56.0f * s;
        const float padX = 28.0f * s;
        // The tab row IS the header: no 设置 title above it (the official row
        // has none) and the close X sits at its right end. kCloseHit + its
        // 8*s margin is 46*s, which is exactly the row height, so the X lands
        // inside the band by itself - that is why the row has no other padding.
        const float tabH = ui::tabRowHeight();
        const float closeZone = 54.0f * s;
        bool closeClicked = false;
        if (ui::beginCard("##settings", &cardCenter, &cardSize, true, false, &closeClicked, showDebug,
                /*tabBandH=*/tabH)) {
            if (closeClicked) {
                showDebug = false;
                keymapCardOpen = false;
                vocalPrefCardOpen = false;
                logCardOpen = false; // 副卡片跟着收，别留一张孤零零的浮着
            }
            const float cardLeft = cardCenter.x - cardSize.x * 0.5f;
            const float cardTop = cardCenter.y - cardSize.y * 0.5f;
            ImGui::SetCursorScreenPos(ImVec2(cardLeft, cardTop));

            // Hoisted out of this lambda (see settingsTab): the pad's LB/RB
            // changes it from the input side, where a function-local static is
            // simply unreachable.
            int& tab = settingsTab;
            ui::tabBar("settings-tabs",
                {std::string("演奏"), std::string("画面"), std::string("外观"), std::string("判定"),
                    std::string("系统"), std::string("账户"), std::string("关于")},
                &tab, cardSize.x, closeZone);

            // ImGui::Text starts each line at the window's left edge
            // (padding is 0); pin content lines to the card interior.
            const auto contentLeft = [&]() {
                ImGui::SetCursorScreenPos(ImVec2(cardLeft + padX, ImGui::GetCursorScreenPos().y));
            };

            // Two-column layout (2026-10-11). The card is wide now, and a single
            // column of full-width rows just stretches every slider into a long
            // ribbon - the official dialog lays its settings out as a GRID
            // instead (两个组并排), which is what "wider" is actually for.
            // `colSet(n)` parks the cursor at the top of column n, kept because
            // ImGui::ItemSize resets cursor.x to the window's left edge after
            // every item - so each widget in a column has to re-aim.
            // `twoCols(left, right)` draws one row of two blocks: both start at
            // the same y, and the row ends below whichever block is taller.
            const float colGap = 48.0f * s;
            const float colW = (interior - colGap) * 0.5f;
            const auto colSet = [&](int col) {
                ImGui::SetCursorScreenPos(ImVec2(cardLeft + padX + static_cast<float>(col) * (colW + colGap),
                    ImGui::GetCursorScreenPos().y));
            };
            const auto twoCols = [&](auto&& drawLeft, auto&& drawRight) {
                const float y0 = ImGui::GetCursorScreenPos().y;
                ImGui::SetCursorScreenPos(ImVec2(cardLeft + padX, y0));
                drawLeft(colW);
                const float yLeft = ImGui::GetCursorScreenPos().y;
                ImGui::SetCursorScreenPos(ImVec2(cardLeft + padX + colW + colGap, y0));
                drawRight(colW);
                const float yRight = ImGui::GetCursorScreenPos().y;
                ImGui::SetCursorScreenPos(ImVec2(cardLeft + padX, std::max(yLeft, yRight)));
            };

            ImGui::PushStyleColor(ImGuiCol_Text, ui::kBodyText);
            ImGui::PushStyleColor(ImGuiCol_PopupBg, IM_COL32(250, 250, 253, 255));
            ImGui::PushStyleColor(ImGuiCol_FrameBg, IM_COL32(224, 224, 235, 255));
            ImGui::PushStyleColor(ImGuiCol_FrameBgHovered, IM_COL32(214, 214, 228, 255));
            ImGui::PushStyleColor(ImGuiCol_FrameBgActive, IM_COL32(205, 205, 222, 255));
            // The combos in this card are all ui::combo now (white pill, its own
            // colours pushed inside - see game/Ui.cpp), so these Button greys only
            // reach the InputInt steppers' +/- arrows. Pinned to the frame's greys
            // so those read as part of the field instead of as ImGui's default
            // BLUE squares.
            ImGui::PushStyleColor(ImGuiCol_Button, IM_COL32(224, 224, 235, 255));
            ImGui::PushStyleColor(ImGuiCol_ButtonHovered, IM_COL32(214, 214, 228, 255));
            ImGui::PushStyleColor(ImGuiCol_ButtonActive, IM_COL32(205, 205, 222, 255));
            ImGui::PushStyleVar(ImGuiStyleVar_FrameRounding, 12.0f * s);
            ImGui::PushStyleVar(ImGuiStyleVar_FramePadding, ImVec2(10.0f * s, 6.0f * s));
            ImGui::PushFont(game::bodyFont(), 23.0f * s);
            ImGui::PushItemWidth(interior);

            // Everything below the tab bar lives in a clipping child: the 画面
            // tab is taller than the card, and a row that runs past the bottom
            // ends up underneath the 关闭 button (submitted later, so it eats
            // the clicks). Scrolling here keeps every row reachable.
            // Switching tabs slides the new page up into place instead of
            // swapping it in a single frame. Purely a vertical offset, so it also
            // works for the rows drawn by hand (which a fade would not cover).
            static int lastTab = tab;
            static float tabIn = 1.0f;
            if (tab != lastTab) {
                lastTab = tab;
                tabIn = 0.0f;
            }
            tabIn = std::min(1.0f, tabIn + ImGui::GetIO().DeltaTime / 0.18f);
            const float tabEase = 1.0f - (1.0f - tabIn) * (1.0f - tabIn) * (1.0f - tabIn);
            const float tabSlide = (1.0f - tabEase) * 14.0f * s;

            const float contentTop = ImGui::GetCursorScreenPos().y;
            const float contentBottom = cardCenter.y + cardSize.y * 0.5f - 74.0f * s;
            ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(0.0f, 0.0f));
            // The tab scrolls when it is taller than the card (画面 has plenty of
            // rows). Not ImGuiWindowFlags_NoScrollbar any more, and the bar is
            // styled for the light card instead of ImGui's dark default.
            ImGui::PushStyleColor(ImGuiCol_ScrollbarBg, IM_COL32(226, 226, 236, 150));
            ImGui::PushStyleColor(ImGuiCol_ScrollbarGrab, IM_COL32(152, 152, 174, 220));
            ImGui::PushStyleColor(ImGuiCol_ScrollbarGrabHovered, IM_COL32(126, 126, 152, 240));
            ImGui::PushStyleColor(ImGuiCol_ScrollbarGrabActive, IM_COL32(106, 106, 132, 255));
            ImGui::SetCursorScreenPos(ImVec2(cardCenter.x - cardSize.x * 0.5f, contentTop));
            ImGui::BeginChild("##tabcontent",
                ImVec2(cardSize.x, std::max(40.0f * s, contentBottom - contentTop)),
                ImGuiChildFlags_None, ImGuiWindowFlags_NoBackground);
            // The child draws into its own list, so the card has to be told
            // about it or the whole tab body (sliders, checkboxes, native Text)
            // would sit at full size and opacity while the card animates - see
            // ui::cardSubList.
            ui::cardSubList(ImGui::GetWindowDrawList());
            ImGui::PopStyleVar();
            // Touch drag scroll: the finger travel banked by the SDL_FINGER*
            // handler, applied to *this* child by hand (see uiTouchScrollPx).
            // AllowWhenBlockedByActiveItem is deliberate: the gesture the row
            // under the finger would otherwise own (a slider drag) is a
            // horizontal one, and the axis was already decided before any of
            // this was banked - so a vertical swipe over a slider scrolls the
            // page instead of being swallowed. Deltas from a drag that is not
            // over this child (the song list is drawn on the same frame) are
            // dropped rather than left to fire later.
            if (uiTouchScrollPx != 0.0f) {
                if (ImGui::IsWindowHovered(ImGuiHoveredFlags_AllowWhenBlockedByActiveItem)) {
                    ImGui::SetScrollY(ImGui::GetScrollY() - uiTouchScrollPx);
                }
                uiTouchScrollPx = 0.0f;
            }
            // Window-local coordinates: an absolute screen y here would pin the
            // first row in place while the rest of the tab scrolls under it.
            ImGui::SetCursorPos(ImVec2(padX, tabSlide));

            if (tab == 0) {
                // 演奏页：两栏各自成组（2026-11-01）。原来是"一条通栏灰条 + 两列控件" ——
                // 宽屏上标题一路撑到 864 宽，控件也被拉成一长条，看着很空。
                // 现在每组标题只占自己那一栏（sectionLabel 收列宽），视线按左右两列走，
                // 和原作设置页一个样子。
                twoCols(
                    [&](float w) {
                        colSet(0);
                        ui::sectionLabel("音量", w);
                        colSet(0);
                        ImGui::Text("BGM 音量");
                        float bgmPct = userSettings.bgmVolume * 100.0f;
                        colSet(0);
                        if (ui::slider("bgmvol", &bgmPct, 0.0f, 100.0f, 5.0f, "%.0f%%", w)) {
                            userSettings.bgmVolume = std::clamp(bgmPct / 100.0f, 0.0f, 1.0f);
                            // Takes effect immediately: the chart track, the select
                            // preview and the result BGM all read this master.
                            audio.setBgmVolume(userSettings.bgmVolume);
                            persistUserData();
                        }
                        colSet(0);
                        ImGui::Text("音效音量");
                        float sePct = seVolume * 100.0f;
                        colSet(0);
                        if (ui::slider("sevol", &sePct, 0.0f, 100.0f, 5.0f, "%.0f%%", w)) {
                            seVolume = std::clamp(sePct / 100.0f, 0.0f, 1.0f);
                            // Hit SE read `seVolume` directly; the UI clicks are bound
                            // with their own base gain, so re-bind them here.
                            ui::bindSe(&audio, 0.8f * seVolume);
                            persistUserData();
                        }
                    },
                    [&](float w) {
                        colSet(1);
                        ui::sectionLabel("手感", w);
                        colSet(1);
                        ImGui::Text("音频偏移");
                        static float offsetMs = static_cast<float>(gUserOffsetSec * 1000.0);
                        colSet(1);
                        if (ui::slider("offset", &offsetMs, -2000.0f, 2000.0f, 5.0f, "%+.0f ms", w)) {
                            audio.setUserOffset(static_cast<double>(offsetMs) / 1000.0);
                        }
                        colSet(1);
                        ImGui::Text("音符速度");
                        float speed = noteSpeed;
                        colSet(1);
                        // The slider publishes its own row rect (anchor id):
                        // only it knows where the -/+ buttons end, and guessing
                        // left the spotlight ring cutting through them.
                        if (ui::slider("speed", &speed, 1.0f, 12.0f, 0.1f, "%.1f", w, true,
                                "settings.speed")) {
                            noteSpeed = speed;
                            core_api::setPreviewConfig(0, 1, 1, 1, 0, 0, noteSpeed, 1.0f, 0.6f, 0.0f, 1.0f, 0.85f);
                        }
                    });
                twoCols(
                    [&](float w) {
                        colSet(0);
                        ui::sectionLabel("奖励", w);
                        colSet(0);
                        // 倍率直接写进标题，省掉原来下面那行说明（2026-10-11 精简）。
                        ImGui::Text("演出能量（经验 ×%.0f）",
                            game::liveBonusExpMultiplier(userSettings.liveBonus));
                        float liveBonusPct = static_cast<float>(userSettings.liveBonus);
                        colSet(0);
                        if (ui::slider("livebonus", &liveBonusPct, 0.0f, 100.0f, 1.0f, "%.0f", w)) {
                            userSettings.liveBonus = std::clamp(static_cast<int>(liveBonusPct + 0.5f), 0, 100);
                            persistUserData();
                        }
                    },
                    [&](float w) {
                        colSet(1);
                        ui::sectionLabel("玩法", w);
                        colSet(1);
                        ImGui::Text("默认歌手");
                        colSet(1);
                        // 26 个歌手塞不进设置页，选项在独立卡片里。
                        // 2026-11-01：从「输入」挪上来 —— 它决定的是放谁的版本，
                        // 是玩法不是按键。
                        const std::string vocalLabel = vocalPrefSummary();
                        if (ui::capsuleButton(vocalLabel.c_str(), ImVec2(w, 40.0f * s), false)) {
                            vocalPrefCardOpen = true;
                        }
                        colSet(1);
                        // 自动演出 (moved here from 画面): it is a play-mode switch,
                        // not a display one. checkBox returns the *new* value, so
                        // gate on a real change - gating on the return value made
                        // the box impossible to untick.
                        bool autoPlayBox = autoPlay;
                        ui::checkBox("自动演出", &autoPlayBox, w);
                        if (autoPlayBox != autoPlay) {
                            autoPlay = autoPlayBox;
                            userSettings.autoplay = autoPlayBox;
                            persistUserData();
                        }
                        // 演出背景（设置 > 演出 > MV）。对应原作
                        // LiveSettingData.LiveModeType：2D MV 播 .mp4 / .usm，
                        // 没有 2D MV 的歌退回封面。
                        colSet(1);
                        ui::sectionLabel("MV", w);
                        colSet(1);
                        {
                            const std::vector<std::string> mvItems{"无 MV", "原曲 MV", "2D MV"};
                            int mvSel = std::clamp(userSettings.mvMode, 0, 2);
                            ImGui::SetNextItemWidth(w);
                            bool mvPicked = ui::combo("##mvmode",
                                mvItems[static_cast<std::size_t>(mvSel)].c_str(), mvItems, &mvSel, w);
                            mvPicked |= ui::padComboNudge(&mvSel, 3);
                            if (mvPicked) {
                                userSettings.mvMode = mvSel;
                                persistUserData();
                            }
                        }
                    });
                twoCols(
                    [&](float w) {
                        colSet(0);
                        ui::sectionLabel("输入", w);
                        colSet(0);
                        ImGui::Text("按键映射");
                        colSet(0);
                        // 只留一行「摘要 + 打开」，12 个 lane 的网格搬进了独立卡片
                        // （keymapCardOpen，绘制见下面的 drawKeymapCard）。
                        std::string keySummary;
                        for (int lane = 0; lane < 12; ++lane) {
                            keySummary += SDL_GetKeyName(laneKeys[lane]);
                        }
                        // 现在这一栏只有半张卡片宽（292 而不是 864），摘要得再短一点，
                        // 否则"按键映射"四个字后面直接被切掉。
                        if (keySummary.size() > 8) {
                            keySummary = keySummary.substr(0, 7) + "…";
                        }
                        char keyLabel[96];
                        std::snprintf(keyLabel, sizeof(keyLabel), "按键映射　%s", keySummary.c_str());
                        if (ui::capsuleButton(keyLabel, ImVec2(w, 40.0f * s), false)) {
                            keymapCardOpen = true;
                        }
                        // 中二节奏手台（CHUNITHM 家用手台）：16/32 键键盘固件，
                        // 固定键位见 design-notes/chunithm-pad.md。默认关 —— 它只
                        // 在演奏中接管那 12 个键，菜单里仍是普通键盘。
                        // 2026-12-09 起整块隐藏（kShowChuniPadUi），见那个常量的
                        // 注释；隐藏时连那一行说明也不留，这一栏就只剩按键映射。
                        if constexpr (kShowChuniPadUi) {
                            colSet(0);
                            bool chuniPadBox = userSettings.chuniPad;
                            ui::checkBox("中二节奏手台", &chuniPadBox, w);
                            if (chuniPadBox != userSettings.chuniPad) {
                                userSettings.chuniPad = chuniPadBox;
                                persistUserData();
                                platform::logf(platform::LogSystem, "[settings] chunithm pad %s\n",
                                    userSettings.chuniPad ? "on" : "off");
                                std::fflush(stdout);
                            }
                            if (userSettings.chuniPad) {
                                colSet(0);
                                // TextWrapped() re-pushes wrap-at-window-edge, so the
                                // column width has to go through TextUnformatted().
                                ImGui::PushTextWrapPos(ImGui::GetCursorPosX() + w);
                                ImGui::TextUnformatted("中间 12 列（上下排）= 12 轨，AIR 键 = Flick");
                                ImGui::PopTextWrapPos();
                            }
                        }
                    },
                    [&](float w) {
                        // 手柄震动 + 震动: everything under here needs a pad with
                        // motors to mean anything, so the whole run is hidden when
                        // none is plugged in (padConnected, refreshed in runFrame).
                        // Not greyed out like 多人演出 - there is no pad to enable
                        // them on, and a settings page full of dead switches is
                        // worse than a short one. The values keep living in the
                        // profile, so plugging a pad in brings them back as they
                        // were left.
                        if (!padConnected) {
                            return;
                        }
                        colSet(1);
                        ui::sectionLabel("手柄", w);
                        colSet(1);
                        ImGui::Text("手柄震动");
                        // Scales the song-start buzz and the result screen's score
                        // roll (see the `rumble` lambda). 0 turns both off; a pad
                        // without motors ignores it either way.
                        float rumblePct = userSettings.padRumble * 100.0f;
                        colSet(1);
                        if (ui::slider("padrumble", &rumblePct, 0.0f, 100.0f, 5.0f, "%.0f%%", w)) {
                            userSettings.padRumble = std::clamp(rumblePct / 100.0f, 0.0f, 1.0f);
                            persistUserData();
                        }
                        colSet(1);
                        ImGui::Text("震动");
                        // Which hits are worth a kick. The strength / master switch
                        // is the slider above; these pick the moments.
                        colSet(1);
                        bool rumbleFlickBox = userSettings.rumbleFlick;
                        ui::checkBox("命中 Flick 时震动", &rumbleFlickBox, w);
                        if (rumbleFlickBox != userSettings.rumbleFlick) {
                            userSettings.rumbleFlick = rumbleFlickBox;
                            persistUserData();
                        }
                        colSet(1);
                        bool rumbleCriticalBox = userSettings.rumbleCritical;
                        ui::checkBox("命中绝赞（黄键）时震动", &rumbleCriticalBox, w);
                        if (rumbleCriticalBox != userSettings.rumbleCritical) {
                            userSettings.rumbleCritical = rumbleCriticalBox;
                            persistUserData();
                        }
                        colSet(1);
                        bool rumbleMissBox = userSettings.rumbleMiss;
                        ui::checkBox("MISS 时震动", &rumbleMissBox, w);
                        if (rumbleMissBox != userSettings.rumbleMiss) {
                            userSettings.rumbleMiss = rumbleMissBox;
                            persistUserData();
                        }
                    });
            } else if (tab == 1) {
                // 画面：两块并排，每块自带标题条（2026-11-01 重排）。
                // 原来两条通栏灰条一路撑满 864px，控件也被拉成细长一条。
                static constexpr int kResCount = 10;
                static constexpr int kResW[kResCount] = {640, 800, 960, 1024, 1120, 1280, 1366, 1600, 1920, 2560};
                static constexpr int kResH[kResCount] = {360, 450, 540, 576, 630, 720, 768, 900, 1080, 1440};
                // Applies the chosen size: the window when it is not fullscreen
                // (there the desktop size wins until exit), the offscreen render
                // target always - in the fixed render mode that is what actually
                // decides how much the game draws.
                auto applySize = [&]() {
                    resW = std::clamp(resW, 320, 7680);
                    resH = std::clamp(resH, 240, 4320);
                    userSettings.windowWidth = resW;
                    userSettings.windowHeight = resH;
                    if (windowMode != 2) {
                        // The window is clamped to the desktop (same rule as at
                        // boot); resW/resH - the render size - keeps the chosen
                        // value, so choosing e.g. 2560x1440 for the fixed render
                        // mode still works on a smaller screen.
                        int winW = resW;
                        int winH = resH;
                        fitWindowToDesktop(winW, winH, 48, false);
                        SDL_SetWindowSize(window, winW, winH);
                        SDL_SetWindowPosition(window, SDL_WINDOWPOS_CENTERED, SDL_WINDOWPOS_CENTERED);
                    }
                    applyRenderMode();
                    persistUserData();
                };
                int resIdx = [](int w, int h) {
                    for (int i = 0; i < kResCount; ++i) {
                        if (kResW[i] == w && kResH[i] == h) {
                            return i;
                        }
                    }
                    return kResCount; // 自定义…
                }(resW, resH);

                twoCols(
                    [&](float w) {
                        colSet(0);
                        ui::sectionLabel("界面与渲染", w);
                        colSet(0);
                        // UI zoom for the two screens that are laid out on a
                        // virtual canvas. The play screen is not affected on
                        // purpose.
                        ImGui::Text("界面缩放");
                        float uiScalePct = userSettings.uiScale * 100.0f;
                        colSet(0);
                        if (ui::slider("uiscale", &uiScalePct, 70.0f, 150.0f, 5.0f, "%.0f%%", w)) {
                            const float next = std::clamp(uiScalePct / 100.0f, 0.7f, 1.5f);
                            if (next != userSettings.uiScale) {
                                userSettings.uiScale = next;
                                persistUserData();
                            }
                        }
                        // 选曲页是固定两栏（列表 912 + 手机 754 + 边距 = 1920），
                        // 放大超过 100% 两栏必然重叠，所以那一页 / 最终确认页把
                        // 缩放上限锁在 100%（SongSelect.cpp 的 fit/scale）。结算页
                        // 是单栏，不受这个上限影响 —— 写清楚，免得以为滑杆失灵。
                        colSet(0);
                        ui::caption("选曲和演出时仅能设置最高 100% 缩放", 16.0f * ui::scale(),
                            ui::kTitleText, w);
                        colSet(0);
                        ImGui::Text("渲染模式");
                        colSet(0);
                        // Not `static`: a profile switch replaces the whole
                        // settings struct and a stale index would show the wrong
                        // mode.
                        static const std::vector<std::string> kRenderModeItems = {
                            "跟随窗口分辨率", "固定分辨率"};
                        int renderModeSel = userSettings.renderScale;
                        const int renderSel = std::clamp(renderModeSel, 0, 1);
                        bool renderPicked = ui::combo("##renderscale", kRenderModeItems[renderSel].c_str(),
                            kRenderModeItems, &renderModeSel, w);
                        renderPicked |= ui::padComboNudge(&renderModeSel, 2);
                        if (renderPicked) {
                            userSettings.renderScale = std::clamp(renderModeSel, 0, 1);
                            applyRenderMode();
                            persistUserData();
                        }
                        // 性能：原来单独占一行两栏，"显示帧率"一个人待在右栏、
                        // 左边空掉半张卡（2026-11-01 合并）。现在它就在读数下面，
                        // 这个 checkbox 本来也是给这一组读数用的。
                        colSet(0);
                        ui::sectionLabel("性能", w);
                        colSet(0);
                        ImGui::Text("帧率上限");
                        static float fpsLimitF = static_cast<float>(fpsLimit);
                        colSet(0);
                        if (ui::slider("fps", &fpsLimitF, 0.0f, 240.0f, 5.0f, "%.0f fps", w)) {
                            fpsLimitLive = static_cast<int>(fpsLimitF);
                        }
                        colSet(0);
                        bool showFpsBox = showFps;
                        ui::checkBox("显示帧率", &showFpsBox, w);
                        if (showFpsBox != showFps) {
                            showFps = showFpsBox;
                            persistUserData();
                        }
                        colSet(0);
                        ImGui::Text("当前 %.0f fps",
                            1.0 / std::max(1e-6, lastFrameDeltaSec));
                    },
                    [&](float w) {
                        colSet(1);
                        ui::sectionLabel("窗口", w);
                        colSet(1);
                        ImGui::Text("分辨率");
                        colSet(1);
                        static const std::vector<std::string> kResItems = {
                            "640 x 360", "800 x 450", "960 x 540", "1024 x 576", "1120 x 630",
                            "1280 x 720", "1366 x 768", "1600 x 900", "1920 x 1080", "2560 x 1440",
                            "自定义…"};
                        bool resPicked = ui::combo("##resolution",
                            kResItems[std::clamp(resIdx, 0, kResCount)].c_str(), kResItems, &resIdx, w);
                        // Pad: left / right walk this combo's options (see padComboNudge).
                        resPicked |= ui::padComboNudge(&resIdx, kResCount + 1);
                        if (resPicked) {
                            if (resIdx < kResCount) {
                                resW = kResW[resIdx];
                                resH = kResH[resIdx];
                                applySize();
                            }
                        }
                        if (resIdx >= kResCount) {
                            // Committed on Enter / focus loss, not per keystroke:
                            // "1280" typed digit by digit would otherwise resize
                            // the window four times on the way there.
                            static int customW = resW;
                            static int customH = resH;
                            const float half = (w - 8.0f * s) * 0.5f;
                            colSet(1);
                            ImGui::SetNextItemWidth(half);
                            ImGui::InputInt("##resw", &customW, 16, 160);
                            const bool editedW = ImGui::IsItemDeactivatedAfterEdit();
                            ImGui::SameLine();
                            ImGui::SetNextItemWidth(half);
                            ImGui::InputInt("##resh", &customH, 16, 160);
                            const bool editedH = ImGui::IsItemDeactivatedAfterEdit();
                            if (editedW || editedH) {
                                resW = customW;
                                resH = customH;
                                applySize();
                            }
                        }
                        colSet(1);
                        ImGui::Text("窗口模式");
                        static int winMode = windowMode;
                        static const std::vector<std::string> kWindowModeItems = {
                            "borderless", "windowed", "fullscreen"};
                        colSet(1);
                        const int winSel = std::clamp(winMode, 0, 2);
                        bool winPicked = ui::combo("##window-mode", kWindowModeItems[winSel].c_str(),
                            kWindowModeItems, &winMode, w);
                        winPicked |= ui::padComboNudge(&winMode, 3);
                        if (winPicked) {
                            windowMode = winMode;
                            if (winMode == 2) {
                                SDL_SetWindowFullscreen(window, SDL_WINDOW_FULLSCREEN_DESKTOP);
                            } else {
                                SDL_SetWindowFullscreen(window, 0);
                                SDL_SetWindowBordered(window, winMode == 1 ? SDL_TRUE : SDL_FALSE);
                                // Leaving fullscreen and re-applying the frame drops
                                // WS_THICKFRAME (see the boot sequence), so put the
                                // resize frame back explicitly.
                                SDL_SetWindowResizable(window, SDL_TRUE);
                            }
                        }
                        // 原生菜单栏（2026-11-01 从「系统集成」挪来）：它改的是窗口的
                        // 非客户区，跟分辨率 / 窗口模式是一类东西。
                        colSet(1);
                        bool menuBarBox = userSettings.nativeMenuBar;
                        ui::checkBox("原生菜单栏", &menuBarBox, w);
                        if (menuBarBox != userSettings.nativeMenuBar) {
                            userSettings.nativeMenuBar = menuBarBox;
                            // 挂/摘**不在这里做**：SetMenu 会重排非客户区（WM_NCCALCSIZE
                            // 一类的同步消息），而这正是"从 ImGui 帧中间动窗口"最不该干的
                            // 事 —— 跟玻璃实现同一个理由。帧外那段 refreshNativeMenuBar
                            // 会在这一帧结束后按设置自己挂/摘。
                            persistUserData();
                        }
                    });
            } else if (tab == 2) {
                // 外观：每块自带标题条（2026-11-01 重排，同演奏页）。
                // 画面页原来 16 项、要滚 340px；拆开之后两页都放得下。
                twoCols(
                    [&](float w) {
                        colSet(0);
                        ui::sectionLabel("界面", w);
                        colSet(0);
                        bool showProgressBox = showProgressBar;
                        ui::checkBox("显示播放进度条", &showProgressBox, w);
                        if (showProgressBox != showProgressBar) {
                            showProgressBar = showProgressBox;
                            persistUserData();
                        }
                        colSet(0);
                        // Splash style: static image (0) vs classic progress bar (1).
                        // Only read at startup, so a change takes effect next launch.
                        // 2026-11-01：原来自己一个「开屏」组，整栏就只有这一个 checkbox，
                        // 标题占的宽度比内容还多 —— 并回「界面」。
                        bool classicSplashBox = userSettings.splashStyle != 0;
                        ui::checkBox("经典开屏画面", &classicSplashBox, w);
                        if (classicSplashBox != (userSettings.splashStyle != 0)) {
                            userSettings.splashStyle = classicSplashBox ? 1 : 0;
                            persistUserData();
                        }
                    },
                    [&](float w) {
                        colSet(1);
                        ui::sectionLabel("打击特效", w);
                        colSet(1);
                        // 弱化打击特效: pjsk's light effect profile. Only the basic
                        // layer of a hit burst survives - the judgement spark and a
                        // flick's flash - so the lane lights, the auras drawn under
                        // the notes and the particles a long note burns while held
                        // all go away. It is also the single biggest cut in
                        // per-frame overdraw, which is what a weak integrated GPU
                        // feels first. Takes effect on the next spawned particle.
                        bool simpleFxBox = simpleEffects;
                        ui::checkBox("弱化打击特效", &simpleFxBox, w);
                        if (simpleFxBox != simpleEffects) {
                            simpleEffects = simpleFxBox;
                            core_api::setSimpleEffect(simpleEffects);
                            persistUserData();
                        }
                    });
                twoCols(
                    [&](float w) {
                        colSet(0);
                        ui::sectionLabel("背景", w);
                        colSet(0);
                        // Song-select background: the built-in gradient, the user's
                        // desktop wallpaper (blurred + dimmed), or nothing at all so
                        // the window itself is see-through (Aero glass on Win7).
                        ImGui::Text("选曲背景");
                        static int bgMode = userSettings.bgStyle;
                        colSet(0);
                        ImGui::SetNextItemWidth(w);
                        // The Aero entry only exists where Aero does - see aeroGlassAvailable.
                        const std::vector<std::string> bgItems = aeroGlass
                            ? std::vector<std::string>{"默认渐变", "桌面壁纸", "Aero 玻璃"}
                            : std::vector<std::string>{"默认渐变", "桌面壁纸"};
                        const int bgCount = aeroGlass ? 3 : 2;
                        const int bgSel = std::clamp(bgMode, 0, bgCount - 1);
                        bool bgPicked = ui::combo("##bgstyle", bgItems[static_cast<std::size_t>(bgSel)].c_str(),
                            bgItems, &bgMode, w);
                        bgPicked |= ui::padComboNudge(&bgMode, bgCount);
                        if (bgPicked) {
                            // Aero 玻璃在 DWM 合成关掉的机器上（Win7 基础/经典主题、
                            // 组策略、部分虚拟机）只会画出一块纯黑。别让玩家点进
                            // 去才发现，直接把选择退回「桌面壁纸」并写日志。
                            if (bgMode == 2 && !aeroCompositionOn()) {
                                platform::logf(platform::LogSystem,
                                    "[bg] Aero glass refused: dwm composition is off (Basic/Classic theme)\n");
                                std::fflush(stdout);
                                bgMode = 1;
                            }
                            userSettings.bgStyle = bgMode;
                            // The frameless choice lives in the profile but is only in force
                            // while the background is the Aero one (see the declaration).
                            glassMode = userSettings.bgStyle == 2 ? std::clamp(userSettings.glassMode, 0, 2) : 0;
                            refreshSelectBackdrop();
                            // The play screen shares the setting, and switching it has
                            // to touch the window too: the frame is what makes the
                            // client area see-through in the first place.
                            renderer.setTransparentBackground(userSettings.bgStyle == 2);
#ifdef _WIN32
                            // Only the Aero background needs an extended frame.
                            requestGlassWindowMode(userSettings.bgStyle == 2);
#endif
                            persistUserData();
                        }
                        if (userSettings.bgStyle == 1) {
                            colSet(0);
                            ImGui::Text("背景模糊");
                            // Re-blurring the picture is a CPU pass over a decoded
                            // wallpaper, so it runs when the slider is let go, not
                            // on every frame of the drag.
                            static bool blurPending = false;
                            float bgBlurV = userSettings.bgBlur;
                            colSet(0);
                            if (ui::slider("背景模糊", &bgBlurV, 0.0f, 1.0f, 0.05f, "%.2f", w)) {
                                userSettings.bgBlur = bgBlurV;
                                blurPending = true;
                            }
                            if (blurPending && !ImGui::IsMouseDown(ImGuiMouseButton_Left)) {
                                blurPending = false;
                                refreshSelectBackdrop();
                                persistUserData();
                            }
                            colSet(0);
                            ImGui::Text("背景变暗");
                            float bgDimV = userSettings.bgDim;
                            colSet(0);
                            if (ui::slider("背景变暗", &bgDimV, 0.0f, 1.0f, 0.02f, "%.2f", w)) {
                                userSettings.bgDim = bgDimV;
                                // Cheap: only the overlay drawn on top changes.
                                game::setSelectBackdrop(backdropTex, backdropW, backdropH, bgDimV);
                                persistUserData();
                            }
                        }
                    },
                    [&](float w) {
                        if (!aeroGlass || userSettings.bgStyle != 2) {
                            return;
                        }
                        colSet(1);
                        ui::sectionLabel("窗口玻璃", w);
                        colSet(1);
                        // How far to go with the window chrome; see AGENTS.md「窗口外观」.
                        ImGui::Text("玻璃实现");
                        colSet(1);
                        // 0 and 2 only: the middle idea (ask DWM to skip the non-client
                        // area) falls back to the Basic frame on Windows 7, which is
                        // worse than what it removes. See AGENTS.md.
                        static int glassModeUi = userSettings.glassMode == 2 ? 1 : 0;
                        static const std::vector<std::string> kGlassItems = {
                            "extend frame", "无边框窗口"};
                        const int glassSel = std::clamp(glassModeUi, 0, 1);
                        bool glassPicked = ui::combo("##glassmode", kGlassItems[glassSel].c_str(),
                            kGlassItems, &glassModeUi, w);
                        glassPicked |= ui::padComboNudge(&glassModeUi, 2);
                        if (glassPicked) {
                            const int chosen = glassModeUi == 1 ? 2 : 0;
                            userSettings.glassMode = chosen;
                            glassMode = chosen; // the helper reads this one
#ifdef _WIN32
                            requestGlassWindowMode(true); // applied between frames, not here
#endif
                            persistUserData();
                        }
                    });
            } else if (tab == 3) {
                // 判定：左边判定窗口，右边长条 / Flick / 生命（2026-11-01 重排）。
                // 五条窗口滑杆原来横着两列摊开，把「判定窗口」这个组拆得七零八落；
                // 现在一个组一栏，从上往下读就是一台判定梯子。
                static float perfect = 70.0f;
                static float great = 120.0f;
                static float good = 170.0f;
                static float bad = 230.0f;
                static float miss = 230.0f;
                static float holdTail = 180.0f;
                static float holdStart = 140.0f;
                static int judgePreset = 0; // -1 = the sliders were dragged
                static int holdPreset = 0;
                static bool linkBadMiss = true;
                // The working copy is rebuilt on the first frame this page is
                // drawn in a card session, and never in the middle of a drag
                // (it is redrawn every frame then). Gating on "the card just
                // opened" instead - which is what this used to do - silently
                // missed the common case of a card opened on 演奏 and switched
                // to 判定 later, and it left 账户 > 导入 (which replaces the
                // profile under the card) pushing its pre-import numbers back
                // into the engine on the first slider nudge.
                static int judgePageLastFrame = -1000;
                const bool judgeFresh = ImGui::GetFrameCount() - judgePageLastFrame > 1;
                judgePageLastFrame = ImGui::GetFrameCount();
                if (judgeFresh) {
                    const game::JudgementWindows& cur = judgement.windows();
                    perfect = cur.perfectMs;
                    great = cur.greatMs;
                    good = cur.goodMs;
                    bad = cur.badMs;
                    miss = cur.missAfterMs;
                    holdTail = cur.holdTailGraceMs;
                    holdStart = cur.holdStartGraceMs;
                    linkBadMiss = userSettings.linkBadMiss;
                    judgePreset = -1;
                    for (int i = 0; i < 3; ++i) {
                        if (std::fabs(perfect - kJudgePresets[i][0]) < 1.0f
                            && std::fabs(great - kJudgePresets[i][1]) < 1.0f
                            && std::fabs(good - kJudgePresets[i][2]) < 1.0f
                            && std::fabs(bad - kJudgePresets[i][3]) < 1.0f
                            && std::fabs(miss - kJudgePresets[i][4]) < 1.0f) {
                            judgePreset = i;
                        }
                    }
                    holdPreset = -1;
                    for (int i = 0; i < 3; ++i) {
                        if (std::fabs(holdTail - kHoldGracePresets[i][0]) < 1.0f
                            && std::fabs(holdStart - kHoldGracePresets[i][1]) < 1.0f) {
                            holdPreset = i;
                        }
                    }
                }
                bool windowsChanged = false;
                twoCols(
                    [&](float w) {
                        colSet(0);
                        ui::sectionLabel("判定窗口 (ms)", w);
                        // 判定预设: a shorthand for the five sliders below. Picking one
                        // sets all five at once; dragging any slider walks the selection
                        // off to -1 (nothing highlighted), which is what the "custom"
                        // state looks like.
                        colSet(0);
                        if (ui::radioRow("judgepreset", kJudgePresetLabels, &judgePreset, w)) {
                            const int idx = std::clamp(judgePreset, 0, 2);
                            perfect = kJudgePresets[idx][0];
                            great = kJudgePresets[idx][1];
                            good = kJudgePresets[idx][2];
                            bad = kJudgePresets[idx][3];
                            miss = kJudgePresets[idx][4];
                            windowsChanged = true;
                        }
                        bool windowsDragged = false;
                        colSet(0);
                        windowsDragged |= ui::slider("perfect", &perfect, 10.0f, 100.0f, 1.0f, "Perfect %.0f", w);
                        colSet(0);
                        windowsDragged |= ui::slider("great", &great, 20.0f, 200.0f, 1.0f, "Great %.0f", w);
                        colSet(0);
                        windowsDragged |= ui::slider("goodw", &good, 30.0f, 260.0f, 1.0f, "Good %.0f", w);
                        good = std::max(good, great + 10.0f);
                        colSet(0);
                        windowsDragged |= ui::slider("badw", &bad, 40.0f, 400.0f, 5.0f, "Bad %.0f", w);
                        bad = std::max(bad, good + 10.0f);
                        colSet(0);
                        windowsDragged |= ui::slider("missw", &miss, 40.0f, 500.0f, 5.0f, "Miss %.0f", w,
                            /*enabled=*/!linkBadMiss);
                        miss = std::max(miss, good + 10.0f);
                        colSet(0);
                        bool linkBox = linkBadMiss;
                        ui::checkBox("Bad 与 Miss 同步", &linkBox, w);
                        if (linkBox != linkBadMiss) {
                            linkBadMiss = linkBox;
                            userSettings.linkBadMiss = linkBox;
                            if (linkBox) {
                                miss = bad; // linked: the two are one number
                            }
                            persistUserData();
                        }
                        if (linkBadMiss) {
                            miss = bad;
                        }
                        // Any slider (and only a slider) takes the row off its preset -
                        // the value is no longer the official one.
                        if (windowsDragged) {
                            windowsChanged = true;
                            judgePreset = -1;
                        }
                    },
                    [&](float w) {
                        colSet(1);
                        ui::sectionLabel("长条容错 (ms)", w);
                        // Same pick-one shape as the judgement presets above. -1 = the
                        // current values match no preset, i.e. 松手/起按 were dragged by
                        // hand (then no circle is lit).
                        colSet(1);
                        if (ui::radioRow("holdpreset", kHoldPresetLabels, &holdPreset, w)) {
                            const int target = std::clamp(holdPreset, 0, 2);
                            holdTail = kHoldGracePresets[target][0];
                            holdStart = kHoldGracePresets[target][1];
                            windowsChanged = true;
                        }
                        bool tailChanged = false;
                        bool startChanged = false;
                        colSet(1);
                        tailChanged = ui::slider("holdtail", &holdTail, 20.0f, 300.0f, 10.0f, "松手容错 %.0f", w);
                        colSet(1);
                        startChanged = ui::slider("holdstart", &holdStart, 20.0f, 300.0f, 10.0f, "起按容错 %.0f", w);
                        if (tailChanged || startChanged) {
                            windowsChanged = true;
                            holdPreset = -1; // dragged off the presets
                        }
                        // Read straight off the engine every frame instead of in a static:
                        // 账户 > 导入 can replace these two under the card, and a stale
                        // copy would push its own value back on the next frame.
                        colSet(1);
                        ui::sectionLabel("Flick", w);
                        bool strictFlick = judgement.strictFlick();
                        bool flickAsTap = judgement.flickAsTap();
                        colSet(1);
                        ui::checkBox("严格 Flick 方向", &strictFlick, w);
                        if (strictFlick != judgement.strictFlick()) {
                            judgement.setStrictFlick(strictFlick);
                            userSettings.strictFlick = strictFlick;
                            persistUserData();
                        }
                        colSet(1);
                        ui::checkBox("Flick 视作 Tap", &flickAsTap, w);
                        if (flickAsTap != judgement.flickAsTap()) {
                            judgement.setFlickAsTap(flickAsTap);
                            userSettings.flickAsTap = flickAsTap;
                            persistUserData();
                        }
                        // 触摸轨迹日志（= `--flick-log` 的那个开关，默认不启用）。
                        // 打开后每一次 SDL_FINGERDOWN / MOTION / UP 都进
                        // flick_debug.log，**在"这个触点算不算打击区域"的过滤之前**，
                        // 所以"这块屏的手指根本发不出 motion"和"滑得太短"能区分开。
                        // 关掉就立刻闭文件，不用重启；一局密集谱面是几千行，别常开。
                        colSet(1);
                        bool trajLogBox = userSettings.debugLog;
                        ui::checkBox("触摸轨迹日志", &trajLogBox, w);
                        if (trajLogBox != userSettings.debugLog) {
                            userSettings.debugLog = trajLogBox;
                            // `--flick-log` 是本次运行的强制开关，勾掉选项不该把它关掉。
                            gFlickLog.setEnabled(trajLogBox || gForceFlickLog);
                            persistUserData();
                        }
                        // Starting life. The engine seeds every session's stats from its
                        // own copy on reset(), so pushing it here (and once at boot) is
                        // enough.
                        colSet(1);
                        // 生命和综合力共用一个小标题，判定页两列都已经排满，
                        // 再加一个 sectionLabel 会把卡片顶破（七页都不滚）。
                        ui::sectionLabel("生命 / 综合力", w);
                        float life = judgement.initialLife();
                        colSet(1);
                        if (ui::slider("initlife", &life, 100.0f, game::kMaxInitialLife, 50.0f, "%.0f", w)) {
                            const float next = std::clamp(life, 100.0f, game::kMaxInitialLife);
                            if (next != userSettings.initialLife) {
                                userSettings.initialLife = next;
                                judgement.setInitialLife(next);
                                persistUserData();
                            }
                        }
                        // 卡组综合力（设置 > 判定 > 综合力）。原作按卡组
                        // DeckData.TotalPowerIncludeBuff 算分，我们没有卡组系统，
                        // 所以直接给一个数：分数与它线性相关（MV2D-SCORE.md 2.1）。
                        // 25 万 ≈ 一套满级四星，也是以前硬编码的那个值。
                        float deckPower = static_cast<float>(userSettings.deckPower);
                        colSet(1);
                        if (ui::slider("deckpower", &deckPower, 1000.0f, 500000.0f, 5000.0f, "%.0f", w)) {
                            const int next = std::clamp(static_cast<int>(deckPower + 0.5f), 1000, 500000);
                            if (next != userSettings.deckPower) {
                                userSettings.deckPower = next;
                                judgement.setTeamPower(next);
                                persistUserData();
                            }
                        }
                    });
                // Keep the ladder monotonic: a GREAT window narrower than
                // PERFECT (or a GOOD one narrower than GREAT) would silently
                // delete a judgement tier. Built upwards from PERFECT so the
                // result can never satisfy lo > hi (which std::clamp hates).
                perfect = std::clamp(perfect, 10.0f, 100.0f);
                great = std::max(great, perfect + 10.0f);
                good = std::max(good, great + 10.0f);
                bad = std::max(bad, good + 10.0f);
                if (linkBadMiss) {
                    miss = bad;
                } else {
                    miss = std::max(miss, good + 10.0f);
                }
                if (windowsChanged) {
                    game::JudgementWindows windows;
                    windows.perfectMs = perfect;
                    windows.greatMs = great;
                    windows.goodMs = good;
                    windows.badMs = bad;
                    windows.missAfterMs = miss;
                    windows.holdTailGraceMs = holdTail;
                    windows.holdStartGraceMs = holdStart;
                    judgement.setWindows(windows);
                    // Mirror into the profile immediately so closing the game
                    // never loses a window tweak.
                    userSettings.perfectMs = perfect;
                    userSettings.greatMs = great;
                    userSettings.goodMs = good;
                    userSettings.badMs = bad;
                    userSettings.missMs = miss;
                    userSettings.holdTailGraceMs = holdTail;
                    userSettings.holdStartGraceMs = holdStart;
                    persistUserData();
                }
            } else if (tab == 4) {
                // 系统：四块，两栏（2026-11-01 重排，同演奏页）。每块自带标题条，
                // 通栏灰条在宽屏上会一路撑满整张卡片。
                twoCols(
                    [&](float w) {
                        colSet(0);
                        ui::sectionLabel("窗口行为", w);
                        colSet(0);
                        bool autoPauseBox = userSettings.autoPauseOnBlur;
                        ui::checkBox("失焦时自动暂停", &autoPauseBox, w);
                        if (autoPauseBox != userSettings.autoPauseOnBlur) {
                            userSettings.autoPauseOnBlur = autoPauseBox;
                            persistUserData();
                        }
                        colSet(0);
                        bool muteMinBox = userSettings.muteWhenMinimized;
                        ui::checkBox("最小化窗口静音", &muteMinBox, w);
                        if (muteMinBox != userSettings.muteWhenMinimized) {
                            userSettings.muteWhenMinimized = muteMinBox;
                            // 真正切换由帧内那段轮询做（它每帧看一次 SDL_WINDOW_MINIMIZED），
                            // 所以这里只落盘：勾选时窗口必然不是最小化的，下一次最小化
                            // 就会按新设置静音；取消勾选时窗口是还原的，轮询也会把静音摘掉。
                            persistUserData();
                        }
                    },
                    [&](float w) {
                        colSet(1);
                        ui::sectionLabel("系统集成", w);
                        colSet(1);
                        bool smtcBox = userSettings.reportSmtc;
                        ui::checkBox("启用 SMTC 汇报", &smtcBox, w);
                        if (smtcBox != userSettings.reportSmtc) {
                            userSettings.reportSmtc = smtcBox;
                            // Off: stop the media session right away instead of
                            // leaving the flyout with a stale song. On: re-announce,
                            // otherwise nothing shows up until the next song starts.
                            systemMedia.setReporting(smtcBox);
                            if (smtcBox) {
                                announceTrack();
                            }
                            persistUserData();
                        }
#ifdef _WIN32
                        // .sus 文件关联：注册表是唯一真相，所以不存进档案 —— 启动查一次，
                        // 之后跟着这个开关走（在别处改过关联时，重启就看到真实状态）。
                        colSet(1);
                        static bool susAssocBox = platform::shell::susAssociated();
                        bool susBox = susAssocBox;
                        ui::checkBox("关联 .sus 谱面文件", &susBox, w);
                        if (susBox != susAssocBox) {
                            if (susBox) {
                                // 写失败就把开关弹回去，别让界面显示一个没生效的状态。
                                susAssocBox = platform::shell::associateSus(exePathW);
                            } else {
                                platform::shell::disassociateSus();
                                susAssocBox = platform::shell::susAssociated();
                            }
                        }
#endif
                        colSet(1);
                        // 开始游戏时切到英文输入法（2026-10-11 从 演奏 挪来）：只把当前
                        // 输入法切到英文（半角）模式、不换键盘布局，中文输入法就不会把 12
                        // 个 lane 键吃进候选框。本质是跟 Windows 输入法打交道，所以落在
                        // 这一组。
                        bool imeBox = userSettings.switchImeOnStart;
                        ui::checkBox("开始游戏时切到英文输入法", &imeBox, w);
                        if (imeBox != userSettings.switchImeOnStart) {
                            userSettings.switchImeOnStart = imeBox;
                            persistUserData();
                        }
                        colSet(1);
                        // 隐藏系统触摸特效（2026-11-01 从「外观」挪来）：它关掉的是
                        // Windows 自己的触摸反馈（圆点 / 涟漪），跟 SMTC、输入法一样
                        // 是「和系统打交道」，不是画面风格。
                        bool hideTouchBox = hideTouchFeedback;
                        ui::checkBox("隐藏系统触摸特效", &hideTouchBox, w);
                        if (hideTouchBox != hideTouchFeedback) {
                            hideTouchFeedback = hideTouchBox;
#ifdef _WIN32
                            applyTouchFeedback(window, hideTouchFeedback);
#endif
                            persistUserData();
                        }
                    });
                twoCols(
                    [&](float w) {
                        colSet(0);
                        ui::sectionLabel("多实例", w);
                        colSet(0);
                        ImGui::Text("多开");
                        int mode = userSettings.instanceMode;
                        colSet(0);
                        static const std::vector<std::string> kInstanceItems = {
                            "只允许一个实例", "允许多开，新实例登录另一个用户"};
                        const int instSel = std::clamp(mode, 0, 1);
                        bool modePicked = ui::combo("##instancemode", kInstanceItems[instSel].c_str(),
                            kInstanceItems, &mode, w);
                        modePicked |= ui::padComboNudge(&mode, 2);
                        if (modePicked) {
                            const int picked = std::clamp(mode, 0, 1);
                            // 多开是实验性功能：第一次开启要先确认（已经确认过就直接写）。
                            if (picked == 1 && userSettings.instanceMode == 0
                                && !userSettings.multiInstanceAccepted) {
                                multiInstanceAsk = true;
                                multiInstanceAskFromParty = false;
                            } else {
                                userSettings.instanceMode = picked;
                                // 多人游玩 only means something with several windows, so
                                // switching to single-instance turns it off instead of
                                // leaving a switch that can never do anything.
                                if (userSettings.instanceMode == 0 && userSettings.multiplayer) {
                                    userSettings.multiplayer = false;
                                    platform::logf(platform::LogSystem, "[settings] multiplayer off (single instance)\n");
                                    std::fflush(stdout);
                                }
                                persistUserData();
                            }
                        }
                        colSet(0);
                        // Needs 允许多开: greyed out (and inert) when the instance
                        // policy forbids a second window.
                        const bool multiOpen = userSettings.instanceMode == 1;
                        bool partyBox = multiOpen ? userSettings.multiplayer : false;
                        ui::checkBox("多人演出", &partyBox, w, multiOpen);
                        // Only a click can change it: with the policy on single
                        // instance the greyed box shows "off" and storing that would
                        // silently wipe the setting just for opening this page.
                        if (multiOpen && partyBox != userSettings.multiplayer) {
                            // 勾上多人游玩同样要先确认多开是实验性功能（已经确认过就直接走）。
                            if (partyBox && !userSettings.multiInstanceAccepted) {
                                multiInstanceAsk = true;
                                multiInstanceAskFromParty = true;
                            } else {
                                userSettings.multiplayer = partyBox;
                                // 多人游玩 needs several windows, so it also switches
                                // the instance policy to multi-open; each copy logs in
                                // as its own user (they keep separate records).
                                if (partyBox) {
                                    userSettings.instanceMode = 1;
                                }
                                platform::logf(platform::LogSystem, "[settings] multiplayer %s\n", partyBox ? "on" : "off");
                                std::fflush(stdout);
                                persistUserData();
                                // 刚打开：直接问一句要不要现在就重开（房间是启动时
                                // 加入的，不重开的话这个窗口一直是单人）。
                                if (partyBox) {
                                    restartAsk = true;
                                }
                            }
                        }
                        // 只在真的开了多人时留一行「重开生效」；勾选框自己已经说明前两条了
                        // （2026-10-11 精简：原来三条状态各占一行）。
                        if (userSettings.instanceMode != 0 && userSettings.multiplayer) {
                            colSet(0);
                            ImGui::PushTextWrapPos(cardLeft + padX + w);
                            ImGui::TextWrapped("多人游玩已开启，重开所有窗口生效。");
                            ImGui::PopTextWrapPos();
                        }
                    },
                    [&](float w) {
                        colSet(1);
                        ui::sectionLabel("诊断", w);
                        colSet(1);
                        // 日志输出：一行摘要 + 独立卡片（8 类共 287 个输出点，卡片里勾）。
                        int onCount = 0;
                        for (int i = 0; i < platform::LogCatCount; ++i) {
                            if ((userSettings.logMask & (1u << i)) != 0u) {
                                ++onCount;
                            }
                        }
                        char logLabel[96];
                        std::snprintf(logLabel, sizeof(logLabel), "日志输出　%d/%d 类", onCount,
                            static_cast<int>(platform::LogCatCount));
                        if (ui::capsuleButton(logLabel, ImVec2(w, 40.0f * s), false)) {
                            logCardOpen = true;
                        }
                    });
                // 结束实例：一张卡里开几个窗口之后，关掉它们不该靠一个个点右上角
                // （特别是全屏的那个还未必看得见）。两个按钮都在这里，只有
                // 结束所有实例 需要二次确认 —— 它会连带关掉别的窗口。
                contentLeft();
                {
                    const float btnW = (interior - 8.0f * s) * 0.5f;
                    if (ui::capsuleButton("结束当前实例", ImVec2(btnW, 40.0f * s), false)) {
                        platform::logf(platform::LogSystem, "[instance] quit requested from the settings card\n");
                        std::fflush(stdout);
                        running = false; // the ordinary shutdown path: profile saved on the way out
                    }
                    ImGui::SameLine();
                    static int killAllFrames = 0;
                    if (killAllFrames > 0) {
                        if (ui::capsuleButton("确认结束？", ImVec2(btnW, 40.0f * s), true)) {
                            killAllFrames = 0;
#ifdef _WIN32
                            const int asked = postCloseToAllInstances();
#else
                            const int asked = 0;
#endif
                            platform::logf(platform::LogSystem, "[instance] closed %d window(s) on request\n", asked);
                            std::fflush(stdout);
                            running = false; // ...this window included
                        }
                        --killAllFrames;
                    } else if (ui::capsuleButton("结束所有实例", ImVec2(btnW, 40.0f * s), false)) {
                        killAllFrames = 180; // the second press has to land within ~3s
                    }
                }
            } else if (tab == 5) {
                // 账户: the local profile. Nothing here leaves the machine, and
                // none of it is drawn during play - see game/AccountData.
                // ImGui::InputText wants a mutable char buffer, so the three
                // fields are mirrored once (the account is already loaded from
                // disk by the time this first runs) and written back on change.
                static char nameBuf[64] = {};
                static char orgBuf[96] = {};
                static char noteBuf[160] = {};
                static bool bufReady = false;
                // Which profile the buffers were filled from. Switching user
                // has to re-read them, otherwise the next keystroke would write
                // the previous player's name into the new profile. The same goes
                // for 导入, which replaces the file of the profile that is already
                // active - hence the generation counter.
                static std::string bufProfile;
                static int bufGeneration = -1;
                if (!bufReady || bufProfile != activeProfileId || bufGeneration != profileDataGeneration) {
                    bufReady = true;
                    bufProfile = activeProfileId;
                    bufGeneration = profileDataGeneration;
                    std::snprintf(nameBuf, sizeof(nameBuf), "%s", account.name.c_str());
                    std::snprintf(orgBuf, sizeof(orgBuf), "%s", account.org.c_str());
                    std::snprintf(noteBuf, sizeof(noteBuf), "%s", account.note.c_str());
                }

                // --- 用户列表（2026-11-01 重做）---
                // 原来是一个下拉框选用户，下面再堆「新建 / 删除 / 资料 / 导入导出」，
                // 页面上一眼看不出"有几个用户、现在编辑的是谁"。现在一行一个用户：
                // 点哪一行就切到谁，下面的资料跟着换。
                contentLeft();
                ui::sectionLabel("用户", interior);
                {
                    int current = 0;
                    for (std::size_t i = 0; i < profiles.size(); ++i) {
                        if (profiles[i].id == activeProfileId) {
                            current = static_cast<int>(i);
                        }
                    }
                    const float rowH = 54.0f * s;
                    ImDrawList* listDl = ImGui::GetWindowDrawList();
                    int pick = -1;
                    for (std::size_t i = 0; i < profiles.size(); ++i) {
                        ImGui::PushID(0x5000 + static_cast<int>(i));
                        contentLeft();
                        const ImVec2 p0 = ImGui::GetCursorScreenPos();
                        const ImVec2 p1(p0.x + interior, p0.y + rowH);
                        const bool hit = ImGui::InvisibleButton("##profilerow", ImVec2(interior, rowH));
                        const bool hovered = ImGui::IsItemHovered();
                        const bool sel = static_cast<int>(i) == current;
                        const float hot = ui::anim(0x50520000u + static_cast<unsigned>(i),
                            hovered && !sel ? 1.0f : 0.0f, 14.0f);
                        listDl->AddRectFilled(p0, p1,
                            sel ? IM_COL32(230, 246, 242, 255)
                                : ui::mix(IM_COL32(246, 246, 250, 255), IM_COL32(236, 238, 246, 255), hot),
                            10.0f * s);
                        if (sel) {
                            listDl->AddRectFilled(ImVec2(p0.x + 5.0f * s, p0.y + 12.0f * s),
                                ImVec2(p0.x + 9.0f * s, p1.y - 12.0f * s), IM_COL32(53, 208, 174, 255),
                                2.0f * s);
                        }
                        ImGui::PushFont(game::bodyFont(), 24.0f * s);
                        const ImVec2 ts = ImGui::CalcTextSize(profiles[i].name.c_str());
                        listDl->AddText(ImGui::GetFont(), 24.0f * s,
                            ImVec2(p0.x + 26.0f * s, p0.y + (rowH - ts.y) * 0.5f),
                            sel ? IM_COL32(38, 42, 58, 255) : IM_COL32(98, 98, 120, 255),
                            profiles[i].name.c_str());
                        if (sel) {
                            const char* tag = "当前";
                            const ImVec2 tsz = ImGui::CalcTextSize(tag);
                            listDl->AddText(ImGui::GetFont(), 18.0f * s,
                                ImVec2(p1.x - tsz.x - 24.0f * s, p0.y + (rowH - tsz.y) * 0.5f),
                                IM_COL32(116, 148, 138, 255), tag);
                        }
                        ImGui::PopFont();
                        if (hit && !sel) {
                            pick = static_cast<int>(i);
                        }
                        ImGui::PopID();
                    }
                    if (pick >= 0) {
                        activateProfile(profiles[static_cast<std::size_t>(pick)].id);
                    }
                }

                // 四个按钮一行：新建 / 删除 / 导出 / 导入。
                // 新建不再问名字 —— 直接建一个「用户 N」，名字在下面的昵称里改
                // （昵称本来就写回 profile 的名字，两处是同一个东西）。
                contentLeft();
                {
                    const float gap = 8.0f * s;
                    const float bw = (interior - gap * 3.0f) / 4.0f;
                    if (ui::capsuleButton("新建用户", ImVec2(bw, 44.0f * s), false)) {
                        std::string label = "用户 2";
                        for (int n = 2; n < 999; ++n) {
                            label = "用户 " + std::to_string(n);
                            bool taken = false;
                            for (const game::UserProfile& user : profiles) {
                                if (user.name == label) {
                                    taken = true;
                                    break;
                                }
                            }
                            if (!taken) {
                                break;
                            }
                        }
                        // A fresh profile starts from the defaults (so it does
                        // not inherit this user's note speed / offset), which
                        // is also what "save the current one first" protects.
                        game::saveUserData(userDataFile, userSettings, scores, account);
                        game::UserProfile user;
                        user.id = game::makeProfileId(label, profiles);
                        user.name = label;
                        profiles.push_back(user);
                        activeProfileId.clear(); // so activateProfile() does not bail out
                        activateProfile(user.id);
                        platform::logf(platform::LogSystem, "[profile] created '%s' as %s\n", label.c_str(), user.id.c_str());
                    }
                    ImGui::SameLine(0.0f, gap);
                    // Two-step instead of a modal: the first press only arms it,
                    // and the same button becomes the confirmation for ~3s.
                    static int confirmFrames = 0;
                    if (profiles.size() < 2) {
                        ImGui::BeginDisabled();
                    }
                    if (confirmFrames > 0) {
                        if (ui::capsuleButton("确认删除？", ImVec2(bw, 44.0f * s), true)) {
                            confirmFrames = 0;
                            const std::string victim = activeProfileId;
                            std::string victimName;
                            std::size_t target = profiles.size();
                            for (std::size_t i = 0; i < profiles.size(); ++i) {
                                if (profiles[i].id == victim) {
                                    victimName = profiles[i].name;
                                } else if (target == profiles.size()) {
                                    target = i;
                                }
                            }
                            if (target < profiles.size()) {
                                // Take the id first: erasing shifts the indexes.
                                const std::string targetId = profiles[target].id;
                                profiles.erase(std::remove_if(profiles.begin(), profiles.end(),
                                                   [&](const game::UserProfile& user) { return user.id == victim; }),
                                    profiles.end());
                                activeProfileId.clear(); // so activateProfile() does not bail out
                                activateProfile(targetId);
                                // The file is left on disk on purpose: removing a
                                // user from the list must never destroy their
                                // scores. It sits in profiles/ as <id>.json.
                                platform::logf(platform::LogSystem, "[profile] removed '%s' (%s) from the list; file kept\n",
                                    victimName.c_str(), victim.c_str());
                            }
                        }
                        --confirmFrames;
                    } else if (ui::capsuleButton("删除用户", ImVec2(bw, 44.0f * s), false)) {
                        confirmFrames = 180;
                    }
                    if (profiles.size() < 2) {
                        ImGui::EndDisabled();
                    }
                    ImGui::SameLine(0.0f, gap);
                    if (ui::capsuleButton("导出", ImVec2(bw, 44.0f * s), false)) {
                        // Nicknames are free text, so illegal file-name
                        // characters are replaced rather than dropped.
                        std::string who = account.name.empty() ? activeProfileId : account.name;
                        for (char& c : who) {
                            if (std::strchr("\\/:*?\"<>|", c) != nullptr) {
                                c = '_';
                            }
                        }
                        const std::string suggested = path_utf8::fromPath(path_utf8::toPath(userDataDir)
                            / ("CppSekai-" + who + "-" + dateStamp() + ".json"));
                        const std::string path = pickUserDataFile(true, suggested);
                        if (!path.empty()) {
                            // persistUserData() first: the live mirrors (note
                            // speed, offset, judgement...) are what make up
                            // userSettings, and they are only copied on save.
                            persistUserData();
                            game::saveUserData(path, userSettings, scores, account);
                            profileIoStatus = "已导出：" + fileLabel(path);
                            profileIoStatusFrames = 300;
                            platform::logf(platform::LogSystem, "[profile] exported '%s' to %s\n", activeProfileId.c_str(),
                                path.c_str());
                            std::fflush(stdout);
                        }
                    }
                    ImGui::SameLine(0.0f, gap);
                    if (ui::capsuleButton("导入", ImVec2(bw, 44.0f * s), false)) {
                        const std::string path = pickUserDataFile(false, std::string());
                        if (!path.empty()) {
                            // Screened *before* the confirmation card: a file
                            // that is not user data must not get a "we are about
                            // to replace your scores" prompt.
                            if (game::isUserDataFile(path)) {
                                game::UserSettings probeSettings;
                                std::map<std::string, game::ScoreRecord> probeScores;
                                game::AccountData probeAccount;
                                game::loadUserData(path, probeSettings, probeScores, probeAccount);
                                importPath = path;
                                importWho = probeAccount.name.empty() ? "(无昵称)" : probeAccount.name;
                                importScores = probeScores.size();
                                importAsk = true;
                                platform::logf(platform::LogSystem, "[profile] import candidate %s (user '%s', %zu score(s))\n",
                                    path.c_str(), importWho.c_str(), importScores);
                            } else {
                                profileIoStatus = "不是用户数据文件：" + fileLabel(path);
                                profileIoStatusFrames = 300;
                                platform::logf(platform::LogSystem, "[profile] import rejected %s (not user data)\n", path.c_str());
                            }
                            std::fflush(stdout);
                        }
                    }
                }
                if (profileIoStatusFrames > 0) {
                    --profileIoStatusFrames;
                    contentLeft();
                    ImGui::PushFont(game::bodyFont(), 19.0f * s);
                    ImGui::PushTextWrapPos(cardCenter.x - cardSize.x * 0.5f + padX + interior);
                    ImGui::TextWrapped("%s", profileIoStatus.c_str());
                    ImGui::PopTextWrapPos();
                    ImGui::PopFont();
                }

                // 选中那个用户的资料。改的就是上面列表里高亮的那一行。
                twoCols(
                    [&](float w) {
                        colSet(0);
                        ui::sectionLabel("资料", w);
                        colSet(0);
                        ImGui::Text("昵称");
                        colSet(0);
                        ImGui::SetNextItemWidth(w);
                        if (ImGui::InputText("##pname", nameBuf, sizeof(nameBuf))) {
                            account.name = nameBuf;
                            // The 用户 list above shows the *profile file* label
                            // (profiles/index.json); renaming yourself has to keep
                            // the two in step, otherwise the list keeps the old
                            // name. An empty nickname keeps whatever was there.
                            for (game::UserProfile& user : profiles) {
                                if (user.id != activeProfileId || account.name.empty()
                                    || user.name == account.name) {
                                    continue;
                                }
                                user.name = account.name;
                                game::saveProfiles(userDataDir, profiles, activeProfileId);
                                break;
                            }
                            if (party.active()) {
                                // The room shows this name too, and so does the
                                // window title (it is what tells two rooms' windows
                                // apart).
                                party.setName(account.name.empty() ? partyLabel : account.name);
                            }
                            syncWindowTitle();
                            persistUserData();
                        }
                        colSet(0);
                        ImGui::Text("学校 / 组织");
                        colSet(0);
                        ImGui::SetNextItemWidth(w);
                        if (ImGui::InputText("##porg", orgBuf, sizeof(orgBuf))) {
                            account.org = orgBuf;
                            persistUserData();
                        }
                        colSet(0);
                        const double need = game::expToNextRank(account.rank);
                        char lvLine[64];
                        std::snprintf(lvLine, sizeof(lvLine), "%d", account.rank);
                        char expLine[64];
                        std::snprintf(expLine, sizeof(expLine), "%d / %d",
                            static_cast<int>(account.exp), static_cast<int>(need));
                        ui::infoRows({{"等级", lvLine}, {"本级经验", expLine}}, w);
                    },
                    [&](float w) {
                        colSet(1);
                        ui::sectionLabel("签名", w);
                        colSet(1);
                        ImGui::SetNextItemWidth(w);
                        ImGui::InputText("##pnote", noteBuf, sizeof(noteBuf));
                        if (ImGui::IsItemDeactivatedAfterEdit()) {
                            account.note = noteBuf;
                            persistUserData();
                        }
                    });

                // --- 头像 (2026-11-25) ---------------------------------------
                // The old 卡面 picker is gone: users upload their own picture
                // instead. It is copied into profiles/<id>_avatar.<ext> so it
                // survives a rebuild and travels with the profile folder, and
                // shows up on the multiplayer scoreboard / result cards.
                {
                    contentLeft();
                    colSet(0);
                    ui::sectionLabel("头像", interior);
                    contentLeft();
                    const float faceD = 112.0f * s;
                    const std::string facePath = avatarFullPath();
                    const platform::Renderer::HudSprite* face =
                        facePath.empty() ? nullptr : renderer.avatarArt(facePath);
                    const ImVec2 p0 = ImGui::GetCursorScreenPos();
                    ImDrawList* adl = ImGui::GetWindowDrawList();
                    const ImVec2 fc(p0.x + faceD * 0.5f, p0.y + faceD * 0.5f);
                    adl->AddCircleFilled(fc, faceD * 0.5f, IM_COL32(232, 234, 244, 255), 48);
                    if (face != nullptr && face->id != 0 && face->width > 0 && face->height > 0) {
                        const float srcW = static_cast<float>(face->width);
                        const float srcH = static_cast<float>(face->height);
                        const float fit = std::max(faceD / srcW, faceD / srcH);
                        const float visW = std::clamp(faceD / (srcW * fit), 0.0f, 1.0f);
                        const float visH = std::clamp(faceD / (srcH * fit), 0.0f, 1.0f);
                        const float u0 = (1.0f - visW) * 0.5f;
                        const float v0 = (1.0f - visH) * 0.5f;
                        adl->AddImageRounded(
                            reinterpret_cast<ImTextureID>(static_cast<std::uintptr_t>(face->id)),
                            ImVec2(fc.x - faceD * 0.5f, fc.y - faceD * 0.5f),
                            ImVec2(fc.x + faceD * 0.5f, fc.y + faceD * 0.5f), ImVec2(u0, v0),
                            ImVec2(u0 + visW, v0 + visH), IM_COL32(255, 255, 255, 255),
                            faceD * 0.5f, ImDrawFlags_RoundCornersAll);
                    } else {
                        ImGui::PushFont(game::bodyFont(), 20.0f * s);
                        ImGui::PushStyleColor(ImGuiCol_Text, IM_COL32(140, 142, 164, 255));
                        const char* hint = "无";
                        const ImVec2 ts = ImGui::CalcTextSize(hint);
                        adl->AddText(ImGui::GetFont(), 20.0f * s,
                            ImVec2(fc.x - ts.x * 0.5f, fc.y - ts.y * 0.5f),
                            IM_COL32(140, 142, 164, 255), hint);
                        ImGui::PopStyleColor();
                        ImGui::PopFont();
                    }
                    ImGui::Dummy(ImVec2(faceD, faceD));
                    ImGui::SameLine(0.0f, 18.0f * s);
                    ImGui::BeginGroup();
                    if (ui::capsuleButton("选择图片…", ImVec2(210.0f * s, 44.0f * s), false)) {
                        const std::string picked = pickAvatarFile();
                        if (!picked.empty()) {
                            installAvatar(picked);
                        }
                    }
                    ImGui::Dummy(ImVec2(1.0f, 6.0f * s));
                    if (ui::capsuleButton("清除头像", ImVec2(210.0f * s, 44.0f * s), false)) {
                        clearAvatar();
                    }
                    ImGui::EndGroup();
                    contentLeft();
                    ui::caption("支持 PNG/JPG/BMP，建议使用正方形图片。", 16.0f * s,
                        IM_COL32(122, 122, 148, 255), interior);
                }
            } else if (tab == 6) {
                // 关于: 一页流水信息，不分组（2026-11-01 用户要求）。
                // 短页上再加几条灰条只是多几块分隔；从上往下读完就行。
                // 字号上限是 42 —— 字体图集就是按 42px 光栅化的（见 Intro.cpp 的
                // AddFontFromFileTTF），超过它只会放大糊掉，所以标题取 40。
                contentLeft();
                ImGui::PushFont(game::titleFont(), 40.0f * s);
                ImGui::TextUnformatted("CppSekai");
                ImGui::PopFont();

                contentLeft();
                ImGui::PushFont(game::bodyFont(), 22.0f * s);
                ImGui::PushStyleColor(ImGuiCol_Text, IM_COL32(122, 122, 148, 255));
                ImGui::TextUnformatted("版本 1.0.0.9 · 许可 AGPL-3.0-only");
                ImGui::PopStyleColor();
                ImGui::PopFont();

                contentLeft();
                ImGui::PushFont(game::bodyFont(), 24.0f * s);
                ImGui::TextUnformatted("策划 / 开发　xxt8582753（BSOD-MEMZ）");
                contentLeft();
                ImGui::TextUnformatted("测试　Shitakara4banme");
                contentLeft();
                ImGui::TextUnformatted("株洲市南方中学 · 2026 年 9 月");
                ImGui::PopFont();

                // 四个按钮一行，全都不是 primary —— 这一页没有"主操作"，
                // 之前 GitHub 那颗是 primary，看着像"该点这个"。
                contentLeft();
                ImGui::Dummy(ImVec2(1.0f, 6.0f * s));
                contentLeft();
                {
                    const float gap = 8.0f * s;
                    const float bw = (interior - gap * 3.0f) / 4.0f;
                    if (ui::capsuleButton("GitHub", ImVec2(bw, 44.0f * s), false)) {
                        openUrl(L"https://github.com/BSOD-MEMZ/CppSekai");
                    }
                    ImGui::SameLine(0.0f, gap);
                    if (ui::capsuleButton("访问 xxtsoft", ImVec2(bw, 44.0f * s), false)) {
                        openUrl(L"https://xxtsoft.top");
                    }
                    ImGui::SameLine(0.0f, gap);
                    if (ui::capsuleButton("许可与免责声明", ImVec2(bw, 44.0f * s), false)) {
                        // Raises the first-run card again - see the eula state up
                        // with the settings tab.
                        eulaAlive = true;
                        eulaDismissedThisRun = false;
                        eulaPadChoice = -1;
                    }
                    ImGui::SameLine(0.0f, gap);
                    const bool replayHit = ui::capsuleButton("重播新手教学", ImVec2(bw, 44.0f * s), false);
                    if (std::getenv("CPSEKAI_UI_TRACE") != nullptr) {
                        const ImVec2 lo = ImGui::GetItemRectMin();
                        const ImVec2 hi = ImGui::GetItemRectMax();
                        const ImVec2 mp = ImGui::GetIO().MousePos;
                        const ImVec2 ds = ImGui::GetIO().DisplaySize;
                        platform::logf(platform::LogRender, "[ui] replay pill %.0f,%.0f..%.0f,%.0f mouse=%.0f,%.0f display=%.0fx%.0f\n",
                            lo.x, lo.y, hi.x, hi.y, mp.x, mp.y, ds.x, ds.y);
                        std::fflush(stdout);
                    }
                    if (replayHit) {
                        restartTutorial();
                    }
                }

                contentLeft();
                ImGui::Dummy(ImVec2(1.0f, 10.0f * s));
                // Wrapped at the card interior: TextWrapped alone uses the child's
                // own width, which already is the interior here, but an explicit
                // wrap pos keeps it clear of the scrollbar.
                contentLeft();
                ImGui::PushFont(game::bodyFont(), 20.0f * s);
                ImGui::PushStyleColor(ImGuiCol_Text, IM_COL32(122, 122, 148, 255));
                ImGui::PushTextWrapPos(cardLeft + padX + interior);
                ImGui::TextWrapped("本项目免费、开源、非营利，与 SEGA、Colorful Palette 及《初音未来："
                                   "缤纷舞台》官方没有任何关系，仅供本地学习与练习使用。"
                                   "全部曲名、角色、美术与音频的权利归各自权利人所有。");
                ImGui::PopTextWrapPos();
                ImGui::PopStyleColor();
                ImGui::PopFont();
            }
            // End on an item: the checkbox helper leaves the cursor at the row
            // bottom with a bare SetCursorScreenPos, which trips ImGui's
            // "don't extend the parent with SetCursorPos" check when the child
            // is the last window in the frame. The extra height also keeps the
            // last row off the card edge and inside the scroll range.
            ImGui::Dummy(ImVec2(1.0f, 14.0f * s));
            // 记下这一页需要多高（下一帧的卡片高度用它，见上面的 tabCardH）。
            // used 是 child 里的光标 y，view 是 child 的高度 —— 差值就是"多出来
            // 的那截空白"，把它从卡片上减掉，正好收成贴着内容的高度。
            //
            // ⚠ 这个反推式**本身没有不动点**：view 是 ImGui 把 child 高度取整之后
            // 的值，于是 `cardH + used + 10s - view` 永远差 0.5px 左右，卡片高度就在
            // 783.8 ↔ 784.75 之间以 60Hz 来回 —— 底边和投影每秒抖 60 次，就是
            // "设置窗口也在颤"（2026-11-02 实测：used 恒 603，view 在 615/616 之间
            // 交替，cardH 跟着跳）。所以两件事：**取整**（让它落到整数像素上）+
            // **1.5px 死区**（差得不够多就别动），差值归零之后高度就真的定住了。
            {
                float& stored = tabCardH[std::clamp(tab, 0, 6)];
                const float wanted = std::round(cardH + (ImGui::GetCursorPosY() + 10.0f * s - ImGui::GetWindowHeight()));
                if (std::fabs(wanted - cardH) >= 1.5f) {
                    stored = std::clamp(wanted, 400.0f * s, 1040.0f * s);
                } else {
                    stored = cardH; // 已经贴着内容了：别再动，不然就是上面那个极限环
                }
            }
            // Diagnostic (CPSEKAI_UI_TRACE=1): how tall this tab really is against
            // the view. `used` past `view` means rows are being drawn below the
            // child and clipped - which is what "the settings do not fit" looks
            // like, and what a scrollbar has to cover.
            if (std::getenv("CPSEKAI_UI_TRACE") != nullptr) {
                platform::logf(platform::LogRender, "[ui] tab %d view=%.0f used=%.0f scrollMax=%.0f\n", tab,
                    ImGui::GetWindowHeight(), ImGui::GetCursorPosY(), ImGui::GetScrollMaxY());
                std::fflush(stdout);
            }
            ImGui::EndChild();
            ImGui::PopStyleColor(4);
            ImGui::PopFont();
            ImGui::PopStyleVar(2);
            ImGui::PopStyleColor(8);
            // 关闭 button: centered, the way the official dialog has it (a narrow
            // one would sit at the left edge now that the card is 920 wide).
            const float closeBtnW = 200.0f * s;
            ImGui::SetCursorScreenPos(ImVec2(cardCenter.x - closeBtnW * 0.5f,
                cardCenter.y + cardSize.y * 0.5f - 68.0f * s));
            if (ui::capsuleButton("确定", ImVec2(closeBtnW, 46.0f * s), false)) {
                showDebug = false;
                keymapCardOpen = false;
            }
            ui::endCard();
        } else {
            settingsAlive = false;
        }
    };

    // ------------------------------------------------------------------
    // 按键映射卡片（2026-10-11）。
    //
    // 原来 12 个 lane 的键位格子直接平铺在设置卡片的「演奏」页上，连标题带
    // 恢复默认占了近一半高度，和旁边的音量滑杆一个视觉级别。现在演奏页只留
    // 一行摘要（点了就把 keymapCardOpen 立起来），网格搬到这里。
    //
    // 只有 UI 搬了家：抢键那一段（SDL_KEYDOWN 里的 rebindLane 分支）一行没动，
    // 它本来就不看是哪张卡片开着的，只看 rebindLane >= 0。ESC 是这里唯一的
    // 新接线 —— 主循环那条 escapePressed 链里没有这张卡片的条目，不补一个
    // 分支的话，改键位时按 ESC 会直接退出游戏（见那个 else if）。
    // ------------------------------------------------------------------
    auto drawKeymapCard = [&]() {
        // The tutorial's keyboard step asks for this card (修改键位). Consumed
        // here, in the frame, because that is where the card is drawn.
        if (storyKeymapRequest) {
            storyKeymapRequest = false;
            keymapCardOpen = true;
            platform::logf(platform::LogStory, "[story] keymap card opened from the tutorial");
            std::fflush(stdout);
            std::puts("");
        }
        if (keymapCardOpen) {
            keymapCardAlive = true;
        } else {
            // 卡片一关（X / 关闭 / ESC / 设置卡片联动）就不再等新键：那个分支
            // 会吃掉每一笔 SDL_KEYDOWN，留着的话回到游戏里按键全没反应 —— 不等
            // 关闭动画播完，现在就清。
            rebindLane = -1;
            rebindFlickKey = false;
        }
        if (!keymapCardAlive) {
            return;
        }
        // Only this card's widgets join the pad's focus ring while it is up.
        ui::PadScope padScope(keymapCardOpen);
        const float s = ui::scale();
        ImGuiIO& io = ImGui::GetIO();
        // 540 高是 2026-12-06 加「Flick 键」那一行 + 手台说明块时抬上去的；
        // 那一块 2026-12-09 隐藏了，卡片跟着回落到原来的 440，否则下面空一大片。
        ImVec2 cardSize = ImVec2(520.0f * s, (kShowChuniPadUi ? 540.0f : 440.0f) * s);
        ImVec2 cardCenter = ImVec2(io.DisplaySize.x * 0.5f, io.DisplaySize.y * 0.5f);
        const float interior = cardSize.x - 56.0f * s;
        const float padX = 28.0f * s;
        bool closeClicked = false;
        if (ui::beginCard("##keymap", &cardCenter, &cardSize, true, false, &closeClicked, keymapCardOpen)) {
            if (closeClicked) {
                keymapCardOpen = false;
            }
            // beginCard() rewrote cardSize for the in/out animation, so the left
            // edge is taken *after* it - same reason the settings card recomputes
            // its own cursor x in there.
            const float cardLeft = cardCenter.x - cardSize.x * 0.5f;
            ImGui::SetCursorScreenPos(ImVec2(cardLeft + padX,
                cardCenter.y - cardSize.y * 0.5f + 16.0f * s));
            ui::cardTitle("按键映射", interior);

            ImGui::PushStyleColor(ImGuiCol_Text, ui::kBodyText);
            ImGui::PushFont(game::bodyFont(), 23.0f * s);

            // 3 列 × 4 行。格子比原来宽（卡片 520 对 380），键名看得清。
            const float gap = 8.0f * s;
            const float cellW = (interior - gap * 2.0f) / 3.0f;
            const float cellH = 48.0f * s;
            for (int lane = 0; lane < 12; ++lane) {
                if (lane % 3 == 0) {
                    ImGui::SetCursorScreenPos(ImVec2(cardLeft + padX,
                        ImGui::GetCursorScreenPos().y + (lane == 0 ? 8.0f * s : gap)));
                } else {
                    ImGui::SameLine(0.0f, gap);
                }
                char keyLabel[64];
                if (rebindLane == lane) {
                    std::snprintf(keyLabel, sizeof(keyLabel), "%d 按新键…", lane + 1);
                } else {
                    std::snprintf(keyLabel, sizeof(keyLabel), "%d  %s", lane + 1,
                        SDL_GetKeyName(laneKeys[lane]));
                }
                if (ui::capsuleButton(keyLabel, ImVec2(cellW, cellH), rebindLane == lane)) {
                    // 再点一次同一格 = 取消等待（原来的行为）。
                    rebindLane = rebindLane == lane ? -1 : lane;
                    rebindFlickKey = false;
                }
            }

            // 「空键 Flick」：手台没有滑动方向，绑一个空键按一下就清掉时间上
            // 最近的那个 Flick（左右箭头也能清）。手台模式下 AIR 键也走这条路。
            // 2026-12-09 起和手台一起隐藏（kShowChuniPadUi）：它当初就是为手台
            // 加的，属性上属于同一套；键盘玩家的左右 Flick 回到鼠标/触摸。
            if constexpr (kShowChuniPadUi) {
                ImGui::SetCursorScreenPos(ImVec2(cardLeft + padX,
                    ImGui::GetCursorScreenPos().y + 14.0f * s));
                char flickLabel[128];
                if (rebindFlickKey) {
                    std::snprintf(flickLabel, sizeof(flickLabel), "Flick 键　按新键…（ESC 取消）");
                } else if (userSettings.flickKey != 0) {
                    std::snprintf(flickLabel, sizeof(flickLabel), "Flick 键　%s",
                        SDL_GetKeyName(static_cast<SDL_Keycode>(userSettings.flickKey)));
                } else {
                    std::snprintf(flickLabel, sizeof(flickLabel), "Flick 键　未绑定（点这里设置）");
                }
                if (ui::capsuleButton(flickLabel, ImVec2(interior, 46.0f * s), rebindFlickKey)) {
                    rebindFlickKey = !rebindFlickKey;
                    rebindLane = -1;
                }

                // 说明文字用更小一号的灰字：卡片里已经有 12 个格子，别抢视线。
                ImGui::PushFont(game::bodyFont(), 18.0f * s);
                ImGui::PushStyleColor(ImGuiCol_Text, IM_COL32(110, 110, 132, 255));
                ImGui::SetCursorScreenPos(ImVec2(cardLeft + padX,
                    ImGui::GetCursorScreenPos().y + 10.0f * s));
                ImGui::PushTextWrapPos(ImGui::GetCursorPosX() + interior);
                ImGui::TextUnformatted(
                    "中二节奏手台：中间 12 列（上排 2 W 3 E 4 R 5 T 6 Y 7 U，32 键固件的下排同列也算）"
                    "= 12 条轨，AIR 键 = Flick；开关在 设置 → 演奏 → 中二节奏手台。"
                    "没有 AIR 键的固件把 Flick 绑到 1 / Q / 8 / I 这类空键即可。");
                ImGui::PopTextWrapPos();
                ImGui::PopStyleColor();
                ImGui::PopFont();
            }
            ImGui::PopFont();
            ImGui::PopStyleColor();

            ImGui::SetCursorScreenPos(ImVec2(cardLeft + padX,
                cardCenter.y + cardSize.y * 0.5f - 68.0f * s));
            const float btnW = (interior - 8.0f * s) * 0.5f;
            if (ui::capsuleButton("恢复默认键位", ImVec2(btnW, 46.0f * s), false)) {
                userSettings.laneKeys.clear(); // 空数组 = 回落到 kLaneKeys
                userSettings.flickKey = 0;     // Flick 键的默认值就是"没绑"
                applyLaneKeys();
                rebindLane = -1;
                rebindFlickKey = false;
                persistUserData();
            }
            ImGui::SameLine();
            if (ui::capsuleButton("确定", ImVec2(btnW, 46.0f * s), true)) {
                keymapCardOpen = false;
            }
            ui::endCard();
        } else {
            // 关闭动画结束，或者一开始就没开过。（rebindLane 在上面那个 else
            // 里已经清过了 —— 这里只负责收动画状态。）
            keymapCardAlive = false;
        }
    };

    // ------------------------------------------------------------------
    // 默认歌手偏好的卡片（设置 > 演奏 > 默认歌手）。
    //
    // 三档：跟随歌曲（官方的セカイver，也就是一直以来的行为）/ 虚拟歌手 ver /
    // 指定歌手。指定歌手按组合分组列出来 —— 26 个人塞六列，一行一组。
    // 偏好只在"这首歌真有那个版本、而且音频在本地"时生效（见 defaultVocalIndex），
    // 所以设了也不会让一首没下过另一个版本的歌变成放不出声。
    // ------------------------------------------------------------------
    auto drawVocalPrefCard = [&]() {
        if (vocalPrefCardOpen) {
            vocalPrefCardAlive = true;
        }
        if (!vocalPrefCardAlive) {
            return;
        }
        // Only this card's widgets join the pad's focus ring while it is up.
        ui::PadScope padScope(vocalPrefCardOpen);
        const float s = ui::scale();
        ImGuiIO& io = ImGui::GetIO();
        ImVec2 cardSize = ImVec2(920.0f * s, 620.0f * s);
        ImVec2 cardCenter = ImVec2(io.DisplaySize.x * 0.5f, io.DisplaySize.y * 0.5f);
        const float interior = cardSize.x - 56.0f * s;
        const float padX = 28.0f * s;
        bool closeClicked = false;
        if (!ui::beginCard("##vocalpref", &cardCenter, &cardSize, true, false, &closeClicked,
                vocalPrefCardOpen)) {
            vocalPrefCardAlive = false;
            return;
        }
        if (closeClicked) {
            vocalPrefCardOpen = false;
        }
        const float cardLeft = cardCenter.x - cardSize.x * 0.5f;
        const float cardTop = cardCenter.y - cardSize.y * 0.5f;
        ImGui::SetCursorScreenPos(ImVec2(cardLeft + padX, cardTop + 16.0f * s));
        ui::cardTitle("默认歌手", interior);

        ImGui::PushStyleColor(ImGuiCol_Text, ui::kBodyText);

        // 三档模式。`sel` 直接用 userSettings，点一下立刻写盘 + 推给选曲。
        const auto pickMode = [&](int mode) {
            userSettings.vocalPref = mode;
            game::setVocalPreference(mode, userSettings.vocalPrefSinger);
            persistUserData();
        };
        {
            const float gap = 8.0f * s;
            const float modeW = (interior - gap * 2.0f) / 3.0f;
            ImGui::PushFont(game::bodyFont(), 22.0f * s);
            ImGui::SetCursorScreenPos(ImVec2(cardLeft + padX, cardTop + 62.0f * s));
            if (ui::capsuleButton("セカイver", ImVec2(modeW, 46.0f * s),
                    userSettings.vocalPref == 0)) {
                pickMode(0);
            }
            ImGui::SameLine(0.0f, gap);
            if (ui::capsuleButton("虚拟歌手 ver", ImVec2(modeW, 46.0f * s),
                    userSettings.vocalPref == 1)) {
                pickMode(1);
            }
            ImGui::SameLine(0.0f, gap);
            if (ui::capsuleButton("指定歌手", ImVec2(modeW, 46.0f * s),
                    userSettings.vocalPref == 2)) {
                pickMode(2);
            }
            ImGui::PopFont();
        }
        // 歌手：一组一个 radioRow，六组。没选「指定歌手」时整片都是禁用态
        // （灰的、点不动）—— 那不是"没意义"，而是"先把上面那档选上"。
        const bool singerEnabled = userSettings.vocalPref == 2;
        float y = cardTop + 122.0f * s;
        for (int unit = 0; unit < 6; ++unit) {
            ImGui::SetCursorScreenPos(ImVec2(cardLeft + padX, y));
            ImGui::PushFont(game::bodyFont(), 18.0f * s);
            ImGui::PushStyleColor(ImGuiCol_Text,
                singerEnabled ? IM_COL32(110, 110, 132, 255) : IM_COL32(158, 158, 176, 255));
            ImGui::TextUnformatted(kVocalPrefUnits[unit]);
            ImGui::PopStyleColor();
            ImGui::PopFont();
            y += 24.0f * s;

            std::vector<std::string> labels;
            int groupSel = -1;
            for (const VocalPrefSinger& row : kVocalPrefSingers) {
                if (row.unit != unit) {
                    continue;
                }
                if (singerEnabled && userSettings.vocalPrefSinger == row.jp) {
                    groupSel = static_cast<int>(labels.size());
                }
                labels.push_back(row.zh);
            }
            ImGui::SetCursorScreenPos(ImVec2(cardLeft + padX, y));
            char rid[16];
            std::snprintf(rid, sizeof(rid), "vu%d", unit);
            if (ui::radioRow(rid, labels, &groupSel, interior, singerEnabled)) {
                int i = 0;
                for (const VocalPrefSinger& row : kVocalPrefSingers) {
                    if (row.unit != unit) {
                        continue;
                    }
                    if (i == groupSel) {
                        userSettings.vocalPref = 2;
                        userSettings.vocalPrefSinger = row.jp;
                        game::setVocalPreference(2, userSettings.vocalPrefSinger);
                        persistUserData();
                        break;
                    }
                    ++i;
                }
            }
            y += 42.0f * s;
        }
        ImGui::PopStyleColor();

        ImGui::SetCursorScreenPos(ImVec2(cardLeft + padX, cardCenter.y + cardSize.y * 0.5f - 68.0f * s));
        if (ui::capsuleButton("确定", ImVec2(interior, 46.0f * s), true)) {
            vocalPrefCardOpen = false;
        }
        ui::endCard();
    };

    // ------------------------------------------------------------------
    // 日志输出卡片（设置 > 系统 > 诊断 > 日志输出）。
    // 8 类 checkbox，改一张表就同时改了 287 个输出点（都走 platform::logf）。
    // ------------------------------------------------------------------
    auto drawLogCard = [&]() {
        if (logCardOpen) {
            logCardAlive = true;
        }
        if (!logCardAlive) {
            return;
        }
        ui::PadScope padScope(logCardOpen);
        const float s = ui::scale();
        ImGuiIO& io = ImGui::GetIO();
        ImVec2 cardSize = ImVec2(680.0f * s, 460.0f * s);
        ImVec2 cardCenter = ImVec2(io.DisplaySize.x * 0.5f, io.DisplaySize.y * 0.5f);
        const float interior = cardSize.x - 56.0f * s;
        const float padX = 28.0f * s;
        bool closeClicked = false;
        if (!ui::beginCard("##logcats", &cardCenter, &cardSize, true, false, &closeClicked, logCardOpen)) {
            logCardAlive = false;
            return;
        }
        if (closeClicked) {
            logCardOpen = false;
        }
        const float cardLeft = cardCenter.x - cardSize.x * 0.5f;
        const float cardTop = cardCenter.y - cardSize.y * 0.5f;
        ImGui::SetCursorScreenPos(ImVec2(cardLeft + padX, cardTop + 16.0f * s));
        ui::cardTitle("日志输出", interior);

        ImGui::PushStyleColor(ImGuiCol_Text, ui::kBodyText);
        ImGui::PushFont(game::bodyFont(), 18.0f * s);
        const float gap = 12.0f * s;
        const float cellW = (interior - gap) * 0.5f;
        for (int i = 0; i < platform::LogCatCount; ++i) {
            if (i % 2 == 0) {
                ImGui::SetCursorScreenPos(ImVec2(cardLeft + padX,
                    cardTop + (66.0f + static_cast<float>(i / 2) * 48.0f) * s));
            } else {
                ImGui::SameLine(0.0f, gap);
            }
            bool on = (userSettings.logMask & (1u << i)) != 0u;
            if (ui::checkBox(kLogCatLabels[i], &on, cellW)) {
                if (on) {
                    userSettings.logMask |= (1u << i);
                } else {
                    userSettings.logMask &= ~(1u << i);
                }
                platform::setLogMask(userSettings.logMask);
                persistUserData();
            }
        }
        ImGui::PopFont();
        ImGui::PopStyleColor();

        ImGui::SetCursorScreenPos(ImVec2(cardLeft + padX,
            cardCenter.y + cardSize.y * 0.5f - 68.0f * s));
        const float bw = (interior - 16.0f * s) / 3.0f;
        const unsigned allMask = (1u << platform::LogCatCount) - 1u;
        if (ui::capsuleButton("全部启用", ImVec2(bw, 46.0f * s), false)) {
            userSettings.logMask = allMask;
            platform::setLogMask(userSettings.logMask);
            persistUserData();
        }
        ImGui::SameLine(0.0f, 8.0f * s);
        if (ui::capsuleButton("全部关闭", ImVec2(bw, 46.0f * s), false)) {
            userSettings.logMask = 0u;
            platform::setLogMask(userSettings.logMask);
            persistUserData();
        }
        ImGui::SameLine(0.0f, 8.0f * s);
        if (ui::capsuleButton("确定", ImVec2(bw, 46.0f * s), true)) {
            logCardOpen = false;
        }
        ui::endCard();
    };

    // ------------------------------------------------------------------
    // 开启多开（实验性）的确认框。
    //
    // 多开 / 多人游玩 都是实验性功能：同一个游戏开好几份窗口靠共享内存总线
    // 同步，机器一忙就掉帧、时钟漂了也没人纠。所以第一次开启之前先说清楚，
    // 用户确认过之后（multiInstanceAccepted）就不再拦。
    // 「取消」什么也不改 —— 用户点错的 combo 会自己跳回去，因为 combo 的值
    // 每帧都从 userSettings.instanceMode 重新读。
    // ------------------------------------------------------------------
    // The card is drawn until its close animation reports -2. Hiding it on the
    // click itself was what took the closing animation away *and* left the card's
    // animation state mid-flight, which made the next raise flash at full size,
    // shrink and pop back (see ui::cardRaisedFresh).
    bool multiInstanceAskAlive = false;
    // Two card choices the pad has to be able to make, handed to
    // ui::eulaDialog's forcedChoice the way pauseDialogChoice is (the pad block
    // runs at the top of the frame, so these have to be declared before the
    // lambdas that draw the cards read them). -1 = nothing pressed yet.
    // `eulaAlive` / `eulaDismissedThisRun` / `eulaPadChoice` are declared up with
    // the settings card's state (so its 关于 page can raise the licence card).
    int multiAskPadChoice = -1;
    int closeAskPadChoice = -1;
    bool closeAskAlive = false;
    int deleteAskPadChoice = -1;
    bool deleteAskAlive = false;
    auto drawMultiInstanceAskDialog = [&]() {
        if (multiInstanceAsk) {
            multiInstanceAskAlive = true;
        }
        if (!multiInstanceAskAlive) {
            return;
        }
        // eulaDialog is the only card that takes body paragraphs (messageDialog
        // is title + buttons only), so the notice reuses it with no checkbox.
        const int action = ui::eulaDialog(renderer, "##multiask", "开启多开？",
            {
                "多人演出是实验性功能：同一台机器开几个窗口，每个窗口各登录一个用户，窗口多了可能掉帧或时钟漂移，并且存在大量已知 Bug，确定开启吗？",
            },
            nullptr, nullptr, {std::string("取消"), std::string("确定开启")}, {false, true},
            multiAskPadChoice);
        multiAskPadChoice = -1; // one press is one pick
        if (action == -2) {
            multiInstanceAskAlive = false; // close animation over, drop the card
            return;
        }
        if (action == 0) {
            // 取消：什么也不存。combo / 复选框下一帧自己从 userSettings 归位。
            platform::logf(platform::LogSystem, "[instance] multi-open declined\n");
            std::fflush(stdout);
            multiInstanceAsk = false;
            multiInstanceAskFromParty = false;
        } else if (action == 1) {
            userSettings.multiInstanceAccepted = true;
            userSettings.instanceMode = 1;
            if (multiInstanceAskFromParty) {
                userSettings.multiplayer = true;
                // 用户点的是多人游玩：紧接着问一句要不要现在就重开进房。
                restartAsk = true;
            }
            platform::logf(platform::LogSystem, "[instance] multi-open accepted (fromParty=%d)\n",
                multiInstanceAskFromParty ? 1 : 0);
            std::fflush(stdout);
            persistUserData();
            multiInstanceAsk = false;
            multiInstanceAskFromParty = false;
        }
    };

    // ------------------------------------------------------------------
    // 演奏中点 X / Alt+F4 的确认卡。
    //
    // 全屏下按错 Alt+F4，或者手抖点到右上角，这一局连同还没写进档案的成绩一起就没了。
    // 「继续演出」= 什么都不做 —— 窗口本来也没被真的关掉（WM_CLOSE 被我们吞下了，
    // 系统不会再补一刀）。只有「退出」才真的走 running = false。
    // 结束所有实例 不弹这张卡：那条路会先发一个登记过的消息（cppsekaiForceQuitMessage），
    // 不然一次"结束所有实例"会在每个正在演奏的窗口里都弹一张卡。
    // ------------------------------------------------------------------
    auto drawCloseAskDialog = [&]() {
        if (closeAsk) {
            closeAskAlive = true;
        }
        if (!closeAskAlive) {
            return;
        }
        const int action = ui::eulaDialog(renderer, "##closeask", "要退出吗？",
            {
                "现在退出不会保存本局的成绩。",
            },
            nullptr, nullptr, {std::string("继续演出"), std::string("退出")}, {true, false},
            closeAskPadChoice);
        closeAskPadChoice = -1; // one press is one pick
        if (action == -2) {
            closeAskAlive = false; // close animation over, drop the card
            return;
        }
        if (action == 0) {
            platform::logf(platform::LogSystem, "[close] stay (the live is kept)\n");
            std::fflush(stdout);
            closeAsk = false;
        } else if (action == 1) {
            platform::logf(platform::LogSystem, "[close] quit confirmed while playing\n");
            std::fflush(stdout);
            running = false;
        }
    };

    // ------------------------------------------------------------------
    // 删除谱面文件 的确认框（菜单 编辑 > 删除谱面文件 / 曲目右键 > 删除谱面文件）。
    //
    // 这是整个程序里唯一一个会毁掉用户数据的动作：删的是磁盘上的 .sus 本身，删完
    // 就没了，程序里没有任何回收站。所以卡上写清楚是哪个文件（同名文件散在不同目录
    // 很常见），而且默认那颗给"取消"（primary 是左边那颗）—— 跟"要退出吗"那张卡
    // 正好反过来，那张的默认是"继续演出"。
    // 同名的音频 / 曲绘**不跟着删**：它们可能被好几首共用，也可能是用户自己配的。
    // ------------------------------------------------------------------
    // ------------------------------------------------------------------
    // 「删除谱面文件」到底要删哪些东西。
    //
    // 删的是**一首歌**，不是一个文件：同一个 musicId 的全部难度谱面 + 曲绘 +
    // 各个歌手的 mp3（music-vocals.json 里那些 asset，就躺在谱面旁边）。列表里看到的
    // 本来也是"一首歌"（一个分组），用户要的就是"删干净"。
    //
    // **共用的文件不能连带删**：一张曲绘、一个 mp3 常常被同一首歌的几个难度同时用着。
    // 所以最后拿"没被删的那些谱面还认得哪些文件"过一遍筛子 —— 这样"删掉最后一个\n    // 难度"和"只删其中一个难度"都自动落到对的行为上，不用分情况写。
    //
    // 认不出 musicId 的（文件名开头没编号）就只删它自己一个，绝不猜。
    // ------------------------------------------------------------------
    struct DeleteTargets
    {
        std::string label;   // 曲名
        std::string dir;     // 文件所在目录
        std::string summary; // 卡片上那句"将删除 …"
        std::vector<std::string> files;
    };
    auto collectDeleteTargets = [&](int index) -> DeleteTargets {
        DeleteTargets out;
        if (index < 0 || index >= static_cast<int>(entries.size())) {
            return out;
        }
        const game::ChartEntry& target = entries[static_cast<size_t>(index)];
        out.label = target.displayName.empty() ? target.susPath : target.displayName;
        const std::filesystem::path chartDir = path_utf8::toPath(target.susPath).parent_path();
        out.dir = path_utf8::fromPath(chartDir);
        const int musicId = target.musicId;

        // 这一歌要删的条目：同一 musicId 的所有难度；认不出 id 时只有它自己。
        std::vector<bool> doomed(entries.size(), false);
        for (size_t i = 0; i < entries.size(); ++i) {
            doomed[i] = (i == static_cast<size_t>(index))
                || (musicId > 0 && entries[i].musicId == musicId);
        }
        // 没被删的谱面还认得的文件（谱面自己 / 曲绘 / 音频 / sidecar）。
        std::set<std::string> keep;
        for (size_t i = 0; i < entries.size(); ++i) {
            if (doomed[i]) {
                continue;
            }
            const std::filesystem::path chartPath = path_utf8::toPath(entries[i].susPath);
            keep.insert(entries[i].susPath);
            if (!entries[i].coverPath.empty()) {
                keep.insert(entries[i].coverPath);
            }
            if (!entries[i].bgmPath.empty()) {
                keep.insert(entries[i].bgmPath);
            }
            std::filesystem::path jsonPath = chartPath;
            keep.insert(path_utf8::fromPath(jsonPath.replace_extension(".json")));
            if (entries[i].musicId > 0) {
                const std::filesystem::path otherDir = chartPath.parent_path();
                for (const game::VocalVersion& v : game::musicVocals(entries[i].musicId)) {
                    keep.insert(path_utf8::fromPath(otherDir / (v.asset + ".mp3")));
                }
                char idName[16];
                std::snprintf(idName, sizeof(idName), "%04d.json", entries[i].musicId);
                keep.insert(path_utf8::fromPath(otherDir / idName));
            }
        }

        std::set<std::string> seen;
        int nCharts = 0;
        int nCovers = 0;
        int nAudios = 0;
        int nMeta = 0;
        auto addFile = [&](const std::string& file, int& counter) {
            if (file.empty() || keep.count(file) != 0 || seen.count(file) != 0) {
                return;
            }
            std::error_code ec;
            if (ec || !std::filesystem::is_regular_file(path_utf8::toPath(file), ec)) {
                return; // 只删真的躺在磁盘上的
            }
            seen.insert(file);
            out.files.push_back(file);
            ++counter;
        };

        for (size_t i = 0; i < entries.size(); ++i) {
            if (!doomed[i]) {
                continue;
            }
            std::filesystem::path chartPath = path_utf8::toPath(entries[i].susPath);
            addFile(entries[i].susPath, nCharts);
            if (!entries[i].coverPath.empty()) {
                addFile(entries[i].coverPath, nCovers);
            }
            // 谱面自己那份 sidecar（<stem>.json）跟着谱面一起走。
            addFile(path_utf8::fromPath(chartPath.replace_extension(".json")), nMeta);
        }
        if (musicId > 0) {
            // 同一首歌共用的 <id4>.json，以及所有歌手的 mp3。
            char idName[16];
            std::snprintf(idName, sizeof(idName), "%04d.json", musicId);
            addFile(path_utf8::fromPath(chartDir / idName), nMeta);
            for (const game::VocalVersion& v : game::musicVocals(musicId)) {
                addFile(path_utf8::fromPath(chartDir / (v.asset + ".mp3")), nAudios);
            }
        }
        // 谱面自带的那一个 BGM（没有 music-vocals 表的老数据也有声）。
        for (size_t i = 0; i < entries.size(); ++i) {
            if (doomed[i] && !entries[i].bgmPath.empty()) {
                addFile(entries[i].bgmPath, nAudios);
            }
        }

        out.summary = "将删除 " + std::to_string(out.files.size()) + " 个文件："
            + std::to_string(nCharts) + " 个谱面 + " + std::to_string(nCovers) + " 张曲绘 + "
            + std::to_string(nAudios) + " 个音频";
        if (nMeta > 0) {
            out.summary += " + " + std::to_string(nMeta) + " 个元数据";
        }
        return out;
    };

    // 提出删除请求的唯一入口：文件清单**当场**定下来，卡片只负责显示和确认。
    // 菜单 编辑 > 删除、曲目右键 > 删除、CPSEKAI_DELETEASK 都走这里。
    auto requestDelete = [&](int index) {
        const DeleteTargets targets = collectDeleteTargets(index);
        if (targets.files.empty()) {
            platform::logf(platform::LogSelect, "[delete] nothing to delete (index=%d)\n", index);
            std::fflush(stdout);
            return;
        }
        // 清单先打出来：用户"删了什么"、脚本验证"该删的删没删"都看这几行。
        platform::logf(platform::LogSelect, "[delete] will remove %d file(s) for '%s':\n",
            static_cast<int>(targets.files.size()), targets.label.c_str());
        for (const std::string& file : targets.files) {
            platform::logf(platform::LogSelect, "[delete]   %s\n", file.c_str());
        }
        std::fflush(stdout);
        deleteAsk = true;
        deleteAskIndex = index;
        deleteAskLabel = targets.label;
        deleteAskDir = targets.dir;
        deleteAskSummary = targets.summary;
        deleteAskFiles = targets.files;
    };

#ifdef _WIN32
    // Debug: CPSEKAI_DELETEASK=1 开局把删除卡举到列表第一首上（截图 / 无头驱动用）。
    // 放在这里而不是主函数开头那几个 env 开关旁边：它要用上面那个收集器。
    // PrintWindow 抓不到 GL 画面，要看卡片只能靠游戏自己的 --screenshot（见 CLI.md）。
    if (std::getenv("CPSEKAI_DELETEASK") != nullptr && !entries.empty()) {
        requestDelete(0);
    }
#endif

    auto drawDeleteAskDialog = [&]() {
        if (deleteAsk) {
            deleteAskAlive = true;
        }
        if (!deleteAskAlive) {
            return;
        }
        const int action = ui::eulaDialog(renderer, "##deleteask", "删除这首歌？",
            {
                "歌曲：" + deleteAskLabel,
                deleteAskSummary,
                "位置：" + deleteAskDir,
                "删掉无法恢复；这个目录里别的歌不受影响。",
            },
            nullptr, nullptr, {std::string("取消"), std::string("删除")}, {true, false},
            deleteAskPadChoice);
        deleteAskPadChoice = -1; // one press is one pick
        if (action == -2) {
            deleteAskAlive = false; // 关场动画放完，把卡片撤掉
            return;
        }
        if (action == 0) {
            platform::logf(platform::LogSelect, "[delete] cancelled\n");
            std::fflush(stdout);
            deleteAsk = false;
        } else if (action == 1) {
            // 一张一张删，逐条打日志 —— 哪个没删掉要能一眼看出来。
            int removed = 0;
            for (const std::string& file : deleteAskFiles) {
                bool ok = false;
#ifdef _WIN32
                ok = DeleteFileW(path_utf8::widen(file).c_str()) != 0;
#else
                ok = std::remove(file.c_str()) == 0;
#endif
                if (ok) {
                    ++removed;
                }
                platform::logf(platform::LogSelect, "[delete] %s %s\n", ok ? "removed" : "FAILED", file.c_str());
            }
            platform::logf(platform::LogSelect, "[delete] %d/%d file(s) gone\n", removed,
                static_cast<int>(deleteAskFiles.size()));
            std::fflush(stdout);
            deleteAsk = false;
            deleteAskFiles.clear();
            // 重新扫一遍列表，光标尽量停在原来的位置（删的是最后一条就往前挪一格）。
            // 不走 rescanRequested：那条路会把光标打回第 0 首，删完一首就被甩到列表
            // 开头，连删几首会很难受。
            const int want = deleteAskIndex;
            entries = scanAllChartDirs();
            refreshEntryFlags();
            selected = entries.empty()
                ? -1
                : std::clamp(want, 0, static_cast<int>(entries.size()) - 1);
            loadedCoverPath.clear();
            platform::logf(platform::LogSelect, "[select] %d chart(s) after delete\n", static_cast<int>(entries.size()));
            std::fflush(stdout);
        }
    };

    // ------------------------------------------------------------------
    // 账户 > 导入用户数据 的确认框。
    //
    // 导入是覆盖：当前用户（昵称 / 等级 / 成绩 / 全部设置）会被文件里的那份
    // 整个换掉，而且不可撤销 —— 所以先弹这张卡说清楚，画面板里没有后悔药。
    // 文件本身在读进来之前就已经过了 isUserDataFile()，走不到这里说明它确实是
    // 一份用户数据。
    // ------------------------------------------------------------------
    auto drawImportAskDialog = [&]() {
        if (importAsk) {
            importAskAlive = true;
        }
        if (!importAskAlive) {
            return;
        }
        const std::string me = account.name.empty() ? activeProfileId : account.name;
        const int action = ui::eulaDialog(renderer, "##importask", "导入用户数据？",
            {
                "文件：" + fileLabel(importPath),
                "用户：" + importWho + "，成绩 " + std::to_string(importScores) + " 条",
                "导入会用这份数据覆盖当前用户（" + me + "）的设置、成绩和资料，无法撤销。",
            },
            nullptr, nullptr, {std::string("取消"), std::string("覆盖导入")}, {false, true},
            importPadChoice);
        importPadChoice = -1; // one press is one pick
        if (action == -2) {
            importAskAlive = false; // close animation over, drop the card
            return;
        }
        if (action == 0) {
            platform::logf(platform::LogSystem, "[profile] import cancelled\n");
            std::fflush(stdout);
            importAsk = false;
        } else if (action == 1) {
            importAsk = false;
            // The file *is* the format, so it is copied over the profile file
            // rather than re-serialised from a parsed copy: that keeps keys this
            // build does not know about (a newer version's settings) alive.
            std::error_code ec;
            std::filesystem::copy_file(path_utf8::toPath(importPath), path_utf8::toPath(userDataFile),
                std::filesystem::copy_options::overwrite_existing, ec);
            if (ec) {
                profileIoStatus = "导入失败：" + ec.message();
                profileIoStatusFrames = 300;
                platform::logf(platform::LogSystem, "[profile] import failed: %s\n", ec.message().c_str());
                std::fflush(stdout);
                return;
            }
            // Same reload as a profile switch: the whole record comes back from
            // disk, then applyProfileLive() pushes it onto everything that can
            // change while the game runs.
            game::UserSettings freshSettings;
            std::map<std::string, game::ScoreRecord> freshScores;
            game::AccountData freshAccount;
            game::loadUserData(userDataFile, freshSettings, freshScores, freshAccount);
            userSettings = freshSettings;
            scores = freshScores;
            account = freshAccount;
            applyProfileLive();
            syncProfileLabel(); // the nickname in the 用户 combobox follows the file
            if (party.active()) {
                party.setName(account.name.empty() ? partyLabel : account.name);
            }
            // The 账户 page's text buffers re-read on the next frame, and the
            // judgement page rebuilds its own working copy of the windows /
            // presets the first frame it is drawn (see judgePageLastFrame).
            ++profileDataGeneration;
            profileIoStatus = "已导入：" + fileLabel(importPath);
            profileIoStatusFrames = 300;
            platform::logf(platform::LogSystem, "[profile] imported '%s' into '%s' (%zu score(s))\n", importPath.c_str(),
                activeProfileId.c_str(), scores.size());
            std::fflush(stdout);
        }
    };

    // ------------------------------------------------------------------
    // 「多人游玩已开启 —— 立即重启？」
    //
    // 房间是启动时加入的（party.init() 在 main 开头），所以刚勾上多人游玩时
    // 这个窗口其实还是单人。与其让人自己去关掉再开，不如问一句：立刻重启就
    // 把当前命令行原样交给一个新进程（见 restartSelf）。
    // ------------------------------------------------------------------
    auto drawRestartAskDialog = [&]() {
        if (restartAsk) {
            restartAskAlive = true;
        }
        if (!restartAskAlive) {
            return;
        }
        const int action = ui::eulaDialog(renderer, "##restartask", "多人游玩已开启",
            {
                "现在这个窗口还在单人模式里，立即重启窗口来准备多人游玩。",
            },
            nullptr, nullptr, {std::string("稍后"), std::string("立即重启")}, {false, true},
            restartPadChoice);
        restartPadChoice = -1; // one press is one pick
        if (action == -2) {
            restartAskAlive = false; // close animation over, drop the card
            return;
        }
        if (action == 0) {
            platform::logf(platform::LogSystem, "[restart] declined\n");
            std::fflush(stdout);
            restartAsk = false;
        } else if (action == 1) {
            restartAsk = false;
            restartSelf();
        }
    };

    // ------------------------------------------------------------------
    // Pointer input: touch fingers and mouse buttons share one code path.
    // Mouse pointers get negative ids so they never collide with SDL fingers.
    // ------------------------------------------------------------------
    auto pointerIdForButton = [](Uint8 button) -> SDL_FingerID {
        return button == SDL_BUTTON_RIGHT ? -2 : -1;
    };



    // Window pixel -> 1920x1080 virtual HUD space (letterboxed, like the HUD).
    auto hudPoint = [&](int x, int y, float& outVx, float& outVy) {
        const float hudScale = std::min(static_cast<float>(windowW) / 1920.0f,
            static_cast<float>(windowH) / 1080.0f);
        const float hudOffX = (static_cast<float>(windowW) - 1920.0f * hudScale) * 0.5f;
        const float hudOffY = (static_cast<float>(windowH) - 1080.0f * hudScale) * 0.5f;
        outVx = (static_cast<float>(x) - hudOffX) / hudScale;
        outVy = (static_cast<float>(y) - hudOffY) / hudScale;
    };

    auto isPauseButton = [&](int x, int y) {
        float vx = 0.0f;
        float vy = 0.0f;
        hudPoint(x, y, vx, vy);
        const game::HudRect rect = game::lifePauseRect();
        return vx >= rect.x && vx <= rect.x + rect.w && vy >= rect.y && vy <= rect.y + rect.h;
    };

    // Press inside the HUD pause button zone. Returns true when the press was
    // consumed (so it must never also count as a lane hit).
    //
    // Deliberately shared by the mouse path, the touch-synthesized mouse path
    // and the finger path: the earlier copy-pasted versions were what made the
    // button behave differently per input device. Note this runs *before* the
    // "ignore input while paused / playing a preview" guards - the button is
    // not lane input and has to work wherever the HUD is on screen (including
    // autoplay previews, whose HUD is drawn the same way).
    auto hudPausePress = [&](int x, int y) -> bool {
        if (state != AppState::Play || !isPauseButton(x, y)) {
            return false;
        }
        if (paused || pauseDialogOpen || countdownActive) {
            platform::logf(platform::LogPlay, "[pause] press ignored (paused=%d dialog=%d countdown=%d)\n",
                paused ? 1 : 0, pauseDialogOpen ? 1 : 0, countdownActive ? 1 : 0);
            std::fflush(stdout);
            return true;
        }
        const double pressSongTime = songClock();
        const float visibility = game::openingPlayfieldVisibility(
            static_cast<float>(pressSongTime + leadInSec), session.intro.hasContent);
        if (visibility <= 0.0f) {
            // The HUD is not drawn yet (opening card): the press lands on
            // empty screen, so there is nothing to react to. Say so, otherwise
            // a "dead" button is invisible in the log.
            platform::logf(platform::LogPlay, "[pause] press ignored (HUD hidden behind the opening card)\n");
            std::fflush(stdout);
            return true;
        }
        pauseClickRequested = true;
        // The pause dialog opens on the same frame, so its window_open sound
        // outranks this click (that file already carries a click).
        ui::se(ui::SeClick);
        return true;
    };

    // ------------------------------------------------------------------
    // 顶部进度条的可拖动区域（seek）。
    //
    // 条本身只有 3px，鼠标/手指点不中，命中带放大到 16 个窗口像素（进度条
    // 也是按窗口像素画的）。拖动一旦开始，指针可以离开这一带 —— 那是「从 20%
    // 拖到 80%」的必要条件。忙碌状态（暂停、倒计时、暂停卡、多人）一律不接。
    // ------------------------------------------------------------------
    constexpr float kSeekBarZonePx = 16.0f;
    const auto seekBarArmed = [&]() {
        return state == AppState::Play && showProgressBar && trackDurationSec > 1.0
            && !paused && !countdownActive && !pauseDialogOpen && !party.active();
    };
    const auto hudSeekTarget = [&](int x) {
        return std::clamp(static_cast<double>(x) / static_cast<double>(std::max(1, windowW)) * trackDurationSec,
            0.0, std::max(0.0, trackDurationSec - 0.15));
    };
    const auto hudSeekPress = [&](int x, int y) -> bool {
        if (!seekBarArmed() || static_cast<float>(y) < 0.0f || static_cast<float>(y) > kSeekBarZonePx) {
            return false;
        }
        if (ImGui::GetIO().WantCaptureMouse) {
            return false;
        }
        // 开屏卡还盖着屏幕时 HUD 没画出来，那条此刻不是可见的控件。
        const float visibility = game::openingPlayfieldVisibility(
            static_cast<float>(songClock() + leadInSec), session.intro.hasContent);
        if (visibility <= 0.0f) {
            return false;
        }
        scrubActive = true;
        scrubTargetSec = hudSeekTarget(x);
        // 这里**不**真跳：按下跳一次、松手再跳一次就是两声"咔"，而且拖动中途
        // 每 90ms 跳一次更是一串断点。拖动期间只更新目标位置（进度条和旋钮跟着
        // 指针走），落地只在松手那一下。
        return true;
    };
    const auto hudSeekMove = [&](int x) {
        if (!scrubActive) {
            return;
        }
        scrubTargetSec = hudSeekTarget(x);
    };
    // 松手：落点最后对齐一次。返回 true 表示这次抬起属于进度条。
    const auto hudSeekRelease = [&]() -> bool {
        if (!scrubActive) {
            return false;
        }
        scrubActive = false;
        seekPlayback(scrubTargetSec);
        return true;
    };

    // Judges a flick gesture. The official game tests the swipe direction as a
    // single dot product against the note's direction, so the raw x / y of the
    // swipe is what matters - not a left/right/up classification (a straight
    // up swipe clears a LEFT note too, because dot((0,1), (-1,0)) == 0).
    //
    // Lane: the touch's CURRENT lane first (the official IsJudgment gets the
    // live touch position), then the lane the finger was resting on (a
    // sideways-sliding hold's tail lives there), then the press lane.
    auto flickJudge = [&](const TouchTrack& track, double songTime, game::FlickDir dir,
                          float dirX, float dirY) -> game::Judge {
        (void)dir;
        const float t = static_cast<float>(songTime);
        const game::Judge result = judgement.flickVector(track.lastLanePos, t, dirX, dirY, 0.8f);
        if (result != game::Judge::None) {
            return result;
        }
        if (std::fabs(track.restLanePos - track.lastLanePos) > 0.01f) {
            const game::Judge rest = judgement.flickVector(track.restLanePos, t, dirX, dirY, 0.8f);
            if (rest != game::Judge::None) {
                return rest;
            }
        }
        if (std::fabs(track.lanePos - track.lastLanePos) > 0.01f) {
            return judgement.flickVector(track.lanePos, t, dirX, dirY, 0.8f);
        }
        return game::Judge::None;
    };

    // Debug log: one line per flick judgement attempt, and when it cleared
    // nothing, the flick notes the swipe was aimed at (nearest first) with the
    // lane / time distance and the direction the note wanted. Inert unless the
    // debug log is on.
    auto logFlickOutcome = [&](const TouchTrack& track, double songTime, game::FlickDir dir,
                               game::Judge result, const char* where) {
        if (!gFlickLog.enabled) {
            return;
        }
        gFlickLog.write(
            "[flick] %s finger=%u touch=%d dir=%s judge=%s lane=%.3f restLane=%.3f songTime=%.3f "
            "peak=(up %.0f side %.0f) travel=(up %.1f side %.1f)",
            where, static_cast<unsigned>(track.fingerId), track.isTouch ? 1 : 0, flickDirName(dir),
            judgeName(result), static_cast<double>(track.lanePos), static_cast<double>(track.restLanePos),
            songTime, static_cast<double>(track.peakUp), static_cast<double>(track.peakSide),
            static_cast<double>(track.travelUp), static_cast<double>(track.travelSide));
        if (result == game::Judge::None) {
            // (`candidates`, not `near`: windef.h defines `near` as an empty
            // macro, so that name silently swallows the declaration.)
            std::vector<game::JudgementEngine::FlickDebugNote> candidates;
            judgement.debugFlickNotesNear(static_cast<float>(songTime), 0.6f, candidates);
            if (candidates.empty()) {
                gFlickLog.write("[flick]   -> no flick note within 0.6s, the swipe had nothing to clear");
            }
            for (const auto& note : candidates) {
                gFlickLog.write(
                    "[flick]   -> candidate t=%.3f dt=%+.3f center=%.3f width=%.2f wantDir=%s state=%u "
                    "laneDelta=%.3f (+halfWidth %.2f)",
                    static_cast<double>(note.timeSec), static_cast<double>(note.timeSec - songTime),
                    static_cast<double>(note.center), static_cast<double>(note.width),
                    flickDirName(static_cast<game::FlickDir>(note.dir)), static_cast<unsigned>(note.state),
                    static_cast<double>(track.lanePos - note.center), static_cast<double>(note.width * 0.5f));
            }
        }
        gFlickLog.flush();
    };

    // Starts a tap at a window position. Returns false when the press is
    // outside the playfield (e.g. on the sky above the horizon), where the
    // inverse perspective would map it to a bogus lane.
    auto beginPointer = [&](SDL_FingerID id, int x, int y, bool isTouch, Uint32 eventMs) {
        const float clipX = (static_cast<float>(x) / static_cast<float>(windowW)) * 2.0f - 1.0f;
        const float clipY = 1.0f - (static_cast<float>(y) / static_cast<float>(windowH)) * 2.0f;
        const float worldY = renderer.clipToWorldY(clipY);
        if (worldY < 0.06f || worldY > 1.6f) {
            return false;
        }
        // Judgement plane, matching the official game: LiveTouch.worldPosition
        // is Camera.ScreenToWorldPoint on a FIXED plane, so the same screen x
        // maps to the same lane at every height of the playfield. The old code
        // divided by worldY ("undo the fake perspective"), which made the lane
        // depend on how high the finger was - a tap high up covered a different
        // lane than the same x near the judge line, and chasing the note sprite
        // upwards always landed dead-centre. That is what made notes feel
        // easier to clear while they were still in the upper half of the
        // screen: the lane was only wrong when the sprite had not reached the
        // judge line yet (y == 1 is the plane the sprites are drawn on).
        const float lanePos = renderer.clipToWorldX(clipX);
        if (lanePos < -6.5f || lanePos > 6.5f) {
            return false;
        }

        TouchTrack track;
        track.fingerId = id;
        track.isTouch = isTouch;
        track.lanePos = lanePos;
        track.restLanePos = lanePos;
        track.laneIndex = laneIndexFromPos(lanePos);
        track.lastLanePos = lanePos;
        track.lastScreenX = static_cast<float>(x);
        track.lastScreenY = static_cast<float>(y);
        track.lastMoveTimeMs = eventMs;
        touches.push_back(track);
        lanePress[static_cast<size_t>(track.laneIndex)] = 1.0f;
        const double songTime = songTimeAtEvent(eventMs);
        const game::Judge result = judgement.tap(track.lanePos, static_cast<float>(songTime), false, 0.8f);
        if (gFlickLog.enabled) {
            gFlickLog.write("[touch] down finger=%u touch=%d screen=(%d,%d) lane=%.3f laneIndex=%d "
                            "eventMs=%u songTime=%.3f tap=%s",
                static_cast<unsigned>(id), isTouch ? 1 : 0, x, y, static_cast<double>(lanePos),
                track.laneIndex, static_cast<unsigned>(eventMs), songTime, judgeName(result));
            gFlickLog.flush();
        }
        if (result != game::Judge::None) {
            playHitSe(audio, judgement, seVolume);
        }
        return true;
    };

    // Tracks pointer movement; a fast swipe is a flick. The gesture is judged
    // in screen pixels per second (see flickDirFrom) so the up / left / right
    // decision does not depend on the perspective scaling of the playfield.
    //
    // `eventMs` is the *event's own* timestamp (event.tfinger.timestamp /
    // event.motion.timestamp), never SDL_GetTicks(): SDL delivers a whole
    // frame's events in one batch, so stamping them at processing time gave
    // every sample of a batch the same millisecond. The old code then dropped
    // those samples (dt == 0 skips the update) while still advancing the
    // position, so the displacement was lost and both speed and travel came out
    // far too small. A mouse never hit this because Windows coalesces
    // WM_MOUSEMOVE (at most one per pump) while WM_TOUCH is not coalesced.
    // Samples that do share a millisecond are now accumulated into one
    // measurement instead of being thrown away.
    auto movePointer = [&](SDL_FingerID id, int x, int y, Uint32 eventMs) {
        const float clipX = (static_cast<float>(x) / static_cast<float>(windowW)) * 2.0f - 1.0f;
        const float heightScale = static_cast<float>(windowH) / 1080.0f;
        for (auto& track : touches) {
            if (track.fingerId != id) {
                continue;
            }
            // Same fixed judgement plane as beginPointer: the lane comes from
            // the screen x alone, never from the height of the finger.
            const float lanePos = renderer.clipToWorldX(clipX);
            // The flick is judged at the lane the finger is on RIGHT NOW (the
            // official IsJudgment reads the live touch world position), so this
            // has to be current before flickJudge() runs below - not at the end
            // of the sample.
            track.lastLanePos = lanePos;
            const float dx = static_cast<float>(x) - track.lastScreenX;
            const float dy = static_cast<float>(y) - track.lastScreenY; // screen: down is positive
            // The position advances with every event - the displacement is
            // banked, not swallowed.
            track.lastScreenX = static_cast<float>(x);
            track.lastScreenY = static_cast<float>(y);
            track.pendingDx += dx;
            track.pendingDy += dy;
            const Uint32 rawMs = eventMs - track.lastMoveTimeMs; // wraps cleanly
            if (rawMs == 0) {
                continue; // same millisecond: the rest of the batch is still coming
            }
            const double rawDt = static_cast<double>(rawMs) / 1000.0;
            // See kFlickMaxSampleSec: a finger parked on a hold emits no motion
            // events, and the gap before the first sample of the flick must not
            // be used as the sample period - that alone made hold-tail flicks
            // measure ~100 px/s instead of ~800 and never register.
            const double dt = std::min(rawDt, kFlickMaxSampleSec);
            const float sampleDx = track.pendingDx;
            const float sampleDy = track.pendingDy;
            track.pendingDx = 0.0f;
            track.pendingDy = 0.0f;
            track.lastMoveTimeMs = eventMs;
            const double now = static_cast<double>(eventMs) / 1000.0;
            if (rawDt > kFlickIdleGapSec) {
                track.velUp = 0.0f;
                track.velSide = 0.0f;
            }
            if (dt > 0.001) {
                // Low-pass the per-sample velocity: touch panels report
                // unevenly spaced position jumps and a single-frame delta
                // often under- or over-shoots a real flick.
                const float upSpeed = -sampleDy / static_cast<float>(dt);
                const float sideSpeed = sampleDx / static_cast<float>(dt);
                track.velUp = track.velUp * 0.35f + upSpeed * 0.65f;
                track.velSide = track.velSide * 0.35f + sideSpeed * 0.65f;
                // Distance travelled in the current direction: the counter
                // starts over whenever the movement reverses, so the jitter of
                // a resting finger never adds up while a deliberate swipe does.
                const float upDelta = -sampleDy;
                track.travelUp = (upDelta >= 0.0f) == (track.travelUp >= 0.0f)
                    ? track.travelUp + upDelta
                    : upDelta;
                track.travelSide = (sampleDx >= 0.0f) == (track.travelSide >= 0.0f)
                    ? track.travelSide + sampleDx
                    : sampleDx;
                if (std::abs(track.velUp) > std::abs(track.peakUp)) {
                    track.peakUp = track.velUp;
                }
                if (std::abs(track.velSide) > std::abs(track.peakSide)) {
                    track.peakSide = track.velSide;
                }
            }
            const game::FlickDir dir = flickDirFrom(track.velUp, track.velSide, track.travelUp,
                track.travelSide, track.isTouch, heightScale);
            if (gFlickLog.enabled) {
                gFlickLog.write(
                    "[touch] move finger=%u screen=(%d,%d) d=(%.1f,%.1f) dt=%.1fms rawDt=%.1fms "
                    "vel=(up %.0f side %.0f) travel=(up %.1f side %.1f) dir=%s lane=%.3f",
                    static_cast<unsigned>(id), x, y, static_cast<double>(sampleDx), static_cast<double>(sampleDy),
                    dt * 1000.0, rawDt * 1000.0, static_cast<double>(track.velUp),
                    static_cast<double>(track.velSide), static_cast<double>(track.travelUp),
                    static_cast<double>(track.travelSide), flickDirName(dir), static_cast<double>(lanePos));
            }
            if (dir != game::FlickNone && now - track.lastFlickFireTimeSec >= kFlickRefireSec) {
                const double songTime = songTimeAtEvent(eventMs);
                const game::Judge result = flickJudge(track, songTime, dir, track.velSide, track.velUp);
                logFlickOutcome(track, songTime, dir, result, "fire/move");
                if (result != game::Judge::None) {
                    // Consume the gesture: resetting the travelled distance stops
                    // one continuous swipe from firing on every sample, while the
                    // finger stays armed so a later, separate swipe fires again.
                    track.lastFlickFireTimeSec = now;
                    track.travelUp = 0.0f;
                    track.travelSide = 0.0f;
                    playHitSe(audio, judgement, seVolume);
                }
                // A miss keeps the distance: the direction a swipe resolves to
                // can change as it continues (a diagonal that straightens out),
                // and the old code burnt the gesture on the first wrong guess -
                // the player had to lift the finger and swipe again.
            } else if (dir != game::FlickNone && gFlickLog.enabled) {
                // Debug only: the swipe classified fine but the re-fire latch
                // is still hot from a previous fire.
                gFlickLog.write("[touch]   (dir=%s held back: %.0f ms since the last fire)",
                    flickDirName(dir), (now - track.lastFlickFireTimeSec) * 1000.0);
            } else if (std::abs(track.velUp) < kFlickRestSpeed * heightScale
                && std::abs(track.velSide) < kFlickRestSpeed * heightScale) {
                // Slow enough to count as parked: remember this lane. It is the
                // one a flick started from - a finger following a sliding hold
                // keeps it up to date, a swipe that is already under way does
                // not (its velocity is high), so the value cannot drift along
                // with the up-stroke's perspective skew.
                track.restLanePos = lanePos;
            }
        }
    };

    auto endPointer = [&](SDL_FingerID id) {
        touches.erase(std::remove_if(touches.begin(), touches.end(),
                          [&](const TouchTrack& track) { return track.fingerId == id; }),
            touches.end());
    };

    // Debug (--result-preview): open the result screen before the first frame
    // with the numbers from the reference screenshot, so `--screenshot` can be
    // diffed against it. The song metadata still comes from the loaded chart.
    if (resultPreview) {
        resultData = buildResultData(session.intro, session.entry, judgement.stats(), 0.0,
            judgement.chartRating(), account, 0, 0);
        if (resultData.title.empty()) {
            resultData.title = "1000年生きてる";
        }
        if (resultData.difficulty.empty()) {
            resultData.difficulty = "EXPERT";
        }
        if (resultData.level.empty()) {
            resultData.level = "23";
        }
        resultData.score = 940021.0;
        resultData.highScore = 0.0;
        resultData.newRecord = true;
        resultData.perfect = 634;
        resultData.great = 32;
        resultData.good = 4;
        resultData.bad = 2;
        resultData.miss = 1;
        resultData.maxCombo = 361;
        resultData.chartRating = 23.0f;
        // The state flags were derived from the (empty) live stats above; the
        // preview numbers are written afterwards, so re-derive them or the
        // reference shot would claim a full combo despite the MISS in it.
        // CPSEKAI_RESULT_FAIL=1: preview the FAILED result (LIVE FAILED title,
        // no score-rank plate). The failed run can otherwise only be seen by
        // actually draining the life bar to zero.
        resultData.failed = std::getenv("CPSEKAI_RESULT_FAIL") != nullptr;
        resultData.fullCombo = !resultData.failed && resultData.miss == 0;
        resultData.allPerfect = resultData.fullCombo && resultData.great == 0
            && resultData.good == 0 && resultData.bad == 0;
        // CPSEKAI_RESULT_PARTY=<n>: preview the *multi* result page with n
        // fabricated members. A real multi live needs two windows playing one
        // song together, which --screenshot cannot set up, so this is the only
        // way to look at the members page (and the MVP ribbon) headlessly. The
        // numbers are made up; who wins is decided here the same way the host
        // decides it, so the ribbon lands where it would in a real room.
        if (const char* partyPreview = std::getenv("CPSEKAI_RESULT_PARTY")) {
            const int count = std::clamp(std::atoi(partyPreview), 1, platform::kPartyMaxSlots);
            static const char* kNames[platform::kPartyMaxSlots] = {"星乃一歌", "花里みのり", "小豆沢こはね",
                "天馬司", "桃井愛莉", "日野森雫", "東雲絵名", "朝比奈まふゆ"};
            static const int kScores[platform::kPartyMaxSlots] = {940021, 918330, 901745, 887002,
                862119, 848530, 800412, 774028};
            for (int i = 0; i < count; ++i) {
                platform::PartyResultRow row;
                row.slot = i;
                row.host = (i == 0);
                row.name = kNames[i % platform::kPartyMaxSlots];
                row.score = static_cast<double>(kScores[i % platform::kPartyMaxSlots]);
                row.perfect = 634 - i * 11;
                row.great = 32 + i * 4;
                row.good = 4 + i;
                row.bad = 2 + i / 2;
                row.miss = i == count - 1 ? 3 : (i % 3);
                row.maxCombo = 361 - i * 17;
                // Seat 2 is made all-perfect (and not the top scorer) so the
                // preview exercises the SUPER STAR ribbon as well as the MVP one.
                if (i == 2) {
                    row.great = 0;
                    row.good = 0;
                    row.bad = 0;
                    row.miss = 0;
                }
                row.life = 1.0f;
                row.cleared = true;
                row.fullCombo = row.miss == 0;
                row.allPerfect = row.fullCombo && row.great == 0 && row.good == 0 && row.bad == 0;
                // Every preview seat borrows the local account's avatar: the
                // point of the preview is to check the cell's crop and chrome,
                // and a real room would have one image per seat.
                row.avatar = avatarFullPath();
                resultData.members.push_back(row);
            }
            // Same rule as PartyLink::decideAwards: best cleared by score, and
            // SUPER STAR goes to a different all-perfect player if there is one.
            int best = 0;
            for (int i = 1; i < count; ++i) {
                if (resultData.members[i].score > resultData.members[best].score) {
                    best = i;
                }
            }
            resultData.mvpSlot = best;
            resultData.superStarSlot = -1;
            for (int i = 0; i < count; ++i) {
                if (i != best && resultData.members[i].allPerfect) {
                    resultData.superStarSlot = i;
                    break;
                }
            }
            resultData.mySlot = 0;
            platform::logf(platform::LogPlay, "[result] party preview: %d members, mvp=%d superStar=%d\n",
                count, resultData.mvpSlot, resultData.superStarSlot);
            std::fflush(stdout);
        }
        beginSessionClockPending = false;
        audio.stopMusic();
        state = AppState::Result;
        resultShownAt = uiClock;
        resultSeStage = 0;
        platform::logf(platform::LogPlay, "[result] preview mode (reference numbers)\n");
        std::fflush(stdout);
        std::fflush(stdout);
    }

    // -----------------------------------------------------------------------
    // Game controller (Xbox pad). Menus and dialogs only - the play screen
    // deliberately ignores it (a pad cannot play a 12-lane chart). Every press
    // is turned into the key press the keyboard would send, so the existing
    // arrow / Enter / Escape handling drives the song select, the settings card
    // and the pause dialog without a second input path per screen.
    // One press = one short pulse: the key goes down now and is released on the
    // next frame, which is what ImGui reads as a clean press.
    // -----------------------------------------------------------------------
    SDL_GameController* pad = nullptr;
    const Uint32 padWindowId = SDL_GetWindowID(window);
    constexpr Sint16 kPadDeadZone = 12000; // stick dead zone (~37% of 32767)
    std::vector<SDL_Scancode> padReleaseQueue; // pulses to release next frame
    bool padDirHeld[4] = {false, false, false, false};
    Uint32 padDirNext[4] = {0, 0, 0, 0};
    bool padPrevA = false;
    bool padPrevB = false;
    bool padPrevX = false;
    bool padPrevY = false;
    bool padPrevL1 = false;
    bool padPrevR1 = false;
    bool padPrevStart = false;
    bool padPrevBack = false;
    // --fake-pad <A|B|X|Y|LB|RB|START|BACK>[,...]: makes those pad buttons read
    // as pressed, cycling down/up every ~half second, so the controller
    // bindings can be checked headlessly - there is no way to press a real pad
    // in a --screenshot run. Several names at once is what makes a two-step
    // flow checkable (START opens the pause dialog, X picks 重试 in it). It also
    // keeps the pad block alive when SDL found no device, which is exactly the
    // headless case.
    std::vector<std::string> fakePad;
    if (!fakePadButton.empty()) {
        std::string current;
        for (const char ch : fakePadButton + ",") {
            if (ch == ',' || ch == ' ') {
                if (!current.empty()) {
                    fakePad.push_back(current);
                    current.clear();
                }
                continue;
            }
            current.push_back(static_cast<char>(ch >= 'a' && ch <= 'z' ? ch - 32 : ch));
        }
    }
    int fakePadFrames = 0;
    // How long --fake-pad keeps pressing (in 30-frame cycles). Long enough for
    // the boot + the first dialog, short enough that the run still settles.
    constexpr int kFakePadCycles = 6;
    auto padDown = [&](SDL_GameControllerButton button) -> bool {
        if (!fakePad.empty()) {
            const char* name = SDL_GameControllerGetStringForButton(button);
            if (name != nullptr) {
                std::string upper;
                for (const char* p = name; *p != '\0'; ++p) {
                    upper.push_back(static_cast<char>(*p >= 'a' && *p <= 'z' ? *p - 32 : *p));
                }
                for (std::size_t i = 0; i < fakePad.size(); ++i) {
                    const std::string& wanted = fakePad[i];
                    // SDL calls the shoulders "leftshoulder"/"rightshoulder" and
                    // the d-pad "dpup"/..., so the short names people actually
                    // type are mapped onto them here.
                    const bool match = upper == wanted
                        || ((wanted == "LB" || wanted == "L1") && upper == "LEFTSHOULDER")
                        || ((wanted == "RB" || wanted == "R1") && upper == "RIGHTSHOULDER")
                        || (wanted == "UP" && upper == "DPUP")
                        || (wanted == "DOWN" && upper == "DPDOWN")
                        || (wanted == "LEFT" && upper == "DPLEFT")
                        || (wanted == "RIGHT" && upper == "DPRIGHT");
                    if (!match) {
                        continue;
                    }
                    // 30 frames down, 30 up; every further entry is offset by
                    // half a cycle. Two buttons in one list must never fire on
                    // the same frame, or "START opens the pause dialog, X picks\n                    // 重试" cannot be checked - START would win the frame and
                    // just resume.
                    //
                    // Stops after kFakePadCycles cycles: an endless press/release
                    // loop would keep re-opening the dialog (and re-picking the
                    // choice) so the run never settles enough to screenshot.
                    if (fakePadFrames >= kFakePadCycles * 30) {
                        return false;
                    }
                    return ((fakePadFrames + static_cast<int>(i) * 15) / 30) % 2 == 0;
                }
            }
        }
        return pad != nullptr && SDL_GameControllerGetButton(pad, button) != 0;
    };
    auto openPad = [&]() {
        if (pad != nullptr) {
            return;
        }
        for (int i = 0; i < SDL_NumJoysticks(); ++i) {
            if (SDL_IsGameController(i) == SDL_FALSE) {
                continue;
            }
            pad = SDL_GameControllerOpen(i);
            if (pad != nullptr) {
                platform::logf(platform::LogInput, "[pad] %s connected (menu navigation)\n", SDL_GameControllerName(pad));
                std::fflush(stdout);
                return;
            }
        }
    };
    openPad();

    // -----------------------------------------------------------------------
    // Rumble. A handful of moments ask for a buzz - the song starting, the score
    // counting up on the result screen, the 确定 white flash, and (opt-in, see
    // settings > 判定) the player's own hits - so they all go through here: the
    // strength setting and the "does this pad even have motors" check live in
    // one place, and a missing pad is simply a no-op (which is also every
    // headless run).
    // `low` drives the heavy motor, `high` the light one; the light one alone
    // reads as a buzz rather than as a thud.
    // -----------------------------------------------------------------------
    double lastRumbleSongTime = -1.0;
    int resultRumbleTick = -1;
    // Per-hit flavours: the judgement counters only ever grow, so diffing them
    // is what turns "a note landed" into one kick without touching every
    // judgement call site. The dedicated hit tallies in JudgementStats (not
    // lastHitKind) are what make this exact for chords, where several notes are
    // judged inside a single frame.
    int lastRumbleFlicks = 0;
    int lastRumbleCriticals = 0;
    int lastRumbleMisses = 0;
    auto rumble = [&](float strength, Uint32 ms, const char* why) {
        // Logged whether or not a pad is there: a headless run has none, and
        // this line is the only way to check *when* the two buzz moments fire.
        const bool canRumble = pad != nullptr && userSettings.padRumble > 0.0f
            && SDL_GameControllerHasRumble(pad) != SDL_FALSE;
        platform::logf(platform::LogInput, "[pad] rumble '%s' strength %.2f %ums -> %s\n", why, strength, ms,
            canRumble ? "buzz" : (pad == nullptr ? "no pad" : "off / no motors"));
        std::fflush(stdout);
        if (!canRumble) {
            return;
        }
        const float k = std::clamp(strength * userSettings.padRumble, 0.0f, 1.0f);
        SDL_GameControllerRumble(pad, static_cast<Uint16>(k * 24000.0f),
            static_cast<Uint16>(k * 52000.0f), ms);
    };
    // -----------------------------------------------------------------------
    // Opening-card skip, shared by the mouse / touch paths and the pad's A.
    // The button only exists while the card is on screen, so `available` is
    // also the guard for "A does nothing else during the lead-in".
    //
    // 多人游玩: the lead-in belongs to the room, not to this window. Only the
    // host owns a chart clock - everybody else is steered onto it every frame
    // (resolveSongClock), so moving a member's own perfStart/audio position
    // would be undone a frame later. That is why 跳过 did nothing in a room
    // before. A press in any window now just records a request in that window's
    // seat; the host polls skipTotal() (see the Play block) and does the real
    // jump once for everybody.
    // -----------------------------------------------------------------------
    auto introSkipAvailable = [&]() {
        const double currentSongTime = songClock();
        return currentSongTime + leadInSec < static_cast<double>(game::kHudIntroDurationSec);
    };
    // How much lead-in a skip leaves behind. Jumping straight to chart time 0
    // puts the opening notes on the judgement line the instant the playfield
    // appears - with no runway they are lost before the first frame is even on
    // screen, which is exactly "跳过之后开头几个音符没打上". Half a second is
    // enough to see the lane and pick up the beat, and short enough that the
    // skip still feels instant.
    constexpr double kSkipRemainingLeadInSec = 0.55;
    auto performIntroSkip = [&]() {
        if (audio.hasMusic()) {
            audio.trimLeadInTo(kSkipRemainingLeadInSec);
        } else {
            // No BGM: the clock is the wall clock - move its anchor so only
            // kSkipRemainingLeadInSec of lead-in is left.
            perfStart = SDL_GetPerformanceCounter()
                - static_cast<Uint64>((leadInSec - kSkipRemainingLeadInSec)
                    * static_cast<double>(perfFreq));
        }
        platform::logf(platform::LogSelect, "[intro] lead-in trimmed to 0.55s%s\n", party.active() ? " (the whole room)" : "");
        std::fflush(stdout);
    };
    auto skipIntro = [&]() {
        if (party.active()) {
            party.requestSkip();
            platform::logf(platform::LogSelect, "[intro] lead-in skip requested (the host performs it)\n");
            std::fflush(stdout);
            return;
        }
        performIntroSkip();
    };
    // Last skip counter this window acted on (see the Play block). A seat that
    // gets reclaimed drops the sum back to a lower value, so only a *rise*
    // counts as a request.
    int mpSkipSeen = 0;
    // A choice made with the pad on the pause dialog, handed to
    // ui::messageDialog() as a forced click (see the dialog below).
    int pauseDialogChoice = -1;
    // 多人游玩: stop playing because the *room* moved on (the host gave up, or
    // re-armed the round) - this window goes back to the song select with a
    // reason on its panel, without touching anybody else's seat: the caller has
    // already done that part.
    auto leaveLiveForRoom = [&](const std::string& status) {
        audio.stopMusic();
        audio.stopResultBgm();
        audio.setHoldLoop(false, false, 0.0f);
        touches.clear();
        std::fill(std::begin(keyHeld), std::end(keyHeld), false);
        lanePress.fill(0.0f);
        pauseDialogOpen = false;
        paused = false;
        countdownActive = false;
        session.active = false;
        resultScheduled = false;
        resultData = game::ResultData{};
        songEndBlackout = 0.0f;
        liveClearBanner.reset();
        liveClearBannerArmed = false;
        lastSeenJudgeTime = -100.0f;
        hudState = game::HudState{};
        mpFollowing = false;
        mpStartPending = false;
        mpHostPaused = false;
        mpStatus = status;
        party.clearPlayingScore();
        systemMedia.setTaskbarProgress(-1.0, false);
        state = AppState::Select;
        platform::logf(platform::LogParty, "[party] left the live: %s\n", status.c_str());
        std::fflush(stdout);
    };

    bool dragFramePacing = false; // true while the window subclass is feeding frames
    // 原生菜单栏（设置 > 系统）的两个信箱，都从窗口过程往主循环送东西：
    //   menuCommand     - WM_COMMAND 收到的菜单 id（-1 = 没有），由帧内消费；
    //   menuPauseWanted - 菜单一展开就置上，帧内看到且正在演奏就调 requestPause()。
    // 跟 dragFramePacing 一样必须**声明在 runFrame 之前**：lambda 的捕获在定义处
    // 就定死了，写在下面（subclass 那块）它会看不见。
#ifdef _WIN32
    // 主窗口的 HWND。跟上面两个一样必须声明在 runFrame 之前：菜单命令里有几项
    // （结束所有实例的确认框）要用它，而 lambda 的捕获在定义处就定死了。
    // 真正的赋值在下面窗口过程那一段（SDL_GetWindowWMInfo）。
    HWND gameWindow = nullptr;
    // 别的窗口用 结束所有实例 让我们关：收到这个标记之后就不再弹"要退出吗"那张卡。
    // 由窗口过程写（cppsekaiForceQuitMessage），关窗那条路读。
    bool forceQuitRequested = false;
#endif
    int menuCommand = -1;
    bool menuPauseWanted = false;
    // "菜单正开着（菜单模式）"的镜子。`menuOpen` 是 SubclassState 的成员，而那个结构体
    // 在 runFrame **之后**才声明 —— 帧内够不着，所以这里放一份，由窗口过程同步。
    bool menuIsOpen = false;
    // 窗口被要求关闭（X / Alt+F4 / 别的窗口让我们关）时的唯一决策点。
    //
    // 演奏中先问一句，其余情况直接退。放在这里（runFrame 之前）是因为窗口过程那条路
    // 也要调到它（自定义事件）—— 见 SDL_WINDOWEVENT_CLOSE 与 closeRequestEventType。
    auto requestWindowClose = [&]() {
        // 卡片还开着（或正在做退场动画）的时候再来一次请求就当没看见 —— X 连点两下
        // 不该等于"确认退出"。
        if (closeAsk || closeAskAlive) {
            platform::logf(platform::LogSystem, "[close] already asking - ignoring\n");
            std::fflush(stdout);
            return;
        }
        // 2026-11-01 用户要求：演奏中点 X / Alt+F4 **直接退出**，不再弹「要不要
        // 放弃这一局」的确认卡。走的是正常退出路径，档案照常落盘。
        // （原来那个 closeAsk 分支存在是因为全屏下容易误触 —— 现在认了。）
        platform::logf(platform::LogSystem, "[instance] window close -> exiting\n");
        std::fflush(stdout);
        running = false;
    };
    // 拖进窗口的谱面（SDL_DROPFILE）。声明在 runFrame 前面，因为事件循环里要用它，
    // 而 lambda 的捕获在定义处就定死了 —— 跟 dragFramePacing 一个理由。
    //
    // 只认 .sus，而且只在**选曲界面**生效：演奏 / 结算中间换曲会把这一局的收尾
    // 流程（结算记录、多人房间的状态、任务栏进度）绕过去，那两个状态漏掉的收尾
    // 比"拖了没反应"麻烦得多。
    auto startDroppedChart = [&](const std::string& path, const char* how) -> bool {
        game::ChartEntry entry;
        if (platform::sonolus::isChartPath(path) || platform::sonolus::isJsonPath(path)) {
            // Sonolus 谱面：元数据（曲名 / 难度 / 包内音频）来自导入结果。
            std::string importError;
            if (!game::sonolusChartEntry(path, entry, importError)) {
                std::fprintf(stderr, "Sonolus import failed: %s\n", importError.c_str());
                std::printf("[%s] import failed: %s\n", how, path.c_str());
                std::fflush(stdout);
                return false;
            }
        } else {
            entry.susPath = path;
            game::resolveSidecars(entry); // 旁边的同名 mp3 / 曲绘自己认
        }
        if (!startSession(session, entry, renderer, audio, judgement, noteSpeed, error)) {
            std::fprintf(stderr, "%s\n", error.c_str());
            reportLoadFailure(entry);
            error.clear();
            std::printf("[%s] load failed: %s\n", how, path.c_str());
            std::fflush(stdout);
            return false;
        }
        // 跟选曲界面按「确定」走的是同一套收尾（见 confirmStartPending 那段）。
        loadedCoverPath = session.entry.coverPath;
        announceTrack();
        touches.clear();
        std::fill(std::begin(keyHeld), std::end(keyHeld), false);
        lanePress.fill(0.0f);
        paused = false;
        pauseDialogOpen = false;
        resultScheduled = false;
        resultData = game::ResultData{};
        songEndBlackout = 0.0f;
        liveClearBanner.reset();
        liveClearBannerArmed = false;
        state = AppState::Play;
        beginSessionClock();
        std::printf("[%s] playing %s\n", how, path.c_str());
        std::fflush(stdout);
        return true;
    };
    // ------------------------------------------------------------------
    // One frame of the main loop, wrapped so it can also be served from inside
    // Windows' modal move/size loop (see the window subclass right below).
    //
    // Why this exists: a title-bar drag or a border resize makes DefWindowProc
    // run its *own* message loop, and our pump (SDL_PollEvent -> DispatchMessage)
    // stays parked inside it for as long as the mouse button is held - the frame
    // loop does not run, the picture freezes, while the audio and the chart clock
    // ride on in miniaudio's own thread. Releasing the mouse then jumped the
    // chart forward over a stretch of notes that had never been on screen.
    //
    // The one-shot `for` around the body is load-bearing: the body uses
    // `continue` and `break`, and the compiler reads those as "next round of this\n    // loop" / "leave this loop". With a loop that runs exactly once, `continue`
    // leaves the wrapper - which is what it used to do to the main loop - and so
    // does `break`; the three places that end the loop all set `running = false`
    // first and the condition is checked right after the call. That is why the
    // body itself needed no edits at all.
    // ------------------------------------------------------------------
    auto runFrame = [&]() {
    for (bool once = true; once; once = false) {
        const Uint64 nowCounter = SDL_GetPerformanceCounter();
        lastFrameDeltaSec = static_cast<double>(nowCounter - lastFrameCounter) / static_cast<double>(perfFreq);
        lastFrameCounter = nowCounter;
        if (uiClock >= fpsNextSampleSec) {
            fpsNextSampleSec = uiClock + 0.25;
            fpsDisplay = 1.0 / std::clamp(lastFrameDeltaSec, 1.0 / 1000.0, 1.0);
        }
        // CPSEKAI_FRAME_STATS=1: print avg / p99 frame time every 120 frames, so a
        // headless run can tell "this new effect costs 3 ms" from "it looks slow".
        // Silent unless the variable is set.
        {
            static const bool frameStats = std::getenv("CPSEKAI_FRAME_STATS") != nullptr;
            static double frameSum = 0.0;
            static double framePeak = 0.0;
            static int frameCount = 0;
            if (frameStats) {
                frameSum += lastFrameDeltaSec;
                framePeak = std::max(framePeak, lastFrameDeltaSec);
                if (++frameCount >= 120) {
                    platform::logf(platform::LogRender, "[framestats] avg=%.2f ms  peak=%.2f ms  (%.1f fps)\n",
                        frameSum / static_cast<double>(frameCount) * 1000.0, framePeak * 1000.0,
                        1000.0 / (frameSum / static_cast<double>(frameCount) * 1000.0));
                    std::fflush(stdout);
                    frameSum = 0.0;
                    framePeak = 0.0;
                    frameCount = 0;
                }
            }
        }
        const float frameDelta = static_cast<float>(lastFrameDeltaSec);
        uiClock += lastFrameDeltaSec;
#ifdef _WIN32
        if (glassReapplyWanted) {
            glassReapplyWanted = false;
            applyGlassWindowMode(glassReapplyEnable);
        }
        // Feeds the crash log (cppsekaiCrashFilter); a handful of stores a frame.
        gCrashState = static_cast<long>(state);
        gCrashFrameless = noFrameMode;
        gCrashFrameCount = gCrashFrameCount + 1; // not ++: C++20 deprecates that on volatile
        if (glassToggleSec >= 0.0 && !glassToggleDone && uiClock >= glassToggleSec) {
            glassToggleDone = true;
            glassMode = (glassMode == 2) ? 0 : 2;
            platform::logf(platform::LogRender, "[glass] probe: switching to mode %d now\n", glassMode);
            std::fflush(stdout);
            requestGlassWindowMode(true); // same path the settings card uses
        }
#endif
        // ------------------------------------------------------------------
        // Frame-rate sampler. Quiet while nothing interesting happens, and it
        // needs no environment variable - a "the window's picture does not\n        // refresh while dragging" report has to be answerable from the log alone,
        // because the one thing the user cannot be asked to remember is a flag.
        //
        // Two situations print a line, both of them worth knowing about:
        //
        //  * the window geometry changed during that second (drag / resize /
        //    maximize). `window moved N px` plus the frame count and the longest
        //    frame tell the two possible causes apart:
        //      - loop parked by Windows' modal loop: ~0-1 frames, longest frame ==
        //        the whole drag (the hook is supposed to feed frames from inside).
        //      - loop running, presentation slow: ~10-30 frames, longest ~80-100 ms.
        //  * a single frame took longer than kHitchMs even though nothing moved
        //    (a hitch: asset load, GC, driver stall).
        //
        // 2026-09-19: on both Win10 22H2 and Win11 a real title-bar drag never
        // delivers WM_ENTERSIZEMOVE / WM_MOVING to our window procedure, which is
        // why the geometry is polled here instead.
        // ------------------------------------------------------------------
        {
            constexpr double kHitchMs = 60.0;
            static int sampleFrames = 0;
            static double sampleLongestMs = 0.0;
            static double sampleMovedPx = 0.0;
            static double sampleNextAtSec = 0.0;
            static int lastWinX = 0;
            static int lastWinY = 0;
            static int lastWinW = 0;
            static int lastWinH = 0;
            static bool haveLastGeometry = false;
            int winX = 0;
            int winY = 0;
            int winW = 0;
            int winH = 0;
            SDL_GetWindowPosition(window, &winX, &winY);
            SDL_GetWindowSize(window, &winW, &winH);
            if (haveLastGeometry) {
                sampleMovedPx += std::abs(winX - lastWinX) + std::abs(winY - lastWinY)
                    + std::abs(winW - lastWinW) + std::abs(winH - lastWinH);
            }
            lastWinX = winX;
            lastWinY = winY;
            lastWinW = winW;
            lastWinH = winH;
            haveLastGeometry = true;
            ++sampleFrames;
            const double sampleFrameMs = lastFrameDeltaSec * 1000.0;
            if (sampleFrameMs > sampleLongestMs) {
                sampleLongestMs = sampleFrameMs;
            }
            if (uiClock >= sampleNextAtSec) {
                sampleNextAtSec = uiClock + 1.0;
                if (sampleMovedPx > 0.5) {
                    platform::logf(platform::LogRender, "[frame] geometry changed: %d frame(s)/s, longest frame %.0f ms, "
                                "window moved %.0f px (state=%d)\n",
                        sampleFrames, sampleLongestMs, sampleMovedPx, static_cast<int>(state));
                    std::fflush(stdout);
                } else if (sampleLongestMs > kHitchMs) {
                    platform::logf(platform::LogRender, "[frame] %d frame(s)/s, longest frame %.0f ms (state=%d)\n", sampleFrames,
                        sampleLongestMs, static_cast<int>(state));
                    std::fflush(stdout);
                }
                sampleFrames = 0;
                sampleLongestMs = 0.0;
                sampleMovedPx = 0.0;
            }
        }
        // Diagnostic (CPSEKAI_MP_TRACE=1): "the frame loop is still turning"
        // stamp for a window that goes quiet in a room. Two reasons it matters:
        // a [party] line that just stops is otherwise indistinguishable from a
        // crashed process, and gBlock->seats[slot].alive covers every *other*
        // member's view of us - the loop exiting while alive still reads 1 is
        // exactly the "连不上" shape (the room keeps waiting for a window that
        // is not there any more).
        if (platform::traceEnabled() && party.active()) {
            static double alivePrintAtSec = -1.0;
            const double qpcSec = platform::PartyLink::counterToSeconds(
                platform::PartyLink::nowCounter());
            if (alivePrintAtSec < 0.0 || qpcSec - alivePrintAtSec >= 1.0) {
                alivePrintAtSec = qpcSec;
                platform::logf(platform::LogPlay, "[alive] seat %d %s qpc=%.3f frame %.1f ms uiClock=%.3f loop=run\n", party.slot(),
                    party.isHost() ? "host" : "member", qpcSec, lastFrameDeltaSec * 1000.0, uiClock);
                std::fflush(stdout);
            }
        }

        if (beginSessionClockPending) {
            beginSessionClockPending = false;
            beginSessionClock();
        }

        // 多人游玩: heartbeat first (it is the only thing that tells the other
        // windows this one is still alive), then settle this frame's clock. The
        // host publishes its clock with the QPC it was read on; the members
        // steer onto it (see resolveSongClock).
        party.update();
        if (state == AppState::Play && session.active) {
            // The host's window was closed mid-live: its clock stops being
            // published, and following a frozen sample would freeze this window
            // for the rest of the song. Fall back to our own clock instead (the
            // room's host role moves on by itself, see PartyLink::update).
            if (mpFollowing && !party.hostAlive()) {
                mpFollowing = false;
                mpClockSynced = false;
                platform::logf(platform::LogParty, "[party] host gone: running on the local clock\n");
                std::fflush(stdout);
            }
            const bool hostHeld = mpFollowing && party.read().paused;
            if (hostHeld != mpHostPaused) {
                // The host owns the chart clock, so a pause there has to stop
                // this window's picture too - otherwise the notes keep sliding
                // past while the music is silent.
                platform::logf(platform::LogParty, "[party] host %s\n", hostHeld ? "paused: picture frozen" : "resumed");
                std::fflush(stdout);
            }
            mpHostPaused = hostHeld;
            resolveSongClock();
            if (party.active() && party.isHost()) {
                party.publishHostClock(frameSongTime);
            }
            // Diagnostic (CPSEKAI_MP_TRACE=1): one line per second carrying the
            // shared QPC next to this window's chart time, so two logs can be
            // diffed for how far the clocks actually drifted apart.
            if (platform::traceEnabled()) {
                static double traceAtSec = -1.0;
                const double qpcSec = platform::PartyLink::counterToSeconds(
                    platform::PartyLink::nowCounter());
                if (traceAtSec < 0.0 || qpcSec - traceAtSec >= 1.0) {
                    traceAtSec = qpcSec;
                    // The other seats' live numbers ride along: the scoreboard
                    // is a shared-memory read, so this proves the whole chain
                    // (write -> other process -> read) and not just the clock.
                    std::string peers;
                    for (const platform::PartyPlayer& player : party.players()) {
                        if (player.slot == party.slot()) {
                            continue;
                        }
                        peers += " " + player.name + "=" + std::to_string(
                            static_cast<long long>(player.score)) + "/" + std::to_string(player.combo);
                    }
                    platform::logf(platform::LogPlay, "[sync] qpc=%.6f t=%.6f offset=%+.6f %s%s%s\n", qpcSec, frameSongTime,
                        mpClockOffset, mpFollowing ? "follow" : "host", mpHostPaused ? " PAUSED" : "",
                        peers.c_str());
                    std::fflush(stdout);
                }
            }
        }

        auto saveScreenshot = [&]() {
        if (screenshotPath.empty()) {
            return;
        }
        // The real framebuffer, not the logical render size: in the fixed
        // render mode the picture is presented letterboxed and reading only
        // `windowW x windowH` would grab a corner of it.
        const int shotW = winPixelW;
        const int shotH = winPixelH;
        std::vector<unsigned char> pixels(static_cast<size_t>(shotW) * static_cast<size_t>(shotH) * 4);
        glPixelStorei(GL_PACK_ALIGNMENT, 1);
        glReadPixels(0, 0, shotW, shotH, GL_RGBA, GL_UNSIGNED_BYTE, pixels.data());
        // Flip vertically (GL origin is bottom-left).
        const int rowBytes = shotW * 4;
        std::vector<unsigned char> flipped(pixels.size());
        for (int y = 0; y < shotH; ++y) {
            std::memcpy(flipped.data() + static_cast<size_t>(y) * rowBytes,
                pixels.data() + static_cast<size_t>(shotH - 1 - y) * rowBytes,
                static_cast<size_t>(rowBytes));
        }
        stbi_write_png(screenshotPath.c_str(), shotW, shotH, 4, flipped.data(), rowBytes);
        // Which MV frame a --screenshot run was actually showing, and whether
        // the decoder had caught up - the pair a stale / black video frame has
        // to be diagnosed from (the picture alone cannot tell a black MV frame
        // from a black *empty* one).
        std::printf("[mv] shot frame=%d lag=%d\n", mvShownFrame, mvFrameLag);
        std::printf("screenshot saved: %s\n", screenshotPath.c_str());
        std::fflush(stdout);
    };

    // Fixed render mode: the window is bigger than the picture, so a pointer
    // position in window pixels has to be mapped into the render size before
    // anything looks at it. Rewriting the event in place means the game's
    // handlers, the ImGui backend and the touch paths all keep working in one
    // coordinate space (`windowW x windowH`) without a single call-site change.
    auto mapPointerEvent = [&](SDL_Event& e) {
        if (!renderer.offscreen()) {
            return;
        }
        const float scale = renderer.outputScale();
        if (scale <= 0.0f) {
            return;
        }
        int ox = 0;
        int oy = 0;
        int ow = 0;
        int oh = 0;
        renderer.outputRect(ox, oy, ow, oh);
        auto cx = [&](float x) { return (x - static_cast<float>(ox)) / scale; };
        auto cy = [&](float y) { return (y - static_cast<float>(oy)) / scale; };
        switch (e.type) {
            case SDL_MOUSEMOTION:
                e.motion.x = static_cast<int>(cx(static_cast<float>(e.motion.x)));
                e.motion.y = static_cast<int>(cy(static_cast<float>(e.motion.y)));
                break;
            case SDL_MOUSEBUTTONDOWN:
            case SDL_MOUSEBUTTONUP:
                e.button.x = static_cast<int>(cx(static_cast<float>(e.button.x)));
                e.button.y = static_cast<int>(cy(static_cast<float>(e.button.y)));
                break;
            default:
                break;
        }
    };

    // Window pixels -> the game's coordinate space, for the places that poll
    // SDL directly instead of reading an event.
    auto toGamePoint = [&](int& x, int& y) {
        if (!renderer.offscreen()) {
            return;
        }
        const float scale = renderer.outputScale();
        if (scale <= 0.0f) {
            return;
        }
        int ox = 0;
        int oy = 0;
        int ow = 0;
        int oh = 0;
        renderer.outputRect(ox, oy, ow, oh);
        x = static_cast<int>((static_cast<float>(x) - static_cast<float>(ox)) / scale);
        y = static_cast<int>((static_cast<float>(y) - static_cast<float>(oy)) / scale);
    };

    bool escapePressed = false;
    bool rescanRequested = false; // F5 in the song list: re-read charts/
    // Ctrl+O（文件 > 打开谱面…）。事件循环里只记一笔，真正弹选文件框放在帧内、
    // 跟菜单那条命令同一个地方 —— 那个框是模态的，不能在事件泵里挂住。
    bool openChartRequested = false;
    // 媒体键的上一首 / 下一首 / 确定。事件循环里只记下来，等帧内 pulse() 可用时再发
    // —— pulse 定义在事件循环**后面**，跟手柄那条路共用同一个出口（见下面的 D-pad）。
    bool mediaNextRequested = false;
    bool mediaPrevRequested = false;
    bool mediaConfirmRequested = false;
            // Debug click injection (CPSEKAI_FAKE_CLICK=x,y), in ImGui's own
            // coordinate space. Feeding SDL events would not work in a headless
            // session: the window is 0x0, so mapPointerEvent rewrites the coords.
            // Statics: this sits in the frame loop.
            static const std::pair<int, int> fakeClick = [] {
                std::pair<int, int> out{-1, -1};
                if (const char* fake = std::getenv("CPSEKAI_FAKE_CLICK"); fake != nullptr) {
                    std::sscanf(fake, "%d,%d", &out.first, &out.second);
                }
                return out;
            }();
            static int fakeClickStage = 0;
            if (fakeClick.first >= 0 && fakeClickStage < 3 && uiClock > 3.0) {
                ImGuiIO& io = ImGui::GetIO();
                if (fakeClickStage == 0) {
                    io.AddMousePosEvent(static_cast<float>(fakeClick.first),
                        static_cast<float>(fakeClick.second));
                    io.AddMouseButtonEvent(0, true);
                    platform::logf(platform::LogSystem, "[debug] fake click down at %d,%d\n", fakeClick.first, fakeClick.second);
                    std::fflush(stdout);
                } else if (fakeClickStage == 1) {
                    io.AddMouseButtonEvent(0, false);
                    platform::logf(platform::LogSystem, "[debug] fake click up\n");
                    std::fflush(stdout);
                }
                ++fakeClickStage;
            }
            while (SDL_PollEvent(&event) != 0) {
                // 窗口被要求关闭：窗口过程拦下 WM_CLOSE 之后塞进来的自定义事件
                // （见窗口过程那段 —— 直接让 SDL 处理的话窗口当场就销毁了）。
                if (closeRequestEventType != 0 && event.type == closeRequestEventType) {
                    requestWindowClose();
                    continue;
                }
                mapPointerEvent(event);
            // Raw touch trajectory (设置 > 判定 > 触摸轨迹日志): recorded before
            // the state / playfield gates below, so a gesture that the game ends
            // up ignoring still shows up in the log.
            if (event.type == SDL_FINGERDOWN) {
                trajRaw("down", event.tfinger.fingerId, event.tfinger.x, event.tfinger.y,
                    event.tfinger.timestamp);
            } else if (event.type == SDL_FINGERMOTION) {
                trajRaw("move", event.tfinger.fingerId, event.tfinger.x, event.tfinger.y,
                    event.tfinger.timestamp);
            } else if (event.type == SDL_FINGERUP) {
                trajRaw("up", event.tfinger.fingerId, event.tfinger.x, event.tfinger.y,
                    event.tfinger.timestamp);
            }
            ImGui_ImplSDL2_ProcessEvent(&event);
            switch (event.type) {
                case SDL_QUIT:
                    running = false;
                    break;
                case SDL_CONTROLLERDEVICEADDED:
                    // Hot-plug: opening the first game controller. The joystick
                    // index SDL hands us here is a *device* index, which is what
                    // SDL_GameControllerOpen wants (the instance id comes with
                    // the removal event below).
                    openPad();
                    break;
                case SDL_CONTROLLERDEVICEREMOVED: {
                    if (pad != nullptr) {
                        SDL_Joystick* js = SDL_GameControllerGetJoystick(pad);
                        if (js != nullptr && SDL_JoystickInstanceID(js) == event.cdevice.which) {
                            platform::logf(platform::LogInput, "[pad] %s disconnected\n", SDL_GameControllerName(pad));
                            std::fflush(stdout);
                            SDL_GameControllerClose(pad);
                            pad = nullptr;
                            for (int i = 0; i < 4; ++i) {
                                padDirHeld[i] = false;
                            }
                            padPrevA = padPrevB = padPrevY = padPrevStart = padPrevBack = false;
                            openPad(); // another pad may still be around
                        }
                    }
                    break;
                }
                case SDL_WINDOWEVENT:
                    if (event.window.event == SDL_WINDOWEVENT_CLOSE) {
                        // Windows 上这条路一般走不到了（窗口过程把 WM_CLOSE 吞掉、改发
                        // 自定义事件，见那边），留着是给"SDL 自己发的 CLOSE"和别的平台兜底。
                        requestWindowClose();
                    } else if (event.window.event == SDL_WINDOWEVENT_SIZE_CHANGED) {
                        // The real window changed; the render size only follows
                        // it when the render mode is "window sized".
                        // The payload is in DPI scaled points, and SDL also sends
                        // this event when only the DPI changed (dragging the
                        // window to a monitor with another scale factor, or
                        // changing the display scaling while the game runs): then
                        // the point size stays and the *pixel* size moves. Query
                        // both instead of trusting the payload for either.
                        int pointsW = 0;
                        int pointsH = 0;
                        SDL_GetWindowSize(window, &pointsW, &pointsH);
                        SDL_GL_GetDrawableSize(window, &winPixelW, &winPixelH);
                        renderer.resize(winPixelW, winPixelH);
                        renderer.setCanvasSize(pointsW, pointsH);
                        applyRenderMode();
                    } else if (event.window.event == SDL_WINDOWEVENT_FOCUS_LOST
                        || event.window.event == SDL_WINDOWEVENT_LEAVE) {
                        // A mouse button released outside the window would
                        // otherwise stay "held" forever (fingers get their
                        // own up event, the mouse may not).
                        endPointer(pointerIdForButton(SDL_BUTTON_LEFT));
                        endPointer(pointerIdForButton(SDL_BUTTON_RIGHT));
                        // 进度条拖动同理：失焦后那个"抬起"可能再也收不到，
                        // 不清掉的话下一次移动/抬起会拿旧目标位置跳一次。
                        scrubActive = false;
                        // Auto-pause when the window loses keyboard focus while
                        // playing (LEAVE only fires for mouse leave, so gate on
                        // the focus event itself). During the opening lead-in
                        // (songTime < 0) a pause dialog could never be resumed
                        // properly - just go back to the song list with the
                        // sound off instead.
                        // 多人游玩: never auto-pause. Several windows sit on one
                        // screen, so every one of them is unfocused almost all
                        // of the time and the live would never get going. This
                        // covers a window that found a room on the machine even
                        // if it never joined it (`roomOpen`): the room is on,
                        // so focus means nothing here.
                        if (event.window.event == SDL_WINDOWEVENT_FOCUS_LOST && state == AppState::Play
                            && !paused && !pauseDialogOpen && screenshotPath.empty()
                            && userSettings.autoPauseOnBlur && !partyUsable()) {
                            const double currentSongTime =
                                songClock();
                            if (currentSongTime < 0.0) {
                                audio.stopMusic();
                                audio.setHoldLoop(false, false, 0.0f);
                                touches.clear();
                                std::fill(std::begin(keyHeld), std::end(keyHeld), false);
                                lanePress.fill(0.0f);
                                paused = false;
                                session.active = false;
                                lastSeenJudgeTime = -100.0f;
                                hudState = game::HudState{};
                                state = AppState::Select;
                                systemMedia.setTaskbarProgress(-1.0, false);
                            } else {
                                paused = true;
                                pauseDialogOpen = true;
                                // Same as ESC: freeze the music clock, otherwise
                                // the song keeps running behind the dialog.
                                audio.pause();
                            }
                        }
                    }
                    break;
                case SDL_DROPFILE: {
                    // 把 .sus 拖进窗口直接开打 —— 不用先扔进 charts/ 再按 F5。
                    // SDL 给的是 UTF-8 路径，readFile / stb 那条路本来就是 UTF-8。
                    const std::string dropped =
                        event.drop.file != nullptr ? std::string(event.drop.file) : std::string();
                    SDL_free(event.drop.file); // SDL 分配的，必须还回去
                    const auto endsWithSus = [](const std::string& s) {
                        if (s.size() < 4) {
                            return false;
                        }
                        const char* t = s.c_str() + s.size() - 4;
                        return t[0] == '.' && (t[1] == 's' || t[1] == 'S')
                            && (t[2] == 'u' || t[2] == 'U') && (t[3] == 's' || t[3] == 'S');
                    };
                    if (!endsWithSus(dropped) && !platform::sonolus::isChartPath(dropped)
                        && !platform::sonolus::isJsonPath(dropped)) {
                        platform::logf(platform::LogInput, "[drop] ignored (not a .sus / sonolus chart): %s\n",
                            dropped.c_str());
                        std::fflush(stdout);
                    } else if (state != AppState::Select) {
                        platform::logf(platform::LogInput, "[drop] ignored (only the song list takes a drop): %s\n",
                            dropped.c_str());
                        std::fflush(stdout);
                    } else {
                        startDroppedChart(dropped, "drop");
                    }
                    break;
                }
                case SDL_KEYDOWN: {
                    // CPSEKAI_KEY_LOG=1: 每一笔按键都打一行（sym / scancode / 修饰键）。
                    // 对标 CPSEKAI_MSG_LOG —— 收到"某个键没反应"的报告时，先用它确认这
                    // 一笔到底有没有变成 SDL_KEYDOWN、变成的是哪个 keysym：2026-10-06
                    // 就是靠它看出媒体键走进来的是 SDLK_UNKNOWN（winsend 的 lParam 是 0，
                    // SDL 拿不到扫描码）。
                    if (std::getenv("CPSEKAI_KEY_LOG") != nullptr) {
                        platform::logf(platform::LogInput, "[key] sym=0x%X (%s) scancode=%d mod=0x%X repeat=%d\n",
                            static_cast<unsigned>(event.key.keysym.sym),
                            SDL_GetKeyName(event.key.keysym.sym),
                            static_cast<int>(event.key.keysym.scancode),
                            static_cast<unsigned>(event.key.keysym.mod), event.key.repeat);
                        std::fflush(stdout);
                    }
                    if (event.key.repeat != 0) {
                        break;
                    }
                    // 设置 → 演奏 → 按键映射 在等新键位：这一下只用来绑定 —— 新键要是
                    // 已经被别的 lane 占了就直接跟它对调（不用先清空），ESC 取消，
                    // 之后一律 break 掉：改键位时不该顺手打出一个 note。
                    // 同一张卡片的「Flick 键」共用这个等待状态（rebindFlickKey）：
                    // Flick 键不能和轨道键重复，重复了就继续等，ESC 取消。
                    if (rebindLane >= 0 || rebindFlickKey) {
                        const SDL_Keycode picked = event.key.keysym.sym;
                        if (picked == SDLK_ESCAPE) {
                            rebindLane = -1;
                            rebindFlickKey = false;
                            break;
                        }
                        if (rebindFlickKey) {
                            // 空格在演奏里是暂停，不能拿来做 Flick（会跟暂停抢）。
                            if (isLaneKeycode(picked) || picked == SDLK_SPACE) {
                                platform::logf(platform::LogInput,
                                    "[keys] flick key %s is reserved; pick another (ESC cancels)\n",
                                    SDL_GetKeyName(picked));
                                std::fflush(stdout);
                                break;
                            }
                            userSettings.flickKey = static_cast<int>(picked);
                            persistUserData();
                            platform::logf(platform::LogInput, "[keys] flick -> %s\n",
                                SDL_GetKeyName(picked));
                            std::fflush(stdout);
                            rebindFlickKey = false;
                            break;
                        }
                        for (int i = 0; i < 12; ++i) {
                            if (i != rebindLane && laneKeys[i] == picked) {
                                laneKeys[i] = laneKeys[rebindLane];
                                break;
                            }
                        }
                        laneKeys[rebindLane] = picked;
                        // 同一个键不能既是轨又是 Flick：绑轨时把 Flick 清掉，
                        // 否则演奏里它会先被 Flick 那条路吃掉。
                        if (userSettings.flickKey == static_cast<int>(picked)) {
                            userSettings.flickKey = 0;
                            platform::logf(platform::LogInput,
                                "[keys] flick key taken over by lane %d\n", rebindLane + 1);
                        }
                        userSettings.laneKeys.assign(12, 0);
                        for (int i = 0; i < 12; ++i) {
                            userSettings.laneKeys[static_cast<size_t>(i)] =
                                static_cast<int>(laneKeys[i]);
                        }
                        persistUserData();
                        platform::logf(platform::LogInput, "[keys] lane %d -> %s\n", rebindLane + 1,
                            SDL_GetKeyName(picked));
                        std::fflush(stdout);
                        rebindLane = -1;
                        break;
                    }
                    // 键盘上的媒体键（多媒体键盘 / 笔记本功能键）。
                    // SMTC 一直在往系统报曲目，这些键不响应的话这套汇报就是断的。
                    //   演奏中：播放/暂停 = 开/关暂停卡片；停止 = 回选曲（跟 ESC 同一条路）
                    //   选曲界面：播放 = 回车（确定当前曲目），上一首/下一首 = 上下方向键
                    // 参数用的是脉冲那条路（pulse 在下面），所以列表那套滚动 / 分组逻辑
                    // 一行都不用另写。放到改键位之后：改键位时这一下该被吃掉。
                    //
                    // SDL2 只给 AUDIONEXT / AUDIOPREV / AUDIOSTOP / AUDIOPLAY / AUDIOMUTE /
                    // MEDIASELECT —— **没有** AUDIOPAUSE 或 TOGGLEPLAYPAUSE（那是 SDL3 / WinRT
                    // 那套 API 的名字），键盘上的"播放/暂停"合键落到 AUDIOPLAY，所以这里
                    // 就按"切换"处理。AUDIOMUTE 没接：游戏里没有对应的可切换静音状态
                    // （最小化静音是另一回事），硬接会和系统静音打架。
                    switch (event.key.keysym.sym) {
                    case SDLK_AUDIOPLAY:
                        if (state == AppState::Play) {
                            if (pauseDialogOpen) {
                                // 跟暂停卡片上按「继续演出」是同一个动作（帧内会消费它）。
                                pauseDialogChoice = 2;
                            } else if (!paused) {
                                requestPause();
                            }
                        } else if (state == AppState::Select) {
                            mediaConfirmRequested = true;
                        }
                        break;
                    case SDLK_AUDIONEXT:
                        mediaNextRequested = true;
                        break;
                    case SDLK_AUDIOPREV:
                        mediaPrevRequested = true;
                        break;
                    case SDLK_AUDIOSTOP:
                        if (state == AppState::Play) {
                            // ESC 那条路：正常一局回选曲、--sus 起的直接退出。
                            escapePressed = true;
                        }
                        break;
                    default:
                        break;
                    }
                    // 中二节奏手台 / 空键 Flick：这一段必须排在下面的 F/H 热键
                    // **之前** —— 32 键固件的下排 F/H 就是手台的轨道键，不能同时
                    // 当全屏/设置热键。只在演奏中接管（暂停/菜单里不接管，所以那
                    // 时 F/H 仍然是原功能），并且放过 Ctrl 组合键（Ctrl+O）。
                    if (state == AppState::Play && !autoPlay && !paused
                        && (event.key.keysym.mod & KMOD_CTRL) == 0
                        && !ImGui::GetIO().WantTextInput) {
                        const double songTime = songTimeAtEvent(event.key.timestamp);
                        bool handled = false;
                        // kShowChuniPadUi：界面藏起来之后连行为也停掉，否则老存档
                        // 里开着的 chuniPad 会继续把 24 个键当轨、11 个 AIR 键当
                        // Flick，而玩家在设置里已经找不到关它的开关。
                        if (kShowChuniPadUi && userSettings.chuniPad) {
                            const int chuniLane = chuniLaneFromScancode(event.key.keysym.scancode);
                            if (chuniLane >= 0) {
                                if (std::getenv("CPSEKAI_KEY_LOG") != nullptr) {
                                    platform::logf(platform::LogInput,
                                        "[chuni] lane %d sc=%d t=%.3f\n", chuniLane + 1,
                                        static_cast<int>(event.key.keysym.scancode), songTime);
                                }
                                pressLane(chuniLane, songTime);
                                handled = true;
                            } else if (isChuniFlickScancode(event.key.keysym.scancode)) {
                                if (std::getenv("CPSEKAI_KEY_LOG") != nullptr) {
                                    platform::logf(platform::LogInput,
                                        "[chuni] flick sc=%d t=%.3f\n",
                                        static_cast<int>(event.key.keysym.scancode), songTime);
                                }
                                pressFlickKey(songTime);
                                handled = true;
                            }
                        }
                        // 「空键 Flick」：和手台模式独立，普通键盘绑一个空键也能用。
                        // 万一同一个键又被绑成了轨道键，轨道优先。
                        // 和那一行 UI 一样，2026-12-09 起跟着 kShowChuniPadUi 停用：
                        // 界面上已经看不到绑的是哪个键，让一个看不见的键在演奏里
                        // 触发 Flick 只会变成"我按了 X，谱面自己判了一个 Flick"。
                        if (!handled && kShowChuniPadUi && userSettings.flickKey != 0
                            && event.key.keysym.sym == static_cast<SDL_Keycode>(userSettings.flickKey)
                            && !isLaneKeycode(event.key.keysym.sym)) {
                            pressFlickKey(songTime);
                            handled = true;
                        }
                        if (handled) {
                            break;
                        }
                    }
                    // A focused ImGui text field (the song-search box) owns the
                    // keyboard: typing "f" used to toggle fullscreen in the
                    // middle of a search ("h" the debug panel). WantTextInput is
                    // the narrow check - WantCaptureKeyboard is always true
                    // here, because the HUD lives in an invisible fullscreen
                    // window.
                    const bool typingText = ImGui::GetIO().WantTextInput;
                    if (event.key.keysym.sym == SDLK_ESCAPE) {
                        escapePressed = true;
                    } else if (!typingText && event.key.keysym.sym == SDLK_f) {
                        // Ask the window instead of trusting a separate flag:
                        // the mode also changes from the settings card and, for
                        // the image splash, at the end of the boot sequence -
                        // which used to leave the first F press doing nothing
                        // when the game started in fullscreen.
                        fullscreen = (SDL_GetWindowFlags(window) & SDL_WINDOW_FULLSCREEN_DESKTOP) == 0;
                        SDL_SetWindowFullscreen(window, fullscreen ? SDL_WINDOW_FULLSCREEN_DESKTOP : 0);
                        if (!fullscreen) {
                            // Restore whatever chrome the current window mode uses.
                            SDL_SetWindowBordered(window, windowMode == 1 ? SDL_TRUE : SDL_FALSE);
                            SDL_SetWindowResizable(window, SDL_TRUE);
                        }
                    } else if (!typingText && event.key.keysym.sym == SDLK_h && !story::blocksInput()) {
                        if (!showDebug) {
                            // The settings card is a top-level window too; a
                            // singer drawer left open would sit above it and
                            // swallow every click. Close the right-hand
                            // drawers first.
                            game::debugOpenSingerPanel(false);
                            game::closeMenuDrawer();
                        }
                        showDebug = !showDebug;
                    } else if (event.key.keysym.sym == SDLK_o
                        && (event.key.keysym.mod & KMOD_CTRL) != 0) {
                        // Ctrl+O = 文件 > 打开谱面…（菜单项上那个 "	Ctrl+O" 只是提示：
                        // 这里没有加速键表，SDL 的泵不调 TranslateAccelerator）。
                        openChartRequested = true;
                    } else if (event.key.keysym.sym == SDLK_F5 && state == AppState::Select
                        && !story::blocksInput()) {
                        // The chart folder is scanned once at startup; this lets
                        // the player drop a new .sus in and pick it up without
                        // restarting (the empty-state hint promises F5).
                        rescanRequested = true;
                    } else if (state == AppState::Play && event.key.keysym.sym == SDLK_SPACE
                        && !countdownActive) {
                        // Space opens the pause dialog (same as the HUD button,
                        // previews included).
                        requestPause();
                    } else if (state == AppState::Play && !autoPlay && !paused) {
                        // 按事件时间戳回推判定时刻（见 songTimeAtEvent）：低帧率下
                        // 事件在队列里等的那一帧，本来会被算成"你按晚了"。
                        const double songTime = songTimeAtEvent(event.key.timestamp);
                        // 普通 12 键。手台 / 空键 Flick 在 F/H 热键之前就吃掉了
                        // （见上面那段），这里只处理剩下的键位。
                        for (int lane = 0; lane < 12; ++lane) {
                            if (event.key.keysym.sym == laneKeys[lane]) {
                                pressLane(lane, songTime);
                            }
                        }
                    }
                    break;
                }
                case SDL_KEYUP:
                    if (!autoPlay) {
                        for (int lane = 0; lane < 12; ++lane) {
                            if (event.key.keysym.sym == laneKeys[lane]) {
                                keyHeld[lane] = false;
                            }
                        }
                        if (kShowChuniPadUi && userSettings.chuniPad) {
                            const int chuniLane = chuniLaneFromScancode(event.key.keysym.scancode);
                            if (chuniLane >= 0) {
                                keyHeld[chuniLane] = false;
                            }
                        }
                    }
                    break;
                case SDL_FINGERDOWN: {
                    if (state != AppState::Play) {
                        // 长按 = 右键（见 longPress）：这里只记起点和时间，够点长按
                        // 阈值时在主循环里注入一次右键。
                        longPress.active = true;
                        longPress.x = event.tfinger.x * static_cast<float>(windowW);
                        longPress.y = event.tfinger.y * static_cast<float>(windowH);
                        longPress.startMs = SDL_GetTicks();
                        // Drag-to-scroll bookkeeping (see uiTouchScrollPx): the
                        // gesture starts here and only the first finger counts -
                        // a second contact is a stray one on a settings card.
                        uiTouchScrollFingerDown = true;
                        uiTouchScrollAxisPicked = false;
                        uiTouchScrollVertical = false;
                        uiTouchScrollId = event.tfinger.fingerId;
                        uiTouchScrollLastY = event.tfinger.y * static_cast<float>(windowH);
                        uiTouchScrollFromX = event.tfinger.x * static_cast<float>(windowW);
                        uiTouchScrollFromY = uiTouchScrollLastY;
                        uiTouchScrollPx = 0.0f;
                    }
                    if (state == AppState::Result) {
                        // Touch contacts only produce SDL_FINGER* events (their
                        // synthetic mouse events carry SDL_TOUCH_MOUSEID and are
                        // filtered out in the mouse path), so the button has to
                        // be tested here as well.
                        if (tapEffect.loaded()) {
                            tapEffect.press(event.tfinger.x * static_cast<float>(windowW),
                                event.tfinger.y * static_cast<float>(windowH));
                        }
                        const int fx = static_cast<int>(event.tfinger.x * static_cast<float>(windowW));
                        const int fy = static_cast<int>(event.tfinger.y * static_cast<float>(windowH));
                        if (game::resultContinueHitTest(windowW, windowH, fx, fy, userSettings.uiScale)) {
                            resultContinueRequested = true;
                        }
                        break;
                    }
                    // Tap feedback on the non-play screens (select, settings).
                    if (state != AppState::Play && tapEffect.loaded()) {
                        tapEffect.press(
                            event.tfinger.x * static_cast<float>(windowW),
                            event.tfinger.y * static_cast<float>(windowH));
                        break;
                    }
                    // 顶部进度条拖动（seek）：和暂停按钮一样，在暂停/自动播放
                    // 的守卫之前处理。
                    if (hudSeekPress(static_cast<int>(event.tfinger.x * static_cast<float>(windowW)),
                            static_cast<int>(event.tfinger.y * static_cast<float>(windowH)))) {
                        break;
                    }
                    // HUD pause button (not lane input): handled before the
                    // paused / autoplay guards, exactly like the mouse path.
                    if (hudPausePress(static_cast<int>(event.tfinger.x * static_cast<float>(windowW)),
                            static_cast<int>(event.tfinger.y * static_cast<float>(windowH)))) {
                        break;
                    }
                    if (paused || state != AppState::Play) {
                        break;
                    }
                    // Opening-card skip button: the mouse path hit-tests it, but
                    // a touch contact only produces SDL_FINGER* events (its
                    // synthetic mouse events carry SDL_TOUCH_MOUSEID and are
                    // filtered out), so on a touchscreen the button was dead.
                    // Same conditions as the mouse path - it works during an
                    // autoplay preview too.
                    {
                        const int fx = static_cast<int>(event.tfinger.x * static_cast<float>(windowW));
                        const int fy = static_cast<int>(event.tfinger.y * static_cast<float>(windowH));
                        const double currentSongTime =
                            songClock();
                        if (!ImGui::GetIO().WantCaptureMouse
                            && currentSongTime + leadInSec < static_cast<double>(game::kHudIntroDurationSec)
                            && game::introSkipHitTest(windowW, windowH, fx, fy)) {
                            skipIntro();
                            break;
                        }
                    }
                    if (autoPlay) {
                        break;
                    }
                    beginPointer(event.tfinger.fingerId,
                        static_cast<int>(event.tfinger.x * static_cast<float>(windowW)),
                        static_cast<int>(event.tfinger.y * static_cast<float>(windowH)), true,
                        event.tfinger.timestamp);
                    break;
                }
                case SDL_FINGERMOTION: {
                    if (scrubActive) {
                        hudSeekMove(static_cast<int>(event.tfinger.x * static_cast<float>(windowW)));
                        break;
                    }
                    tapEffect.moveHold(event.tfinger.x * static_cast<float>(windowW),
                        event.tfinger.y * static_cast<float>(windowH));
                    if (longPress.active) {
                        const float dx = event.tfinger.x * static_cast<float>(windowW) - longPress.x;
                        const float dy = event.tfinger.y * static_cast<float>(windowH) - longPress.y;
                        if (dx * dx + dy * dy > kLongPressSlopPx * kLongPressSlopPx) {
                            longPress.active = false; // 这是滑动，不是长按
                        }
                    }
                    if (uiTouchScrollFingerDown && event.tfinger.fingerId == uiTouchScrollId) {
                        const float x = event.tfinger.x * static_cast<float>(windowW);
                        const float y = event.tfinger.y * static_cast<float>(windowH);
                        // Which way the gesture went is decided once, past a
                        // small slop, and then kept for the rest of it: a
                        // vertical swipe scrolls the page even if it started on
                        // a slider's track (that track only follows x, so
                        // nothing else moves), and a horizontal one is left to
                        // whatever widget is under the finger.
                        if (!uiTouchScrollAxisPicked) {
                            const float dx = x - uiTouchScrollFromX;
                            const float dy = y - uiTouchScrollFromY;
                            const float slop = 12.0f * std::max(1.0f, ui::scale());
                            if (std::fabs(dx) > slop || std::fabs(dy) > slop) {
                                uiTouchScrollAxisPicked = true;
                                uiTouchScrollVertical = std::fabs(dy) > std::fabs(dx);
                            }
                        }
                        if (uiTouchScrollVertical) {
                            uiTouchScrollPx += y - uiTouchScrollLastY;
                        }
                        uiTouchScrollLastY = y;
                    }
                    if (autoPlay || paused || state != AppState::Play) {
                        break;
                    }
                    movePointer(event.tfinger.fingerId,
                        static_cast<int>(event.tfinger.x * static_cast<float>(windowW)),
                        static_cast<int>(event.tfinger.y * static_cast<float>(windowH)),
                        event.tfinger.timestamp);
                    break;
                }
                case SDL_FINGERUP: {
                    longPress.active = false;
                    tapEffect.release();
                    if (hudSeekRelease()) {
                        break; // 这次抬起属于进度条，不是 lane 输入
                    }
                    if (event.tfinger.fingerId == uiTouchScrollId) {
                        // Only the finger state goes; whatever was banked stays
                        // for the card to apply this frame. A quick flick hands
                        // SDL its down/move/up as one batch, and clearing the
                        // travel here would throw the whole gesture away.
                        uiTouchScrollFingerDown = false;
                    }
                    // Last chance flick: judge the lift-off from the fastest
                    // swipe speed seen during the gesture - short, fast flicks
                    // on touch panels often end before the mid-move check
                    // fires (and the last move can already be a slow one).
                    if (state == AppState::Play && !autoPlay && !paused) {
                        const float heightScale = static_cast<float>(windowH) / 1080.0f;
                        for (TouchTrack& track : touches) {
                            if (track.fingerId != event.tfinger.fingerId) {
                                continue;
                            }
                            // Fold in whatever was banked for the millisecond in
                            // progress: a short flick can end before that batch
                            // is processed, and those are exactly the pixels the
                            // gesture was made of.
                            const float upDelta = -track.pendingDy;
                            const float sideDelta = track.pendingDx;
                            if (upDelta != 0.0f) {
                                track.travelUp = (upDelta >= 0.0f) == (track.travelUp >= 0.0f)
                                    ? track.travelUp + upDelta
                                    : upDelta;
                            }
                            if (sideDelta != 0.0f) {
                                track.travelSide = (sideDelta >= 0.0f) == (track.travelSide >= 0.0f)
                                    ? track.travelSide + sideDelta
                                    : sideDelta;
                            }
                            track.pendingDx = 0.0f;
                            track.pendingDy = 0.0f;
                            const game::FlickDir dir = flickDirFrom(track.peakUp, track.peakSide, track.travelUp,
                                track.travelSide, track.isTouch, heightScale);
                            if (dir != game::FlickNone) {
                                const double songTime =
                                    songClock();
                                const game::Judge result = flickJudge(track, songTime, dir,
                                    track.peakSide, track.peakUp);
                                logFlickOutcome(track, songTime, dir, result, "fire/up");
                                if (result != game::Judge::None) {
                                    playHitSe(audio, judgement, seVolume);
                                }
                            } else if (gFlickLog.enabled) {
                                // The lift-off safety net also found nothing -
                                // this is the case a "touch flick feels dead"
                                // report turns out to be, so keep the numbers.
                                const double songTime = songClock();
                                logFlickOutcome(track, songTime, game::FlickNone, game::Judge::None, "up/no-dir");
                            }
                        }
                    }
                    endPointer(event.tfinger.fingerId);
                    break;
                }
                // ------------------------------------------------------
                // Mouse: same as a finger, but the press is ignored when
                // ImGui owns the pointer (settings card, pause dialog) or
                // when it lands on the HUD pause button.
                // ------------------------------------------------------
                case SDL_MOUSEBUTTONDOWN: {
                    // Diagnostic (CPSEKAI_UI_TRACE=1): proves a posted click
                    // arrived at all - invaluable when driving the UI headless,
                    // where a swallowed event and a mis-measured hit box look
                    // exactly the same from the outside.
                    if (std::getenv("CPSEKAI_UI_TRACE") != nullptr) {
                        platform::logf(platform::LogRender, "[ui] mouse down at %d,%d (button %d)\n", event.button.x,
                            event.button.y, event.button.button);
                        std::fflush(stdout);
                    }
                    // Synthetic event from a touch (hint above): the finger
                    // path already handled it, do not double-process. Some
                    // touch stacks only ever deliver this synthetic mouse
                    // event though, so the HUD buttons are still honoured here
                    // (setting the same request twice is harmless).
                    if (event.button.which == SDL_TOUCH_MOUSEID) {
                        hudPausePress(event.button.x, event.button.y);
                        break;
                    }
                    if (event.button.button != SDL_BUTTON_LEFT && event.button.button != SDL_BUTTON_RIGHT) {
                        break;
                    }
                    if (state == AppState::Result) {
                        // 继续 button: hit-tested here (not by ImGui) so touch
                        // and mouse share one path. No lane input afterwards.
                        if (event.button.button == SDL_BUTTON_LEFT && !ImGui::GetIO().WantCaptureMouse
                            && game::resultContinueHitTest(windowW, windowH, event.button.x,
                                   event.button.y, userSettings.uiScale)) {
                            resultContinueRequested = true;
                        }
                        break;
                    }
                    // Tap feedback everywhere except the play state: there the
                    // press is a note hit and the judgement input must stay
                    // untouched. Note there is deliberately NO
                    // WantCaptureMouse check here - the song select screen is
                    // one fullscreen ImGui window, so that flag is always set
                    // and would swallow every click. The effect is purely
                    // cosmetic, so it fires on buttons and sliders too (pjsk
                    // does the same).
                    if (state != AppState::Play && tapEffect.loaded()) {
                        tapEffect.press(static_cast<float>(event.button.x),
                            static_cast<float>(event.button.y));
                    }
                    // Opening-card skip button (top-right): jump the
                    // lead-in straight to chart time 0 and start the music
                    // now. Works in autoplay previews too.
                    if (state == AppState::Play && !paused && !ImGui::GetIO().WantCaptureMouse) {
                        const double currentSongTime =
                            songClock();
                        if (currentSongTime + leadInSec < static_cast<double>(game::kHudIntroDurationSec)
                            && game::introSkipHitTest(windowW, windowH, event.button.x, event.button.y)) {
                            skipIntro();
                            break;
                        }
                    }
                    // 顶部进度条拖动（seek）：吃掉这次按下，绝不落到 lane 上。
                    if (event.button.button == SDL_BUTTON_LEFT
                        && hudSeekPress(event.button.x, event.button.y)) {
                        break;
                    }
                    // HUD pause button (see hudPausePress): checked before the
                    // "no input while paused / autoplaying" guards so the
                    // button behaves the same in a preview as in a real run.
                    if (hudPausePress(event.button.x, event.button.y)) {
                        break;
                    }
                    if (autoPlay || paused || state != AppState::Play) {
                        break;
                    }
                    if (ImGui::GetIO().WantCaptureMouse) {
                        break;
                    }
                    beginPointer(pointerIdForButton(event.button.button), event.button.x, event.button.y, false,
                        event.button.timestamp);
                    break;
                }
                case SDL_MOUSEMOTION: {
                    if (event.motion.which == SDL_TOUCH_MOUSEID) {
                        break; // touch drag is handled by the finger path
                    }
                    // 进度条拖动期间，指针的每一次移动都是 seek，不是 lane 输入。
                    if (scrubActive) {
                        if ((event.motion.state & SDL_BUTTON_LMASK) != 0) {
                            hudSeekMove(event.motion.x);
                        } else {
                            hudSeekRelease(); // 抬起丢了（窗口外 / 失焦）
                        }
                        break;
                    }
                    if (state != AppState::Play && tapEffect.loaded()) {
                        // Held-press ripple follows the pointer; in Play a drag is
                        // note input and must stay untouched.
                        if ((event.motion.state & SDL_BUTTON_LMASK) != 0) {
                            tapEffect.moveHold(static_cast<float>(event.motion.x),
                                static_cast<float>(event.motion.y));
                        }
                    }
                    if (autoPlay || paused || state != AppState::Play) {
                        break;
                    }
                    if ((event.motion.state & SDL_BUTTON_LMASK) != 0) {
                        movePointer(pointerIdForButton(SDL_BUTTON_LEFT), event.motion.x, event.motion.y,
                            event.motion.timestamp);
                    }
                    if ((event.motion.state & SDL_BUTTON_RMASK) != 0) {
                        movePointer(pointerIdForButton(SDL_BUTTON_RIGHT), event.motion.x, event.motion.y,
                            event.motion.timestamp);
                    }
                    break;
                }
                case SDL_MOUSEBUTTONUP: {
                    if (event.button.which == SDL_TOUCH_MOUSEID) {
                        break; // touch release is handled by the finger path
                    }
                    if (event.button.button == SDL_BUTTON_LEFT && hudSeekRelease()) {
                        break;
                    }
                    tapEffect.release();
                    if (event.button.button != SDL_BUTTON_LEFT && event.button.button != SDL_BUTTON_RIGHT) {
                        break;
                    }
                    endPointer(pointerIdForButton(event.button.button));
                    break;
                }
                default:
                    break;
            }
        }

        // 长按到点了：往 ImGui 的输入队列里注入一次右键点击。放在事件循环之后是因为
        // ImGui 要等到下一帧 NewFrame 才消费这些事件 —— 弹出来的菜单正好落在手指位置。
        // 设置卡片打开时不触发：那里全是按钮和滑杆，而长按的收尾（松手）本身就是一次
        // 合成左键点击，很容易顺手把某个开关拨了。
        if (longPress.active && !showDebug && SDL_GetTicks() - longPress.startMs >= kLongPressMs) {
            longPress.active = false;
            ImGuiIO& longPressIo = ImGui::GetIO();
            longPressIo.AddMousePosEvent(longPress.x, longPress.y);
            longPressIo.AddMouseButtonEvent(ImGuiMouseButton_Right, true);
            longPressIo.AddMouseButtonEvent(ImGuiMouseButton_Right, false);
        }

        // 窗口最小化静音 (设置 > 系统). Engine-wide, so one flag covers the
        // chart track, the select preview, the result BGM and the SE pool -
        // "minimised means quiet" has to hold on the list too, where a live is
        // not even running.
        //
        // Polled every frame rather than driven off SDL_WINDOWEVENT_MINIMIZED:
        // that way ticking the box *while* the window is already minimised
        // takes effect immediately, and so does unticking it, without having to
        // replay an event that has already gone by.
        {
            const bool minimized = (SDL_GetWindowFlags(window) & SDL_WINDOW_MINIMIZED) != 0;
            const bool wantMute = userSettings.muteWhenMinimized && minimized;
            if (wantMute != audio.muted()) {
                audio.setMuted(wantMute);
            }
        }

        // 窗口标题（用户名 / 演奏中的曲目）。每帧一次：曲子一换就得跟着换，而这个
        // 函数一看见标题没变就直接返回，所以是几纳秒的事。
        syncWindowTitle();

        // ------------------------------------------------------------------
        // 防屏保 / 防休眠。
        //
        // 只要游戏窗口还在（没最小化）就别让 Windows 关屏、睡眠、跳屏保：AUTO 挂着
        // 热身、或者在选曲界面磨蹭十分钟，黑屏下来这一局就废了。这是音游最容易被骂
        // 的小事，而 SetThreadExecutionState 是 Win2000 就有的 API，不需要运行时加载。
        //
        // 不看焦点：多人游玩和副屏常驻的时候窗口常常不在前台，但屏幕上有东西在动。
        // 最小化之后放行（"我挂机去干别的"，那时候就该让屏幕睡）。
        // 状态变了才调 —— 这个 API 会重排系统计时器，不该每帧戳一次；
        // ES_CONTINUOUS 让它一直有效，单独一个 ES_CONTINUOUS 就是把三档全清掉。
        // ------------------------------------------------------------------
        {
            const bool minimized = (SDL_GetWindowFlags(window) & SDL_WINDOW_MINIMIZED) != 0;
            static bool inhibitActive = false;
            const bool wantInhibit = !minimized;
            if (wantInhibit != inhibitActive) {
                inhibitActive = wantInhibit;
#ifdef _WIN32
                const EXECUTION_STATE requested = wantInhibit
                    ? static_cast<EXECUTION_STATE>(ES_CONTINUOUS | ES_DISPLAY_REQUIRED | ES_SYSTEM_REQUIRED)
                    : static_cast<EXECUTION_STATE>(ES_CONTINUOUS);
                if (SetThreadExecutionState(requested) == 0) {
                    platform::logf(platform::LogPlay, "[power] SetThreadExecutionState(0x%lX) failed\n",
                        static_cast<unsigned long>(requested));
                } else {
                    platform::logf(platform::LogPlay, "[power] %s screen saver / display sleep / system sleep\n",
                        wantInhibit ? "blocking" : "allowing");
                }
                std::fflush(stdout);
#else
                (void)wantInhibit;
#endif
            }
        }

#ifdef _WIN32
        // ------------------------------------------------------------------
        // 原生菜单栏（设置 > 系统）的命令。
        //
        // 菜单展开时 Windows 的模态循环把 SDL 的泵停住，唯一还在跑的是窗口过程 ——
        // 那里只把命令 id 记进信箱（见 subclass 那段），真正执行放在这里：一帧的
        // 开头、状态干净的地方。喂帧是递归的（WM_TIMER -> 帧 -> 泵 -> WM_COMMAND），
        // 所以这一块既可能在某次喂帧里跑到，也可能在正常的一帧里跑到。
        // ------------------------------------------------------------------
        // Ctrl+O：跟 文件 > 打开谱面… 完全同一条路（菜单命令那条 case 就在下面）。
        if (openChartRequested) {
            openChartRequested = false;
            menuCommand = platform::menu::CmdOpenChart;
        }
        if (menuCommand >= 0) {
            const int cmd = menuCommand;
            menuCommand = -1;
            switch (cmd) {
            case platform::menu::CmdSettings:
                showDebug = true; // 同一张卡片，选曲和演奏界面都画它
                break;
            case platform::menu::CmdRescan:
                rescanRequested = true; // 跟 F5 走同一条路
                break;
            case platform::menu::CmdDownload:
                if (!launchChartDownloader()) {
                    platform::logf(platform::LogSelect, "[chartdl] could not start the downloader\n");
                    std::fflush(stdout);
                }
                break;
            case platform::menu::CmdOpenChart: {
                // 演奏中这一项是灰的（见 refreshNativeMenuBar 的 st.playing），
                // 但"灰"只是画出来的样子，这里再挡一道。
                if (state != AppState::Select) {
                    break;
                }
                const std::string picked = browseForChart(gameWindow, chartsDir);
                if (picked.empty()) {
                    platform::logf(platform::LogSystem, "[open] cancelled\n");
                    std::fflush(stdout);
                    break;
                }
                startDroppedChart(picked, "open");
                break;
            }
            case platform::menu::CmdSortByName:
            case platform::menu::CmdSortByLevel:
                // 跟选曲界面那个「排序」下拉是同一个值（settings.sortMode），
                // 所以两边永远不会打架 —— 菜单开着的时候那个下拉会收起来。
                userSettings.sortMode = cmd == platform::menu::CmdSortByName ? 0 : 1;
                persistUserData();
                platform::logf(platform::LogSystem, "[menu] sort = %d\n", userSettings.sortMode);
                std::fflush(stdout);
                break;
            case platform::menu::CmdGroupOff:
            case platform::menu::CmdGroupDiff:
            case platform::menu::CmdGroupReading:
            case platform::menu::CmdGroupInitial:
            case platform::menu::CmdGroupFavorite:
                // 0 关闭 / 1 按难度段 / 2 按读音 / 3 按首字 / 4 按收藏
                userSettings.groupMode = static_cast<int>(cmd - platform::menu::CmdGroupOff);
                persistUserData();
                platform::logf(platform::LogSystem, "[menu] group = %d\n", userSettings.groupMode);
                std::fflush(stdout);
                break;
            case platform::menu::CmdFavorite:
            case platform::menu::CmdDeleteChart: {
                // 编辑 里的两项：只有"选曲界面 + 列表里有一首当前曲目"才点得到
                // （菜单那边是灰的，这里再挡一道）。当前曲目就是 `selected`。
                if (state != AppState::Select || selected < 0
                    || selected >= static_cast<int>(entries.size())) {
                    break;
                }
                const game::ChartEntry& cur = entries[static_cast<size_t>(selected)];
                if (cmd == platform::menu::CmdFavorite) {
                    if (cur.musicId > 0) {
                        std::vector<int>& favorites = userSettings.favoriteMusicIds;
                        const auto hit = std::find(favorites.begin(), favorites.end(), cur.musicId);
                        const bool added = hit == favorites.end();
                        if (added) {
                            favorites.push_back(cur.musicId);
                        } else {
                            favorites.erase(hit);
                        }
                        refreshEntryFlags();
                        persistUserData();
                        platform::logf(platform::LogSelect, "[favorite] %s musicId=%d (menu bar, %d total)\n",
                            added ? "added" : "removed", cur.musicId,
                            static_cast<int>(favorites.size()));
                        std::fflush(stdout);
                    } else {
                        platform::logf(platform::LogSelect, "[favorite] 这一首没有 musicId，收藏不了\n");
                        std::fflush(stdout);
                    }
                } else {
                    requestDelete(selected);
                }
                break;
            }
            case platform::menu::CmdQuitInstance:
                platform::logf(platform::LogSystem, "[instance] quit requested from the menu bar\n");
                std::fflush(stdout);
                running = false; // 普通退出路径：走的时候会把档案存回去
                break;
            case platform::menu::CmdQuitAll: {
                // 破坏性、而且会连带关掉别的窗口，所以用系统的确认框问一句 ——
                // 菜单栏本来就是原生外观，这里不必再套游戏自己那张卡片。
                // 这个确认框是在**某次喂帧里**弹的（菜单还开着），但嵌套帧被
                // st->depth 挡住了，不会有第二帧挤进来。
                const int answer = MessageBoxW(gameWindow, L"关掉本机所有 CppSekai 窗口？",
                    L"结束所有实例", MB_YESNO | MB_ICONWARNING | MB_DEFBUTTON2);
                if (answer == IDYES) {
                    const int asked = postCloseToAllInstances();
                    platform::logf(platform::LogSystem, "[instance] closed %d window(s) on request (menu bar)\n", asked);
                    std::fflush(stdout);
                    running = false; // ...this window included
                }
                break;
            }
            case platform::menu::CmdWinBorderless:
            case platform::menu::CmdWinWindowed:
            case platform::menu::CmdWinFullscreen: {
                // 跟设置 > 画面 里那个下拉走同一套动作（那儿是内联的，这里重写一遍
                // 是因为它在另一个 lambda 里）。切到 borderless/fullscreen 之后菜单栏
                // 自己会被摘掉（见下面 refreshNativeMenuBar 的挂载条件）。
                const int next = cmd == platform::menu::CmdWinBorderless ? 0
                    : (cmd == platform::menu::CmdWinWindowed ? 1 : 2);
                if (next != windowMode) {
                    windowMode = next;
                    if (next == 2) {
                        SDL_SetWindowFullscreen(window, SDL_WINDOW_FULLSCREEN_DESKTOP);
                    } else {
                        SDL_SetWindowFullscreen(window, 0);
                        SDL_SetWindowBordered(window, next == 1 ? SDL_TRUE : SDL_FALSE);
                        // 出全屏会掉 WS_THICKFRAME（见启动流程那段），显式装回来。
                        SDL_SetWindowResizable(window, SDL_TRUE);
                    }
                    applyRenderMode();
                    persistUserData(); // 里面会同步 userSettings.windowMode
                }
                break;
            }
            case platform::menu::CmdShowFps:
                showFps = !showFps;
                persistUserData();
                break;
            case platform::menu::CmdProgressBar:
                showProgressBar = !showProgressBar;
                persistUserData();
                break;
            case platform::menu::CmdSimpleFx:
                simpleEffects = !simpleEffects;
                core_api::setSimpleEffect(simpleEffects);
                persistUserData();
                break;
            case platform::menu::CmdAbout:
                // 关于本软件 = 设置卡片的 关于 页（版本 / 制作 / 两条外链都在那儿），
                // 不是首次启动那张许可卡 —— 那个是下面那条。
                showDebug = true;
                settingsTab = 5;
                break;
            case platform::menu::CmdLicense:
                // 跟 关于 页的「许可与免责声明」按钮一样，把首次启动那张卡再举起来。
                eulaAlive = true;
                eulaDismissedThisRun = false;
                eulaPadChoice = -1;
                break;
            case platform::menu::CmdGithub:
                openUrl(L"https://github.com/BSOD-MEMZ/CppSekai");
                break;
            case platform::menu::CmdXxtsoft:
                openUrl(L"https://xxtsoft.top");
                break;
            default:
                break;
            }
            // 命令是从**信箱**来的，不是菜单自己发的 —— 所以菜单的模态循环不会因为它
            // 而退出：按 Alt 把菜单栏拉高（菜单模式，泵停在 DefWindowProc 里）之后再来
            // 一条命令，窗口会一直卡在菜单模式里（`running = false` 都没用，主循环根本
            // 没在跑）。`EndMenu()` 结束**本线程**的活动菜单；没有菜单在跑时只是返回
            // FALSE，无害。
            //
            // ⚠ 这一句**只能放在这个分支里**（即"确实消费了一条命令"）。放到分支外
            // 就是每帧一次 —— 菜单一打开，下一帧就被自己关掉，表现成"鼠标点一下菜单栏\n            // 闪一下就没了"（2026-10-06 真踩到过）。
            if (menuIsOpen) {
                EndMenu();
            }
        }
        if (menuPauseWanted) {
            menuPauseWanted = false;
            // 用户选的行为：演奏中打开菜单就暂停。选曲 / 结算界面不暂停 —— 那里没有
            // "正在跑的一局"，而且选曲界面的动画还在走，画面照样要出帧。
            if (state == AppState::Play && session.active && !paused && !pauseDialogOpen) {
                requestPause();
            }
        }
#endif

        if (escapePressed && !game::guessDialogOpen() && !game::filterDialogOpen()
            && !game::menuDrawerOpen() && !game::finalConfirmOpen() && !game::singerPanelOpen()
            && !story::blocksInput()) {
            countdownActive = false; // leaving / continuing cancels any countdown
            if (keymapCardAlive) {
                // 「按键映射」卡片（2026-10-11）：ESC = 关掉它。改键位等待中
                // （rebindLane >= 0）根本走不到这里 —— 那一笔 SDL_KEYDOWN 在更前面
                // 就被绑键分支吃掉了，escapePressed 压根没被置位。没有这一支的话，
                // 卡片开着时按 ESC 会一路落到最后的 else，把游戏关掉。
                platform::logf(platform::LogInput, "[keymap] ESC -> close\n");
                std::fflush(stdout);
                keymapCardOpen = false;
                rebindLane = -1;
                rebindFlickKey = false;
            } else if (logCardAlive) {
                logCardOpen = false;
            } else if (vocalPrefCardAlive) {
                // 「默认歌手」卡片：ESC = 关掉它。它在设置卡片之上，所以排在
                // showDebug 前面 —— 否则 ESC 会把底下的设置卡片也收掉。
                vocalPrefCardOpen = false;
            } else if (showDebug) {
                // 设置卡片自己（2026-10-11）：ESC = 关掉它，副卡片跟着收。
                // 它以前**不在这条链里**：卡片开着按 ESC 会一路落到最后的 else，
                // 而那个 else 是「退出游戏」—— 用户只是想退出设置却把游戏关了。
                platform::logf(platform::LogSystem, "[settings] ESC -> close\n");
                std::fflush(stdout);
                showDebug = false;
                keymapCardOpen = false;
            } else if (deleteAskAlive) {
                // 「删除谱面文件？」开着的时候 ESC = 取消（这种问题的默认答案显然
                // 是"不删"）。跟 closeAsk 一样走 forcedChoice：卡片是按钮驱动的，
                // 光把标志收回它下一帧照样画。
                platform::logf(platform::LogSelect, "[delete] ESC -> %s\n", "cancelled");
                std::fflush(stdout);
                deleteAskPadChoice = 0;
            } else if (closeAskAlive) {
                // 「要退出吗」开着的时候 ESC = 继续演出（那个问题显然答"不退"）。
                //
                // 注意不能只是把 closeAsk 置回 false：卡片是**按钮驱动的**，光收回标志
                // 它下一帧照样画（出场动画是它自己的内部状态，见 game/Ui.cpp 的
                // st.open）。所以这里走 forcedChoice 那条路，等于替用户按了第一颗。
                platform::logf(platform::LogSystem, "[close] ESC -> 继续演出\n");
                std::fflush(stdout);
                closeAskPadChoice = 0;
            } else if (pauseDialogOpen) {
                beginResumeCountdown();
            } else if (state == AppState::Result || (state == AppState::Play && susPath.empty())) {
                // back to the song list
                //
                // 多人游玩: leaving a live this way is a *give-up*, so the room
                // has to be told - exactly like the pause dialog's 放弃 (see the
                // block there). Without it the block stays on 已确定/已点引信
                // with phase still PartyCharging, and every later 确定 hits
                // "the round is already on": the window sits on the song list
                // for ever showing 准备中…. `susPath.empty()` is true for every
                // live started from the list (it only holds the --sus argument),
                // so this is the ordinary path out of a run, not a rare one.
                if (party.active()) {
                    party.setHostPaused(false);
                    party.setSeat(platform::PartySeatLobby);
                    party.setReady(false);
                    mpConfirmed = false;
                    if (party.isHost()) {
                        party.releaseSong();
                    }
                    // Nobody is following anybody outside a live. The next
                    // charge re-arms both (see the room block in the select
                    // state).
                    mpFollowing = false;
                    mpHostPaused = false;
                    mpStatus.clear();
                }
                audio.stopMusic();
                audio.stopResultBgm();
                audio.setHoldLoop(false, false, 0.0f);
                touches.clear();
                std::fill(std::begin(keyHeld), std::end(keyHeld), false);
                lanePress.fill(0.0f);
                paused = false;
                session.active = false;
                resultScheduled = false;
                resultData = game::ResultData{};
                state = AppState::Select;
                systemMedia.setTaskbarProgress(-1.0, false);
            } else {
                running = false;
            }
        }

        // ------------------------------------------------------------------
        // Game controller: turn the pad into key presses (see the note above
        // the main loop). Runs after the SDL event pump, so a pulse lands in
        // the queue and is consumed by ImGui at the start of the next frame.
        // ------------------------------------------------------------------
        // The focus ring (see game/Ui.hpp) may only rotate the widget list it
        // built last frame - every frame, pad or no pad, because the list is
        // also what the components register into.
        ui::padFrame();
        // A card that just opened starts with no focus; the first D-pad press
        // then lands on its first widget instead of on a stale row.
        {
            static bool padSettingsWasOpen = false;
            if (showDebug != padSettingsWasOpen) {
                padSettingsWasOpen = showDebug;
                ui::padFocusClear();
            }
        }
        // Rumble: the song starting. The chart clock crossing 0 is the instant
        // the music really begins - the lead-in before it runs on a silent
        // clock (see Audio::start) - and it is the same instant on every window
        // of a 多人游玩 round, so a room buzzes together.
        if (state == AppState::Play && session.active) {
            const double rumbleTime = songClock();
            if (lastRumbleSongTime < 0.0 && rumbleTime >= 0.0) {
                rumble(1.0f, 230, "song-start");
            }
            lastRumbleSongTime = rumbleTime;
        } else {
            lastRumbleSongTime = -1.0;
        }
        // Release whatever pulsed last frame.
        if (!padReleaseQueue.empty()) {
            for (SDL_Scancode sc : padReleaseQueue) {
                SDL_Event up{};
                up.type = SDL_KEYUP;
                up.key.type = SDL_KEYUP;
                up.key.state = SDL_RELEASED;
                up.key.keysym.scancode = sc;
                up.key.keysym.sym = SDL_GetKeyFromScancode(sc);
                up.key.windowID = padWindowId;
                SDL_PushEvent(&up);
            }
            padReleaseQueue.clear();
        }
        // Refreshed here, once a frame, rather than at the two places `pad`
        // changes. Hot-plug already handles opening and closing, but the removal
        // event only closes the pointer - it would leave the last "true"
        // standing, and the settings card would keep showing rows for a pad that
        // is no longer there. Every frame passes through here, so this cannot go
        // stale. --fake-pad counts as connected on purpose: that switch exists to
        // exercise the very rows this gates.
        padConnected = pad != nullptr || !fakePad.empty();
        // 合成一次按键（按下，抬起走 padReleaseQueue 延迟发）。**放在手柄那个 if
        // 外面**：它干的事是"造一个 SDL_KEYDOWN"，跟插没插手柄没关系 —— 手柄方向键
        // 和媒体键都用它。（第一版把媒体键的消费点写在那个 if 里面，没插手柄时永远
        // 不执行：键到了、标志也置上了，就是没人消费。）
        // 抬起必须延迟一帧：同一帧里 down+up 会让 ImGui 的 DownDuration 直接归零，
        // IsKeyPressed 就什么都看不到了；方向键要的也正是"按住"语义。
        auto pulse = [&](SDL_Scancode sc) {
            SDL_Event down{};
            down.type = SDL_KEYDOWN;
            down.key.type = SDL_KEYDOWN;
            down.key.state = SDL_PRESSED;
            down.key.repeat = 0;
            down.key.keysym.scancode = sc;
            down.key.keysym.sym = SDL_GetKeyFromScancode(sc);
            down.key.windowID = padWindowId;
            SDL_PushEvent(&down);
            padReleaseQueue.push_back(sc);
        };

        // 媒体键的上一首 / 下一首 / 确定（flag 在事件循环的 SDL_KEYDOWN 里置，见那边
        // 的说明）。出口跟手柄 D-pad 完全一样，所以列表那套滚动 / 分组 / 焦点一行都
        // 不用另写。
        if (mediaNextRequested || mediaPrevRequested || mediaConfirmRequested) {
            if (state == AppState::Select) {
                if (mediaPrevRequested) {
                    pulse(SDL_SCANCODE_UP);
                }
                if (mediaNextRequested) {
                    pulse(SDL_SCANCODE_DOWN);
                }
                if (mediaConfirmRequested) {
                    pulse(SDL_SCANCODE_RETURN);
                }
                platform::logf(platform::LogAudio, "[media] select: prev=%d next=%d play=%d\n", mediaPrevRequested ? 1 : 0,
                    mediaNextRequested ? 1 : 0, mediaConfirmRequested ? 1 : 0);
                std::fflush(stdout);
            }
            mediaNextRequested = false;
            mediaPrevRequested = false;
            mediaConfirmRequested = false;
        }

        // --drop-test <path> [sec]: 合成一次 SDL_DROPFILE，走的是和真实拖放完全相同的
        // 那条路（事件类型、UTF-8 路径、SDL_free 的归属）。真实的拖放没法从脚本驱动
        // —— WM_DROPFILES 里的 HDROP 属于"放"的那个进程。同样放在手柄 if 外面。
        if (!dropTestPath.empty() && !dropTestFired && uiClock >= dropTestAtSec) {
            dropTestFired = true;
            SDL_Event dropEvent{};
            dropEvent.type = SDL_DROPFILE;
            dropEvent.drop.timestamp = SDL_GetTicks();
            dropEvent.drop.windowID = SDL_GetWindowID(window);
            const size_t dropLen = dropTestPath.size() + 1;
            char* dropBuf = static_cast<char*>(SDL_malloc(dropLen));
            if (dropBuf != nullptr) {
                std::memcpy(dropBuf, dropTestPath.c_str(), dropLen);
                dropEvent.drop.file = dropBuf; // 收的一方负责 SDL_free
                SDL_PushEvent(&dropEvent);
                platform::logf(platform::LogInput, "[drop] --drop-test pushed %s\n", dropTestPath.c_str());
                std::fflush(stdout);
            }
        }
        if (pad != nullptr || !fakePad.empty()) {
            SDL_GameControllerUpdate();
            // --fake-pad cycles the button (held ~half a second, then released
            // for half a second) instead of firing once: a single fire would
            // only ever catch whatever screen is up in the first second, and
            // the dialogs this is meant to check open much later.
            // --fake-pad cycles the buttons (held ~half a second, released for
            // half a second) instead of firing once: a single fire would only
            // catch whatever screen is up in the first second, and the dialogs
            // this has to check open much later.
            if (!fakePad.empty() && (++fakePadFrames % 30) == 0) {
                platform::logf(platform::LogInput, "[pad] fake cycle %d\n", fakePadFrames / 30);
                std::fflush(stdout);
            }
            auto pressed = [&](SDL_GameControllerButton button, bool& prev) {

                const bool down = padDown(button);
                const bool edge = down && !prev;
                prev = down;
                return edge;
            };

            // Directions: D-pad or left stick, with auto-repeat while held.
            //
            // The settings card is the exception: its sliders, checkboxes and
            // steppers are custom-drawn (InvisibleButton hit tests), so no
            // arrow key can ever reach them - there the same four directions
            // drive the focus ring instead (see game/Ui.hpp), with left/right
            // changing the focused value and up/down moving between rows.
            const bool padFocusMode = showDebug;
            {
                const Sint16 lx = pad != nullptr
                    ? SDL_GameControllerGetAxis(pad, SDL_CONTROLLER_AXIS_LEFTX)
                    : 0;
                const Sint16 ly = pad != nullptr
                    ? SDL_GameControllerGetAxis(pad, SDL_CONTROLLER_AXIS_LEFTY)
                    : 0;
                const bool dir[4] = {
                    padDown(SDL_CONTROLLER_BUTTON_DPAD_UP) || ly < -kPadDeadZone,
                    padDown(SDL_CONTROLLER_BUTTON_DPAD_DOWN) || ly > kPadDeadZone,
                    padDown(SDL_CONTROLLER_BUTTON_DPAD_LEFT) || lx < -kPadDeadZone,
                    padDown(SDL_CONTROLLER_BUTTON_DPAD_RIGHT) || lx > kPadDeadZone,
                };
                const SDL_Scancode dirKey[4] = {SDL_SCANCODE_UP, SDL_SCANCODE_DOWN, SDL_SCANCODE_LEFT,
                    SDL_SCANCODE_RIGHT};
                static const ui::PadAction dirFocus[4] = {ui::PadUp, ui::PadDown, ui::PadLeft,
                    ui::PadRight};
                const Uint32 nowMs = SDL_GetTicks();
                for (int i = 0; i < 4; ++i) {
                    if (!dir[i]) {
                        padDirHeld[i] = false;
                        continue;
                    }
                    // First repeat is slow, the ones after it fast - the usual
                    // keyboard feel for a list that can hold hundreds of songs.
                    if (!padDirHeld[i] || nowMs >= padDirNext[i]) {
                        if (story::blocksInput()) {
                            // Tutorial: left/right walk the option cards. Up and
                            // down do nothing - there is only one row.
                            if (i == 2) {
                                story::padMove(-1);
                            } else if (i == 3) {
                                story::padMove(1);
                            }
                        } else if (padFocusMode) {
                            ui::padNav(dirFocus[i]);
                        } else {
                            pulse(dirKey[i]);
                        }
                        padDirNext[i] = nowMs + (padDirHeld[i] ? 110u : 400u);
                    }
                    padDirHeld[i] = true;
                }
            }

            // Left / right shoulder: the settings card's tab row. Its tabs are
            // custom-drawn (InvisibleButton hit tests), so neither the keyboard
            // nor ImGui's own focus navigation can reach them - the pad is the
            // only way to switch pages without a mouse.
            const bool tabPrev = pressed(SDL_CONTROLLER_BUTTON_LEFTSHOULDER, padPrevL1);
            const bool tabNext = pressed(SDL_CONTROLLER_BUTTON_RIGHTSHOULDER, padPrevR1);
            if (showDebug && (tabPrev || tabNext)) {
                settingsTab = (settingsTab + (tabNext ? 1 : kSettingsTabCount - 1)) % kSettingsTabCount;
                if (settingsTab < 0) {
                    settingsTab += kSettingsTabCount;
                }
                platform::logf(platform::LogInput, "[pad] settings tab -> %d\n", settingsTab);
                std::fflush(stdout);
            }
            const bool padA = pressed(SDL_CONTROLLER_BUTTON_A, padPrevA);
            const bool padB = pressed(SDL_CONTROLLER_BUTTON_B, padPrevB);
            const bool padX = pressed(SDL_CONTROLLER_BUTTON_X, padPrevX);
            const bool padY = pressed(SDL_CONTROLLER_BUTTON_Y, padPrevY);
            const bool padStart = pressed(SDL_CONTROLLER_BUTTON_START, padPrevStart);
            const bool padBack = pressed(SDL_CONTROLLER_BUTTON_BACK, padPrevBack);

            // A = 确定 / start the song / skip the opening card / continue;
            // START = pause or settings;  X / Y = dialog choices and rescan;
            // B / BACK = dismiss a dialog or leave a screen. B deliberately does
            // nothing in the song list: Escape quits the game there.
            //
            // The edges are read once above: calling pressed() twice for the
            // same button in one frame returns false the second time (prev is
            // already true), which is how "A also confirms the pause dialog"
            // silently stops working.
            //
            // 多开确认 / 首启 ELUA outrank everything else: they are modal, and
            // a START that slipped through to "open the settings card" behind
            // them would leave two cards fighting over the same input.
            const bool padModalCard = multiInstanceAsk || eulaAlive || closeAsk || deleteAsk;
            if (story::blocksInput()) {
                // Nothing behind the tutorial may react to the pad: a stray A
                // used to start the selected song. A / START advance the story
                // (or press the focused option), everything else is dropped.
                if (padA || padStart) {
                    story::padAccept();
                }
            } else if (padModalCard) {
                if (deleteAsk) {
                    // 左/上 = 取消（默认那一边），右/下 = 删除。
                    if (deleteAskPadChoice < 0) {
                        deleteAskPadChoice = (padA || padStart) ? 0 : ((padB || padX) ? 1 : -1);
                    }
                } else if (closeAsk) {
                    // 左/上 = 继续演出（默认那一边），右/下 = 退出。
                    // 已经有一个非负的选择（ESC 刚设的）时别覆盖它 —— 这个块每帧都跑。
                    if (closeAskPadChoice < 0) {
                        closeAskPadChoice = (padA || padStart) ? 0 : ((padB || padX) ? 1 : -1);
                    }
                } else if (multiInstanceAsk) {
                    multiAskPadChoice = (padA || padStart) ? 1 : ((padB || padX) ? 0 : -1);
                } else {
                    // ELUA has one button; B/X dismiss it the same way.
                    if (padA || padStart || padB || padX) {
                        eulaPadChoice = 0;
                    }
                }
                if (padA || padStart || padB || padX) {
                    platform::logf(platform::LogInput, "[pad] modal card -> choice %d\n",
                        deleteAsk ? deleteAskPadChoice
                                  : (closeAsk ? closeAskPadChoice
                                              : (multiInstanceAsk ? multiAskPadChoice
                                                                  : eulaPadChoice)));
                    std::fflush(stdout);
                }
            } else if (showDebug && padA) {
                // Settings card: A presses whatever the focus ring is on - a
                // checkbox, a stepper capsule, a capsule button. Up/down/left/
                // right (above) are what moved the ring there.
                ui::padNav(ui::PadAccept);
            } else if (pauseDialogOpen) {
                // Pause dialog: every button has to be reachable from the pad.
                // The dialog is custom-drawn, so the choice is handed to
                // ui::messageDialog as a forced click (same close animation).
                if (padA || padStart) {
                    pauseDialogChoice = 2; // 继续演出
                } else if (padX) {
                    pauseDialogChoice = 0; // 重试
                } else if (padY) {
                    pauseDialogChoice = 1; // 放弃
                }
                if (pauseDialogChoice >= 0) {
                    platform::logf(platform::LogInput, "[pad] pause dialog -> choice %d\n", pauseDialogChoice);
                    std::fflush(stdout);
                }
            } else if (padA) {
                if (state == AppState::Result) {
                    resultContinueRequested = true;
                } else if (state == AppState::Play && !paused && !countdownActive && introSkipAvailable()) {
                    // The opening card's skip button was mouse/touch only; A is
                    // free during the lead-in, so it takes that job.
                    skipIntro();
                } else {
                    pulse(SDL_SCANCODE_RETURN);
                }
            }
            if (padStart && !padModalCard) {
                if (state == AppState::Play && !pauseDialogOpen && !countdownActive) {
                    // Same as the HUD pause button / Space: the dialog appears
                    // and its window_open sound plays.
                    requestPause();
                } else if (state == AppState::Result) {
                    resultContinueRequested = true;
                } else if (state != AppState::Play) {
                    pulse(SDL_SCANCODE_H); // settings card
                }
            }
            if (padB && !padModalCard) {
                if (showDebug) {
                    pulse(SDL_SCANCODE_H); // close the settings card
                } else if (pauseDialogOpen || state == AppState::Result) {
                    pulse(SDL_SCANCODE_ESCAPE);
                }
            }
            if (!padModalCard && !pauseDialogOpen && padY && state == AppState::Select) {
                pulse(SDL_SCANCODE_F5); // re-scan charts/
            }
            // BACK used to send Escape everywhere except the song list, i.e.
            // during a run it abandoned the song and went back - the last thing
            // a stray thumb press should do. In Play it pauses like START;
            // elsewhere it keeps the old meaning.
            if (padBack) {
                if (state == AppState::Play) {
                    if (!pauseDialogOpen && !countdownActive) {
                        requestPause();
                    }
                } else if (state != AppState::Select) {
                    pulse(SDL_SCANCODE_ESCAPE);
                }
            }
        }

        if (state == AppState::Play && paused && !countdownActive) {
            SDL_Delay(16);
        }

        ImGui_ImplOpenGL3_NewFrame();
        ImGui_ImplSDL2_NewFrame();
        // Fixed render mode: ImGui has to lay out in the *render* size (it draws
        // into the same offscreen buffer as the scene) instead of the window's.
        // FramebufferScale 1.0 also means the atlas is rasterised at that size
        // and then scaled up with everything else, which is exactly what "只渲染
        // 这个分辨率" means. Mouse positions arrive already mapped by
        // window) is left alone - ImGui has nothing hovered there anyway.
        if (renderer.offscreen()) {
            ImGui::GetIO().DisplaySize = ImVec2(static_cast<float>(windowW), static_cast<float>(windowH));
            ImGui::GetIO().DisplayFramebufferScale = ImVec2(1.0f, 1.0f);
        }
        ImGui::NewFrame();
        // Tutorial plumbing: anchors are per-frame (a widget that was not drawn
        // has no rect this frame), and the pointer gate follows the story layer.
        // Parking has to happen here rather than inside the select branch: while
        // a live runs that branch is skipped, and a story left "active and not
        // suspended" would swallow the pad for the whole song.
        const bool storyPlayTestSuspend = storyPlayTest && uiClock > 5.0 && uiClock < 7.0;
        // The keymap card is a card of its own: while it is up the story parks
        // (no dim, no dialogue, no skip key) so the player can actually see the
        // grid they are editing. It resumes when the card closes.
        const bool storyCoveredByCard = keymapCardOpen;
        story::setSuspended(
            state != AppState::Select || storyPlayTestSuspend || storyCoveredByCard);
        ui::anchorsFrame();
        ui::setInputBlocked(story::blocksInput());

        // Windows IME: SDL only hands the composition / candidate window to the
        // app while a text input is *active*, and ImGui's SDL2 backend stopped
        // calling SDL_StartTextInput() back in 2023 (imgui_impl_sdl2.cpp,
        // changelog 2023-04-06) - it now only feeds SDL_SetTextInputRect(),
        // which SDL ignores while SDL_IsTextInputActive() is false. Result: the
        // candidate list had no position to show at, and fullscreen (where the
        // window's top-left corner is the screen's) it ended up off screen, so
        // typing a song name looked like it did nothing. Toggle on the edge of
        // WantTextInput; the rect itself is handed over by ImGui during
        // Render() via ImGui_ImplSDL2_PlatformSetImeData().
        {
            static bool textInputActive = false;
            const bool wantTextInput = ImGui::GetIO().WantTextInput;
            if (wantTextInput != textInputActive) {
                textInputActive = wantTextInput;
                if (wantTextInput) {
                    SDL_StartTextInput();
                    // One line per focus change: this is the only thing that can
                    // be checked from a log (whether the candidate list shows up
                    // is for the player's eyes - it needs a real IME).
                    platform::logf(platform::LogInput, "[ime] text input on (candidate list enabled)\n");
                    std::fflush(stdout);
                } else {
                    SDL_StopTextInput();
                }
            }
        }

        if (state == AppState::Select) {
            // ----------------------------------------------------------
            // Song select
            // ----------------------------------------------------------
            // ----------------------------------------------------------
            // 多人游玩: read the room before drawing. The song select *is* the
            // room screen (see platform/Party.hpp), so what the host locked has
            // to be known by the time the phone panel is laid out below.
            // ----------------------------------------------------------
            platform::PartyState mpSnap = party.read();
            int mpLocked = -1;
            if (party.active()) {
                // Keep this seat's avatar in the room in step with the profile
                // (a switch or a fresh upload changes it while we run).
                const std::string seatAvatar = avatarFullPath();
                if (seatAvatar != mpAvatarPublished) {
                    mpAvatarPublished = seatAvatar;
                    party.setAvatar(seatAvatar);
                }
                mpLocked = partyLockedEntry(mpSnap);
                // The host moved to another song: this window's answer belonged
                // to the old one, so it goes back to "nothing picked". The epoch
                // is what makes that happen once per song.
                if (!party.isHost() && mpSnap.phase == platform::PartySongLocked
                    && mpSnap.epoch != mpSeenLockEpoch) {
                    mpSeenLockEpoch = mpSnap.epoch;
                    mpConfirmed = false;
                    mpMyDifficulty = -1;
                    mpEntryIndex = -1;
                    party.setDifficulty(-1);
                    party.setReady(false);
                    platform::logf(platform::LogParty, "[party] host picked '%s' (%s) - pick a difficulty in the phone panel\n",
                        mpSnap.songTitle.c_str(), mpSnap.songKey.c_str());
                    std::fflush(stdout);
                }
                // Back in the lobby (the run just ended): arm the next round, so
                // the same button starts the next song instead of replaying.
                if (mpSnap.phase == platform::PartyLobby
                    && (mpConfirmed || mpPublished)) {
                    mpConfirmed = false;
                    mpPublished = false;
                    mpPublishedKey.clear();
                    mpMyDifficulty = -1;
                    mpEntryIndex = -1;
                    party.setReady(false);
                    party.setDifficulty(-1);
                }
            }
            if (!stageBackgroundFor.empty()) {
                // Back to the default room plate: the song select is not a
                // performance, and the next song generates its own anyway.
                stageBackgroundFor.clear();
                renderer.setSongBackground(nullptr, 0, 0, error);
                error.clear();
            }
            // The select screen never shows MV frames, even if the last run
            // had one open.
            renderer.setBackgroundVideoShown(false);
            renderer.setLaneGlows({});
            // playfieldVisibility 0: the song select is not a performance, so the
            // stage/playfield plate must not be drawn - only the backdrop. It
            // never showed before because the select screen's own background is
            // opaque; with the "Aero glass" background (bgStyle 2) it does, and a
            // playfield sitting behind the song list looks like a bug.
            renderer.renderFrame(nullptr, 0, 0.85f, 0.0f);

            // Music preview: cut a clip from partway into the BGM and loop it,
            // the way the official select screen never previews from the top.
            // Reloads only when the selection (or the chosen vocal version)
            // changes; ran after drawSongSelect because `selectedVocal` is this
            // frame's pick. Charts that ship only official vocal files have no
            // <id4>.mp3 for the scan to find, so the chip is what decides what
            // the preview plays.
            // Only the host plays the preview: two windows previewing the same
            // clip a few milliseconds apart sound like a broken speaker, and
            // the rule for the live is the same (BGM belongs to the host).
            // 多人游玩: the preview is off the moment a charge is armed. The
            // host stays on this screen for the whole lead-in *with the live's
            // BGM already loaded*, so a preview that kept restarting here mixed
            // the song-select clip into the running track (the "有概率混一起"
            // report: it depended on which frame the charge landed in).
            // The tutorial owns the audio while it is up (TUTORIAL.mp3, see the
            // block that starts it), so the preview stays off under it.
            const bool tutorialAudio = story::active() && !story::suspended();
            const bool playPreviewHere
                = (!party.active() || party.isHost()) && !mpStartPending && !tutorialAudio;
            if (playPreviewHere && selected >= 0 && selected < static_cast<int>(entries.size())) {
                const game::ChartEntry& playing = entries[static_cast<size_t>(selected)];
                std::string previewPath = game::vocalAudioPath(playing, selectedVocal);
                if (previewPath.empty()) {
                    previewPath = playing.bgmPath;
                }
                // Only a *version* switch continues where the preview was: a
                // different song has to start at its own clip start.
                static std::string previewSong;
                const bool sameSong = !previewSong.empty() && previewSong == playing.susPath;
                previewSong = playing.susPath;
                audio.startPreview(previewPath, error, sameSong);
                error.clear(); // a missing BGM just means silence
            } else {
                audio.stopPreview();
            }
            audio.updatePreview();

            if (selected >= 0 && selected < static_cast<int>(entries.size())) {
                const std::string& cover = entries[static_cast<size_t>(selected)].coverPath;
                if (cover != loadedCoverPath) {
                    loadedCoverPath = cover;
                    renderer.loadCover(cover, error);
                }
            }

            // The list's sort / grouping is part of the settings, so write it
            // back when the player changes it on the select screen.
            if (testVocalSwitchSec >= 0.0 && !testVocalSwitchDone && selected >= 0
                && uiClock >= testVocalSwitchSec) {
                testVocalSwitchDone = true;
                const int versionCount =
                    static_cast<int>(game::availableVocals(entries[static_cast<size_t>(selected)]).size());
                if (versionCount > 1) {
                    selectedVocal = (std::max(selectedVocal, 0) + 1) % versionCount;
                    platform::logf(platform::LogSystem, "[t] switched to vocal version %d\n", selectedVocal);
                    std::fflush(stdout);
                }
            }

            // Host: put the song this window is sitting on into the room. The
            // members' phone panels follow it, so this runs on every move of the
            // list cursor - the lock's epoch is what tells them "new song, pick\n            // again". Nothing is published while a charge is armed: the round is
            // already loaded on the old song.
            auto publishHostSong = [&]() {
                if (!party.active() || !party.isHost() || mpStartPending) {
                    return;
                }
                if (selected < 0 || selected >= static_cast<int>(entries.size())) {
                    return;
                }
                const platform::PartyState snap = party.read();
                if (snap.phase == platform::PartyCharging || snap.phase == platform::PartyRunning) {
                    return;
                }
                const game::ChartEntry& focused = entries[static_cast<size_t>(selected)];
                const std::string key = chartFileName(focused.susPath);
                if (mpPublished && key == mpPublishedKey) {
                    return; // same song, nothing for the room to hear about
                }
                mpPublished = true;
                mpPublishedKey = key;
                mpConfirmed = false; // a new song needs a fresh 确定
                mpConfirmedEpoch = -1;
                const int diff = game::difficultyIndex(focused.difficulty);
                mpMyDifficulty = diff >= 0 ? diff : -1;
                party.setReady(false);
                party.setDifficulty(mpMyDifficulty);
                party.lockSong(focused.musicId, key,
                    focused.title.empty() ? focused.displayName : focused.title, mpMyDifficulty,
                    static_cast<int>(std::lround(baseLeadInSec * 1000.0)));
                mpSeenLockEpoch = party.read().epoch;
            };
            if (party.active() && party.isHost()) {
                publishHostSong();
            }

            // The room line shown on the final-confirm page: what this window is
            // waiting for. The phone panel no longer draws it (user request).
            if (partyUsable()) {
                if (party.isHost()) {
                    if (selected < 0 || selected >= static_cast<int>(entries.size())) {
                        mpStatus = "请选择歌曲";
                    } else if (!mpConfirmed) {
                        mpStatus = "准备好的话就开始吧";
                    } else if (party.allReady()) {
                        mpStatus = "即将开始";
                    } else {
                        mpStatus = "等待其他玩家";
                    }
                } else if (mpSnap.phase == platform::PartyLobby) {
                    mpStatus = "等待房主选曲";
                } else if (mpLocked < 0) {
                    // Named out loud, because "房主选了一首这台机器上没有的
                    // 曲子" is otherwise invisible: this window would just sit
                    // there while the others ready up.
                    mpStatus = "本窗口没有" + (mpSnap.songTitle.empty() ? mpSnap.songKey : mpSnap.songTitle)
                        + "，无法参加本曲";
                } else if (mpMyDifficulty < 0) {
                    mpStatus = "请选择难度";
                } else if (!mpConfirmed) {
                    mpStatus = "准备好的话就开始吧";
                } else {
                    mpStatus = "等待其他玩家";
                }
                // The charge is on: say which half it is in. No numbers - the
                // loading phase is as long as the slowest window's load (under a
                // second), and the armed phase is one fuse long (0.8s), so a
                // counter would be a flicker rather than information.
                if (mpConfirmed && mpSnap.phase == platform::PartyCharging) {
                    mpStatus = mpSnap.startCounter != 0 ? "即将开始" : "谱面加载中…";
                }
            } else {
                mpStatus.clear();
            }

            game::SelectPartyInfo selParty;
            if (partyUsable()) {
                selParty.active = true;
                // ... and the status stays as-is even when alone: the charge
                // lines ("谱面加载中…" / "即将开始") and the error lines
                // ("本窗口没有…" / "谱面加载失败") are about *this* window, not
                // about other players, so they keep showing.
                selParty.host = party.isHost();
                selParty.songLocked = mpSnap.phase == platform::PartySongLocked
                    || mpSnap.phase == platform::PartyCharging
                    || mpSnap.phase == platform::PartyRunning;
                selParty.lockedEntry = mpLocked;
                selParty.myDifficulty = mpMyDifficulty;
                selParty.confirmed = mpConfirmed;
                selParty.status = mpStatus;
            }
            game::SelectPartyResult selPartyOut;

            const int prevSortMode = userSettings.sortMode;
            const int prevGroupMode = userSettings.groupMode;
            const int prevViewMode = userSettings.selectViewMode;
            int favoriteToggle = -1;
            // 曲目右键 > 删除谱面文件…：跟菜单 编辑 > 删除谱面文件 汇到同一处
            // （deleteAsk 那张确认卡），选曲界面自己不碰磁盘。
            int deleteRequest = -1;
            // ---- tutorial ----------------------------------------------------
            // Starts once the first-run EULA is out of the way and the select
            // screen is actually up. --story-test skips both gates and jumps to
            // --story-step, which is how the headless screenshot check works.
            {
                const bool testing = !storyTestId.empty();
                if (replayTest && uiClock > 2.0 && showDebug) {
                    replayTest = false;
                    platform::logf(platform::LogStory, "[story] replay simulated\n");
                    std::fflush(stdout);
                    restartTutorial();
                }
                const bool eulaSettled = !eulaAlive
                    && (eulaDismissedThisRun || userSettings.eulaAccepted || testing);
                const bool wantStart = testing || tutorialWanted || tutorialReplay;
                // `party.active()` is true the moment the shared block maps,
                // which is every launch - solo included. What must not happen is
                // a tutorial barging in on a *room*, so the test is on the
                // player count, not on the link being up.
                const bool alone = !party.active() || party.playerCount() <= 1;
                if (!story::active() && wantStart && state == AppState::Select && alone
                    && eulaSettled && (!showDebug || testing) && uiClock > (testing ? 0.4 : 1.2)) {
                    // The tutorial points at the song select's own header
                    // buttons, which only exist in the normal (non-menu-bar)
                    // layout. Remember what it was so the menu comes back.
                    tutorialMenuBarWasOn = userSettings.nativeMenuBar;
                    if (userSettings.nativeMenuBar) {
                        userSettings.nativeMenuBar = false;
                    }
                    const char* id = testing ? storyTestId.c_str() : "tutorial";
                    if (story::start(id)) {
                        if (storyTestStep >= 0) {
                            story::debugJump(storyTestStep);
                        }
                        platform::logf(platform::LogStory, "[story] started '%s'%s\n", id,
                            tutorialMenuBarWasOn ? " (menu bar off for the tutorial)" : "");
                        std::fflush(stdout);
                    } else {
                        tutorialMenuBarWasOn = false;
                    }
                    tutorialWanted = false;
                    tutorialReplay = false;
                }
            }
            // While a live runs the story is parked: its clock stops, nothing is
            // drawn, and the step that was waiting for "the live started" is
            // resolved the moment the player is back on this screen.
            story::update(ImGui::GetIO().DeltaTime);

            // ---- chartdl guidance -------------------------------------------
            // The downloader is another process: the only way to point at a
            // control is a topmost click-through ring over its real HWND rect.
#ifdef _WIN32
            {
                const std::string& key = story::guideKey();
                const bool open = chartDownloaderOpen();
                static bool chartDlArranged = false;
                if (!open) {
                    chartDlArranged = false;
                } else if (story::active() && !chartDlArranged) {
                    platform::chartDlArrange();
                    chartDlArranged = true;
                }
                int control = 0;
                if (key == "search") {
                    control = platform::ChartDlSearch;
                } else if (key == "list") {
                    control = platform::ChartDlList;
                } else if (key == "easy") {
                    control = platform::ChartDlEasy;
                } else if (key == "queue") {
                    control = platform::ChartDlQueue;
                }
                RECT target{};
                if (control != 0 && open && platform::chartDlRect(nullptr, control, &target)) {
                    const std::wstring label = path_utf8::widen(story::guideLabel());
                    platform::guideShow(&target, label.c_str());
                } else {
                    platform::guideHide();
                }
            }
#endif

            const bool autoBeforeSelect = autoPlay;
            const int mvBeforeSelect = userSettings.mvMode;
            // 筛选弹窗点「决定」后这三个值会变（原作也是把 MusicSelectSortFilterData
            // 落盘），所以和 mvMode 一样做一次"变没变"的比较，变了才写文件。
            const int clearFilterBefore = userSettings.clearFilter;
            const int mvUncheckedBefore = userSettings.mvUnchecked;
            const int musicFilterBefore = userSettings.musicFilter;
            // 选曲卡片的频谱：从预览曲的音频里量（自己的解码器，不碰播放流）。
            float previewBands[6] = {};
            const bool previewBandsOk = audio.previewSpectrum(previewBands);
            int action = game::drawSongSelect(renderer, entries, selected, windowW, windowH,
                static_cast<float>(uiClock), userSettings.sortMode, userSettings.groupMode,
                userSettings.unitTab,
                userSettings.clearFilter, userSettings.mvUnchecked, userSettings.musicFilter,
                selectedVocal, userSettings.selectViewMode, userSettings.uiScale, &selectConfirmCenter, &selectPhoneScreen,
                userSettings.deckPower, &autoPlay, &userSettings.mvMode, &account,
                partyUsable() ? &selParty : nullptr, partyUsable() ? &selPartyOut : nullptr,
                &favoriteToggle,
                // 原生菜单栏开着就把 刷新 / 音乐商店 / 设置 从顶栏收走（它们在菜单里）。
                // 传的是**设置值**而不是"菜单现在真的挂着"：全屏/无框时菜单暂时挂不上，
                // 但顶栏按钮也不该在那时候又冒出来 —— 那样切个窗口模式按钮就跳来跳去。
                userSettings.nativeMenuBar,
                // 曲目右键 > 删除谱面文件…：这里只收一个"删哪一首"，动手的是下面。
                &deleteRequest,
                // 选中卡片的 6 根频谱柱（原作 UIPartsSpectrumAnalyzer）：拿
                // 当前预览曲量出来的 6 个频段，量不到就传 nullptr（卡片画静息高度）。
                previewBandsOk ? previewBands : nullptr,
                &decideBurst);
            if (autoPlay != autoBeforeSelect) {
                userSettings.autoplay = autoPlay;
                persistUserData();
            }
            if (userSettings.mvMode != mvBeforeSelect) {
                persistUserData();
            }
            if (userSettings.clearFilter != clearFilterBefore
                || userSettings.mvUnchecked != mvUncheckedBefore
                || userSettings.musicFilter != musicFilterBefore) {
                persistUserData();
            }
            // 右键 / 长按曲目 → 收藏夹切换。按 musicId 记（同一首曲子的四个难度共享），
            // 存进 profile，再重贴一遍 flag 让列表（和「按收藏」分组）立刻跟着变。
            if (favoriteToggle >= 0 && favoriteToggle < static_cast<int>(entries.size())) {
                const int musicId = entries[static_cast<size_t>(favoriteToggle)].musicId;
                if (musicId > 0) {
                    std::vector<int>& favorites = userSettings.favoriteMusicIds;
                    const auto hit = std::find(favorites.begin(), favorites.end(), musicId);
                    const bool added = hit == favorites.end();
                    if (added) {
                        favorites.push_back(musicId);
                    } else {
                        favorites.erase(hit);
                    }
                    refreshEntryFlags();
                    persistUserData();
                    platform::logf(platform::LogSelect, "[favorite] %s musicId=%d (%d total)\n", added ? "added" : "removed",
                        musicId, static_cast<int>(favorites.size()));
                    std::fflush(stdout);
                }
            }
            // 曲目右键 > 删除谱面文件…：举确认卡，动作在 drawDeleteAskDialog 里。
            if (deleteRequest >= 0 && deleteRequest < static_cast<int>(entries.size())) {
                requestDelete(deleteRequest);
            }
            // Debug (--party-auto): the host's 确定, without a mouse. Waits for
            // the list to settle so the chart it picks is the one the list
            // starts on, not whatever a startup animation left selected; in a
            // room it waits for a second player (unless nobody turns up within
            // a few seconds, which is the "solo in a room" run), and with no
            // room at all it is simply a "press 确定" for a solo regression run.
            if (partyAutoGiven && !partyAutoConfirmed && selected >= 0 && uiClock >= partyAutoAtSec
                && (party.isHost() || !partyUsable())
                && (!party.active() || partyUsable() || uiClock >= partyAutoAtSec + 6.0)) {
                partyAutoConfirmed = true;
                if (partyUsable()) {
                    // Open the real final page, then press its 开始 a moment
                    // later (the generic block below does that). This is what
                    // keeps the headless round on the user-facing path.
                    game::debugRequestFinalConfirm(selected,
                        game::difficultyIndex(entries[static_cast<size_t>(selected)].difficulty),
                        selectedVocal, static_cast<float>(uiClock));
                    partyAutoStartAt = uiClock + 1.2;
                } else {
                    // Alone (or no room at all): this is the solo flow, exactly
                    // like a player pressing 确定 and then 开始 on the final page.
                    action = selected;
                }
                platform::logf(platform::LogParty, "[party] auto-confirm chart #%d (debug)\n", selected);
                std::fflush(stdout);
            }
            // --party-auto, second half: the final page is up and settled ->
            // press 开始, which is the only way a round starts now.
            if (partyAutoGiven && partyAutoStartAt > 0.0 && uiClock >= partyAutoStartAt
                && partyUsable() && game::finalConfirmOpen() && !mpConfirmed) {
                partyAutoStartAt = -1.0;
                selPartyOut.confirm = true;
                platform::logf(platform::LogParty, "[party] auto-start on the final page (debug)\n");
                std::fflush(stdout);
            }
            // Diagnostic (CPSEKAI_UI_TRACE=1): where the 确定 button landed, in
            // window pixels - what an input-driving script has to click.
            if (std::getenv("CPSEKAI_UI_TRACE") != nullptr) {
                platform::logf(platform::LogRender, "[ui] confirm button at %.0f,%.0f (window %dx%d)\n", selectConfirmCenter.x,
                    selectConfirmCenter.y, windowW, windowH);
                std::fflush(stdout);
            }
            if (prevSortMode != userSettings.sortMode || prevGroupMode != userSettings.groupMode
                || prevViewMode != userSettings.selectViewMode) {
                persistUserData();
            }
            // Consume the F5 request here so it cannot leak into a later frame.
            // The chartdl hand-off counts as a rescan request too: the moment
            // the downloader process is gone, whatever it fetched has to show
            // up in the list (that is the whole point of the empty-list button).
            const bool chartDlFinished = pollChartDownloader();
            const bool wantRescan =
                rescanRequested || action == game::SelectRescan || chartDlFinished;
            rescanRequested = false;
            if (action >= 0 && action < static_cast<int>(entries.size())) {
                if (partyUsable()) {
                    // The list never hands back a chart index in a room any
                    // more: 确定 / Enter / double-click all open the final page,
                    // and only its 开始 reports a confirm (selPartyOut.confirm).
                    // This is a defensive fallback, not a start. A player who
                    // pressed start a frame before somebody joined goes back to
                    // the final page (it stays open in the party flow).
                    platform::logf(platform::LogParty,
                        "[party] list action ignored (start only from the final page)\n");
                    std::fflush(stdout);
                    game::clearFinalConfirmBurstQueued();
                    game::dismissFinalConfirm();
                } else {
                    // Alone in a live room: behave exactly like solo. Drop the
                    // room to the lobby so a window that joins now waits for the
                    // next round instead of seeing a stale locked song.
                    if (party.active() && party.playerCount() <= 1) {
                        party.releaseSong();
                        party.setSeat(platform::PartySeatLobby);
                        party.setReady(false);
                        mpConfirmed = false;
                        mpPublished = false;
                        mpPublishedKey.clear();
                    }
                    // Point the entry at the chosen vocal version's audio before
                    // it goes in (the entries themselves are const here).
                    game::ChartEntry playEntry = entries[static_cast<size_t>(action)];
                    game::applyVocalVersion(playEntry, game::availableVocals(playEntry), selectedVocal);
                    // Kick off the white burst instead of loading right here: the
                    // load is what stalls, so it runs later, once the screen is
                    // white (see the confirm-flash block below).
                    confirmPendingEntry = playEntry;
                    confirmStartPending = true;
                    confirmWhiteShown = false; // the new burst has to earn it again
                    confirmFlashActive = true;
                    confirmFlashTime = 0.0f;
                    confirmFlashOrigin = selectConfirmCenter;
                    // 最终确认页已经在自己的开始钮上 spawn 过同一颗 decide
                    // burst（并且停了 0.4167 s 让它播），这里不要再 spawn 第二
                    // 颗，直接把白屏从 0 接上。
                    const bool burstQueued = game::finalConfirmBurstQueued();
                    if (burstQueued) {
                        game::clearFinalConfirmBurstQueued();
                        confirmFlashTime = 0.0f;
                    } else {
                        // 按钮自己的爆闪先走（0.9 s），白屏在它上面盖过来。
                        decideBurst.spawn(selectConfirmCenter.x, selectConfirmCenter.y,
                            static_cast<float>(windowW) * 0.24f, selectPhoneScreen);
                        confirmFlashTime = -kDecideLead; // 白屏让爆闪先亮
                        ui::se(ui::SeStart); // start.mp3, fires with the burst
                    }
                    // The white flash is also the moment the pad should kick:
                    // it covers the chart load, so the buzz lands with it.
                    rumble(0.90f, 200, "confirm");
                }
            } else if (action == game::SelectSettings) {
                showDebug = true;
            } else if (action == game::SelectDownload) {
                // The list is empty and 下载谱面 was pressed: hand off to the
                // standalone downloader. It runs as its own process (a window,
                // not a child dialog) so this frame loop keeps rendering behind
                // it; the handle is polled further down and the chart scan runs
                // again once the downloader exits, which is exactly what the
                // player expects after picking songs in it.
                if (!launchChartDownloader()) {
                    platform::logf(platform::LogSelect, "[chartdl] could not start the downloader\n");
                    std::fflush(stdout);
                    // Say it on screen too: "I clicked 音乐商店 and nothing
                    // happened" is what a silent failure looks like.
                    loadFailStatus = "没能打开谱面下载器：chartdl.exe 不在游戏目录里";
                    loadFailStatusFrames = 240;
                }
            } else if (action == game::SelectImportCharts) {
                // 抽屉「导入谱面」：原生多选框 → 复制进 charts 目录 → 下一帧
                // 重扫（跟 F5 同一条 rescanRequested 路）。
                std::vector<std::string> picked;
                if (browseForCharts(gameWindow, chartsDir, picked) && !picked.empty()) {
                    const int copied = importSelectedCharts(chartsDir, picked);
                    platform::logf(platform::LogSelect, "[import] %d file(s) copied, %d skipped\n",
                        copied, static_cast<int>(picked.size()) - copied);
                    std::fflush(stdout);
                    if (copied > 0) {
                        rescanRequested = true;
                    }
                }
            }
            // Debug (--chartdl-test): press the empty-list button from the log,
            // since a posted click cannot reach a screen that needs a real
            // interactive session. Fires at most once, and only when the list is
            // actually empty (which is the only state the button exists in).
            if (chartDlTestAtSec >= 0.0 && uiClock >= chartDlTestAtSec && entries.empty()
                && !chartDlTestFired) {
                chartDlTestFired = true;
                platform::logf(platform::LogSelect, "[chartdl] auto-pressed 下载谱面 (debug)\n");
                std::fflush(stdout);
                launchChartDownloader();
            } else if (wantRescan) {
                entries = scanAllChartDirs();
                selected = entries.empty() ? -1 : 0;
                refreshEntryFlags();
                loadedCoverPath.clear();
                platform::logf(platform::LogSelect, "[select] %d chart(s)\n", static_cast<int>(entries.size()));
            }

            // Debug (--confirm-flash): play the 确定 burst on its own, so a
            // --screenshot run can inspect the transition (nothing is loaded).
            if (confirmFlashShot && !confirmFlashShotFired && uiClock >= confirmFlashAtSec) {
                confirmFlashShotFired = true;
                // CPSEKAI_DECIDE_ONLY=1：只放按钮爆闪、不放那层白屏，用来单独截它
                // （白屏 0.28 s 就铺满，两个叠在一起什么也看不清）。
                confirmFlashActive = std::getenv("CPSEKAI_DECIDE_ONLY") == nullptr;
                confirmFlashTime = 0.0f;
                confirmFlashOrigin = selectConfirmCenter;
                ui::se(ui::SeStart);
                rumble(0.90f, 200, "confirm");
                // 同一个调试口也拉一次按钮爆闪，`--confirm-flash --screenshot-time`
                // 就能截到它（真人按确定时走的是上面那段）。
                decideBurst.spawn(selectConfirmCenter.x, selectConfirmCenter.y,
                    static_cast<float>(windowW) * 0.24f, selectPhoneScreen);
                confirmFlashTime = -kDecideLead;
                platform::logf(platform::LogRender, "[ui] confirm flash at %.0f,%.0f (debug)\n", selectConfirmCenter.x,
                    selectConfirmCenter.y);
                std::fflush(stdout);
            }

            // ---- 确定: the room's one button --------------------------------
            // The host locks the song with it, a member marks itself ready with
            // it, and the live starts the moment *every* player in the round has
            // pressed it (see the charge block below). There is no "press again\n            // to force it": a straggler is waited for, on purpose.
            if (partyUsable()) {
                const bool host = party.isHost();
                if (!host && selPartyOut.difficulty >= 0) {
                    mpMyDifficulty = selPartyOut.difficulty;
                    party.setDifficulty(mpMyDifficulty);
                    platform::logf(platform::LogParty, "[party] difficulty %s (%d)\n", game::difficultyName(mpMyDifficulty),
                        mpMyDifficulty);
                    std::fflush(stdout);
                }
                // 返回 from the final page withdraws this seat: the host must not
                // wait for a player who has walked back to the list.
                if (selPartyOut.cancel && mpConfirmed) {
                    mpConfirmed = false;
                    mpConfirmedEpoch = -1;
                    party.setReady(false);
                    party.setSeat(platform::PartySeatLobby);
                    party.setDifficulty(mpMyDifficulty);
                    platform::logf(platform::LogParty, "[party] start cancelled from the final page\n");
                    std::fflush(stdout);
                }
                if (selPartyOut.confirm) {
                    const bool roundOn = mpSnap.phase == platform::PartyCharging
                        || mpSnap.phase == platform::PartyRunning;
                    if (mpConfirmed && mpConfirmedEpoch == party.read().epoch) {
                        // Already waiting (or the round is on): a second press is
                        // not a force-start, on purpose.
                        platform::logf(platform::LogParty, "[party] start ignored (already waiting)\n");
                        std::fflush(stdout);
                    } else if (roundOn) {
                        platform::logf(platform::LogParty, "[party] start ignored (the round is already on)\n");
                        std::fflush(stdout);
                    } else if (host) {
                        if (selected >= 0 && selected < static_cast<int>(entries.size())) {
                            publishHostSong();
                            // The host's own difficulty is whatever chart it is
                            // sitting on; it can change it right up to the final
                            // page.
                            const int hostDiff = game::difficultyIndex(entries[static_cast<size_t>(selected)].difficulty);
                            if (hostDiff >= 0) {
                                mpMyDifficulty = hostDiff;
                                party.setDifficulty(hostDiff);
                            }
                            mpConfirmed = true;
                            mpConfirmedEpoch = party.read().epoch;
                            party.setReady(true);
                            platform::logf(platform::LogParty, "[party] host pressed start (epoch %d)\n", mpConfirmedEpoch);
                            std::fflush(stdout);
                        }
                    } else if (mpSnap.phase == platform::PartyLobby || mpLocked < 0) {
                        mpStatus = "房主还没有定下本窗口能打的曲子";
                        platform::logf(platform::LogParty, "[party] start ignored (no playable song in this window)\n");
                        std::fflush(stdout);
                    } else if (mpMyDifficulty < 0) {
                        mpStatus = "先在手机上选择难度";
                        platform::logf(platform::LogParty, "[party] start ignored (no difficulty picked)\n");
                        std::fflush(stdout);
                    } else {
                        mpConfirmed = true;
                        party.setSeat(platform::PartySeatReady);
                        party.setReady(true);
                        party.setDifficulty(mpMyDifficulty);
                        platform::logf(platform::LogParty, "[party] pressed start, %s (%d)\n",
                            game::difficultyName(mpMyDifficulty), mpMyDifficulty);
                        std::fflush(stdout);
                    }
                }
            }

            // Debug (--party-auto <n>): drive a member window without a mouse -
            // pick that difficulty as soon as the host's song shows up, then
            // press 确定. See the flag's help text.
            if (partyAutoGiven && partyAutoDiff >= 0 && party.active() && !party.isHost()) {
                if (partyAutoMemberAt <= 0.0) {
                    partyAutoMemberAt = uiClock + 1.0; // let the host's song arrive
                } else if (uiClock >= partyAutoMemberAt) {
                    if (mpSnap.phase == platform::PartyLobby || mpLocked < 0) {
                        partyAutoMemberAt = uiClock + 0.5;
                    } else if (mpMyDifficulty < 0) {
                        if (findPartyEntry(mpSnap.musicId, mpSnap.songKey, partyAutoDiff) >= 0) {
                            mpMyDifficulty = partyAutoDiff;
                            party.setDifficulty(mpMyDifficulty);
                            platform::logf(platform::LogParty, "[party] auto difficulty %s (debug)\n",
                                game::difficultyName(mpMyDifficulty));
                            std::fflush(stdout);
                        } else {
                            partyAutoMemberAt = uiClock + 0.5;
                        }
                    } else if (!mpConfirmed && partyAutoStartAt < 0.0) {
                        // Drive the real page: 确定 opens it, the generic block
                        // above presses 开始 once it is up.
                        game::debugRequestFinalConfirm(mpLocked, mpMyDifficulty, selectedVocal,
                            static_cast<float>(uiClock));
                        partyAutoStartAt = uiClock + 1.2;
                        platform::logf(platform::LogParty, "[party] auto-open final page (debug)\n");
                        std::fflush(stdout);
                    }
                }
            }

            // ---- the room: charge, load, go --------------------------------
            // No room screen any more: the host publishes the instant once
            // everybody has confirmed, every window loads its own chart, and the
            // shared QPC instant is what makes them reach chart time 0 together.
            if (party.active()) {
                mpSnap = party.read();
                const bool host = party.isHost();

                // Host: everybody in the round is ready -> open the loading
                // phase. No start instant yet: the host arms it once every
                // window reports its chart decoded (see the arming block below),
                // so the wait is exactly as long as the slowest load instead of
                // a fixed countdown.
                if (host && mpConfirmed && mpConfirmedEpoch == mpSnap.epoch
                    && mpSnap.phase == platform::PartySongLocked && party.allReady()) {
                    party.beginLoading();
                    // QPC, not the frame clock: the load itself happens inside a
                    // frame, so frame time would hide the very thing this is
                    // here to measure.
                    mpChargeStartCounter = platform::PartyLink::nowCounter();
                    platform::logf(platform::LogParty, "[party] all ready -> loading%s\n",
                        party.playerCount() < 2 ? " [solo in the room]" : "");
                    std::fflush(stdout);
                }

                // Everybody: the charge is on -> load this window's chart.
                if (mpSnap.phase == platform::PartyCharging && mpSnap.epoch != mpSeenChargeEpoch) {
                    mpSeenChargeEpoch = mpSnap.epoch;
                    // startCounter == 0 is the loading phase (the instant is not
                    // armed yet) - not a start this window missed. QPC is a big
                    // positive number, so a bare `now >= 0` would bench every
                    // window the moment the room opened the charge.
                    const bool late = mpSnap.startCounter != 0
                        && platform::PartyLink::nowCounter() >= mpSnap.startCounter;
                    if (!host && (!mpConfirmed || late)) {
                        // The room started without this window - it never
                        // confirmed, or it joined after the instant. Sit the
                        // round out instead of dropping into a live that is
                        // already running (and stop holding the start hostage).
                        mpConfirmed = false;
                        party.setSeat(platform::PartySeatLobby);
                        party.setReady(false);
                        mpStatus = late ? "本曲已经开始" : "房主已开始，你未确定";
                        platform::logf(platform::LogParty, "[party] charge skipped (%s)\n",
                            late ? "joined after the start" : "not confirmed");
                        std::fflush(stdout);
                    } else {
                        leadInSec = partyLeadInSec(mpSnap);
                        // The host plays the chart it published (its own
                        // difficulty); a member plays the one it picked, which
                        // the two windows name by canonical index.
                        mpEntryIndex = host ? selected
                                            : findPartyEntry(mpSnap.musicId, mpSnap.songKey, mpMyDifficulty);
                        if (mpEntryIndex < 0 || mpEntryIndex >= static_cast<int>(entries.size())) {
                            mpStatus = "本窗口没有这首曲子";
                            platform::logf(platform::LogParty, "[party] charge failed: chart missing\n");
                            std::fflush(stdout);
                            game::dismissFinalConfirm();
                        } else {
                            mpEntry = entries[static_cast<size_t>(mpEntryIndex)];
                            if (host) {
                                // The host keeps the vocal version it picked in
                                // the song select; a member has no BGM of its
                                // own, so the scan's default is good enough.
                                game::applyVocalVersion(mpEntry, game::availableVocals(mpEntry),
                                    selectedVocal);
                            } else {
                                game::applyDefaultVocal(mpEntry);
                            }
                            // Only the host decodes the BGM (see startSession).
                            if (!startSession(session, mpEntry, renderer, audio, judgement, noteSpeed, error,
                                    host)) {
                                mpStatus = "谱面加载失败";
                                platform::logf(platform::LogParty, "[party] charge failed: %s\n", error.c_str());
                                std::fflush(stdout);
                                error.clear();
                                mpConfirmed = false;
                                party.setReady(false);
                                game::dismissFinalConfirm();
                                // The host's own load failed, so there is no
                                // chart to start: hand the room back to the
                                // lobby instead of leaving it charging for an
                                // instant that would never be armed. The others
                                // read that as 房主放弃本曲 and return to the list.
                                if (host) {
                                    party.releaseSong();
                                }
                            } else {
                                // The run length has to travel with the round:
                                // a member has no track of its own, and without
                                // this it would sit on the result screen
                                // seconds away from the host (see the play
                                // state, which re-reads it every frame).
                                announceTrack();
                                if (host) {
                                    party.publishTrackEnd(trackDurationSec);
                                }
                                mpFollowing = !host;
                                mpClockSynced = false;
                                mpHostPaused = false;
                                mpStartPending = true;
                                loadedCoverPath = session.entry.coverPath;
                                game::dismissFinalConfirm();
                                touches.clear();
                                std::fill(std::begin(keyHeld), std::end(keyHeld), false);
                                lanePress.fill(0.0f);
                                paused = false;
                                resultScheduled = false;
                                resultData = game::ResultData{};
                                songEndBlackout = 0.0f;
                                liveClearBanner.reset();
                                liveClearBannerArmed = false;
                                // The white burst is the cover for exactly this
                                // load (see confirmFlashActive): arm it here,
                                // with nothing for it to load of its own.
                                confirmStartPending = false;
                                confirmWhiteShown = false;
                                confirmFlashActive = true;
                                confirmFlashTime = 0.0f;
                                confirmFlashOrigin = selectConfirmCenter;
                                ui::se(ui::SeStart);
                                rumble(0.90f, 200, "confirm");
                                // Still 准备 until the clock is armed (below),
                                // so the room does not claim this seat is
                                // already playing during the lead-in.
                                party.clearPlayingScore();
                                // Report in: this is the flag the host waits for
                                // before it arms the shared instant (allLoaded).
                                // A window that never gets here simply is not
                                // waited for past the watchdog below.
                                party.setSeat(platform::PartySeatLoaded);
                                platform::logf(platform::LogParty, "[party] chart loaded (%s, %s), waiting for the shared start\n",
                                    mpEntry.susPath.c_str(), mpEntry.difficulty.c_str());
                                std::fflush(stdout);
                            }
                        }
                    }
                }

                // Host: everybody's chart is in -> fix the instant. This is the
                // whole point of the loading phase: the round starts the moment
                // the slowest window is ready, so there is nothing to count
                // down. `mpArmedEpoch` keeps it to one arming per charge (a
                // second write would push the instant forward for ever), and
                // `mpStartPending` means this window's own chart is decoded.
                //
                // The fuse only has to cover one frame on the other windows
                // (16-33ms at their fps), so 0.8s is generous and still reads as
                // "instant". The watchdog is the safety net for a window that
                // never reports in (a failed load, a hung decode): past
                // kPartyLoadTimeoutSec the room goes without it rather than
                // sitting on the song list for ever.
                if (host && mpStartPending && mpSnap.phase == platform::PartyCharging
                    && mpSnap.startCounter == 0 && mpArmedEpoch != mpSnap.epoch) {
                    const bool allIn = party.allLoaded();
                    const double waited = platform::PartyLink::counterToSeconds(
                                              platform::PartyLink::nowCounter())
                        - platform::PartyLink::counterToSeconds(mpChargeStartCounter);
                    const bool stalled = waited > kPartyLoadTimeoutSec;
                    if (allIn || stalled) {
                        mpArmedEpoch = mpSnap.epoch;
                        constexpr double kPartyStartFuseSec = 0.8;
                        party.armStart(platform::PartyLink::nowCounter()
                            + static_cast<Uint64>(
                                kPartyStartFuseSec * platform::PartyLink::counterFrequency()));
                        // The waited-for figure is the number that matters when
                        // the start feels slow: it is the slowest window's load.
                        // It used to be a flat 5.8s whatever the load took.
                        platform::logf(platform::LogParty, "[party] start in %.2fs (%s; the room waited %.2fs for the loads)\n",
                            kPartyStartFuseSec,
                            allIn ? "every chart loaded" : "watchdog: somebody never loaded", waited);
                        std::fflush(stdout);
                    }
                }

                // Everybody: the instant arrived -> go. This is also how a
                // window that joined during the charge falls in on the beat.
                if (mpStartPending && mpSnap.startCounter != 0
                    && platform::PartyLink::nowCounter() >= mpSnap.startCounter) {
                    mpStartPending = false;
                    // The clock is armed on the *shared* counter, so every window
                    // reaches chart time 0 on the same beat (the host's audio clock
                    // is then what the members steer onto, see resolveSongClock).
                    beginSessionClockAt(mpSnap.startCounter);
                    party.setSeat(platform::PartySeatPlaying);
                    // Skip requests are counted per seat and never reset, so the
                    // starting value is this round's baseline: a 跳过 pressed on
                    // the previous run must not fire here.
                    mpSkipSeen = party.skipTotal();
                    if (host) {
                        // The room is live, not loading any more. Every reader
                        // already treats Charging and Running alike (roundOn,
                        // songLocked, the host-song publish), so this is only
                        // about the room telling the truth: Charging is what the
                        // song list keys 准备中… off, and it is also the phase
                        // in which update() suspends the heartbeat reaper (so a
                        // window that dies mid-run now loses its seat instead of
                        // holding it). See Party.hpp.
                        party.setPhase(platform::PartyRunning);
                    }
                    state = AppState::Play;
                    platform::logf(platform::LogParty, "[party] go (lead-in %.1fs, start counter %llu)\n", leadInSec,
                        static_cast<unsigned long long>(mpSnap.startCounter));
                    std::fflush(stdout);
                }
            }

            // Settings card, opened from the musicsetting button (or H).
            drawSettingsCard();
            // 按键映射卡片（演奏页那一行点出来的），画在设置卡片之上。
            drawKeymapCard();
            // 默认歌手卡片（同一个入口，独立一张）。
            drawVocalPrefCard();
            // 日志分类开关（系统页那一行点出来的）。
            drawLogCard();
            // 演奏中点 X / Alt+F4 的确认卡。
            drawCloseAskDialog();
            // 多开的实验性功能确认框（设置卡片里点出来的）。
            drawMultiInstanceAskDialog();
            // 导入用户数据的覆盖确认框（同样是设置卡片里点出来的）。
            drawImportAskDialog();
            // 删除谱面文件的确认框（菜单 编辑 > 删除谱面文件 / 曲目右键）。
            drawDeleteAskDialog();
            // 多人游玩刚打开时问的那句「立即重启？」。
            drawRestartAskDialog();
            // Headless check: dump the song list shortly after startup. An
            // explicit --screenshot-time overrides the default 1.2s here as
            // well, which is how a scroll / animation is let to settle first.
            if (!screenshotPath.empty()) {
                const double shotAt = screenshotTimeGiven ? std::max(0.5, screenshotTimeSec) : 1.2;
                if (uiClock > shotAt) {
                    wantScreenshot = true;
                }
            }
        } else if (state == AppState::Play) {
            // ----------------------------------------------------------
            // Playing
            // ----------------------------------------------------------
            const double songTime = songClock();
            audio.update();
            const float outputTime = static_cast<float>(songTime + leadInSec);

            // 多人游玩: somebody pressed 跳过 on the opening card. The press only
            // recorded a request (see skipIntro), and the host is the one who can
            // honour it - its chart clock is what every other window follows, so
            // its jump carries the whole room with it. The host's own press takes
            // this path too, one frame later.
            if (party.active()) {
                const int skipTotal = party.skipTotal();
                if (skipTotal < mpSkipSeen) {
                    mpSkipSeen = skipTotal; // a seat was reclaimed: the sum went back down
                } else if (skipTotal > mpSkipSeen) {
                    mpSkipSeen = skipTotal;
                    if (party.isHost() && !paused && introSkipAvailable()) {
                        performIntroSkip();
                    }
                }
            }

            // 多人游玩: the room can move on while this window is playing. The
            // host's 放弃 / 重试 on its pause dialog hands the room back to the
            // lobby (phase Lobby + a new epoch) - without watching for that, a
            // member would keep playing a live nobody is timing any more and
            // never come back to the list.
            if (party.active() && !party.isHost()) {
                const platform::PartyState snap = party.read();
                if (snap.phase == platform::PartyLobby && mpSeenChargeEpoch >= 0
                    && snap.epoch != mpSeenChargeEpoch) {
                    // ... but the host dropping to the lobby right after a live is
                    // the *result* hand-over, not a give-up: it puts its own seat
                    // on 结算中 first. Both windows switch on the same chart time
                    // but not in the same frame, so without this check the one
                    // that is a frame behind would be yanked to the song select
                    // instead of its own result screen.
                    bool hostFinished = false;
                    for (const platform::PartyPlayer& player : party.players()) {
                        if (player.host && player.seat == platform::PartySeatResult) {
                            hostFinished = true;
                            break;
                        }
                    }
                    if (!hostFinished) {
                        party.setSeat(platform::PartySeatLobby);
                        party.setReady(false);
                        mpConfirmed = false;
                        leaveLiveForRoom("房主已放弃本曲");
                    }
                }
            }

            // 多人游玩 member: the run length comes from the host. This window
            // has no BGM, so its own guess would be the chart's last note -
            // seconds away from the host's track, which is what the result
            // screen switches on. Read every frame: the host publishes it right
            // after it loads, i.e. possibly after this window got here.
            if (party.active() && !party.isHost()) {
                const double sharedEnd = party.readTrackEnd();
                if (sharedEnd > 1.0 && std::fabs(sharedEnd - trackDurationSec) > 0.05) {
                    trackDurationSec = sharedEnd;
                    platform::logf(platform::LogParty, "[party] run length from the host: %.2fs\n", sharedEnd);
                    std::fflush(stdout);
                }
            }

            // Report to Windows: SMTC position + taskbar button progress.
            // 多人游玩: only the host owns the live as far as Windows is
            // concerned (see announceTrack).
            const bool smtcHere = !party.active() || party.isHost();
            if (userSettings.reportSmtc && smtcHere) {
                systemMedia.updatePlayback(true, paused, songTime, trackDurationSec);
            }
            if (smtcHere) {
                systemMedia.setTaskbarProgress(
                    trackDurationSec > 1.0 ? songTime / trackDurationSec : -1.0, paused);
            }

            // Debug (`--test-restart`): replay "give up -> pick another song"
            // in the middle of a run, i.e. a second loadMusic() on a live
            // engine. This is the sequence that used to freeze the process.
            if (testRestart && !restartDone && !entries.empty() && songTime >= restartAtSec) {
                restartDone = true;
                platform::logf(platform::LogSystem, "[restart] give up at %.2fs, loading another chart\n", songTime);
                std::fflush(stdout);
                audio.stopMusic();
                audio.setHoldLoop(false, false, 0.0f);
                touches.clear();
                std::fill(std::begin(keyHeld), std::end(keyHeld), false);
                lanePress.fill(0.0f);
                judgement.reset();
                const int next = (restartIndex + 1) % static_cast<int>(entries.size());
                if (startSession(session, entries[static_cast<size_t>(next)], renderer, audio, judgement,
                        noteSpeed, error)) {
                restartIndex = next;
                announceTrack();
                beginSessionClock();
                lastSeenJudgeTime = -100.0f;
                hudState = game::HudState{};
                    platform::logf(platform::LogSystem, "[restart] second session started ok (music=%s)\n",
                        entries[static_cast<size_t>(next)].bgmPath.c_str());
                    std::fflush(stdout);
                } else {
                    std::fprintf(stderr, "[restart] failed: %s\n", error.c_str());
                    reportLoadFailure(entries[static_cast<size_t>(next)]);
                    error.clear();
                }
            }

            std::vector<float> holdLanes;
            for (int lane = 0; lane < 12; ++lane) {
                if (keyHeld[lane]) {
                    holdLanes.push_back(keyLanePos(lane));
                }
            }
            for (const auto& track : touches) {
                holdLanes.push_back(track.lanePos);
            }
            // Debug (`--test-hits`): hold every hold note's lane for its whole
            // duration so the hold tail / break logic can be exercised
            // headlessly (no input can be injected into the preview window).
            static std::vector<std::pair<float, double>> simHolds; // lane, end time
            if (testHits && !autoPlay) {
                simHolds.erase(std::remove_if(simHolds.begin(), simHolds.end(),
                                   [&](const std::pair<float, double>& hold) { return hold.second < songTime; }),
                    simHolds.end());
                const float* events = core_api::getHitEventBuffer();
                const int eventCount = core_api::getHitEventCount();
                for (int i = 0; i < eventCount; ++i) {
                    const float* ev = events + i * 7;
                    if (ev[0] > songTime + 0.05f) {
                        break;
                    }
                    if (static_cast<int>(std::lround(ev[3])) != 5 || ev[5] < songTime) {
                        continue;
                    }
                    bool known = false;
                    for (const auto& hold : simHolds) {
                        if (std::fabs(hold.first - ev[1]) < 0.01f && std::fabs(hold.second - ev[5]) < 0.01) {
                            known = true;
                            break;
                        }
                    }
                    if (!known) {
                        simHolds.emplace_back(ev[1], static_cast<double>(ev[5]));
                    }
                }
                for (const auto& hold : simHolds) {
                    holdLanes.push_back(hold.first);
                }
            }
            // 无头验证（2026-11-07）：CPSEKAI_SEEK_TEST=<秒> 在一局开始 1 秒后
            // 把整局跳到那个位置，用来确认音频 / 谱面 / 判定统计真的同步跳了。
            {
                static const char* seekTestEnv = std::getenv("CPSEKAI_SEEK_TEST");
                static bool seekTestDone = false;
                if (seekTestEnv != nullptr && !seekTestDone && songTime >= 1.0
                    && trackDurationSec > 1.0 && !party.active()) {
                    seekTestDone = true;
                    platform::logf(platform::LogPlay, "[seek-test] asking for %.2fs\n",
                        std::atof(seekTestEnv));
                    seekPlayback(std::atof(seekTestEnv));
                    platform::logf(platform::LogPlay, "[seek-test] clock now %.2fs\n", songClock());
                }
            }
            judgement.setHoldLanes(holdLanes);
            // Autoplay is runtime-switchable (settings card), so keep the
            // judgement engine and the core's effect timeline in sync here.
            judgement.setAutoPlay(autoPlay);
            core_api::setEffectAutoplay(autoPlay);
            judgement.update(static_cast<float>(songTime));

            // Rumble flavours (settings > 判定 > 震动). Checked here, after the
            // event pump has already fed this frame's taps / flicks into the
            // engine, so one kick per note - never one per frame.
            // 绝赞 is the chart's own critical flag (SUS flags & 1).
            {
                const game::JudgementStats& jst = judgement.stats();
                const bool flick = jst.flickHitCount > lastRumbleFlicks;
                const bool critical = jst.criticalHitCount > lastRumbleCriticals;
                lastRumbleFlicks = jst.flickHitCount;
                lastRumbleCriticals = jst.criticalHitCount;
                // A chord can tick both boxes in one frame; 绝赞 wins so the pad
                // gets one kick instead of two overlapping ones.
                if (critical && userSettings.rumbleCritical) {
                    rumble(0.55f, 65, "critical-hit");
                } else if (flick && userSettings.rumbleFlick) {
                    rumble(0.50f, 55, "flick-hit");
                }
                if (jst.miss > lastRumbleMisses) {
                    lastRumbleMisses = jst.miss;
                    if (userSettings.rumbleMiss) {
                        rumble(0.75f, 95, "miss");
                    }
                }
            }

            // Long notes the player let go of too early keep scrolling but are
            // drawn washed out by the core until the lane is held again (pjsk).
            // Cheap: at most a handful of holds, republished every frame.
            std::vector<float> dimmedHoldKeys;
            judgement.appendDimmedHoldKeys(dimmedHoldKeys);
            core_api::setDimmedHolds(dimmedHoldKeys);

            // CppSekai: notes the player hit vanish from the field at the hit
            // itself, while missed notes keep falling past the judgement line
            // until they are off screen (pjsk). Publish the hit event indices
            // the judgement engine resolved as hits since last frame, and the
            // holds whose start was never hit so their bodies scroll past
            // instead of parking. Nothing is published in autoplay - there the
            // core keeps the upstream "vanish at the line" preview look.
            if (!autoPlay) {
                const std::vector<int>& hitIndices = judgement.hitEventIndices();
                while (s_hitPublishCursor < hitIndices.size()) {
                    core_api::markNoteHit(hitIndices[s_hitPublishCursor]);
                    ++s_hitPublishCursor;
                }
            }
            // Published in both modes, and every frame: in autoplay the list is
            // empty, which is exactly what the renderer needs to hear - a
            // preview that publishes nothing keeps whatever the *previous* run
            // left in the core, and would draw those holds as dropped.
            {
                const std::vector<float>& missed = judgement.missedHoldKeys();
                static std::size_t lastMissedKeys = 0;
                if (missed.size() != lastMissedKeys) {
                    lastMissedKeys = missed.size();
                    platform::logf(platform::LogPlay, "[hold] %d long note(s) now marked missed\n",
                        static_cast<int>(missed.size() / 2));
                    std::fflush(stdout);
                }
                core_api::setMissedHolds(missed);
            }

            // Debug (`--test-hits`): tap every upcoming note through the normal
            // judgement path, so the whole hit-effect chain can be checked in a
            // headless screenshot (where no input can be injected).
            if (testHits && !autoPlay) {
                static int testCursor = 0;
                static double testPrevTime = -100.0;
                if (songTime + 0.3 < testPrevTime) {
                    testCursor = 0; // seeked back / restarted
                }
                testPrevTime = songTime;
                const float* events = core_api::getHitEventBuffer();
                const int eventCount = core_api::getHitEventCount();
                while (testCursor < eventCount && events[testCursor * 7] <= songTime + 0.02) {
                    const float* event = events + testCursor * 7;
                    const int kind = static_cast<int>(std::lround(event[3]));
                    const int flickDir = (static_cast<int>(event[4]) >> 1) & 3;
                    if (kind == 0 || kind == 1) {
                        judgement.tap(event[1], static_cast<float>(songTime), false, 0.8f);
                    } else if (kind == 2) {
                        judgement.flick(event[1], static_cast<float>(songTime),
                            flickDir == 0 ? game::FlickUp : static_cast<game::FlickDir>(flickDir), 0.8f);
                    }
                    ++testCursor;
                }
            }

            // Fade to black as the track runs out; the result screen inherits this
            // value and lifts it (see the transition overlays at the end of the
            // frame). Starting a little before the end means the hand-over happens
            // on a black screen instead of a hard cut.
            //
            // Measured against the same end the result triggers on (including the
            // --result-at debug override), so the fade always leads into the switch.
            //
            // A cleared run takes a detour first: the "LIVE CLEAR!" banner owns the
            // screen for 1.5 s and drives the blackout itself (it only starts at
            // 1.25 s into the banner, otherwise the fade would swallow the letters).
            // A failed run has no banner and keeps the plain fade.
            // kLiveClearDelaySec lives next to announceTrack: the trigger and the
            // startup log have to agree on it.
            const double naturalEnd = trackDurationSec - 0.15;
            // trackDurationSec is the **BGM's** length (announceTrack prefers
            // audio.musicDurationSec()), and the official mp3s run well past the last
            // note, so waiting for it puts LIVE CLEAR on screen long after the chart
            // ended (user report 2026-11-01: the banner belongs right after the last
            // note is judged). The chart's own end comes from core's maxTicks; take
            // whichever is earlier. `--result-at` still wins over both.
            const double chartEnd = core_api::getChartEndTimeSec();
            const double effectiveEnd = resultAtSec > 0.0
                ? resultAtSec
                : (chartEnd > 1.0 ? std::min(naturalEnd, chartEnd + kLiveClearDelaySec)
                                  : naturalEnd);
            // 2026-11-01：**不看血量**。原版不论打成什么样，最后一个音符判完就出
            // LIVE CLEAR；原来这里要求 life > 0，掉血掉光的局就没有横幅、直接
            // 黑场进结算，用户要的是统一。（clearedSoFar 随之没用了：它唯一的
            // 消费者是下面的普通黑场分支，那个分支 2026-11-03 已删。）
            if (state == AppState::Play && trackDurationSec > 1.0 && !liveClearBannerArmed
                && !resultScheduled && songTime >= effectiveEnd) {
                liveClearBannerArmed = true;
                liveClearBannerAtSec = static_cast<float>(songTime);
                liveClearBanner.start();
                // Says which of the two ends won - a chart that ends much earlier
                // than the track is exactly what this change is about.
                platform::logf(platform::LogPlay, "[play] LIVE CLEAR at %.2fs (chart end %.2fs, track %.2fs, trigger %.2fs)\n",
                    songTime, chartEnd, trackDurationSec, effectiveEnd);
                std::fflush(stdout);
                // The sting that ships with the effect (assets/se/LIVE_CLEAR.mp3).
                // Played straight off the banner, not through ui::se: that queue is
                // for widget feedback and would drop this on any frame where a
                // widget also fired.
                audio.playUiSe(platform::AudioEngine::UiSeLiveClear, 0.8f);
            }
            // 横幅的时间轴（出现后过了多少秒）。歌末那一刀挂在这上面：
            //   bannerFadeStart = max(横幅播完 1.5 s, 歌末前 kSongEndFadeSec)
            // 也就是"横幅没播完不许黑"、"歌没到最后几秒也不许黑"，两者取晚的。
            const float bannerT = liveClearBannerArmed ? liveClearBanner.time() : 0.0f;
            const float bannerFadeStart = std::max(game::LiveClearBanner::kDuration,
                static_cast<float>(naturalEnd) - liveClearBannerAtSec - kSongEndFadeSec);
            const float bannerFadeEnd = bannerFadeStart + kSongEndFadeSec;
            if (trackDurationSec > 1.0) {
                if (liveClearBannerArmed) {
                    // 横幅只负责把舞台压到 scrim（字要看清），**全黑推迟到歌末**
                    // （2026-11-01）：横幅出现时歌往往还有几十秒，原来它 1.4 s 就
                    // 黑透，于是 LIVE CLEAR 之后再没东西可看。现在两段各管一段：
                    //   scrim  —— 横幅一出现就压下去，一直保持
                    //   全黑  —— 从 bannerFadeStart 起算，kSongEndFadeSec 秒推到 1，
                    //            推满才切结算（见下面的 resultDue），Result 再用
                    //            0.6 s 把这层黑抬起来 = 第一屏是渐亮的
                    //
                    // ⚠ 这里必须是**赋值**，不能 max 保留旧值（2026-11-03 修
                    // "血量扣完横幅像没播"）：血量归零的局在横幅 armed 之前，
                    // 下面的普通黑场分支已经把 songEndBlackout 推到 1；armed 之后再
                    // max(banner 黑场, u)，那个 1 就永远压着横幅 —— 字落在全黑上，
                    // 观感是"LIVE CLEAR 播了一下就没了"。cleared 局没有那个分支，
                    // 所以只有失败局能看见。横幅 armed 之后黑场完全归它管。
                    const float u = std::clamp(
                        (bannerT - bannerFadeStart) / kSongEndFadeSec, 0.0f, 1.0f);
                    songEndBlackout = std::max(liveClearBanner.blackout(), u);
                }
                // （曾经的 `else if (!clearedSoFar)` 普通黑场已删：2026-11-01 起失败局
                // 也播横幅，这段提前 1 s 推黑的老逻辑只剩一个作用 —— 把画面推进全黑，
                // 让紧接着出现的横幅落在黑屏上。切结算前的黑透由上面的 u 曲线保证，
                // summary 的 fromBlack 不受影响。）
            }

            // ----------------------------------------------------------
            // Song finished -> result screen. The music is cut here (the
            // chart keeps running past the last note while the track plays
            // out), then the result screen takes over with its own clock.
            // ----------------------------------------------------------
            // 2026-11-01：切场不再等横幅播完 —— 用户要的是「LIVE CLEAR 一直挂到
            // 歌放完」，所以跟着音乐走（naturalEnd）。到那儿黑场已经是 1，切过去的
            // 那一帧就是全黑，Result 用 0.6 s 把黑抬起来，第一屏因此是渐亮的。
            // 两个条件都要满足：歌放完了，**并且**横幅自己也播够了 1.5 s。
            // 后者只在"最后一个音符离歌末不到 1.5 s"的谱面上起作用 —— 否则
            // 字还没落位就黑屏切走了。
            // 横幅"播完"= 已经黑透（bannerFadeEnd 是黑场推到 1 的时刻）。
            const bool bannerFinished = !liveClearBannerArmed || bannerT >= bannerFadeEnd;
            const bool songOver = resultAtSec > 0.0 ? songTime >= resultAtSec : songTime >= naturalEnd;
            const bool resultDue = state == AppState::Play && trackDurationSec > 1.0
                && songOver && bannerFinished;
            if (resultDue && !resultScheduled) {
                resultScheduled = true;
                const auto& st = judgement.stats();
                // Record CLEAR / FULL COMBO right here, not a moment earlier:
                // this is the first point where the run is really over, so the
                // life bar has seen the last of the chart's auto-misses (their
                // window runs past the final note), and it is the exact
                // snapshot the result screen below draws.
                //
                // CLEAR = got through the song alive. Ending with the life bar
                // at 0 is a failed live and must not leave a clear mark - this
                // is why every song played to the end used to come back
                // cleared. A full combo needs the run to count in the first
                // place: hold breaks drain life without a MISS, so miss == 0
                // alone can still end at 0 life.
                // Fresh each run: a `--auto` preview never banks exp, and the
                // result screen must not show the previous song's gain.
                resultExpGain = 0;
                resultRankUps = 0;
                // 自动演出（设置里的「自动演出」）**照给经验**：官方 AUTO LIVE 是能拿
                // 奖励的（代价是消耗 Live 加成，我们这套没有加成系统）。但它**不写谱面
                // 成绩** —— AUTO 是全程 PERFECT，把 cleared / FullCombo / 最高分写进去
                // 等于把记录本作废。命令行的 `--auto` 连经验也不给：那是给人看谱面用的
                // 预览，跑几遍就把等级刷上去不是它的用途（和 `--flick-log` 那类
                // "本次运行不写档案"的开关同一个规矩）。
                const bool autoRun = autoPlay;
                const bool banksRun = !autoRun || !autoplayGiven;
                if (banksRun && !session.scoreRecorded && songTime >= trackDurationSec - 0.25) {
                    session.scoreRecorded = true;
                    const bool cleared = st.life > 0.0f;
                    const bool fullCombo = cleared && st.miss == 0;
                    // ALL PERFECT: 满 combo 且一个 GREAT/GOOD/BAD 都没有。同一套判据
                    // 结算页用（下面 resultData / 多人 mine 都这么算），筛选弹窗的
                    // 「未AP」也读这个位，三处必须一致。
                    const bool allPerfect = fullCombo && st.great == 0 && st.good == 0 && st.bad == 0;
                    const std::string key = game::scoreKey(session.entry);
                    // Keep the old best for the result screen's 最高得分 /
                    // 新纪录! before the merge below overwrites it. Read with
                    // find() rather than scores[key]: the subscript operator
                    // *creates* an empty record, and an autoplay run has no
                    // business leaving one behind in the save.
                    const auto prevIt = scores.find(key);
                    const game::ScoreRecord prevRecord =
                        prevIt != scores.end() ? prevIt->second : game::ScoreRecord{};
                    resultPreviousBest = prevRecord.bestScore;
                    if (!autoRun) {
                        scores[key] = game::mergeScore(prevRecord, cleared, fullCombo, allPerfect, st.score);
                    }
                    // Player rank: an official live grants the score-rank exp
                    // times the 演出能量 (ライブボーナス) multiplier. Same score-rank
                    // call the result screen makes, so the badge and the exp can
                    // never disagree.
                    const game::ScoreRank sr = game::scoreRankAndBar(st.score, judgement.chartRating());
                    resultExpGain = static_cast<int>(game::scoreRankExp(sr.rank)
                        * game::liveBonusExpMultiplier(userSettings.liveBonus));
                    resultRankUps = game::addPlayerExp(account, resultExpGain);
                    ++account.plays;
                    account.totalScore += st.score;
                    if (!autoRun) {
                        refreshEntryFlags();
                    }
                    persistUserData();
                    platform::logf(platform::LogPlay, "[score] %s %s%s (life=%.0f/%.0f) (%s)\n", key.c_str(),
                        cleared ? "cleared" : "failed", fullCombo ? " (full combo)" : "",
                        static_cast<double>(st.life), static_cast<double>(game::kMaxLife),
                        userDataFile.c_str());
                    platform::logf(platform::LogPlay, "[rank] %c +%d exp -> rank %d (%d/%d)%s\n", sr.rank, resultExpGain,
                        account.rank, static_cast<int>(account.exp),
                        static_cast<int>(game::expToNextRank(account.rank)),
                        resultRankUps > 0 ? " (rank up)" : "");
                    std::fflush(stdout);
                }
                resultData = buildResultData(session.intro, session.entry, st,
                    resultPreviousBest, judgement.chartRating(), account, resultExpGain, resultRankUps);
                if (autoRun) {
                    // 自动演出没写成绩，别让结算喊「新纪录!」（分数比旧记录高很正常：
                    // 这局是自动打的）。
                    resultData.newRecord = false;
                }
                audio.setHoldLoop(false, false, 0.0f);
                audio.stopMusic();
                touches.clear();
                std::fill(std::begin(keyHeld), std::end(keyHeld), false);
                lanePress.fill(0.0f);
                paused = false;
                countdownActive = false;
                systemMedia.setTaskbarProgress(-1.0, false);
                if (partyUsable()) {
                    // The live is over for this window. The host hands the room
                    // back to the lobby (which is also what re-arms the next
                    // round: see the song-select branch) so the others stop
                    // following a clock that is about to stop; everybody shows
                    // up as 结算中.
                    //
                    // Publish the final numbers *first*: the multi result screen
                    // is drawn from these rows, and the host decides MVP /
                    // SUPER STAR out of them (see PartyLink::decideAwards). The
                    // rule mirrors buildResultData's so the card and the local
                    // summary can never disagree about who cleared / full-combo'd.
                    platform::PartyResult mine;
                    mine.perfect = st.perfect;
                    mine.great = st.great;
                    mine.good = st.good;
                    mine.bad = st.bad;
                    mine.miss = st.miss;
                    mine.maxCombo = st.maxCombo;
                    mine.score = st.score;
                    mine.life = game::kMaxLife > 0.0f ? st.life / game::kMaxLife : 0.0f;
                    mine.cleared = st.life > 0.0f;
                    mine.fullCombo = mine.cleared && st.miss == 0;
                    mine.allPerfect = mine.fullCombo && st.great == 0 && st.good == 0 && st.bad == 0;
                    party.publishResult(mine);
                    party.setHostPaused(false);
                    party.setSeat(platform::PartySeatResult);
                    if (party.isHost()) {
                        party.releaseSong();
                    }
                    // Nobody is following anybody outside a live: the follower
                    // is (re)armed when the next charge loads the chart.
                    mpFollowing = false;
                    mpHostPaused = false;
                }
                state = AppState::Result;
                resultShownAt = uiClock;
                resultSeStage = 0;
                platform::logf(platform::LogPlay, "[result] shown (score=%.0f best=%.0f newRecord=%d)\n",
                    resultData.score, resultData.highScore, resultData.newRecord ? 1 : 0);
                std::fflush(stdout);
            }

            // Hold loop SE: loop while a hold is being tracked (anyActiveHold
            // goes false as soon as the hold ends or the lane is released).
            // `state == Play` is not redundant: this block also runs on the very
            // frame the result transition above flipped the state, and a hold the
            // chart never ends - 11003（踏步、出发）红谱最后那条长条只有起点、没有
            // 结束标记 - would otherwise be armed *right after* that transition
            // stopped it, and then never stopped again (this whole branch is
            // skipped once the state is Result). Symptom: 那条 hold 的循环音一直响
            // 到结算画面甚至回到主界面。
            {
                bool holdCritical = false;
                const bool holding = state == AppState::Play && !paused
                    && judgement.anyActiveHold(&holdCritical);
                // 0.70: the upstream overlay player's hold-loop level.
                audio.setHoldLoop(holding, holdCritical, seVolume * 0.70f);
            }

            // ----------------------------------------------------------
            // Lane highlight: hover (mouse) + press (keys / touches)
            // ----------------------------------------------------------
            int mouseX = 0;
            int mouseY = 0;
            laneHover.fill(0.0f);
            if (SDL_GetMouseState(&mouseX, &mouseY) != 0 && !autoPlay) {
                // Polled straight from SDL, so it is still in window pixels.
                toGamePoint(mouseX, mouseY);
                const float clipX = (static_cast<float>(mouseX) / static_cast<float>(windowW)) * 2.0f - 1.0f;
                const float clipY = 1.0f - (static_cast<float>(mouseY) / static_cast<float>(windowH)) * 2.0f;
                const float worldY = renderer.clipToWorldY(clipY);
                if (worldY > 0.12f && worldY < 1.35f) {
                    const float lanePos = renderer.clipToWorldX(clipX) / worldY;
                    if (lanePos > -6.2f && lanePos < 6.2f) {
                        laneHover[static_cast<size_t>(laneIndexFromPos(lanePos))] = 0.42f;
                    }
                }
            }
            // Touch hover: every active pointer (finger or mouse pointer)
            // lights the lane it is currently over, so dragging a finger
            // around the field lights the lanes up as it moves. SDL's
            // synthesized mouse position only follows the primary finger,
            // which is why the tracks are the source of truth here.
            for (const TouchTrack& track : touches) {
                const size_t idx = static_cast<size_t>(laneIndexFromPos(track.lastLanePos));
                laneHover[idx] = std::max(laneHover[idx], 0.42f);
            }

            std::vector<platform::Renderer::LaneGlow> glows;
            for (int lane = 0; lane < LANE_COUNT; ++lane) {
                lanePress[static_cast<size_t>(lane)] = std::max(0.0f, lanePress[static_cast<size_t>(lane)] - frameDelta * 3.2f);
                const bool held = lane < 12 && keyHeld[lane];
                if (held) {
                    lanePress[static_cast<size_t>(lane)] = std::max(lanePress[static_cast<size_t>(lane)], 0.85f);
                }
                float intensity = lanePress[static_cast<size_t>(lane)];
                for (const auto& track : touches) {
                    if (track.laneIndex == lane) {
                        intensity = std::max(intensity, 0.95f);
                    }
                }
                intensity = std::max(intensity, laneHover[static_cast<size_t>(lane)]);
                if (intensity > 0.01f) {
                    glows.push_back(platform::Renderer::LaneGlow{keyLanePos(lane), 0.5f, intensity});
                }
            }
            renderer.setLaneGlows(glows);

            // ----------------------------------------------------------
            // HUD state; the judge text only triggers on real hits.
            // ----------------------------------------------------------
            const auto& stats = judgement.stats();
            hudState.score = stats.score;
            hudState.combo = stats.combo;
            const game::ScoreRank rank = game::scoreRankAndBar(stats.score, judgement.chartRating());
            hudState.rank = rank.rank;
            hudState.scoreBarRatio = rank.bar;
            // 没接上的 hold 让 MISS 常驻（原作行为，见 JudgementStats::pinMiss）。
            hudState.holdMissPinned = stats.pinMiss;
            if (stats.lastJudgeTimeSec != lastSeenJudgeTime) {
                lastSeenJudgeTime = stats.lastJudgeTimeSec;
                hudState.lastJudge = stats.lastJudge;
                hudState.lastJudgeAtSec = stats.lastJudgeTimeSec;
                // Floating "+N" beside the score panel: the delta this
                // judgement paid, keyed to the note's own chart time so the
                // animation freezes with the clock.
                hudState.scoreDelta = stats.lastScoreDelta;
                hudState.scoreDeltaAtSec = stats.scoreDeltaAtSec;
                if (autoPlay) {
                    // Autoplay: burst effects come from the core's own
                    // timeline, but nothing else plays the hit SE (the input
                    // paths never fire). Ticks stay silent - the hold loop SE
                    // covers the sustain.
                    if (static_cast<int>(std::lround(stats.lastHitKind)) <= 3) {
                        playHitSe(audio, judgement, seVolume);
                    }
                } else {
                    // Original hit effect: the chart core's own particle system,
                    // played **once per judged note of this frame** (same sprites
                    // and timings the autoplay preview uses).
                    //
                    // 2026-11-01：原来只用 lastHit* 播一次 —— 那只描述这一帧的
                    // **最后一个** note，所以双押 / 三押（两根手指、同一帧判完）
                    // 只冒一个特效。用户报的就是"双押 flick 两个都判对、只出一个
                    // 特效"，Auto 不缺是因为它走核心自己的时间轴。
                    for (const game::JudgementStats::FreshHit& hit : judgement.freshHits()) {
                        core_api::triggerNoteEffect(hit.center, hit.width, hit.timeSec,
                            static_cast<int>(std::lround(hit.kind)), hit.critical,
                            static_cast<int>(hit.flickDir), hit.friction);
                    }
                }
            }
            // 队列每帧都要清：不是每次判定都会走到上面的分支（Auto 的命中也在
            // 队列里），残留会让下一帧重播同一个特效。
            judgement.freshHits().clear();
            hudState.lifeRatio = judgement.lifeRatio();
            // The digits show the raw pool (5000 stays 5000); the bar keeps the
            // 0..1 ratio. See game/Hud.hpp.
            hudState.lifeValue = stats.life;
            hudState.autoJudge = autoPlay;

            // 多人游玩: hand this window's live numbers to the room, so the other
            // windows can put them on screen (a plain store into the shared
            // page - the reader sees it on its next frame).
            if (party.active()) {
                party.setPlayingScore(hudState.score, hudState.combo, hudState.lifeRatio);
                // 团队分条（原作 MultiScoreView，prefab 1226）：多人时顶部
                // 分数面板的数字是**全队合计**（UpdateScore 传 LiveScore[]
                // 自己求和），条的比例尺也是团队版（MultiLiveScoreData 的
                // S/A/B/C 四档）。我们拿不到原作每首歌的团队阈值表，用等效
                // 近似：数字 = Σ 全队；条与评级字母按「人均分」过单人公式
                // —— 等价于阈值 × 人数，别复用单人刻度直接填 Σ。
                const std::vector<platform::PartyPlayer> teamPlayers = party.players();
                double teamScore = 0.0;
                int teamCount = 0;
                for (const platform::PartyPlayer& p : teamPlayers) {
                    teamScore += p.score;
                    teamCount += 1;
                }
                if (teamCount > 0) {
                    hudState.score = teamScore;
                    const game::ScoreRank teamRank =
                        game::scoreRankAndBar(teamScore / teamCount, judgement.chartRating());
                    hudState.rank = teamRank.rank;
                    hudState.scoreBarRatio = teamRank.bar;
                }
            }

            // Damage vignette state: any life drop *flashes* the corners.
            // Assign, never accumulate - a long bad streak must not build up a
            // permanent black screen (life at 0 is the only thing that keeps it
            // on, and that is handled where it is drawn).
            if (stats.life < lastSeenLife - 0.5f) {
                damageVignette = 1.0f;
            }
            lastSeenLife = stats.life;
            damageVignette = std::max(0.0f, damageVignette - frameDelta / 0.42f);

            // Debug (`--judge-frame N`): freeze the judge text on frame N of
            // its 60fps pop-in so the animation can be checked from a headless
            // screenshot, where no input can be injected.
            if (judgeAnimFrame >= 0) {
                hudState.lastJudge = game::Judge::Perfect;
                hudState.lastJudgeAtSec =
                    static_cast<float>(songTime) - static_cast<float>(judgeAnimFrame) / 60.0f;
            }

            // ----------------------------------------------------------
            // Song stage: this song's jacket projected into the stage screens
            // (game/StageBackground.cpp, ported from the upstream generator).
            // A CPU composite of the whole plate, so it is done once per
            // jacket, not per frame.
            // ----------------------------------------------------------
            if (session.entry.coverPath != stageBackgroundFor) {
                stageBackgroundFor = session.entry.coverPath;
                int plateW = 0;
                int plateH = 0;
                std::vector<std::uint8_t> plate;
                if (!session.entry.coverPath.empty()) {
                    const auto buildStart = std::chrono::steady_clock::now();
                    // overlay_opt/bggen/v3 是 2048x1168 原图的 1024x584 版本
                    // （888 KB vs 3.2 MB）。拼贴坐标按加载尺寸缩放，见
                    // StageBackground.cpp 的 kPlateW / quadScaleX。
                    plate = game::buildStageBackground(baseDir + "assets/mmw/overlay_opt/bggen/v3",
                        session.entry.coverPath, plateW, plateH);
                    const auto buildMs = std::chrono::duration_cast<std::chrono::milliseconds>(
                        std::chrono::steady_clock::now() - buildStart)
                                             .count();
                    platform::logf(platform::LogPlay, "[stage] %s plate %dx%d in %lld ms\n", plate.empty() ? "no" : "built",
                        plateW, plateH, static_cast<long long>(buildMs));
                    std::fflush(stdout);
                }
                if (!dumpStageBgPath.empty() && !plate.empty()) {
                    stbi_write_png(dumpStageBgPath.c_str(), plateW, plateH, 4, plate.data(), plateW * 4);
                    platform::logf(platform::LogPlay, "[stage] wrote %s\n", dumpStageBgPath.c_str());
                    std::fflush(stdout);
                }
                renderer.setSongBackground(plate.empty() ? nullptr : plate.data(), plateW, plateH, error);
                error.clear();
            }


            // ----------------------------------------------------------
            // 2D MV（设置 > 演出 > MV = 2D MV）
            //
            // 盘上放的是这首歌的 2D MV：镜像现在给 H.264 `.mp4`，老下载是
            // Sofdec2 `.usm`（里面一条 mpeg1 视频流、没有音频）。两种都由
            // VideoPlayer 用裁剪过的 ffmpeg 解成 RGBA 再传纹理。
            // 路径约定：<谱面目录>/mv/<id4>.mp4|.usm（chartdl 下的就是这里）。
            // Sonolus 曲包自带的 MV 优先：导入时解包出来的那份（entry.mvPath，
            // manifest 的 videoFileName），社区谱没有 musicId，走不到约定那条路。
            // ----------------------------------------------------------
            if (userSettings.mvMode == 2) {
                if (mvOpenedFor != session.entry.susPath) {
                    mvOpenedFor = session.entry.susPath;
                    mvPlayer.close();
                    mvShownFrame = -1;
                    mvTooHeavy = false;
                    std::filesystem::path mvFile;
                    std::string mvMissing; // why there is no MV, for the log
                    {
                        std::error_code mvEc;
                        if (!session.entry.mvPath.empty()) {
                            // Sonolus 曲包自带的 2D MV：导入时解包进 .imported/
                            // 的那一份（manifest 的 videoFileName），不走
                            // mv/<id4>.* 那套约定 —— 社区谱没有 musicId。
                            const std::filesystem::path candidate =
                                std::filesystem::path(path_utf8::widen(session.entry.mvPath));
                            if (std::filesystem::exists(candidate, mvEc)) {
                                mvFile = candidate;
                            } else {
                                mvMissing = "package video missing: " + session.entry.mvPath;
                            }
                        }
                        if (mvFile.empty() && session.entry.musicId > 0) {
                            char id4[8] = {0};
                            std::snprintf(id4, sizeof(id4), "%04d", session.entry.musicId);
                            // chartdl 下两种版本：原曲 mv/<id4>.*、セカイ mv/<id4>_sekai.*。
                            // 优先原曲（原作 2D 模式默认也是 original），没有再退セカイ。
                            // 扩展名先 .mp4 再 .usm：镜像在 2026-12-03 把 2D MV 从
                            // Sofdec2 .usm 换成了 H.264 .mp4，老的 .usm 仍然能播。
                            const std::filesystem::path mvDir =
                                std::filesystem::path(path_utf8::widen(session.entry.susPath))
                                    .parent_path()
                                / "mv";
                            for (const char* suffix : {"", "_sekai"}) {
                                for (const char* ext : {".mp4", ".usm"}) {
                                    const std::filesystem::path candidate =
                                        mvDir / (std::string(id4) + suffix + ext);
                                    if (std::filesystem::exists(candidate, mvEc)) {
                                        mvFile = candidate;
                                        break;
                                    }
                                }
                                if (!mvFile.empty()) {
                                    break;
                                }
                            }
                            if (mvFile.empty()) {
                                mvMissing = "no mv/" + std::string(id4) + ".mp4|.usm in the chart folder";
                            }
                        }
                    }
                    if (!mvFile.empty()) {
                        std::string mvErr;
                        if (mvPlayer.open(path_utf8::fromPath(mvFile), 640, mvErr)) {
                            // 视频走「整帧适配」而不是封面的 cover-crop quad，
                            // 否则画面被放大裁掉一圈。
                            renderer.setBackgroundVideo(true);
                            mvOpenedAtSec = uiClock; // 解不动兜底的宽限期起点
                            // VideoPlayer 自己会打一行 [mv] opened src=.. out=..
                        } else {
                            renderer.setBackgroundVideo(false);
                            platform::logf(platform::LogPlay, "[mv] skipped: %s\n", mvErr.c_str());
                        }
                    } else {
                        // No MV for this chart. Make sure a previous song's video
                        // frame is not left on screen: mvPlayer was closed above,
                        // but the renderer still draws whatever mode the last
                        // song left it in. (musicId <= 0 without a pack video
                        // stays quiet, same as before.)
                        renderer.setBackgroundVideo(false);
                        if (!mvMissing.empty()) {
                            platform::logf(platform::LogPlay, "[mv] skipped: %s\n", mvMissing.c_str());
                        }
                    }
                    std::fflush(stdout);
                }
                if (mvPlayer.isOpen()) {
                    // Frame index from the EXACT container rate: rounding the
                    // rate to an int drifts ~4 frames over a 3-minute song.
                    // The MV file carries the same leading blank as the audio
                    // (official mp3s start with ~9s of silence and the mv is
                    // cut from the same master), so the video timeline is the
                    // AUDIO FILE position, not the chart clock: file pos =
                    // songTime + musicStartPos (+ user offset, same shift the
                    // audible stream gets).
                    const double mvFileTime =
                        songTime + audio.musicStartPos() + audio.userOffset();
                    const int want =
                        static_cast<int>(mvFileTime * mvPlayer.fpsExact());
                    // 解码在 worker 线程上朝 want 追（首帧直接 seek 过去），
                    // UI 只取最新解好的一帧 —— 同步 pump  backlog 会把整局
                    // 帧率拖到 1fps（4K@60 曲包 MV 实测，2026-12-13）。
                    mvPlayer.setTargetFrame(want);
                    if (mvPlayer.pollNewFrame()) {
                        if (renderer.updateSongBackground(mvPlayer.pixels(), mvPlayer.width(),
                                mvPlayer.height(), error)) {
                            error.clear();
                            mvShownFrame = mvPlayer.frame();
                        }
                    }
                    // Negative file times (the lead-in) want a frame before the
                    // stream starts; frame 0 is as close as it gets, so the
                    // target is clamped instead of counting as "never caught up".
                    const int mvTarget = std::max(0, want);
                    // 流解完了帧号就不再前进、歌还在走：这算「追上了」，
                    // 最后一帧留在屏幕上而不是被 lag 测试在结尾切回底板。
                    mvFrameLag = mvShownFrame < 0 ? -1
                        : (mvPlayer.atEnd() ? 0 : std::max(0, mvTarget - mvShownFrame));
                    if (mvShownFrame < 0) {
                        mvFrameCaughtUp = false;
                    } else if (mvFrameLag == 0) {
                        mvFrameCaughtUp = true;
                    }
                    // 解不动的兜底：4K@60 这类 MV 在慢机器上解码追不上实时，
                    // 落后会一秒一秒攒起来 —— 开 MV 5 秒宽限之后（给冷启动
                    // 追赶留余地）落后还超过 1 秒，就把屏幕还给曲绘底板、关掉
                    // 解码器（省 CPU）并记一次日志。粘性：本局不再切回 MV。
                    if (!mvPlayer.atEnd() && mvFrameLag > kMvMaxLagFrames
                        && (mvFrameCaughtUp || uiClock - mvOpenedAtSec > 5.0) && !mvTooHeavy) {
                        mvTooHeavy = true;
                        platform::logf(platform::LogPlay,
                            "[mv] decode too slow (lag %d frames > %d), keeping the jacket\n",
                            mvFrameLag, kMvMaxLagFrames);
                        std::fflush(stdout);
                        renderer.setBackgroundVideo(false);
                        mvPlayer.close();
                        // mvOpenedFor 保持 = 本曲路径：pump 块别在下一帧把它
                        // 当成"新歌"又开回来（mvTooHeavy 本局粘性，换歌才重置）。
                        mvShownFrame = -1;
                        mvFrameLag = -1;
                        mvFrameCaughtUp = false;
                        stageBackgroundFor.clear();
                    }
                }
            } else if (!mvOpenedFor.empty()) {
                // 关掉 MV：让静态舞台底板重新生成一次。
                renderer.setBackgroundVideo(false);
                mvPlayer.close();
                mvOpenedFor.clear();
                mvShownFrame = -1;
                mvFrameLag = -1;
                mvFrameCaughtUp = false;
                mvTooHeavy = false;
                stageBackgroundFor.clear();
            }

            // ----------------------------------------------------------
            // Render
            // ----------------------------------------------------------
            core_api::render(static_cast<float>(songTime));
            const float* quads = core_api::getQuadBuffer();
            const int quadCount = core_api::getQuadCount();
            // Upstream openingPlayfieldVisibility(): the stage and the notes
            // stay hidden behind the card, then fade in over 1.8s.
            const float visibility =
                game::openingPlayfieldVisibility(outputTime, session.intro.hasContent);
            // The intro card must not reveal the MV: while the playfield is
            // hidden the video quad alpha is 0 (the plate shows, same as a run
            // without an MV).
            //
            // 带 MV 时 *不做* 渐变：intro 一结束就整块切到 MV。原来这里给的是
            // `visibility`，于是 MV 跟着 1.8s 的 playfield 淡入一起从紫色底板
            // （stage.png + 封面模糊）里浮出来——看起来就是「先一个紫色舞台背景，
            // 再慢慢变成视频」。原作 MV 模式是硬切，底板只负责 intro 期间和
            // 没有 MV 的歌。所以按 isOpen + 是否已经该露出做二值，stage 的淡入
            // 仍走 visibility（那是音符区/舞台前景，压在视频之上）。
            //
            // `mvShownFrame >= 0`：至少有一帧真的解码回来了才切。第一帧还没到
            // 就硬切，会露出视频纹理的初始黑（底板被盖掉、黑屏一闪），比渐变
            // 更难看；这一帧之内保持底板，帧一到就整块换上。
            // `mvFrameCaughtUp`：解码器还得追上来。追不上时（冷启动、或 MV 是
            // 从文件头顺序解到当前时间），视频里还是开头的帧，硬切就是黑屏；
            // 让这段继续用底板，追上之后的下一帧立即切。这个标记是**粘性**的
            // （MV 播完后帧号不再前进，用实时 lag 判断会让结尾退回底板）。
            const bool mvReady = mvPlayer.isOpen() && mvShownFrame >= 0 && mvFrameCaughtUp;
            const float mvMix = (mvReady && visibility > 0.0f) ? 1.0f : 0.0f;
            renderer.setBackgroundVideoMix(mvMix);
            renderer.renderFrame(quads, quadCount, 0.85f, visibility);

            // ----------------------------------------------------------
            // Damage vignette: a dark corner shadow. A life loss *flashes* it
            // (decays over ~0.42s); life at 0 leaves it on for good.
            //
            // Two rules this has to obey, both learned the hard way:
            //   * it is a *flash*, not an accumulator. `damageVignette` is
            //     assigned 1 on a drop, never `+=`, so a long bad streak cannot
            //     pile up into a black screen.
            //   * it sits UNDER the HUD. Drawn on the background list *before*
            //     drawHud() below, so the score / life bar stay readable while
            //     the corners darken. Afterwards (or on the foreground list) it
            //     covered them.
            //
            // Geometry: one *full-length strip per screen edge*, each fading
            // perpendicular to its own edge. Two strips overlap in every corner,
            // and alpha-blending them there multiplies into the darkest patch -
            // that is what makes it read as a vignette.
            //
            // The old version drew one square per corner instead, which broke on
            // any window wider than it is tall: the squares only reached
            // min(w,h)*0.55 in from each side, so on a 1920x1080 window the top
            // and bottom edges had an ~880px hole right in the middle, with a
            // hard step from 50% black to nothing where each square ended
            // (measured: alpha 127 at x=594, 0 at x=614, along y=8).
            // ----------------------------------------------------------
            const float damageVig = [&]() {
                // Debug (CPSEKAI_VIGNETTE=0.85): freeze the vignette at a fixed
                // level so it can be checked from a headless screenshot - a real
                // life drop needs a player who misses, which --screenshot has no
                // way to produce.
                if (const char* forced = std::getenv("CPSEKAI_VIGNETTE")) {
                    return std::clamp(static_cast<float>(std::atof(forced)), 0.0f, 1.0f);
                }
                const float deadVignette = judgement.lifeRatio() <= 0.0f ? 1.0f : 0.0f;
                return std::max(damageVignette * 0.85f, deadVignette);
            }();
            if (damageVig > 0.004f) {
                ImDrawList* bg = ImGui::GetBackgroundDrawList();
                const float w = static_cast<float>(windowW);
                const float h = static_cast<float>(windowH);
                // Peak alpha of *one* strip. Corners blend two of them, so the
                // corner ends up at 1-(1-a)^2 - about 1.6x the edge value.
                const int a = static_cast<int>(120.0f * std::clamp(damageVig, 0.0f, 1.0f));
                const ImU32 dark = IM_COL32(0, 0, 0, a);
                const ImU32 none = IM_COL32(0, 0, 0, 0);
                // Reach of the fade, off the short side so a wide window and a
                // tall one darken by the same amount.
                const float rc = std::min(w, h) * 0.42f;
                // WARNING: the corner order of AddRectFilledMultiColor is
                // (upper-left, upper-right, **lower-right**, lower-left) - the
                // two bottom corners are NOT in reading order. Each strip below
                // only ever varies across its own axis, so the order only has to
                // be right at the two ends of that axis.
                // Top: dark at y=0, gone at y=rc.
                bg->AddRectFilledMultiColor(ImVec2(0.0f, 0.0f), ImVec2(w, rc), dark, dark, none, none);
                // Bottom: gone at y=h-rc, dark at y=h.
                bg->AddRectFilledMultiColor(ImVec2(0.0f, h - rc), ImVec2(w, h), none, none, dark, dark);
                // Left: dark at x=0, gone at x=rc.
                bg->AddRectFilledMultiColor(ImVec2(0.0f, 0.0f), ImVec2(rc, h), dark, none, none, dark);
                // Right: gone at x=w-rc, dark at x=w.
                bg->AddRectFilledMultiColor(ImVec2(w - rc, 0.0f), ImVec2(w, h), none, dark, dark, none);
            }

            // The "LIVE CLEAR!" banner owns the screen the moment it starts: the
            // original hides the whole play HUD (score / life / combo / pause)
            // for the burst, so the letters land on the bare stage.
            if (visibility > 0.0f && !liveClearBanner.active()) {
                // 2D MV 的 50% 压暗（mv_line）现在在 Renderer 的 GL 层画：盖在
                // 视频上、舞台/音符/HUD 之下（原作就是夹在这两层的 50% 黑片，
                // 之前画在 ImGui 里会连音符一起压暗）。
                game::drawHud(renderer, hudState, static_cast<float>(songTime), windowW, windowH,
                    static_cast<float>(leadInSec), dumpJudgeSheet,
                    showFps ? static_cast<float>(fpsDisplay) : 0.0f);
            }
            game::drawIntro(renderer, session.intro,
                introPreviewSec >= 0.0 ? static_cast<float>(introPreviewSec) : outputTime,
                windowW, windowH);

            // 多人游玩: the other players' score / combo, and - while the host
            // has the shared clock on hold - why nothing is moving.
            // CPSEKAI_PARTY_PREVIEW=1 paints the same panel with stand-in
            // players so the layout can be checked headlessly (there is no way
            // to open four windows in a --screenshot run).
            {
                static const bool partyPreview = std::getenv("CPSEKAI_PARTY_PREVIEW") != nullptr;
                if ((party.active() || partyPreview) && visibility > 0.0f) {
                    std::vector<platform::PartyPlayer> shown = party.players();
                    int shownSlot = party.slot();
                    if (partyPreview && !party.active()) {
                        static const char* kNames[4] = {"みく", "リン", "レン", "ルカ"};
                        static const double kScores[4] = {812340.0, 640120.0, 998000.0, 210000.0};
                        static const int kCombos[4] = {214, 118, 433, 0};
                        static const float kLives[4] = {1.0f, 0.22f, 1.0f, 0.0f};
                        shown.clear();
                        for (int i = 0; i < 4; ++i) {
                            platform::PartyPlayer fake;
                            fake.slot = i;
                            fake.name = kNames[i];
                            fake.score = kScores[i];
                            fake.combo = kCombos[i];
                            fake.life = kLives[i];
                            fake.host = i == 0;
                            fake.avatar = avatarFullPath();
                            shown.push_back(fake);
                        }
                        shownSlot = 0;
                    }
                    const bool hostHeld = mpFollowing && mpHostPaused;
                    game::drawPartyScores(renderer, shown, shownSlot, windowW, windowH,
                        hostHeld ? "房主已暂停" : std::string(), hostHeld, judgement.chartRating());
                }
            }

            // Subtle playback progress bar along the very top edge of the
            // window (semi-transparent, can be turned off in the settings).
            // 2026-11-07: it doubles as the seek control. Hovering the top
            // strip thickens it and shows a knob + the time it points at;
            // dragging it moves the whole run (see seekPlayback()).
            if (showProgressBar) {
                const float progress = trackDurationSec > 1.0
                    ? std::clamp(static_cast<float>(songTime / trackDurationSec), 0.0f, 1.0f)
                    : 0.0f;
                ImDrawList* fg = ImGui::GetForegroundDrawList();
                const ImVec2 mouse = ImGui::GetIO().MousePos;
                // 无头验证：CPSEKAI_SEEK_HOVER=1 假装指针停在进度条上，好截
                // 「悬停态 + 时间文字」那一帧（无头会话里没有真鼠标）。
                static const bool seekHoverShot = std::getenv("CPSEKAI_SEEK_HOVER") != nullptr;
                const bool hoverBar = seekHoverShot
                    || (seekBarArmed() && mouse.y >= 0.0f && mouse.y <= kSeekBarZonePx
                        && mouse.x >= 0.0f && mouse.x <= static_cast<float>(windowW));
                const bool barHot = hoverBar || scrubActive;
                const float shownProgress = (scrubActive && trackDurationSec > 1.0)
                    ? static_cast<float>(std::clamp(scrubTargetSec / trackDurationSec, 0.0, 1.0))
                    : progress;
                const float barH = barHot ? 6.0f : 3.0f;
                fg->AddRectFilled(ImVec2(0.0f, 0.0f),
                    ImVec2(static_cast<float>(windowW), barH), IM_COL32(255, 255, 255, 24));
                if (shownProgress > 0.0f) {
                    fg->AddRectFilled(ImVec2(0.0f, 0.0f),
                        ImVec2(static_cast<float>(windowW) * shownProgress, barH),
                        IM_COL32(255, 255, 255, barHot ? 168 : 84));
                }
                if (barHot) {
                    // Knob on the fill + the landing time, "1:24 / 3:07".
                    // 字体用游戏自己的正文条（微软雅黑），不要 ImGui 默认点阵字：
                    // AddText 不传字体就是 ProggyClean，在 1080p 下糊成一排方块。
                    const float knobX = static_cast<float>(windowW) * shownProgress;
                    fg->AddCircleFilled(ImVec2(knobX, barH * 0.5f), 5.0f,
                        IM_COL32(255, 255, 255, 220), 20);
                    const double shownSec = scrubActive ? scrubTargetSec : songTime;
                    const int shownTotal = std::max(0, static_cast<int>(std::lround(shownSec)));
                    const int totalSec = std::max(0, static_cast<int>(std::lround(trackDurationSec)));
                    char timeText[64];
                    std::snprintf(timeText, sizeof(timeText), "%d:%02d / %d:%02d",
                        shownTotal / 60, shownTotal % 60, totalSec / 60, totalSec % 60);
                    ImFont* timeFont = game::bodyFont();
                    // 跟着窗口高度走一点，小窗口才不会比进度条还高。
                    const float timeSize = std::clamp(static_cast<float>(windowH) * 0.020f, 14.0f, 26.0f);
                    const float textW = timeFont != nullptr
                        ? timeFont->CalcTextSizeA(timeSize, FLT_MAX, 0.0f, timeText).x
                        : ImGui::CalcTextSize(timeText).x;
                    const float textX = std::clamp(knobX - textW * 0.5f, 4.0f,
                        static_cast<float>(windowW) - textW - 4.0f);
                    const ImVec2 textPos(textX, barH + 3.0f);
                    if (timeFont != nullptr) {
                        // 底部先垫一块半透明圆角胶囊：白字压在分数面板/亮背景上
                        // 会直接消失，加了底才读得出来。
                        const float padX = 8.0f;
                        const float padY = 4.0f;
                        fg->AddRectFilled(ImVec2(textPos.x - padX, textPos.y - padY),
                            ImVec2(textPos.x + textW + padX, textPos.y + timeSize + padY),
                            IM_COL32(12, 12, 20, 150), 7.0f);
                        fg->AddText(timeFont, timeSize, textPos, IM_COL32(255, 255, 255, 240), timeText);
                    } else {
                        fg->AddText(textPos, IM_COL32(255, 255, 255, 235), timeText);
                    }
                }
            }

            // ----------------------------------------------------------
            // Pause button zone (right end of the life bar).
            // ----------------------------------------------------------
            // The press was already hit-tested in the event handler; act on it
            // here so the same click never also counts as a lane hit.
            if (pauseClickRequested) {
                pauseClickRequested = false;
                requestPause();
            }

            // Settings card (H key), shared with the song select state.
            drawSettingsCard();
            drawKeymapCard();
            drawCloseAskDialog();
            drawMultiInstanceAskDialog();
            drawImportAskDialog();
            drawDeleteAskDialog();
            // 多人游玩刚打开时问的那句「立即重启？」。
            drawRestartAskDialog();

            // ----------------------------------------------------------
            // Pause dialog: 重试 / 放弃 / 继续演出.
            // ----------------------------------------------------------
            if (showPauseDialogShot && !pauseDialogOpen && songTime > 0.5) {
                requestPause();
            }
            // Alive flag keeps drawing while the close animation plays out.
            static bool pauseDialogAlive = false;
            if (pauseDialogOpen) {
                pauseDialogAlive = true;
            }
            // Pause dialog: every button has to be reachable from the pad.
            // The dialog is custom-drawn, so the choice is handed to
            // ui::messageDialog as a forced click (same close animation).
            if (pauseDialogChoice >= 0) {
                platform::logf(platform::LogPlay, "[pause] pad choice %d (state=%d paused=%d dialog=%d)\n", pauseDialogChoice,
                    static_cast<int>(state), paused ? 1 : 0, pauseDialogOpen ? 1 : 0);
                std::fflush(stdout);
            }
            if (pauseDialogAlive) {
                const int action = ui::messageDialog(renderer, "##pauseDialog", "是否继续演出？",
                    {std::string("重试"), std::string("放弃"), std::string("继续演出")},
                    {false, false, true}, pauseDialogChoice);
                pauseDialogChoice = -1;
                if (action == 0) {
                    // Retry: reload the current chart from the top. 多人游玩:
                    // a shared live cannot be restarted by one window - the
                    // clock, the chart and the start instant all belong to the
                    // room - so 重试 means "re-arm the round": the host hands the
                    // room back to the lobby and re-publishes the same song, and
                    // everybody picks up their 确定 again (which is also what
                    // makes a retry reach the other windows, see the play state).
                    pauseDialogOpen = false;
                    paused = false;
                    if (partyUsable()) {
                        pauseDialogAlive = false;
                        party.setHostPaused(false);
                        party.setSeat(platform::PartySeatLobby);
                        party.setReady(false);
                        mpConfirmed = false;
                        party.releaseSong();
                        leaveLiveForRoom("房主重开本曲");
                    } else if (startSession(session, session.entry, renderer, audio, judgement, noteSpeed, error)) {
                        announceTrack();
                        beginSessionClock();
                    } else {
                        std::fprintf(stderr, "%s\n", error.c_str());
                        reportLoadFailure(session.entry);
                        error.clear();
                    }
                } else if (action == 1) {
                    // Give up: back to the song list.
                    pauseDialogOpen = false;
                    // Without this the dialog's alive flag stays set and the
                    // next session redraws a half-closed dialog.
                    pauseDialogAlive = false;
                    if (partyUsable()) {
                        // The room follows: the host drops back to the lobby,
                        // which is what tells every other window to stop playing
                        // (see the play state's room watch).
                        party.setHostPaused(false);
                        party.setSeat(platform::PartySeatLobby);
                        party.setReady(false);
                        mpConfirmed = false;
                        party.releaseSong();
                    }
                    audio.stopMusic();
                    audio.setHoldLoop(false, false, 0.0f);
                    touches.clear();
                    std::fill(std::begin(keyHeld), std::end(keyHeld), false);
                    lanePress.fill(0.0f);
                    paused = false;
                    session.active = false;
                    lastSeenJudgeTime = -100.0f;
                    hudState = game::HudState{};
                    state = AppState::Select;
                    systemMedia.setTaskbarProgress(-1.0, false);
                } else if (action == 2) {
                    // Continue: 3-2-1 countdown, then the music resumes.
                    beginResumeCountdown();
                } else if (action == -2) {
                    // Close animation finished. If the dialog was still open
                    // the user dismissed it via the X (= continue).
                    if (pauseDialogOpen) {
                        beginResumeCountdown();
                    }
                    pauseDialogAlive = false;
                }
            }

            // ----------------------------------------------------------
            // Resume countdown: big white 3-2-1 with an expanding ring,
            // one beep per number (assets/se/count_down.mp3). The music
            // stays paused and resumes when the countdown ends.
            // ----------------------------------------------------------
            if (countdownActive) {
                const double elapsed = uiClock - countdownStartClock;
                if (elapsed >= 3.0) {
                    countdownActive = false;
                    paused = false;
                    audio.resume();
                    // 多人游玩: tell the members the shared clock is running
                    // again (they hold their picture on the frozen time until
                    // then, so a host pause stops every window at once).
                    if (party.active()) {
                        party.setHostPaused(false);
                    }
                } else {
                    const int number = 3 - static_cast<int>(elapsed);
                    if (number != countdownNumberShown) {
                        countdownNumberShown = number;
                        audio.playCountdownSe(seVolume);
                    }
                    const float frac = static_cast<float>(elapsed - std::floor(elapsed));
                    auto easeOutCubic = [](float t) {
                        t = std::clamp(t, 0.0f, 1.0f);
                        const float inv = 1.0f - t;
                        return 1.0f - inv * inv * inv;
                    };
                    ImDrawList* fg = ImGui::GetForegroundDrawList();
                    const float cs = ui::scale();
                    const ImVec2 c(static_cast<float>(windowW) * 0.5f, static_cast<float>(windowH) * 0.5f);
                    // Ring: expands and fades within each one-second tick.
                    if (countdownRing != 0) {
                        const float diameter = (170.0f + 330.0f * easeOutCubic(frac)) * cs;
                        const int alpha = static_cast<int>((1.0f - frac) * 170.0f);
                        fg->AddImage(countdownRing,
                            ImVec2(c.x - diameter * 0.5f, c.y - diameter * 0.5f),
                            ImVec2(c.x + diameter * 0.5f, c.y + diameter * 0.5f),
                            ImVec2(0, 0), ImVec2(1, 1), IM_COL32(255, 255, 255, alpha));
                    }
                    // The number pops in at the start of its tick.
                    const float fontSize = 150.0f * cs * (0.85f + 0.15f * easeOutCubic(frac * 3.0f));
                    const char digits[2] = {static_cast<char>('0' + number), '\0'};
                    const ImVec2 ts = game::bodyFont()->CalcTextSizeA(fontSize, FLT_MAX, 0.0f, digits);
                    const ImVec2 pos(c.x - ts.x * 0.5f, c.y - ts.y * 0.5f);
                    fg->AddText(game::bodyFont(), fontSize, ImVec2(pos.x + 3.0f * cs, pos.y + 3.0f * cs),
                        IM_COL32(20, 22, 34, 200), digits);
                    fg->AddText(game::bodyFont(), fontSize, pos, IM_COL32(255, 255, 255, 255), digits);
                }
            }

            if (!screenshotPath.empty() && songTime >= screenshotTimeSec) {
                wantScreenshot = true;
            }
        } else if (state == AppState::Result) {
            // ----------------------------------------------------------
            // Result screen. playfieldVisibility 0 stops renderFrame() right
            // after the background plate, so neither stage.png nor the song's
            // own stage backdrop shows through - the screen is the result
            // panel over the plain background art and nothing else.
            // ----------------------------------------------------------
            renderer.setLaneGlows({});
            // MV off: the result background must look exactly like a run
            // without an MV - the stage plate, not a frozen video frame.
            renderer.setBackgroundVideoShown(false);
            renderer.renderFrame(nullptr, 0, 0.85f, 0.0f);

            const float resultElapsed = static_cast<float>(uiClock - resultShownAt);

            // ---- multi live: keep the members page fed --------------------
            //
            // The rows are published by each window *when its own live ends*, so
            // when this window switches to the result they may not all be in yet
            // (a slower window is still playing). Re-read them every frame while
            // the members page is up rather than snapshotting once: the page
            // simply draws whoever has reported, and the last cards fill in as
            // they arrive. The host also decides the awards here, for the same
            // reason - it must wait for the final row.
            if (partyUsable()) {
                if (party.isHost()) {
                    party.decideAwards(); // idempotent; no-op until every row is in
                }
                if (resultElapsed < 6.0f) { // past the members page: stop polling
                    resultData.members = party.results();
                    resultData.mvpSlot = party.mvpSlot();
                    resultData.superStarSlot = party.superStarSlot();
                    resultData.mySlot = party.slot();
                }
            }
            // The result screen's own cues, one shot each (see resultSeStage).
            // 0.00 = the summary rises out of black; 0.25 = its score bar has
            // faded in; 2.75 = the score page's "新纪录!" lands (page 2 starts at
            // 2.6 s, its new-record row comes in at +0.1167).
            if (resultSeStage == 0) {
                resultSeStage = 1;
                // 2026-11-01：结算出现时不再放 LIVE_FINISH.mp3（用户要求）。
            } else if (resultSeStage == 1 && resultElapsed >= 0.25f) {
                resultSeStage = 2;
                audio.playUiSe(platform::AudioEngine::UiSeResultGauge, 0.7f);
            } else if (resultSeStage == 2 && resultElapsed >= 2.75f) {
                resultSeStage = 3;
                if (resultData.newRecord) {
                    audio.playUiSe(platform::AudioEngine::UiSeResultRecord, 0.8f);
                }
            }
            // Rumble: the score counting up. drawResult eases the counter from
            // 0 to the final score between 0.85s and 1.80s (its `countUp`), so
            // the same curve is replayed here and quantised into 24 ticks: they
            // come fast and stretch out exactly like the digits do, which is
            // what makes it read as a roll rather than as a motor switching on.
            {
                const float rolled = std::clamp((resultElapsed - 0.85f) / 0.95f, 0.0f, 1.0f);
                const float inv = 1.0f - rolled;
                const int tick = static_cast<int>((1.0f - inv * inv * inv) * 24.0f);
                if (tick != resultRumbleTick) {
                    resultRumbleTick = tick;
                    if (tick > 0) {
                        rumble(0.30f + 0.45f * (1.0f - rolled), 55, "score-roll");
                    }
                }
            }
            // Looping result track; a no-op while it is already playing, and
            // silence when the file is not shipped.
            if (!audio.resultBgmActive()) {
                audio.startResultBgm(resultBgmPath, 0.85f, error);
                error.clear();
            }
            game::drawResult(renderer, resultData, resultElapsed, windowW, windowH,
                userSettings.uiScale);
            if (resultContinueRequested) {
                audio.stopResultBgm();
                platform::logf(platform::LogPlay, "[result] continue -> song select\n");
                std::fflush(stdout);
                resultContinueRequested = false;
                resultScheduled = false;
                resultData = game::ResultData{};
                lastSeenJudgeTime = -100.0f;
                hudState = game::HudState{};
                state = AppState::Select;
                platform::logf(platform::LogPlay, "[result] continue -> song select\n");
                std::fflush(stdout);
            }
            // Debug (--party-auto): press 继续 a couple of seconds in, so a
            // headless round also covers the walk back to the song select (and
            // the room being re-armed for the next song).
            if (partyAutoGiven && !partyAutoContinued && resultElapsed >= 2.0f) {
                partyAutoContinued = true;
                resultContinueRequested = true;
            }
            // Headless check: dump the settled result screen. The screen has two
            // pages now (summary -> score), so "settled" means the score page has
            // finished its own entrance: 2.6 s of summary + its 2.6 s. An explicit
            // --screenshot-time overrides that, which is how the summary itself is
            // captured (`--result-preview --screenshot-time 1.2`).
            const double resultShotAt = screenshotTimeGiven ? screenshotTimeSec : 5.2;
            if (!screenshotPath.empty() && !wantScreenshot && resultElapsed >= resultShotAt) {
                wantScreenshot = true;
            }
        }

        // ------------------------------------------------------------------
        // ELUA - the license / disclaimer card.
        //
        // Shown over the song select the first time a profile comes up (and
        // again for a profile that has never ticked the box). It sits *outside*
        // the AppState::Select branch above so the result screen's 继续 cannot
        // reveal it mid-transition, but it is still only drawn while the song
        // select is on screen - that is what "主界面出现时" means, and it keeps
        // the card from landing on top of a running live.
        //
        // Nothing here gates playing: the checkbox is the record, the buttons
        // just dismiss the card. It is deliberately not a 我同意 / 我不同意 pair
        // (this program has no EULA to agree to - the license is the AGPL, and
        // it comes with the source), so the card states facts instead.
        // ------------------------------------------------------------------
        // 这次运行里已经关掉过了。以前没有这个标志：eulaAlive 每帧被
        // `state == Select && !eulaAccepted` 重新置真，而「知道了」按未勾选的
        // 复选框写入 eulaAccepted = false —— 于是关掉的下一帧又被打开，
        // 无限弹。「不再提示」的复选框是**下次启动**要不要再看到的记录，
        // 不是「能不能关掉这一张」的开关，两者必须分开。
        // --story-test is a debug run: it must not be covered by the first-run
        // card (the tutorial starts right away, and the card would sit on top
        // of whatever --story-step asks us to look at).
        // --screenshot runs are headless checks: the first-run card would sit
        // on top of whatever the run is supposed to capture.
        if (state == AppState::Select && !userSettings.eulaAccepted && !eulaDismissedThisRun
            && storyTestId.empty() && screenshotPath.empty()) {
            eulaAlive = true;
        }
        if (eulaAlive) {
            if (state != AppState::Select) {
                // The player got into a song while the card was up (the host
                // started the round, or the list was confirmed). Drop it
                // without animating: it may not reappear over the live.
                eulaAlive = false;
            } else {
                // Seeded from the profile each time the card is (re)raised, so
                // the box shows what is actually stored.
                static bool eulaNoShow = false;
                static bool eulaSeeded = false;
                if (!eulaSeeded) {
                    eulaSeeded = true;
                    eulaNoShow = userSettings.eulaAccepted;
                }
                const int eulaAction = ui::eulaDialog(renderer, "##eula", "关于本软件",
                    {
                        "CppSekai 是免费、开源、非营利的同人练习工具（AGPL-3.0）。它与 SEGA、Colorful Palette 以及《初音未来：缤纷舞台》官方没有任何关系，仅供本地学习与练习使用。一切权利归各自权利人所有。"
                    },
                    "以后不再显示", &eulaNoShow, {std::string("知道了")}, {true}, eulaPadChoice);
                eulaPadChoice = -1; // one press is one pick
                // A button press (>= 0) records the choice and lets the card animate
                // out; only -2 (close finished) takes it down. Dropping the card on
                // the press is what made the EULA have no closing animation - and it
                // left the animation state mid-close, so the next raise bounced.
                // Acting on -3 (still closing) would relatch the flag mid-animation.
                if (eulaAction >= 0) {
                    // 复选框是"下次还看不看"的记录；不管勾没勾，这一次都关掉。
                    if (userSettings.eulaAccepted != eulaNoShow) {
                        userSettings.eulaAccepted = eulaNoShow;
                        persistUserData();
                    }
                    platform::logf(platform::LogSystem, "[eula] dismissed (noShow=%d)\n", eulaNoShow ? 1 : 0);
                    std::fflush(stdout);
                    eulaDismissedThisRun = true;
                } else if (eulaAction == -2) {
                    eulaAlive = false;
                    eulaSeeded = false; // next raise re-reads the profile
                }
            }
        }

        // Paused frames (pause dialog) skip the playing branch above; let the
        // headless screenshot still fire using the wall clock.
        if (!screenshotPath.empty() && !wantScreenshot && state == AppState::Play && paused
            && (wallSongTime() - leadInSec) >= screenshotTimeSec) {
            wantScreenshot = true;
        }

        // PJSK style tap feedback, always on top of whatever is on screen.
        tapEffect.update(frameDelta);
        tapEffect.draw();
        decideBurst.update(frameDelta);
        decideBurst.draw();

        // --- Confirm flash: expand -> hold (the session loads here) -> fade -----
        // Runs in every state: it starts in Select and has to keep animating while
        // the intro card is already up.
        if (confirmFlashActive) {
            // Clamped: the loading stall lands inside one frame's delta, and the
            // timeline has to keep its shape across it (the frame the load happens
            // in simply takes a little longer, and the white covers it).
            confirmFlashTime += std::min(frameDelta, 0.05f);
            // Not `>= kConfirmExpand`: the screen is only white *after* the
            // overlay pass has drawn a full-coverage frame, which is what
            // confirmWhiteShown records. Loading on the expand tick instead put
            // the stall behind the last frame that was merely near-white.
            if (confirmStartPending && confirmWhiteShown) {
                confirmStartPending = false;
                if (startSession(session, confirmPendingEntry, renderer, audio, judgement, noteSpeed,
                        error)) {
                    loadedCoverPath = session.entry.coverPath;
                    announceTrack();
                    touches.clear();
                    std::fill(std::begin(keyHeld), std::end(keyHeld), false);
                    lanePress.fill(0.0f);
                    paused = false;
                    resultScheduled = false;
                    resultData = game::ResultData{};
                    songEndBlackout = 0.0f;
                    liveClearBanner.reset();
                    liveClearBannerArmed = false;
                    state = AppState::Play;
                    beginSessionClock();
                } else {
                    std::fprintf(stderr, "%s\n", error.c_str());
                    // Tell the player, not only the log. Nothing else on screen
                    // changes when this fails - the burst fades and the list is
                    // back - so without this line the press looks swallowed.
                    reportLoadFailure(confirmPendingEntry);
                    error.clear();
                    // Nothing to reveal - but cut to the fade rather than
                    // dropping the white on this frame: a hard cut back to the
                    // list reads as a glitch, and the session failure is already
                    // on stderr. (The "white gone = intro is up" rule only holds
                    // when there *is* an intro; this is the error path.)
                    confirmFlashTime = kConfirmExpand + kConfirmHold;
                }
            }
            if (!confirmStartPending
                && confirmFlashTime >= kConfirmExpand + kConfirmHold + kConfirmFade) {
                confirmFlashActive = false;
            }
        }

        // --- Transition overlays (foreground: above every screen) ---------------
        {
            ImDrawList* fg = ImGui::GetForegroundDrawList();
            const float w = static_cast<float>(windowW);
            const float h = static_cast<float>(windowH);

            // Song end: the result screen takes the black over and lifts it.
            if (state == AppState::Result) {
                songEndBlackout = std::max(0.0f, songEndBlackout - frameDelta / 0.6f);
            }
            // "LIVE CLEAR!" banner: runs on the play clock (frozen while paused).
            // The scrim below is painted first and the letters on top of it - the
            // original dims the stage *behind* the word, never over it.
            if (liveClearBanner.active() && state == AppState::Play && !paused) {
                liveClearBanner.update(frameDelta);
            }
            if (songEndBlackout > 0.002f) {
                fg->AddRectFilled(ImVec2(0.0f, 0.0f), ImVec2(w, h),
                    IM_COL32(0, 0, 0, static_cast<int>(std::clamp(songEndBlackout, 0.0f, 1.0f) * 255.0f)));
            }
            if (liveClearBanner.active() && state == AppState::Play) {
                liveClearBanner.draw(renderer, windowW, windowH, userSettings.uiScale);
            }
            // 多人游玩 charge: no countdown here any more. The room starts as
            // soon as every window's chart is decoded (see the host's arming
            // block), so what is left of the wait is the load itself - about a
            // second, covered by the confirm burst. The 5.8s "即将开始 5.8" that
            // used to sit here was a fixed wait dressed up as a countdown.
            if (confirmFlashActive) {
                // 夹到 0（2026-11-01）：`kDecideLead` 那 0.22 s 是用**负的**
                // confirmFlashTime 表示的，而下面两个 smoothstep 只在 [0,1] 上
                // 成立 —— 负值会让 a*a*(3-2a) 算出 40 多倍，第一帧就把屏幕糊成
                // 纯白（用户报的"没有任何转场直接变纯白"）。夹到 0 时 env/cover
                // 正好都是 0，也就是这一帧什么都不画。
                const float t = std::max(0.0f, confirmFlashTime);
                // Envelope: soft onset -> plateau (the session loads inside it) ->
                // soft tail. The attack is the half of "it looks hard" the old
                // version missed: it jumped to full brightness on frame 0.
                float env = 1.0f;
                if (t < kConfirmAttack) {
                    const float a = t / kConfirmAttack;
                    env = a * a * (3.0f - 2.0f * a);
                }
                // Cover grows with a smoothstep (no hard arrival), and the
                // brightness envelope never reaches pure white.
                float cover = 1.0f;
                if (t < kConfirmExpand) {
                    const float u = t / kConfirmExpand;
                    cover = u * u * (3.0f - 2.0f * u);
                }
                if (t > kConfirmExpand + kConfirmHold) {
                    const float f =
                        std::clamp((t - kConfirmExpand - kConfirmHold) / kConfirmFade, 0.0f, 1.0f);
                    const float inv = 1.0f - f;
                    env *= inv * inv * (3.0f - 2.0f * inv); // smoothstep out: slow, soft tail
                }
                const float alpha = kConfirmPeak * env;
                // This frame is about to be presented as a fully white screen.
                // The session load waits for it (see confirmStartPending), which
                // is what makes the stall invisible instead of "mostly white".
                if (cover >= 1.0f && alpha >= 0.999f) {
                    confirmWhiteShown = true;
                }
                if (alpha > 0.002f) {
                    const ImVec2 o = confirmFlashOrigin;
                    // Distance the light has to travel to leave no pixel dark.
                    // The radius is *not* that distance: rInner (the fully lit
                    // core) has to pass it, otherwise the far corners sit inside
                    // the falloff and the loading shows through the white. That
                    // was the "did not fill the screen" half of the bug.
                    const float farX = std::max(o.x, w - o.x);
                    const float farY = std::max(o.y, h - o.y);
                    const float want = std::sqrt(farX * farX + farY * farY);
                    const float rOuter = want * (0.85f + 0.90f * cover);
                    const float rInner = rOuter * 0.62f; // -> 1.085 * want when cover = 1
                    // Rays: the "light" read. Each one is a degenerate quad -
                    // two coincident vertices in the button, two at the tip -
                    // so ImGui can blend it from bright to fully transparent
                    // along its length. (The old version was an opaque-ish
                    // triangle at a flat 50% alpha, and that flat, hard-edged
                    // wedge is exactly what looked wrong.) They also step back
                    // as the disc comes up, so they never fight with it.
                    const float rayFade = std::clamp(1.0f - cover * 1.3f, 0.0f, 1.0f);
                    if (rayFade > 0.01f) {
                        const int rays = 12;
                        const int rayA = static_cast<int>(alpha * rayFade * 130.0f);
                        const ImU32 colIn = IM_COL32(255, 255, 255, rayA);
                        const ImU32 colOut = IM_COL32(255, 255, 255, 0);
                        // ImGui 1.92 has no gradient triangle helper, so the
                        // ray is written straight into the vertex buffer: two
                        // coincident centre vertices (bright) + two tip
                        // vertices (transparent) = one soft wedge.
                        const ImVec2 uv = ImGui::GetFontTexUvWhitePixel();
                        for (int i = 0; i < rays; ++i) {
                            const float ang =
                                (6.2831853f / static_cast<float>(rays)) * static_cast<float>(i) + 0.21f;
                            const float len = rOuter * (0.45f + 0.55f * cover);
                            const float spread = want * (0.008f + 0.006f * static_cast<float>(i % 3));
                            const ImVec2 dir(std::cos(ang), std::sin(ang));
                            const ImVec2 side(-dir.y, dir.x);
                            const ImVec2 tipA(o.x + dir.x * len + side.x * spread,
                                o.y + dir.y * len + side.y * spread);
                            const ImVec2 tipB(o.x + dir.x * len - side.x * spread,
                                o.y + dir.y * len - side.y * spread);
                            fg->PrimReserve(6, 4);
                            const ImDrawIdx base = static_cast<ImDrawIdx>(fg->VtxBuffer.Size);
                            fg->PrimWriteVtx(o, uv, colIn);
                            fg->PrimWriteVtx(o, uv, colIn);
                            fg->PrimWriteVtx(tipA, uv, colOut);
                            fg->PrimWriteVtx(tipB, uv, colOut);
                            fg->PrimWriteIdx(base);
                            fg->PrimWriteIdx(static_cast<ImDrawIdx>(base + 1));
                            fg->PrimWriteIdx(static_cast<ImDrawIdx>(base + 2));
                            fg->PrimWriteIdx(base);
                            fg->PrimWriteIdx(static_cast<ImDrawIdx>(base + 2));
                            fg->PrimWriteIdx(static_cast<ImDrawIdx>(base + 3));
                        }
                    }
                    // The disc that ends up covering the screen. It is built out
                    // of concentric filled circles, outermost first, and each
                    // ring's alpha is *solved* so the accumulated coverage equals
                    // the wanted profile at that radius (coverage accumulates as
                    // 1 - prod(1 - a_i), which is what makes the stack a smooth
                    // gradient instead of a set of visible steps). 16 rings at a
                    // constant 0.18 alpha - the old version - left the far corner
                    // at 29% and a visible rim at the outer edge; that is exactly
                    // what "hard" and "not full screen" meant.
                    constexpr int kRings = 40;
                    const float band = std::max(rOuter - rInner, 1e-3f);
                    float comp = 0.0f; // coverage already laid down
                    for (int i = 0; i < kRings; ++i) {
                        const float u = static_cast<float>(i) / static_cast<float>(kRings - 1);
                        const float r = rOuter + (rInner - rOuter) * u;
                        if (r < 0.75f) {
                            break;
                        }
                        const float d = std::clamp((rOuter - r) / band, 0.0f, 1.0f);
                        const float target = alpha * d * d * (3.0f - 2.0f * d);
                        if (target <= comp + 1e-4f) {
                            continue;
                        }
                        const float add = (target - comp) / std::max(1.0f - comp, 1e-3f);
                        comp += add * (1.0f - comp);
                        const int a8 = static_cast<int>(std::clamp(add, 0.0f, 1.0f) * 255.0f + 0.5f);
                        if (a8 <= 0) {
                            continue;
                        }
                        const int seg = std::clamp(static_cast<int>(r * 0.35f), 16, 192);
                        fg->AddCircleFilled(o, r, IM_COL32(255, 255, 255, a8), seg);
                    }
                }
            }
        }

        // Chart-load failure line. Drawn last, so it sits on top of the confirm
        // burst, and in every state on purpose: the same file can fail to load
        // from the song list, from 重试 in the pause dialog, or from a restart.
        // A navy band with white text - the shape the reference site uses for its
        // own status messages - so it reads over both the light song list and the
        // dark playfield.
        if (loadFailStatusFrames > 0) {
            --loadFailStatusFrames;
            const float s = ui::scale();
            const float w = static_cast<float>(windowW);
            const float h = static_cast<float>(windowH);
            ImDrawList* fg = ImGui::GetForegroundDrawList();
            ImFont* font = game::bodyFont();
            const float sizePx = 22.0f * s;
            const ImVec2 ts = font->CalcTextSizeA(sizePx, FLT_MAX, 0.0f, loadFailStatus.c_str());
            const float padX = 24.0f * s;
            const float padY = 13.0f * s;
            const float bw = ts.x + padX * 2.0f;
            const float bh = ts.y + padY * 2.0f;
            // Fades over the last half second so it leaves instead of blinking
            // out on a frame boundary.
            const float fade = std::clamp(static_cast<float>(loadFailStatusFrames) / 30.0f, 0.0f, 1.0f);
            const auto fadeA = [&](int alpha) {
                return static_cast<int>(static_cast<float>(alpha) * fade);
            };
            const ImVec2 lo((w - bw) * 0.5f, h * 0.84f - bh * 0.5f);
            const ImVec2 hi(lo.x + bw, lo.y + bh);
            fg->AddRectFilled(lo, hi, IM_COL32(68, 68, 102, fadeA(238)), bh * 0.5f);
            fg->AddText(font, sizePx, ImVec2(lo.x + padX, lo.y + padY),
                IM_COL32(255, 255, 255, fadeA(255)), loadFailStatus.c_str());
        }

        // One sound per frame: the widgets queued their requests while the
        // frame was drawn, resolve them now (a dialog opening swallows the
        // click that opened it).
        ui::flushSe();
        // Tutorial soundtrack: TUTORIAL.mp3 loops for as long as the layer is on
        // screen, and everything else that makes noise on this screen is already
        // off (the preview block skips it while the story owns the audio; chart
        // music only exists in a live, where the story is parked). Driven from
        // here rather than from the select branch because that branch is skipped
        // the moment a live starts - the loop has to stop there.
        {
            const bool tutorialAudio = story::active() && !story::suspended();
            if (tutorialAudio) {
                std::string bgmError;
                audio.startTutorialBgm(tutorialBgmPath, 0.7f, bgmError);
                if (!bgmError.empty() && std::getenv("CPSEKAI_AUDIO_TRACE") != nullptr) {
                    platform::logf(platform::LogAudio, "[audio] %s\n", bgmError.c_str());
                    std::fflush(stdout);
                }
            } else {
                audio.stopTutorialBgm();
            }
        }
        // Story layer last: it has to sit above every card (settings, pause,
        // the EULA), because it dims whatever it is not pointing at. The click
        // that finishes the script also happens in here.
        if (state == AppState::Select && story::active()) {
            story::draw(static_cast<float>(windowW), static_cast<float>(windowH));
        }
        if (story::consumeFinished()) {
            platform::guideHide();
            // --story-test is a debug run: it must not mark the profile as
            // taught (it would silently eat the real first-run tutorial).
            userSettings.tutorialDone = storyTestId.empty() ? true : userSettings.tutorialDone;
            if (tutorialMenuBarWasOn) {
                userSettings.nativeMenuBar = true;
                tutorialMenuBarWasOn = false;
            }
            persistUserData();
            platform::logf(platform::LogStory, "[story] marked seen; profile saved\n");
            std::fflush(stdout);
        }
        ImGui::Render();
        ImGui_ImplOpenGL3_RenderDrawData(ImGui::GetDrawData());
        // Presents the offscreen buffer into the window (letterboxed). No-op
        // when the render mode draws straight to the window.
        renderer.presentFrame();

        // Opaque presentation needs alpha = 1 over the whole buffer. The DWM
        // frame is extended for the image splash (and stays extended for the
        // Aero-glass background), and with an extended frame every pixel left
        // below alpha 1 lets the desktop bleed through - that is what made the
        // tutorial look washed out for a few seconds at a time (the game's own
        // --screenshot reads the GL buffer, where alpha is invisible, so it can
        // never show it). Only the alpha channel is written; colours and every
        // deterministic screenshot stay exactly as they were.
        //
        // ⚠ 判据必须是**当前的** bgStyle，不能用启动时那个 const glassBackground：
        // 设置里一从「壁纸」切到「Aero 玻璃」，玻璃模式就什么都不画（α=0），而这里
        // 还按旧值把整帧 α 强制成 1 —— 于是窗口变成一整块不透明的黑。
        // 2026-12-04 用户报的「原本好好的 Aero 玻璃现在显示是纯黑的」就是这个：
        // 切完当场生效，只要不重启就一直黑。
        if (userSettings.bgStyle != 2) {
            glDisable(GL_SCISSOR_TEST);
            glColorMask(GL_FALSE, GL_FALSE, GL_FALSE, GL_TRUE);
            glClearColor(0.0f, 0.0f, 0.0f, 1.0f);
            glClear(GL_COLOR_BUFFER_BIT);
            glColorMask(GL_TRUE, GL_TRUE, GL_TRUE, GL_TRUE);
        }


        // Captured after the ImGui pass so the HUD / intro card / song list
        // are part of the frame.
        if (wantScreenshot) {
            wantScreenshot = false;
            {
                const auto& st = judgement.stats();
                platform::logf(platform::LogRender, "[stats] perfect=%d great=%d good=%d bad=%d miss=%d combo=%d maxCombo=%d tails=%d breaks=%d score=%.0f life=%.0f (%.1f%%)\n",
                    st.perfect, st.great, st.good, st.bad, st.miss, st.combo, st.maxCombo, st.holdTails, st.holdBreaks,
                    st.score, st.life, 100.0f * judgement.lifeRatio());
            }
            if (showFps) {
                // 左下角那一行显示的就是这个数（截图自检时不用靠眼睛读图 —— 10 px 的
                // "60.0" 和 "0.0" 在图上根本分不出来）。
                platform::logf(platform::LogRender, "[fps] %.1f (frame %.1f ms)\n", fpsDisplay, lastFrameDeltaSec * 1000.0);
            }
            saveScreenshot();
            running = false;
        }

        // Frame pacing: vsync quantizes presentation to refresh intervals, so
        // on a 60 Hz panel any cap above 60 is physically impossible and the
        // limiter's sleep just jitters around the vblank (fps "乱跳"). Past
        // the refresh rate we drop vsync and pace purely with the limiter.
        const bool wantVsync =
            !dragFramePacing && !(fpsLimitLive > 0 && fpsLimitLive > displayRefreshHz);
        if (wantVsync != vsyncActive) {
            SDL_GL_SetSwapInterval(wantVsync ? 1 : 0);
            vsyncActive = wantVsync;
        }
        // How long the swap blocks is the cheapest GPU-side probe there is:
        // with vsync on it should never exceed one refresh interval, so a swap
        // that takes hundreds of milliseconds means the CPU is waiting for the
        // GPU to finish the frame - i.e. the work submitted was far too big.
        // That is the state a driver timeout (TDR, "screen blinks black for a
        // second") grows out of, and it is logged before Windows gets there.
        const Uint64 swapBegin = SDL_GetPerformanceCounter();
        SDL_GL_SwapWindow(window);
        const double swapMs
            = static_cast<double>(SDL_GetPerformanceCounter() - swapBegin) / perfFreqD * 1000.0;
        if (swapMs > 150.0) {
            platform::logf(platform::LogRender, "[gl] slow swap %.0f ms (present waited on the GPU)\n", swapMs);
            std::fflush(stdout);
        }
        // A lost context means the driver already reset. Reporting it separately
        // tells "the picture froze" apart from "the GPU was taken away".
        if (glGetError() == 0x0507) { // GL_CONTEXT_LOST
            platform::logf(platform::LogRender, "[gl] context lost - the driver reset the device (TDR)\n");
            std::fflush(stdout);
        }

        // Optional frame cap on top of vsync: sleep in coarse chunks, then
        // busy-wait the last millisecond for accuracy. Keeps the GPU idle
        // between frames (less power/heat) when the monitor is 120 Hz+.
        if (fpsLimitLive > 0) {
            const double minFrameSec = 1.0 / static_cast<double>(fpsLimitLive);
            const double elapsed = static_cast<double>(SDL_GetPerformanceCounter() - lastFrameCounter) / perfFreqD;
            double remaining = minFrameSec - elapsed;
            while (remaining > 0.002) {
                SDL_Delay(static_cast<Uint32>(remaining * 1000.0) - 1);
                remaining = minFrameSec
                    - static_cast<double>(SDL_GetPerformanceCounter() - lastFrameCounter) / perfFreqD;
            }
            while (remaining > 0.0) {
                remaining = minFrameSec
                    - static_cast<double>(SDL_GetPerformanceCounter() - lastFrameCounter) / perfFreqD;
            }
        }
    } // the one-shot wrapper loop: `continue` / `break` in the body land here
    }; // end runFrame

#ifdef _WIN32
    // ------------------------------------------------------------------
    // Serving frames while Windows has our message pump parked.
    //
    // A modal move/size loop (title-bar drag, border resize, maximize) runs inside
    // DefWindowProc and parks our pump: SDL_PollEvent does not return until the
    // mouse comes up, so not a single frame runs - while the audio and the chart
    // clock that rides on it keep going.
    //
    // SDL_SetWindowsMessageHook cannot help here, and that is the whole reason
    // this is a window subclass instead: SDL calls that hook from WIN_PumpEvents
    // (its own message pump), *not* from the window procedure, so during the
    // modal loop it is never called at all. Measured 2026-09-19 on Windows 10
    // 22H2 and Windows 11: the hook saw no WM_ENTERSIZEMOVE and no WM_MOVING while
    // a single frame spanned the whole drag (2264 ms for a 2.1 s drag).
    //
    // What does run in there is the window procedure - the modal loop sends
    // WM_ENTERSIZEMOVE / WM_MOVING / WM_SIZING to the window and posts WM_TIMER -
    // so the window procedure is what gets subclassed here. Everything is
    // forwarded to SDL's procedure untouched; only the drag messages turn into
    // frames.
    //
    // The state lives in a window property (SDL keeps its window data the same
    // way), so there is no module-level mutable state and nothing can outlive the
    // window. CPSEKAI_MSG_LOG=1 dumps every message the subclass sees.
    constexpr UINT_PTR kDragTimerId = 0x4353; // 'CS'
    // 8 ms 定时器 + 16 ms 下限（2026-11-01 实测数据后调）：原来的 16/30 组合实测只有
    // 23 fps —— 定时器本身是 15.6 ms 粒度的，30 ms 的下限被量化成 32/48 ms 两档，
    // 1.9 s 的拖动只服务了 44 帧。定时器周期比下限细一档，下限才真的生效。
    // 代价是每帧之后留给模态循环跟光标的时间变短，所以下限没敢压到 16 以下：
    // 一帧渲染本身在这台机器上约 13 ms（960x540），16 ms 的下限刚好留 1/5 给循环。
    constexpr UINT kDragFrameMs = 8;          // WM_TIMER period while dragging
    constexpr Uint64 kDragMinGapMs = 16;      // never serve two frames faster than this
    struct SubclassState
    {
        WNDPROC chain = nullptr;             // SDL's procedure; we forward to it
        decltype(runFrame)* frame = nullptr; // one frame, from main()
        int depth = 0;                       // frames running right now (0 or 1)
        int fromTimer = 0;
        int fromMoving = 0;
        int fromSizing = 0;
        Uint64 lastServedMs = 0;
        bool logMessages = false;
        bool* dragPacing = nullptr; // vsync off while a drag is in progress
        int* noFrame = nullptr;     // glassMode 2: remove the non-client area
        // Frames are only ever served **during a real modal move/size loop**, which
        // is what WM_ENTERSIZEMOVE marks and WM_EXITSIZEMOVE ends. Without this gate
        // any WM_MOVE/WM_SIZE reaching the window would run the whole frame body
        // *from inside itself* - and one of the ways to get a WM_SIZE without a drag
        // is our own SetWindowPos from the settings card, so switching 玻璃实现
        // re-entered the frame in the middle of an ImGui frame. ImGui is not
        // reentrant; that is the crash this counter used to catch (see servedOutside).
        bool dragging = false;
        int servedOutside = 0;
        // ---- 原生菜单栏（设置 > 系统）----
        // 菜单展开时 Windows 跑自己的模态循环，跟拖标题栏一样把 SDL 的泵停住，所以
        // 上面那套喂帧机制原样复用：WM_ENTERMENULOOP 时把 dragging 也置上，画面就
        // 不会在菜单展开的这几秒里冻住。
        // 多出来的两样：menuOpen 让 WM_TIMER 那条"左键抬起 = 拖动结束"的兜底判断
        // 让路（菜单是点一下开、松开后还开着，那个判断会把定时器当场杀掉），
        // 以及往主循环送的两个信箱。
        bool menuOpen = false;
        bool* menuIsOpen = nullptr;      // menuOpen 的镜子（主循环帧内要读，见上面）
        int* menuCommand = nullptr;      // WM_COMMAND 的菜单 id，主循环消费
        bool* menuPauseWanted = nullptr; // 菜单展开 -> 演奏中暂停（用户选的行为）
        // 结束所有实例 发来的强制退出标记（见 cppsekaiForceQuitMessage）。
        bool* forceQuit = nullptr;
        // "窗口被要求关闭"那条自定义 SDL 事件的类型（见 main 里的 closeRequestEventType）。
        Uint32 closeEventType = 0;
    };
    SubclassState subclass;
    subclass.frame = &runFrame;
    subclass.dragPacing = &dragFramePacing;
    subclass.noFrame = &noFrameMode;
    subclass.logMessages = std::getenv("CPSEKAI_MSG_LOG") != nullptr;
    subclass.menuCommand = &menuCommand;
    subclass.menuPauseWanted = &menuPauseWanted;
    subclass.menuIsOpen = &menuIsOpen;
    subclass.forceQuit = &forceQuitRequested;
    subclass.closeEventType = closeRequestEventType;
    SDL_SysWMinfo mainWmi;
    SDL_VERSION(&mainWmi.version);
    // gameWindow 本身声明在上面（runFrame 也要用它），这里只是把值填进去。
    if (SDL_GetWindowWMInfo(window, &mainWmi) && mainWmi.subsystem == SDL_SYSWM_WINDOWS) {
        gameWindow = mainWmi.info.win.window;
        subclass.chain = reinterpret_cast<WNDPROC>(GetWindowLongPtrW(gameWindow, GWLP_WNDPROC));
        SetPropW(gameWindow, L"CppSekaiSubclassState", reinterpret_cast<HANDLE>(&subclass));
        SetWindowLongPtrW(gameWindow, GWLP_WNDPROC,
            reinterpret_cast<LONG_PTR>(static_cast<WNDPROC>(
                [](HWND hwnd, UINT message, WPARAM wParam, LPARAM lParam) -> LRESULT {
                    SubclassState* st =
                        static_cast<SubclassState*>(GetPropW(hwnd, L"CppSekaiSubclassState"));
                    if (st == nullptr) {
                        return DefWindowProcW(hwnd, message, wParam, lParam);
                    }
                    if (st->logMessages) {
                        platform::logf(platform::LogSystem, "[msg] 0x%04X wparam=%llu lparam=%lld\n", message,
                            static_cast<unsigned long long>(wParam),
                            static_cast<long long>(lParam));
                        std::fflush(stdout);
                    }
                    // ------------------------------------------------------
                    // Alt / F10：菜单的访问键（mnemonic）。
                    //
                    // "按 Alt 进菜单模式、把访问键的**下划线**显示出来、Alt+字母打开\n                    // 对应菜单"这几件事全是 DefWindowProc 做的 —— 而 SDL 的窗口过程
                    // 把 WM_SYSKEYDOWN 当普通按键吃了（它要靠这个喂 SDL_KEYDOWN），
                    // 于是 DefWindowProc 永远收不到，菜单栏就成了一块只能拿鼠标点的
                    // 装饰。菜单挂着的时候把这一族消息直接转给 DefWindowProc。
                    //
                    // 顺带把 WM_MENUCHAR 也交出去：菜单展开期间按字母跳项要靠它。
                    // WM_INITMENU / WM_INITMENUPOPUP / WM_MENUSELECT 一起交给它，
                    // 免得菜单项的高亮 / 状态我们自己维护一半。
                    //
                    // Alt+F4 也走这条路（它本来就是 WM_SYSKEYDOWN）：DefWindowProc 会
                    // 发 WM_CLOSE，而 WM_CLOSE 上面那段已经拦下来了，所以"演奏中先问\n                    // 一句"照样成立。
                    // ------------------------------------------------------
                    if (platform::menu::attached(hwnd)
                        && (message == WM_SYSKEYDOWN || message == WM_SYSKEYUP
                            || message == WM_SYSCHAR || message == WM_MENUCHAR
                            || message == WM_INITMENU || message == WM_INITMENUPOPUP
                            || message == WM_UNINITMENUPOPUP || message == WM_MENUSELECT)) {
                        return DefWindowProcW(hwnd, message, wParam, lParam);
                    }
                    // ------------------------------------------------------
                    // WM_SYSCOMMAND / SC_KEYMENU —— Alt 菜单的**最后一道门**。
                    //
                    // 上面那一段只是把"Alt 按下了"这个事实送到 DefWindowProc；真正
                    // 把菜单打开的是 DefWindowProc 随后发回来的这一条：
                    //   Alt 按一下        -> 0x0112 wparam=0xF100 lparam=0      （拉高菜单栏）
                    //   Alt+V             -> 0x0112 wparam=0xF100 lparam=118    （118 = 'v'）
                    // （实测的日志，见 AGENTS.md。）
                    //
                    // 而 **SDL 的窗口过程把 SC_KEYMENU 吞掉了** —— 它不想要菜单栏，
                    // Alt 在游戏里得老老实实当一个普通修饰键。于是这条消息到了窗口
                    // 过程却没人应答：Alt 按下去什么也不发生，访问键也永远打不开。
                    //
                    // 只转 SC_KEYMENU。同一族里的 SC_SCREENSAVE / SC_MONITORPOWER 要
                    // 留给 SDL 挡 —— DefWindowProc 对那两个是**真的会**起屏保 / 关屏的。
                    // ------------------------------------------------------
                    if (platform::menu::attached(hwnd) && message == WM_SYSCOMMAND
                        && (wParam & 0xFFF0u) == SC_KEYMENU) {
                        return DefWindowProcW(hwnd, message, wParam, lParam);
                    }
                    // ------------------------------------------------------
                    // 原生菜单栏（设置 > 系统）。
                    //
                    // 菜单一展开，Windows 就进自己的模态循环，SDL 的泵被停住 —— 这里
                    // 能跑的只有窗口过程，跟拖动窗口是同一个病，所以照抄那套：把
                    // dragging 置上、起 WM_TIMER，由下面的喂帧分支出画面。
                    //
                    // 命令本身不在这里执行：只把 id 记进信箱，让主循环在**帧内**处理。
                    // 在窗口过程里直接改游戏状态，会撞上"这个 WM_TIMER 可能正落在某个\n                    // 帧的中间"（喂帧是递归的），状态改到一半就出事。
                    // ------------------------------------------------------
                    if (message == WM_COMMAND && HIWORD(wParam) == 0
                        && LOWORD(wParam) >= static_cast<UINT>(platform::menu::CmdSettings)
                        && LOWORD(wParam) <= static_cast<UINT>(platform::menu::CmdXxtsoft)) {
                        if (st->menuCommand != nullptr) {
                            *st->menuCommand = static_cast<int>(LOWORD(wParam));
                        }
                        return 0;
                    }
                    // 吞掉 WM_CLOSE，换成一条自定义 SDL 事件丢给主循环。
                    //
                    // **不能**像别的消息那样转给 SDL 的窗口过程：SDL 会把它交给
                    // DefWindowProc，窗口当场被销毁（实测 WM_CLOSE 后面紧跟
                    // WM_DESTROY / WM_NCDESTROY），那样就没机会"先问一句"了。
                    // 决策（退出 / 弹确认卡）在主循环里做，这里不认识游戏状态；
                    // 窗口不销毁就一直是活的，所以用户选了「继续演出」之后一切照旧。
                    if (message == WM_CLOSE) {
                        if (st->closeEventType != 0) {
                            SDL_Event closeRequest{};
                            closeRequest.type = st->closeEventType;
                            SDL_PushEvent(&closeRequest);
                            return 0;
                        }
                        return CallWindowProcW(st->chain, hwnd, message, wParam, lParam);
                    }
                    // 结束所有实例 的"别问了，直接关"标记：它总是先于那记 WM_CLOSE 到。
                    if (message == cppsekaiForceQuitMessage()) {
                        if (st->forceQuit != nullptr) {
                            *st->forceQuit = true;
                        }
                        return 0;
                    }
                    if (message == WM_ENTERMENULOOP) {
                        st->menuOpen = true;
                        if (st->menuIsOpen != nullptr) {
                            *st->menuIsOpen = true;
                        }
                        if (st->menuPauseWanted != nullptr) {
                            *st->menuPauseWanted = true; // 帧内看到且正在演奏才真的暂停
                        }
                        st->dragging = true;
                        *st->dragPacing = true;
                        st->fromTimer = 0;
                        st->fromMoving = 0;
                        st->fromSizing = 0;
                        st->lastServedMs = 0;
                        SetTimer(hwnd, kDragTimerId, kDragFrameMs, nullptr);
                        platform::logf(platform::LogSystem, "[menu] WM_ENTERMENULOOP: pump parked, feeding frames from a "
                                    "%u ms WM_TIMER\n",
                            kDragFrameMs);
                        std::fflush(stdout);
                    } else if (message == WM_EXITMENULOOP) {
                        st->menuOpen = false;
                        if (st->menuIsOpen != nullptr) {
                            *st->menuIsOpen = false;
                        }
                        st->dragging = false;
                        *st->dragPacing = false;
                        KillTimer(hwnd, kDragTimerId);
                        platform::logf(platform::LogSystem, "[menu] WM_EXITMENULOOP: %d frame(s) served while the menu was "
                                    "open (timer=%d)\n",
                            st->fromMoving + st->fromSizing + st->fromTimer, st->fromTimer);
                        std::fflush(stdout);
                    }
                    // ------------------------------------------------------
                    // 玻璃实现 = 「自绘无框」: the recipe from Microsoft's
                    // "Custom Window Frame Using DWM" - hand the whole window to
                    // the client (WM_NCCALCSIZE -> 0) and then put moving and
                    // resizing back by hand (WM_NCHITTEST), because "a side effect\n                    // of removing the standard frame is the loss of the default\n                    // resizing and moving behavior". Both messages do reach a window
                    // whose non-client area is zero (the doc says so for the hit
                    // test), and they are the only way to keep a frameless window
                    // draggable without giving up the native drag loop, Aero Snap
                    // and the DWM shadow.
                    // ------------------------------------------------------
                    if (st->noFrame != nullptr && *st->noFrame != 0) {
                        if (message == WM_NCCALCSIZE && wParam != 0) {
                            // A zoomed window whose client area is the whole window
                            // would reach over the taskbar, so maximized keeps the
                            // normal frame (and the setting is documented as a
                            // windowed-mode thing anyway).
                            if (IsZoomed(hwnd) || IsIconic(hwnd)) {
                                return CallWindowProcW(st->chain, hwnd, message, wParam, lParam);
                            }
                            return 0; // every pixel of the window is client area
                        }
                        if (message == WM_NCHITTEST) {
                            // lParam is a screen-space point in a packed pair of
                            // 16-bit signed values; the LOWORD/HIWORD macros must
                            // not be used raw (multi-monitor coordinates go
                            // negative), and windowsx.h is not in the toolchain, so
                            // decode them here.
                            const int screenX = static_cast<int>(static_cast<short>(LOWORD(lParam)));
                            const int screenY = static_cast<int>(static_cast<short>(HIWORD(lParam)));
                            RECT wr{};
                            GetWindowRect(hwnd, &wr);
                            const int x = screenX - wr.left;
                            const int y = screenY - wr.top;
                            const int w = wr.right - wr.left;
                            const int h = wr.bottom - wr.top;
                            // Same numbers Windows itself uses for the grab area, so
                            // grabbing an edge feels like it does on a framed window.
                            int edge = GetSystemMetrics(SM_CXSIZEFRAME)
                                + GetSystemMetrics(SM_CXPADDEDBORDER);
                            if (edge < 4) {
                                edge = 4;
                            }
                            const bool left = x < edge;
                            const bool right = x >= w - edge;
                            const bool top = y < edge;
                            const bool bottom = y >= h - edge;
                            if (top && left) return HTTOPLEFT;
                            if (top && right) return HTTOPRIGHT;
                            if (bottom && left) return HTBOTTOMLEFT;
                            if (bottom && right) return HTBOTTOMRIGHT;
                            if (left) return HTLEFT;
                            if (right) return HTRIGHT;
                            if (top) return HTTOP;
                            if (bottom) return HTBOTTOM;
                            // No caption exists any more, so the drag area is ours to
                            // define: the top strip, as tall as a real caption. Below
                            // it the window stays a normal client area.
                            const int caption = std::max(22, static_cast<int>(GetSystemMetrics(SM_CYCAPTION)));
                            if (y < caption) return HTCAPTION;
                            return HTCLIENT;
                        }
                    }
                    if (message == WM_ENTERSIZEMOVE) {
                        st->dragging = true;
                        *st->dragPacing = true;
                        st->fromTimer = 0;
                        st->fromMoving = 0;
                        st->fromSizing = 0;
                        st->lastServedMs = 0;
                        SetTimer(hwnd, kDragTimerId, kDragFrameMs, nullptr);
                        platform::logf(platform::LogSystem, "[window] WM_ENTERSIZEMOVE: pump parked, feeding frames from "
                                    "WM_MOVING/WM_SIZING + a %u ms WM_TIMER\n",
                            kDragFrameMs);
                        std::fflush(stdout);
                    } else if (message == WM_EXITSIZEMOVE) {
                        st->dragging = false;
                        *st->dragPacing = false;
                        KillTimer(hwnd, kDragTimerId);
                        platform::logf(platform::LogSystem, "[window] WM_EXITSIZEMOVE: %d frame(s) served during the drag "
                                    "(moving=%d sizing=%d timer=%d)\n",
                            st->fromMoving + st->fromSizing + st->fromTimer, st->fromMoving,
                            st->fromSizing, st->fromTimer);
                        std::fflush(stdout);
                    } else if (st->depth == 0) {
                        // WM_MOVING/WM_SIZING are only ever *sent* by the system's
                        // modal move/size loop; WM_MOVE/WM_SIZE are not (SetWindowPos
                        // and SDL_SetWindowSize produce those), so they must never
                        // ask for a frame - doing that used to nest a whole frame
                        // inside a frame. They are counted instead, as evidence that
                        // the machine does deliver them here (Windows 7 does, Windows
                        // 11 apparently does not).
                        int* counter = nullptr;
                        if (message == WM_MOVING) {
                            counter = &st->fromMoving;
                        } else if (message == WM_SIZING) {
                            counter = &st->fromSizing;
                        } else if (message == WM_MOVE || message == WM_SIZE || message == WM_NCCALCSIZE
                            || message == WM_WINDOWPOSCHANGED) {
                            if (!st->dragging && st->servedOutside < 8) {
                                ++st->servedOutside;
                                platform::logf(platform::LogSystem, "[window] %s outside a drag (frameless=%d) - not served\n",
                                    message == WM_MOVE ? "WM_MOVE" :
                                    message == WM_SIZE ? "WM_SIZE" :
                                    message == WM_NCCALCSIZE ? "WM_NCCALCSIZE" : "WM_WINDOWPOSCHANGED",
                                    *st->noFrame);
                                std::fflush(stdout);
                            }
                            return CallWindowProcW(st->chain, hwnd, message, wParam, lParam);
                        } else if (message == WM_TIMER && wParam == kDragTimerId) {
                            // The modal loop can be entered and left without our
                            // seeing WM_EXITSIZEMOVE (the release lands in the
                            // middle of a frame we served, and SDL's pump eats it),
                            // which used to leave the timer running and vsync off
                            // forever. The button state is the ground truth, so
                            // check it here and clean up if the drag is over.
                            // 菜单开着的时候这个判断必须让路：菜单是"点一下开、\n                            // 松开之后还开着"，左键此刻必然是抬起的，照判会把喂帧
                            // 的定时器当场杀掉（画面在菜单展开期间冻住）。
                            if (!st->menuOpen && (GetAsyncKeyState(VK_LBUTTON) & 0x8000) == 0) {
                                KillTimer(hwnd, kDragTimerId);
                                st->dragging = false;
                                *st->dragPacing = false;
                                platform::logf(platform::LogSystem, "[window] drag over (button released): %d frame(s) served "
                                            "(moving=%d sizing=%d timer=%d)\n",
                                    st->fromMoving + st->fromSizing + st->fromTimer, st->fromMoving,
                                    st->fromSizing, st->fromTimer);
                                std::fflush(stdout);
                                return CallWindowProcW(st->chain, hwnd, message, wParam, lParam);
                            }
                            counter = &st->fromTimer;
                        }
                        if (counter != nullptr && !st->dragging) {
                            return CallWindowProcW(st->chain, hwnd, message, wParam, lParam);
                        }
                        if (counter != nullptr) {
                            // The frame served here pumps messages itself (the next WM_TIMER can
                            // land in the middle of it), so only one nested frame is ever allowed;
                            // the time floor keeps a burst of mouse messages from asking for a
                            // frame each and turning the drag into 16 ms steps.
                            const Uint64 nowMs = SDL_GetTicks64();
                            if (st->lastServedMs == 0 || nowMs - st->lastServedMs >= kDragMinGapMs) {
                                st->lastServedMs = nowMs;
                                ++*counter;
                                ++st->depth;
                                (*st->frame)();
                                --st->depth;
                                const int total = st->fromMoving + st->fromSizing + st->fromTimer;
                                if (total % 30 == 0) {
                                    std::printf(
                                        "[window] drag frames: %d (moving=%d sizing=%d timer=%d)\n",
                                        total, st->fromMoving, st->fromSizing, st->fromTimer);
                                    std::fflush(stdout);
                                }
                            }
                        }
                    }
                    return CallWindowProcW(st->chain, hwnd, message, wParam, lParam);
                })));
        platform::logf(platform::LogSystem, "[window] window procedure subclassed for drag frames\n");
        std::fflush(stdout);
        if (noFrameMode != 0) {
            // The window was created long before this subclass existed, so the
            // WM_NCCALCSIZE of its creation went to SDL's procedure (with a normal
            // frame as the answer). Nothing recomputes the frame on its own, so ask
            // for one now that we are in the chain - without this the setting looks
            // like it did nothing at all.
            RECT before{};
            GetClientRect(gameWindow, &before);
            SetWindowPos(gameWindow, nullptr, 0, 0, 0, 0,
                SWP_NOMOVE | SWP_NOSIZE | SWP_NOZORDER | SWP_FRAMECHANGED);
            RECT after{};
            GetClientRect(gameWindow, &after);
            platform::logf(platform::LogSystem, "[window] frameless: client %ldx%ld -> %ldx%ld\n",
                before.right, before.bottom, after.right, after.bottom);
            std::fflush(stdout);
        }
    }

    // ------------------------------------------------------------------
    // 原生菜单栏（设置 > 系统）：挂/摘 + 勾选同步。
    //
    // 一帧跑完（在 runFrame 外面）调一次 —— SetMenu / DrawMenuBar 会重排非客户区，
    // 不能从帧中间、更不能从 ImGui 正在画的时候做。只在**输入真的变了**的时候才动
    // 菜单：sync() 会把菜单栏重画一遍。
    //
    // 挂上去要三件事同时成立：
    //   * 设置里开着（默认关）；
    //   * windowMode == 1（windowed）—— 菜单栏画在窗口的非客户区，borderless 是
    //     WS_POPUP、fullscreen 铺满桌面，两种都画不出来；
    //   * noFrameMode == 0 —— 玻璃实现 = 自绘无框把非客户区整个交了出去
    //     （WM_NCCALCSIZE -> 0），而菜单栏正是画在那里。
    // 所以全屏 / 无框 / 自绘无框时设置项留着、菜单先摘掉，回到普通窗口再挂回来。
    // ------------------------------------------------------------------
    auto refreshNativeMenuBar = [&]() {
        if (gameWindow == nullptr) {
            return;
        }
        const bool want = userSettings.nativeMenuBar && windowMode == 1 && noFrameMode == 0;
        static bool lastWant = false;
        static platform::menu::State lastState{};
        static bool haveLastState = false;
        if (want != lastWant) {
            lastWant = want;
            platform::menu::apply(gameWindow, want);
            haveLastState = false; // 新菜单的勾还没打过
        }
        if (!want) {
            return;
        }
        platform::menu::State st;
        st.windowMode = windowMode;
        st.sortMode = userSettings.sortMode;
        st.groupMode = userSettings.groupMode;
        st.showFps = showFps;
        st.showProgressBar = showProgressBar;
        st.simpleEffects = simpleEffects;
        // 演奏中才把 刷新谱面列表 / 音乐商店 / 打开谱面 灰掉：重扫 charts/ 会让正在跑
        // 的那一帧卡一下，下载器和"换一首打"更不该从演出中间弹出来。
        st.playing = state == AppState::Play && session.active;
        // 编辑 那两条命令都是"对当前这首做点什么"：只有**选曲界面 + 列表里有一首
        // 当前曲目**时才有意义。结算 / 演奏 / 空列表都是灰的。
        st.songSelected = state == AppState::Select && selected >= 0
            && selected < static_cast<int>(entries.size());
        if (st.songSelected) {
            const int musicId = entries[static_cast<size_t>(selected)].musicId;
            st.songFavorite = musicId > 0
                && std::find(userSettings.favoriteMusicIds.begin(),
                       userSettings.favoriteMusicIds.end(), musicId)
                    != userSettings.favoriteMusicIds.end();
        }
        if (!haveLastState || st.windowMode != lastState.windowMode
            || st.sortMode != lastState.sortMode || st.groupMode != lastState.groupMode
            || st.showFps != lastState.showFps
            || st.showProgressBar != lastState.showProgressBar
            || st.simpleEffects != lastState.simpleEffects || st.playing != lastState.playing
            || st.songSelected != lastState.songSelected
            || st.songFavorite != lastState.songFavorite) {
            lastState = st;
            haveLastState = true;
            platform::menu::sync(gameWindow, st);
        }
    };
    refreshNativeMenuBar();
#endif

    while (running) {
        runFrame();
#ifdef _WIN32
        refreshNativeMenuBar();
#endif
    }

    // Headless checks (--screenshot) must not touch the player's data file.
    if (screenshotPath.empty()) {
        persistUserData();
        // 退出前再建一次跳转列表：这一局新打的曲子（最近播放）和新收藏才算数。
        syncJumpList();
    }

    // Leave the 多人游玩 room before anything else: the other windows see the
    // seat go and stop waiting for this one (a crash would leave them to time
    // it out, see platform/Party.cpp).
    party.shutdown();

    audio.shutdown();
    systemMedia.shutdown();
    ImGui_ImplOpenGL3_Shutdown();
    ImGui_ImplSDL2_Shutdown();
    ImGui::DestroyContext();
    SDL_GL_DeleteContext(glContext);
    SDL_DestroyWindow(window);
    SDL_Quit();
    return 0;
}
